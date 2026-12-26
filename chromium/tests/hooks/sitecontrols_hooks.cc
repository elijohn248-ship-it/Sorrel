// The sidebar's site controls (CLAUDE.md ▸ Chromium edition ▸ Navigation
// policy): the per-site "blocking off" toggle and the Clear Browsing Data card
// with Forget This Site, all driven through the sidebar page's own buttons
// (SidebarClickStep / SidebarEvalStep, so every click travels the UI channel).
// BIRCH_TEST=sitecontrols needs BIRCH_PERSIST=1 (uBlock Origin Lite and real
// cookies) and BIRCH_HOSTMAP=ad.doubleclick.net,www.google-analytics.com,
// siteb.example. run_tests.py ▸ test_sitecontrols also counts, from the
// fixture server's log, the ad/tracker requests that reached it: only those
// made while blocking was switched off for the page's own site.
#include <memory>

#include "app/shell.h"
#include "core/archive_history.h"
#include "core/codec.h"
#include "core/settings.h"
#include "engine/engine.h"
#include "engine/extensions/bundled.h"
#include "engine/extensions/site_blocking.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

std::string SiteB(const std::string& path) {
  return std::string("http://siteb.example:") + HttpPort() + path;
}

std::string FetchExpr(const std::string& host, const std::string& path) {
  return "fetch('http://" + host + ":" + HttpPort() + path +
         "',{cache:'no-store',mode:'no-cors'}).then(function(r){return 'loaded'},"
         "function(){return 'blocked'})";
}
const std::string off_label = "Blocking is off for birch.test. Turn on";
const std::string on_label = "Blocking is on for birch.test. Turn off";
const char kAd[] = "ad.doubleclick.net";
const char kAdPath[] = "/pagead/js/adsbygoogle.js";

bool Has(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

// The toggle's button text and its note once the button text starts with
// |starts| (up to 6 s), or what is there then.
std::string BlockUi(const std::string& starts) {
  return "new Promise(function(done){var n=0;(function go(){var b=document."
         "getElementById('site-block'),r=document.getElementById('site-controls');"
         "var t=b.textContent;if((r.hidden||t.indexOf(" +
         core::ui_channel::JsonQuote(starts) +
         ")!==0)&&n++<60){setTimeout(go,100);return}done((r.hidden?'hidden':t)+'|'+"
         "document.getElementById('site-note').textContent)})()})";
}

std::string SavedOff() {
  std::string text, error;
  core::Settings s;
  if (!core::ReadFileUtf8Path(
          core::JoinPath(platform::ProfileDir(), core::kSettingsFileName), &text) ||
      !core::DecodeSettings(text, &s, &error)) {
    return "unreadable";
  }
  std::string out;
  for (const std::string& site : s.blockingDisabledSites) out += (out.empty() ? "" : ",") + site;
  return out.empty() ? "none" : out;
}

void Visit(const std::string& name, std::function<ui::MainWindow*()> w, const std::string& url) {
  LoadStep(name, w, url, [url](const std::string& u) { return u == url; });
  Sleep(600);  // the page's script has run
}

// After the toggle reloads the page.
void Reloaded(std::function<ui::MainWindow*()> w) {
  Sleep(1500);
  Do("page reloaded", [] {}, [w] { return Settled(SelectedPage(w())); });
}

std::string Holds(const std::string& role, const std::string& nonce) {
  return "(document.cookie.indexOf('birch" + role + "_" + nonce +
         "=1')>=0?'cookie':'no-cookie')+'/'+(localStorage.getItem('birch" +
         role + "')==='" + nonce + "'?'storage':'no-storage')";
}

std::string ArchivePath() { return core::JoinPath(platform::ProfileDir(), "archive.json"); }

void SeedArchive() {
  const int64_t now = core::NowSeconds();
  std::vector<core::ArchivedTab> list;
  auto add = [&](const std::string& url, int64_t age) {
    core::ArchivedTab t;
    t.url = url;
    t.title = "t";
    t.space_id = "11111111-2222-3333-4444-555555555555";
    t.date = now - age;
    list.push_back(t);
  };
  add("http://a.birch.test/1", 30 * 60);
  add("http://www.siteb.example/2", 3 * 3600);
  add("http://a.birch.test/3", 2 * 86400);
  add("http://sub.siteb.example/4", 10 * 86400);
  add("http://a.birch.test/5", 40 * 86400);
  core::WriteFileAtomic(ArchivePath(), core::EncodeArchive(list));
}

std::string ArchiveLeft() {
  std::string text, error;
  std::vector<core::ArchivedTab> list;
  if (!core::ReadFileUtf8Path(ArchivePath(), &text)) return "missing";
  if (!core::DecodeArchive(text, &list, &error)) return "unreadable";
  std::string out;
  for (const auto& t : list) out += t.url.substr(t.url.size() - 1);
  return out.empty() ? "none" : out;
}

// Waits (up to 15 s) for the card's result line to be a finished one.
const char kResult[] =
    "new Promise(function(done){var n=0;(function go(){var r=document."
    "getElementById('clear-result');if((r.hidden||!/^(Cleared|Forgot)/.test("
    "r.textContent))&&n++<150){setTimeout(go,100);return}done(r.textContent)})()})";

// Sets the card's range and boxes as a person would, then clicks Clear Now.
std::string Choose(const std::string& range, bool history, bool site, bool cache) {
  auto b = [](bool v) { return std::string(v ? "true" : "false"); };
  return "(function(){function set(id,v){var e=document.getElementById(id);"
         "if(e.checked!==v){e.checked=v}e.dispatchEvent(new Event('change',{bubbles:true}))}"
         "var r=document.getElementById('clear-range');r.value=" +
         core::ui_channel::JsonQuote(range) +
         ";r.dispatchEvent(new Event('change',{bubbles:true}));set('clear-history'," + b(history) +
         ");set('clear-site-data'," + b(site) + ");set('clear-cache'," + b(cache) +
         ");return 'set'})()";
}

const char kCardShown[] =
    "new Promise(function(done){setTimeout(function(){done(String(!document."
    "getElementById('clear-card').hidden))},400)})";

}  // namespace

BIRCH_TEST_SCENARIO(sitecontrols) {
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  Sleep(4000);  // uBlock Origin Lite enables its rulesets at start

  // ---- private window: session only, built-in list ----
  Do("private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("private page", [priv] { (*priv)->NewTab(Site("a") + "/page1.html", true); },
     [P] { return Settled(SelectedPage(P())); });
  SidebarEvalStep("private: toggle shows blocking on", P, "p_on", BlockUi(on_label));
  EvalStep("private: ad blocked before", P, "p_ad0", FetchExpr(kAd, kAdPath));
  SidebarClickStep("private: turn blocking off from the sidebar", P, "p_click", "#site-block");
  Reloaded(P);
  SidebarEvalStep("private: toggle shows blocking off", P, "p_off", BlockUi(off_label));
  EvalStep("private: ad request reaches the page's network", P, "p_ad1", FetchExpr(kAd, kAdPath));
  Visit("private: another site", P, SiteB("/page1.html"));
  EvalStep("private: other site's ad request", P, "p_ad2", FetchExpr(kAd, kAdPath));
  SidebarEvalStep("private: other site shows blocking on", P, "p_other",
                  "new Promise(function(done){var n=0;(function go(){var b=document."
                  "getElementById('site-block');if(b.textContent.indexOf('siteb.example')<0&&n++<60)"
                  "{setTimeout(go,100);return}done(b.textContent)})()})");
  Visit("private: back to the first site", P, Site("a") + "/page1.html");
  EvalStep("private: still off for the first site", P, "p_ad3", FetchExpr(kAd, kAdPath));
  SidebarEvalStep("private: clear card not offered", P, "p_card",
                  "document.getElementById('clear-data').hidden+'|'+document.getElementById('clear-card').hidden");
  Then("private: ask for the card", [P] { P()->RunCommand("data.clear"); });
  SidebarEvalStep("private: shortcut opens nothing", P, "p_card2", kCardShown);
  Then("private window results", [] {
    Expect("sitecontrols", "private: toggle starts as on", on_label, Value("p_on").substr(0, on_label.size()));
    Expect("sitecontrols", "private: ad blocked before the toggle", "blocked", Value("p_ad0"));
    Expect("sitecontrols", "private: toggle reads off", off_label, Value("p_off").substr(0, off_label.size()));
    Expect("sitecontrols", "private: note says until you quit, not saved", "yes",
           YesNo(Has(Value("p_off"), "until you quit Aureo. Not saved.")));
    Expect("sitecontrols", "private: ad request loads with blocking off", "loaded", Value("p_ad1"));
    Expect("sitecontrols", "private: another site stays blocked", "blocked", Value("p_ad2"));
    Expect("sitecontrols", "private: another site's toggle says on", "yes",
           YesNo(Has(Value("p_other"), "Blocking is on for siteb.example")));
    Expect("sitecontrols", "private: first site still off in the session", "loaded", Value("p_ad3"));
    Expect("sitecontrols", "private: nothing saved to settings.json", "none", SavedOff());
    Expect("sitecontrols", "private: normal windows don't see it", "no",
           YesNo(engine::extensions::BlockingOffForHost(false, "a.birch.test")));
    Expect("sitecontrols", "private: built-in list let requests through", "yes",
           YesNo(engine::extensions::BuiltInExemptedCount() >= 2));
    Expect("sitecontrols", "private: no Clear Browsing Data entry or card", "true|true",
           Value("p_card"));
    Expect("sitecontrols", "private: Ctrl+Shift+Delete opens nothing", "false", Value("p_card2"));
  });
  SidebarClickStep("private: turn blocking back on", P, "p_click2", "#site-block");
  Reloaded(P);
  SidebarEvalStep("private: toggle shows on again", P, "p_on2", BlockUi(on_label));
  EvalStep("private: ad blocked again", P, "p_ad4", FetchExpr(kAd, kAdPath));
  Then("private back on", [] {
    Expect("sitecontrols", "private: toggle reads on again", on_label, Value("p_on2").substr(0, on_label.size()));
    Expect("sitecontrols", "private: blocked again", "blocked", Value("p_ad4"));
  });
  Then("close the private window", [P] { P()->Close(); });

  // ---- normal window: saved, and uBlock Origin Lite follows ----
  Visit("normal: fixture page", M, Site("a") + "/page1.html");
  SidebarEvalStep("normal: toggle shows blocking on", M, "n_on", BlockUi(on_label));
  EvalStep("normal: ad blocked (uBlock Origin Lite)", M, "n_ad0", FetchExpr(kAd, kAdPath));
  // Telling uBlock Origin Lite uses a hidden window. Closing it must not end
  // the sign-ins that last until quit (session cookies).
  EvalStep("normal: a session cookie", M, "n_login0",
           "(document.cookie='birchLogin=1; Path=/; SameSite=Lax',document.cookie.includes('birchLogin=1'))");
  SidebarClickStep("normal: turn blocking off from the sidebar", M, "n_click", "#site-block");
  Do("uBlock Origin Lite answered", [] {}, [] {
    return app::Shell::Get().settings().blockingSitesSync == "done" &&
           app::Shell::Get().settings().blockingDisabledSites.size() == 1;
  }, 45000);
  Reloaded(M);
  SidebarEvalStep("normal: toggle shows blocking off", M, "n_off", BlockUi(off_label));
  EvalStep("normal: ad request with the toggle off", M, "n_ad1", FetchExpr(kAd, kAdPath));
  Then("normal window results", [] {
    Expect("sitecontrols", "normal: toggle starts as on", on_label, Value("n_on").substr(0, on_label.size()));
    Expect("sitecontrols", "normal: ad blocked before", "blocked", Value("n_ad0"));
    Expect("sitecontrols", "normal: toggle reads off", off_label, Value("n_off").substr(0, off_label.size()));
    Expect("sitecontrols", "normal: saved in settings.json", "birch.test", SavedOff());
    Expect("sitecontrols", "normal: the note says only this site is off", "yes",
           YesNo(Has(Value("n_off"), "Off for this site only.")));
    Expect("sitecontrols", "normal: uBlock Origin Lite lets the request through", "loaded", Value("n_ad1"));
    Expect("sitecontrols", "normal: both lists are in step", "done",
           app::Shell::Get().settings().blockingSitesSync);
    Expect("sitecontrols", "normal: engine list has the site", "yes",
           YesNo(engine::extensions::BlockingOffForHost(false, "a.birch.test")));
  });

  SidebarClickStep("normal: turn blocking back on", M, "n_click2", "#site-block");
  Do("uBlock Origin Lite answered again", [] {}, [] {
    return app::Shell::Get().settings().blockingSitesSync == "done" &&
           app::Shell::Get().settings().blockingDisabledSites.empty();
  }, 45000);
  Reloaded(M);
  SidebarEvalStep("normal: toggle shows on again", M, "n_on2", BlockUi(on_label));
  EvalStep("normal: ad blocked again", M, "n_ad2", FetchExpr(kAd, kAdPath));
  Sleep(1500);  // Chromium's clean-up would follow the window's closing
  EvalStep("normal: the session cookie afterwards", M, "n_login1", "document.cookie.includes('birchLogin=1')");
  Then("normal back on", [] {
    Expect("sitecontrols", "normal: session cookies survive uBlock Origin Lite's sync", "true|true",
           Value("n_login0") + "|" + Value("n_login1"));
    Expect("sitecontrols", "normal: toggle reads on again", on_label, Value("n_on2").substr(0, on_label.size()));
    Expect("sitecontrols", "normal: uBlock Origin Lite blocks again", "blocked", Value("n_ad2"));
    Expect("sitecontrols", "normal: removed from settings.json", "none", SavedOff());
  });

  // ---- Clear Browsing Data card ----
  const std::string a_store = Site("a") + "/storage?role=a&nonce=n1";
  const std::string a_page = Site("a") + "/page1.html";
  const std::string b_store = SiteB("/storage?role=b&nonce=n2");
  const std::string b_page = SiteB("/page1.html");
  Visit("clear: site a storage page", M, a_store);
  Visit("clear: site b storage page", M, b_store);
  Visit("clear: site a page", M, a_page);
  EvalStep("clear: a holds", M, "c_a0", Holds("a", "n1"));
  Then("open the card with the shortcut's command", [] { M()->RunCommand("data.clear"); });
  SidebarEvalStep("clear: card shown", M, "c_card", kCardShown);
  SidebarEvalStep("clear: choose last hour, site data only", M, "c_set1",
                  Choose("hour", false, true, false));
  SidebarClickStep("clear: Clear Now", M, "c_click1", "#clear-run");
  SidebarEvalStep("clear: result line", M, "c_res1", kResult);
  Visit("clear: site a after last hour", M, a_page);
  EvalStep("clear: a after last hour", M, "c_a1", Holds("a", "n1"));
  Then("range results", [] {
    Expect("sitecontrols", "clear: card opens from the shortcut's command", "true", Value("c_card"));
    Expect("sitecontrols", "clear: result says cleared with cookies", "yes",
           YesNo(Has(Value("c_res1"), "Cleared: ") && Has(Value("c_res1"), "cookie")));
    Expect("sitecontrols", "clear: result says site storage was left alone for a range", "yes",
           YesNo(Has(Value("c_res1"), "Site storage") && Has(Value("c_res1"), "left alone")));
    Expect("sitecontrols", "clear: last hour removed the cookie but not site storage",
           "no-cookie/storage", Value("c_a1"));
  });
  Then("open the card again", [] { M()->RunCommand("data.clear"); });
  SidebarEvalStep("clear: choose all time, everything", M, "c_set2",
                  Choose("all", true, true, true));
  SidebarClickStep("clear: Clear Now (all)", M, "c_click2", "#clear-run");
  SidebarEvalStep("clear: result line (all)", M, "c_res2", kResult);
  Visit("clear: site a after all time", M, a_page);
  EvalStep("clear: a after all time", M, "c_a2", Holds("a", "n1"));
  Visit("clear: site b after all time", M, b_page);
  EvalStep("clear: b after all time", M, "c_b2", Holds("b", "n2"));
  Then("all-time results", [] {
    Expect("sitecontrols", "clear: all time result has storage and cache", "yes",
           YesNo(Has(Value("c_res2"), "storage cleared") && Has(Value("c_res2"), "cache emptied")));
    Expect("sitecontrols", "clear: all time says nothing was left alone", "no",
           YesNo(Has(Value("c_res2"), "left alone")));
    Expect("sitecontrols", "clear: all time cleared site a", "no-cookie/no-storage", Value("c_a2"));
    Expect("sitecontrols", "clear: all time cleared site b", "no-cookie/no-storage", Value("c_b2"));
  });

  // ---- Forget This Site, from the card ----
  Visit("forget: site a storage page", M, a_store);
  Visit("forget: site b storage page", M, b_store);
  Then("forget: seed archive", [] { SeedArchive(); });
  Visit("forget: site b page selected", M, b_page);
  EvalStep("forget: b holds", M, "f_b0", Holds("b", "n2"));
  Then("forget: open the card", [] { M()->RunCommand("data.clear"); });
  SidebarClickStep("forget: first click only arms it", M, "f_click1", "#clear-forget");
  SidebarEvalStep("forget: button asks again", M, "f_armed",
                  "document.getElementById('clear-forget').textContent");
  SidebarClickStep("forget: second click forgets", M, "f_click2", "#clear-forget");
  SidebarEvalStep("forget: result line", M, "f_res", kResult);
  Then("forget: look at the archive", [] {});
  Visit("forget: site a after", M, a_store);  // a's own data must survive
  Visit("forget: site a page", M, a_page);
  EvalStep("forget: a holds", M, "f_a1", Holds("a", "n1"));
  Visit("forget: site b page after", M, b_page);
  EvalStep("forget: b after", M, "f_b1", Holds("b", "n2"));
  Then("forget results", [] {
    Expect("sitecontrols", "forget: before, b holds its cookie and storage", "cookie/storage", Value("f_b0"));
    Expect("sitecontrols", "forget: first click asks to confirm", "Click again to forget siteb.example",
           Value("f_armed"));
    Expect("sitecontrols", "forget: result names the site and its archived tabs", "yes",
           // the 2 archived tabs plus the siteb pages visited this run (history records them now)
           YesNo(Has(Value("f_res"), "Forgot siteb.example: ") && !Has(Value("f_res"), "Forgot siteb.example: 0 ") &&
                 !Has(Value("f_res"), "Forgot siteb.example: 1 ") && Has(Value("f_res"), " history items")));
    Expect("sitecontrols", "forget: result says the whole cache was emptied", "yes",
           YesNo(Has(Value("f_res"), "whole cache was emptied")));
    Expect("sitecontrols", "forget: site a's archived tabs stay", "135", ArchiveLeft());
    Expect("sitecontrols", "forget: site a keeps its cookie and storage", "cookie/storage", Value("f_a1"));
    Expect("sitecontrols", "forget: site b's data is gone", "no-cookie/no-storage", Value("f_b1"));
  });
}

// The saved setting works where Aureo's built-in list runs in a normal window:
// a separate-login space. No BIRCH_PERSIST (as the sidebar scenario: space
// contexts are in memory); BIRCH_HOSTMAP=ad.doubleclick.net,siteb.example.
BIRCH_TEST_SCENARIO(sitecontrols_lab) {
  Sleep(1500);
  Visit("home: fixture page", M, Site("a") + "/page1.html");
  SidebarClickStep("home: turn blocking off", M, "h_click", "#site-block");
  Reloaded(M);
  SidebarEvalStep("home: toggle shows off", M, "h_off", BlockUi(off_label));
  Then("home result", [] {
    Expect("sitecontrols", "home: saved in settings.json", "birch.test", SavedOff());
  });
  Then("create a separate-login space", [] {
    core::ui_channel::Message create, edit;
    create.kind = edit.kind = core::ui_channel::Kind::kSidebarAction;
    create.name = edit.name = "sidebar.action";
    create.action = "space.create";
    create.text = "Lab";
    M()->SidebarAction(create);
    edit.action = "space.edit";
    edit.id = M()->session().current_space_id;
    edit.text = "Lab";
    edit.extra = R"({"icon":"🧪","colors":["#4265AD","#8CB5E4"],"angle":220,"grain":0.35,"brightness":0.4,"separateLogins":true})";
    M()->SidebarAction(edit);
  });
  Do("Lab tab", [] { M()->NewTab(Site("a") + "/page1.html", true); },
     [] { return Settled(SelectedPage(M())); });
  SidebarEvalStep("Lab: toggle already shows off", M, "l_off", BlockUi(off_label));
  EvalStep("Lab: ad request skips the built-in list", M, "l_ad1", FetchExpr(kAd, kAdPath));
  Visit("Lab: another site", M, SiteB("/page1.html"));
  EvalStep("Lab: other site's ad request", M, "l_ad2", FetchExpr(kAd, kAdPath));
  Visit("Lab: back", M, Site("a") + "/page1.html");
  SidebarClickStep("Lab: turn blocking on from the sidebar", M, "l_click", "#site-block");
  Reloaded(M);
  SidebarEvalStep("Lab: toggle shows on", M, "l_on", BlockUi(on_label));
  EvalStep("Lab: ad blocked again", M, "l_ad3", FetchExpr(kAd, kAdPath));
  Then("Lab results", [] {
    Expect("sitecontrols", "Lab: shows off from the saved setting", off_label, Value("l_off").substr(0, off_label.size()));
    Expect("sitecontrols", "Lab: note says only this site and the built-in list", "yes",
           YesNo(Has(Value("l_off"), "built-in list skips it")));
    Expect("sitecontrols", "Lab: ad request loads while off", "loaded", Value("l_ad1"));
    Expect("sitecontrols", "Lab: another site stays blocked", "blocked", Value("l_ad2"));
    Expect("sitecontrols", "Lab: turning it on removes it from settings.json", "none", SavedOff());
    Expect("sitecontrols", "Lab: toggle reads on", on_label, Value("l_on").substr(0, on_label.size()));
    Expect("sitecontrols", "Lab: ad blocked again", "blocked", Value("l_ad3"));
  });
}

}  // namespace birch::tests
