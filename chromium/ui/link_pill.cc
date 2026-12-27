#include "ui/link_pill.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/link_label.h"
#include "include/cef_image.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_button_delegate.h"
#include "include/views/cef_display.h"
#include "include/views/cef_panel_delegate.h"

namespace birch::ui {

namespace {
constexpr int kHeight = 24, kCap = 9, kRadius = 8, kMargin = 8, kMaxWidth = 640;
constexpr double kCharWidth = 6.4;  // of the 12 px font, on average

struct Colors { cef_color_t fill, line, text; };
Colors PillColors(bool dark) {
  return dark ? Colors{CefColorSetARGB(255, 0x2E, 0x2B, 0x37), CefColorSetARGB(255, 0x4A, 0x46, 0x56),
                       CefColorSetARGB(255, 0xEC, 0xEA, 0xF2)}
              : Colors{CefColorSetARGB(255, 0xFB, 0xFA, 0xFD), CefColorSetARGB(255, 0xD3, 0xCF, 0xDC),
                       CefColorSetARGB(255, 0x35, 0x31, 0x3F)};
}

class PillDelegate : public CefButtonDelegate {
 public:
  explicit PillDelegate(std::function<void()> hovered) : hovered_(std::move(hovered)) {}
  void OnButtonPressed(CefRefPtr<CefButton>) override {}
  void OnButtonStateChanged(CefRefPtr<CefButton> button) override {
    if (button->GetState() == CEF_BUTTON_STATE_HOVERED) hovered_();
  }
 private:
  std::function<void()> hovered_;
  IMPLEMENT_REFCOUNTING(PillDelegate);
};

// One end of the pill: |left| or right, a rounded rectangle's edge with a
// one-pixel line, antialiased by the distance to its outline.
std::vector<unsigned char> PaintCap(bool left, const Colors& c, float scale, int w, int h) {
  std::vector<unsigned char> out(static_cast<size_t>(w) * h * 4);
  const double r = kRadius * scale, line = std::max(1.0, std::round(double{scale}));
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const double px = left ? x + 0.5 : w - x - 0.5, py = std::min(y + 0.5, h - y - 0.5);
      const double dx = std::max(r - px, 0.0), dy = std::max(r - py, 0.0);
      const double edge = dx > 0 && dy > 0 ? r - std::hypot(dx, dy) : std::min(px, py);
      const double alpha = std::clamp(edge + 0.5, 0.0, 1.0);
      const double in = std::clamp(edge - line + 0.5, 0.0, 1.0);
      auto mix = [in](unsigned a, unsigned b) {
        return static_cast<unsigned char>(std::lround(a + (static_cast<double>(b) - a) * in));
      };
      unsigned char* p = &out[(static_cast<size_t>(y) * w + x) * 4];
      p[0] = mix(CefColorGetR(c.line), CefColorGetR(c.fill));
      p[1] = mix(CefColorGetG(c.line), CefColorGetG(c.fill));
      p[2] = mix(CefColorGetB(c.line), CefColorGetB(c.fill));
      p[3] = static_cast<unsigned char>(std::lround(alpha * 255));
    }
  }
  return out;
}
}  // namespace

LinkPill::LinkPill(CefRefPtr<CefWindow> window) : window_(window) {}
LinkPill::~LinkPill() { Close(); }

void LinkPill::Build() {
  std::shared_ptr<bool> alive = alive_;
  auto button = [this, alive] {
    CefRefPtr<CefLabelButton> b = CefLabelButton::CreateLabelButton(
        new PillDelegate([this, alive] { if (*alive) Hovered(); }), "");
    b->SetFocusable(false);
    b->SetInkDropEnabled(false);
    b->SetInsets(CefInsets(0, 0, 0, 0));
    return b;
  };
  panel_ = CefPanel::CreatePanel(nullptr);
  middle_ = CefPanel::CreatePanel(nullptr);
  left_ = button();
  label_ = button();
  right_ = button();
  label_->SetFontList("Inter, Cantarell, Noto Sans, Segoe UI, Sans, 12px");
  label_->SetHorizontalAlignment(CEF_HORIZONTAL_ALIGNMENT_LEFT);
  CefBoxLayoutSettings row;
  row.horizontal = true;
  CefRefPtr<CefBoxLayout> layout = panel_->SetToBoxLayout(row);
  panel_->AddChildView(left_);
  panel_->AddChildView(middle_);
  panel_->AddChildView(right_);
  layout->SetFlexForView(middle_, 1);
  CefBoxLayoutSettings inner;
  inner.horizontal = true;
  inner.inside_border_insets = {1, 0, 1, 0};  // the line above and below
  CefRefPtr<CefBoxLayout> text = middle_->SetToBoxLayout(inner);
  middle_->AddChildView(label_);
  text->SetFlexForView(label_, 1);
  overlay_ = window_->AddOverlayView(panel_, CEF_DOCKING_MODE_CUSTOM, false);
  overlay_->SetVisible(false);
}

void LinkPill::Paint(bool dark, float scale) {
  const Colors c = PillColors(dark);
  const int w = std::max(1, static_cast<int>(std::lround(kCap * scale)));
  const int h = std::max(1, static_cast<int>(std::lround(kHeight * scale)));
  for (bool left : {true, false}) {
    CefRefPtr<CefImage> image = CefImage::CreateImage();
    const std::vector<unsigned char> rgba = PaintCap(left, c, scale, w, h);
    image->AddBitmap(scale, w, h, CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_POSTMULTIPLIED,
                     rgba.data(), rgba.size());
    CefRefPtr<CefLabelButton> cap = left ? left_ : right_;
    cap->SetImage(CEF_BUTTON_STATE_NORMAL, image);
    cap->SetMinimumSize(CefSize(kCap, kHeight));
    cap->SetMaximumSize(CefSize(kCap, kHeight));
    cap->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }
  panel_->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  middle_->SetBackgroundColor(c.line);
  label_->SetBackgroundColor(c.fill);
  label_->SetEnabledTextColors(c.text);
}

void LinkPill::Show(const std::string& url, const CefRect& card, bool dark) {
  if (!window_ || window_->IsClosed()) return;
  const int room = std::min(kMaxWidth, card.width - 2 * kMargin);
  const std::string text =
      room < 80 ? std::string() : core::LinkLabel(url, static_cast<size_t>((room - 2 * kCap) / kCharWidth));
  if (text.empty()) {
    Hide();
    return;
  }
  if (!overlay_) Build();
  CefRefPtr<CefDisplay> display = window_->GetDisplay();
  const float scale = display && display->GetDeviceScaleFactor() > 0 ? display->GetDeviceScaleFactor() : 1.0f;
  if (!painted_ || dark != dark_ || scale != scale_) {
    painted_ = true;
    dark_ = dark;
    scale_ = scale;
    Paint(dark, scale);
  }
  if (url != avoid_url_) avoid_url_.clear();
  url_ = url;
  card_ = card;
  if (text != text_) {
    text_ = text;
    label_->SetText(text);
  }
  const int width = std::min(room, label_->GetPreferredSize().width + 2 * kCap);
  const int x = avoid_url_.empty() ? card.x + kMargin : card.x + card.width - kMargin - width;
  const CefRect bounds(x, card.y + card.height - kMargin - kHeight, width, kHeight);
  if (overlay_->GetBounds() != bounds) overlay_->SetBounds(bounds);
  panel_->Layout();
  if (!overlay_->IsVisible()) overlay_->SetVisible(true);
}

void LinkPill::Hovered() {
  if (url_.empty() || !avoid_url_.empty() || !visible()) return;
  avoid_url_ = url_;
  const std::string url = url_;
  const CefRect card = card_;
  Show(url, card, dark_);
}

void LinkPill::Hide() {
  url_.clear();
  text_.clear();
  if (overlay_ && overlay_->IsValid() && overlay_->IsVisible()) overlay_->SetVisible(false);
}

void LinkPill::Close() {
  *alive_ = false;
  if (overlay_ && overlay_->IsValid()) overlay_->Destroy();
  overlay_ = nullptr;
  panel_ = middle_ = nullptr;
  left_ = label_ = right_ = nullptr;
  window_ = nullptr;
  url_.clear();
  text_.clear();
}

bool LinkPill::visible() const {
  return overlay_ && overlay_->IsValid() && overlay_->IsVisible();
}

CefRect LinkPill::bounds() const {
  return overlay_ && overlay_->IsValid() ? overlay_->GetBounds() : CefRect();
}

}  // namespace birch::ui
