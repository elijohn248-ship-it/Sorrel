// BIRCH_TEST=favicons: site icons (the Mac's FaviconStore). A normal page's
// declared icon is fetched, saved in the profile and drawn in its sidebar
// row; an icon redirected to another origin is refused; a private window
// fetches nothing and draws only monograms; clearing the cache removes the
// saved icon and the row goes back to its monogram.
#include "tests/hooks/hooks.h"

#include "app/clear_data.h"
#include "app/shell.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {
ui::MainWindow* M() { return Main(); }
void Check(const std::string& what, bool ok) { Expect("favicons", what, "yes", YesNo(ok)); }
bool HasPart(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
std::string IconFile(const std::string& host) {
  return core::JoinPath(core::JoinPath(app::Shell::Get().profile_dir(), "favicons"), host + ".png");
}
// The selected row's icon in the sidebar: "img" (a site icon), "mono" or "none".
const char kSelectedIcon[] =
    "new Promise(function(done){var n=0;(function go(){"
    "var row=document.querySelector('#tabs li.tab.selected .row-icon');"
    "var k=row&&row.querySelector('img.favicon')?'img':row&&row.querySelector('.mono')?'mono':'none';"
    "if(k==='img'||++n>60)return done(k);setTimeout(go,100);})();})";
const char kSelectedIconNow[] =
    "(function(){var row=document.querySelector('#tabs li.tab.selected .row-icon');"
    "return row&&row.querySelector('img.favicon')?'img':row&&row.querySelector('.mono')?'mono':'none';})()";
}  // namespace

BIRCH_TEST_SCENARIO(favicons) {
  const std::string page = Site("icons") + "/icon.html";
  const std::string redirect = Site("iconredirect") + "/icon-redirect.html";
  auto fetched_before = std::make_shared<int>(0);

  Then("open a tab", [] { M()->NewTab("about:blank", true); });
  LoadStep("a page that declares an icon", M, page,
           [](const std::string& u) { return HasPart(u, "/icon.html"); });
  SidebarEvalStep("the row shows the site icon", M, "row-icon", kSelectedIcon, 12000);
  Then("the icon is fetched, saved and drawn", [] {
    Expect("favicons", "the selected row draws the site's icon", "img", Value("row-icon"));
    Expect("favicons", "the icon is saved in the profile", "yes",
           YesNo(core::FileExists(IconFile("icons.birch.test"))));
    Check("an icon was fetched", engine::Stats().icons_fetched >= 1);
  });

  LoadStep("a page whose icon redirects elsewhere", M, redirect,
           [](const std::string& u) { return HasPart(u, "/icon-redirect.html"); });
  Sleep(2500);
  SidebarEvalStep("the redirected icon's row", M, "redirect-icon", kSelectedIconNow);
  Then("a redirect to another origin is refused", [] {
    Expect("favicons", "the cross-origin redirect was refused", "yes",
           YesNo(engine::Stats().icon_redirects_refused >= 1));
    Expect("favicons", "no icon is saved for the redirecting site", "no",
           YesNo(core::FileExists(IconFile("iconredirect.birch.test"))));
    Expect("favicons", "nothing is saved for the other origin", "no",
           YesNo(core::FileExists(IconFile("elsewhere.birch.test"))));
    Expect("favicons", "its row keeps the monogram", "mono", Value("redirect-icon"));
  });

  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  Do("open a private window",
     [priv, fetched_before] {
       *fetched_before = engine::Stats().icons_fetched;
       *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate());
     },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("the private window loads the same page",
     [P, page] { P()->NewTab(page, true); },
     [P] { return Settled(SelectedPage(P())); }, 20000);
  Sleep(2500);
  SidebarEvalStep("the private row's icon", P, "private-icon", kSelectedIconNow);
  Then("a private window fetches and shows no icon", [P, fetched_before] {
    Expect("favicons", "private pages fetch no icon", std::to_string(*fetched_before),
           std::to_string(engine::Stats().icons_fetched));
    Expect("favicons", "the private row keeps its monogram", "mono", Value("private-icon"));
    P()->Close();
  });

  Do("clear the cache",
     [] {
       app::ClearRequest request;
       request.cache = true;
       app::ClearBrowsingData(request, [](const app::ClearReport&) {});
     },
     [] { return !core::FileExists(IconFile("icons.birch.test")); }, 10000);
  Then("clearing the cache removes saved icons", [] {
    Expect("favicons", "the saved icon is gone", "no", YesNo(core::FileExists(IconFile("icons.birch.test"))));
  });
}

}  // namespace birch::tests
