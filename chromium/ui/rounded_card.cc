#include "ui/rounded_card.h"

#include "ui/backdrop.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "include/views/cef_fill_layout.h"
#include "include/views/cef_panel_delegate.h"

namespace birch::ui {
namespace {

class CornerDelegate : public CefButtonDelegate {
 public:
  void OnButtonPressed(CefRefPtr<CefButton>) override {}
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }
 private:
  IMPLEMENT_REFCOUNTING(CornerDelegate);
};

CefRefPtr<CefImage> Corner(cef_color_t color, int corner, int radius) {
  auto image = CefImage::CreateImage();
  // Every common display scale gets its own bitmap, so the corners are
  // never resampled (soft) at 125 %, 150 % or 300 %.
  for (float scale : {1.0f, 1.25f, 1.5f, 2.0f, 3.0f}) {
    int side = static_cast<int>(std::lround(radius * scale));
    std::vector<unsigned char> rgba(static_cast<size_t>(side * side * 4));
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        double dx = (corner & 1) ? x + 0.5 : side - x - 0.5;
        double dy = (corner & 2) ? y + 0.5 : side - y - 0.5;
        double alpha = std::clamp(std::hypot(dx, dy) - side + 0.5, 0.0, 1.0);
        size_t i = static_cast<size_t>((y * side + x) * 4);
        rgba[i] = static_cast<unsigned char>(CefColorGetR(color));
        rgba[i + 1] = static_cast<unsigned char>(CefColorGetG(color));
        rgba[i + 2] = static_cast<unsigned char>(CefColorGetB(color));
        rgba[i + 3] = static_cast<unsigned char>(std::lround(255 * alpha));
      }
    }
    image->AddBitmap(scale, side, side,
                     CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_POSTMULTIPLIED,
                     rgba.data(), rgba.size());
  }
  return image;
}

// How much of corner |corner| of a w×h mask lies outside the card's rounded
// edge (1 = all backdrop, 0 = all card), antialiased over one pixel.
double Outside(int corner, int x, int y, int w, int h) {
  double dx = (corner & 1) ? x + 0.5 : w - x - 0.5;
  double dy = (corner & 2) ? y + 0.5 : h - y - 0.5;
  return std::clamp(std::hypot(dx * std::max(w, h) / w, dy * std::max(w, h) / h) - std::max(w, h) + 0.5, 0.0, 1.0);
}
}  // namespace

class RoundedCard::Delegate : public CefPanelDelegate {
 public:
  explicit Delegate(RoundedCard* owner) : owner_(owner) {}
  void Detach() { owner_ = nullptr; }
  void OnLayoutChanged(CefRefPtr<CefView>, const CefRect&) override {
    if (owner_) owner_->Layout();
  }
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }
 private:
  RoundedCard* owner_;
  IMPLEMENT_REFCOUNTING(Delegate);
};

RoundedCard::RoundedCard(int radius) : delegate_(new Delegate(this)), radius_(radius) {
  panel_ = CefPanel::CreatePanel(delegate_);
  panel_->SetToFillLayout();
}

RoundedCard::~RoundedCard() {
  delegate_->Detach();
  for (auto& overlay : overlays_) {
    if (overlay && overlay->IsValid()) overlay->Destroy();
  }
}

void RoundedCard::Attach(CefRefPtr<CefWindow> window) {
  for (size_t i = 0; i < masks_.size(); ++i) {
    // CEF's image-bearing view is a LabelButton. Keep these decorative views
    // disabled, unfocusable and non-activating; they execute no actions.
    masks_[i] = CefLabelButton::CreateLabelButton(new CornerDelegate(), "");
    masks_[i]->SetEnabled(false);
    masks_[i]->SetFocusable(false);
    masks_[i]->SetInkDropEnabled(false);
    masks_[i]->SetInsets(CefInsets(0, 0, 0, 0));
    masks_[i]->SetMinimumSize(CefSize(radius_, radius_));
    masks_[i]->SetMaximumSize(CefSize(radius_, radius_));
    masks_[i]->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
    overlays_[i] = window->AddOverlayView(masks_[i], CEF_DOCKING_MODE_CUSTOM,
                                         false);
  }
  Layout();
}

void RoundedCard::SetColor(cef_color_t color) {
  for (size_t i = 0; i < masks_.size(); ++i) {
    if (masks_[i]) {
      masks_[i]->SetImage(CEF_BUTTON_STATE_DISABLED,
                          Corner(color, static_cast<int>(i), radius_));
    }
  }
}

void RoundedCard::SetBackdrop(Backdrop* backdrop) {
  backdrop_ = backdrop;
  BackdropChanged();
}

void RoundedCard::BackdropChanged() {
  painted_ = {};
  painted_scale_ = {};
  Layout();
}

void RoundedCard::PaintFromBackdrop(size_t corner, const CefRect& r) {
  if (!backdrop_ || !masks_[corner]) return;
  const float scale = backdrop_->scale();
  if (painted_[corner] == r && painted_scale_[corner] == scale) return;
  painted_[corner] = r;
  painted_scale_[corner] = scale;
  int w = 0, h = 0;
  std::vector<unsigned char> rgba;
  backdrop_->Paint(r, scale, &w, &h, &rgba);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      rgba[static_cast<size_t>((y * w + x) * 4 + 3)] = static_cast<unsigned char>(
          std::lround(255 * Outside(static_cast<int>(corner), x, y, w, h)));
    }
  }
  auto image = CefImage::CreateImage();
  image->AddBitmap(scale, w, h, CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_POSTMULTIPLIED,
                   rgba.data(), rgba.size());
  masks_[corner]->SetImage(CEF_BUTTON_STATE_DISABLED, image);
}

void RoundedCard::SetEnabled(bool enabled) {
  if (enabled_ == enabled) return;
  enabled_ = enabled;
  Layout();
}

void RoundedCard::PlaceAt(const CefRect& r, bool show) {
  show = show && r.width >= 2 * radius_ && r.height >= 2 * radius_;
  for (size_t i = 0; i < overlays_.size(); ++i) {
    if (!overlays_[i] || !overlays_[i]->IsValid()) continue;
    if (show) {
      int x = r.x + ((i & 1) ? r.width - radius_ : 0);
      int y = r.y + ((i & 2) ? r.height - radius_ : 0);
      overlays_[i]->SetBounds(CefRect(x, y, radius_, radius_));
    }
    overlays_[i]->SetVisible(show);
  }
}

int RoundedCard::VisibleMasksForTest() const {
  int n = 0;
  for (const auto& overlay : overlays_) {
    if (overlay && overlay->IsValid() && overlay->IsVisible()) n++;
  }
  return n;
}

void RoundedCard::Layout() {
  CefPoint origin(0, 0);
  CefSize size = panel_->GetSize();
  bool show = enabled_ && size.width >= 2 * radius_ && size.height >= 2 * radius_ &&
              panel_->ConvertPointToWindow(origin);
  // The Mac's ContentCard has a 0.5 pt line round its edge; the backdrop
  // draws it just outside the card (strips and corners). A split view's
  // panes are cards of their own, without the whole area's line.
  if (backdrop_ && backdrop_->SetCard(show ? CefRect(origin.x, origin.y, size.width, size.height) : CefRect(), radius_)) {
    painted_ = {};
    painted_scale_ = {};
  }
  for (size_t i = 0; i < overlays_.size(); ++i) {
    if (!overlays_[i] || !overlays_[i]->IsValid()) continue;
    if (show) {
      int x = origin.x + ((i & 1) ? size.width - radius_ : 0);
      int y = origin.y + ((i & 2) ? size.height - radius_ : 0);
      overlays_[i]->SetBounds(CefRect(x, y, radius_, radius_));
      PaintFromBackdrop(i, CefRect(x, y, radius_, radius_));
    }
    overlays_[i]->SetVisible(show);
  }
}
}  // namespace birch::ui
