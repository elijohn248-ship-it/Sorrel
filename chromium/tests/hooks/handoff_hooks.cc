// BIRCH_TEST=handoff: single-instance URL hand-off and externalLinksOpenInMiniWindow.
// Started with handoff-a.birch.test as a launch argument (externalLinksOpenInMiniWindow=true):
//   1. Initial URL opens in a mini window.
//   2. Second launch with handoff-b.birch.test hands off to running process -> 2nd mini window.
//   3. Setting externalLinksOpenInMiniWindow=false, then third launch with handoff-c.birch.test
//      hands off to running process -> opens as a new tab in the main window (no 3rd mini).
#include <string>

#include "app/shell.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "ui/mini/mini_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }
std::string Url(const std::string& host, const std::string& path) {
  return "http://" + host + ":" + HttpPort() + path;
}

}  // namespace

BIRCH_TEST_SCENARIO(handoff) {
  const std::string first = Url("handoff-a.birch.test", "/page1.html");
  const std::string second = Url("handoff-b.birch.test", "/page2.html");
  const std::string third = Url("handoff-c.birch.test", "/page1.html");
  auto tabs_before = std::make_shared<size_t>(0);

  Do("initial launch URL opens in a mini window", [] {},
     [first] {
       const auto minis = app::Shell::Get().mini_windows();
       return minis.size() == 1 && minis[0]->page() &&
              Settled(minis[0]->page()) &&
              minis[0]->page()->committed_url() == first;
     },
     25000);
  Then("check initial mini window and signal second launch", [first] {
    Expect("handoff", "externalLinksOpenInMiniWindow defaults to true", "yes",
           YesNo(app::Shell::Get().settings().externalLinksOpenInMiniWindow));
    Expect("handoff", "first URL opened in 1 mini window", "1",
           std::to_string(app::Shell::Get().mini_windows().size()));
    Expect("handoff", "first mini window loaded first URL", first,
           app::Shell::Get().mini_windows()[0]->CurrentUrl());
    platform::Log("handoff: ready for second launch");
  });

  Do("second launch URL arrives in a second mini window", [] {},
     [second] {
       const auto minis = app::Shell::Get().mini_windows();
       if (minis.size() != 2) return false;
       for (const ui::MiniWindow* m : minis) {
         if (m->page() && Settled(m->page()) &&
             m->page()->committed_url() == second) {
           return true;
         }
       }
       return false;
     },
     35000);
  Then("switch externalLinksOpenInMiniWindow off and signal third launch",
       [tabs_before] {
         Expect("handoff", "second URL opened a second mini window", "2",
                std::to_string(app::Shell::Get().mini_windows().size()));
         *tabs_before = M()->sidebar_titles().size();
         app::Shell::Get().ChangeSettingBool("externalLinksOpenInMiniWindow", false);
         platform::Log("handoff: ready for tab launch");
       });

  Do("third launch URL arrives as a tab in the main window", [] {},
     [third, tabs_before] {
       engine::Page* p = SelectedPage(M());
       return M()->sidebar_titles().size() == *tabs_before + 1 && p &&
              Settled(p) && p->committed_url() == third;
     },
     35000);
  Then("check third launch opened a tab, not a mini window", [tabs_before, third] {
    Expect("handoff", "still only 2 mini windows", "2",
           std::to_string(app::Shell::Get().mini_windows().size()));
    Expect("handoff", "main window gained 1 tab",
           std::to_string(*tabs_before + 1),
           std::to_string(M()->sidebar_titles().size()));
    Expect("handoff", "selected tab loaded third URL", third,
           SelectedPage(M())->committed_url());
  });
}

}  // namespace birch::tests
