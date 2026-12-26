#include "ui/peek/peek_host.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "include/cef_task.h"
#include "include/views/cef_button_delegate.h"

#include "core/site.h"
#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

void PostDelayed(std::function<void()> fn, int64_t delay_ms) {
  CefPostDelayedTask(TID_UI, new FnTask(std::move(fn)), delay_ms);
}

// The sheet behind a preview before its colour is known (see DimColor).
constexpr cef_color_t kDim = 0xFF26232E;
// The Mac's Peek (spec/visual/motion.md, peek.open-close): the panel scales
// in over 340 ms on the settle curve and out over 160 ms on the leave curve.
constexpr int kOpenMs = 340;
constexpr int kLeaveMs = 160;
// The sheet behind a preview: the window's surround colour, darkened, and
// opaque once it is in. The card's four rounded corners are native masks and
// its rail is an opaque page; both must match what is behind them, and no one
// here knows what the page under the sheet looks like.
constexpr int kDimAlpha = 0xFF;
constexpr double kSheetDark = 0.6;   // the surround is darkened to this
constexpr unsigned kPageGuess = 0xB0;  // the page behind, while the sheet fades
constexpr double kEnterScale = 0.94;
constexpr double kLeaveScale = 0.97;

}  // namespace

// One preview page's reports.
class PeekHost::PageWatcher : public engine::PageObserver {
 public:
  PageWatcher(PeekHost* host, std::string url) : host_(host), url_(std::move(url)) {}
  const std::string& url() const { return url_; }

  void OnPageAddress(const std::string&, bool) override { host_->PageChanged(this); }
  void OnPageTitle(const std::string&) override { host_->PageChanged(this); }
  void OnPageLoading(bool, bool, bool) override { host_->PageChanged(this); }
  void OnPageLoadFinished(const std::string& url, const std::string& title) override {
    if (host_->page_ && host_->page_->watcher.get() == this) {
      host_->actions_->PeekLoaded(url, title);
    }
  }
  void OnPageCrashed() override { host_->PageChanged(this); }
  void OnPageClosed() override { host_->SlotClosed(this); }
  void OnPageWantsNewTab(const std::string& url, bool foreground) override {
    if (host_->page_ && host_->page_->watcher.get() == this) {
      host_->actions_->PeekNewTab(url, foreground);
    }
  }
  NewPage OnPageWantsPage(const std::string& url, bool foreground, bool, bool) override {
    if (!host_->page_ || host_->page_->watcher.get() != this) return NewPage::kNone;
    return host_->actions_->PeekWantsPage(url, foreground);
  }
  void OnPageOpened(std::unique_ptr<engine::Page> page, const std::string& url,
                    NewPage as) override {
    host_->actions_->PeekPageOpened(std::move(page), url, as);
  }
  bool OnPageClosesItself() override {
    host_->PageEnds(this);
    return true;
  }

 private:
  PeekHost* host_;
  std::string url_;
};

// The dimmed area around the card: one press closes the preview.
class PeekHost::DimDelegate : public CefButtonDelegate {
 public:
  explicit DimDelegate(PeekHost* host) : host_(host) {}
  void Detach() { host_ = nullptr; }
  void OnButtonPressed(CefRefPtr<CefButton>) override {
    if (host_ && host_->is_open()) host_->actions_->PeekClose();
  }
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(host_ ? host_->DimColor() : kDim);
  }

 private:
  PeekHost* host_;
  IMPLEMENT_REFCOUNTING(DimDelegate);
};

// Re-places the strip and the page whenever the card is laid out (CEF's panel
// lays its children out itself and would otherwise undo the bounds).
class PeekHost::CardDelegate : public CefPanelDelegate {
 public:
  explicit CardDelegate(PeekHost* host) : host_(host) {}
  void Detach() { host_ = nullptr; }
  void OnLayoutChanged(CefRefPtr<CefView>, const CefRect&) override {
    if (host_) host_->LayChildren();
  }

 private:
  PeekHost* host_;
  IMPLEMENT_REFCOUNTING(CardDelegate);
};

PeekHost::PeekHost(PeekActions* actions, bool is_private)
    : actions_(actions), is_private_(is_private) {}

PeekHost::~PeekHost() { *alive_ = false; }

void PeekHost::Build(CefRefPtr<CefWindow> window) {
  window_ = window;
  strip_ = engine::UiPage::Create("peek", this, 0, is_private_);
  card_delegate_ = new CardDelegate(this);
  card_ = CefPanel::CreatePanel(card_delegate_);
  card_->AddChildView(strip_->view());
  dim_delegate_ = new DimDelegate(this);
  dim_ = CefLabelButton::CreateLabelButton(dim_delegate_, "");
  dim_->SetFocusable(false);
  dim_->SetInkDropEnabled(false);
  dim_->SetInsets(CefInsets(0, 0, 0, 0));
  dim_->SetBackgroundColor(kDim);
  dim_overlay_ = window->AddOverlayView(dim_, CEF_DOCKING_MODE_CUSTOM, false);
  card_overlay_ = window->AddOverlayView(card_, CEF_DOCKING_MODE_CUSTOM, true);
  dim_overlay_->SetVisible(false);
  card_overlay_->SetVisible(false);
  // After the card, so the masks sit above it.
  corners_ = std::make_unique<RoundedCard>(CornerRadius());
  corners_->Attach(window);
}

CefRect PeekHost::DrawnRect() const {
  const CefRect r = CardRect();
  if (scale_ >= 0.9999) return r;
  const int w = std::max(2, static_cast<int>(std::lround(r.width * scale_)));
  const int h = std::max(2, static_cast<int>(std::lround(r.height * scale_)));
  return CefRect(r.x + (r.width - w) / 2, r.y + (r.height - h) / 2, w, h);
}

unsigned PeekHost::SurroundRgb() const {
  unsigned v = 0xECE9F7;
  const std::string& hex = look_.background;
  if (hex.size() == 7 && hex[0] == '#') v = static_cast<unsigned>(std::strtoul(hex.c_str() + 1, nullptr, 16));
  return v;
}

cef_color_t PeekHost::DimColor() const {
  const unsigned v = SurroundRgb();
  auto part = [&](unsigned shift) { return static_cast<int>(std::lround(((v >> shift) & 0xFF) * kSheetDark)); };
  return CefColorSetARGB(static_cast<int>(std::lround(kDimAlpha * dim_alpha_)), part(16), part(8), part(0));
}

// The corners are drawn over the sheet: its colour, over a light page while it
// fades.
cef_color_t PeekHost::CornerColor() const {
  const unsigned v = SurroundRgb();
  const double a = (kDimAlpha / 255.0) * dim_alpha_;
  auto part = [&](unsigned shift) {
    const double sheet = ((v >> shift) & 0xFF) * kSheetDark;
    return static_cast<int>(std::lround(sheet * a + kPageGuess * (1 - a)));
  };
  return CefColorSetARGB(255, part(16), part(8), part(0));
}

void PeekHost::ApplyMotion() {
  if (!card_ || !card_overlay_ || !card_overlay_->IsValid()) return;
  if (dim_) dim_->SetBackgroundColor(DimColor());
  card_overlay_->SetBounds(DrawnRect());
  LayChildren();
  if (corners_) {
    corners_->SetColor(CornerColor());
    CefRect page = DrawnRect();
    page.width = std::max(1, page.width - kPeekRailWidth);
    corners_->PlaceAt(page, shown_);
  }
}

void PeekHost::AnimateIn() {
  const bool reduced = motion::ReducedMotion();
  const int ms = reduced ? motion::kFadeInMs : kOpenMs;
  tween_.Start(ms, motion::Curve::kSettle, [this, reduced](double t) {
    scale_ = reduced ? 1.0 : kEnterScale + (1.0 - kEnterScale) * t;
    dim_alpha_ = t;
    ApplyMotion();
  });
}

void PeekHost::AnimateOut() {
  const bool reduced = motion::ReducedMotion();
  const int ms = reduced ? motion::kFadeOutMs : kLeaveMs;
  tween_.Start(ms, motion::Curve::kLeave, [this, reduced](double t) {
    scale_ = reduced ? 1.0 : 1.0 + (kLeaveScale - 1.0) * t;
    dim_alpha_ = 1.0 - t;
    ApplyMotion();
  });
}

// The card is gone at once (its page moved into a tab); the dim fades.
void PeekHost::FadeDimOnly() {
  const int generation = ++generation_;
  shown_ = false;
  if (card_overlay_ && card_overlay_->IsValid()) card_overlay_->SetVisible(false);
  if (corners_) corners_->PlaceAt(CefRect(), false);
  tween_.Start(motion::kFadeOutMs, motion::Curve::kLeave,
               [this](double t) {
                 dim_alpha_ = 1.0 - t;
                 if (dim_) dim_->SetBackgroundColor(DimColor());
               },
               [this, generation, alive = alive_] {
                 if (!*alive || generation != generation_) return;
                 if (dim_overlay_ && dim_overlay_->IsValid()) dim_overlay_->SetVisible(false);
                 scale_ = 1;
                 dim_alpha_ = 1;
               });
}

CefRect PeekHost::CardRect() const {
  const int mx = std::clamp((area_.width - 200) / 2, 0, 54);
  const int my = 14;
  int w = std::max(200, area_.width - 2 * mx + kPeekRailWidth);
  int h = std::max(160, area_.height - 2 * my);
  w = std::min(w, std::max(200, area_.width));
  h = std::min(h, std::max(160, area_.height));
  return CefRect(area_.x + std::max(0, (area_.width - w - kPeekRailWidth) / 2),
                 area_.y + (area_.height - h) / 2, w, h);
}

void PeekHost::Place(const CefRect& area) {
  area_ = area;
  if (!card_ || !card_overlay_ || !card_overlay_->IsValid()) return;
  dim_overlay_->SetBounds(area_);
  ApplyMotion();
}

// The card grows and shrinks around the page, which keeps its full size and
// its place on the screen throughout: a resize at every step would have the
// site lay itself out again each time. (The Mac scales a picture of the
// card; a CEF view cannot be scaled, only clipped.) The rail beside the page
// follows the card's right edge.
void PeekHost::LayChildren() {
  if (!card_ || !strip_) return;
  const CefRect full = CardRect(), drawn = DrawnRect();
  const int page_width = std::max(1, full.width - kPeekRailWidth);
  const int dx = drawn.x - full.x, dy = drawn.y - full.y;
  auto put = [](const CefRefPtr<CefView>& view, const CefRect& r) {
    if (view->GetBounds() != r) view->SetBounds(r);
  };
  // The page is the lower of the two: the rail covers what reaches under it.
  const Slot* slot = page_ ? page_.get() : leaving_.get();
  if (slot && slot->page->view()) put(slot->page->view(), CefRect(-dx, -dy, page_width, full.height));
  put(strip_->view(), CefRect(drawn.width - kPeekRailWidth, -dy, kPeekRailWidth, full.height));
}

void PeekHost::SetShown(bool shown, bool immediately) {
  const int generation = ++generation_;
  if (shown) {
    shown_ = true;
    if (dim_overlay_ && dim_overlay_->IsValid()) dim_overlay_->SetVisible(true);
    if (card_overlay_ && card_overlay_->IsValid()) card_overlay_->SetVisible(true);
    return;
  }
  auto hide = [this, generation, alive = alive_] {
    if (!*alive || generation != generation_ || page_) return;  // opened again meanwhile
    CloseLeaving();
    shown_ = false;
    tween_.Cancel();
    scale_ = 1;
    dim_alpha_ = 1;
    if (dim_overlay_ && dim_overlay_->IsValid()) dim_overlay_->SetVisible(false);
    if (card_overlay_ && card_overlay_->IsValid()) card_overlay_->SetVisible(false);
    if (corners_) corners_->PlaceAt(CefRect(), false);
  };
  if (immediately || !card_) {
    hide();
  } else {
    // The strip plays its "leave", the card shrinks and the dim fades;
    // PeekHost lives as long as its window.
    AnimateOut();
    PostDelayed(hide, kLeaveMs + 2 * 16);
  }
}

void PeekHost::Open(CefRefPtr<CefWindow> window,
                    std::shared_ptr<engine::Profile> profile,
                    const std::string& url, const PeekLook& look,
                    std::unique_ptr<engine::Page> page) {
  if (!card_) Build(window);
  CloseLeaving();
  if (page_) {
    // A new preview replaces the old one.
    if (page_->page->view()) page_->page->view()->SetVisible(false);
    page_->page->Close(/*force=*/true);
    closing_.push_back(std::move(page_));
    page_.reset();
  }
  look_ = look;
  auto slot = std::make_unique<Slot>();
  slot->watcher = std::make_unique<PageWatcher>(this, url);
  if (page) {
    slot->page = std::move(page);
    slot->page->SetObserver(slot->watcher.get());
  } else {
    slot->page = engine::Page::Create(std::move(profile), url, slot->watcher.get());
  }
  card_->AddChildViewAt(slot->page->view(), 0);  // under the rail (LayChildren)
  page_ = std::move(slot);
  const bool was_shown = shown_ && !tween_.running();
  tween_.Cancel();
  scale_ = 1;
  dim_alpha_ = 1;
  Place(area_);
  SetShown(true, true);
  if (!was_shown) AnimateIn();  // a replaced preview just swaps its page
  PushState(true);
  page_->page->Focus();
}

void PeekHost::Close() {
  if (!page_) return;
  SendStrip("peek.hide", "{}");
  // The page stays in the card while that shrinks, and closes with it: taken
  // out first, an empty card would be left to go.
  leaving_ = std::move(page_);
  page_.reset();
  SetShown(false, false);
}

void PeekHost::CloseLeaving() {
  if (!leaving_) return;
  if (leaving_->page->view()) leaving_->page->view()->SetVisible(false);
  leaving_->page->Close(/*force=*/true);
  closing_.push_back(std::move(leaving_));
  leaving_.reset();
}

std::unique_ptr<engine::Page> PeekHost::ReleasePage() {
  if (!page_) return nullptr;
  std::unique_ptr<engine::Page> page = std::move(page_->page);
  if (card_ && page->view()) card_->RemoveChildView(page->view());
  page->SetObserver(nullptr);
  page_.reset();
  FadeDimOnly();
  return page;
}

void PeekHost::SetSplitAvailable(bool available) {
  split_available_ = available;
  if (page_) PushState(false);
}

void PeekHost::PushState(bool show) {
  if (!page_ || !strip_) return;
  engine::Page* page = page_->page.get();
  uc::PeekState state;
  state.mode = "peek";
  const std::string url = !page->display_url().empty() ? page->display_url() : page_->watcher->url();
  const core::AddressBox box = core::AddressBoxFor(url);
  state.host = box.text.value_or(std::string());
  state.title = page->title();
  state.secure = !box.not_secure_lock;
  state.loading = page->IsLoading();
  state.split = split_available_;
  state.is_private = is_private_;
  state.colors = look_.colors;
  state.background = look_.background;
  SendStrip(show ? "peek.show" : "peek.state", uc::PeekStateJson(state));
}

void PeekHost::PageChanged(PageWatcher* watcher) {
  if (page_ && page_->watcher.get() == watcher) PushState(false);
}

void PeekHost::SendStrip(const std::string& name, const std::string& json) {
  if (strip_->ready()) {
    strip_->Send(name, json);
    return;
  }
  pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                [&](const auto& p) { return p.first == name; }),
                 pending_.end());
  pending_.emplace_back(name, json);
}

void PeekHost::FlushPending() {
  std::vector<std::pair<std::string, std::string>> list;
  list.swap(pending_);
  for (const auto& p : list) strip_->Send(p.first, p.second);
}

void PeekHost::PageEnds(PageWatcher* watcher) {
  PostDelayed([this, watcher, alive = alive_] {
    if (*alive && page_ && page_->watcher.get() == watcher) actions_->PeekEnded();
  }, 0);
}

void PeekHost::SlotClosed(PageWatcher* watcher) {
  // The watcher is the caller: erase on the next turn.
  PostDelayed([this, watcher, alive = alive_] {
    if (!*alive) return;
    closing_.erase(std::remove_if(closing_.begin(), closing_.end(),
                                  [watcher](const std::unique_ptr<Slot>& s) {
                                    return s->watcher.get() == watcher;
                                  }),
                   closing_.end());
    if (leaving_ && leaving_->watcher.get() == watcher) leaving_.reset();
    if (page_ && page_->watcher.get() == watcher) {
      // The page closed by itself (window.close()): the preview ends.
      page_.reset();
      actions_->PeekClose();
    }
    actions_->PeekPieceClosed();
  }, 0);
}

void PeekHost::OnUiMessage(const uc::Message& m) {
  switch (m.kind) {
    case uc::Kind::kUiReady:
      if (page_) {
        // A fresh show carries the current state; also sending the queued copy would play the
        // strip's enter twice (a preview opened before the strip page had loaded).
        pending_.clear();
        PushState(true);
      } else {
        FlushPending();
      }
      break;
    case uc::Kind::kPeekClose:
      if (is_open()) actions_->PeekClose();
      break;
    case uc::Kind::kPeekExpand:
      if (is_open()) actions_->PeekExpand();
      break;
    case uc::Kind::kPeekSplit:
      if (is_open() && split_available_) actions_->PeekSplit();
      break;
    default:
      break;  // other pages' messages
  }
}

void PeekHost::PressOutsideForTest() {
  if (platform::IsTestRun() && dim_delegate_ && dim_) dim_delegate_->OnButtonPressed(dim_);
}

std::string PeekHost::CardBoundsForTest() const {
  if (!shown_ || !card_overlay_ || !card_overlay_->IsValid()) return std::string();
  const CefRect r = CardRect();
  return std::to_string(r.x) + "," + std::to_string(r.y) + "," +
         std::to_string(r.width) + "," + std::to_string(r.height);
}

void PeekHost::DestroyOverlays() {
  tween_.Cancel();
  CloseLeaving();
  corners_.reset();
  if (dim_delegate_) dim_delegate_->Detach();
  if (card_delegate_) card_delegate_->Detach();
  if (card_overlay_) {
    if (page_ && page_->page->view()) page_->page->view()->SetVisible(false);
    card_overlay_->Destroy();
    card_overlay_ = nullptr;
  }
  if (dim_overlay_) {
    dim_overlay_->Destroy();
    dim_overlay_ = nullptr;
  }
  // The card must let go of its children, or the strip's browser (and a live
  // preview page) would still have a parent and never finish closing.
  if (card_) {
    card_->RemoveAllChildViews();
    card_ = nullptr;
  }
  dim_ = nullptr;
  if (strip_) strip_->CloseDetached();
}

bool PeekHost::TryCloseForWindow() {
  CloseLeaving();
  bool ready = true;
  if (page_) ready = page_->page->TryCloseForWindow() && ready;
  for (auto& slot : closing_) ready = slot->page->TryCloseForWindow() && ready;
  if (strip_) ready = strip_->closed() && ready;
  return ready;
}

}  // namespace birch::ui
