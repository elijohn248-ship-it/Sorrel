// The sidebar's "Open uBlock Origin Lite settings" button (CLAUDE.md ▸
// Chromium edition ▸ Site controls): clicked through the sidebar page's own
// button, it opens uBOL's own options page in a new normal tab. Checks: the
// committed address is chrome-extension://<uBOL id>/dashboard.html and the page
// rendered its UI (a fixed element read by DevTools), the address box shows the
// real extension address, the button is absent in a private window, and a web
// page that tries to navigate to that address (location, link, window.open)
// stays put. BIRCH_TEST=sitecontrols_ubol needs BIRCH_PERSIST=1 (extensions
// don't install in an in-memory profile).
#include <memory>

#include "app/shell.h"
#include "app/site_controls.h"
#include "engine/engine.h"
#include "engine/extensions/ubol_page.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

// Waits (up to 8 s) for uBOL's dashboard to have built its title and holds
// its fixed navigation element, then reports "<has nav>|<title non-empty>".
const char kDashboard[] =
    "new Promise(function(done){var n=0;(function go(){var nav=document."
    "getElementById('dashboard-nav');if((!nav||!document.title)&&n++<80)"
    "{setTimeout(go,100);return}done((nav?'nav':'no-nav')+'|'+(document.title?"
    "'title':'no-title')+'|'+location.protocol)})()})";

const char kUbolButton[] =
    "(function(){var b=document.getElementById('site-ubol');"
    "return b?(b.hidden?'hidden':'shown'):'missing'})()";

}  // namespace

BIRCH_TEST_SCENARIO(sitecontrols_ubol) {
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  const std::string page = Site("a") + "/page1.html";
  auto tabs = std::make_shared<size_t>(0);
  Sleep(4000);  // uBlock Origin Lite starts

  Do("uBOL is bundled and its address is known", [] {}, [] {
    return !engine::extensions::UbolSettingsUrl().empty();
  }, 1000);
  LoadStep("normal: fixture page", M, page, [page](const std::string& u) { return u == page; });
  Sleep(600);
  SidebarEvalStep("normal: button shown", M, "u_btn", kUbolButton);
  Then("remember the tab count", [tabs] { *tabs = M()->sidebar_titles().size(); });
  SidebarClickStep("normal: open uBOL's settings", M, "u_click", "#site-ubol");
  Do("uBOL's page committed in a new tab", [] {}, [] {
    engine::Page* p = SelectedPage(M());
    return Settled(p) && StartsWith(p->committed_url(), "chrome-extension://");
  }, 20000);
  EvalStep("uBOL's page rendered its UI", M, "u_dash", kDashboard);
  Sleep(800);
  Then("uBOL results", [tabs] {
    const std::string want = engine::extensions::UbolSettingsUrl();
    engine::Page* p = SelectedPage(M());
    Expect("sitecontrols-ubol", "committed address is uBOL's own settings page", want,
           p ? p->committed_url() : "none");
    Expect("sitecontrols-ubol", "the id is 32 letters a-p", "yes",
           YesNo(engine::extensions::UbolId().size() == 32));
    Expect("sitecontrols-ubol", "a new tab was added", "yes",
           YesNo(M()->sidebar_titles().size() == *tabs + 1));
    Expect("sitecontrols-ubol", "its fixed navigation element and title are there",
           "nav|title|chrome-extension:", Value("u_dash"));
    Expect("sitecontrols-ubol", "the address box shows the extension's real host (its id)",
           engine::extensions::UbolId(), M()->address_text());
    Expect("sitecontrols-ubol", "button shown in the normal window", "shown", Value("u_btn"));
  });
  SidebarEvalStep("extension tab: no toggle or button", M, "u_btn2", kUbolButton);
  Then("extension tab: button hidden", [] {
    Expect("sitecontrols-ubol", "an extension page has no site toggle button", "hidden",
           Value("u_btn2"));
  });

  // ---- a site switched off in uBOL's own settings reaches Aureo's list ----
  Do("the start-up exchange is done", [] {}, [] {
    return app::Shell::Get().settings().blockingSitesSync == "done";
  }, 45000);
  Then("a bare name only Aureo knows", [] { app::site_controls::EditSite("barename", true); });
  EvalStep("switch a site off in uBOL's own page", M, "u_set",
           "chrome.runtime.sendMessage({what:'setFilteringMode',hostname:'dash.example.org',level:0})"
           ".then(function(){return 'set'})", false, 45000);
  Then("Settings asks again", [] { app::site_controls::Exchange(); });
  Do("Aureo's list follows", [] {}, [] {
    return app::Shell::Get().settings().blockingDisabledSites.size() == 2;
  }, 45000);
  Then("check the list, then take the site out in Aureo", [] {
    const auto& off = app::Shell::Get().settings().blockingDisabledSites;
    Expect("sitecontrols-ubol", "uBOL's site joined; the bare name stayed", "barename|dash.example.org",
           off.size() == 2 ? off[0] + "|" + off[1] : "missing");
    app::site_controls::EditSite("dash.example.org", false);
    app::site_controls::EditSite("barename", false);
  });
  Do("uBOL took the removal", [] {}, [] {
    return app::Shell::Get().settings().blockingSitesSync == "done" &&
           app::Shell::Get().settings().blockingDisabledSites.empty();
  }, 45000);
  EvalStep("uBOL's own list", M, "u_none",
           "chrome.runtime.sendMessage({what:'getFilteringModeDetails'})"
           ".then(function(m){return 'none='+m.none.join(',')})", false, 45000);
  Then("both lists are empty", [] {
    Expect("sitecontrols-ubol", "uBOL's list lost the site too", "none=", Value("u_none"));
  });

  // ---- a web page can't navigate to it ----
  const std::string url = "chrome-extension://" + engine::extensions::UbolId() + "/dashboard.html";
  LoadStep("web page again", M, page, [page](const std::string& u) { return u == page; });
  Sleep(600);
  EvalStep("page sets location to uBOL's page", M, "u_nav",
           "(function(){location.href='" + url + "';return 'tried'})()");
  Sleep(1500);
  EvalStep("page clicks a link to it", M, "u_link",
           "(function(){var a=document.createElement('a');a.href='" + url +
           "';document.body.appendChild(a);a.click();return 'tried'})()",
           true);
  Sleep(1500);
  EvalStep("page opens it in a window", M, "u_open",
           "(function(){var w=window.open('" + url + "');return w?'opened':'null'})()", true);
  Sleep(1500);
  Then("web navigation results", [tabs] {
    engine::Page* p = SelectedPage(M());
    const std::string start = Site("a") + "/page1.html";
    Expect("sitecontrols-ubol", "the web page stays where it was", start,
           p ? p->committed_url() : "none");
    Expect("sitecontrols-ubol", "no extension page opened in another tab", "yes",
           YesNo(M()->sidebar_titles().size() == *tabs + 1));
  });

  // ---- private window: no button ----
  Do("private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("private page", [priv] { (*priv)->NewTab(Site("a") + "/page1.html", true); },
     [P] { return Settled(SelectedPage(P())); });
  Sleep(800);
  SidebarEvalStep("private: button", P, "u_priv", kUbolButton);
  Then("private results", [] {
    Expect("sitecontrols-ubol", "private window has no uBOL button", "hidden", Value("u_priv"));
  });
  Then("close the private window", [P] { P()->Close(); });
}

}  // namespace birch::tests
