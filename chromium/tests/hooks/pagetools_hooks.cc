// The window's page tools (ui/page_tools.cc), sites with JavaScript off and
// the YouTube choices (engine/site_tweaks.h), spell check, and the "needs a
// smartcard or certificate" page. BIRCH_TEST=pagetools (BIRCH_PERSIST=1, with
// Google Translate and YouTube mapped to this computer) and clientcert.
#include <cstdlib>
#include <memory>

#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/spelling.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

const char kArea[] = "pagetools";
ui::MainWindow* M() { return Main(); }
bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Asks for a page's text box, then for the harness's real keys in it (Chromium
// only checks what a person types).
void TypeHere(std::function<ui::MainWindow*()> w, const std::string& key) {
  EvalStep("a text box", w, key,
           "(function(){var t=document.createElement('textarea');t.id='t';t.lang='en-US';t.style.cssText="
           "'position:fixed;left:40px;top:120px;width:600px;height:120px;font:28px sans-serif';"
           "document.body.appendChild(t);t.focus();t.oninput=function(){if(/it\\. $/.test(t.value))document.title='typed'};"
           "return document.activeElement.id})()", true);
  Then("type", [w, key] {
    const CefRect c = w()->cef_window()->GetClientAreaBoundsInScreen();
    CefPoint at(0, 0);
    SelectedPage(w())->view()->ConvertPointToWindow(at);
    platform::Log("pagetools: type " + key + " at " + std::to_string(c.x + at.x + 60) + "," +
                  std::to_string(c.y + at.y + 200));
  });
  Do("the harness typed", [] {}, [w] { return SelectedPage(w())->title() == "typed"; }, 20000);
  Sleep(1500);
}

// The rows of the right-click menu over the misspelt "speling" of TypeHere.
void SpellingMenu(std::function<ui::MainWindow*()> w, std::function<void(const std::string&)> check) {
  Do("right-click the wrong word",
     [w] {
       SelectedPage(w())->ForgetMenuForTest();
       for (const char* type : {"mousePressed", "mouseReleased"}) {
         CefRefPtr<CefDictionaryValue> p = CefDictionaryValue::Create();
         p->SetString("type", type);
         p->SetInt("x", 340);
         p->SetInt("y", 140);
         p->SetString("button", "right");
         p->SetInt("clickCount", 1);
         SelectedPage(w())->DevToolsForTest("Input.dispatchMouseEvent", p, [](bool, const std::string&) {});
       }
     },
     [w] { return !SelectedPage(w())->MenuForTest().empty(); }, 8000);
  Then("its rows", [w, check] {
    platform::Log("pagetools: menu " + SelectedPage(w())->MenuForTest());
    check("|" + SelectedPage(w())->MenuForTest() + "|");
    SelectedPage(w())->ChooseMenuForTest("");
  });
}

std::string At(const std::string& host, const std::string& path) {
  return "http://" + host + ":" + HttpPort() + path;
}
void MouseMove(int x, int y) {
  engine::Page* page = SelectedPage(M());
  if (!page) return;
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("type", "mouseMoved");
  params->SetInt("x", x);
  params->SetInt("y", y);
  page->DevToolsForTest("Input.dispatchMouseEvent", params, [](bool, const std::string&) {});
}
size_t Tabs(ui::MainWindow* w) { return w->sidebar_titles().size(); }
size_t Folders() {
  size_t n = 0;
  for (const core::SidebarRow& r : M()->store().SidebarRows(M()->store().CurrentSpace(M()->session()).id)) {
    n += r.kind == core::SidebarRow::Kind::kFolder;
  }
  return n;
}
// "ran" when the page's own script ran, "off" when it didn't. (DevTools can
// still read a page whose scripts are off.)
const char kRan[] = "typeof window.__birch_cache==='string'?'ran':'off'";
std::string Storage(const std::string& role) { return "/storage?role=" + role + "&nonce=n"; }
void Visit(const std::string& name, std::function<ui::MainWindow*()> w, const std::string& url) {
  LoadStep(name, w, url, [url](const std::string& u) { return u == url; });
  Sleep(500);
}
const char kSheets[] = "String(document.adoptedStyleSheets.length)";

}  // namespace

BIRCH_TEST_SCENARIO(pagetools) {
  auto count = std::make_shared<size_t>(0);
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  Visit("a page", M, Site("a") + "/page1.html");

  // ---- a link's address ----
  EvalStep("add a link", M, "add",
           "(function(){var a=document.createElement('a');a.href='http://bank.example@b.birch.test/inside?x=1';"
           "a.textContent='link';a.style.cssText='position:fixed;left:40px;top:40px;width:200px;height:40px;"
           "display:block;background:#ccc;z-index:9';document.body.appendChild(a);return 'ok'})()");
  Do("point at the link", [] { MouseMove(100, 60); }, [] { return !M()->link_pill_for_test().empty(); }, 5000);
  Then("the pill", [] {
    const std::string pill = M()->link_pill_for_test();
    Expect(kArea, "the link's real address shows, without the sign-in name", "http://b.birch.test/inside?x=1",
           pill.substr(0, pill.find('|')));
    platform::Log("pagetools: shot link");
  });
  Sleep(3500);
  Do("point away", [] { MouseMove(400, 400); }, [] { return M()->link_pill_for_test().empty(); }, 5000);
  Then("the pill went", [] { Expect(kArea, "the address leaves with the pointer", "", M()->link_pill_for_test()); });

  // ---- full screen ----
  Do("press F11", [] { M()->HandleStroke("f11"); }, [] { return M()->cef_window()->IsFullscreen(); }, 8000);
  Do("press F11 again", [] { M()->HandleStroke("f11"); }, [] { return !M()->cef_window()->IsFullscreen(); }, 8000);
  Then("full screen", [] { Expect(kArea, "F11 enters and leaves full screen", "no", YesNo(M()->cef_window()->IsFullscreen())); });

  // ---- New Folder and Edit Space Theme, with the sidebar hidden ----
  Then("hide the sidebar", [count] {
    M()->RunCommand("sidebar.toggle");
    *count = Folders();
  });
  Sleep(900);
  Do("folder.new", [] { M()->RunCommand("folder.new"); }, [count] { return Folders() == *count + 1; }, 8000);
  Then("theme.edit", [] { Expect(kArea, "theme.edit runs", "yes", YesNo(M()->RunCommand("theme.edit"))); });
  SidebarEvalStep("the theme editor", M, "editor",
                  "new Promise(function(done){var n=0;(function go(){var d=document.getElementById('space-editor');"
                  "if(!d.open&&n++<40){setTimeout(go,100);return}done(d.open?'open':'closed')})()})");
  Then("folder and theme", [count] {
    Expect(kArea, "folder.new made one folder", std::to_string(*count + 1), std::to_string(Folders()));
    Expect(kArea, "the theme editor is open in the revealed sidebar", "open", Value("editor"));
  });
  SidebarEvalStep("close the editor", M, "closed",
                  "(function(){document.getElementById('space-editor').close();return 'closed'})()");
  Sleep(400);
  Then("sidebar back", [] { M()->RunCommand("sidebar.toggle"); });

  // ---- Translate Page ----
  Then("a page only this computer has", [count] {
    *count = Tabs(M());
    Expect(kArea, "a local page is not sent to Google", "no", YesNo(M()->RunCommand("page.translate")));
    Expect(kArea, "...and says why", "Only public web pages can be translated", M()->last_toast());
    Expect(kArea, "...no tab was added", std::to_string(*count), std::to_string(Tabs(M())));
    app::Shell::Get().ChangeSettingBool("httpsFirst", false);
  });
  Visit("a public page", M, At("public-site.com", "/page1.html"));
  Do("translate it", [] { M()->RunCommand("page.translate"); }, [count] { return Tabs(M()) == *count + 1; }, 8000);
  Then("the translation tab", [] {
    const core::Item* item = M()->store().FindItem(M()->selected_id().value_or(""));
    Expect(kArea, "Google Translate opens with that page's address",
           "https://translate.google.com/translate?sl=auto&tl=en&u=http%3A%2F%2Fpublic-site.com%3A" + HttpPort() +
               "%2Fpage1.html",
           item && item->url ? *item->url : "none");
    M()->RunCommand("tab.close");
  });
  Sleep(800);

  // ---- spell check ----
  Visit("a page to write in", M, Site("a") + "/page1.html");
  TypeHere(M, "box");
  Then("spelling", [] {
    Expect(kArea, "the shipped dictionary is in place", "yes", YesNo(engine::SpellingReady()));
    platform::Log("pagetools: shot spelling");
  });
  Sleep(3000);

  SpellingMenu(M, [](const std::string& rows) {
    Expect(kArea, "right-click offers the right spelling and the dictionary", "yes yes",
           YesNo(Has(rows, "|spelling|")) + " " + YesNo(Has(rows, "ictionary")));
  });

  // ---- sites with JavaScript off ----
  Visit("before: a script site", M, Site("js") + Storage("jsa"));
  EvalStep("before", M, "js0", kRan);
  Then("turn it off", [] {
    app::Shell::Get().ChangeSettingList("scriptsBlockedSites", "js.birch.test", true);
    app::Shell::Get().ChangeSettingList("scriptsBlockedSites", "jsbare", true);
    app::Shell::Get().ChangeSettingList("scriptsBlockedSites", "jspriv", true);
  });
  Visit("off: the site", M, Site("js") + Storage("jsb"));
  EvalStep("off", M, "js1", kRan);
  Visit("off: another site", M, Site("other") + Storage("jsc"));
  EvalStep("other", M, "js2", kRan);
  Visit("off: a bare name", M, At("jsbare.example", Storage("jsd")));
  EvalStep("bare", M, "js3", kRan);
  Do("a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("a private page", [priv] { (*priv)->NewTab(At("jspriv.example", Storage("jse")), true); },
     [P] { return Settled(SelectedPage(P())); });
  Sleep(500);
  EvalStep("private", P, "js4", kRan);
  Do("a private page to write in", [P] { P()->NewTab(Site("other") + "/page1.html", true); },
     [P] { return Settled(SelectedPage(P())); });
  Sleep(500);
  TypeHere(P, "private box");
  SpellingMenu(P, [](const std::string& rows) {
    Expect(kArea, "a private window offers the spelling, never the dictionary", "yes no",
           YesNo(Has(rows, "|spelling|")) + " " + YesNo(Has(rows, "ictionary")));
  });
  Then("private refusals", [P] {
    Expect(kArea, "no folder in a private window", "no", YesNo(P()->RunCommand("folder.new")));
    Expect(kArea, "no theme in a private window", "no", YesNo(P()->RunCommand("theme.edit")));
    Expect(kArea, "no translation in a private window", "no", YesNo(P()->RunCommand("page.translate")));
    P()->Close();
  });
  Then("JavaScript on again", [] {
    app::Shell::Get().ChangeSettingList("scriptsBlockedSites", "js.birch.test", false);
  });
  Visit("on again", M, Site("js") + Storage("jsf"));
  EvalStep("on again", M, "js5", kRan);
  Then("scripts", [] {
    Expect(kArea, "before; off; another site; a bare name; private; on again", "ran|off|ran|off|off|ran",
           Value("js0") + "|" + Value("js1") + "|" + Value("js2") + "|" + Value("js3") + "|" + Value("js4") + "|" +
               Value("js5"));
  });

  // ---- YouTube ----
  const std::string yt = At("www.youtube-nocookie.com", "/page1.html");
  Visit("YouTube as set", M, yt);
  EvalStep("no hiding by default", M, "yt0", kSheets);
  EvalStep("a playing video and YouTube's question", M, "yt1",
           "(function(){var p=document.createElement('div');p.id='movie_player';var v=document.createElement('video');"
           "Object.defineProperty(v,'paused',{value:false});Object.defineProperty(v,'ended',{value:false});"
           "p.appendChild(v);document.body.appendChild(p);window._lact=1;"
           "var d=document.createElement('yt-confirm-dialog-renderer');d.innerHTML=\"<div id='confirm-button'><button>"
           "Yes</button></div>\";document.body.appendChild(d);window.__answered=0;"
           "d.querySelector('button').onclick=function(){window.__answered++};window.__ask=function(){"
           "d.dispatchEvent(new CustomEvent('yt-popup-opened',{bubbles:true,detail:d}))};window.__ask();"
           "return String(window.__answered)})()");
  Sleep(21000);  // the page's own 20 s heartbeat has noted the playing video
  EvalStep("nobody touched it for a minute", M, "yt2",
           "(function(){var now=Date.now;Date.now=function(){return now()+45000};window.__ask();"
           "return window.__answered+'|'+(window._lact>1)})()");
  Then("hide both", [] {
    app::Shell::Get().ChangeSettingBool("youtubeHideShorts", true);
    app::Shell::Get().ChangeSettingBool("youtubeHideSuggested", true);
  });
  Visit("YouTube with both hidden", M, At("www.youtube-nocookie.com", "/page2.html"));
  EvalStep("hiding", M, "yt3",
           "(function(){var e=document.createElement('ytd-reel-shelf-renderer'),s=document.createElement("
           "'ytd-watch-next-secondary-results-renderer');document.body.append(e,s);"
           "return getComputedStyle(e).display+'|'+getComputedStyle(s).display})()");
  Visit("another site", M, Site("a") + "/page2.html");
  EvalStep("not elsewhere", M, "yt4", kSheets);
  Then("YouTube", [] {
    Expect(kArea, "nothing is hidden by default", "0", Value("yt0"));
    Expect(kArea, "a question while someone is there is left to them", "0", Value("yt1"));
    Expect(kArea, "a question with nobody there is answered, and YouTube sees activity", "1|true", Value("yt2"));
    Expect(kArea, "Shorts and suggestions are hidden", "none|none", Value("yt3"));
    Expect(kArea, "other sites are untouched", "0", Value("yt4"));
  });

  // ---- developer tools, left open for the quit ----
  EvalStep("a session cookie", M, "login0",
           "(document.cookie='birchLogin=1; Path=/; SameSite=Lax',document.cookie.includes('birchLogin=1'))");
  Do("press F12", [] { M()->HandleStroke("f12"); },
     [] { return SelectedPage(M()) && SelectedPage(M())->HasDevTools(); }, 10000);
  Sleep(1500);  // its window is up
  Do("press F12 again", [] { M()->HandleStroke("f12"); },
     [] { return SelectedPage(M()) && !SelectedPage(M())->HasDevTools(); }, 10000);
  Sleep(1500);  // ...and gone
  EvalStep("the session cookie afterwards", M, "login1", "document.cookie.includes('birchLogin=1')");
  Do("Ctrl+Shift+I", [] { M()->HandleStroke("ctrl+shift+i"); },
     [] { return SelectedPage(M()) && SelectedPage(M())->HasDevTools(); }, 10000);
  Then("developer tools", [] {
    Expect(kArea, "closing them keeps session cookies", "true|true", Value("login0") + "|" + Value("login1"));
    Expect(kArea, "F12 opens and closes them; Ctrl+Shift+I opens them", "yes",
           YesNo(SelectedPage(M())->HasDevTools()));
    platform::Log("pagetools: shot devtools");
  });
  Sleep(4000);
}

BIRCH_TEST_SCENARIO(clientcert) {
  LoadStep("a site that wants a certificate", M,
           "https://card.birch.test:" + platform::Env("BIRCH_CARD_PORT") + "/page1.html",
           [](const std::string& u) { return StartsWith(u, "aureo://error"); });
  EvalStep("the page", M, "card", "document.body.dataset.birchError+'|'+document.querySelector('h1').textContent+'|'+"
           "/\\(-\\d+\\)$/.test(document.body.innerText.trim())");
  Then("clientcert", [] {
    Expect("clientcert", "the page names the reason", "clientcert|This site needs a smartcard or certificate|true",
           Value("card"));
    Expect("clientcert", "it is not reported as a bad certificate", "0",
           std::to_string(engine::Stats().certificate_errors));
    platform::Log("clientcert: hold");
  });
  Sleep(3500);
}

}  // namespace birch::tests
