// Tabs across windows, pages that open or close themselves, and Clear
// (run_tests.py, groups "windows", "newpage", "sitestorage"). Scenarios:
//   multi_close      closing a tab whose page is in another window asks there
//   multi_page       one live page per tab, which moves with it
//   multi_space      switching space never blanks or raises a window
//   multi_neighbour  closing a tab stays in its window; links open in the
//                    window used last
//   self_close       window.close() in a tab, a tab a site opened, a mini window
//   clear_button     Clear asks about every unsaved tab in turn
//   new_page         forms and window.open('') into new tabs
//   store_first/last site storage kept by one run, cleared by the next
//   peek_quit/peek_window  closing with a preview open ends promptly
//   small_things     untitled pages, refused downloads, a crashed command bar
#include <memory>
#include <string>
#include <vector>

#include "app/clear_data.h"
#include "app/library_data.h"
#include "app/shell.h"
#include "core/codec.h"
#include "core/json.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "ui/mini/mini_window.h"

namespace birch::tests {
namespace {

ui::MainWindow* M() { return Main(); }

struct Shared {
  std::string t1, t2, t3;
  CefRefPtr<ui::MainWindow> b;
};
Shared& S() {
  static Shared s;
  return s;
}
ui::MainWindow* B() { return S().b.get(); }

void Tab(const std::string& name, std::function<ui::MainWindow*()> w, std::string Shared::*id,
         const std::string& url) {
  Do(name, [=] { S().*id = w()->NewTab(url, true); },
     [=] { return Settled(w()->PageFor(S().*id)); }, 30000);
}
void Second() {
  Do("second window", [] { S().b = app::Shell::Get().OpenNormal(); },
     [] { return B() && B()->cef_window(); });
  Sleep(1500);
}
void Front(const std::string& name, std::function<ui::MainWindow*()> w) {
  Do(name, [w] { w()->Activate(); }, [w] { return w()->cef_window()->IsActive(); });
}
// The page now has unsaved changes (its own beforeunload question).
void Dirty(std::function<ui::MainWindow*()> w) {
  EvalStep("unsaved changes", w, "dirty",
           "(window.onbeforeunload=function(e){e.preventDefault();e.returnValue='x';return 'x'},"
           "'dirty')", true);
}
void CloseItself(engine::Page* page) {
  auto params = CefDictionaryValue::Create();
  params->SetString("expression", "setTimeout(function(){window.close()},100)");
  params->SetBool("userGesture", true);
  page->DevToolsForTest("Runtime.evaluate", params, [](bool, std::string) {});
}
bool Has(const std::string& id) { return M()->store().FindItem(id) != nullptr; }
std::string Sel(ui::MainWindow* w) {
  const auto s = w->selected_id();
  if (!s) return "none";
  return *s == S().t1 ? "t1" : *s == S().t2 ? "t2" : *s == S().t3 ? "t3" : "other";
}
std::string Active() {
  if (M()->cef_window()->IsActive()) return "A";
  return B() && B()->cef_window() && B()->cef_window()->IsActive() ? "B" : "neither";
}
// Nothing selected, or its page is on screen in this window.
bool NotBlank(ui::MainWindow* w) {
  engine::Page* p = SelectedPage(w);
  return !w->selected_id() || (p && p->view() && p->view()->IsVisible());
}
int LivePages(const std::string& id) {
  return (M()->PageFor(id) ? 1 : 0) + (B() && B()->PageFor(id) ? 1 : 0);
}
const char kCard[] = "document.getElementById('ask-card').hidden?'none':'asks'";

}  // namespace

BIRCH_TEST_SCENARIO(multi_close) {
  Tab("t1 in A", M, &Shared::t1, Site("a") + "/page1.html");
  Second();
  Tab("t2 in B", B, &Shared::t2, Site("b") + "/page1.html");
  Dirty(B);
  Front("A in front", M);
  Then("close t2 from A", [] { M()->CloseTab(S().t2); });
  Sleep(2000);
  SidebarEvalStep("B's card", B, "card", kCard);
  Then("asked in B", [] {
    Expect("multi_close", "the unsaved tab waits for the answer", "yes", YesNo(Has(S().t2)));
    Expect("multi_close", "the window with the page asks", "asks", Value("card"));
    Expect("multi_close", "and comes to the front", "B", Active());
  });
  SidebarClickStep("stay", B, "stay", "#ask-deny");
  Sleep(1500);
  Then("kept", [] {
    Expect("multi_close", "Stay keeps the tab and its page", "yes",
           YesNo(Has(S().t2) && B()->PageFor(S().t2)));
    M()->CloseTab(S().t2);
  });
  Sleep(2000);
  SidebarClickStep("leave", B, "leave", "#ask-allow");
  Sleep(2000);
  Then("gone", [] {
    Expect("multi_close", "Leave closes the tab", "no", YesNo(Has(S().t2)));
    Expect("multi_close", "no page is left without a tab", "0", std::to_string(LivePages(S().t2)));
    Expect("multi_close", "B is not blank", "yes", YesNo(NotBlank(B())));
  });
}

BIRCH_TEST_SCENARIO(multi_page) {
  Tab("t1 in A", M, &Shared::t1, Site("a") + "/page1.html");
  Second();
  Tab("t2 in B", B, &Shared::t2, Site("b") + "/page1.html");
  EvalStep("typed", B, "typed", "(window.typed='kept','ok')", true);
  Tab("t3 in B", B, &Shared::t3, Site("c") + "/page1.html");
  Do("A selects t2", [] { M()->SelectTab(S().t2); },
     [] { return Settled(M()->PageFor(S().t2)); }, 20000);
  EvalStep("what A sees", M, "seen", "String(window.typed)");
  Then("moved", [] {
    Expect("multi_page", "one live page for the tab", "1", std::to_string(LivePages(S().t2)));
    Expect("multi_page", "what was typed moves with it", "kept", Value("seen"));
    Expect("multi_page", "it is on screen in A", "yes", YesNo(NotBlank(M()) && Sel(M()) == "t2"));
    B()->SelectTab(S().t2);  // on screen in A: A comes forward, nothing moves
  });
  Sleep(1500);
  Then("still in A", [] {
    Expect("multi_page", "a tab on screen elsewhere stays there", "yes",
           YesNo(M()->PageFor(S().t2) && !B()->PageFor(S().t2)));
    Expect("multi_page", "its window comes to the front", "A", Active());
  });
}

BIRCH_TEST_SCENARIO(multi_space) {
  Tab("t1", M, &Shared::t1, Site("a") + "/page1.html");
  Then("new space", [] { M()->RunCommand("space.new"); });
  Sleep(1500);
  Tab("t2 in space 2", M, &Shared::t2, Site("b") + "/page1.html");
  Then("A to space 1", [] { M()->RunCommand("space.previous"); });
  Second();
  Then("B to space 2, t2", [] { B()->RunCommand("space.next"); B()->SelectTab(S().t2); });
  Do("t2 loaded in B", [] {}, [] { return Settled(B()->PageFor(S().t2)); }, 20000);
  Then("B to space 1", [] { B()->RunCommand("space.previous"); });
  Tab("t3 in B", B, &Shared::t3, Site("c") + "/page1.html");
  Then("t2 sleeps", [] { B()->RunCommand("tabs.sleepNow"); });
  Sleep(1500);
  Then("A to space 2 with t2", [] { M()->RunCommand("space.next"); M()->SelectTab(S().t2); });
  Sleep(2000);
  Front("B in front", B);
  Then("B switches space", [] { B()->RunCommand("space.next"); });
  Sleep(2500);
  Then("after the switch", [] {
    Expect("multi_space", "B shows a page or has nothing selected", "yes", YesNo(NotBlank(B())));
    Expect("multi_space", "B stays in front", "B", Active());
    Expect("multi_space", "A still shows t2", "yes", YesNo(NotBlank(M()) && Sel(M()) == "t2"));
  });
  Front("A in front", M);
  Then("click t2 in A", [] { M()->SelectTab(S().t2); });
  Sleep(1500);
  Then("no bounce", [] { Expect("multi_space", "clicking t2 in A stays in A", "A", Active()); });
}

BIRCH_TEST_SCENARIO(multi_neighbour) {
  Tab("t1 in A", M, &Shared::t1, Site("a") + "/page1.html");
  Second();
  Tab("t2 in B", B, &Shared::t2, Site("b") + "/page1.html");
  Then("drop the other tabs", [] {
    std::vector<std::string> ids;
    for (const auto& i : M()->store().CurrentSpace(M()->session()).today) {
      if (i.id != S().t1 && i.id != S().t2) ids.push_back(i.id);
    }
    for (const auto& id : ids) M()->CloseTab(id);
  });
  Tab("t3 in A", M, &Shared::t3, Site("c") + "/page1.html");
  Front("A in front", M);
  Then("A closes t3 (t2, in B, is next)", [] { M()->CloseTab(S().t3); });
  Sleep(2000);
  Then("next", [] {
    Expect("multi_neighbour", "the next tab not in another window is selected", "t1", Sel(M()));
    Expect("multi_neighbour", "A stays in front", "A", Active());
    M()->CloseTab(S().t1);
  });
  Sleep(2000);
  Then("last", [] {
    Expect("multi_neighbour", "with no other tab, nothing is selected", "none", Sel(M()));
    Expect("multi_neighbour", "and A stays in front", "A", Active());
    app::Shell::Get().ChangeSettingBool("externalLinksOpenInMiniWindow", false);
  });
  Front("B in front", B);
  Then("link from another app", [] {
    app::Shell::Get().OpenLinks({Site("d") + "/page1.html"});
  });
  Sleep(2500);
  Then("where", [] {
    const auto at = [](ui::MainWindow* w) {
      return SelectedPage(w) &&
             SelectedPage(w)->committed_url().find("//d.") != std::string::npos;
    };
    Expect("multi_neighbour", "a link from another app opens in the window used last", "B",
           at(B()) ? "B" : at(M()) ? "A" : "neither");
  });
}

BIRCH_TEST_SCENARIO(self_close) {
  Tab("t1", M, &Shared::t1, Site("a") + "/page1.html");
  Tab("t2", M, &Shared::t2, Site("b") + "/page2.html");
  Then("t2 closes itself", [] { CloseItself(SelectedPage(M())); });
  Sleep(2500);
  Then("tab gone", [] {
    Expect("self_close", "its tab is gone", "no", YesNo(Has(S().t2)));
    Expect("self_close", "the next tab is on screen", "yes",
           YesNo(NotBlank(M()) && M()->selected_id().has_value()));
    M()->SelectTab(S().t1);
  });
  Sleep(1000);
  EvalStep("a site opens a tab", M, "open", "(window.open('/page2.html?child'),'sent')", true);
  Do("child up", [] {}, [] {
    return Settled(SelectedPage(M())) && EndsWith(SelectedPage(M())->committed_url(), "child");
  }, 20000);
  EvalStep("child's opener", M, "opener", "String(window.opener!==null)");
  Then("child closes itself", [] {
    S().t2 = M()->selected_id().value_or("");
    CloseItself(SelectedPage(M()));
  });
  Sleep(2500);
  Then("child gone", [] {
    Expect("self_close", "the opened page knows its opener", "true", Value("opener"));
    Expect("self_close", "the opened tab is gone", "no", YesNo(Has(S().t2)));
    Expect("self_close", "the window is still open", "1",
           std::to_string(app::Shell::Get().windows().size()));
  });
  Do("mini window", [] { app::Shell::Get().OpenLinks({Site("a") + "/page1.html"}); }, [] {
    const auto m = app::Shell::Get().mini_windows();
    return !m.empty() && Settled(m[0]->page());
  }, 20000);
  Then("its page closes itself", [] {
    CloseItself(app::Shell::Get().mini_windows()[0]->page());
  });
  Sleep(2500);
  Then("mini gone", [] {
    Expect("self_close", "the mini window is gone", "0",
           std::to_string(app::Shell::Get().mini_windows().size()));
  });
}

BIRCH_TEST_SCENARIO(clear_button) {
  Tab("t1", M, &Shared::t1, Site("a") + "/page1.html");
  Dirty(M);
  Tab("t2", M, &Shared::t2, Site("b") + "/page1.html");
  Dirty(M);
  Tab("t3", M, &Shared::t3, Site("c") + "/page1.html");
  SidebarClickStep("Clear", M, "clear", ".clear-today");
  Sleep(2500);
  SidebarEvalStep("first card", M, "card1", kCard);
  SidebarClickStep("keep one", M, "stay", "#ask-deny");
  Sleep(2500);
  SidebarEvalStep("second card", M, "card2", kCard);
  SidebarClickStep("leave the other", M, "leave", "#ask-allow");
  Sleep(2500);
  SidebarEvalStep("no third card", M, "card3", kCard);
  EvalStep("the kept tab is saved", M, "saved", "(window.onbeforeunload=null,'saved')");
  Then("after Clear", [] {
    Expect("clear_button", "each unsaved tab is asked about", "asks, asks, none",
           Value("card1") + ", " + Value("card2") + ", " + Value("card3"));
    Expect("clear_button", "exactly the tab kept is left", "1",
           std::to_string((Has(S().t1) ? 1 : 0) + (Has(S().t2) ? 1 : 0)));
    Expect("clear_button", "the saved tab closed", "no", YesNo(Has(S().t3)));
  });
}

namespace {

// Sends a form to a new tab from a page on 127.0.0.1 (a secure origin, where
// client hints exist), and checks what the new page could read of the browser.
// The harness checks what the server got.
enum class Upload { kNone, kBlank, kDisk, kMade };
void FormStep(const std::string& label, std::function<ui::MainWindow*()> w, const std::string& n,
              Upload upload) {
  const std::string root = "http://127.0.0.1:" + HttpPort();
  LoadStep(label + ": page", w, root + "/page1.html?" + n,
           [n](const std::string& u) { return EndsWith(u, "?" + n); });
  std::string box;
  if (upload != Upload::kNone) {
    box = "f.enctype='multipart/form-data';var u=document.createElement('input');u.type='file';"
          "u.name='u';u.id='u';f.appendChild(u);";
  }
  if (upload == Upload::kMade) {
    box += "var d=new DataTransfer();d.items.add(new File(['made'],'a.txt'));u.files=d.files;";
  }
  EvalStep(label + ": form", w, "made",
           "(function(){var f=document.createElement('form');f.id='f';f.method='post';"
           "f.target='_blank';f.action='/form?n=" + n + "';var i=document.createElement('input');"
           "i.name='q';i.value='caf\u00e9 & 1';f.appendChild(i);" + box +
               "document.body.appendChild(f);return 'made'})()");
  if (upload == Upload::kDisk) {
    auto done = std::make_shared<bool>(false);
    Do(label + ": choose a file", [w, done] {
      auto params = CefDictionaryValue::Create();
      params->SetString("expression", "document.getElementById('u')");
      SelectedPage(w())->DevToolsForTest("Runtime.evaluate", params, [w, done](bool, std::string r) {
        core::Json j;
        auto files = CefListValue::Create();
        files->SetString(0, platform::Env("BIRCH_FILE"));
        auto set = CefDictionaryValue::Create();
        set->SetList("files", files);
        if (core::ParseJson(r, &j)) {
          set->SetString("objectId", j["result"]["objectId"].get<std::string>());
        }
        SelectedPage(w())->DevToolsForTest("DOM.setFileInputFiles", set,
                                           [done](bool ok, std::string) { *done = ok; });
      });
    }, [done] { return *done; });
  }
  EvalStep(label + ": send", w, "sent",
           "(setTimeout(function(){document.getElementById('f').submit()},50),'sent')", true);
  Do(label + ": arrives", [] {}, [w, n] {
    return Settled(SelectedPage(w())) &&
           EndsWith(SelectedPage(w())->committed_url(), "/form?n=" + n);
  }, 20000);
  if (upload == Upload::kMade) {
    Sleep(1000);
    Then(label + ": reload", [w] { SelectedPage(w())->Reload(false); });
    Sleep(2000);
    EvalStep(label + ": what the tab says", w, "notsent", "document.title");
    Then(label + ": explained", [label] {
      Expect("new_page", label + ": is not sent, and the tab says so", "Form not sent",
             Value("notsent"));
    });
    return;
  }
  EvalStep(label + ": what the page reads", w, "high" + n,
           "window.__identityDone.then(function(){return window.__identity.high+'|'+"
           "history.length})");
  Then(label + ": identity", [label, n] {
    const std::string got = Value("high" + n);
    Expect("new_page", label + ": the page reads the fixed identity, one history entry", "yes",
           YesNo(StartsWith(got, "platformVersion=;architecture=;bitness=;model=;") &&
                 EndsWith(got, "|1")));
  });
}

}  // namespace

BIRCH_TEST_SCENARIO(new_page) {
  // Several: a late identity override shows only in some.
  for (int i = 1; i <= 3; ++i) {
    FormStep("form " + std::to_string(i), M, std::to_string(i), Upload::kNone);
  }
  FormStep("form with a file box left blank", M, "4", Upload::kBlank);
  FormStep("form with a file", M, "5", Upload::kDisk);
  FormStep("form with a file the page made", M, "7", Upload::kMade);
  Then("history", [] {
    const auto* e =
        app::library::History().Find("http://127.0.0.1:" + HttpPort() + "/form?n=1");
    Expect("new_page", "one visit is recorded, with the page's own title", "1 Identity fixture",
           e ? std::to_string(e->visits) + " " + e->title : "none");
  });
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  Do("private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("private tab", [P] { P()->NewTab("about:blank", true); },
     [P] { return Settled(SelectedPage(P())); });
  FormStep("private form", P, "6", Upload::kNone);
  Then("close the private window", [P] { P()->Close(); });
  LoadStep("page", M, Site("a") + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  EvalStep("blank, then its address", M, "w",
           "(function(){var w=window.open('');if(!w)return 'null';"
           "w.location='/page2.html?viablank';return 'window'})()", true);
  Do("the opened window goes there", [] {}, [] {
    return Settled(SelectedPage(M())) && EndsWith(SelectedPage(M())->committed_url(), "viablank");
  }, 20000);
  Then("window.open('')", [] {
    Expect("new_page", "window.open('') gives the page its window", "window", Value("w"));
  });
  LoadStep("page", M, Site("a") + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  Then("count", [] {
    S().t3 = std::to_string(M()->store().CurrentSpace(M()->session()).today.size());
  });
  EvalStep("without a click", M, "w2", "String(window.open(''))");
  Sleep(1500);
  Then("still blocked", [] {
    Expect("new_page", "a page can't open one by itself", "null", Value("w2"));
    Expect("new_page", "and no tab is added", S().t3,
           std::to_string(M()->store().CurrentSpace(M()->session()).today.size()));
  });
}

BIRCH_TEST_SCENARIO(store_first) {
  LoadStep("page", M, Site("a") + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  EvalStep("store", M, "stored",
           "(localStorage.setItem('k','kept'),document.cookie='k=1; Path=/; Max-Age=86400',"
           "localStorage.getItem('k'))");
  Then("stored", [] { Expect("store_first", "the site stored something", "kept", Value("stored")); });
  LoadStep("leave it", M, Site("b") + "/page1.html",
           [](const std::string& u) { return u.find("//b.") != std::string::npos; });
  Sleep(6000);  // Chromium writes site storage a few seconds later
}

BIRCH_TEST_SCENARIO(store_last) {
  auto read = [](const std::string& key) {
    LoadStep("the site from last time", M, Site("a") + "/page1.html",
             [](const std::string& u) { return u.find("//a.") != std::string::npos; });
    EvalStep("read", M, key,
             "String(localStorage.getItem('k'))+' '+document.cookie.includes('k=1')");
    LoadStep("leave it", M, Site("b") + "/page1.html",
             [](const std::string& u) { return u.find("//b.") != std::string::npos; });
  };
  // BIRCH_CONTROL: only look, to prove the first run's storage was still there.
  if (!platform::Env("BIRCH_CONTROL").empty()) {
    read("before");
    Then("control", [] {
      Expect("store_last", "storage survives a relaunch", "kept true", Value("before"));
    });
    return;
  }
  auto cleared = std::make_shared<bool>(false);
  Do("clear everything, all time", [cleared] {
    app::ClearRequest r;
    r.history = r.site_data = r.cache = true;
    r.range = core::ClearRange::kAll;
    app::ClearBrowsingData(r, [cleared](const app::ClearReport& report) {
      *cleared = true;
      Expect("store_last", "every site could be reached", "0",
             std::to_string(report.engine.storage_unreachable));
    });
  }, [cleared] { return *cleared; }, 20000);
  read("after");
  Then("cleared", [] {
    Expect("store_last", "storage and cookies of an earlier run are cleared", "null false",
           Value("after"));
  });
}

namespace {
void OpenPreview(std::function<ui::MainWindow*()> w) {
  Do("preview", [w] { w()->OpenPeek(Site("b") + "/page1.html"); },
     [w] { return w()->peek_open() && Settled(w()->peek_page()); }, 20000);
  Sleep(1000);
}
}  // namespace

// Ends with the preview open: the harness checks that Aureo quits promptly.
BIRCH_TEST_SCENARIO(peek_quit) {
  Tab("t1", M, &Shared::t1, Site("a") + "/page1.html");
  OpenPreview(M);
  Then("open", [] { Expect("peek_quit", "the preview is open", "yes", YesNo(M()->peek_open())); });
}

BIRCH_TEST_SCENARIO(peek_window) {
  Tab("t1", M, &Shared::t1, Site("a") + "/page1.html");
  Second();
  Tab("t2", B, &Shared::t2, Site("c") + "/page1.html");
  OpenPreview(B);
  Then("close window B", [] { B()->RunCommand("window.close"); });
  Sleep(3000);
  Then("closed", [] {
    Expect("peek_window", "the window with a preview closes", "1",
           std::to_string(app::Shell::Get().windows().size()));
    S().b = nullptr;
  });
}

BIRCH_TEST_SCENARIO(small_things) {
  LoadStep("titled", M, Site("a") + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  LoadStep("untitled", M, Site("a") + "/form?plain",
           [](const std::string& u) { return EndsWith(u, "plain"); });
  Sleep(1500);
  Then("titles", [] {
    const auto* first = app::library::History().Find(Site("a") + "/page1.html");
    const auto* second = app::library::History().Find(Site("a") + "/form?plain");
    Expect("small_things", "each page has its own title in History", "[Aureo fixture page 1] []",
           "[" + (first ? first->title : "-") + "] [" + (second ? second->title : "-") + "]");
  });
  EvalStep("download without a click", M, "f",
           "(function(){var f=document.createElement('iframe');f.src='/download/refused.bin';"
           "document.body.appendChild(f);return 'sent'})()");
  Sleep(2500);
  SidebarClickStep("refuse", M, "refuse", "#ask-deny");
  Sleep(2000);
  Then("downloads", [] {
    Expect("small_things", "the question was asked", "clicked", Value("refuse"));
    Expect("small_things", "a refused download leaves no row", "0",
           std::to_string(app::library::Downloads().Visible(false).size()));
  });
  Do("command bar", [] { M()->OpenCommandBar(false); },
     [] { return M()->command_bar_mode() == "new"; });
  Sleep(1000);
  Then("its page crashes", [] {
    M()->command_bar_page()->DevToolsForTest("Page.crash", nullptr, [](bool, std::string) {});
  });
  Sleep(3000);
  Then("bar gone", [] {
    Expect("small_things", "the crashed command bar is closed", "hidden", M()->command_bar_mode());
    Expect("small_things", "and nothing of it covers the window", "no",
           YesNo(M()->BarOverlayVisibleForTest()));
  });
}

}  // namespace birch::tests
