#include "ui/backdrop.h"

#include <algorithm>
#include <cmath>

#include "include/views/cef_button_delegate.h"
#include "include/views/cef_display.h"

namespace birch::ui {

class Backdrop::PieceDelegate : public CefButtonDelegate {
 public:
  PieceDelegate(Backdrop* owner, size_t index, CefSize preferred)
      : owner_(owner), index_(index), preferred_(preferred) {}
  void Detach() { owner_ = nullptr; }
  void OnButtonPressed(CefRefPtr<CefButton>) override {}
  CefSize GetPreferredSize(CefRefPtr<CefView>) override { return preferred_; }
  CefSize GetMinimumSize(CefRefPtr<CefView>) override { return preferred_; }
  void OnLayoutChanged(CefRefPtr<CefView>, const CefRect&) override {
    if (owner_) owner_->PaintPiece(index_);
  }
  // CEF puts an opaque default back on theme changes.
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }

 private:
  Backdrop* owner_;
  size_t index_;
  CefSize preferred_;
  IMPLEMENT_REFCOUNTING(PieceDelegate);
};

Backdrop::Backdrop() = default;

Backdrop::~Backdrop() {
  for (Piece& piece : pieces_) piece.delegate->Detach();
}

CefRefPtr<CefView> Backdrop::NewPiece(CefSize preferred) {
  Piece piece;
  piece.delegate = new PieceDelegate(this, pieces_.size(), preferred);
  // CEF's image-bearing view is a LabelButton; as with the card's corner
  // masks it stays disabled, unfocusable and inert.
  piece.view = CefLabelButton::CreateLabelButton(piece.delegate, "");
  piece.view->SetEnabled(false);
  piece.view->SetFocusable(false);
  piece.view->SetInkDropEnabled(false);
  piece.view->SetInsets(CefInsets(0, 0, 0, 0));
  piece.view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  pieces_.push_back(piece);
  return piece.view;
}

void Backdrop::Repaint() {
  for (size_t i = 0; i < pieces_.size(); ++i) {
    pieces_[i].painted_scale = 0;
    PaintPiece(i);
  }
}

void Backdrop::SetMoving(bool moving) {
  if (moving_ == moving) return;
  moving_ = moving;
  if (!moving_) Refresh();
}

bool Backdrop::SetTheme(const std::array<core::RGB, 16>& stops, double angle, double grain, bool fade) {
  bool same = themed_ && angle == look_.angle && grain == look_.grain;
  for (size_t i = 0; same && i < stops.size(); ++i) {
    same = stops[i].r == look_.stops[i].r && stops[i].g == look_.stops[i].g &&
           stops[i].b == look_.stops[i].b;
  }
  if (same) return false;
  fade_.Cancel();
  if (fade && themed_) {
    // From what shows now, also when a fade was still under way.
    auto between = [this](double a, double b) { return a + (b - a) * mix_; };
    for (size_t i = 0; i < stops.size(); ++i) {
      from_.stops[i] = {between(from_.stops[i].r, look_.stops[i].r), between(from_.stops[i].g, look_.stops[i].g),
                        between(from_.stops[i].b, look_.stops[i].b)};
    }
    from_.angle = between(from_.angle, look_.angle);
    from_.grain = between(from_.grain, look_.grain);
  }
  look_ = {stops, angle, grain};
  for (Piece& piece : pieces_) piece.fade = {};
  if (fade && themed_) {
    mix_ = 0;
    fade_.Start(motion::kFadeThemeMs, motion::Curve::kGlide,
                [this](double t) {
                  mix_ = std::min(t, 0.999);
                  Repaint();
                  if (fade_listener_) fade_listener_();
                },
                [this] {
                  mix_ = 1;
                  Repaint();
                  if (fade_listener_) fade_listener_();
                });
    return true;
  }
  themed_ = true;
  mix_ = 1;
  Repaint();
  return true;
}

bool Backdrop::SetCard(const CefRect& card, int radius) {
  if (card == card_ && radius == card_radius_) return false;
  card_ = card;
  card_radius_ = radius;
  Repaint();
  return true;
}

void Backdrop::Refresh() {
  for (size_t i = 0; i < pieces_.size(); ++i) PaintPiece(i);
}

float Backdrop::scale() const {
  CefRefPtr<CefDisplay> display = window_ ? window_->GetDisplay() : nullptr;
  const float s = display ? display->GetDeviceScaleFactor() : 1.0f;
  return s > 0 ? s : 1.0f;
}

void Backdrop::Paint(const CefRect& r, float s, int* width, int* height,
                     std::vector<unsigned char>* rgba) const {
  FadePixels once;
  PaintInto(r, s, width, height, rgba, &once);
}

void Backdrop::PaintInto(const CefRect& r, float s, int* width, int* height,
                         std::vector<unsigned char>* rgba, FadePixels* kept) const {
  const CefRect window = window_ ? window_->GetBounds() : CefRect();
  const int x0 = static_cast<int>(std::lround(r.x * s));
  const int y0 = static_cast<int>(std::lround(r.y * s));
  *width = std::max(1, static_cast<int>(std::lround((r.x + r.width) * s)) - x0);
  *height = std::max(1, static_cast<int>(std::lround((r.y + r.height) * s)) - y0);
  auto paint = [&](const Look& look, std::vector<unsigned char>* out) {
    core::PaintBackdrop(look.stops, look.angle, look.grain, window.width, window.height, s,
                        x0, y0, *width, *height, out);
  };
  if (mix_ < 1) {
    if (kept->to.empty() || kept->rect != r || kept->scale != s) {
      kept->rect = r;
      kept->scale = s;
      paint(from_, &kept->from);
      paint(look_, &kept->to);
    }
    const int share = static_cast<int>(std::lround(mix_ * 256));
    rgba->resize(kept->to.size());
    for (size_t i = 0; i < rgba->size() && i < kept->from.size(); ++i) {
      (*rgba)[i] = static_cast<unsigned char>(
          (kept->from[i] * (256 - share) + kept->to[i] * share + 128) >> 8);
    }
  } else {
    paint(look_, rgba);
  }
  if (card_.width > 0 && card_.height > 0) {
    core::PaintCardLine(card_.x, card_.y, card_.width, card_.height, card_radius_, s,
                        x0, y0, *width, *height, rgba);
  }
}

void Backdrop::PaintPiece(size_t index) {
  if (!themed_ || !window_ || index >= pieces_.size()) return;
  Piece& piece = pieces_[index];
  if (!piece.view || !piece.view->IsValid()) return;
  CefPoint origin(0, 0);
  const CefSize size = piece.view->GetSize();
  constexpr int kStrip = 32;  // wider and taller: the piece under the sidebar
  if (moving_ && size.width > kStrip && size.height > kStrip) return;
  if (size.width <= 0 || size.height <= 0 || !piece.view->ConvertPointToWindow(origin)) return;
  const CefRect rect(origin.x, origin.y, size.width, size.height);
  const float s = scale();
  // The gradient spans the window, so a piece that kept its place is still
  // stale when the window changed size.
  const CefRect window = window_->GetBounds();
  const CefSize window_size(window.width, window.height);
  if (piece.painted == rect && piece.painted_window == window_size && piece.painted_scale == s) return;
  piece.painted = rect;
  piece.painted_window = window_size;
  piece.painted_scale = s;
  int w = 0, h = 0;
  std::vector<unsigned char> rgba;
  PaintInto(rect, s, &w, &h, &rgba, &piece.fade);
  if (mix_ >= 1) piece.fade = {};
  CefRefPtr<CefImage> image = CefImage::CreateImage();
  image->AddBitmap(s, w, h, CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_POSTMULTIPLIED,
                   rgba.data(), rgba.size());
  piece.view->SetImage(CEF_BUTTON_STATE_DISABLED, image);
}

}  // namespace birch::ui
