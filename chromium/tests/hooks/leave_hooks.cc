// Closing without losing anything. BIRCH_TEST=leave checks that
//  * closing a tab with unsaved changes asks first, with the tab and its page
//    still in place; Cancel keeps both, Leave closes; a background tab is
//    shown before it is asked about; reloading asks too;
//  * closing the window asks page by page and takes nothing apart before the
//    last yes: after Cancel the sidebar and every page still work;
//  * tabs put to sleep by themselves stay awake with unsaved changes;
//  * closing a pinned tab goes to the open tab used last, else to none;
//  * closing a window that would end running downloads asks first.
// BIRCH_TEST=leave_last: Aureo quitting with its last normal window asks a
// private window with unsaved changes, and Cancel keeps that window open.
#include <chrono>
#include <cstdlib>
#include <memory>

#include "app/library_data.h"
#include "app/shell.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "ui/mini/mini_window.h"

namespace birch::tests {
namespace {

std::string g_a, g_b;
CefRefPtr<ui::MainWindow> g_private;
ui::MainWindow* M() { return Main(); }
ui::MainWindow* P() { return g_private.get(); }

const char kCard[] =
    "(function(){var c=document.getElementById('ask-card');if(!c||c.hidden)return 'none';"
    "var g=function(i){return document.getElementById(i)};return g('ask-title').textContent+'|'+"
    "g('ask-body').textContent+'|'+g('ask-allow').textContent+'/'+g('ask-deny').textContent})";
void WaitCard(const std::string& name, std::function<ui::MainWindow*()> w, const std::string& key,
              bool shown = true) {
  SidebarEvalStep(name, w, key,
                  std::string("new Promise(function(done){var n=0,s=") + kCard +
                      ";(function go(){var t=s();if((t==='none')===" + (shown ? "true" : "false") +
                      "&&n++<80){setTimeout(go,100);return}done(t)})()})");
}
// The page has something to lose: its own handler, after a real use of it
// (Chromium ignores beforeunload on a page nobody has touched).
const char kDirty[] =
    "(window.onbeforeunload=function(e){e.preventDefault();e.returnValue='x';return 'x'},"
    "window.kept=(window.kept||0)+1,'dirty')";
const char kLeave[] = "Leave site?|Changes you made may not be saved.|Leave/Cancel";

void Hold(const std::string& name) {
  auto until = std::make_shared<std::chrono::steady_clock::time_point>();
  Do("hold for a screenshot: " + name,
     [until, name] {
       const std::string hold = platform::Env("BIRCH_HOLD");
       if (!hold.empty()) platform::Log("hold: " + name);
       *until = std::chrono::steady_clock::now() + std::chrono::seconds(hold.empty() ? 0 : std::atoi(hold.c_str()));
     },
     [until] { return std::chrono::steady_clock::now() >= *until; }, 120000);
}

}  // namespace

BIRCH_TEST_SCENARIO(leave) {
  const std::string a = Site("a") + "/page1.html";
  LoadStep("a page", M, a, [a](const std::string& u) { return u == a; });
  Then("remember it", [] { g_a = M()->selected_id().value_or(""); });
  EvalStep("typed into it", M, "d1", kDirty, true);

  // One tab, Cancel then Leave.
  Then("close the tab", [] { M()->CloseTab(g_a); });
  WaitCard("asked", M, "card1");
  Hold("leave");
  Then("still there while asked", [] {
    Expect("leave", "the card asks before the tab goes", kLeave, Value("card1"));
    Expect("leave", "the tab is still in the sidebar and selected", "yes",
           YesNo(M()->store().FindItem(g_a) && M()->selected_id() == g_a && M()->PageFor(g_a)));
  });
  SidebarClickStep("Cancel", M, "x1", "#ask-deny");
  WaitCard("card goes", M, "gone1", false);
  Sleep(700);
  EvalStep("the page is as it was", M, "kept1", "String(window.kept)");
  Then("kept", [] {
    Expect("leave", "Cancel keeps the page with what was typed", "1", Value("kept1"));
    Expect("leave", "and its tab", "yes", YesNo(M()->selected_id() == g_a));
    g_b = M()->NewTab(Site("b") + "/page2.html", true);
  });
  Do("second tab loads", [] {}, [] { return Settled(M()->PageFor(g_b)); }, 20000);

  // A background tab is brought forward to be asked about.
  Then("close the background tab", [] { M()->CloseTab(g_a); });
  WaitCard("asked in front", M, "card2");
  Then("shown", [] {
    Expect("leave", "a background tab asks too", kLeave, Value("card2"));
    Expect("leave", "and is shown first", "yes", YesNo(M()->selected_id() == g_a));
  });
  SidebarClickStep("Cancel", M, "x2", "#ask-deny");
  WaitCard("card goes", M, "gone2", false);
  Sleep(700);

  // Reload.
  Then("reload it", [] { M()->Reload(); });
  WaitCard("reload asks", M, "card3");
  SidebarClickStep("Cancel the reload", M, "x3", "#ask-deny");
  WaitCard("card goes", M, "gone3", false);
  EvalStep("not reloaded", M, "kept3", "String(window.kept)");
  Then("reload", [] {
    Expect("leave", "reloading asks", "Reload site?|Changes you made may not be saved.|Reload/Cancel",
           Value("card3"));
    Expect("leave", "Cancel keeps the page", "1", Value("kept3"));
  });

  // Automatic sleep never asks and never loses anything.
  Then("both tabs in the background", [] { M()->NewTab(Site("c") + "/page1.html", true); });
  Do("third tab loads", [] {}, [] { return Settled(SelectedPage(M())); }, 20000);
  Then("put them to sleep", [] {
    M()->SleepPageIfSaved(g_a);
    M()->SleepPageIfSaved(g_b);
  });
  Sleep(1200);
  WaitCard("no question", M, "card4", false);
  Then("sleep", [] {
    Expect("leave", "a tab with unsaved changes stays awake", "yes", YesNo(M()->PageFor(g_a)));
    Expect("leave", "a saved one sleeps", "no", YesNo(M()->PageFor(g_b)));
    Expect("leave", "nobody is asked", "none", Value("card4"));
  });

  // The window: both pages dirty; yes to one, no to the other.
  EvalStep("typed into the third too", M, "d3", kDirty, true);
  Then("close the window", [] {
    M()->LayoutForTest();
    platform::Log("leave: before " + M()->LayoutForTest());
    M()->Close();
  });
  WaitCard("first page asks", M, "card5");
  Then("whole while asked", [] {
    Expect("leave", "closing the window asks", kLeave, Value("card5"));
    Expect("leave", "nothing is taken apart yet", "yes",
           YesNo(M()->confirming_close() && M()->sidebar_page() && !M()->sidebar_page()->closed()));
  });
  SidebarClickStep("Leave the first", M, "x5", "#ask-allow");
  Do("the other page asks", [] {}, [] { return M()->selected_id() == g_a; }, 10000);
  WaitCard("second card", M, "card6");
  SidebarClickStep("Cancel the second", M, "x6", "#ask-deny");
  WaitCard("card goes", M, "gone6", false);
  Sleep(700);
  EvalStep("page works", M, "kept6", "String(window.kept)");
  SidebarMatchesStep("leave", "sidebar after a cancelled close", M);
  Then("window as it was", [] {
    Expect("leave", "each page asks in turn", kLeave, Value("card6"));
    Expect("leave", "the window stays open", "no", YesNo(M()->destroyed() || M()->confirming_close()));
    Expect("leave", "with its page", "1", Value("kept6"));
    Expect("leave", "and its sidebar", "yes",
           YesNo(M()->sidebar_page() && !M()->sidebar_page()->closed() && !StartsWith(M()->LayoutForTest(), "sidebar=0")));
    platform::Log("leave: after " + M()->LayoutForTest());
  });
  Hold("after cancel");

  // Leave closes the tab for good.
  Then("close the tab again", [] { M()->CloseTab(g_a); });
  WaitCard("asked again", M, "card7");
  SidebarClickStep("Leave", M, "x7", "#ask-allow");
  Do("tab gone", [] {}, [] { return !M()->store().FindItem(g_a); }, 10000);
  Then("left", [] {
    Expect("leave", "asked again after a Cancel", kLeave, Value("card7"));
    Expect("leave", "Leave closes the tab", "no", YesNo(M()->store().FindItem(g_a) || M()->PageFor(g_a)));
  });

  // Pinned tabs.
  Then("a pinned tab in front, others open", [] {
    g_a = M()->NewTab(Site("a") + "/page1.html", true);
    M()->TogglePinItem(g_a);
    g_b = M()->NewTab(Site("b") + "/page2.html", true);
  });
  Do("tab loads", [] {}, [] { return Settled(M()->PageFor(g_b)); }, 20000);
  Then("back to the pinned one", [] { M()->SelectTab(g_a); });
  Do("pinned tab loads", [] {}, [] { return Settled(M()->PageFor(g_a)); }, 20000);
  Then("close the pinned tab", [] { M()->RunCommand("tab.close"); });
  Sleep(500);
  Then("pinned closed", [] {
    Expect("leave", "the pinned tab stays, asleep", "yes",
           YesNo(M()->store().FindItem(g_a) && !M()->PageFor(g_a)));
    Expect("leave", "the tab used last is in front", "yes", YesNo(M()->selected_id() == g_b));
  });

  // Downloads: the only private window with one running.
  Then("a private window", [] {
    g_private = app::Shell::Get().OpenPrivate(Site("a") + "/page1.html");
  });
  Do("it loads", [] {}, [] { return Settled(SelectedPage(P())); }, 20000);
  Then("open a slow file in it", [] { P()->SubmitAddress(Site("a") + "/slowdownload/slow.bin", false); });
  Do("download runs", [] {}, [] { return app::library::Downloads().RunningCount(true) == 1; }, 10000);
  Then("close the private window", [] { P()->Close(); });
  WaitCard("asked about the download", P, "card8");
  SidebarClickStep("Keep Downloading", P, "x8", "#ask-deny");
  WaitCard("card goes", P, "gone8", false);
  Then("kept", [] {
    Expect("leave", "a running download is asked about",
           "A download is still running|Closing this window ends private browsing and stops it.|"
           "Close Anyway/Keep Downloading", Value("card8"));
    Expect("leave", "Keep Downloading keeps the window and the download", "1",
           std::to_string(P()->destroyed() ? -1 : app::library::Downloads().RunningCount(true)));
    P()->Close();
  });
  WaitCard("asked again", P, "card9");
  Hold("downloads");
  // The click closes the window and the page it is made on, so no answer to
  // it may come back; the next step sees whether it worked.
  Then("Close Anyway", [] { SidebarClick(P(), "x9", "#ask-allow"); });
  Do("private window closes", [] {}, [] { return P()->destroyed(); }, 15000);
  Then("private window gone", [] {
    Expect("leave", "Close Anyway closes it", "yes", YesNo(P()->destroyed()));
    Expect("leave", "the normal window stays", "no", YesNo(M()->destroyed()));
    g_private = nullptr;
  });
}

BIRCH_TEST_SCENARIO(leave_last) {
  static CefRefPtr<ui::MainWindow> first;
  Then("a private window beside the normal one", [] {
    first = M();
    g_private = app::Shell::Get().OpenPrivate(Site("a") + "/page1.html");
  });
  Do("it loads", [] {}, [] { return Settled(SelectedPage(P())); }, 20000);
  EvalStep("typed into it", P, "d1", kDirty, true);
  Then("close the normal window", [] { first->Close(); });
  Do("it closes", [] {}, [] { return first->destroyed(); }, 15000);
  WaitCard("the private window asks", P, "card1");
  SidebarClickStep("Cancel", P, "x1", "#ask-deny");
  WaitCard("card goes", P, "gone1", false);
  Sleep(1000);
  EvalStep("page as it was", P, "kept1", "String(window.kept)");
  Then("still running", [] {
    Expect("leave", "quitting asks the private window", kLeave, Value("card1"));
    Expect("leave", "Cancel keeps it, and Aureo, open", "yes",
           YesNo(!P()->destroyed() && !app::Shell::Get().quitting()));
    Expect("leave", "with its page", "1", Value("kept1"));
    app::Shell::Get().OnRelaunch();
  });
  Do("starting Aureo again opens a normal window", [] {}, [] { return M() != nullptr; }, 10000);
  Then("a normal window again", [] {
    Expect("leave", "a normal window opens", "yes", YesNo(M() && !M()->is_private()));
    first = nullptr;
    P()->Close();
  });
  WaitCard("closing the private window asks", P, "card2");
  Then("Leave", [] { SidebarClick(P(), "x2", "#ask-allow"); });  // as Close Anyway above
  Do("it closes", [] {}, [] { return P()->destroyed(); }, 15000);
  Then("closed", [] {
    Expect("leave", "the private window closes and Aureo stays", "yes",
           YesNo(P()->destroyed() && !app::Shell::Get().quitting()));
    g_private = nullptr;
  });
}

}  // namespace birch::tests

namespace birch::tests {
namespace {
ui::MiniWindow* Mini() {
  const auto all = app::Shell::Get().mini_windows();
  return all.empty() || all.back()->destroyed() ? nullptr : all.back();
}
engine::Page* MiniPage() { return Mini() ? Mini()->page() : nullptr; }
}  // namespace

// BIRCH_TEST=leave_mini: a mini window has no sidebar for the card, so the
// question is Chromium's own dialog (the harness answers it with real keys);
// a page in it can fill the screen too.
BIRCH_TEST_SCENARIO(leave_mini) {
  Then("a mini window", [] { app::Shell::Get().OpenMini(Site("a") + "/page1.html"); });
  Do("it loads", [] {}, [] { return Settled(MiniPage()); }, 20000);
  EvalPageStep("fullscreen", MiniPage, "full",
               "document.documentElement.requestFullscreen().then(function(){return new Promise(function(r){"
               "setTimeout(function(){r(innerWidth===screen.width&&innerHeight===screen.height?'whole screen':'part')},900)})},String)",
               true);
  Hold("mini fullscreen");
  Then("filled", [] {
    Expect("leave", "a page in a mini window fills the screen", "whole screen", Value("full"));
    Mini()->PageFullscreen(false);
  });
  EvalPageStep("size after", MiniPage, "after",
               "new Promise(function(r){setTimeout(function(){r((innerWidth===screen.width?'whole':'part')+"
               "(document.fullscreenElement?' on':' off'))},900)})");
  EvalPageStep("typed into it", MiniPage, "d", kDirty, true);
  Then("close it", [] {
    Expect("leave", "and gives it back", "part off", Value("after"));
    platform::Log("leave: closing the mini window");
    Mini()->Close();
  });
  Hold("mini cancel");
  Then("cancelled", [] {
    Expect("leave", "Cancel keeps a mini window", "yes", YesNo(MiniPage() != nullptr));
    if (Mini()) Mini()->Close();
  });
  Sleep(1500);
  Then("again while it is asked", [] {
    if (Mini()) Mini()->Close();
  });
  Hold("mini leave");
  Do("Leave closes it", [] {}, [] { return Mini() == nullptr; }, 8000);
  Then("left", [] { Expect("leave", "Leave closes a mini window", "no", YesNo(Mini() != nullptr)); });
}

}  // namespace birch::tests
