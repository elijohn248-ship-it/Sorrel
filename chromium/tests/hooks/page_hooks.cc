// What a page can ask of its window. BIRCH_TEST=pagefull (the Fullscreen
// API), errorpage (Reload, Try Again, the address and the codes), pagemenu
// (rows for links, pictures and text), signin (HTTP Basic on the card) and
// ime (Enter while an input method is composing).
#include <chrono>
#include <cstdlib>
#include <memory>

#include "app/library_data.h"
#include "app/shell.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {
namespace {

ui::MainWindow* M() { return Main(); }
std::string g_first, g_before;
engine::EngineStats g_base;
bool Has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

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

const char kSize[] =
    "new Promise(function(r){setTimeout(function(){r((innerWidth===screen.width&&"
    "innerHeight===screen.height?'whole screen':'part')+' '+(document.fullscreenElement?'on':'off'))},900)})";
void Restored(const std::string& how) {
  EvalStep("size after " + how, M, "after " + how, kSize);
  Then("restored: " + how, [how] {
    Expect("pagefull", how + " ends it", "part off", Value("after " + how));
    Expect("pagefull", how + " brings the window back as it was", g_before, M()->LayoutForTest());
    Expect("pagefull", how + " shows the sidebar", "yes", YesNo(M()->sidebar_on_screen()));
  });
}

void Mouse(const std::string& type, int x, int y, const std::string& button) {
  CefRefPtr<CefDictionaryValue> p = CefDictionaryValue::Create();
  p->SetString("type", type);
  p->SetInt("x", x);
  p->SetInt("y", y);
  p->SetString("button", button);
  p->SetInt("clickCount", 1);
  if (engine::Page* page = SelectedPage(M())) {
    page->DevToolsForTest("Input.dispatchMouseEvent", p, [](bool, const std::string&) {});
  }
}
// A real click on the page, which then asks for fullscreen (a click made up
// by DevTools' userGesture counts only once per page).
void EnterFull(const std::string& key) {
  EvalStep("a click will ask for fullscreen", M, key + "-arm",
           "(window.asked='nothing',document.onclick=function(){document.documentElement.requestFullscreen()"
           ".then(function(){asked='ok'},function(e){asked=String(e)})},'armed')");
  Then("click", [] {
    Mouse("mousePressed", 200, 200, "left");
    Mouse("mouseReleased", 200, 200, "left");
  });
  EvalStep("its size", M, key, kSize);
  EvalStep("answer", M, key + "-ask", "window.asked");
  Then("asked", [key] { platform::Log("pagefull: " + key + " " + Value(key + "-ask") + ", " + Value(key)); });
}
// Right-clicks the page at (x, y) and waits for its menu's rows.
void MenuAt(const std::string& what, int x, int y, std::function<void(const std::string&)> check) {
  auto before = std::make_shared<int>(0);
  Do("right-click " + what,
     [x, y] {
       SelectedPage(M())->ForgetMenuForTest();
       Mouse("mousePressed", x, y, "right");
       Mouse("mouseReleased", x, y, "right");
     },
     [] { return !SelectedPage(M())->MenuForTest().empty(); }, 8000);
  Then("menu for " + what, [check, what] {
    platform::Log("pagemenu: " + what + ": " + SelectedPage(M())->MenuForTest());
    check(SelectedPage(M())->MenuForTest());
  });
}

const char kSignInCard[] =
    "(function(){var c=document.getElementById('ask-card');if(!c||c.hidden)return 'none';"
    "var g=function(i){return document.getElementById(i)};return g('ask-title').textContent+'|'+"
    "g('ask-body').textContent+'|'+(g('ask-user').hidden?'no fields':'fields')+'|'+"
    "g('ask-password').type+':'+g('ask-password').value+'|'+g('ask-note').textContent})";
void WaitCard(const std::string& name, const std::string& key, bool shown = true) {
  SidebarEvalStep(name, M, key,
                  std::string("new Promise(function(done){var n=0,s=") + kSignInCard +
                      ";(function go(){var t=s();if((t==='none')===" + (shown ? "true" : "false") +
                      "&&n++<80){setTimeout(go,100);return}done(t)})()})");
}
void TypeSignIn(const std::string& name, const std::string& password) {
  SidebarEvalStep("type " + name, M, "typed",
                  "(document.getElementById('ask-user').value=" + core::ui_channel::JsonQuote(name) +
                      ",document.getElementById('ask-password').value=" + core::ui_channel::JsonQuote(password) + ",'typed')");
  SidebarClickStep("Sign In", M, "signed", "#ask-allow");
}

}  // namespace

BIRCH_TEST_SCENARIO(pagefull) {
  const std::string a = Site("a") + "/page1.html";
  LoadStep("a page", M, a, [a](const std::string& u) { return u == a; });
  Then("before", [] {
    g_first = M()->selected_id().value_or("");
    g_before = M()->LayoutForTest();
    platform::Log("pagefull: before " + g_before);
  });
  EnterFull("full1");
  Then("filled", [] {
    Expect("pagefull", "the page may", "ok", Value("full1-ask"));
    Expect("pagefull", "it fills the screen", "whole screen on", Value("full1"));
    Expect("pagefull", "no sidebar over it", "no", YesNo(M()->sidebar_on_screen()));
  });
  Hold("fullscreen");
  Then("Esc", [] { Expect("pagefull", "Esc is the window's", "yes", YesNo(M()->HandleEscape())); });
  Restored("Esc");
  Hold("restored");
  EnterFull("full2");
  EvalStep("the page ends it", M, "exit", "document.exitFullscreen().then(function(){return 'ok'},String)");
  Restored("the page itself");
  EnterFull("full3");
  Then("a new tab", [] { M()->NewTab(Site("b") + "/page2.html", true); });
  Do("it loads", [] {}, [] { return Settled(SelectedPage(M())); }, 20000);
  Restored("another tab");
  Then("back", [] { M()->SelectTab(g_first); });
  Sleep(500);
  EnterFull("full4");
  LoadStep("leaving the page", M, Site("a") + "/page2.html",
           [](const std::string& u) { return EndsWith(u, "/page2.html"); });
  Restored("navigation");
  EnterFull("fullF11");
  Then("F11", [] { M()->RunCommand("window.fullscreen"); });
  Restored("F11");
  Then("entered each time", [] {
    Expect("pagefull", "it filled the screen every time", "whole screen on|whole screen on|whole screen on|whole screen on",
           Value("fullF11") + "|" + Value("full2") + "|" + Value("full3") + "|" + Value("full4"));
    M()->RunCommand("sidebar.toggle");
  });
  Sleep(900);
  Then("before, sidebar hidden", [] { g_before = M()->LayoutForTest(); });
  EnterFull("full5");
  Then("filled from a hidden sidebar", [] {
    Expect("pagefull", "it fills the screen with the sidebar hidden", "whole screen on", Value("full5"));
    M()->HandleEscape();
  });
  EvalStep("size after", M, "after5", kSize);
  Then("restored to hidden", [] {
    Expect("pagefull", "the hidden sidebar stays hidden", g_before, M()->LayoutForTest());
  });
}

BIRCH_TEST_SCENARIO(errorpage) {
  const std::string a = Site("a") + "/page1.html";
  const std::string flaky = Site("a") + "/flaky?key=one";
  const auto is_error = [](const std::string& u) { return StartsWith(u, "aureo://error/"); };
  LoadStep("a page", M, a, [a](const std::string& u) { return u == a; });
  // A tab behind it tells the fixture server when to start answering.
  Then("a second tab", [] {
    g_first = M()->selected_id().value_or("");
    g_before = M()->NewTab(Site("b") + "/page1.html", true);
  });
  Do("it loads", [] {}, [] { return Settled(M()->PageFor(g_before)); }, 20000);
  Then("back to the first", [] { M()->SelectTab(g_first); });
  const auto fix = [](const std::string& key) {
    EvalPageStep("the site comes back: " + key, [] { return M()->PageFor(g_before); }, "fix",
                 "fetch('" + Site("a") + "/flaky-fix?key=" + key + "').then(function(r){return r.text()},String)");
  };
  LoadStep("an address that fails", M, flaky, is_error);
  EvalStep("what it says", M, "text", "document.body.innerText");
  SidebarMatchesStep("errorpage", "the address box on an error page", M);
  Then("error page", [flaky] {
    platform::Log("errorpage: " + Value("text"));
    Expect("errorpage", "the address box keeps the site", "yes", YesNo(Has(M()->address_text(), "a.birch.test")));
    Expect("errorpage", "and the address for editing", flaky, M()->AddressForEditing());
    Expect("errorpage", "the page names the site and the error", "yes",
           YesNo(Has(Value("text"), "a.birch.test did not send any data.") &&
                 Has(Value("text"), "ERR_EMPTY_RESPONSE (-324)") && !Has(Value("text"), "m324")));
    Expect("errorpage", "and offers Try Again", "yes", YesNo(Has(Value("text"), "Try Again")));
    g_base = engine::Stats();
  });
  Hold("error");
  Then("reload while it still fails", [] { M()->Reload(); });
  Do("tried", [] {}, [] { return engine::Stats().error_retries == g_base.error_retries + 1; }, 8000);
  Sleep(2500);
  EvalStep("still the error", M, "text2", "document.body.innerText");
  Then("reload retried", [flaky] {
    Expect("errorpage", "Reload tries the address, and says so again", "yes",
           YesNo(Has(Value("text2"), "ERR_EMPTY_RESPONSE")));
    Expect("errorpage", "the address stays", flaky, M()->AddressForEditing());
  });
  fix("one");
  Sleep(800);
  EvalStep("Try Again", M, "click", "(document.getElementById('retry').click(),'clicked')", true);
  Do("it loads", [] {}, [flaky] { return SelectedPage(M())->committed_url() == flaky && Settled(SelectedPage(M())); }, 10000);
  EvalStep("the page", M, "text3", "document.body.innerText");
  Then("worked", [] {
    Expect("errorpage", "Try Again loads the page once it works", "WORKS-AGAIN", Value("text3"));
    M()->GoBack();
  });
  Do("Back", [] {}, [a] { return SelectedPage(M())->committed_url() == a && Settled(SelectedPage(M())); }, 10000);
  Then("history", [a] {
    Expect("errorpage", "Back goes to the page before, not to an error", a, SelectedPage(M())->committed_url());
  });

  // Reload once the site is back.
  LoadStep("another that fails", M, Site("a") + "/flaky?key=two", is_error);
  fix("two");
  Sleep(800);
  Then("reload", [] { M()->Reload(); });
  Do("it loads", [] {}, [] { return EndsWith(SelectedPage(M())->committed_url(), "key=two"); }, 10000);
  Then("reloaded", [] {
    Expect("errorpage", "Reload loads the page once it works", "yes",
           YesNo(EndsWith(SelectedPage(M())->committed_url(), "/flaky?key=two")));
  });

  // A refused connection has a readable code; Back leaves the error page.
  LoadStep("nobody listening", M, "http://a.birch.test:9/", is_error);
  EvalStep("what it says", M, "text4", "document.body.innerText");
  Then("refused", [] {
    platform::Log("errorpage: " + Value("text4"));
    Expect("errorpage", "a code people can look up", "yes", YesNo(Has(Value("text4"), "ERR_")));
    M()->GoBack();
  });
  Do("Back", [] {}, [] { return EndsWith(SelectedPage(M())->committed_url(), "key=two") && Settled(SelectedPage(M())); }, 10000);
  Then("back from the error", [] {
    Expect("errorpage", "Back leaves an error page", "yes",
           YesNo(EndsWith(SelectedPage(M())->committed_url(), "key=two")));
    g_base = engine::Stats();
  });
  EvalStep("a website tries the retry address", M, "forge", "(location.href='aureo://error/retry?n=abc','tried')");
  Sleep(1200);
  Then("forged", [] {
    Expect("errorpage", "a website can't use Try Again", "0 yes",
           std::to_string(engine::Stats().error_retries - g_base.error_retries) + " " +
               YesNo(EndsWith(SelectedPage(M())->committed_url(), "key=two")));
  });
}

BIRCH_TEST_SCENARIO(pagemenu) {
  const std::string url = Site("a") + "/menu.html";
  LoadStep("the page", M, url, [url](const std::string& u) { return u == url; });
  Then("remember it", [] { g_first = M()->selected_id().value_or(""); });
  Sleep(500);
  MenuAt("a link", 30, 28, [](const std::string& rows) {
    Expect("pagemenu", "a link's rows come first", "yes",
           YesNo(StartsWith(rows, "Open Link in New Tab|Copy Link|Download Linked File|")));
    Expect("pagemenu", "the usual rows stay", "yes", YesNo(Has(rows, "Back") && Has(rows, "Print")));
    Expect("pagemenu", "Copy Link", "yes", YesNo(SelectedPage(M())->ChooseMenuForTest("Copy Link")));
  });
  Sleep(700);
  Then("copied", [] { Expect("pagemenu", "it says so", "Link copied", M()->last_toast()); });
  MenuAt("a picture", 35, 75, [](const std::string& rows) {
    Expect("pagemenu", "a picture's rows", "yes",
           YesNo(StartsWith(rows, "Open Image in New Tab|Download Image|Copy Image Address|")));
    SelectedPage(M())->ChooseMenuForTest("Download Image");
  });
  Do("the picture downloads", [] {},
     [] { return core::FileExists(core::JoinPath(platform::DownloadsDir(), "icon.png")); }, 10000);
  Then("saved", [] {
    Expect("pagemenu", "Download Image saves it, no question asked", "yes 0",
           YesNo(core::FileExists(core::JoinPath(platform::DownloadsDir(), "icon.png"))) + " " +
               std::to_string(engine::Stats().asks_raised));
  });
  MenuAt("a picture that is a link", 35, 135, [](const std::string& rows) {
    Expect("pagemenu", "both kinds of rows", "yes",
           YesNo(Has(rows, "Open Link in New Tab") && Has(rows, "Open Image in New Tab")));
    SelectedPage(M())->ChooseMenuForTest("");
  });
  MenuAt("a mail link", 30, 188, [](const std::string& rows) {
    Expect("pagemenu", "a mail link is only copied", "yes",
           YesNo(StartsWith(rows, "Copy Link|") && !Has(rows, "New Tab")));
    SelectedPage(M())->ChooseMenuForTest("");
  });
  MenuAt("plain text", 30, 328, [](const std::string& rows) {
    Expect("pagemenu", "nothing extra elsewhere", "no", YesNo(Has(rows, "Link") || Has(rows, "Search")));
    SelectedPage(M())->ChooseMenuForTest("");
  });
  EvalStep("select words", M, "sel",
           "(getSelection().selectAllChildren(document.getElementById('words')),String(getSelection()))");
  MenuAt("selected words", 40, 230, [](const std::string& rows) {
    Expect("pagemenu", "search for the selection", "yes",
           YesNo(StartsWith(rows, "Search DuckDuckGo for \xE2\x80\x9Cpumpkins && squash\xE2\x80\x9D|")));
    SelectedPage(M())->ChooseMenuForTest("");
  });
  MenuAt("the link again", 30, 28, [](const std::string&) {
    SelectedPage(M())->ChooseMenuForTest("Open Link in New Tab");
  });
  Do("a tab opens", [] {}, [] { return M()->selected_id() != g_first && Settled(SelectedPage(M())); }, 15000);
  Then("opened", [] {
    Expect("pagemenu", "Open Link in New Tab", Site("a") + "/page2.html?x=1&y=2", SelectedPage(M())->committed_url());
  });
}

BIRCH_TEST_SCENARIO(signin) {
  const std::string url = Site("a") + "/auth/one";
  const std::string card = "Sign in to a.birch.test|The site says: \xE2\x80\x9C" "Bird <b>table</b>\xE2\x80\x9D|fields|password:|"
                           "Your password will be sent over an unencrypted connection.";
  Then("open it", [url] { M()->SubmitAddress(url, false); });
  WaitCard("asked", "card1");
  Hold("signin");
  Then("the card", [card] { Expect("signin", "the card, the realm as plain text", card, Value("card1")); });
  TypeSignIn("wren", "wrong");
  Sleep(600);
  WaitCard("asked again", "card2");
  Then("again", [] {
    Expect("signin", "a wrong password is said to be", "yes",
           YesNo(Has(Value("card2"), "That name or password was not accepted.") && Has(Value("card2"), "|password:|")));
  });
  TypeSignIn("wren", "nest-fixture");
  Do("signed in", [] {}, [url] { return SelectedPage(M())->committed_url() == url && Settled(SelectedPage(M())); }, 15000);
  EvalStep("the page", M, "text1", "document.body.innerText");
  WaitCard("card gone", "gone1", false);
  Then("in", [] {
    Expect("signin", "the right password signs in", "SIGNED-IN", Value("text1"));
    Expect("signin", "the card is gone", "none", Value("gone1"));
  });
  LoadStep("another page there", M, Site("a") + "/auth/two", [](const std::string& u) { return EndsWith(u, "/auth/two"); });
  EvalStep("it", M, "text2", "document.body.innerText");
  Then("not asked again", [] {
    Expect("signin", "the site doesn't ask twice in a session", "SIGNED-IN", Value("text2"));
    M()->SubmitAddress(Site("b") + "/auth/three", false);
  });
  WaitCard("another site asks", "card3");
  SidebarClickStep("Cancel", M, "cancel", "#ask-deny");
  Do("its own page", [] {}, [] { return EndsWith(SelectedPage(M())->committed_url(), "/auth/three") && Settled(SelectedPage(M())); }, 15000);
  EvalStep("it", M, "text3", "document.body.innerText");
  Then("cancelled", [] {
    Expect("signin", "another site needs its own", "yes", YesNo(StartsWith(Value("card3"), "Sign in to b.birch.test|")));
    Expect("signin", "Cancel shows the site's own page", "NOT-SIGNED-IN", Value("text3"));
    g_base = engine::Stats();
  });
  EvalStep("a picture from elsewhere wants one", M, "img",
           "new Promise(function(r){var i=new Image();i.onerror=i.onload=function(){r('done')};i.src='" +
               Site("c") + "/auth/pic'})");
  WaitCard("no card", "card4", false);
  Then("elsewhere refused", [] {
    Expect("signin", "a picture from another site can't ask", "none 0 1",
           Value("card4") + " " + std::to_string(engine::Stats().signins_asked - g_base.signins_asked) + " " +
               std::to_string(engine::Stats().signins_refused - g_base.signins_refused));
  });
}

BIRCH_TEST_SCENARIO(ime) {
  const std::string a = Site("a") + "/page1.html";
  LoadStep("a page", M, a, [a](const std::string& u) { return u == a; });
  // Enter as an input method sends it, then a plain one.
  const auto enter = [](const std::string& css, bool composing) {
    return "(function(){var i=document.querySelector('" + css + "');i.focus();i.value='birch.invalid/x';"
           "i.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true,isComposing:" +
           (composing ? "true" : "false") + "}));return i.value})()";
  };
  Then("open the bar", [] {
    g_before = M()->last_load_for_test();
    M()->RunCommand("tab.new");
  });
  Sleep(900);
  UiEvalStep("Enter in the bar while composing", [] { return M()->command_bar_page(); }, "bar", enter("input", true));
  Sleep(800);
  Then("bar still open", [] {
    Expect("ime", "the bar keeps what is being typed", "new", M()->command_bar_mode());
    Expect("ime", "and loads nothing", g_before, M()->last_load_for_test());
  });
  UiEvalStep("a plain Enter", [] { return M()->command_bar_page(); }, "bar2", enter("input", false));
  Sleep(800);
  Then("bar used", [] { Expect("ime", "a plain Enter acts", "yes", YesNo(M()->command_bar_mode() != "new")); });
}

}  // namespace birch::tests
