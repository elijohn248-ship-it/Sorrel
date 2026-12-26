#include "ui/split/split_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "include/views/cef_fill_layout.h"
#include "include/views/cef_label_button.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_panel_delegate.h"

#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;

// One gap's page. It reports drags and asks for its state on ui.ready.
class SplitView::Divider : public engine::UiPageObserver {
 public:
  Divider(SplitView* owner, size_t index, bool is_private)
      : owner_(owner), index_(index),
        page_(engine::UiPage::Create("split", this, 0, is_private)) {}
  ~Divider() override { owner_ = nullptr; }

  engine::UiPage* page() const { return page_.get(); }
  CefRefPtr<CefView> view() const { return page_->view(); }
  size_t index() const { return index_; }
  void Push(const std::string& json) {
    state_ = json;
    if (page_->ready()) page_->Send("split.show", state_);
  }
  bool visible = false;

  void OnUiMessage(const uc::Message& m) override {
    if (!owner_) return;
    if (m.kind == uc::Kind::kUiReady) {
      if (!state_.empty()) page_->Send("split.show", state_);
    } else if (m.kind == uc::Kind::kSplitDrag) {
      owner_->actions_->SplitDragged(index_, m.text, m.value);
    } else if (m.kind == uc::Kind::kAddressCancel) {
      owner_->actions_->SplitResizeDone();
    }
  }
  void OnUiClosed() override {
    if (owner_) owner_->actions_->SplitPieceClosed();
  }

 private:
  SplitView* owner_;
  size_t index_;
  std::unique_ptr<engine::UiPage> page_;
  std::string state_;
};


namespace {
constexpr int kRingWidth = 2;
constexpr int kRingRadius = RoundedCard::radius();

class InertButton : public CefButtonDelegate {
 public:
  void OnButtonPressed(CefRefPtr<CefButton>) override {}
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }
 private:
  IMPLEMENT_REFCOUNTING(InertButton);
};

// A strip's fill; CEF clears custom backgrounds on theme changes.
class StripDelegate : public CefPanelDelegate {
 public:
  void set_color(cef_color_t c) { color_ = c; }
  void OnThemeChanged(CefRefPtr<CefView> view) override { view->SetBackgroundColor(color_); }
 private:
  cef_color_t color_ = 0;
  IMPLEMENT_REFCOUNTING(StripDelegate);
};

// One quarter of a ring (outer radius = the card radius), in |color| with its alpha.
CefRefPtr<CefImage> RingCorner(cef_color_t color, int corner) {
  auto image = CefImage::CreateImage();
  for (int scale : {1, 2}) {
    const int side = kRingRadius * scale;
    const double inner = side - kRingWidth * scale;
    std::vector<unsigned char> rgba(static_cast<size_t>(side * side * 4));
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        const double dx = (corner & 1) ? x + 0.5 : side - x - 0.5;
        const double dy = (corner & 2) ? y + 0.5 : side - y - 0.5;
        const double d = std::hypot(dx, dy);
        const double cover = std::clamp(side - d + 0.5, 0.0, 1.0) * std::clamp(d - inner + 0.5, 0.0, 1.0);
        const size_t i = static_cast<size_t>((y * side + x) * 4);
        const double a = cover * CefColorGetA(color) / 255.0;
        rgba[i] = static_cast<unsigned char>(CefColorGetR(color));
        rgba[i + 1] = static_cast<unsigned char>(CefColorGetG(color));
        rgba[i + 2] = static_cast<unsigned char>(CefColorGetB(color));
        rgba[i + 3] = static_cast<unsigned char>(std::lround(255 * a));
      }
    }
    image->AddBitmap(static_cast<float>(scale), side, side, CEF_COLOR_TYPE_RGBA_8888,
                     CEF_ALPHA_TYPE_POSTMULTIPLIED, rgba.data(), rgba.size());
  }
  return image;
}
}  // namespace

// The focused pane's ring: four straight strips and four rounded corners,
// all overlay views over the page (the corners' arcs follow the card masks).
class SplitView::FocusRing {
 public:
  explicit FocusRing(CefRefPtr<CefWindow> window) {
    for (size_t i = 0; i < 4; ++i) {
      corners_[i] = CefLabelButton::CreateLabelButton(new InertButton(), "");
      corners_[i]->SetEnabled(false);
      corners_[i]->SetFocusable(false);
      corners_[i]->SetInkDropEnabled(false);
      corners_[i]->SetInsets(CefInsets(0, 0, 0, 0));
      corners_[i]->SetMinimumSize(CefSize(kRingRadius, kRingRadius));
      corners_[i]->SetMaximumSize(CefSize(kRingRadius, kRingRadius));
      corners_[i]->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
      overlays_[i] = window->AddOverlayView(corners_[i], CEF_DOCKING_MODE_CUSTOM, false);
      strip_delegates_[i] = new StripDelegate();
      strips_[i] = CefPanel::CreatePanel(strip_delegates_[i]);
      overlays_[4 + i] = window->AddOverlayView(strips_[i], CEF_DOCKING_MODE_CUSTOM, false);
    }
  }
  ~FocusRing() {
    for (auto& o : overlays_) {
      if (o && o->IsValid()) o->Destroy();
    }
  }
  void Hide() {
    visible_ = 0;
    for (auto& o : overlays_) {
      if (o && o->IsValid()) o->SetVisible(false);
    }
  }
  int visible() const { return visible_; }
  // |r| is the focused pane in window coordinates.
  void Place(const CefRect& r, bool dark) {
    if (r.width < 2 * kRingRadius || r.height < 2 * kRingRadius) {
      Hide();
      return;
    }
    const cef_color_t color = dark ? CefColorSetARGB(217, 255, 255, 255) : CefColorSetARGB(115, 0, 0, 0);
    if (!has_color_ || color != color_) {
      color_ = color;
      has_color_ = true;
      for (size_t i = 0; i < 4; ++i) {
        corners_[i]->SetImage(CEF_BUTTON_STATE_DISABLED, RingCorner(color, static_cast<int>(i)));
        strip_delegates_[i]->set_color(color);
        strips_[i]->SetBackgroundColor(color);
      }
    }
    const int run_w = r.width - 2 * kRingRadius, run_h = r.height - 2 * kRingRadius;
    const CefRect strips[4] = {
        CefRect(r.x + kRingRadius, r.y, run_w, kRingWidth),                                  // top
        CefRect(r.x + kRingRadius, r.y + r.height - kRingWidth, run_w, kRingWidth),         // bottom
        CefRect(r.x, r.y + kRingRadius, kRingWidth, run_h),                                  // left
        CefRect(r.x + r.width - kRingWidth, r.y + kRingRadius, kRingWidth, run_h)};         // right
    for (size_t i = 0; i < 4; ++i) {
      const int x = r.x + ((i & 1) ? r.width - kRingRadius : 0);
      const int y = r.y + ((i & 2) ? r.height - kRingRadius : 0);
      if (overlays_[i]->IsValid()) {
        overlays_[i]->SetBounds(CefRect(x, y, kRingRadius, kRingRadius));
        overlays_[i]->SetVisible(true);
      }
      if (overlays_[4 + i]->IsValid()) {
        overlays_[4 + i]->SetBounds(strips[i]);
        overlays_[4 + i]->SetVisible(true);
      }
    }
    visible_ = 8;
  }

 private:
  std::array<CefRefPtr<CefLabelButton>, 4> corners_;
  std::array<CefRefPtr<CefPanel>, 4> strips_;
  std::array<CefRefPtr<StripDelegate>, 4> strip_delegates_;
  std::array<CefRefPtr<CefOverlayController>, 8> overlays_;
  cef_color_t color_ = 0;
  bool has_color_ = false;
  int visible_ = 0;
};

SplitView::SplitView(SplitActions* actions, bool is_private)
    : actions_(actions), is_private_(is_private) {}

SplitView::~SplitView() = default;

void SplitView::Attach(CefRefPtr<CefWindow> window, CefRefPtr<CefPanel> area,
                       RoundedCard* outer) {
  window_ = window;
  area_ = area;
  outer_ = outer;
}

int SplitView::UsableLength() const {
  if (!area_) return 0;
  const CefSize size = area_->GetSize();
  const int length = stacked_ ? size.height : size.width;
  const int gaps = static_cast<int>(rects_.size() > 1 ? rects_.size() - 1 : 0) * kSplitGap;
  return std::max(1, length - gaps);
}

void SplitView::EnsureCards(size_t count) {
  if (!decor_) {
    decor_ = CefPanel::CreatePanel(nullptr);
    area_->AddChildView(decor_);  // first child: under every page
    decor_->SetVisible(true);
  }
  while (cards_.size() < count) {
    auto card = std::make_unique<RoundedCard>();
    decor_->AddChildView(card->view());
    card->Attach(window_);
    cards_.push_back(std::move(card));
  }
}

void SplitView::EnsureDividers(size_t count) {
  while (dividers_.size() < count) {
    auto divider = std::make_unique<Divider>(this, dividers_.size(), is_private_);
    area_->AddChildView(divider->view());
    divider->view()->SetVisible(false);
    dividers_.push_back(std::move(divider));
  }
}

void SplitView::Compute(const std::vector<double>& fractions) {
  const CefSize size = area_->GetSize();
  const size_t n = fractions.size();
  const int length = stacked_ ? size.height : size.width;
  const int usable = std::max(1, length - static_cast<int>(n - 1) * kSplitGap);
  rects_.clear();
  int at = 0;
  for (size_t i = 0; i < n; ++i) {
    int take = i + 1 == n ? usable - (at - static_cast<int>(i) * kSplitGap)
                          : static_cast<int>(std::lround(fractions[i] * usable));
    take = std::max(1, take);
    if (stacked_) {
      rects_.push_back(CefRect(0, at, size.width, take));
    } else {
      rects_.push_back(CefRect(at, 0, take, size.height));
    }
    at += take + kSplitGap;
  }
}

bool SplitView::Ready(size_t panes) const {
  return decor_ && cards_.size() >= panes && dividers_.size() + 1 >= panes;
}

void SplitView::Prepare(size_t panes) {
  if (!area_ || !window_ || closing_ || panes < 2) return;
  EnsureCards(panes);
  EnsureDividers(panes - 1);
}

void SplitView::Show(const std::vector<CefRefPtr<CefView>>& panes, bool stacked,
                     const std::vector<double>& fractions, cef_color_t color,
                     const std::string& surround, size_t focused, bool dark) {
  if (!area_ || !window_ || panes.size() < 2 || panes.size() != fractions.size() || closing_ ||
      !Ready(panes.size())) {
    return;
  }
  stacked_ = stacked;
  surround_ = surround;
  Compute(fractions);
  const CefSize size = area_->GetSize();
  decor_->SetBounds(CefRect(0, 0, size.width, size.height));
  decor_->SetVisible(true);
  if (outer_) outer_->SetEnabled(false);
  for (size_t i = 0; i < cards_.size(); ++i) {
    const bool used = i < panes.size();
    if (used) {
      cards_[i]->SetColor(color);
      cards_[i]->view()->SetBounds(rects_[i]);
    }
    cards_[i]->view()->SetVisible(used);
    cards_[i]->SetEnabled(used);
  }
  for (size_t i = 0; i < panes.size(); ++i) {
    panes[i]->SetBounds(rects_[i]);
    panes[i]->SetVisible(true);
  }
  uc::SplitState state;
  state.stacked = stacked;
  state.is_private = is_private_;
  state.background = surround;
  const double usable = UsableLength();
  const double least = std::min(0.3, std::max(0.05, kSplitMinPane / usable)) * usable;
  for (size_t i = 0; i < dividers_.size(); ++i) {
    const bool used = i + 1 < panes.size();
    Divider& d = *dividers_[i];
    if (used) {
      CefRect gap;
      if (stacked) {
        gap = CefRect(0, rects_[i].y + rects_[i].height, size.width, kSplitGap);
      } else {
        gap = CefRect(rects_[i].x + rects_[i].width, 0, kSplitGap, size.height);
      }
      d.view()->SetBounds(gap);
      const double first = stacked ? rects_[i].height : rects_[i].width;
      const double pair = std::max(1.0, first + (stacked ? rects_[i + 1].height : rects_[i + 1].width));
      state.value = 100 * first / pair;
      state.min = std::min(50.0, 100 * least / pair);
      state.max = 100 - state.min;
      d.Push(uc::SplitStateJson(state));
    }
    d.view()->SetVisible(used);
    d.visible = used;
  }
  shown_ = true;
  // The ring sits on the focused pane, in window coordinates.
  CefPoint origin(0, 0);
  if (focused < rects_.size() && area_->ConvertPointToWindow(origin)) {
    if (!ring_) ring_ = std::make_unique<FocusRing>(window_);
    CefRect r = rects_[focused];
    ring_->Place(CefRect(origin.x + r.x, origin.y + r.y, r.width, r.height), dark);
  } else if (ring_) {
    ring_->Hide();
  }
}

void SplitView::Hide() {
  if (!shown_ && cards_.empty()) return;
  shown_ = false;
  rects_.clear();
  for (auto& card : cards_) {
    card->SetEnabled(false);
    card->view()->SetVisible(false);
  }
  for (auto& d : dividers_) {
    d->view()->SetVisible(false);
    d->visible = false;
  }
  if (decor_) decor_->SetVisible(false);
  if (ring_) ring_->Hide();
  if (outer_) outer_->SetEnabled(true);
}

bool SplitView::FocusDivider(size_t index) {
  if (!shown_ || !divider_visible(index) || !dividers_[index]->page()->ready()) return false;
  dividers_[index]->page()->Focus();
  dividers_[index]->page()->Send("split.focus", "{}");
  return true;
}

void SplitView::BeginClose() {
  if (closing_) return;
  closing_ = true;
  // A UI page hosted in the window must leave it before the window closes.
  for (auto& d : dividers_) {
    if (area_) area_->RemoveChildView(d->view());
    d->page()->CloseDetached();
  }
  for (auto& card : cards_) card->SetEnabled(false);
  ring_.reset();
}

bool SplitView::closed() const {
  for (const auto& d : dividers_) {
    if (!d->page()->closed()) return false;
  }
  return true;
}

std::string SplitView::BoundsForTest() const {
  std::string out;
  for (const CefRect& r : rects_) {
    out += (out.empty() ? "" : ";") + std::to_string(r.x) + "," + std::to_string(r.y) + "," +
           std::to_string(r.width) + "," + std::to_string(r.height);
  }
  return out;
}

engine::UiPage* SplitView::divider_page(size_t index) const {
  return index < dividers_.size() ? dividers_[index]->page() : nullptr;
}

int SplitView::FocusRingVisibleForTest() const { return ring_ ? ring_->visible() : 0; }

bool SplitView::divider_visible(size_t index) const {
  return index < dividers_.size() && dividers_[index]->visible;
}

}  // namespace birch::ui
