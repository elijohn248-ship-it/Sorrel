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
#include <functional>
#include <vector>

#include "core/theme.h"
#include "include/views/cef_label_button.h"
#include "include/views/cef_window.h"
#include "ui/motion.h"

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
  // |fade|: another space's look, crossfading from the one shown as the
  // sidebar page's does (motion.css --fade-theme); the listener hears of
  // every step, and of the end with fading() false.
  bool SetTheme(const std::array<core::RGB, 16>& stops, double angle, double grain, bool fade);
  void SetFadeListener(std::function<void()> listener) { fade_listener_ = std::move(listener); }
  bool fading() const { return mix_ < 1; }
  double mix_for_test() const { return mix_; }
  // While the sidebar and the page card glide: the big piece under the
  // sidebar is not redrawn at every step (nothing of it shows).
  void SetMoving(bool moving);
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
  // The gradients and grain are the costly part, and the same at every step
  // of a crossfade: a piece keeps both for as long as one runs.
  struct FadePixels {
    CefRect rect;
    float scale = 0;
    std::vector<unsigned char> from, to;
  };
  void PaintInto(const CefRect& window_rect, float scale, int* width, int* height,
                 std::vector<unsigned char>* rgba, FadePixels* kept) const;
  void PaintPiece(size_t index);
  void Repaint();

  struct Look {
    std::array<core::RGB, 16> stops{};
    double angle = 0;
    double grain = 0;
  };
  CefRefPtr<CefWindow> window_;
  Look look_, from_;
  double mix_ = 1;  // 1: |look_| alone; below, that much of it over |from_|
  motion::Tween fade_;
  std::function<void()> fade_listener_;
  bool themed_ = false;
  bool moving_ = false;
  CefRect card_;
  int card_radius_ = 0;
  struct Piece {
    CefRefPtr<CefLabelButton> view;
    CefRefPtr<PieceDelegate> delegate;
    CefRect painted;      // window rect last drawn
    CefSize painted_window;
    float painted_scale = 0;
    FadePixels fade;
  };
  std::vector<Piece> pieces_;
};

}  // namespace birch::ui
#endif
