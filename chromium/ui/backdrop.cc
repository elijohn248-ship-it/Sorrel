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

bool Backdrop::SetTheme(const std::array<core::RGB, 16>& stops, double angle, double grain) {
  bool same = themed_ && angle == angle_ && grain == grain_;
  for (size_t i = 0; same && i < stops.size(); ++i) {
    same = stops[i].r == stops_[i].r && stops[i].g == stops_[i].g && stops[i].b == stops_[i].b;
  }
  if (same) return false;
  stops_ = stops;
  angle_ = angle;
  grain_ = grain;
  themed_ = true;
  for (size_t i = 0; i < pieces_.size(); ++i) {
    pieces_[i].painted_scale = 0;
    PaintPiece(i);
  }
  return true;
}

bool Backdrop::SetCard(const CefRect& card, int radius) {
  if (card == card_ && radius == card_radius_) return false;
  card_ = card;
  card_radius_ = radius;
  for (size_t i = 0; i < pieces_.size(); ++i) {
    pieces_[i].painted_scale = 0;
    PaintPiece(i);
  }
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
  const CefRect window = window_ ? window_->GetBounds() : CefRect();
  const int x0 = static_cast<int>(std::lround(r.x * s));
  const int y0 = static_cast<int>(std::lround(r.y * s));
  *width = std::max(1, static_cast<int>(std::lround((r.x + r.width) * s)) - x0);
  *height = std::max(1, static_cast<int>(std::lround((r.y + r.height) * s)) - y0);
  core::PaintBackdrop(stops_, angle_, grain_, window.width, window.height, s,
                      x0, y0, *width, *height, rgba);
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
  Paint(rect, s, &w, &h, &rgba);
  CefRefPtr<CefImage> image = CefImage::CreateImage();
  image->AddBitmap(s, w, h, CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_POSTMULTIPLIED,
                   rgba.data(), rgba.size());
  piece.view->SetImage(CEF_BUTTON_STATE_DISABLED, image);
}

}  // namespace birch::ui
