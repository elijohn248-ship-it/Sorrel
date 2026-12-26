// BIRCH_TEST=handoff: single-instance URL hand-off and externalLinksOpenInMiniWindow.
// Started with handoff-a.birch.test as a launch argument (externalLinksOpenInMiniWindow=true):
//   1. Initial URL opens in a mini window.
//   2. Second launch with handoff-b.birch.test hands off to running process -> 2nd mini window.
//   3. Setting externalLinksOpenInMiniWindow=false, then third launch with handoff-c.birch.test
//      hands off to running process -> opens as a new tab in the main window (no 3rd mini).
//   4. A local web page (BIRCH_FILE) opens the same ways, a text file does not, and a
//      website can open neither.
#include <string>

#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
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
    platform::Log("handoff: ready for file launch");
  });

  // ---- a web page on this computer, opened from the file manager ----
  // The harness launches a text file's address first, then BIRCH_FILE.
  const std::string file = platform::Env("BIRCH_FILE");
  Do("the local page arrives as a tab", [] {}, [file] {
    engine::Page* p = SelectedPage(M());
    return p && Settled(p) && p->committed_url() == file;
  }, 60000);
  EvalStep("the local page", M, "local", "document.title");
  EvalStep("it can't read the file beside it", M, "beside",
           "fetch('secret.txt').then(function(r){return r.text()},function(){return 'refused'})");
  Then("check the local page", [tabs_before] {
    Expect("handoff", "the local page is shown and its script ran", "local page ran", Value("local"));
    Expect("handoff", "it can't read the file beside it", "refused", Value("beside"));
    Expect("handoff", "only the web page opened, not the text file",
           std::to_string(*tabs_before + 2), std::to_string(M()->sidebar_titles().size()));
  });
  Do("the same in a mini window", [file] {
    app::Shell::Get().ChangeSettingBool("externalLinksOpenInMiniWindow", true);
    app::Shell::Get().OpenLinks({file});
  }, [file] {
    for (const ui::MiniWindow* m : app::Shell::Get().mini_windows()) {
      if (m->page() && Settled(m->page()) && m->page()->committed_url() == file) return true;
    }
    return false;
  }, 20000);

  // ---- a website still can't open it (it takes over the local page's tab) ----
  const std::string quoted = core::ui_channel::JsonQuote(file);
  for (const std::string how : {"location", "link", "window"}) {
    LoadStep("website: " + how, M, third + "?" + how,
             [how](const std::string& u) { return EndsWith(u, "?" + how); });
    EvalStep("website tries: " + how, M, "try",
             how == "location" ? "(setTimeout(function(){location.href=" + quoted + "},50),'tried')"
             : how == "link"
                 ? "(function(){var a=document.createElement('a');a.href=" + quoted +
                       ";document.body.appendChild(a);a.click();return 'tried'})()"
                 : "(window.open(" + quoted + "),'tried')",
             true);
    Sleep(1500);
    Then("website refused: " + how, [how] {
      int shown = 0;
      for (const auto& item : M()->store().CurrentSpace(M()->session()).today) {
        engine::Page* p = M()->PageFor(item.id);
        if (p && StartsWith(p->committed_url(), "file:")) ++shown;
      }
      Expect("handoff", "a website can't open a local file (" + how + ")", "0",
             std::to_string(shown));
    });
  }
}

}  // namespace birch::tests
