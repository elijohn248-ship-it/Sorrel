// BIRCH_TEST=downloadfx (needs BIRCH_DOWNLOADS): the Mac's download feedback
// (DownloadFlight.swift, DownloadsPreview): the file icon flies from the click
// to the Library button, the strip / ring wait for it, a hidden sidebar gets
// the capsule, resting on the button lists the newest downloads, and
// downloads.show opens the folder.
//  * flight: starts at the click point, ends on the Library button (the
//    estimate is compared with the button's real place), the strip and the
//    ring leave the download out until it lands, then its row appears;
//  * Reduce Motion: no flight, the row is there at once;
//  * capsule: shown over the page's bottom left while the sidebar is hidden,
//    with the running row, gone again when the sidebar returns; the icon
//    lands inside it;
//  * preview: after the 0.45 s rest, newest first, a click cancels it, a
//    private download is never in a normal window's list (and the private
//    window's list holds only its own);
//  * downloads.show asks for the Downloads folder.
// The harness takes the screenshots at the "downloadfx: ... screenshot" lines.
#include <algorithm>
#include <cstdlib>
#include <memory>

#include "app/library_data.h"
#include "app/shell.h"
#include "core/downloads.h"
#include "core/ui_channel.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }
using WindowRef = std::shared_ptr<CefRefPtr<ui::MainWindow>>;

std::string Url(const std::string& path) { return Site("fx") + path; }

std::string Poll(const std::string& cond, const std::string& result, int tries = 80) {
  return "new Promise(function(done){var n=0;(function go(){var ok=false;try{ok=!!(" + cond +
         ")}catch(e){}if(!ok&&n++<" + std::to_string(tries) + "){setTimeout(go,100);return}"
         "try{done(String(" + result + "))}catch(e){done('error')}})()})";
}

bool Done(const std::string& name, bool is_private = false) {
  for (const auto& r : app::library::Downloads().Visible(is_private)) {
    if (r.name == name) return r.state == core::DownloadRecord::State::kDone;
  }
  return false;
}

bool Near(const std::string& value, int x, int y, int slack) {
  const size_t comma = value.find(',');
  if (comma == std::string::npos) return false;
  const int vx = std::atoi(value.c_str()), vy = std::atoi(value.c_str() + comma + 1);
  return std::abs(vx - x) <= slack && std::abs(vy - y) <= slack;
}

ui::DownloadFx* Fx() { return M()->download_fx(); }

const char* kTitles =
    "[].map.call(document.querySelectorAll('#preview-rows .lib-title'),function(t){return t.textContent}).join(',')";

}  // namespace

BIRCH_TEST_SCENARIO(downloadfx) {
  WindowRef priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto privw = [priv] { return priv->get(); };
  const std::string page1 = Url("/page1.html");

  LoadStep("open a page", M, page1, [page1](const std::string& u) { return u == page1; });

  // ---- the flight to the Library button --------------------------------------------------------
  Then("the click point", [] { M()->SetFlightStartForTest(CefPoint(520, 380)); });
  Do("start a slow download", [] { SelectedPage(M())->Load(Url("/slowdownload/fx-a.pdf")); },
     [] { return Fx() && Fx()->flights_started() == 1; }, 20000);
  Then("the icon is in the air", [] {
    Expect("downloadfx", "the icon is drawn see-through (natively where pages cannot be)", "yes",
           YesNo(Fx()->flight_native() != engine::UiPage::CanBeTransparent()));
    Expect("downloadfx", "the icon is flying", "yes", YesNo(Fx()->flying() && !Fx()->FlightBoundsForTest().empty()));
    Expect("downloadfx", "the app waits for it (1 download in flight)", "1", std::to_string(M()->fx_inflight_count()));
    Expect("downloadfx", "it starts at the click point", "yes",
           YesNo(Fx()->StartPointForTest().x == 520 && Fx()->StartPointForTest().y == 380));
    const CefPoint end = Fx()->LandingPointForTest(), lib = M()->LibraryButtonPointForTest();
    Expect("downloadfx", "it flies to the Library button", "yes", YesNo(end.x == lib.x && end.y == lib.y));
  });
  SidebarEvalStep("strip and ring leave it out until it lands", M, "fx-wait",
                  "document.getElementById('downloads-strip').hidden+':'+document.getElementById('library-button').dataset.running");
  Then("check the strip while it flies", [] {
    Expect("downloadfx", "no strip row and no ring while the icon is in the air", "true:0", Value("fx-wait"));
  });
  Do("the icon lands", [] {}, [] { return Fx()->flights_landed() == 1; }, 5000);
  SidebarEvalStep("the row appears after landing", M, "fx-row",
                  Poll("document.querySelectorAll('#downloads-strip .strip-row').length===1",
                       "document.querySelectorAll('#downloads-strip .strip-row').length+':'+document.getElementById('library-button').dataset.running"));
  Then("check the row", [] {
    Expect("downloadfx", "after landing the strip row and the ring are there", "1:1", Value("fx-row"));
    Expect("downloadfx", "the flight is over", "yes", YesNo(!Fx()->flying() && M()->fx_inflight_count() == 0));
  });
  // The strip's bar while the download runs: one fill, never rebuilt, gliding.
  SidebarEvalStep("the bar between updates", M, "fx-bar",
                  "new Promise(function(done){var bar=function(){return document.querySelector('#downloads-strip .bar-fill')};"
                  "var first=bar(),n=0,changes=0,p=first&&first.style.getPropertyValue('--p');(function go(){var now=bar();"
                  "if(now&&now.style.getPropertyValue('--p')!==p){changes++;p=now.style.getPropertyValue('--p')}"
                  "if(n++<30&&changes<2){setTimeout(go,100);return}"
                  "done((first!==null&&now===first)+':'+(changes>0)+':'+(getComputedStyle(first).transitionDuration!=='0s'))})()})");
  Then("check the bar", [] {
    Expect("downloadfx", "the progress bar keeps its fill between updates, so it glides", "true:true:true", Value("fx-bar"));
  });
  SidebarEvalStep("the Library button after landing", M, "fx-held",
                  "new Promise(function(done){setTimeout(function(){done(String(document.getElementById('library-button').getAnimations()"
                  ".filter(function(a){return !(a instanceof CSSTransition)}).length))},700)})");
  Then("check the button", [] {
    Expect("downloadfx", "the landing leaves nothing on the Library button (it can still give when pressed)", "0",
           Value("fx-held"));
  });
  SidebarEvalStep("where the Library button really is", M, "fx-btn",
                  "(function(){var r=document.getElementById('library-button').getBoundingClientRect();"
                  "return Math.round(r.left+r.width/2)+','+Math.round(r.top+r.height/2)})()");
  Then("the landing point matches the button", [] {
    const CefRect o = M()->sidebar_overlay_bounds();
    const CefPoint lib = M()->LibraryButtonPointForTest();
    // The page is as wide as the overlay while pinned, so page x/y add the overlay's origin.
    Expect("downloadfx", "the estimate is within 3 px of the button's centre", "yes",
           YesNo(Near(Value("fx-btn"), lib.x - o.x, lib.y - o.y, 3)));
  });

  // ---- mid-flight screenshot -------------------------------------------------------------------------
  Then("hold the next flight half way", [] { ui::motion::HoldForTest(0.5); });
  Do("start another download", [] { SelectedPage(M())->Load(Url("/slowdownload/fx-b.pdf")); },
     [] { return Fx()->flights_started() == 2; }, 20000);
  Sleep(900);
  Then("the held icon is over the page", [] {
    const std::string b = Fx()->FlightBoundsForTest();
    const CefPoint s = Fx()->StartPointForTest(), e = Fx()->LandingPointForTest();
    Expect("downloadfx", "held mid-flight: the overlay is in the air", "yes", YesNo(!b.empty()));
    const int x = std::atoi(b.c_str()) + ui::DownloadFx::kSpriteSize / 2;
    Expect("downloadfx", "its x is between the click and the button", "yes",
           YesNo(x > std::min(s.x, e.x) && x < std::max(s.x, e.x)));
    platform::Log("downloadfx: flight screenshot");
  });
  Sleep(4500);
  Then("let it go", [] { ui::motion::ReleaseForTest(); });
  Do("it lands", [] {}, [] { return Fx()->flights_landed() == 2 && !Fx()->flying(); }, 8000);
  Do("both finish", [] {}, [] { return Done("fx-a.pdf") && Done("fx-b.pdf"); }, 60000);

  // ---- Reduce Motion ----------------------------------------------------------------------------------
  Then("Reduce Motion on", [] { ui::motion::ForceReducedForTest(1); });
  Do("start a download with Reduce Motion", [] { SelectedPage(M())->Load(Url("/slowdownload/fx-c.pdf")); },
     [] { return Fx()->flights_started() == 3; }, 20000);
  Then("no flight", [] {
    Expect("downloadfx", "Reduce Motion: it lands at once, nothing flies", "yes",
           YesNo(Fx()->flights_landed() == 3 && !Fx()->flying() && Fx()->FlightBoundsForTest().empty() &&
                 M()->fx_inflight_count() == 0));
    ui::motion::ForceReducedForTest(-1);
  });
  SidebarEvalStep("the row is simply there", M, "fx-reduced",
                  Poll("document.querySelectorAll('#downloads-strip .strip-row').length>=1",
                       "document.querySelectorAll('#downloads-strip .strip-row').length>=1"));
  Then("check the reduced row", [] {
    Expect("downloadfx", "Reduce Motion: the strip row shows", "true", Value("fx-reduced"));
  });
  Do("it finishes", [] {}, [] { return Done("fx-c.pdf"); }, 60000);
  Sleep(4500);  // the strip row lingers, then goes

  // ---- the capsule -----------------------------------------------------------------------------------------
  Then("hide the sidebar", [] { M()->RunCommand("sidebar.toggle"); });
  Do("it is hidden", [] {}, [] { return M()->sidebar_mode() == "hidden"; }, 8000);
  Sleep(600);
  Do("download with the sidebar hidden", [] { SelectedPage(M())->Load(Url("/slowdownload/fx-d.pdf")); },
     [] { return Fx()->flights_started() == 4; }, 20000);
  Then("it flies to the capsule's first row", [] {
    const CefPoint end = Fx()->LandingPointForTest();
    Expect("downloadfx", "the sidebar is hidden: the landing is over the page's bottom left", "yes",
           YesNo(end.x > 20 && end.x < 200 && end.y > 100));
  });
  Do("it lands", [] {}, [] { return Fx()->flights_landed() == 4 && !Fx()->flying(); }, 8000);
  Do("the capsule shows", [] {}, [] { return Fx()->capsule_visible() && !Fx()->CapsuleBoundsForTest().empty(); }, 8000);
  UiEvalStep("the capsule lists the running download", [] { return Fx()->CapsulePageForTest(); }, "fx-cap",
             Poll("document.querySelectorAll('#capsule-rows .strip-row').length===1&&!document.getElementById('capsule').hidden",
                  "document.querySelector('#capsule-rows .lib-title').textContent+':'+document.documentElement.dataset.role"));
  Then("check the capsule", [] {
    Expect("downloadfx", "the capsule shows the running file", "fx-d.pdf:capsule", Value("fx-cap"));
    const std::string b = Fx()->CapsuleBoundsForTest();
    const int x = std::atoi(b.c_str()), y = std::atoi(b.c_str() + b.find(',') + 1);
    const int h = M()->cef_window()->GetBounds().height;
    Expect("downloadfx", "the capsule sits at the page's bottom left", "yes",
           YesNo(!b.empty() && x < 200 && y > h / 2 && y < h));
    platform::Log("downloadfx: capsule screenshot");
  });
  Sleep(4500);
  Then("bring the sidebar back", [] { M()->RunCommand("sidebar.toggle"); });
  Do("the capsule goes", [] {}, [] { return !Fx()->capsule_visible(); }, 8000);
  Then("check the capsule is gone", [] {
    Expect("downloadfx", "with the sidebar back the capsule is gone", "yes", YesNo(!Fx()->capsule_visible()));
  });
  Do("the last one finishes", [] {}, [] { return Done("fx-d.pdf"); }, 60000);

  // ---- the hover preview ------------------------------------------------------------------------------------
  Do("open a private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  // Out of the way of the sidebar, so the preview's screenshot shows it whole.
  Then("move it aside", [priv] { (*priv)->cef_window()->SetBounds(CefRect(760, 160, 560, 560)); });
  Do("a private download", [priv] { (*priv)->NewTab(Site("privfx") + "/download/fx-private.pdf", true); },
     [] { return Done("fx-private.pdf", true); }, 25000);
  SidebarEvalStep("rest on the Library button", M, "fx-prev",
                  "new Promise(function(done){var b=document.getElementById('library-button'),p=document.getElementById('downloads-preview'),t0=performance.now();"
                  "b.dispatchEvent(new MouseEvent('mouseenter'));var n=0;(function go(){if(p.hidden&&n++<80){setTimeout(go,25);return}"
                  "done(Math.round(performance.now()-t0)+'|'+" + std::string(kTitles) + ")})()})");
  Then("check the preview", [] {
    const std::string v = Value("fx-prev");
    const int ms = std::atoi(v.c_str());
    Expect("downloadfx", "the preview shows after the 0.45 s rest", "yes", YesNo(ms >= 440 && ms < 1200));
    Expect("downloadfx", "newest first, and no private download", "fx-d.pdf,fx-c.pdf,fx-b.pdf,fx-a.pdf",
           v.substr(v.find('|') + 1));
    platform::Log("downloadfx: preview screenshot");
  });
  Sleep(4500);
  SidebarEvalStep("a click opens the Library and closes the preview", M, "fx-click",
                  "new Promise(function(done){var b=document.getElementById('library-button'),p=document.getElementById('downloads-preview');"
                  "b.click();setTimeout(function(){done(p.hidden+':'+document.getElementById('archive').open)},500)})");
  Then("check the click", [] {
    Expect("downloadfx", "click: preview gone, Library open", "true:true", Value("fx-click"));
  });
  SidebarClickStep("close the Library", M, "fx-close", "#close-archive");
  Sleep(500);
  SidebarEvalStep("a click right after hovering cancels the pending preview", M, "fx-cancel",
                  "new Promise(function(done){var b=document.getElementById('library-button'),p=document.getElementById('downloads-preview');"
                  "b.dispatchEvent(new MouseEvent('mouseenter'));setTimeout(function(){b.click()},100);"
                  "setTimeout(function(){done(p.hidden)},900)})");
  Then("check the cancelled preview", [] {
    Expect("downloadfx", "the pending preview never shows after a click", "true", Value("fx-cancel"));
  });
  SidebarClickStep("close the Library again", M, "fx-close2", "#close-archive");
  Sleep(500);
  SidebarEvalStep("the private window's own preview", privw, "fx-priv",
                  "new Promise(function(done){var b=document.getElementById('library-button'),p=document.getElementById('downloads-preview');"
                  "b.dispatchEvent(new MouseEvent('mouseenter'));var n=0;(function go(){if(p.hidden&&n++<80){setTimeout(go,25);return}"
                  "done(" + std::string(kTitles) + ")})()})");
  Then("check the private preview", [] {
    Expect("downloadfx", "a private window lists only its own download", "fx-private.pdf", Value("fx-priv"));
  });

  // ---- downloads.show -----------------------------------------------------------------------------------------
  Then("downloads.show", [] {
    Expect("downloadfx", "the command is handled", "yes", YesNo(M()->RunCommand("downloads.show")));
    Expect("downloadfx", "it asked for the Downloads folder", "folder", app::library::LastActionForTest());
    platform::Log("downloadfx: done");
  });
  Sleep(500);
}

}  // namespace birch::tests
