#include "ui/peek/peek_host.h"

#include <algorithm>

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

// The page behind a preview dims to this (alpha 40 %).
constexpr cef_color_t kDim = 0x66000000;
// How long the strip's "leave" runs before the card is taken away.
constexpr int kLeaveMs = 140;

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
    view->SetBackgroundColor(kDim);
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
}

CefRect PeekHost::CardRect() const {
  const int mx = std::max(24, area_.width * 7 / 100);
  const int my = 20;
  int w = std::max(200, area_.width - 2 * mx);
  int h = std::max(160, area_.height - 2 * my);
  w = std::min(w, std::max(200, area_.width));
  h = std::min(h, std::max(160, area_.height));
  return CefRect(area_.x + (area_.width - w) / 2, area_.y + (area_.height - h) / 2, w, h);
}

void PeekHost::Place(const CefRect& area) {
  area_ = area;
  if (!card_ || !card_overlay_ || !card_overlay_->IsValid()) return;
  dim_overlay_->SetBounds(area_);
  card_overlay_->SetBounds(CardRect());
  LayChildren();
}

void PeekHost::LayChildren() {
  if (!card_ || !strip_) return;
  const CefRect rect = CardRect();
  strip_->view()->SetBounds(CefRect(0, 0, rect.width, kPeekHeaderHeight));
  if (page_ && page_->page->view()) {
    page_->page->view()->SetBounds(
        CefRect(0, kPeekHeaderHeight, rect.width, std::max(1, rect.height - kPeekHeaderHeight)));
  }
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
    shown_ = false;
    if (dim_overlay_ && dim_overlay_->IsValid()) dim_overlay_->SetVisible(false);
    if (card_overlay_ && card_overlay_->IsValid()) card_overlay_->SetVisible(false);
  };
  if (immediately || !card_) {
    hide();
  } else {
    // The strip plays its "leave"; PeekHost lives as long as its window.
    PostDelayed(hide, kLeaveMs);
  }
}

void PeekHost::Open(CefRefPtr<CefWindow> window,
                    std::shared_ptr<engine::Profile> profile,
                    const std::string& url, const PeekLook& look) {
  if (!card_) Build(window);
  if (page_) {
    // A new preview replaces the old one.
    if (page_->page->view()) page_->page->view()->SetVisible(false);
    page_->page->Close();
    closing_.push_back(std::move(page_));
    page_.reset();
  }
  look_ = look;
  auto slot = std::make_unique<Slot>();
  slot->watcher = std::make_unique<PageWatcher>(this, url);
  slot->page = engine::Page::Create(std::move(profile), url, slot->watcher.get());
  card_->AddChildView(slot->page->view());
  page_ = std::move(slot);
  Place(area_);
  SetShown(true, true);
  PushState(true);
  page_->page->Focus();
}

void PeekHost::Close() {
  if (!page_) return;
  SendStrip("peek.hide", "{}");
  if (page_->page->view()) page_->page->view()->SetVisible(false);
  page_->page->Close();
  closing_.push_back(std::move(page_));
  page_.reset();
  SetShown(false, false);
}

std::unique_ptr<engine::Page> PeekHost::ReleasePage() {
  if (!page_) return nullptr;
  std::unique_ptr<engine::Page> page = std::move(page_->page);
  if (card_ && page->view()) card_->RemoveChildView(page->view());
  page->SetObserver(nullptr);
  page_.reset();
  SetShown(false, true);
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

void PeekHost::SlotClosed(PageWatcher* watcher) {
  // The watcher is the caller: erase on the next turn.
  PostDelayed([this, watcher, alive = alive_] {
    if (!*alive) return;
    closing_.erase(std::remove_if(closing_.begin(), closing_.end(),
                                  [watcher](const std::unique_ptr<Slot>& s) {
                                    return s->watcher.get() == watcher;
                                  }),
                   closing_.end());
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
      FlushPending();
      if (page_) PushState(true);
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
  const CefRect r = card_overlay_->GetBounds();
  return std::to_string(r.x) + "," + std::to_string(r.y) + "," +
         std::to_string(r.width) + "," + std::to_string(r.height);
}

void PeekHost::DestroyOverlays() {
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
  bool ready = true;
  if (page_) ready = page_->page->TryCloseForWindow() && ready;
  for (auto& slot : closing_) ready = slot->page->TryCloseForWindow() && ready;
  if (strip_) ready = strip_->closed() && ready;
  return ready;
}

}  // namespace birch::ui
