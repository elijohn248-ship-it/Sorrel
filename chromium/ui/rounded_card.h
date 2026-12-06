// Native corner masks over the page card. No scripts or extra browser views.
#ifndef BIRCH_UI_ROUNDED_CARD_H_
#define BIRCH_UI_ROUNDED_CARD_H_

#include <array>

#include "include/views/cef_label_button.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"

namespace birch::ui {

class Backdrop;

class RoundedCard {
 public:
  // The Mac's ContentCard and PaneView: 8 pt corners (spec/visual, `card`).
  static constexpr int kCardRadius = 8;
  explicit RoundedCard(int radius = kCardRadius);
  ~RoundedCard();
  CefRefPtr<CefPanel> view() const { return panel_; }
  void Attach(CefRefPtr<CefWindow> window);
  void SetColor(cef_color_t color);
  // Corners cut from |backdrop| (the pixels under each corner, grain and
  // all) instead of one colour, redrawn as they move. Must outlive the card.
  // The card also tells |backdrop| where it sits, for the hairline around it.
  void SetBackdrop(Backdrop* backdrop);
  // The backdrop's look changed: redraw the corners from it.
  void BackdropChanged();
  void Layout();
  // Off: the four corner masks are hidden (a split view draws one card per
  // pane instead of the whole area as one).
  void SetEnabled(bool enabled);
  // For a card that is an overlay itself (Peek): the four masks sit at the
  // corners of |window_rect| (window coordinates) and show, or hide.
  void PlaceAt(const CefRect& window_rect, bool show);
  // Tests: how many corner masks are showing.
  int VisibleMasksForTest() const;
  static constexpr int radius() { return kCardRadius; }

 private:
  class Delegate;
  void PaintFromBackdrop(size_t corner, const CefRect& window_rect);
  CefRefPtr<Delegate> delegate_;
  CefRefPtr<CefPanel> panel_;
  std::array<CefRefPtr<CefLabelButton>, 4> masks_;
  std::array<CefRefPtr<CefOverlayController>, 4> overlays_;
  const int radius_;
  bool enabled_ = true;
  Backdrop* backdrop_ = nullptr;
  std::array<CefRect, 4> painted_{};  // where each corner was last cut from
  std::array<float, 4> painted_scale_{};
};

}  // namespace birch::ui
#endif
