// BIRCH_TEST=peek (needs BIRCH_PERSIST=1, BIRCH_NONCE, BIRCH_HOSTMAP naming the
// peek*/pvt-peek*/mini-*/histrow hosts, and the harness's launch with the
// address of mini-a.example as an argument): Peek, mini windows, private
// Ctrl/middle-click and History row opening (prompt 8 part 2).
//
//  * a real mouse click (DevTools Input.dispatchMouseEvent: a user gesture
//    with the link transition) on a link to another site opens a preview over
//    the tab: that page, the tab's own page unchanged, no tab added, the same
//    storage context, the strip drawn (host, "Open as tab", the split button);
//  * Esc, the strip's x and a press outside each close it; a link to the same
//    site (another subdomain) and any link from a search engine's page stay in
//    the tab; shift-click previews even the same site;
//  * window.open without a user gesture is still blocked and never previews;
//    with a gesture and window features (a sign-in pop-up) it is a real
//    pop-up window, never a preview or a tab (BIRCH_TEST=popup has the rest);
//  * expanding (strip button, Ctrl+O as a command and as a stroke) makes a tab
//    holding the very same live page;
//  * target=_blank links to another site preview, to the same site open a tab;
//  * a private window never previews (the link just navigates, its page
//    stays private: cookie and storage markers the harness looks for on
//    disk), and Ctrl-click opens another private window, never a tab of
//    the normal store; in a normal window Ctrl-click is a background tab;
//  * a click on a History row opens that page in a new tab;
//  * the link the harness launched Birch with is a mini window (small, no
//    sidebar, its own page), "Open in Birch" moves the live page into a tab;
//    a second launch with another address opens a second mini window.
#include <memory>

#include "app/library_data.h"
#include "app/shell.h"
#include "core/codec.h"
#include "core/ui_channel.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "ui/mini/mini_window.h"
#include "ui/popup/popup_window.h"

#include "include/cef_values.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }
using WindowRef = std::shared_ptr<CefRefPtr<ui::MainWindow>>;

std::string H(const std::string& host) { return "http://" + host + ":" + HttpPort(); }

std::string Committed(engine::Page* page) { return page ? page->committed_url() : std::string("none"); }

engine::Page* TabPage(ui::MainWindow* w) { return SelectedPage(w); }

size_t Tabs(ui::MainWindow* w) { return w->sidebar_titles().size(); }

bool PeekLoaded(ui::MainWindow* w) {
  return w && w->peek_open() && w->peek_page() && Settled(w->peek_page());
}

size_t PrivateWindows() {
  size_t n = 0;
  for (ui::MainWindow* w : app::Shell::Get().windows()) {
    if (w->is_private() && !w->destroyed()) n++;
  }
  return n;
}

// A real left click at the centre of |selector|'s element, with |modifiers|
// (DevTools bit set: Ctrl 2, Shift 8): the page sees a user gesture and the
// link transition, as from a mouse. The point is looked up in the page first.
void ClickStep(const std::string& name, std::function<engine::Page*()> page,
               const std::string& selector, int modifiers) {
  auto key = std::make_shared<std::string>("click:" + name);
  EvalPageStep(name + " (where)", page, *key,
               "(function(){var e=document.querySelector(" + core::ui_channel::JsonQuote(selector) +
                   ");if(!e)return 'missing';var r=e.getBoundingClientRect();"
                   "return Math.round(r.left+r.width/2)+','+Math.round(r.top+r.height/2)})()");
  Do(name,
     [page, key, modifiers] {
       engine::Page* p = page();
       const std::string at = Value(*key);
       const size_t comma = at.find(',');
       if (!p || comma == std::string::npos) {
         platform::Log("peek: click target not found: " + at);
         return;
       }
       const int x = std::atoi(at.c_str()), y = std::atoi(at.c_str() + comma + 1);
       for (const char* type : {"mousePressed", "mouseReleased"}) {
         CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
         params->SetString("type", type);
         params->SetInt("x", x);
         params->SetInt("y", y);
         params->SetString("button", "left");
         params->SetInt("clickCount", 1);
         params->SetInt("modifiers", modifiers);
         p->DevToolsForTest("Input.dispatchMouseEvent", params, [](bool, const std::string&) {});
       }
     },
     [] { return true; }, 2000);
}

// Puts a link to |url| on the page (a big fixed box) and clicks it for real.
void LinkClickStep(const std::string& name, std::function<engine::Page*()> page,
                   const std::string& url, int modifiers = 0, bool blank = false) {
  EvalPageStep(name + " (add link)", page, "addlink",
               "(function(){var o=document.getElementById('plink');if(o)o.remove();"
               "var a=document.createElement('a');a.id='plink';a.href=" + core::ui_channel::JsonQuote(url) +
                   ";" + std::string(blank ? "a.target='_blank';" : "") + "a.textContent='link';a.style.cssText='position:fixed;left:20px;top:20px;"
                   "width:260px;height:44px;display:block;background:#ccc;z-index:99999';"
                   "document.body.appendChild(a);return 'ok'})()");
  ClickStep(name, page, "#plink", modifiers);
}

std::function<engine::Page*()> TabPageOf(std::function<ui::MainWindow*()> w) {
  return [w] { return SelectedPage(w()); };
}

// Clicks |css| in the preview strip's page.
void StripClickStep(const std::string& name, std::function<ui::MainWindow*()> w,
                    const std::string& key, const std::string& css) {
  UiEvalStep(name, [w] { return w()->peek_strip(); }, key,
             "new Promise(function(done){var n=0;(function go(){var e=document.querySelector(" +
                 core::ui_channel::JsonQuote(css) + ");if((!e||e.hidden)&&n++<50){setTimeout(go,100);return}"
                 "if(!e||e.hidden){done('missing');return}e.click();done('clicked')})()})");
}

// What a click on a History row |title| leads to (clicks the row's main part).
std::string HistoryRowClick(const std::string& title) {
  return "new Promise(function(done){var n=0;(function go(){var r=[].find.call("
         "document.querySelectorAll('#history-rows .lib-row'),function(r){return "
         "r.querySelector('.lib-title').textContent===" + core::ui_channel::JsonQuote(title) + "});"
         "if(!r&&n++<50){setTimeout(go,100);return}if(!r){done('missing');return}"
         "r.querySelector('.lib-main').click();done('clicked')})()})";
}

struct State {
  std::string first_tab;
  size_t base_tabs = 0;
  engine::Page* live = nullptr;
  size_t private_windows = 0;
  size_t popups_before = 0;
  std::string peek_url;
  size_t normal_tabs_before = 0;
};

}  // namespace

BIRCH_TEST_SCENARIO(peek) {
  auto st = std::make_shared<State>();
  const std::string nonce = platform::Env("BIRCH_NONCE");
  const std::string a = H("peeka.example"), wa = H("www.peeka.example"), b = H("peekb.example");
  WindowRef priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  auto TabPageM = TabPageOf(M);
  auto PeekPageM = [] { return M()->peek_page(); };

  // ---- a link to another site opens a preview ------------------------------------------
  LoadStep("tab on site A", M, a + "/page1.html", [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  Then("remember the tab", [st] {
    st->first_tab = M()->selected_id().value_or("");
    st->base_tabs = Tabs(M());
    Expect("peek", "no preview before any click", "no", YesNo(M()->peek_open()));
  });
  LinkClickStep("click a link to site B", TabPageM, b + "/page2.html");
  Do("the preview loads", [] {}, [] { return PeekLoaded(M()); }, 30000);
  Then("check the preview", [st, b] {
    Expect("peek", "a link to another site opens a preview", "yes", YesNo(M()->peek_open()));
    Expect("peek", "the preview shows that page", b + "/page2.html", Committed(M()->peek_page()));
    Expect("peek", "the tab itself did not navigate", "yes",
           YesNo(EndsWith(Committed(TabPage(M())), "/page1.html")));
    Expect("peek", "no tab was added", std::to_string(st->base_tabs), std::to_string(Tabs(M())));
    Expect("peek", "the preview belongs to that tab", st->first_tab, M()->peek_source());
    auto normal = engine::Profile::Normal();
    Expect("peek", "preview and tab share one storage context", "yes",
           YesNo(normal->live_pages().count(M()->peek_page()) &&
                 normal->live_pages().count(TabPage(M()))));
    Expect("peek", "the preview is not private", "no", YesNo(M()->peek_page()->is_private()));
    const std::string card = M()->peek_card_for_test();
    Expect("peek", "the card is placed over the page", "yes", YesNo(!card.empty() && card.find(",") != std::string::npos));
  });
  UiEvalStep("the strip shows host and buttons", [] { return M()->peek_strip(); }, "strip",
             "new Promise(function(done){var n=0;(function go(){var h=document.getElementById('host').textContent;"
             "if(!h&&n++<60){setTimeout(go,100);return}"
             "done(h+'|'+(document.getElementById('expand').hidden?'hidden':'shown')+'|'+"
             "(document.getElementById('split').hidden?'hidden':'shown')+'|'+"
             "(document.getElementById('mini-expand').hidden?'hidden':'shown'))})()})");
  Then("check the strip", [] {
    Expect("peek", "the strip: real host, Open as tab, the split button, no mini button",
           "peekb.example|shown|shown|hidden", Value("strip"));
  });
  // The card stays up a moment so the harness can take a screenshot of it.
  Then("the card is up", [] { platform::Log("peek: card up"); });
  Sleep(2500);
  // Esc closes it.
  Do("press Esc", [] { M()->HandleEscape(); }, [] { return !M()->peek_open(); }, 5000);
  Sleep(500);
  Then("Esc closed it", [st] {
    Expect("peek", "Esc closes the preview", "no", YesNo(M()->peek_open()));
    Expect("peek", "the card is taken away", "", M()->peek_card_for_test());
    Expect("peek", "the tab is still the selected one, unchanged", st->first_tab, M()->selected_id().value_or(""));
    Expect("peek", "still no extra tab", std::to_string(st->base_tabs), std::to_string(Tabs(M())));
  });

  // The x button, a synthetic Esc key (logged), a press outside.
  LinkClickStep("click a link to site B again", TabPageM, b + "/page2.html");
  Do("the preview loads again", [] {}, [] { return PeekLoaded(M()); }, 30000);
  StripClickStep("click the strip's x", M, "close-click", "#close");
  Do("x closes it", [] {}, [] { return !M()->peek_open(); }, 5000);
  Then("x closed it", [] {
    Expect("peek", "the x button closes the preview", "clicked,no", Value("close-click") + "," + YesNo(M()->peek_open()));
  });
  LinkClickStep("click a link to site B a third time", TabPageM, b + "/page2.html");
  Do("the preview loads a third time", [] {}, [] { return PeekLoaded(M()); }, 30000);
  Do("a press outside", [] { M()->PeekClickOutsideForTest(); }, [] { return !M()->peek_open(); }, 5000);
  Then("outside closed it", [] {
    Expect("peek", "a press outside the card closes the preview", "no", YesNo(M()->peek_open()));
  });
  LinkClickStep("click a link to site B a fourth time", TabPageM, b + "/page2.html");
  Do("the preview loads a fourth time", [] {}, [] { return PeekLoaded(M()); }, 30000);
  {
    using Clock = std::chrono::steady_clock;
    auto deadline = std::make_shared<Clock::time_point>();
    Do("synthetic Esc key",
       [deadline] {
         *deadline = Clock::now() + std::chrono::seconds(4);
         if (CefRefPtr<CefWindow> w = M()->cef_window()) {
           w->Activate();
           w->SendKeyPress(0x1B, 0);
         }
       },
       [deadline] { return !M()->peek_open() || Clock::now() >= *deadline; }, 5000);
    Then("synthetic Esc result", [] {
      platform::Log("keyboard: synthetic Esc closed the preview: " + YesNo(!M()->peek_open()));
      M()->HandleEscape();
    });
  }

  // ---- links that stay in the tab ---------------------------------------------------------
  LinkClickStep("click a link to the same site (other subdomain)", TabPageM, wa + "/page2.html");
  Do("the tab navigates", [] {}, [wa] { return Committed(TabPage(M())) == wa + "/page2.html" && Settled(TabPage(M())); }, 30000);
  Then("same site stayed", [st] {
    Expect("peek", "a link to the same site stays in the tab", "no", YesNo(M()->peek_open()));
    Expect("peek", "the same tab navigated", st->first_tab, M()->selected_id().value_or(""));
    Expect("peek", "no tab added", std::to_string(st->base_tabs), std::to_string(Tabs(M())));
  });
  LoadStep("a search engine's page", M, H("duckduckgo.com") + "/page1.html",
           [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  LinkClickStep("click a result on it", TabPageM, b + "/page2.html");
  Do("the result opens in the tab", [] {}, [b] { return Committed(TabPage(M())) == b + "/page2.html" && Settled(TabPage(M())); }, 30000);
  Then("excluded site stayed", [] {
    Expect("peek", "a link from a search engine's page opens in the tab", "no", YesNo(M()->peek_open()));
  });

  // ---- target=_blank links go through the same decision ---------------------------------
  LoadStep("site A for target=_blank", M, a + "/page1.html", [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  Then("note tabs for target=_blank", [st] { st->base_tabs = Tabs(M()); });
  LinkClickStep("click a target=_blank link to site B", TabPageM, b + "/page2.html", 0, true);
  Do("target=_blank previews", [] {}, [] { return PeekLoaded(M()); }, 30000);
  Then("check target=_blank other site", [st, b] {
    Expect("peek", "a target=_blank link to another site opens a preview", "yes", YesNo(M()->peek_open()));
    Expect("peek", "...of that page", b + "/page2.html", Committed(M()->peek_page()));
    Expect("peek", "...and adds no tab", std::to_string(st->base_tabs), std::to_string(Tabs(M())));
    M()->HandleEscape();
  });
  LinkClickStep("click a target=_blank link to the same site", TabPageM, wa + "/page2.html", 0, true);
  Do("same-site target=_blank opens a tab", [] {}, [st] { return Tabs(M()) == st->base_tabs + 1; }, 20000);
  Then("check target=_blank same site", [st] {
    Expect("peek", "a target=_blank link to the same site opens a tab", std::to_string(st->base_tabs + 1), std::to_string(Tabs(M())));
    Expect("peek", "...without a preview", "no", YesNo(M()->peek_open()));
    const std::string extra = M()->selected_id().value_or("");
    if (extra != st->first_tab) M()->CloseTab(extra);
  });
  Do("back on the first tab after target=_blank", [st] { M()->SelectTab(st->first_tab); },
     [st] { return M()->selected_id() == st->first_tab && Tabs(M()) == st->base_tabs; }, 10000);

  // ---- script-opened windows never preview ----------------------------------------------
  LoadStep("back to site A", M, a + "/page1.html", [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  Then("note pop-up count", [st] {
    st->popups_before = static_cast<size_t>(engine::Stats().popups_blocked);
    st->base_tabs = Tabs(M());
  });
  EvalStep("window.open without a gesture", M, "popup",
           "(function(){var w=window.open(" + core::ui_channel::JsonQuote(b + "/page2.html") +
               ");return w?'opened':'blocked'})()");
  Sleep(1500);
  Then("no gesture blocked", [st] {
    Expect("peek", "window.open without a gesture is blocked", "yes",
           YesNo(static_cast<size_t>(engine::Stats().popups_blocked) > st->popups_before || Value("popup") == "blocked"));
    Expect("peek", "...and never previews", "no", YesNo(M()->peek_open()));
    Expect("peek", "...and adds no tab", std::to_string(st->base_tabs), std::to_string(Tabs(M())));
  });
  // A window.open WITH features from a click is a real sign-in pop-up window
  // (BIRCH_TEST=popup): never a preview, never a tab.
  EvalStep("window.open with features from a click (a sign-in pop-up)", M, "signin",
           "(function(){var w=window.open(" + core::ui_channel::JsonQuote(b + "/page2.html") +
               ",'signin','width=500,height=600');return w?'opened':'blocked'})()", /*gesture=*/true);
  Do("the sign-in window opens", [] {}, [] { return !app::Shell::Get().popup_windows().empty(); }, 15000);
  Then("sign-in pop-up still works", [st] {
    Expect("peek", "window.open with features from a click is a pop-up window", "1",
           std::to_string(app::Shell::Get().popup_windows().size()));
    Expect("peek", "...and adds no tab", std::to_string(st->base_tabs), std::to_string(Tabs(M())));
    Expect("peek", "...and does not preview", "no", YesNo(M()->peek_open()));
    for (ui::PopupWindow* w : app::Shell::Get().popup_windows()) w->Close();
  });
  Do("the sign-in window closes", [] {}, [] { return app::Shell::Get().popup_windows().empty(); }, 15000);
  Do("back on the first tab", [st] { M()->SelectTab(st->first_tab); },
     [st] { return M()->selected_id() == st->first_tab && Tabs(M()) == st->base_tabs; }, 10000);

  // ---- shift-click previews even the same site ------------------------------------------
  LinkClickStep("shift-click a link to the same site", TabPageM, wa + "/page2.html", 8);
  Do("shift-click previews", [] {}, [] { return PeekLoaded(M()); }, 20000);
  Then("shift-click result", [wa] {
    Expect("peek", "shift-click previews a same-site link", "yes", YesNo(M()->peek_open()));
    Expect("peek", "...that page", wa + "/page2.html", Committed(M()->peek_page()));
    M()->HandleEscape();
  });

  // ---- expand: the same live page becomes a tab --------------------------------------------
  LinkClickStep("click a link to site B (to expand)", TabPageM, b + "/page2.html");
  Do("the preview loads to expand", [] {}, [] { return PeekLoaded(M()); }, 30000);
  Then("remember the live page", [st] {
    st->live = M()->peek_page();
    st->base_tabs = Tabs(M());
  });
  StripClickStep("click Open as tab", M, "expand-click", "#expand");
  Do("it becomes a tab", [] {}, [st] { return !M()->peek_open() && Tabs(M()) == st->base_tabs + 1; }, 15000);
  Then("check the expanded tab", [st, b] {
    Expect("peek", "expanding adds one tab", std::to_string(st->base_tabs + 1), std::to_string(Tabs(M())));
    Expect("peek", "the preview is gone", "no", YesNo(M()->peek_open()));
    Expect("peek", "the new tab holds the very same live page", "yes", YesNo(TabPage(M()) == st->live && st->live));
    Expect("peek", "...showing that address", b + "/page2.html", Committed(TabPage(M())));
    const core::Item* item = M()->store().FindItem(M()->selected_id().value_or(""));
    Expect("peek", "the tab record has the address", b + "/page2.html", item && item->url ? *item->url : "none");
    Expect("peek", "the new tab is selected (not the old one)", "yes", YesNo(M()->selected_id() != st->first_tab));
    Expect("peek", "the old tab is untouched", "yes", YesNo(EndsWith(Committed(M()->PageFor(st->first_tab)), "/page1.html")));
  });
  // Ctrl+O: the command and the stroke.
  Do("back on the first tab again", [st] { M()->SelectTab(st->first_tab); },
     [st] { return M()->selected_id() == st->first_tab; }, 10000);
  LinkClickStep("click a link to site B (Ctrl+O command)", TabPageM, b + "/page1.html");
  Do("the preview loads for Ctrl+O", [] {}, [] { return PeekLoaded(M()); }, 30000);
  Then("note the tab count", [st] { st->base_tabs = Tabs(M()); st->live = M()->peek_page(); });
  Do("run mini.expand", [] { M()->RunCommand("mini.expand"); },
     [st] { return !M()->peek_open() && Tabs(M()) == st->base_tabs + 1; }, 15000);
  Then("command expanded", [st] {
    Expect("peek", "the mini.expand command expands the preview into a tab", "yes",
           YesNo(TabPage(M()) == st->live && st->live));
  });
  Do("back to the first tab for the stroke", [st] { M()->SelectTab(st->first_tab); },
     [st] { return M()->selected_id() == st->first_tab; }, 10000);
  LinkClickStep("click a link to site B (Ctrl+O stroke)", TabPageM, b + "/page2.html");
  Do("the preview loads for the stroke", [] {}, [] { return PeekLoaded(M()); }, 30000);
  Then("note the tab count again", [st] { st->base_tabs = Tabs(M()); st->live = M()->peek_page(); });
  Do("press Ctrl+O", [] { M()->HandleStroke("ctrl+o"); },
     [st] { return !M()->peek_open() && Tabs(M()) == st->base_tabs + 1; }, 15000);
  Then("stroke expanded", [st] {
    Expect("peek", "Ctrl+O expands the preview into a tab", "yes", YesNo(TabPage(M()) == st->live && st->live));
  });
  Do("back to the first tab for Ctrl-click", [st] { M()->SelectTab(st->first_tab); },
     [st] { return M()->selected_id() == st->first_tab; }, 10000);

  // ---- Ctrl-click in a normal window is a background tab ----------------------------------
  Then("note before Ctrl-click", [st] { st->base_tabs = Tabs(M()); st->private_windows = PrivateWindows(); });
  LinkClickStep("Ctrl-click a link to site B", TabPageM, b + "/page1.html", 2);
  Do("a background tab appears", [] {}, [st] { return Tabs(M()) == st->base_tabs + 1; }, 15000);
  Then("Ctrl-click in a normal window", [st] {
    Expect("peek", "Ctrl-click opens a background tab", std::to_string(st->base_tabs + 1), std::to_string(Tabs(M())));
    Expect("peek", "...without a preview", "no", YesNo(M()->peek_open()));
    Expect("peek", "...and the selection stays", st->first_tab, M()->selected_id().value_or(""));
    Expect("peek", "...and no private window", std::to_string(st->private_windows), std::to_string(PrivateWindows()));
  });

  // ---- a private window never previews; its pages stay private ---------------------------------------------
  const std::string pa = H("pvt-peeka.example"), pb = H("pvt-peekb.example");
  Do("open a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("a private tab", [priv, pa] { (*priv)->NewTab(pa + "/page1.html", true); },
     [P] { return Settled(SelectedPage(P())); }, 30000);
  Then("note private tabs", [st, P] { st->base_tabs = Tabs(P()); st->first_tab = P()->selected_id().value_or(""); });
  LinkClickStep("click a link to another site in the private window", TabPageOf(P),
                pb + "/storage?role=peekprivate&nonce=" + nonce);
  Do("the link navigates the private tab", [] {},
     [P, pb] { return Settled(SelectedPage(P())) && StartsWith(Committed(SelectedPage(P())), pb + "/storage"); }, 30000);
  EvalStep("private page sets storage", P, "pcookie",
           "(function(){return document.cookie.indexOf('birchpeekprivate_" + nonce + "')>=0?'yes':'no'})()");
  Then("check the private window's link", [st, P] {
    Expect("peek", "a link to another site in a private window never previews", "no", YesNo(P()->peek_open()));
    Expect("peek", "...the same tab navigates", "yes", YesNo(StartsWith(Committed(SelectedPage(P())), H("pvt-peekb.example") + "/storage")));
    Expect("peek", "...and no tab was added", std::to_string(st->base_tabs), std::to_string(Tabs(P())));
    Expect("peek", "...the page is private and set its cookie (in memory)", "yes|yes",
           YesNo(SelectedPage(P()) && SelectedPage(P())->is_private()) + "|" + Value("pcookie"));
    Expect("peek", "the window's store is not the normal one", "yes", YesNo(&P()->store() != &M()->store()));
  });
  // Ctrl-click in the private window: another private window, never a normal tab.
  Then("note before private Ctrl-click", [st, P] {
    st->normal_tabs_before = Tabs(M());
    st->private_windows = PrivateWindows();
    st->base_tabs = Tabs(P());
  });
  LinkClickStep("Ctrl-click a link in the private window", TabPageOf(P), pb + "/page1.html", 2);
  Do("another private window opens", [] {}, [st] { return PrivateWindows() == st->private_windows + 1; }, 20000);
  Then("check private Ctrl-click", [st, P] {
    Expect("peek", "Ctrl-click in a private window opens another private window", std::to_string(st->private_windows + 1),
           std::to_string(PrivateWindows()));
    Expect("peek", "...and adds no tab to the normal window", std::to_string(st->normal_tabs_before), std::to_string(Tabs(M())));
    Expect("peek", "...and no tab to the private one", std::to_string(st->base_tabs), std::to_string(Tabs(P())));
    bool newest_private = false;
    for (ui::MainWindow* w : app::Shell::Get().windows()) {
      if (w != P() && w->is_private() && !w->destroyed() && Tabs(w) == 1) newest_private = true;
    }
    Expect("peek", "...the new window has that one tab", "yes", YesNo(newest_private));
  });
  Sleep(1500);
  Then("close the private windows", [] {
    for (ui::MainWindow* w : app::Shell::Get().windows()) {
      if (w->is_private() && !w->destroyed()) w->Close();
    }
  });
  Do("private windows gone", [] {}, [] { return PrivateWindows() == 0; }, 20000);
  // A normal preview's storage marker, so the harness's scan has a positive control.
  LinkClickStep("a normal preview with storage", TabPageM, b + "/storage?role=peeknormal&nonce=" + nonce);
  Do("the normal preview loads", [] {}, [] { return PeekLoaded(M()); }, 30000);
  EvalPageStep("normal preview sets storage", PeekPageM, "ncookie",
               "(function(){return document.cookie.indexOf('birchpeeknormal_" + nonce + "')>=0?'yes':'no'})()");
  Then("normal preview storage", [] {
    Expect("peek", "a normal preview sets its cookie", "yes", Value("ncookie"));
    M()->HandleEscape();
  });

  // ---- a History row opens that page in a new tab ------------------------------------------
  const std::string hist = H("histrow.example") + "/page2.html";
  Then("seed one history page", [hist, st] {
    app::library::RecordVisit(hist, "History row page");
    st->base_tabs = Tabs(M());
    Expect("peek", "the History command opens", "yes", YesNo(M()->RunCommand("history.show")));
  });
  SidebarEvalStep("click the History row", M, "histclick", HistoryRowClick("History row page"));
  Do("the page opens in a new tab", [] {},
     [st, hist] { return Tabs(M()) == st->base_tabs + 1 && Committed(TabPage(M())) == hist && Settled(TabPage(M())); }, 30000);
  Then("check the History row", [st, hist] {
    Expect("peek", "clicking a History row", "clicked", Value("histclick"));
    Expect("peek", "...opens that page in a new tab", std::to_string(st->base_tabs + 1), std::to_string(Tabs(M())));
    Expect("peek", "...which is selected and shows it", hist, Committed(TabPage(M())));
  });

  // ---- mini windows: links from other apps ----------------------------------------------
  Then("the launch link is a mini window", [] {
    const auto minis = app::Shell::Get().mini_windows();
    Expect("peek", "Birch started with an address opens one mini window", "1", std::to_string(minis.size()));
  });
  Do("the mini window loads its page", [] {},
     [] {
       const auto minis = app::Shell::Get().mini_windows();
       return !minis.empty() && minis[0]->page() && Settled(minis[0]->page());
     }, 40000);
  UiEvalStep("the mini strip", [] {
    const auto minis = app::Shell::Get().mini_windows();
    return minis.empty() ? nullptr : minis[0]->strip();
  }, "ministrip",
  "new Promise(function(done){var n=0;(function go(){var h=document.getElementById('host').textContent;"
  "if(!h&&n++<60){setTimeout(go,100);return}"
  "done(h+'|'+(document.getElementById('mini-expand').hidden?'hidden':'shown')+'|'+"
  "(document.getElementById('expand').hidden?'hidden':'shown'))})()})");
  Then("the mini window is up", [] {
    const auto minis = app::Shell::Get().mini_windows();
    if (!minis.empty()) minis[0]->Activate();  // in front, for the screenshot
    platform::Log("peek: mini up");
  });
  Sleep(2500);
  Then("check the mini window", [st] {
    const auto minis = app::Shell::Get().mini_windows();
    Expect("peek", "the mini window shows the link's page", H("mini-a.example") + "/page1.html",
           minis.empty() ? "none" : Committed(minis[0]->page()));
    Expect("peek", "...in the current space's storage context", "yes",
           YesNo(!minis.empty() && minis[0]->page() && !minis[0]->page()->is_private() &&
                 engine::Profile::Normal()->live_pages().count(minis[0]->page())));
    Expect("peek", "its strip: host, Open in Birch, no Open as tab", "mini-a.example|shown|hidden", Value("ministrip"));
    Expect("peek", "a mini window is not a tab of the sidebar", std::to_string(st->base_tabs + 1), std::to_string(Tabs(M())));
    platform::Log("peek: ready for second launch");
  });
  // The harness starts Birch again with another address; CEF hands it to this one.
  Do("a second launch with an address", [] {},
     [] { return app::Shell::Get().mini_windows().size() >= 2; }, 60000);
  Then("check the second mini window", [] {
    const auto minis = app::Shell::Get().mini_windows();
    Expect("peek", "a second launch with an address opens a second mini window", "2", std::to_string(minis.size()));
  });
  Do("the second mini window loads", [] {},
     [] {
       const auto minis = app::Shell::Get().mini_windows();
       return minis.size() >= 2 && minis[1]->page() && Settled(minis[1]->page());
     }, 40000);
  Then("check the second page", [] {
    const auto minis = app::Shell::Get().mini_windows();
    Expect("peek", "...showing that address", H("mini-b.example") + "/page2.html",
           minis.size() >= 2 ? Committed(minis[1]->page()) : "none");
  });
  Then("note before Open in Birch", [st] {
    st->base_tabs = Tabs(M());
    const auto minis = app::Shell::Get().mini_windows();
    st->live = minis.empty() ? nullptr : minis[0]->page();
  });
  UiEvalStep("click Open in Birch", [] {
    const auto minis = app::Shell::Get().mini_windows();
    return minis.empty() ? nullptr : minis[0]->strip();
  }, "miniexpand",
  "new Promise(function(done){var e=document.getElementById('mini-expand');"
  "if(!e||e.hidden){done('missing');return}e.click();done('clicked')})");
  Do("the page moves into the sidebar", [] {},
     [st] { return Tabs(M()) == st->base_tabs + 1 && app::Shell::Get().mini_windows().size() == 1; }, 30000);
  Then("check Open in Birch", [st] {
    Expect("peek", "Open in Birch clicked", "clicked", Value("miniexpand"));
    Expect("peek", "...adds one tab to the sidebar", std::to_string(st->base_tabs + 1), std::to_string(Tabs(M())));
    Expect("peek", "...holding the mini window's live page", "yes", YesNo(st->live && TabPage(M()) == st->live));
    Expect("peek", "...showing its address", H("mini-a.example") + "/page1.html", Committed(TabPage(M())));
    Expect("peek", "...and that mini window is gone (one left)", "1", std::to_string(app::Shell::Get().mini_windows().size()));
  });
  Then("open a blank mini window from the browser", [] {
    Expect("peek", "the New Mini Window command runs", "yes", YesNo(M()->RunCommand("mini.new")));
  });
  const auto blank_strip = []() -> engine::UiPage* {
    const auto minis = app::Shell::Get().mini_windows();
    return minis.size() == 2 ? minis.back()->strip() : nullptr;
  };
  UiEvalStep("type in the blank mini window", blank_strip, "mini-address",
             "new Promise(done=>{let attempts=0;(function run(){"
             "const input=document.getElementById('mini-address');"
             "if(input?.hidden!==false&&++attempts<50){setTimeout(run,100);return}"
             "if(!input||input.hidden){done('missing');return}"
             // The field shows (peek.show) one message before it is focused
             // (address.focus), so wait for the focus too, within the same 5 s.
             "if(document.activeElement!==input&&++attempts<50){setTimeout(run,100);return}"
             "const ready=document.activeElement===input&&input.value===''&&"
             "input.placeholder==='Search or enter address'&&document.getElementById('lock').hidden;"
             "input.value='" + hist + "';"
             "input.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));"
             "done(ready?'focused':'unfocused');})()})");
  Do("the typed address loads in the mini window", [] {}, [hist] {
    const auto minis = app::Shell::Get().mini_windows();
    return minis.size() == 2 && Settled(minis.back()->page()) && Committed(minis.back()->page()) == hist;
  }, 30000);
  Then("another login profile cannot take the live page", [] {
    Expect("peek", "a blank mini shows a focused address prompt with no security indicator",
           "focused", Value("mini-address"));
    const auto minis = app::Shell::Get().mini_windows();
    if (minis.size() != 2) return;
    const std::string original = M()->session().current_space_id;
    const std::string isolated = M()->store().AddSpace("Different login");
    M()->store().SetSeparateLogins(isolated, true);
    M()->SelectSpace(isolated);
    auto* page = minis.back()->page();
    minis.back()->Expand();
    Expect("peek", "the mini page stays open across a login profile boundary", "yes",
           YesNo(page && minis.back()->page() == page && !M()->CurrentProfile()->live_pages().count(page)));
    M()->SelectSpace(original);
  });
  Sleep(1000);
}

}  // namespace birch::tests
