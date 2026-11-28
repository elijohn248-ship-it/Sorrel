// BIRCH_TEST=find: Find on page (cx-peek-split-library). Fixture pages hold
// known repeated words (find.html: alpha x3, beta x3, gamma x3, zebra x1,
// any case; find-b.html: alpha x5). The bar's page is driven the way a
// person would (typing into its field, Enter, Esc, the Done button) through
// DevTools events on the UI page; the strokes go through the window's own
// shortcut table (HandleStroke), and the count comes from Chromium.
//
//  * Ctrl+F opens a bar centred along the bottom of the page (12 px up, at
//    most 460 px wide); typing searches shortly after; "1 of 3" counts;
//    Enter / Ctrl+G / F3 next and Shift+Enter / Ctrl+Shift+G / Shift+F3
//    previous, both wrapping; case-insensitive; "No matches";
//  * a query full of quotes, backticks and script stays data (no script runs
//    in the bar or the page);
//  * Esc closes it and the keyboard goes back to the page; Ctrl+G with the
//    bar closed reopens it on the last query; Ctrl+F while open selects the
//    field text; the Done button closes it;
//  * another address closes it, a #fragment does not; another tab closes it;
//  * in a split view the bar follows the focused pane (and re-searches), and
//    separating the split closes it;
//  * a private window, a mini window and a sign-in pop-up each have a bar;
//  * the queries are never logged (the harness scans the scratch folder for
//    them after Birch quit).
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <sstream>

#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "ui/mini/mini_window.h"
#include "ui/popup/popup_window.h"

namespace birch::tests {

namespace {

using BarFn = std::function<ui::FindBar*()>;

ui::MainWindow* M() { return Main(); }
ui::FindBar* MainBar() { return M() ? M()->find_bar() : nullptr; }

engine::UiPage* PageOf(const BarFn& bar) {
  ui::FindBar* b = bar();
  return b ? b->page() : nullptr;
}

std::string Js(const std::string& text) { return core::ui_channel::JsonQuote(text); }

// Types |text| into the bar's field (its own input handler runs, then the
// page's 120 ms debounce sends find.query).
void TypeStep(const std::string& name, BarFn bar, const std::string& text) {
  UiEvalStep(name, [bar] { return PageOf(bar); }, "typed",
             "new Promise(function(done){var i=document.getElementById('text'),n=0;(function go(){"
             "if(document.getElementById('bar').hidden&&n++<50){setTimeout(go,100);return}"
             "i.value=" + Js(text) + ";i.dispatchEvent(new Event('input',{bubbles:true}));done('typed')})()})");
}

// A key pressed in the bar's field.
void KeyStep(const std::string& name, BarFn bar, const std::string& key, bool shift = false) {
  UiEvalStep(name, [bar] { return PageOf(bar); }, "key",
             "new Promise(function(done){var i=document.getElementById('text');"
             "i.dispatchEvent(new KeyboardEvent('keydown',{key:" + Js(key) + ",shiftKey:" +
             (shift ? "true" : "false") + ",bubbles:true}));done('pressed')})");
}

// Waits for the bar's count line to be |expected|, then checks it.
void LabelStep(const std::string& what, BarFn bar, const std::string& expected, int timeout_ms = 12000) {
  Do("wait: " + what, [] {},
     [bar, expected] { ui::FindBar* b = bar(); return b && b->label() == expected; }, timeout_ms);
  Then("check: " + what, [bar, what, expected] {
    ui::FindBar* b = bar();
    Expect("find", what, expected, b ? b->label() : std::string("no bar"));
  });
}

// The same for a count only (after Esc and Ctrl+G the active match may be any).
void CountStep(const std::string& what, BarFn bar, int total, int timeout_ms = 12000) {
  Do("wait: " + what, [] {},
     [bar, total] { ui::FindBar* b = bar(); return b && b->count() == total && b->active() >= 1; }, timeout_ms);
  Then("check: " + what, [bar, what, total] {
    ui::FindBar* b = bar();
    Expect("find", what, std::to_string(total), b ? std::to_string(b->count()) : std::string("no bar"));
  });
}

bool BarOpen(const BarFn& bar) {
  ui::FindBar* b = bar();
  return b && b->is_open() && b->overlay_visible() && b->page() && b->page()->ready();
}

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
};
Rect ParseRect(std::string s) {
  Rect r;
  std::replace(s.begin(), s.end(), ',', ' ');
  std::istringstream in(s);
  in >> r.x >> r.y >> r.w >> r.h;
  return r;
}
Rect PaneRect(engine::Page* page) {
  Rect r;
  if (!page || !page->view()) return r;
  CefPoint origin(0, 0);
  page->view()->ConvertPointToWindow(origin);
  const CefSize size = page->view()->GetSize();
  r.x = origin.x;
  r.y = origin.y;
  r.w = size.width;
  r.h = size.height;
  return r;
}
std::string Str(int v) { return std::to_string(v); }

// Opens the bar with Ctrl+F in the selected tab of the main window.
void OpenBar(const std::string& name) {
  Do(name, [] { M()->HandleStroke("ctrl+f"); }, [] { return BarOpen(MainBar); }, 15000);
}

struct State {
  std::string a, b;
  engine::Page* pa = nullptr;
  engine::Page* pb = nullptr;
  Rect bar;
};

size_t Popups() { return app::Shell::Get().popup_windows().size(); }
engine::Page* PopupPage() {
  auto all = app::Shell::Get().popup_windows();
  return all.empty() || all.back()->destroyed() ? nullptr : all.back()->page();
}
ui::FindBar* PopupBar() {
  auto all = app::Shell::Get().popup_windows();
  return all.empty() || all.back()->destroyed() ? nullptr : all.back()->find_bar();
}
ui::FindBar* MiniBar() {
  auto all = app::Shell::Get().mini_windows();
  return all.empty() || all.back()->destroyed() ? nullptr : all.back()->find_bar();
}
engine::Page* MiniPage() {
  auto all = app::Shell::Get().mini_windows();
  return all.empty() || all.back()->destroyed() ? nullptr : all.back()->page();
}

}  // namespace

BIRCH_TEST_SCENARIO(find) {
  auto st = std::make_shared<State>();
  const std::string site = Site("find"), other = Site("findb");
  const std::string page_a = site + "/find.html", page_b = other + "/find-b.html";
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto PrivBar = [priv]() -> ui::FindBar* { return priv->get() ? priv->get()->find_bar() : nullptr; };

  LoadStep("fixture page A", M, page_a, [](const std::string& u) { return EndsWith(u, "/find.html"); });
  Then("note tab A", [st] {
    st->a = M()->selected_id().value_or("");
    st->pa = SelectedPage(M());
    Expect("find", "no bar before Ctrl+F", "no", YesNo(M()->find_open() || M()->find_bar()->overlay_visible()));
  });

  // ---- Ctrl+F: a bar centred along the bottom ---------------------------------------------------
  OpenBar("Ctrl+F opens the bar");
  Then("check the bar's place", [st] {
    const Rect pane = PaneRect(st->pa);
    const Rect bar = ParseRect(MainBar()->BoundsForTest());
    st->bar = bar;
    Expect("find", "the bar is open and its page runs", "yes", YesNo(BarOpen(MainBar)));
    Expect("find", "...at most 460 px wide, 36 px tall", "yes", YesNo(bar.w > 200 && bar.w <= 460 && bar.h == 36));
    Expect("find", "...centred in the page", "yes", YesNo(std::abs((bar.x + bar.w / 2) - (pane.x + pane.w / 2)) <= 2));
    Expect("find", "...12 px above the page's bottom edge", "12", Str(pane.y + pane.h - (bar.y + bar.h)));
    Expect("find", "...inside the page", "yes", YesNo(bar.x >= pane.x && bar.x + bar.w <= pane.x + pane.w && bar.y >= pane.y));
    Expect("find", "Esc is now held for the bar", "yes", YesNo(M()->find_open()));
  });
  UiEvalStep("the bar page's state", [] { return PageOf(MainBar); }, "shown",
             "new Promise(function(done){var n=0;(function go(){var i=document.getElementById('text');"
             "if(document.getElementById('bar').hidden&&n++<50){setTimeout(go,100);return}"
             "done(String(document.activeElement===i)+'|'+i.placeholder+'|'+i.value.length)})()})");
  Then("check the field has the keyboard", [] {
    Expect("find", "the field has the keyboard and is empty", "true|Find on page|0", Value("shown"));
  });

  // ---- counting, next, previous, wrapping --------------------------------------------------------
  TypeStep("type alpha", MainBar, "alpha");
  LabelStep("typing 'alpha' counts three matches", MainBar, "1 of 3");
  UiEvalStep("the bar shows the count", [] { return PageOf(MainBar); }, "count",
             "document.getElementById('count').textContent");
  Then("check the DOM count", [] { Expect("find", "the count line is drawn as text", "1 of 3", Value("count")); });
  KeyStep("Enter", MainBar, "Enter");
  LabelStep("Enter goes to the next match", MainBar, "2 of 3");
  Then("Ctrl+G", [] { Expect("find", "Ctrl+G is handled", "yes", YesNo(M()->HandleStroke("ctrl+g"))); });
  LabelStep("Ctrl+G goes to the next match", MainBar, "3 of 3");
  Then("F3", [] { Expect("find", "F3 is handled", "yes", YesNo(M()->HandleStroke("f3"))); });
  LabelStep("F3 wraps to the first match", MainBar, "1 of 3");
  KeyStep("Shift+Enter", MainBar, "Enter", /*shift=*/true);
  LabelStep("Shift+Enter wraps back to the last", MainBar, "3 of 3");
  Then("Shift+F3", [] { Expect("find", "Shift+F3 is handled", "yes", YesNo(M()->HandleStroke("shift+f3"))); });
  LabelStep("Shift+F3 goes to the previous match", MainBar, "2 of 3");
  Then("Ctrl+Shift+G", [] { Expect("find", "Ctrl+Shift+G is handled", "yes", YesNo(M()->HandleStroke("ctrl+shift+g"))); });
  LabelStep("Ctrl+Shift+G goes to the previous match", MainBar, "1 of 3");

  // ---- case-insensitive, no match ----------------------------------------------------------------
  TypeStep("type ALPHA", MainBar, "ALPHA");
  LabelStep("ALPHA matches the same three", MainBar, "1 of 3");
  TypeStep("type bEtA", MainBar, "bEtA");
  LabelStep("bEtA matches three", MainBar, "1 of 3");
  TypeStep("type GAMMA", MainBar, "GAMMA");
  LabelStep("GAMMA matches three", MainBar, "1 of 3");
  TypeStep("type zzzz", MainBar, "zzzz");
  LabelStep("a word that is not there", MainBar, "No matches");
  UiEvalStep("the no-match line is marked", [] { return PageOf(MainBar); }, "none",
             "document.getElementById('count').className");
  Then("check the marker", [] { Expect("find", "the count line is marked as no match", "none", Value("none")); });
  TypeStep("type zebra", MainBar, "zebra");
  LabelStep("one match", MainBar, "1 of 1");

  // ---- data, never script ---------------------------------------------------------------------------
  TypeStep("type quotes and backticks", MainBar,
           "\"hello there\" and typed `code` then ${x}");
  LabelStep("a query full of quotes and backticks finds its text", MainBar, "1 of 1");
  TypeStep("type a script-looking query", MainBar, "\");window.__pwn=1;//'`${window.__pwn=1}");
  LabelStep("a script-looking query is just text", MainBar, "No matches");
  EvalStep("the web page ran nothing", M, "pwn-page", "typeof window.__pwn");
  UiEvalStep("the bar ran nothing", [] { return PageOf(MainBar); }, "pwn-bar", "typeof window.__pwn");
  Then("check nothing ran", [] {
    Expect("find", "no script ran in the web page", "undefined", Value("pwn-page"));
    Expect("find", "no script ran in the bar", "undefined", Value("pwn-bar"));
  });
  TypeStep("a marker query for the disk scan", MainBar, "xqzmarkerfind");
  LabelStep("the marker finds nothing", MainBar, "No matches");

  // ---- Ctrl+F while open selects the field; Esc closes and gives the keyboard back ------------------------
  TypeStep("type alpha again", MainBar, "alpha");
  CountStep("alpha counts three again", MainBar, 3);
  Then("Ctrl+F again", [] { Expect("find", "Ctrl+F while open is handled", "yes", YesNo(M()->HandleStroke("ctrl+f"))); });
  UiEvalStep("the field text is selected", [] { return PageOf(MainBar); }, "selected",
             "new Promise(function(done){setTimeout(function(){var i=document.getElementById('text');"
             "done(String(document.activeElement===i)+'|'+i.selectionStart+'|'+i.selectionEnd+'|'+i.value.length)},300)})");
  Then("check the selection", [] {
    Expect("find", "Ctrl+F while open selects the whole field text", "true|0|5|5", Value("selected"));
    Expect("find", "...and the bar is still the one bar", "yes", YesNo(M()->find_open()));
  });
  KeyStep("Esc", MainBar, "Escape");
  Do("the bar closes", [] {}, [] { return !M()->find_open() && !MainBar()->overlay_visible(); }, 10000);
  Do("the page has the keyboard", [] {}, [] { return SelectedPage(M())->HasFocus(); }, 8000);
  Then("check Esc", [] {
    Expect("find", "Esc closed the bar", "no", YesNo(M()->find_open()));
    Expect("find", "...the overlay went away after the slide", "no", YesNo(MainBar()->overlay_visible()));
    Expect("find", "...and the keyboard went back to the page", "yes", YesNo(SelectedPage(M())->HasFocus()));
  });
  Then("Ctrl+G with the bar closed", [] { Expect("find", "Ctrl+G is handled", "yes", YesNo(M()->HandleStroke("ctrl+g"))); });
  Do("it reopens on the last query", [] {}, [] { return BarOpen(MainBar); }, 10000);
  CountStep("...and searches it", MainBar, 3);
  Then("check the last query", [] { Expect("find", "the field holds the last query", "alpha", MainBar()->query()); });
  UiEvalStep("click Done", [] { return PageOf(MainBar); }, "done",
             "new Promise(function(done){document.getElementById('done').click();done('clicked')})");
  Do("Done closes the bar", [] {}, [] { return !M()->find_open(); }, 10000);
  Do("the keyboard is back in the page", [] {}, [] { return SelectedPage(M())->HasFocus(); }, 8000);
  Then("check Done", [] {
    Expect("find", "Done closed the bar", "no", YesNo(M()->find_open()));
    Expect("find", "...and gave the keyboard back to the page", "yes", YesNo(SelectedPage(M())->HasFocus()));
  });

  // ---- navigation: #fragment keeps the bar, another address closes it -----------------------------------------
  OpenBar("open the bar again");
  TypeStep("type alpha", MainBar, "alpha");
  CountStep("three matches again (the match it was on stays)", MainBar, 3);
  LoadStep("go to #frag on the same page", M, page_a + "#frag",
           [](const std::string& u) { return EndsWith(u, "#frag"); });
  Sleep(600);
  Then("check the fragment", [] {
    Expect("find", "a #fragment keeps the bar open", "yes", YesNo(M()->find_open()));
  });
  LoadStep("go to the other page", M, page_b, [](const std::string& u) { return EndsWith(u, "/find-b.html"); });
  Do("the bar closes with the navigation", [] {}, [] { return !M()->find_open(); }, 10000);
  Then("check the navigation", [] {
    Expect("find", "another address closes the bar", "no", YesNo(M()->find_open()));
  });

  // ---- another tab closes it ------------------------------------------------------------------------------
  LoadStep("back to page A", M, page_a, [](const std::string& u) { return EndsWith(u, "/find.html"); });
  Then("the page is A again", [st] { st->pa = SelectedPage(M()); });
  OpenBar("open the bar in A");
  Do("open a new tab", [st, page_b] { st->b = M()->NewTab(page_b, true); },
     [st] { return M()->selected_id() == st->b && M()->PageFor(st->b) && Settled(M()->PageFor(st->b)); }, 30000);
  Then("check the tab switch", [] {
    Expect("find", "switching tab closes the bar", "no", YesNo(M()->find_open()));
  });
  Then("back to A", [st] { M()->SelectTab(st->a); });
  Do("A is selected", [] {}, [st] { return M()->selected_id() == st->a && Settled(M()->PageFor(st->a)); }, 15000);
  Then("the bar is closed in A", [] { Expect("find", "...and stays closed coming back", "no", YesNo(M()->find_open())); });

  // ---- split view: the bar follows the focused pane --------------------------------------------------------
  Then("split A with B", [st] {
    st->pa = M()->PageFor(st->a);
    st->pb = M()->PageFor(st->b);
    M()->MakeSplitOf(st->a, st->b);
  });
  Do("both panes are up", [] {},
     [st] { return M()->split_shown() && Settled(M()->PageFor(st->a)) && Settled(M()->PageFor(st->b)); }, 30000);
  Then("focus A", [st] { M()->SelectTab(st->a); });
  Do("A is focused", [] {}, [st] { return M()->selected_id() == st->a; }, 8000);
  OpenBar("open the bar in pane A");
  TypeStep("type alpha", MainBar, "alpha");
  CountStep("pane A has three", MainBar, 3);
  Then("note the bar in A", [st] {
    st->bar = ParseRect(MainBar()->BoundsForTest());
    const Rect pane = PaneRect(M()->PageFor(st->a));
    Expect("find", "the bar sits at the bottom of pane A", "yes",
           YesNo(st->bar.x >= pane.x && st->bar.x + st->bar.w <= pane.x + pane.w &&
                 pane.y + pane.h - (st->bar.y + st->bar.h) == 12));
    Expect("find", "...and searches pane A's page", "yes", YesNo(MainBar()->target() == M()->PageFor(st->a)));
  });
  Then("the keyboard goes to pane B", [st] { M()->SelectTab(st->b); });
  LabelStep("the bar followed to pane B and searched again", MainBar, "1 of 5");
  Then("check the follow", [st] {
    const Rect now = ParseRect(MainBar()->BoundsForTest());
    const Rect pane = PaneRect(M()->PageFor(st->b));
    Expect("find", "the bar stayed open", "yes", YesNo(M()->find_open()));
    Expect("find", "...searches pane B's page now", "yes", YesNo(MainBar()->target() == M()->PageFor(st->b)));
    Expect("find", "...and moved into pane B", "yes",
           YesNo(now.x != st->bar.x && now.x >= pane.x && now.x + now.w <= pane.x + pane.w));
  });
  Then("a screenshot moment (the bar in the right pane of a split)", [] { platform::Log("find: shot split"); });
  Sleep(3500);
  Sleep(900);  // a pane taking the keyboard within 700 ms of Birch moving it is not a click
  Do("a click-like focus move back to pane A", [st] { M()->PageFor(st->a)->Focus(); },
     [st] { return M()->selected_id() == st->a; }, 8000);
  LabelStep("the bar followed back to pane A", MainBar, "1 of 3");
  Then("separate the split", [] { M()->RunCommand("split.separate"); });
  Do("the bar closes when the split comes apart", [] {}, [] { return !M()->find_open() && !M()->split_shown(); }, 10000);
  Then("check the separation", [] { Expect("find", "separating the split closes the bar", "no", YesNo(M()->find_open())); });

  // ---- a private window has its own bar ---------------------------------------------------------------------
  Do("open a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("a private tab on the fixture", [priv, page_a] { (*priv)->NewTab(page_a, true); },
     [priv] { return priv->get() && Settled(SelectedPage(priv->get())); }, 30000);
  Do("Ctrl+F in the private window", [priv] { priv->get()->HandleStroke("ctrl+f"); },
     [PrivBar] { return BarOpen(PrivBar); }, 15000);
  TypeStep("type alpha in the private bar", PrivBar, "alpha");
  LabelStep("the private window counts three", PrivBar, "1 of 3");
  TypeStep("a private marker query", PrivBar, "xqzprivatefind");
  LabelStep("...the private marker finds nothing", PrivBar, "No matches");
  UiEvalStep("the private bar is drawn private", [PrivBar] { return PageOf(PrivBar); }, "pclass",
             "document.documentElement.classList.contains('private')");
  Then("check the private bar", [priv] {
    Expect("find", "the private window has its own bar", "yes", YesNo(priv->get()->find_open()));
    Expect("find", "...which is not the normal window's bar", "no", YesNo(MainBar() == priv->get()->find_bar()));
    Expect("find", "...and is drawn in the private look", "true", Value("pclass"));
    Expect("find", "...searching a private page", "yes", YesNo(priv->get()->find_bar()->target() &&
                                                                priv->get()->find_bar()->target()->is_private()));
  });
  KeyStep("Esc in the private bar", PrivBar, "Escape");
  Do("the private bar closes", [] {}, [priv] { return !priv->get()->find_open(); }, 10000);

  // ---- a mini window has its own bar ----------------------------------------------------------------------------
  Then("open a mini window", [page_a] {
    Expect("find", "the mini window opened", "yes", YesNo(app::Shell::Get().OpenMini(page_a) != nullptr));
  });
  Do("the mini window's page is up", [] {}, [] { return MiniPage() && Settled(MiniPage()) && MiniBar(); }, 30000);
  Do("open the mini window's bar", [] { MiniBar()->Show(); }, [] { return BarOpen(MiniBar); }, 15000);
  TypeStep("type alpha in the mini bar", MiniBar, "alpha");
  LabelStep("the mini window counts three", MiniBar, "1 of 3");
  Then("check the mini bar", [] {
    Expect("find", "the mini window's bar searches its own page", "yes", YesNo(MiniBar()->target() == MiniPage()));
    Expect("find", "...a different bar from the main window's", "no", YesNo(MiniBar() == MainBar()));
    const Rect pane = PaneRect(MiniPage());
    const Rect bar = ParseRect(MiniBar()->BoundsForTest());
    Expect("find", "...along the bottom of the mini window's page", "yes",
           YesNo(bar.w > 0 && pane.y + pane.h - (bar.y + bar.h) == 12));
  });
  Then("close the mini bar", [] { MiniBar()->Close(true); });
  Do("the mini bar is closed", [] {}, [] { return !MiniBar()->is_open(); }, 8000);

  // ---- a sign-in pop-up has its own bar ----------------------------------------------------------------------------
  LoadStep("the pop-up opener page", M, Site("rp") + "/popup-opener.html",
           [](const std::string& u) { return EndsWith(u, "/popup-opener.html"); });
  EvalStep("click: open a pop-up that stays", M, "open", "openFeatured('?stay=1')", /*gesture=*/true);
  Do("the pop-up window opens", [] {},
     [] { return Popups() == 1 && Settled(PopupPage()) && PopupBar(); }, 30000);
  Do("open the pop-up's bar", [] { PopupBar()->Show(); }, [] { return BarOpen(PopupBar); }, 15000);
  TypeStep("type identity in the pop-up's bar", PopupBar, "identity");
  LabelStep("the pop-up counts one", PopupBar, "1 of 1");
  Then("check the pop-up bar", [] {
    Expect("find", "the pop-up's bar searches the pop-up's page", "yes", YesNo(PopupBar()->target() == PopupPage()));
    Expect("find", "...a different bar from the main window's", "no", YesNo(PopupBar() == MainBar()));
  });
  // Leave the mini window and the pop-up open: quitting must close them (and
  // the bars' pages) cleanly.
}

}  // namespace birch::tests
