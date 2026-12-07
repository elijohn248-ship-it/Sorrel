// Prompt 7 (cx-privacy-extensions) scenarios: the navigation policy.
// BIRCH_TEST=privacy checks HTTPS-first and Birch's "not secure" warning
// (S4, S5), tracking-parameter removal, refused main-frame data: (S12) and
// dialogs from hidden pages (S14). The upgradable test name
// nohttps.birch-fixture.example.com is mapped to the local fixture servers
// (engine/cef/app.cc, test runs only); its https side has the fixture's
// untrusted certificate, so every https attempt there fails, as on a site
// without https. tests/harness/run_tests.py ▸ test_privacy also checks
// from the server's log that no http request reached that host before
// Continue.
#include <memory>

#include "app/shell.h"
#include "core/model.h"
#include "engine/engine.h"
#include "engine/extensions/bundled.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

const char kNoHttpsHost[] = "nohttps.birch-fixture.example.com";

ui::MainWindow* M() {
  return Main();
}

std::string Committed() {
  engine::Page* p = SelectedPage(M());
  return p ? p->committed_url() : std::string();
}

std::string NoHttps(const std::string& path) {
  return std::string("http://") + kNoHttpsHost + path;
}

std::string TabAddress() {
  std::optional<std::string> sel = M()->selected_id();
  const core::Item* item = sel ? M()->store().FindItem(*sel) : nullptr;
  return item && item->url ? *item->url : std::string();
}

bool IsWarning(const std::string& u) {
  return StartsWith(u, "birch://insecure/");
}

// Loads |url| (as if typed) and waits |ms|; for loads that must not commit.
void LoadAndWait(const std::string& name, std::function<std::string()> url,
                 int ms) {
  Then(name, [url] {
    if (engine::Page* p = SelectedPage(M())) {
      p->Load(url());
    }
  });
  Sleep(ms);
}

std::string g_continue_href;
std::string g_first_tab, g_hidden_tab;
int g_warnings_before = 0;

}  // namespace

BIRCH_TEST_SCENARIO(privacy) {
  const std::string a = Site("a") + "/page1.html";

  // Local names and explicit ports are never upgraded.
  LoadStep("plain http fixture", M, a,
           [a](const std::string& u) { return u == a; });
  Then("not upgraded", [a] {
    Expect("https-first", ".test host on its own port stays http", a,
           Committed());
    Expect("https-first", "no upgrade for it", "0",
           std::to_string(engine::Stats().https_upgrades));
  });

  // An upgradable http address is tried over https first; that fails, so
  // Birch's warning shows under the http address.
  LoadStep("upgradable http address", M, NoHttps("/page2.html"), IsWarning);
  EvalStep("warning page", M, "warn",
           "document.body.dataset.birchInsecure+'|'+"
           "!!document.getElementById('back')+'|'+"
           "document.getElementById('continue').textContent");
  EvalStep("continue address", M, "cont",
           "document.getElementById('continue').href");
  Then("warning", [] {
    const engine::EngineStats& s = engine::Stats();
    Expect("https-first", "tried https first", "yes",
           YesNo(s.https_upgrades >= 1));
    Expect("https-first", "warning shown", "yes",
           YesNo(s.insecure_warnings >= 1));
    Expect("https-first", "warning names the host",
           std::string(kNoHttpsHost) + "|true|Continue to " + kNoHttpsHost,
           Value("warn"));
    Expect("https-first", "tab keeps the http address",
           NoHttps("/page2.html"), TabAddress());
    Expect("https-first", "address box shows the http host", "yes",
           YesNo(M()->address_text().find(kNoHttpsHost) != std::string::npos));
    Expect("https-first", "address box marks it not secure", "yes",
           YesNo(M()->not_secure_shown()));
    g_continue_href = Value("cont");
    Expect("https-first", "continue is Birch's own address", "yes",
           YesNo(StartsWith(g_continue_href, "birch://insecure/continue?n=")));
  });

  // A stale Continue (the warning is no longer showing) does nothing, even
  // typed straight into the page.
  LoadStep("leave the warning", M, a,
           [a](const std::string& u) { return u == a; });
  LoadAndWait("stale continue", [] { return g_continue_href; }, 2000);
  Then("stale continue refused", [a] {
    Expect("https-first", "stale continue refused", "yes",
           YesNo(engine::Stats().insecure_actions_refused >= 1));
    Expect("https-first", "still on the fixture", a, Committed());
    Expect("https-first", "nothing allowed", "0",
           std::to_string(engine::Stats().insecure_continues));
  });
  // A web page can't reach it either (birch:// is display-isolated).
  EvalStep("page navigates to continue", M, "forge",
           "(location.href='birch://insecure/continue?n=0',"
           "'sent')", true);
  Sleep(2000);
  Then("page cannot continue", [a] {
    Expect("https-first", "web page stays put", a, Committed());
    Expect("https-first", "still nothing allowed", "0",
           std::to_string(engine::Stats().insecure_continues));
  });

  // Go Back returns to the page before the attempt.
  LoadStep("warning again", M, NoHttps("/page2.html"), IsWarning);
  EvalStep("press go back", M, "back",
           "(document.getElementById('back').click(),'clicked')", true);
  Do("back on the fixture", [] {},
     [a] {
       engine::Page* p = SelectedPage(M());
       return Settled(p) && p->committed_url() == a;
     },
     20000);
  Then("go back", [a] {
    Expect("https-first", "go back reaches the page before", a, Committed());
  });

  // Continue works once from the real warning, for that host until quit.
  LoadStep("warning for continue", M, NoHttps("/page2.html"), IsWarning);
  Then("count warnings", [] {
    g_warnings_before = engine::Stats().insecure_warnings;
  });
  EvalStep("press continue", M, "go",
           "(document.getElementById('continue').click(),'clicked')", true);
  Do("http page loads", [] {},
     [] {
       engine::Page* p = SelectedPage(M());
       return Settled(p) && p->committed_url() == NoHttps("/page2.html");
     },
     20000);
  EvalStep("http page content", M, "title", "document.title");
  Then("continue", [] {
    Expect("https-first", "continue allowed once", "1",
           std::to_string(engine::Stats().insecure_continues));
    Expect("https-first", "the http page itself", "Birch fixture page 2",
           Value("title"));
  });
  LoadStep("same host again", M, NoHttps("/page1.html"),
           [](const std::string& u) { return u == NoHttps("/page1.html"); });
  Then("allowed until quit", [] {
    Expect("https-first", "no second warning for that host", "yes",
           YesNo(engine::Stats().insecure_warnings == g_warnings_before));
  });

  // Tracking parameters are removed before the page loads.
  LoadStep("tracking parameters", M, a + "?utm_source=x&id=5&fbclid=1",
           [a](const std::string& u) { return StartsWith(u, a); });
  Then("cleaned", [a] {
    Expect("clean-urls", "tracking parameters removed", a + "?id=5",
           Committed());
  });

  // Main-frame data: never loads, typed or from the page.
  LoadAndWait("typed data address",
              [] { return std::string("data:text/html,<title>data</title>"); },
              2000);
  EvalStep("page navigates to data", M, "data",
           "(location.href='data:text/html,<title>data</title>','sent')",
           true);
  Sleep(2000);
  Then("data refused", [a] {
    Expect("data", "page stays put", a + "?id=5", Committed());
    Expect("data", "Birch refused it", "yes",
           YesNo(engine::Stats().data_navigations_blocked >= 1));
  });

  // Dialogs from a page that isn't on screen return at once.
  Then("open a second tab", [] {
    g_first_tab = M()->selected_id().value_or("");
    g_hidden_tab = M()->NewTab(Site("b") + "/page1.html", true);
  });
  Do("second tab loads", [] {},
     [] {
       engine::Page* p = M()->PageFor(g_hidden_tab);
       return Settled(p);
     },
     20000);
  Then("back to the first tab", [] { M()->SelectTab(g_first_tab); });
  Sleep(500);
  EvalPageStep("dialogs in the hidden tab",
               [] { return M()->PageFor(g_hidden_tab); }, "dialogs",
               "(function(){var t=Date.now();alert('a');var c=confirm('b');"
               "var p=prompt('c','d');return String(c)+'|'+String(p)+'|'+"
               "(Date.now()-t<3000)})()");
  Then("hidden dialogs", [] {
    Expect("dialog", "hidden tab's dialogs answered Cancel", "false|null|true",
           Value("dialogs"));
    Expect("dialog", "Birch cancelled them", "yes",
           YesNo(engine::Stats().hidden_dialogs_cancelled >= 3));
  });
}

// Built-in blocking (S7): the bundled uBlock Origin Lite blocks ad and
// tracker hosts from its default lists. Needs BIRCH_PERSIST=1 (Chromium
// installs no extension in an in-memory profile) and BIRCH_HOSTMAP mapping
// ad.doubleclick.net and www.google-analytics.com to the fixture server;
// run_tests.py ▸ test_blocking checks from the server's log that neither
// was ever requested.
namespace {
std::string FetchExpr(const std::string& host, const std::string& path) {
  return "fetch('http://" + host + ":" + HttpPort() + path +
         "',{cache:'no-store',mode:'no-cors'}).then(function(r){return 'loaded'},"
         "function(){return 'blocked'})";
}
}  // namespace

BIRCH_TEST_SCENARIO(blocking) {
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  Sleep(4000);  // the extension enables its rulesets at start
  LoadStep("fixture page", M, Site("a") + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  EvalStep("ad request", M, "ad",
           FetchExpr("ad.doubleclick.net", "/pagead/js/adsbygoogle.js"));
  EvalStep("tracker request", M, "tracker",
           FetchExpr("www.google-analytics.com", "/collect"));
  EvalStep("ordinary request", M, "plain",
           FetchExpr("a.birch.test", "/page2.html"));
  EvalStep("cookie notice host when setting is off", M, "cookie_off",
           FetchExpr("9jdq2a.poco.de", "/page2.html"));
  Then("normal window", [] {
    Expect("blocking", "ad host blocked", "blocked", Value("ad"));
    Expect("blocking", "tracker host blocked", "blocked", Value("tracker"));
    Expect("blocking", "ordinary request loads", "loaded", Value("plain"));
    Expect("blocking", "cookie-notice host loads while blockCookieNotices is off",
           "loaded", Value("cookie_off"));
  });
  Do("private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("private page", [priv] { (*priv)->NewTab(Site("b") + "/page1.html", true); },
     [P] { return Settled(SelectedPage(P())); });
  EvalStep("private ad request", P, "pad",
           FetchExpr("ad.doubleclick.net", "/pagead/js/adsbygoogle.js"));
  EvalStep("private ordinary request", P, "pplain",
           FetchExpr("b.birch.test", "/page2.html"));
  EvalStep("private cookie-notice host when off", P, "pcookie_off",
           FetchExpr("9jdq2a.poco.de", "/page2.html"));
  Then("private window", [] {
    Expect("blocking", "private ad host blocked", "blocked", Value("pad"));
    Expect("blocking", "private ordinary request loads", "loaded",
           Value("pplain"));
    Expect("blocking", "private cookie-notice host loads while off", "loaded",
           Value("pcookie_off"));
    Expect("blocking", "Birch's built-in list did it", "yes",
           YesNo(engine::extensions::BuiltInBlockedCount() >= 1));
    Expect("blocking", "built-in list has thousands of domains", "yes",
           YesNo(engine::extensions::BuiltInListSize() > 10000));
  });
  Do("turn hide cookie notices on",
     [] { app::Shell::Get().ChangeSettingBool("blockCookieNotices", true); },
     [] { return !engine::extensions::CookieNoticeSyncBusy(); }, 15000);
  Sleep(400);
  EvalStep("cookie-notice host blocked in normal window when on", M, "cookie_on",
           FetchExpr("9jdq2a.poco.de", "/page2.html"));
  EvalStep("cookie-notice host blocked in private window when on", P, "pcookie_on",
           FetchExpr("9jdq2a.poco.de", "/page2.html"));
  Then("cookie notices on results", [] {
    Expect("blocking", "uBOL annoyances-cookies blocks 9jdq2a.poco.de when on",
           "blocked", Value("cookie_on"));
    Expect("blocking", "built-in cookie list blocks 9jdq2a.poco.de in private window",
           "blocked", Value("pcookie_on"));
  });
  Do("turn hide cookie notices back off",
     [] { app::Shell::Get().ChangeSettingBool("blockCookieNotices", false); },
     [] { return !engine::extensions::CookieNoticeSyncBusy(); }, 15000);
  Sleep(400);
  EvalStep("cookie-notice host loads again after turning off", M, "cookie_back_off",
           FetchExpr("9jdq2a.poco.de", "/page2.html"));
  Then("cookie notices off again", [P] {
    Expect("blocking", "9jdq2a.poco.de loads again when blockCookieNotices is off",
           "loaded", Value("cookie_back_off"));
    P()->Close();
  });
}

}  // namespace birch::tests
