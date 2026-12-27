// The window's side of a split view's look: each pane in its own rounded
// card (the same corner masks as the single page's card, ui/rounded_card.*)
// with an 8 px gap between them, and a draggable divider in each gap. A
// divider is a small UI page of its own (ui/web/split/, one per gap) because
// native views cannot take the pointer; it only reports how far the pointer
// travelled (core::ui_channel "split.drag"), and the window turns that into
// new fractions in the store. Pages are not owned here: the window gives the
// pane views to Show() and takes them back with Hide().
//
// Rules: nothing here knows addresses, tabs or the store; the dividers never
// get a channel beyond "split.drag" and "ui.ready".
//
// Owner: wave-3 agent 8 (cx-peek-split-library), with ui/web/split/.
#ifndef BIRCH_UI_SPLIT_SPLIT_VIEW_H_
#define BIRCH_UI_SPLIT_SPLIT_VIEW_H_

#include <memory>
#include <string>
#include <vector>

#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"

#include "core/ui_channel.h"
#include "engine/ui_page.h"
#include "ui/rounded_card.h"

namespace birch::ui {

constexpr int kSplitGap = 8;
// The smallest a pane may be dragged to (pixels along the split's axis).
constexpr int kSplitMinPane = 140;

class SplitActions {
 public:
  virtual ~SplitActions() = default;
  // A divider's drag: |divider| sits between pane |divider| and |divider|+1;
  // |phase| is start, move or end; |delta| the pointer's travel in pixels.
  virtual void SplitDragged(size_t divider, const std::string& phase, double delta) = 0;
  // A divider page finished closing (the window retries closing).
  virtual void SplitPieceClosed() {}
  // Escape or Return on a divider: the keyboard goes back to the page.
  virtual void SplitResizeDone() {}
};

class SplitView {
 public:
  SplitView(SplitActions* actions, bool is_private);
  ~SplitView();

  // |area| is the panel the page views sit in (no layout manager: every
  // child is placed by SetBounds). |outer| is the single page card around it,
  // whose corner masks are off while a split shows.
  void Attach(CefRefPtr<CefWindow> window, CefRefPtr<CefPanel> area, RoundedCard* outer);
  // Cards and dividers for |panes| panes exist (created by Prepare, which
  // must not run inside a layout callback or before the window is shown).
  bool Ready(size_t panes) const;
  void Prepare(size_t panes);
  // Places the 2-4 |panes| (views already children of the area) side by side
  // (|stacked| false) or top to bottom, sharing the area by |fractions|
  // (one per pane, summing to 1), in cards of |color|; |surround| ("#RRGGBB")
  // is the gap's colour for the dividers.
  // |focused| is the pane the address box and shortcuts act on; it gets a 2 px
  // ring (black 45 % on light themes, white 85 % when |dark|), drawn by eight
  // decorative overlay views, no browser views.
  void Show(const std::vector<CefRefPtr<CefView>>& panes, bool stacked,
            const std::vector<double>& fractions, cef_color_t color,
            const std::string& surround, size_t focused, bool dark);
  // Back to the single page card.
  void Hide();
  bool shown() const { return shown_; }
  size_t pane_count() const { return rects_.size(); }
  // Where each pane is, in the area's coordinates.
  const std::vector<CefRect>& rects() const { return rects_; }
  // The area along the split's axis minus the gaps (what fractions share).
  int UsableLength() const;
  bool stacked() const { return stacked_; }

  // Puts the keyboard on a divider (its arrow keys resize).
  bool FocusDivider(size_t index);

  // The window is closing: the dividers' pages go (OnUiClosed follows).
  void BeginClose();
  bool closed() const;

  // Tests: "x,y,w,h;..." of the panes, and a divider's page.
  std::string BoundsForTest() const;
  engine::UiPage* divider_page(size_t index) const;
  size_t divider_count() const { return dividers_.size(); }
  bool divider_visible(size_t index) const;
  // Tests: how many ring pieces show (8 while a pane is focused, else 0).
  int FocusRingVisibleForTest() const;

 private:
  class Divider;
  class FocusRing;
  void Compute(const std::vector<double>& fractions);
  void EnsureCards(size_t count);
  void EnsureDividers(size_t count);

  SplitActions* actions_;
  bool is_private_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefPanel> area_;
  CefRefPtr<CefPanel> decor_;  // under the pages: carries the cards' bounds
  RoundedCard* outer_ = nullptr;
  std::vector<std::unique_ptr<RoundedCard>> cards_;
  std::vector<std::unique_ptr<Divider>> dividers_;
  std::unique_ptr<FocusRing> ring_;
  std::vector<CefRect> rects_;
  bool shown_ = false, stacked_ = false, closing_ = false;
  std::string surround_;
};

}  // namespace birch::ui

#endif  // BIRCH_UI_SPLIT_SPLIT_VIEW_H_
