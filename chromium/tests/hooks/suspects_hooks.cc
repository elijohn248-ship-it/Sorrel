// BIRCH_TEST=suspects, suspectsrestore and suspectsprivate: reproductions of
// behaviour suspected from reading the code (BUGS.md, cx-suspected-bugs).
// Every check states the wanted behaviour, so an open bug FAILS here. The
// harness runs these only when named (--only suspects); once a bug is fixed,
// its checks belong in the area's own scenario.
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "app/shell.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

struct State {
  std::string plain, media, crash, pinned, last;
  CefRefPtr<ui::MainWindow> second;
  int64_t since = 0;
};

bool Ready(const std::string& id) { return Settled(M()->PageFor(id)); }

void TabStep(const std::string& name, std::shared_ptr<State> st,
             std::string State::*id, const std::string& url) {
  Do(name, [st, id, url] { (*st).*id = M()->NewTab(url, true); },
     [st, id] { return M()->selected_id() == (*st).*id && Ready((*st).*id); }, 30000);
}

std::string SafeText(const std::string& id) {
  engine::Page* p = M()->PageFor(id);
  return p ? YesNo(p->SafeToSleep()) : "no page";
}

std::string TwoFrames(const std::string& path) {
  return "(function(){for(var i=0;i<2;i++){var f=document.createElement('iframe');f.src='" + path +
         "?n='+i;document.body.appendChild(f)}return 'sent'})()";
}

}  // namespace

BIRCH_TEST_SCENARIO(suspects) {
  auto st = std::make_shared<State>();
  const std::string a = Site("suspecta"), b = Site("suspectb"), c = Site("suspectc");

  // ---- 1. a tab that played media can sleep once the media is gone ----
  TabStep("plain tab", st, &State::plain, a + "/page1.html");
  TabStep("media tab", st, &State::media, b + "/media-play.html");
  Do("monitors are on", [] {}, [st] { return SafeText(st->plain) == "yes" && SafeText(st->media) != "no page"; });
  EvalStep("play", M, "play", "document.getElementById('a').play().then(function(){return 'ok'})", true);
  Sleep(1500);
  Then("while playing", [st] {
    Expect("suspects", "media plays", "ok", Value("play"));
    Expect("suspects", "a playing tab may not sleep", "no", SafeText(st->media));
  });
  Then("free up memory while it plays in the background", [st] {
    M()->SelectTab(st->plain);
    M()->RunCommand("tabs.sleepNow");
    Expect("suspects", "a background tab that is playing survives Free Up Memory", "yes",
           YesNo(M()->PageFor(st->media) != nullptr));
    M()->SelectTab(st->media);
  });
  Do("the media tab is back", [] {}, [st] { return Ready(st->media); }, 30000);
  EvalStep("pause", M, "pause", "(document.getElementById('a').pause(),'ok')");
  Sleep(3000);
  Then("paused", [st] {
    platform::Log("suspects: note paused in place, safe to sleep=" + SafeText(st->media));
  });
  LoadStep("leave the media page", M, a + "/page2.html",
           [](const std::string& u) { return EndsWith(u, "/page2.html"); });
  Sleep(3000);
  Then("media page left", [st] {
    Expect("suspects", "a tab whose media page was left may sleep", "yes", SafeText(st->media));
    M()->SelectTab(st->plain);
  });
  Sleep(1000);
  Then("free up memory", [st] {
    M()->RunCommand("tabs.sleepNow");
    Expect("suspects", "...and Free Up Memory puts it to sleep", "yes", YesNo(!M()->PageFor(st->media)));
  });

  // The same with WebAudio, whose mark does get set.
  TabStep("WebAudio tab", st, &State::media, b + "/media.html");
  Sleep(1500);
  Then("WebAudio page", [st] {
    Expect("suspects", "a WebAudio tab may not sleep", "no", SafeText(st->media));
  });
  LoadStep("leave the WebAudio page", M, b + "/page2.html",
           [](const std::string& u) { return EndsWith(u, "/page2.html"); });
  Sleep(3000);
  Then("WebAudio page left", [st] {
    Expect("suspects", "a tab whose WebAudio page was left may sleep", "yes", SafeText(st->media));
    M()->SelectTab(st->plain);
    M()->RunCommand("tabs.sleepNow");
    Expect("suspects", "...and Free Up Memory puts it to sleep", "yes", YesNo(!M()->PageFor(st->media)));
  });

  // ---- 2. a page that crashes once is reloaded ----
  TabStep("tab to crash", st, &State::crash, c + "/page1.html");
  DevToolsStep("crash it", M, "crash", "Page.crash");
  Sleep(6000);
  Then("after one crash", [] {
    engine::Page* p = SelectedPage(M());
    const std::string at = p ? p->committed_url() : "no page";
    platform::Log("suspects: note after one crash the page is at " + at.substr(0, 40));
    Expect("suspects", "one crash reloads the page", "yes", YesNo(EndsWith(at, "/page1.html")));
  });

  // ---- 3. two downloads with one name in the same instant ----
  LoadStep("download page", M, a + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  Then("allow this site's downloads", [] {
    SelectedPage(M())->Load(Site("suspecta") + "/download/person.bin");
  });
  Sleep(2000);
  EvalStep("first download asks", M, "ask", TwoFrames("/download/asked.bin"));
  Sleep(1500);
  SidebarClickStep("answer yes", M, "allow", "#ask-allow");
  Sleep(1500);
  EvalStep("two at once", M, "same", TwoFrames("/download/same.bin"));
  EvalStep("two slow ones at once", M, "slow", TwoFrames("/slowdownload/slow.bin"));
  Sleep(9000);

  // ---- 4. closing the last unpinned tab ----
  Then("one pinned and one unpinned tab", [st] {
    st->pinned = st->plain;
    M()->TogglePinItem(st->pinned);
    st->last = M()->NewTab(Site("suspecta") + "/page2.html", true);
    std::vector<std::string> others;
    for (const core::Item& it : M()->store().CurrentSpace(M()->session()).today) {
      if (it.id != st->last) others.push_back(it.id);
    }
    for (const std::string& id : others) M()->CloseTab(id);
  });
  Do("the last unpinned tab is up", [] {}, [st] { return M()->selected_id() == st->last && Ready(st->last); });
  Then("close it", [st] {
    Expect("suspects", "a loaded pinned tab is open", "yes", YesNo(M()->PageFor(st->pinned) != nullptr));
    Expect("suspects", "one unpinned tab", "1",
           std::to_string(M()->store().CurrentSpace(M()->session()).today.size()));
    M()->CloseTab(st->last);
    Expect("suspects", "closing the last unpinned tab selects the open pinned tab", "yes",
           YesNo(M()->selected_id() == st->pinned));
    platform::Log("suspects: note selected after closing=" +
                  std::string(M()->selected_id() ? "a tab" : "nothing"));
  });

  // ---- 5. the focused window is the one saved as focused ----
  Then("select the pinned tab", [st] { M()->SelectTab(st->pinned); });
  Do("second window", [st] { st->second = app::Shell::Get().OpenNormal(); },
     [st] { return st->second && st->second->cef_window(); });
  Do("its own tab, in front", [st] {
       st->last = st->second->NewTab(Site("suspectb") + "/page1.html", true);
       st->second->Activate();
     },
     [st] { return st->second->cef_window()->IsActive() && Settled(st->second->PageFor(st->last)); });
  Then("save", [st] {
    app::Shell::Get().SaveNow();
    const core::Store& s = M()->store();
    const std::string saved = s.CurrentSpace(st->second->session()).selected_id.value_or("none");
    Expect("suspects", "the second window has the focus", "yes,no",
           YesNo(st->second->cef_window()->IsActive()) + "," + YesNo(M()->cef_window()->IsActive()));
    Expect("suspects", "state.json's selected tab is the focused window's", "focused window",
           saved == st->last ? "focused window" : saved == st->pinned ? "first window" : "other");
  });
  // The relaunch (suspectsrestore) opens this window first, so only a saved
  // focus could bring it back in front.
  Do("the first window in front again", [] { M()->Activate(); },
     [] { return M()->cef_window()->IsActive(); });
  Then("done", [st] { st->second = nullptr; });
}

// The profile the first run left: two windows, the first one was focused.
BIRCH_TEST_SCENARIO(suspectsrestore) {
  Do("two windows", [] {}, [] { return app::Shell::Get().windows().size() == 2; });
  Sleep(4000);
  Then("who has the focus", [] {
    const std::vector<ui::MainWindow*> w = app::Shell::Get().windows();
    Expect("suspects", "after a relaunch the window that had the focus has it", "yes,no",
           YesNo(w[0]->cef_window()->IsActive()) + "," + YesNo(w[1]->cef_window()->IsActive()));
  });
}

// Closing the last normal window with a private one open. The app may quit
// here, so the harness reads the log.
BIRCH_TEST_SCENARIO(suspectsprivate) {
  Do("private window", [] { app::Shell::Get().OpenPrivate(); },
     [] { return app::Shell::Get().windows().size() == 2; });
  Sleep(2000);
  Then("close the normal window", [] {
    platform::Log("suspects: note closing the last normal window");
    M()->Close();
  });
  Sleep(5000);
}

}  // namespace birch::tests
