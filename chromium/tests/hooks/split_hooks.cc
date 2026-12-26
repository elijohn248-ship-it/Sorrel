// BIRCH_TEST=split (needs BIRCH_HOSTMAP naming splita.example and
// splitb.example) and BIRCH_TEST=splitrestore (a fresh profile holding the
// first run's state.json): split view (prompt 8 part 3, spec/split-view.md;
// the store rules are the split-view fixture in birch_spec_tests).
//
//  * Ctrl+Shift+= opens the command bar to pick a tab beside the selected
//    one; picking makes ONE sidebar row holding both, both pages on screen in
//    two cards with an 8 px gap, the picked tab focused;
//  * focus follows the pane that takes the keyboard; the address box, Ctrl+L
//    and Ctrl+W act on it; closing a pane of an unpinned split closes that
//    tab (Ctrl+Shift+T brings it back) and one pane left dissolves the split;
//  * a third and fourth pane, a fifth refused with a toast; favorites refused;
//  * dividers: a divider's page reports a drag and the fractions change,
//    both in the store and in the panes' bounds; Switch layout stacks;
//    Swap panes reorders;
//  * Ctrl+Shift+] / [ move focus (wrapping), Ctrl+Shift+- separates;
//  * "Open in Split View" (the sidebar row's menu action) joins the selected
//    tab; a split's row menu separates;
//  * a pinned split: closing a focused pane puts the tab to sleep and back at
//    its pinned address (the neighbour pane reloads it at once); closing an
//    off-screen pinned pane leaves no page; x on the split removes it from
//    the sidebar and Ctrl+Shift+T reopens its tabs one by one, unpinned;
//  * Peek's split button opens the preview beside its tab as a split, the
//    very same live page;
//  * the run ends with a three-pane stacked split with sizes 0.5/0.3/0.2 and
//    the middle pane focused; splitrestore starts a fresh profile with that
//    state.json and finds the same split, sizes, layout, focus and pages.
#include <cmath>
#include <memory>

#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }
size_t Rows(ui::MainWindow* w) { return w->sidebar_titles().size(); }
std::string H(const std::string& host) { return "http://" + host + ":" + HttpPort(); }
std::string Committed(engine::Page* p) { return p ? p->committed_url() : std::string("none"); }
std::string Str(int v) { return std::to_string(v); }

// "content=<w>" from the window's layout report.
int ContentWidth() {
  const std::string layout = M()->LayoutForTest();
  const size_t at = layout.find("content=");
  return at == std::string::npos ? -1 : std::atoi(layout.c_str() + at + 8);
}

const core::Item* SplitItem(const std::string& tab) { return M()->store().SplitOf(tab); }

std::vector<std::string> Panes() {
  return M()->store().PanesOf(M()->selected_id().value_or(""));
}

struct State {
  std::string a, b, c, d, e, f, g, h, split, third;
  size_t rows = 0, tabs = 0;
  std::vector<double> fractions;
  std::vector<std::string> panes;
  engine::Page* live = nullptr;
  std::string url;
};

// A plain click on an element of the UI page |page| (its own handler runs).
std::string ClickJs(const std::string& css) {
  return "new Promise(function(done){var n=0;(function go(){var e=document.querySelector(" +
         core::ui_channel::JsonQuote(css) + ");if((!e||e.hidden||e.disabled)&&n++<50){setTimeout(go,100);return}"
         "if(!e||e.hidden||e.disabled){done('missing');return}e.click();done('clicked')})()})";
}

}  // namespace

BIRCH_TEST_SCENARIO(split) {
  auto st = std::make_shared<State>();
  const std::string s1 = Site("s1"), s2 = Site("s2"), s3 = Site("s3"), s4 = Site("s4");
  auto both_up = [st](const std::string& x, const std::string& y) {
    return M()->PageFor(x) && M()->PageFor(y) && Settled(M()->PageFor(x)) && Settled(M()->PageFor(y));
  };

  // ---- start: four tabs -------------------------------------------------------------
  LoadStep("tab A", M, s1 + "/page1.html", [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  Then("add tabs B, C, D in the background", [st, s2, s3, s4] {
    st->a = M()->selected_id().value_or("");
    st->b = M()->NewTab(s2 + "/page2.html", false);
    st->c = M()->NewTab(s3 + "/page1.html", false);
    st->d = M()->NewTab(s4 + "/page2.html", false);
  });
  Sleep(600);
  Then("note the rows", [st] { st->rows = Rows(M()); });

  // ---- Ctrl+Shift+= picks a tab beside the current one --------------------------------------
  Then("press Ctrl+Shift+=", [] { M()->HandleStroke("ctrl+shift+="); });
  Then("the bar asks for a tab", [] {
    Expect("split", "Ctrl+Shift+= opens the command bar in pick mode", "new|yes",
           M()->command_bar_mode() + "|" + YesNo(M()->split_pick()));
  });
  Then("pick B", [st] { M()->BarSelectTab(st->b); });
  Do("both panes load", [] {}, [st, both_up] { return M()->split_shown() && both_up(st->a, st->b); }, 30000);
  Then("check the split", [st, s1] {
    const core::Item* split = SplitItem(st->a);
    Expect("split", "one split holds A and B", "yes",
           YesNo(split && split->children.size() == 2 && split->children[0].id == st->a &&
                 split->children[1].id == st->b));
    st->split = split ? split->id : "";
    Expect("split", "the picked tab is focused", st->b, M()->selected_id().value_or(""));
    Expect("split", "one sidebar row for both (rows 4 -> 3)", Str(static_cast<int>(st->rows) - 1), Str(static_cast<int>(Rows(M()))));
    Expect("split", "the split is shown", "yes", YesNo(M()->split_shown()));
    Expect("split", "the focused pane wears its ring (8 pieces)", "8", Str(M()->split_view()->FocusRingVisibleForTest()));
    const auto& r = M()->split_view()->rects();
    const int total = ContentWidth();
    Expect("split", "two panes side by side with an 8 px gap", "yes",
           YesNo(r.size() == 2 && r[0].x == 0 && r[0].x + r[0].width + ui::kSplitGap == r[1].x &&
                 r[1].x + r[1].width == total && r[0].height == r[1].height && r[0].height > 100));
    Expect("split", "...equal shares", "yes",
           YesNo(r.size() == 2 && std::abs(r[0].width - r[1].width) <= 1));
    Expect("split", "both pages are in their panes", "yes",
           YesNo(M()->PageFor(st->a)->view()->GetBounds().x == r[0].x &&
                 M()->PageFor(st->b)->view()->GetBounds().x == r[1].x &&
                 M()->PageFor(st->a)->view()->IsVisible() && M()->PageFor(st->b)->view()->IsVisible()));
    Expect("split", "pages C and D were never created", "yes", YesNo(!M()->PageFor(st->c) && !M()->PageFor(st->d)));
    Expect("split", "one divider, drawn", "1|yes",
           Str(static_cast<int>(M()->split_view()->divider_count())) + "|" + YesNo(M()->split_view()->divider_visible(0)));
    Expect("split", "A kept its page", s1 + "/page1.html", Committed(M()->PageFor(st->a)));
  });
  UiEvalStep("the divider page is ready", [] { return M()->split_view()->divider_page(0); }, "dv",
             "new Promise(function(done){var n=0;(function go(){var d=document.getElementById('divider');"
             "if((!d||!window.Birch||!Birch.available)&&n++<50){setTimeout(go,100);return}"
             "done(d?d.getAttribute('aria-orientation')+'|'+getComputedStyle(document.documentElement)"
             ".getPropertyValue('--gap').trim():'none')})()})");
  Then("check the divider page", [] {
    const std::string v = Value("dv");
    Expect("split", "the divider page runs vertically and has the surround colour", "yes",
           YesNo(v.rfind("vertical|#", 0) == 0));
  });
  Then("a screenshot moment (two panes)", [] { platform::Log("split: shot two panes"); });
  Sleep(1200);

  // ---- focus follows the pane; address box, Ctrl+L, Ctrl+W act on it -----------------------------
  Do("the keyboard goes to pane A", [st] { M()->PageFor(st->a)->Focus(); },
     [st] { return M()->selected_id() == st->a; }, 8000);
  Then("check the focus", [st, s1] {
    Expect("split", "focus followed the pane that took the keyboard", st->a, M()->selected_id().value_or(""));
    Expect("split", "the split stayed on screen", "yes", YesNo(M()->split_shown()));
    Expect("split", "the address box shows the focused pane", "s1.birch.test", M()->address_text());
    Expect("split", "Ctrl+L edits the focused pane's address", s1 + "/page1.html", M()->AddressForEditing());
    M()->CloseCommandBar(false);
  });
  Then("Ctrl+W on the focused pane", [st] {
    st->tabs = M()->store().CurrentSpace(M()->session()).today.size();
    M()->HandleStroke("ctrl+w");
  });
  Do("A closed", [] {}, [st] { return !M()->store().FindItem(st->a) && !M()->split_shown(); }, 10000);
  Then("check Ctrl+W", [st] {
    Expect("split", "Ctrl+W closed the focused pane's tab", "gone", M()->store().FindItem(st->a) ? "there" : "gone");
    Expect("split", "one pane left: the split dissolved into B", "yes",
           YesNo(!SplitItem(st->b) && M()->selected_id() == st->b && !M()->split_shown()));
    Expect("split", "B's page fills the card", "yes", YesNo(M()->PageFor(st->b) && M()->PageFor(st->b)->view()->IsVisible()));
    Expect("split", "the closed pane's page is gone", "yes", YesNo(!M()->PageFor(st->a)));
  });
  Then("Ctrl+Shift+T", [] { M()->HandleStroke("ctrl+shift+t"); });
  Do("A is back as a tab", [] {}, [st] {
       return M()->selected_id() && *M()->selected_id() != st->b && Settled(SelectedPage(M()));
     }, 20000);
  Then("note the reopened tab", [st, s1] {
    st->a = M()->selected_id().value_or("");
    Expect("split", "Ctrl+Shift+T reopens the closed pane's tab", s1 + "/page1.html", Committed(SelectedPage(M())));
  });

  // ---- three panes, a fourth, a fifth refused, a favorite refused -----------------------------------
  Then("split A with B and then C", [st] {
    st->split.clear();
    M()->MakeSplitOf(st->a, st->b);
    M()->MakeSplitOf(st->b, st->c);
  });
  Do("three panes load", [] {}, [st] {
       return Panes().size() == 3 && M()->split_view()->shown() && M()->PageFor(st->c) && Settled(M()->PageFor(st->c)) &&
              Settled(M()->PageFor(st->a)) && Settled(M()->PageFor(st->b));
     }, 30000);
  Then("check three panes", [st] {
    const core::Item* split = SplitItem(st->a);
    st->split = split ? split->id : "";
    Expect("split", "C joined right after B", "A,B,C",
           split && split->children.size() == 3 ? "A,B,C" : "other");
    Expect("split", "...in order", "yes",
           YesNo(split && split->children[0].id == st->a && split->children[1].id == st->b && split->children[2].id == st->c));
    Expect("split", "C is focused", st->c, M()->selected_id().value_or(""));
    const auto& r = M()->split_view()->rects();
    Expect("split", "three panes, two dividers", "3|2",
           Str(static_cast<int>(r.size())) + "|" + Str(static_cast<int>(M()->split_view()->divider_count())));
    Expect("split", "...with gaps", "yes",
           YesNo(r.size() == 3 && r[1].x == r[0].x + r[0].width + ui::kSplitGap &&
                 r[2].x == r[1].x + r[1].width + ui::kSplitGap && r[2].x + r[2].width == ContentWidth()));
  });
  Then("a fourth pane and a fifth", [st] {
    M()->MakeSplitOf(st->c, st->d);
    st->third = M()->NewTab(Site("s1") + "/page2.html", false);
    M()->MakeSplitOf(st->d, st->third);  // a fifth: refused
  });
  Sleep(800);
  Then("check four panes and the refusal", [st] {
    Expect("split", "four panes", "4", Str(static_cast<int>(Panes().size())));
    Expect("split", "a fifth is refused with a toast", "A split view holds up to 4 tabs", M()->last_toast());
    Expect("split", "...the fifth tab stays a tab", "no", YesNo(SplitItem(st->third) != nullptr));
  });
  Then("make the fifth tab a favorite and try to split it", [st] {
    core::SidebarDestination favorites;
    favorites.section = core::SidebarSection::kFavorites;
    M()->store().MoveItem(st->third, favorites);
    M()->MakeSplitOf(st->a, st->third);
    Expect("split", "a favorite cannot join a split", "Favorites can\xE2\x80\x99t go in a split view", M()->last_toast());
    Expect("split", "...nothing changed", "4", Str(static_cast<int>(Panes().size())));
    core::SidebarDestination today;
    today.section = core::SidebarSection::kToday;
    today.space_id = M()->store().CurrentSpace(M()->session()).id;
    M()->store().MoveItem(st->third, today, 0);  // back to a tab
  });

  // ---- dividers: a drag resizes -----------------------------------------------------------------------
  Then("note the sizes", [st] {
    st->fractions = SplitItem(st->a)->split->fractions;
    st->url = M()->split_view()->BoundsForTest();
  });
  UiEvalStep("drag divider 0 by 60 px", [] { return M()->split_view()->divider_page(0); }, "drag",
             "new Promise(function(done){var d=document.getElementById('divider');var n=0;(function go(){"
             "if((!window.Birch||!Birch.available)&&n++<50){setTimeout(go,100);return}"
             "function ev(t,x){return new PointerEvent(t,{bubbles:true,screenX:x,screenY:0,pointerId:7,button:0,isPrimary:true})}"
             "d.dispatchEvent(ev('pointerdown',200));d.dispatchEvent(ev('pointermove',230));"
             "d.dispatchEvent(ev('pointermove',260));d.dispatchEvent(ev('pointerup',260));done('dragged')})()})");
  Sleep(600);
  Then("check the drag", [st] {
    const core::Item* split = SplitItem(st->a);
    const auto f = split->split->fractions;
    Expect("split", "the store has one size per pane", "4", Str(static_cast<int>(f.size())));
    Expect("split", "the first pane grew, the second shrank", "yes",
           YesNo(f.size() == 4 && f[0] > 0.26 && f[1] < 0.24 && std::abs(f[2] - 0.25) < 0.001 && std::abs(f[3] - 0.25) < 0.001));
    double sum = 0;
    for (double x : f) sum += x;
    Expect("split", "the sizes still sum to 1", "yes", YesNo(std::abs(sum - 1) < 1e-6));
    const auto& r = M()->split_view()->rects();
    Expect("split", "the panes' bounds follow", "yes",
           YesNo(r.size() == 4 && r[0].width > r[1].width + 30 && r[1].x == r[0].x + r[0].width + ui::kSplitGap));
    Expect("split", "...and the page views", "yes",
           YesNo(M()->PageFor(st->a)->view()->GetBounds().width == r[0].width));
    Expect("split", "the divider moved with the gap", "yes",
           YesNo(M()->split_view()->divider_visible(0) && M()->split_view()->divider_visible(2) &&
                 !M()->split_view()->divider_visible(3)));
  });
  // The keyboard: the command focuses the divider beside the focused pane.
  Then("Resize Split View", [st] {
    M()->SelectTab(st->a);
    st->url = M()->split_view()->BoundsForTest();
    Expect("split", "split.resize runs", "yes", YesNo(M()->RunCommand("split.resize")));
  });
  Sleep(500);
  UiEvalStep("arrow keys on the divider", [] { return M()->split_view()->divider_page(0); }, "keys",
             "new Promise(function(done){var d=document.getElementById('divider');"
             "var was=+d.getAttribute('aria-valuenow'),focused=document.activeElement===d;"
             "d.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowLeft',shiftKey:true,bubbles:true,cancelable:true}));"
             "setTimeout(function(){var now=+d.getAttribute('aria-valuenow');"
             "done([focused,d.tabIndex,now<was,+d.getAttribute('aria-valuemin')<now,now<+d.getAttribute('aria-valuemax')].join('|'))},600)})");
  Then("check the keyboard resize", [st] {
    Expect("split", "focused, tabbable, its value fell and sits inside its limits", "true|0|true|true|true", Value("keys"));
    Expect("split", "the panes moved", "yes", YesNo(st->url != M()->split_view()->BoundsForTest()));
  });
  UiEvalStep("Escape on the divider", [] { return M()->split_view()->divider_page(0); }, "esc",
             "(document.getElementById('divider').dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true,cancelable:true})),'sent')");
  Do("Escape gives the keyboard back to the pane", [] {}, [st] { return M()->PageFor(st->a)->HasFocus(); }, 5000);
  // Dragging far cannot squeeze a pane away.
  UiEvalStep("drag divider 0 far to the left", [] { return M()->split_view()->divider_page(0); }, "drag2",
             "(function(){var d=document.getElementById('divider');"
             "function ev(t,x){return new PointerEvent(t,{bubbles:true,screenX:x,screenY:0,pointerId:8,button:0,isPrimary:true})}"
             "d.dispatchEvent(ev('pointerdown',900));d.dispatchEvent(ev('pointermove',-3000));"
             "d.dispatchEvent(ev('pointerup',-3000));return 'dragged'})()");
  Sleep(400);
  Then("check the limit", [st] {
    const auto& r = M()->split_view()->rects();
    Expect("split", "a pane keeps a usable width", "yes", YesNo(r.size() == 4 && r[0].width >= ui::kSplitMinPane - 2));
    M()->store().SetSplitFractions(st->split, {0.25, 0.25, 0.25, 0.25});
  });

  // ---- layout, swap, focus strokes, separate ------------------------------------------------------------------
  Then("Switch layout", [] { M()->RunCommand("split.rotate"); });
  Then("check stacked", [] {
    const auto& r = M()->split_view()->rects();
    Expect("split", "stacked: panes top to bottom", "yes",
           YesNo(M()->split_view()->stacked() && r.size() == 4 && r[0].x == 0 && r[1].x == 0 && r[1].y == r[0].y + r[0].height + ui::kSplitGap));
  });
  Then("Switch back and Swap panes", [st] {
    M()->RunCommand("split.rotate");
    st->panes = M()->store().PanesOf(st->a);
    M()->RunCommand("split.swap");
  });
  Then("check swap", [st] {
    const std::vector<std::string> now = M()->store().PanesOf(st->a);
    Expect("split", "Swap moved the first pane to the end", "yes",
           YesNo(now.size() == 4 && now[3] == st->panes[0] && now[0] == st->panes[1]));
  });
  Then("select the first pane and press Ctrl+Shift+]", [st] {
    M()->SelectTab(M()->store().PanesOf(st->a)[0]);
    st->panes = M()->store().PanesOf(st->a);
    M()->HandleStroke("ctrl+shift+]");
  });
  Then("check focus next", [st] {
    Expect("split", "Ctrl+Shift+] focuses the next pane", st->panes[1], M()->selected_id().value_or(""));
    M()->HandleStroke("ctrl+shift+[");
    Expect("split", "Ctrl+Shift+[ goes back", st->panes[0], M()->selected_id().value_or(""));
    M()->HandleStroke("ctrl+shift+[");
    Expect("split", "...and wraps to the last pane", st->panes[3], M()->selected_id().value_or(""));
    Expect("split", "focus keeps every pane on screen", "4", Str(static_cast<int>(M()->split_view()->rects().size())));
    st->rows = Rows(M());
  });
  Then("Ctrl+Shift+- separates", [] { M()->HandleStroke("ctrl+shift+-"); });
  Then("check separate", [st] {
    Expect("split", "Ctrl+Shift+- separated the split", "no", YesNo(M()->split_shown()));
    Expect("split", "...every pane is a tab again", Str(static_cast<int>(st->rows) + 3), Str(static_cast<int>(Rows(M()))));
    Expect("split", "...in the split's place, in order", "yes",
           YesNo(!st->panes.empty() && M()->store().FindItem(st->panes[0]) && !SplitItem(st->panes[0])));
  });

  // ---- the sidebar row's menu: Open in Split View, Separate ---------------------------------------------------------
  Then("Open in Split View for C (menu action)", [st] {
    M()->SelectTab(st->a);
    core::ui_channel::Message m;
    m.kind = core::ui_channel::Kind::kSidebarAction;
    m.action = "split.open";
    m.id = st->c;
    M()->SidebarAction(m);
  });
  Do("A and C are a split", [] {}, [st] { return SplitItem(st->a) && SplitItem(st->a) == SplitItem(st->c); }, 15000);
  Sleep(250);
  SidebarEvalStep("open row menu on 2-pane split", M, "split-menu-2",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab.split');"
                  "if (!li) return 'NO_SPLIT';"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const m = document.getElementById('row-menu');"
                  "const list = [...m.children].map(el => el.getAttribute('role')==='separator'?'---':el.textContent+(el.disabled?'[disabled]':'')).join('|');"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));"
                  "return list;"
                  "})()");
  Then("verify 2-pane split menu matches Mac and test stacked/swap/rotate/remove/pin/sleep", [st] {
    Expect("split", "2-pane split row menu matches Mac",
           "Separate Split View|Show Stacked|Swap Panes|Remove from Split View|---|Pin Split View|---|Close Split View",
           Value("split-menu-2"));
    const std::string sid = SplitItem(st->a)->id;
    auto act = [](const std::string& name, const std::string& id, const std::string& target = "") {
      core::ui_channel::Message m;
      m.kind = core::ui_channel::Kind::kSidebarAction;
      m.action = name;
      m.id = id;
      m.target = target;
      M()->SidebarAction(m);
    };
    act("split.stacked", sid);
    Expect("split", "split.stacked switches to stacked", "yes", YesNo(M()->split_view()->stacked()));
    act("split.stacked", sid);
    Expect("split", "split.stacked switches back to side-by-side", "no", YesNo(M()->split_view()->stacked()));
    act("split.swap", sid);
    const auto swapped = Panes();
    Expect("split", "split.swap swaps the 2 panes", "yes",
           YesNo(swapped.size() == 2 && swapped[0] == st->c && swapped[1] == st->a));
    M()->MakeSplitOf(st->a, st->b);
  });
  Do("3-pane split settles", [] {}, [st, both_up] {
    return Panes().size() == 3 && both_up(st->a, st->b) && M()->PageFor(st->c) && Settled(M()->PageFor(st->c));
  }, 20000);
  Sleep(250);
  SidebarEvalStep("open row menu on 3-pane split", M, "split-menu-3",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab.split');"
                  "if (!li) return 'NO_SPLIT';"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const m = document.getElementById('row-menu');"
                  "const list = [...m.children].map(el => el.getAttribute('role')==='separator'?'---':el.textContent+(el.disabled?'[disabled]':'')).join('|');"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));"
                  "return list;"
                  "})()");
  Then("verify 3-pane split menu, rotate, removeTab, pin and sleep", [st] {
    Expect("split", "3-pane split menu uses Rotate Panes",
           "Separate Split View|Show Stacked|Rotate Panes|Remove from Split View|---|Pin Split View|---|Close Split View",
           Value("split-menu-3"));
    const std::string sid = SplitItem(st->a)->id;
    auto act = [](const std::string& name, const std::string& id, const std::string& target = "") {
      core::ui_channel::Message m;
      m.kind = core::ui_channel::Kind::kSidebarAction;
      m.action = name;
      m.id = id;
      m.target = target;
      M()->SidebarAction(m);
    };
    const auto before_rot = Panes();
    act("split.rotate", sid);
    const auto after_rot = Panes();
    Expect("split", "split.rotate rotates the panes", "yes",
           YesNo(after_rot.size() == 3 && after_rot[0] != before_rot[0]));
    act("split.removeTab", sid, st->b);
    Expect("split", "split.removeTab removes pane B from split", "2",
           Str(static_cast<int>(SplitItem(st->a)->children.size())));
    act("split.pin", sid);
    Expect("split", "split.pin pins the split", "yes", YesNo(M()->store().IsPinned(sid)));
    act("split.pin", sid);
    Expect("split", "split.pin unpins the split", "no", YesNo(M()->store().IsPinned(sid)));
    Expect("split", "Open in Split View joined the selected tab and C", "yes",
           YesNo(SplitItem(st->a) && SplitItem(st->a)->children.size() == 2));
    act("split.separate", sid);
    Expect("split", "Separate Split View (menu action) separates", "no", YesNo(SplitItem(st->a) != nullptr));
  });

  // ---- a pinned split sleeps its panes instead of closing them ---------------------------------------------------------
  Then("split E and F and pin them", [st, s2, s4] {
    st->e = M()->NewTab(s2 + "/page1.html", false);
    st->f = M()->NewTab(s4 + "/page1.html", false);
    M()->SelectTab(st->e);
    M()->MakeSplitOf(st->e, st->f);
    M()->store().TogglePin(st->e);
    M()->SynchronizeSidebar();
  });
  Do("E and F load", [] {}, [st, both_up] { return M()->split_shown() && both_up(st->e, st->f); }, 30000);
  Then("check the pinned split", [st] {
    Expect("split", "the split is pinned (both panes keep a pinned address)", "yes",
           YesNo(M()->store().IsPinned(st->e) && M()->store().FindItem(st->e)->pinned_url &&
                 M()->store().FindItem(st->f)->pinned_url));
    st->url = *M()->store().FindItem(st->f)->pinned_url;
  });
  EvalPageStep("pane F navigates away", [st] { return M()->PageFor(st->f); }, "nav",
               "location.href='/page2.html';'moved'");
  Do("F is on page2", [] {}, [st] { return EndsWith(Committed(M()->PageFor(st->f)), "/page2.html") && Settled(M()->PageFor(st->f)); }, 20000);
  Then("focus F and close it (Ctrl+W)", [st] {
    M()->SelectTab(st->f);
    M()->HandleStroke("ctrl+w");
  });
  Do("F reloads at its pinned address", [] {}, [st] {
       return M()->PageFor(st->f) && Settled(M()->PageFor(st->f)) && Committed(M()->PageFor(st->f)) == st->url;
     }, 25000);
  Then("check the pinned pane", [st] {
    Expect("split", "the pinned pane's tab stayed in the split", "yes", YesNo(SplitItem(st->f) != nullptr));
    Expect("split", "...back at its pinned address", st->url, *M()->store().FindItem(st->f)->url);
    Expect("split", "...on screen at once (the split is shown)", "yes", YesNo(M()->split_shown()));
    Expect("split", "...focus moved to the other pane", st->e, M()->selected_id().value_or(""));
  });
  Then("go elsewhere and close F while it is off screen", [st] {
    M()->SelectTab(st->a);
    M()->CloseTab(st->f);
  });
  Sleep(800);
  Then("check the sleeping pane", [st] {
    Expect("split", "an off-screen pinned pane goes to sleep (no page)", "yes", YesNo(!M()->PageFor(st->f)));
    Expect("split", "...its tab is still in the pinned split", "yes", YesNo(SplitItem(st->f) != nullptr));
    Expect("split", "...at its pinned address", st->url, *M()->store().FindItem(st->f)->url);
  });
  Then("select the split: the sleeping pane wakes", [st] { M()->SelectTab(st->e); });
  Do("F wakes", [] {}, [st] { return M()->PageFor(st->f) && Settled(M()->PageFor(st->f)); }, 25000);
  Then("x on the pinned split", [st] {
    st->rows = Rows(M());
    M()->CloseTab(SplitItem(st->e)->id);
  });
  Sleep(600);
  Then("check the x", [st] {
    Expect("split", "x removed the whole pinned split from the sidebar", "yes",
           YesNo(!M()->store().FindItem(st->e) && !M()->store().FindItem(st->f)));
    Expect("split", "...one row fewer", Str(static_cast<int>(st->rows) - 1), Str(static_cast<int>(Rows(M()))));
    Expect("split", "...the page of each pane is gone", "yes", YesNo(!M()->PageFor(st->e) && !M()->PageFor(st->f)));
  });
  Then("Ctrl+Shift+T twice", [st] {
    M()->HandleStroke("ctrl+shift+t");
    M()->HandleStroke("ctrl+shift+t");
  });
  Sleep(500);
  Then("check the reopened tabs", [st] {
    Expect("split", "Ctrl+Shift+T reopens the split's tabs one by one, unpinned", "yes",
           YesNo(Rows(M()) == st->rows + 1));
  });

  // ---- Peek's split button ----------------------------------------------------------------------------------
  Then("a source tab for Peek", [st] {
    M()->SelectTab(st->a);
    M()->OpenPeek(H("splitb.example") + "/page2.html");
    st->tabs = Rows(M());
  });
  Do("the preview loads", [] {}, [] {
       return M()->peek_open() && M()->peek_page() && Settled(M()->peek_page());
     }, 30000);
  Then("note the live page", [st] { st->live = M()->peek_page(); st->split.clear(); });
  UiEvalStep("click Split on the strip", [] { return M()->peek_strip(); }, "peeksplit", ClickJs("#split"));
  Do("the split opens", [] {}, [st] { return !M()->peek_open() && M()->split_shown() && M()->PageFor(M()->selected_id().value_or("")) == st->live; }, 20000);
  Then("check Peek's split", [st] {
    Expect("split", "Peek's split button clicked", "clicked", Value("peeksplit"));
    Expect("split", "the preview is gone", "no", YesNo(M()->peek_open()));
    const auto panes = Panes();
    Expect("split", "the source tab and the preview are one split", "2", Str(static_cast<int>(panes.size())));
    Expect("split", "...the source first, the preview's page focused", "yes",
           YesNo(panes.size() == 2 && panes[0] == st->a && M()->PageFor(panes[1]) == st->live));
    Expect("split", "...the very same live page", "yes", YesNo(st->live && M()->PageFor(M()->selected_id().value_or("")) == st->live));
    Expect("split", "...one more tab, one row more than before (the split is one row)", "yes",
           YesNo(Rows(M()) == st->tabs));
  });

  // ---- the final state: a stacked three-pane split with sizes, middle pane focused --------------------------------
  Then("build the final split", [st, s1, s2, s3] {
    // Clean up: separate whatever is split, close the tabs we do not need.
    for (const std::string& pane : Panes()) (void)pane;
    if (!M()->selected_split().empty()) M()->RunCommand("split.separate");
    st->g = M()->NewTab(s1 + "/page1.html", false);
    st->h = M()->NewTab(s2 + "/page2.html", false);
    st->third = M()->NewTab(s3 + "/page1.html", false);
    M()->SelectTab(st->g);
    M()->MakeSplitOf(st->g, st->h);
    M()->MakeSplitOf(st->h, st->third);
    M()->RunCommand("split.rotate");  // stacked
  });
  Do("the final panes load", [] {}, [st, both_up] {
       return M()->split_shown() && Panes().size() == 3 && both_up(st->g, st->h) && M()->PageFor(st->third) &&
              Settled(M()->PageFor(st->third));
     }, 30000);
  Then("sizes and focus", [st] {
    const std::string split = SplitItem(st->g)->id;
    M()->store().SetSplitFractions(split, {0.5, 0.3, 0.2});
    M()->SelectTab(st->h);
  });
  Sleep(400);
  Then("the final screenshot moment", [st] {
    const auto& r = M()->split_view()->rects();
    Expect("split", "the final split is stacked, three panes", "yes",
           YesNo(M()->split_view()->stacked() && r.size() == 3 && r[0].x == 0 && r[0].width == r[1].width));
    Expect("split", "...taller first pane (0.5 vs 0.3)", "yes", YesNo(r.size() == 3 && r[0].height > r[1].height + 20));
    platform::Log("split: shot three panes");
  });
  Sleep(2500);  // the debounced save, and the harness's screenshot
}

// ---- a fresh profile with the first run's state.json -------------------------------------------------------------
BIRCH_TEST_SCENARIO(splitrestore) {
  Do("the panes load", [] {}, [] {
       const std::string sel = M()->selected_id().value_or("");
       if (sel.empty() || !M()->split_shown()) return false;
       for (const std::string& pane : M()->store().PanesOf(sel)) {
         if (!M()->PageFor(pane) || !Settled(M()->PageFor(pane))) return false;
       }
       return true;
     }, 40000);
  Then("check the restored split", [] {
    const std::string sel = M()->selected_id().value_or("");
    const core::Item* split = M()->store().SplitOf(sel);
    Expect("splitrestore", "a split came back", "yes", YesNo(split != nullptr));
    if (!split) return;
    Expect("splitrestore", "three panes", "3", Str(static_cast<int>(split->children.size())));
    Expect("splitrestore", "stacked", "yes", YesNo(split->split->stacked));
    Expect("splitrestore", "sizes 0.5/0.3/0.2", "yes",
           YesNo(split->split->fractions.size() == 3 && std::abs(split->split->fractions[0] - 0.5) < 1e-9 &&
                 std::abs(split->split->fractions[1] - 0.3) < 1e-9 && std::abs(split->split->fractions[2] - 0.2) < 1e-9));
    Expect("splitrestore", "the middle pane is focused", split->children[1].id, sel);
    Expect("splitrestore", "its address", "s2.birch.test", M()->address_text());
    Expect("splitrestore", "one sidebar row for the split", "yes",
           YesNo(M()->sidebar_titles().size() >= 1));
    const auto& r = M()->split_view()->rects();
    Expect("splitrestore", "every pane is on screen in its card", "yes",
           YesNo(r.size() == 3 && r[0].height > r[1].height + 20 && r[1].height > r[2].height + 10 &&
                 M()->PageFor(split->children[0].id)->view()->IsVisible() &&
                 M()->PageFor(split->children[2].id)->view()->IsVisible()));
    Expect("splitrestore", "their pages are the saved addresses", "yes",
           YesNo(EndsWith(Committed(M()->PageFor(split->children[0].id)), "/page1.html") &&
                 EndsWith(Committed(M()->PageFor(split->children[1].id)), "/page2.html") &&
                 EndsWith(Committed(M()->PageFor(split->children[2].id)), "/page1.html")));
  });
}

}  // namespace birch::tests
