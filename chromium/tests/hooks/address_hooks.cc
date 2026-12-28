// BIRCH_TEST=address (spec S6): only the address of the page that has loaded
// is shown or used. The page on fake.birch.test keeps sending itself to
// other.birch.test/hang, which never answers, so the old page stays on screen
// with a load pending all the time:
//  * with tracking parameters, so Aureo cancels each load and issues it again
//    (OnBeforeBrowse -> Replace; the https upgrade re-issues the same way);
//  * without them, Chromium's own pending load;
//  * a page with a load pending asks for the camera: the card names the page,
//    and never the site it is waiting for.
// Read many times while it runs: the engine's committed and shown address, the
// address box and the tab's saved address. Needs BIRCH_FAKE_MEDIA=1.
#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include "app/shell.h"
#include "core/model.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

bool Has(const std::string& s, const std::string& part) {
  return s.find(part) != std::string::npos;
}

std::string TabAddress() {
  std::optional<std::string> sel = M()->selected_id();
  const core::Item* item = sel ? M()->store().FindItem(*sel) : nullptr;
  return item && item->url ? *item->url : std::string();
}

struct Seen {
  int samples = 0, pending = 0, engine = 0, box = 0, tab = 0;
  std::chrono::steady_clock::time_point until;
};

// Samples for two seconds; the page must still be the fake one at the end.
void WatchStep(const std::string& name, const std::string& page) {
  auto seen = std::make_shared<Seen>();
  Do("watch: " + name,
     [seen] { seen->until = std::chrono::steady_clock::now() + std::chrono::seconds(2); },
     [seen] {
       if (engine::Page* p = SelectedPage(M())) {
         seen->samples++;
         if (p->IsLoading()) seen->pending++;
         if (Has(p->committed_url(), "other.birch.test") ||
             Has(p->display_url(), "other.birch.test")) {
           seen->engine++;
         }
         if (Has(M()->address_text(), "other.birch.test")) seen->box++;
         if (Has(TabAddress(), "other.birch.test")) seen->tab++;
       }
       return std::chrono::steady_clock::now() >= seen->until;
     });
  EvalStep("still the fake page", M, "where", "location.host.split(':')[0]");
  Then("check: " + name, [seen, name, page] {
    Expect("address", name + ": sampled", "yes", YesNo(seen->samples > 5));
    Expect("address", name + ": a load was pending", "yes", YesNo(seen->pending > 0));
    Expect("address", name + ": the old page stayed on screen", "fake.birch.test", Value("where"));
    Expect("address", name + ": engine never names the other site", "0", std::to_string(seen->engine));
    Expect("address", name + ": address box never names it", "0", std::to_string(seen->box));
    Expect("address", name + ": saved tab never names it", "0", std::to_string(seen->tab));
    Expect("address", name + ": address box names the page", "yes",
           YesNo(Has(M()->address_text(), "fake.birch.test")));
    Expect("address", name + ": saved tab is the page", page, TabAddress());
  });
}

}  // namespace

BIRCH_TEST_SCENARIO(address) {
  const std::string page = Site("fake") + "/page1.html";
  const std::string other = Site("other") + "/hang";
  auto on_page = [page](const std::string& u) { return u == page; };
  auto cleaned = std::make_shared<int>(0);

  LoadStep("the fake page", M, page, on_page);
  Then("note counters", [cleaned] { *cleaned = engine::Stats().tracking_urls_cleaned; });
  EvalStep("keep leaving, with tracking parameters", M, "loop",
           "(window.t=setInterval(function(){location='" + other +
               "?utm_source='+Math.random()},60),'started')");
  WatchStep("re-issued load", page);
  Then("the loads were re-issued", [cleaned] {
    Expect("address", "Aureo cancelled and re-issued them", "yes",
           YesNo(engine::Stats().tracking_urls_cleaned > *cleaned));
  });

  LoadStep("the fake page again", M, page + "?plain", [page](const std::string& u) { return u == page + "?plain"; });
  EvalStep("leave once, slowly", M, "once", "(location='" + other + "','sent')");
  WatchStep("plain pending load", page + "?plain");

  // The camera is asked only on a secure page: 127.0.0.1 is one.
  const std::string perm = "http://127.0.0.1:" + HttpPort() + "/perm.html";
  LoadStep("permission page", M, perm, [perm](const std::string& u) { return u == perm; });
  EvalStep("leave slowly, then ask for the camera", M, "ask",
           "(location='" + other + "',setTimeout(function(){window.cam=navigator.mediaDevices"
           ".getUserMedia({video:true}).then(function(){return 'granted'},function(e){return e.name})},700),'sent')");
  SidebarEvalStep("the camera card", M, "card",
                  "new Promise(function(done){var n=0;(function go(){var c=document.getElementById('ask-card');"
                  "if((!c||c.hidden)&&n++<80){setTimeout(go,100);return}"
                  "done(!c||c.hidden?'none':document.getElementById('ask-title').textContent+'|'+"
                  "document.getElementById('ask-body').textContent)})()})");
  Then("the card names the page", [] {
    engine::Page* p = SelectedPage(M());
    Expect("address", "the other site was still pending", "yes", YesNo(p && p->IsLoading()));
    Expect("address", "the question names the page on screen", "yes",
           YesNo(Has(Value("card"), "Allow 127.0.0.1 to use your camera?")));
    Expect("address", "it never mentions the pending site", "no", YesNo(Has(Value("card"), "birch.test")));
  });
  SidebarClickStep("Don't Allow", M, "deny", "#ask-deny");
}

}  // namespace birch::tests
