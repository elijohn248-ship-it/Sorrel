// BIRCH_TEST=memory (needs BIRCH_PRESSURE_FILE: a file the scenario rewrites):
// Free Up Memory (tabs.sleepNow) and Linux memory pressure
// (cx-peek-split-library).
//
//  * Free Up Memory from the sidebar's menu button: every tab that is not on
//    screen sleeps (its page is gone, its row stays), the selected tab and
//    both panes of a visible split stay, a page that created a WebAudio
//    context (media) stays, and the sidebar shows "Put 3 tabs to sleep";
//  * a second run finds nothing to do ("No background tabs to put to sleep");
//  * an open Peek preview is untouched; a private window's own background tab
//    sleeps and its visible tab stays (every window is covered);
//  * a sleeping tab wakes when selected;
//  * memory pressure (the kernel's pressure-stall text, here a file the test
//    writes): normal does nothing; warning sleeps tabs idle more than 5
//    minutes; critical those idle more than 1 minute; media and visible
//    tabs always stay. Linux only: Windows has no pressure source (app/shell.cc).
#include <chrono>
#include <fstream>
#include <memory>

#include "app/shell.h"
#include "core/codec.h"
#include "core/lifecycle.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

struct State {
  std::string v, sp, b1, b2, b3, m, p1, p2;
  size_t live_before = 0;
};

bool Alive(const std::string& id) { return M()->PageFor(id) != nullptr; }
bool Asleep(const std::string& id) { return M()->store().FindItem(id) && !M()->PageFor(id); }

#if defined(__linux__)
void WritePressure(const std::string& some, const std::string& full) {
  const std::string path = platform::Env("BIRCH_PRESSURE_FILE");
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << "some avg10=" << some << " avg60=1.00 avg300=1.00 total=100\n"
      << "full avg10=" << full << " avg60=0.00 avg300=0.00 total=90\n";
}
#endif

// A tab in the background with a settled page that Free Up Memory may sleep.
bool Ready(const std::string& id) {
  engine::Page* p = M()->PageFor(id);
  return p && Settled(p) && p->SafeToSleep();
}

}  // namespace

BIRCH_TEST_SCENARIO(memory) {
  auto st = std::make_shared<State>();
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  const std::string a = Site("mema"), b = Site("memb"), c = Site("memc"), d = Site("memd"), e = Site("meme");

  // ---- tabs: v (visible, in a split with sp), three background pages and a media page -------------
  LoadStep("tab V", M, a + "/find.html", [](const std::string& u) { return EndsWith(u, "/find.html"); });
  Then("note V", [st] { st->v = M()->selected_id().value_or(""); });
  Do("tab B1", [st, b] { st->b1 = M()->NewTab(b + "/page1.html", true); },
     [st] { return M()->selected_id() == st->b1 && M()->PageFor(st->b1) && Settled(M()->PageFor(st->b1)); }, 30000);
  Do("tab B2", [st, c] { st->b2 = M()->NewTab(c + "/page2.html", true); },
     [st] { return M()->selected_id() == st->b2 && M()->PageFor(st->b2) && Settled(M()->PageFor(st->b2)); }, 30000);
  Do("tab B3", [st, d] { st->b3 = M()->NewTab(d + "/page1.html", true); },
     [st] { return M()->selected_id() == st->b3 && M()->PageFor(st->b3) && Settled(M()->PageFor(st->b3)); }, 30000);
  Do("the media tab (a WebAudio context)", [st, e] { st->m = M()->NewTab(e + "/media.html", true); },
     [st] { return M()->selected_id() == st->m && M()->PageFor(st->m) && Settled(M()->PageFor(st->m)); }, 30000);
  Do("tab SP", [st, a] { st->sp = M()->NewTab(a + "/find-b.html", true); },
     [st] { return M()->selected_id() == st->sp && M()->PageFor(st->sp) && Settled(M()->PageFor(st->sp)); }, 30000);
  Then("split V with SP", [st] { M()->MakeSplitOf(st->v, st->sp); });
  Do("the split is on screen", [] {}, [st] { return M()->split_shown() && Settled(M()->PageFor(st->v)); }, 30000);
  Do("monitors are ready for the background pages", [] {},
     [st] {
       return Ready(st->b1) && Ready(st->b2) && Ready(st->b3) && M()->PageFor(st->m) &&
              !M()->PageFor(st->m)->SafeToSleep() && Ready(st->v);
     }, 30000);
  Then("check the start", [st] {
    st->live_before = M()->LivePageCount();
    Expect("memory", "six pages are live", "6", std::to_string(st->live_before));
    Expect("memory", "the media page is held back by the lifecycle policy", "yes",
           YesNo(M()->PageFor(st->m) && !M()->PageFor(st->m)->SafeToSleep()));
  });

  // ---- Free Up Memory from the sidebar's menu --------------------------------------------------------------
  SidebarClickStep("click Free Up Memory in the sidebar menu", M, "sleep", "#sleep-now");
  Do("tabs go to sleep", [] {}, [st] { return !Alive(st->b1) && !Alive(st->b2) && !Alive(st->b3); }, 15000);
  Then("check the sleepers", [st] {
    Expect("memory", "background tabs slept (their pages are gone)", "yes,yes,yes",
           std::string(YesNo(Asleep(st->b1))) + "," + YesNo(Asleep(st->b2)) + "," + YesNo(Asleep(st->b3)));
    Expect("memory", "...their sidebar rows stay", "yes",
           YesNo(M()->store().FindItem(st->b1) && M()->store().FindItem(st->b2) && M()->store().FindItem(st->b3)));
    Expect("memory", "the visible split's panes stay awake", "yes,yes", std::string(YesNo(Alive(st->v))) + "," + YesNo(Alive(st->sp)));
    Expect("memory", "the media page stays awake", "yes", YesNo(Alive(st->m)));
    Expect("memory", "three tabs went: the line says so", "Put 3 tabs to sleep", M()->last_toast());
    Expect("memory", "three pages are left", "3", std::to_string(M()->LivePageCount()));
  });
  SidebarEvalStep("the sidebar shows the line", M, "toast",
                  "new Promise(function(done){var n=0;(function go(){var t=document.getElementById('toast');"
                  "if(t.hidden&&n++<30){setTimeout(go,100);return}done(t.hidden?'hidden':t.textContent)})()})");
  Then("check the sidebar line", [] {
    Expect("memory", "the toast is on screen in the sidebar", "Put 3 tabs to sleep", Value("toast"));
  });

  // ---- a second run finds nothing ---------------------------------------------------------------------------------
  Then("Free Up Memory again", [] { M()->BarRunCommand("tabs.sleepNow"); });
  Then("check the second run", [] {
    Expect("memory", "nothing left to sleep", "No background tabs to put to sleep", M()->last_toast());
    Expect("memory", "...three pages still live", "3", std::to_string(M()->LivePageCount()));
  });

  // ---- Peek is untouched ---------------------------------------------------------------------------------------------
  Then("open a preview over the visible tab", [e] { M()->OpenPeek(e + "/page2.html"); });
  Do("the preview is up", [] {}, [] { return M()->peek_open() && M()->peek_page() && Settled(M()->peek_page()); }, 30000);
  Then("Free Up Memory with a preview open", [] { M()->RunCommand("tabs.sleepNow"); });
  Then("check the preview", [] {
    Expect("memory", "the open preview is not put to sleep", "yes", YesNo(M()->peek_open() && M()->peek_page() && M()->peek_page()->HasBrowser()));
    Expect("memory", "...and nothing else was left to sleep", "No background tabs to put to sleep", M()->last_toast());
    M()->ClosePeek();
  });

  // ---- another window: its background tab sleeps, its visible tab stays ----------------------------------------------------
  Do("open a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("private tab 1", [priv, st, b] { st->p1 = (*priv)->NewTab(b + "/page1.html", true); },
     [priv, st] { return priv->get()->selected_id() == st->p1 && priv->get()->PageFor(st->p1) && Settled(priv->get()->PageFor(st->p1)); }, 30000);
  Do("private tab 2", [priv, st, c] { st->p2 = (*priv)->NewTab(c + "/page2.html", true); },
     [priv, st] { return priv->get()->selected_id() == st->p2 && priv->get()->PageFor(st->p2) && Settled(priv->get()->PageFor(st->p2)); }, 30000);
  Do("the private monitors are ready", [] {},
     [priv, st] { return priv->get()->PageFor(st->p1)->SafeToSleep() && priv->get()->PageFor(st->p2)->SafeToSleep(); }, 30000);
  Then("Free Up Memory from the main window", [] { M()->RunCommand("tabs.sleepNow"); });
  Then("check both windows", [priv, st] {
    Expect("memory", "the other window's background tab slept", "no", YesNo(priv->get()->PageFor(st->p1) != nullptr));
    Expect("memory", "...its visible tab stays", "yes", YesNo(priv->get()->PageFor(st->p2) != nullptr));
    Expect("memory", "...and the line counts it", "Put 1 tab to sleep", M()->last_toast());
  });

  // ---- a sleeping tab wakes when selected --------------------------------------------------------------------------------------
  Then("select B1", [st] { M()->SelectTab(st->b1); });
  Do("B1 wakes", [] {}, [st] { return M()->PageFor(st->b1) && Settled(M()->PageFor(st->b1)); }, 30000);
  Then("check the wake", [st, b] {
    Expect("memory", "a sleeping tab loads again when selected", b + "/page1.html", M()->PageFor(st->b1)->committed_url());
  });

#if defined(__linux__)
  // ---- Linux memory pressure ------------------------------------------------------------------------------------------------------
  Do("wake B2 and B3", [st] { M()->SelectTab(st->b2); },
     [st] { return M()->PageFor(st->b2) && Settled(M()->PageFor(st->b2)); }, 30000);
  Do("B3", [st] { M()->SelectTab(st->b3); },
     [st] { return M()->PageFor(st->b3) && Settled(M()->PageFor(st->b3)); }, 30000);
  Do("back to the split", [st] { M()->SelectTab(st->v); },
     [st] { return M()->split_shown() && M()->selected_id() == st->v; }, 30000);
  Do("the pages are ready to sleep", [] {},
     [st] { return Ready(st->b1) && Ready(st->b2) && Ready(st->b3); }, 30000);
  Then("age the tabs", [st] {
    const int64_t now = core::NowSeconds();
    auto& store = M()->store();
    store.Touch(st->b1, now - 3600);
    store.Touch(st->b2, now - 3600);
    store.Touch(st->b3, now - 180);  // three minutes: only critical pressure sleeps it
    store.Touch(st->m, now - 3600);
    store.Touch(st->v, now - 3600);
    store.Touch(st->sp, now - 3600);
    WritePressure("2.00", "0.00");
  });
  Sleep(2600);
  Then("normal pressure does nothing", [st] {
    Expect("memory", "pressure reads as normal", "normal", core::PressureName(app::Shell::Get().pressure_level()));
    Expect("memory", "...and nothing slept", "yes,yes,yes", std::string(YesNo(Alive(st->b1))) + "," + YesNo(Alive(st->b2)) + "," + YesNo(Alive(st->b3)));
    WritePressure("30.00", "1.00");
  });
  Do("warning pressure puts tabs idle over five minutes to sleep", [] {},
     [st] { return !Alive(st->b1) && !Alive(st->b2); }, 20000);
  Then("check warning", [st] {
    Expect("memory", "pressure reads as warning", "warning", core::PressureName(app::Shell::Get().pressure_level()));
    Expect("memory", "the idle tabs slept", "yes,yes", std::string(YesNo(Asleep(st->b1))) + "," + YesNo(Asleep(st->b2)));
    Expect("memory", "the three-minute tab stays under a warning", "yes", YesNo(Alive(st->b3)));
    Expect("memory", "the media page and the visible split stay", "yes,yes,yes",
           std::string(YesNo(Alive(st->m))) + "," + YesNo(Alive(st->v)) + "," + YesNo(Alive(st->sp)));
    WritePressure("70.00", "20.00");
  });
  Do("critical pressure puts tabs idle over a minute to sleep", [] {}, [st] { return !Alive(st->b3); }, 20000);
  Then("check critical", [st] {
    Expect("memory", "pressure reads as critical", "critical", core::PressureName(app::Shell::Get().pressure_level()));
    Expect("memory", "the three-minute tab slept", "yes", YesNo(Asleep(st->b3)));
    Expect("memory", "the media page and the visible split still stay", "yes,yes,yes",
           std::string(YesNo(Alive(st->m))) + "," + YesNo(Alive(st->v)) + "," + YesNo(Alive(st->sp)));
    Expect("memory", "the policy put three idle tabs to sleep in all", "3", std::to_string(app::Shell::Get().pressure_slept()));
    WritePressure("0.00", "0.00");
  });
  Do("pressure eases", [] {}, [] { return app::Shell::Get().pressure_level() == core::MemoryPressure::kNormal; }, 10000);
#else
  Then("note the Linux-only part", [] { platform::Log("memory: pressure steps not run (Linux only)"); });
#endif
}

}  // namespace birch::tests
