#include "ui/split/split_view.h"

#include <algorithm>
#include <cmath>

#include "include/views/cef_fill_layout.h"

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
                     const std::string& surround) {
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
  const std::string json = uc::SplitStateJson(state);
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
      d.Push(json);
    }
    d.view()->SetVisible(used);
    d.visible = used;
  }
  shown_ = true;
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
  if (outer_) outer_->SetEnabled(true);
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

bool SplitView::divider_visible(size_t index) const {
  return index < dividers_.size() && dividers_[index]->visible;
}

}  // namespace birch::ui
