// Prompt 7 (cx-privacy-extensions) scenario: asking the person (S11, S13,
// S14). BIRCH_TEST=asks checks that
//  * a page navigating to another app's scheme asks in the sidebar card
//    (site + scheme), is refused by default, opens once after Open (test runs
//    only record "would open"; nothing is ever launched), is remembered for
//    that site and scheme only, never for a private window, never asked by a
//    hidden tab, and that a clicked mailto: link opens without asking while a
//    page's own navigation or a clicked other scheme asks;
//  * a download a page starts without a navigation of the person's asks once
//    per site, leaves no file until allowed, is blocked from a hidden tab and
//    not remembered in a private window, while a download the person
//    started (an opened address) needs no question;
//  * JavaScript dialogs are Aureo's own card; from a page's second dialog on
//    it offers "Don't let this page show more dialogs" (until the page
//    navigates), a silenced page's dialogs return Cancel at once, and a
//    pending question expires on tab switch and navigation.
// The card is driven through its own DOM handlers (SidebarEvalStep). The
// harness (run_tests.py ▸ test_asks) also lists the scratch Downloads folder.
#include <chrono>
#include <cstdlib>
#include <memory>

#include "app/shell.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() {
  return Main();
}

engine::EngineStats g_base;  // counters at the start of a phase
std::string g_first, g_second;
CefRefPtr<ui::MainWindow> g_private;
ui::MainWindow* P() {
  return g_private.get();
}

void Snap() {
  g_base = engine::Stats();
}

std::string Delta(int now, int before) {
  return std::to_string(now - before);
}

bool Downloaded(const std::string& name) {
  return core::FileExists(core::JoinPath(platform::DownloadsDir(), name));
}

// The card's text as the person sees it: "none" while it isn't showing.
const char kCardState[] =
    "(function(){var c=document.getElementById('ask-card');"
    "if(!c||c.hidden)return 'none';var g=function(i){return "
    "document.getElementById(i)};return g('ask-title').textContent+'|'+"
    "g('ask-body').textContent+'|silence:'+!g('ask-silence-row').hidden+"
    "'|input:'+!g('ask-input').hidden+'|'+g('ask-allow').textContent+'/'+"
    "(g('ask-deny').hidden?'-':g('ask-deny').textContent)+'|'+"
    "g('ask-note').textContent})";

// Waits (up to 8 s) for the card to show; its text lands in Value(key).
void WaitCard(const std::string& name, std::function<ui::MainWindow*()> w,
              const std::string& key) {
  SidebarEvalStep(name, w, key,
                  std::string("new Promise(function(done){var n=0,s=") +
                      kCardState +
                      ";(function go(){var t=s();if(t==='none'&&n++<80){"
                      "setTimeout(go,100);return}done(t)})()})");
}
// Waits (up to 8 s) for the card to be gone.
void WaitNoCard(const std::string& name, std::function<ui::MainWindow*()> w,
                const std::string& key) {
  SidebarEvalStep(name, w, key,
                  std::string("new Promise(function(done){var n=0,s=") +
                      kCardState +
                      ";(function go(){var t=s();if(t!=='none'&&n++<80){"
                      "setTimeout(go,100);return}done(t)})()})");
}
// Reads the card now.
void CardNow(const std::string& name, std::function<ui::MainWindow*()> w,
             const std::string& key) {
  SidebarEvalStep(name, w, key, std::string("(") + kCardState + ")()");
}

bool Has(const std::string& s, const std::string& part) {
  return s.find(part) != std::string::npos;
}

// A page navigating to another app's scheme (no click).
std::string Navigate(const std::string& url) {
  return "(location.href=" + core::ui_channel::JsonQuote(url) + ",'sent')";
}
// A script clicking a link (the person did not).
std::string ScriptDownload(const std::string& name) {
  return "(function(){var a=document.createElement('a');a.href='/download/" +
         name + "';a.download=" + core::ui_channel::JsonQuote(name) +
         ";document.body.appendChild(a);a.click();return 'ok'})()";
}
// The page itself navigating to a file that downloads (no click).
std::string PageDownload(const std::string& name) {
  return "(location.href='/download/" + name + "','sent')";
}
// A dialog scheduled so the evaluation returns while the dialog waits.
std::string LaterDialog(const std::string& var, const std::string& call) {
  return "(setTimeout(function(){window." + var + "=" + call + "},0),'queued')";
}
std::string ReadAfter(const std::string& var) {
  return "new Promise(function(r){setTimeout(function(){r(String(window." +
         var + "))},300)})";
}

// With BIRCH_HOLD=<seconds> set, waits with the card on screen so a
// screenshot can be taken from outside (the harness doesn't set it).
void HoldForScreenshot() {
  auto until = std::make_shared<std::chrono::steady_clock::time_point>();
  Do("hold for a screenshot",
     [until] {
       std::string hold = platform::Env("BIRCH_HOLD");
       int seconds = hold.empty() ? 0 : std::atoi(hold.c_str());
       if (seconds > 0) platform::Log("asks: holding for a screenshot");
       *until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
     },
     [until] { return std::chrono::steady_clock::now() >= *until; }, 120000);
}

}  // namespace

BIRCH_TEST_SCENARIO(asks) {
  const std::string a = Site("a") + "/page1.html";
  const std::string b = Site("b") + "/page1.html";

  // ---- another app (S11) ---------------------------------------------------
  LoadStep("page on site a", M, a,
           [a](const std::string& u) { return u == a; });
  Then("note counters", [] {
    Snap();
    g_first = M()->selected_id().value_or("");
  });
  Do("the page has the keyboard", [] { SelectedPage(M())->Focus(); },
     [] { return SelectedPage(M())->HasFocus(); }, 5000);
  EvalStep("page opens zoommtg: (no click)", M, "n1",
           Navigate("zoommtg://join/123"));
  WaitCard("card appears", M, "card1");
  Do("the sidebar takes the keyboard from the asking page", [] {},
     [] { return !SelectedPage(M())->HasFocus(); }, 5000);
  // Return and Space on the card itself must not answer.
  SidebarEvalStep("the card's name, focus and stray keys", M, "cardfocus",
                  "(()=>{const c=document.getElementById('ask-card');"
                  "const named=c.getAttribute('aria-labelledby').split(' ').map(i=>document.getElementById(i).textContent).join('');"
                  "const focused=document.activeElement===c;"
                  "for(const key of ['Enter',' '])c.dispatchEvent(new KeyboardEvent('keydown',{key,bubbles:true,cancelable:true}));"
                  "return [c.getAttribute('role'),named===document.getElementById('ask-title').textContent&&named!=='',focused,!c.hidden].join('|')})()");
  Then("the card is announced and holds the keyboard", [] {
    Expect("asks", "alertdialog, named by its title, focused itself, stray keys ignored",
           "alertdialog|true|true|true", Value("cardfocus"));
  });
  Then("asked first", [] {
    const engine::EngineStats& s = engine::Stats();
    Expect("asks", "a question was raised", "1",
           Delta(s.asks_raised, g_base.asks_raised));
    Expect("asks", "nothing opened before the answer", "0",
           Delta(s.apps_opened, g_base.apps_opened));
    Expect("asks", "card names the site and the scheme", "yes",
           YesNo(Has(Value("card1"), "Open another app?") &&
                 Has(Value("card1"), "a.birch.test") &&
                 Has(Value("card1"), "zoommtg")));
    Expect("asks", "card offers Open / Don't Open", "yes",
           YesNo(Has(Value("card1"), "Open/Don\xE2\x80\x99t Open")));
  });
  Then("forged answers", [] {
    // An answer for a question the sidebar isn't showing does nothing, from
    // the window or straight at the page.
    core::ui_channel::Message m;
    m.kind = core::ui_channel::Kind::kAskAnswer;
    m.id = core::NewUuid();
    m.enabled = true;
    M()->AskAnswer(m);
    Expect("asks", "page refuses an answer with the wrong id", "no",
           YesNo(SelectedPage(M())->AnswerAsk(core::NewUuid(), true, false, "")));
  });
  CardNow("card after forged answers", M, "card1b");
  Then("still waiting", [] {
    Expect("asks", "wrong ids leave the question showing", "yes",
           YesNo(Value("card1b") == Value("card1")));
    Expect("asks", "and nothing opened", "0",
           Delta(engine::Stats().apps_opened, g_base.apps_opened));
    Expect("asks", "bad ids were counted", "yes",
           YesNo(engine::Stats().asks_bad_id >= 1));
  });
  SidebarClickStep("Don't Open", M, "c1", "#ask-deny");
  WaitNoCard("card goes", M, "gone1");
  Do("the page gets the keyboard back", [] {},
     [] { return SelectedPage(M())->HasFocus(); }, 5000);
  Sleep(500);
  Then("refused", [] {
    Expect("asks", "card gone after the answer", "none", Value("gone1"));
    Expect("asks", "refused: nothing opened", "0",
           Delta(engine::Stats().apps_opened, g_base.apps_opened));
  });
  EvalStep("page tries again", M, "n2", Navigate("zoommtg://join/123"));
  WaitCard("asks again (a no isn't remembered)", M, "card2");
  SidebarClickStep("Open", M, "c2", "#ask-allow");
  Sleep(1500);
  Then("opened once", [] {
    const engine::EngineStats& s = engine::Stats();
    Expect("asks", "a no wasn't remembered", "yes",
           YesNo(Has(Value("card2"), "zoommtg")));
    Expect("asks", "Open opened it (recorded, not launched)", "1",
           Delta(s.apps_opened, g_base.apps_opened));
  });
  EvalStep("page tries a third time", M, "n3", Navigate("zoommtg://join/456"));
  Sleep(1500);
  CardNow("no card the third time", M, "card3");
  Then("remembered for this site", [] {
    const engine::EngineStats& s = engine::Stats();
    Expect("asks", "a yes is remembered for this site and scheme", "none",
           Value("card3"));
    Expect("asks", "and it opened without a new question", "2",
           Delta(s.apps_opened, g_base.apps_opened));
    Expect("asks", "only two questions so far", "2",
           Delta(s.asks_raised, g_base.asks_raised));
  });
  EvalStep("another scheme on the same site", M, "n4",
           Navigate("vscode://open/x"));
  WaitCard("another scheme asks", M, "card4");
  Then("scheme is part of the grant", [] {
    Expect("asks", "a different scheme asks again", "yes",
           YesNo(Has(Value("card4"), "vscode")));
  });
  SidebarClickStep("Don't Open vscode", M, "c4", "#ask-deny");
  WaitNoCard("card gone", M, "gone4");

  // Another site is not covered; navigating takes a pending question away.
  LoadStep("page on site b", M, b,
           [b](const std::string& u) { return u == b; });
  EvalStep("site b opens zoommtg:", M, "n5", Navigate("zoommtg://join/123"));
  WaitCard("site b asks", M, "card5");
  Then("per site", [] {
    Expect("asks", "the grant covers site a only", "yes",
           YesNo(Has(Value("card5"), "b.birch.test") &&
                 !Has(Value("card5"), "a.birch.test")));
    Snap();
  });
  LoadStep("navigate away", M, Site("b") + "/page2.html",
           [](const std::string& u) { return EndsWith(u, "/page2.html"); });
  WaitNoCard("card leaves with the page", M, "gone5");
  Then("expired on navigation", [] {
    Expect("asks", "navigation took the question away", "none", Value("gone5"));
    Expect("asks", "and refused it", "1",
           Delta(engine::Stats().asks_expired, g_base.asks_expired));
    Expect("asks", "nothing opened", "0",
           Delta(engine::Stats().apps_opened, g_base.apps_opened));
    Snap();
  });

  // Clicked mail links go; the page's own navigation and other schemes ask.
  EvalStep("click a mailto: link", M, "n6",
           "(function(){var a=document.createElement('a');"
           "a.href='mailto:someone@example.com';document.body.appendChild(a);"
           "a.click();return 'clicked'})()",
           true);
  Sleep(1500);
  CardNow("no card for a clicked mailto:", M, "card6");
  Then("clicked mailto", [] {
    Expect("asks", "a clicked mailto: link asks nothing", "none", Value("card6"));
    Expect("asks", "and opens (recorded)", "1",
           Delta(engine::Stats().apps_opened, g_base.apps_opened));
    Expect("asks", "no question raised", "0",
           Delta(engine::Stats().asks_raised, g_base.asks_raised));
  });
  EvalStep("page navigates to mailto: itself", M, "n7",
           Navigate("mailto:x@example.com"));
  WaitCard("the page's own mailto: asks", M, "card7");
  Then("unclicked mailto asks", [] {
    Expect("asks", "a mailto: the person didn't click asks", "yes",
           YesNo(Has(Value("card7"), "mailto")));
  });
  SidebarClickStep("Don't Open mailto", M, "c7", "#ask-deny");
  WaitNoCard("card gone", M, "gone7");
  EvalStep("click a zoommtg: link", M, "n8",
           "(function(){var a=document.createElement('a');"
           "a.href='zoommtg://join/9';document.body.appendChild(a);a.click();"
           "return 'clicked'})()",
           true);
  WaitCard("a clicked other scheme still asks", M, "card8");
  Then("other schemes ask even when clicked", [] {
    Expect("asks", "only mailto/tel/sms/facetime skip the question", "yes",
           YesNo(Has(Value("card8"), "zoommtg")));
  });
  SidebarClickStep("Don't Open zoommtg", M, "c8", "#ask-deny");
  WaitNoCard("card gone", M, "gone8");

  // A question belongs to the page on screen: switching tabs refuses it.
  EvalStep("page asks, then the person switches tab", M, "n9",
           Navigate("zoommtg://join/1"));
  WaitCard("card for the tab switch", M, "card9");
  Then("count and switch tab", [b] {
    Snap();
    g_first = M()->selected_id().value_or("");
    g_second = M()->NewTab(b, true);
  });
  Do("second tab loads", [] {},
     [] { return Settled(M()->PageFor(g_second)); }, 20000);
  WaitNoCard("card leaves with the tab", M, "gone9");
  Then("expired on tab switch", [] {
    Expect("asks", "switching tabs took the question away", "none",
           Value("gone9"));
    Expect("asks", "and refused it", "1",
           Delta(engine::Stats().asks_expired, g_base.asks_expired));
    Snap();
  });

  // A hidden tab never asks and never opens anything. (A fresh page first:
  // see below.)
  Then("back to the first tab", [] { M()->SelectTab(g_first); });
  Sleep(500);
  LoadStep("fresh page in it", M, b,
           [b](const std::string& u) { return u == b; });
  Then("and away again", [] { M()->SelectTab(g_second); });
  Sleep(500);
  // (Chromium drops a page's later script navigations after one to another
  // app's scheme without a click, so the download goes first.)
  EvalPageStep("hidden tab starts a download",
               [] { return M()->PageFor(g_first); }, "n11", PageDownload("hidden.bin"));
  Sleep(2000);
  EvalPageStep("hidden tab opens zoommtg:", [] { return M()->PageFor(g_first); },
               "n10", Navigate("zoommtg://join/2"));
  Sleep(2500);
  CardNow("no card for a hidden tab", M, "card10");
  Then("hidden tab refused", [] {
    const engine::EngineStats& s = engine::Stats();
    Expect("asks", "hidden tab raised no question", "none", Value("card10"));
    Expect("asks", "no question counted", "0",
           Delta(s.asks_raised, g_base.asks_raised));
    Expect("asks", "other app refused for the hidden tab", "1",
           Delta(s.apps_refused, g_base.apps_refused));
    Expect("asks", "nothing opened for the hidden tab", "0",
           Delta(s.apps_opened, g_base.apps_opened));
    Expect("asks", "hidden tab's download blocked", "1",
           Delta(s.downloads_blocked, g_base.downloads_blocked));
    Expect("asks", "and no file exists", "no", YesNo(Downloaded("hidden.bin")));
    M()->SelectTab(g_first);
  });
  Sleep(500);

  // ---- downloads nobody clicked for (S13) ----------------------------------------
  LoadStep("back on site a", M, a,
           [a](const std::string& u) { return u == a; });
  Then("note counters", [] { Snap(); });
  EvalStep("script starts a download", M, "d1", ScriptDownload("script1.bin"));
  WaitCard("download card", M, "dcard1");
  Sleep(800);
  Then("download asked", [] {
    const engine::EngineStats& s = engine::Stats();
    Expect("asks", "a download nobody clicked for asks", "yes",
           YesNo(Has(Value("dcard1"), "Allow a.birch.test to download files?") &&
                 Has(Value("dcard1"), "script1.bin")));
    Expect("asks", "offers Allow / Don't Allow", "yes",
           YesNo(Has(Value("dcard1"), "Allow/Don\xE2\x80\x99t Allow")));
    Expect("asks", "a question was raised", "1",
           Delta(s.downloads_asked, g_base.downloads_asked));
    Expect("asks", "no file exists until allowed", "no",
           YesNo(Downloaded("script1.bin")));
  });
  SidebarClickStep("Don't Allow", M, "dc1", "#ask-deny");
  WaitNoCard("card goes", M, "dgone1");
  Sleep(1500);
  Then("download refused", [] {
    Expect("asks", "refused: still no file", "no",
           YesNo(Downloaded("script1.bin")));
    Expect("asks", "refused download counted", "1",
           Delta(engine::Stats().downloads_blocked, g_base.downloads_blocked));
  });
  EvalStep("script tries again", M, "d2", ScriptDownload("script1.bin"));
  WaitCard("asks again (a no isn't remembered)", M, "dcard2");
  SidebarClickStep("Allow", M, "dc2", "#ask-allow");
  Do("file appears after Allow", [] {}, [] { return Downloaded("script1.bin"); },
     20000);
  Then("allowed once", [] {
    Expect("asks", "file exists after Allow", "yes",
           YesNo(Downloaded("script1.bin")));
    Snap();
  });
  EvalStep("same site, another file", M, "d3", ScriptDownload("script2.bin"));
  Do("second file appears without a question", [] {},
     [] { return Downloaded("script2.bin"); }, 20000);
  CardNow("no card for the allowed site", M, "dcard3");
  Then("remembered for this site", [] {
    Expect("asks", "later downloads from this site ask nothing", "none",
           Value("dcard3"));
    Expect("asks", "allowed without a question", "1",
           Delta(engine::Stats().downloads_allowed_unasked,
                 g_base.downloads_allowed_unasked));
  });
  LoadStep("site b", M, b, [b](const std::string& u) { return u == b; });
  EvalStep("site b starts a download", M, "d4", ScriptDownload("script3.bin"));
  WaitCard("site b asks", M, "dcard4");
  Sleep(500);
  Then("per site", [] {
    Expect("asks", "another site asks again", "yes",
           YesNo(Has(Value("dcard4"), "b.birch.test")));
    Expect("asks", "and has no file yet", "no", YesNo(Downloaded("script3.bin")));
  });
  SidebarClickStep("Don't Allow", M, "dc4", "#ask-deny");
  WaitNoCard("card goes", M, "dgone4");
  Then("the person opens a download address", [] {
    Snap();
    SelectedPage(M())->Load(Site("dl") + "/download/person.bin");
  });
  Do("their download saves without a question", [] {},
     [] { return Downloaded("person.bin"); }, 20000);
  Then("person-started download", [] {
    Expect("asks", "an address the person opened downloads without asking",
           "0", Delta(engine::Stats().asks_raised, g_base.asks_raised));
  });

  // ---- a private window never remembers -----------------------------------------------
  Do("private window",
     [] { g_private = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [] { return P() && P()->cef_window(); }, 10000);
  Do("private page", [] { P()->NewTab(Site("c") + "/page1.html", true); },
     [] { return Settled(SelectedPage(P())); }, 20000);
  Then("note counters", [] { Snap(); });
  EvalStep("private page opens zoommtg:", P, "p1", Navigate("zoommtg://join/7"));
  WaitCard("private card", P, "pcard1");
  Then("private asks", [] {
    Expect("asks", "private window asks", "yes",
           YesNo(Has(Value("pcard1"), "c.birch.test")));
    Expect("asks", "and says it asks every time", "yes",
           YesNo(Has(Value("pcard1"), "Private window")));
  });
  SidebarClickStep("Open", P, "pc1", "#ask-allow");
  Sleep(1500);
  EvalStep("private page tries again", P, "p2", Navigate("zoommtg://join/7"));
  WaitCard("asks again in private", P, "pcard2");
  Then("private not remembered", [] {
    Expect("asks", "a yes isn't remembered in a private window", "yes",
           YesNo(Has(Value("pcard2"), "zoommtg")));
    Expect("asks", "the first yes opened it", "1",
           Delta(engine::Stats().apps_opened, g_base.apps_opened));
  });
  SidebarClickStep("Don't Open", P, "pc2", "#ask-deny");
  WaitNoCard("card goes", P, "pgone2");
  LoadStep("private page again", P, Site("c") + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  EvalStep("private page starts a download", P, "p3",
           PageDownload("private1.bin"));
  WaitCard("private download card", P, "pcard3");
  SidebarClickStep("Allow", P, "pc3", "#ask-allow");
  Do("private file appears", [] {}, [] { return Downloaded("private1.bin"); },
     20000);
  EvalStep("private page starts another", P, "p4",
           PageDownload("private2.bin"));
  WaitCard("asks again in private", P, "pcard4");
  Then("private download not remembered", [] {
    Expect("asks", "a download yes isn't remembered in a private window", "yes",
           YesNo(Has(Value("pcard4"), "Allow c.birch.test")));
    Expect("asks", "and no file before the answer", "no",
           YesNo(Downloaded("private2.bin")));
  });
  SidebarClickStep("Don't Allow", P, "pc4", "#ask-deny");
  WaitNoCard("card goes", P, "pgone4");

  // ---- JavaScript dialogs (S14) --------------------------------------------------------
  LoadStep("dialog page", M, a, [a](const std::string& u) { return u == a; });
  Then("note counters", [] { Snap(); });
  EvalStep("first dialog", M, "q1", LaterDialog("r1", "String(confirm('first question'))"));
  WaitCard("first dialog card", M, "dlg1");
  Then("first dialog", [] {
    Expect("dialog", "Aureo's card shows the page's dialog", "yes",
           YesNo(Has(Value("dlg1"), "a.birch.test says|first question")));
    Expect("dialog", "the first dialog has no silence option", "yes",
           YesNo(Has(Value("dlg1"), "|silence:false|")));
    Expect("dialog", "confirm offers OK / Cancel", "yes",
           YesNo(Has(Value("dlg1"), "|OK/Cancel|")));
  });
  SidebarClickStep("OK", M, "dc1", "#ask-allow");
  EvalStep("first answer", M, "ra1", ReadAfter("r1"));
  Then("OK answered", [] {
    Expect("dialog", "OK answers true", "true", Value("ra1"));
  });
  EvalStep("second dialog", M, "q2",
           LaterDialog("r2", "String(prompt('second question','start'))"));
  WaitCard("second dialog card", M, "dlg2");
  Then("second dialog", [] {
    Expect("dialog", "from the second dialog the card offers to silence", "yes",
           YesNo(Has(Value("dlg2"), "|silence:true|")));
    Expect("dialog", "prompt has its field", "yes",
           YesNo(Has(Value("dlg2"), "|input:true|")));
  });
  HoldForScreenshot();
  SidebarEvalStep("type into the prompt, tick the option", M, "t2",
                  "(function(){var i=document.getElementById('ask-input');"
                  "i.value='typed answer';document.getElementById('ask-silence')"
                  ".click();return i.value+'|'+document.getElementById("
                  "'ask-silence').checked})()");
  SidebarClickStep("OK", M, "dc2", "#ask-allow");
  EvalStep("second answer", M, "ra2", ReadAfter("r2"));
  Then("prompt answered", [] {
    Expect("dialog", "ticked the option", "typed answer|true", Value("t2"));
    Expect("dialog", "the prompt returns what was typed", "typed answer",
           Value("ra2"));
  });
  EvalStep("third dialog from the silenced page", M, "q3",
           LaterDialog("r3", "String(confirm('third question'))"));
  EvalStep("third answer", M, "ra3", ReadAfter("r3"));
  CardNow("no card for a silenced page", M, "dlg3");
  Then("silenced", [] {
    Expect("dialog", "a silenced page's dialog returns Cancel at once", "false",
           Value("ra3"));
    Expect("dialog", "with no card", "none", Value("dlg3"));
    Expect("dialog", "counted as silenced", "1",
           Delta(engine::Stats().dialogs_silenced, g_base.dialogs_silenced));
  });
  // Trying to open another app is not a navigation: it can't undo "silenced".
  EvalStep("silenced page tries another app", M, "q3b",
           Navigate("zoommtg://join/3"));
  WaitCard("the app question shows", M, "dlg3b");
  SidebarClickStep("Don't Open", M, "dc3b", "#ask-deny");
  WaitNoCard("card goes", M, "dgone3b");
  EvalStep("silenced page asks again", M, "q3c",
           LaterDialog("r3c", "String(confirm('still silenced'))"));
  EvalStep("answer", M, "ra3c", ReadAfter("r3c"));
  CardNow("still no card", M, "dlg3c");
  Then("still silenced", [] {
    Expect("dialog", "an app attempt doesn't end the silence", "false|none",
           Value("ra3c") + "|" + Value("dlg3c"));
  });
  LoadStep("page navigates", M, Site("a") + "/page2.html",
           [](const std::string& u) { return EndsWith(u, "/page2.html"); });
  EvalStep("dialog after navigating", M, "q4",
           LaterDialog("r4", "String(confirm('after navigating'))"));
  WaitCard("dialogs are back after navigating", M, "dlg4");
  Then("silence ends on navigation", [] {
    Expect("dialog", "a navigated page may show dialogs again", "yes",
           YesNo(Has(Value("dlg4"), "after navigating")));
    Expect("dialog", "counting starts over: no silence option yet", "yes",
           YesNo(Has(Value("dlg4"), "|silence:false|")));
  });
  SidebarClickStep("Cancel", M, "dc4", "#ask-deny");
  EvalStep("cancel answer", M, "ra4", ReadAfter("r4"));
  Then("Cancel answered", [] {
    Expect("dialog", "Cancel answers false", "false", Value("ra4"));
  });
  EvalStep("an alert", M, "q5",
           LaterDialog("r5", "(alert('heads up'),'done')"));
  WaitCard("alert card", M, "dlg5");
  Then("alert", [] {
    Expect("dialog", "an alert has only OK", "yes",
           YesNo(Has(Value("dlg5"), "heads up") && Has(Value("dlg5"), "|OK/-|")));
  });
  SidebarClickStep("OK", M, "dc5", "#ask-allow");
  EvalStep("alert returns", M, "ra5", ReadAfter("r5"));
  Then("alert answered", [] {
    Expect("dialog", "the alert returned", "done", Value("ra5"));
  });
  // A pending dialog is Cancel when the person switches tab.
  EvalStep("dialog, then switch tab", M, "q6",
           LaterDialog("r6", "String(confirm('switching away'))"));
  WaitCard("card before the switch", M, "dlg6");
  Then("switch tab", [] {
    g_first = M()->selected_id().value_or("");
    M()->SelectTab(g_second);
  });
  WaitNoCard("card leaves with the tab", M, "dgone6");
  EvalPageStep("read the cancelled dialog",
               [] { return M()->PageFor(g_first); }, "ra6", ReadAfter("r6"));
  Then("dialog expired", [] {
    Expect("dialog", "switching tabs removes the card", "none", Value("dgone6"));
    Expect("dialog", "and answered the dialog Cancel", "false", Value("ra6"));
    M()->SelectTab(g_first);
  });
  Sleep(300);
}

}  // namespace birch::tests
