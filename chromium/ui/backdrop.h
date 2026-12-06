// The space's gradient behind the sidebar and the page card, one surface for
// the whole window as the Mac's ThemeBackgroundView is (MainWindow.swift:
// `background`, under the sidebar and the inset card). CEF panels paint only
// flat colours, so each part of the window it shows through (the strips
// around the card, the strip left by a hidden sidebar) is a small image view
// cut from it, redrawn only when the theme or that view's place changes. The
// sidebar page paints the same surface for its own area (sidebar.js,
// "sidebar.backdrop"). No scripts, browser views or saved state.
#ifndef BIRCH_UI_BACKDROP_H_
#define BIRCH_UI_BACKDROP_H_

#include <array>
#include <vector>

#include "core/theme.h"
#include "include/views/cef_label_button.h"
#include "include/views/cef_window.h"

namespace birch::ui {

class Backdrop {
 public:
  Backdrop();
  ~Backdrop();
  Backdrop(const Backdrop&) = delete;
  Backdrop& operator=(const Backdrop&) = delete;

  void SetWindow(CefRefPtr<CefWindow> window) { window_ = window; }
  // A decorative view (disabled, unfocusable) showing the backdrop wherever
  // it sits; |preferred| is its size in a box layout (0 = take the cross axis).
  CefRefPtr<CefView> NewPiece(CefSize preferred);
  // Returns true when the look changed (then every piece is redrawn).
  bool SetTheme(const std::array<core::RGB, 16>& stops, double angle, double grain);
  // Redraws any piece whose place or window size changed since it was drawn.
  void Refresh();
  // Where the page card is (window coordinates; empty: none) and its corner
  // radius: the backdrop draws the Mac's 0.5 pt card line just outside it.
  // Returns true when it changed (then every piece is redrawn).
  bool SetCard(const CefRect& card, int radius);
  // The backdrop's pixels for a rect in window coordinates (points) at
  // |scale| device pixels per point; straight RGBA, row-major.
  void Paint(const CefRect& window_rect, float scale, int* width, int* height,
             std::vector<unsigned char>* rgba) const;
  float scale() const;

 private:
  class PieceDelegate;
  friend class PieceDelegate;
  void PaintPiece(size_t index);

  CefRefPtr<CefWindow> window_;
  std::array<core::RGB, 16> stops_{};
  double angle_ = 0;
  double grain_ = 0;
  bool themed_ = false;
  CefRect card_;
  int card_radius_ = 0;
  struct Piece {
    CefRefPtr<CefLabelButton> view;
    CefRefPtr<PieceDelegate> delegate;
    CefRect painted;      // window rect last drawn
    CefSize painted_window;
    float painted_scale = 0;
  };
  std::vector<Piece> pieces_;
};

}  // namespace birch::ui
#endif
