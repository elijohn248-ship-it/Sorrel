#include "ui/mini/mini_window.h"

#include <algorithm>

#include "include/cef_image.h"
#include "include/cef_task.h"
#include "include/views/cef_fill_layout.h"

#include "core/codec.h"
#include "core/site.h"
#include "core/ui_channel.h"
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
constexpr int kExpandAccelerator = 1;
constexpr int kStripHeight = 44;
}  // namespace

// The page's reports: the strip follows its address, title and loading.
class MiniWindow::PageWatcher : public engine::PageObserver {
 public:
  explicit PageWatcher(MiniWindow* window) : window_(window) {}
  void OnPageAddress(const std::string&, bool) override { window_->PushState(); }
  void OnPageTitle(const std::string&) override { window_->PushState(); }
  void OnPageLoading(bool, bool, bool) override { window_->PushState(); }
  void OnPageLoadFinished(const std::string& url, const std::string& title) override {
    window_->host_->MiniLoaded(url, title);
  }
  void OnPageCrashed() override { window_->PushState(); }
  void OnPageClosed() override { window_->RetryClose(); }
  // A link opened in a new tab from a mini window loads in the mini window.
  void OnPageWantsNewTab(const std::string& url, bool) override {
    if (window_->page_ && !window_->closing_) window_->page_->page->Load(url);
  }

 private:
  MiniWindow* window_;
};

MiniWindow::MiniWindow(MiniHost* host, std::shared_ptr<engine::Profile> profile,
                       const std::string& url, std::vector<std::string> colors, int index)
    : host_(host), colors_(std::move(colors)), index_(index), url_(url) {
  strip_ = engine::UiPage::Create("peek", this, 0, false);
  page_ = std::make_unique<Slot>();
  page_->watcher = std::make_unique<PageWatcher>(this);
  page_->page = engine::Page::Create(std::move(profile), url, page_->watcher.get());
}

MiniWindow::~MiniWindow() = default;

void MiniWindow::Open() { CefWindow::CreateTopLevelWindow(this); }

void MiniWindow::Close() {
  if (window_ && !window_->IsClosed()) window_->Close();
}

void MiniWindow::Activate() {
  if (!window_) return;
  if (window_->IsMinimized()) window_->Restore();
  window_->Activate();
}

std::string MiniWindow::CurrentUrl() const {
  if (!page_) return url_;
  const std::string& shown = page_->page->display_url();
  if (!shown.empty() && !engine::IsErrorPageUrl(shown)) return shown;
  return url_;
}

std::unique_ptr<engine::Page> MiniWindow::ReleasePage() {
  if (!page_) return nullptr;
  std::unique_ptr<engine::Page> page = std::move(page_->page);
  if (root_ && page->view()) root_->RemoveChildView(page->view());
  page->SetObserver(nullptr);
  page_.reset();
  return page;
}

void MiniWindow::Expand() {
  if (page_ && !closing_) host_->MiniOpenInBirch(this);
}

void MiniWindow::PushState() {
  if (!page_ || !strip_) return;
  uc::PeekState state;
  state.mode = "mini";
  const std::string& shown = page_->page->display_url();
  const core::AddressBox box = core::AddressBoxFor(shown.empty() ? url_ : shown);
  state.host = box.text.value_or(std::string());
  state.title = page_->page->title();
  state.secure = !box.not_secure_lock;
  state.loading = page_->page->IsLoading();
  state.colors = colors_;
  if (strip_->ready()) strip_->Send("peek.show", uc::PeekStateJson(state));
}

void MiniWindow::OnUiMessage(const uc::Message& m) {
  switch (m.kind) {
    case uc::Kind::kUiReady:
      PushState();
      break;
    case uc::Kind::kMiniExpand:
      Expand();
      break;
    default:
      break;  // other pages' messages
  }
}

void MiniWindow::RetryClose() {
  if (closing_ && window_ && !destroyed_) window_->Close();
}

void MiniWindow::Lay() {
  if (!root_ || !page_) return;
  const CefSize size = root_->GetSize();
  if (size.width <= 0 || size.height <= 0) return;
  strip_->view()->SetBounds(CefRect(0, 0, size.width, kStripHeight));
  if (CefRefPtr<CefView> view = page_->page->view()) {
    view->SetBounds(CefRect(0, kStripHeight, size.width, std::max(1, size.height - kStripHeight)));
  }
}

void MiniWindow::OnLayoutChanged(CefRefPtr<CefView> view, const CefRect&) {
  if (root_ && view->IsSame(root_)) Lay();
}

CefSize MiniWindow::GetPreferredSize(CefRefPtr<CefView>) {
  return CefSize(900, 640);
}

void MiniWindow::OnWindowCreated(CefRefPtr<CefWindow> window) {
  window_ = window;
  window_->SetTitle("Birch");
  std::string png;
  if (core::ReadFileUtf8Path(core::JoinPath(platform::ExecutableDir(), "birch.png"), &png) &&
      !png.empty()) {
    CefRefPtr<CefImage> image = CefImage::CreateImage();
    if (image->AddPNG(1.0f, png.data(), png.size())) {
      window_->SetWindowIcon(image);
      window_->SetWindowAppIcon(image);
    }
  }
  window_->SetToFillLayout();
  root_ = CefPanel::CreatePanel(this);
  root_->AddChildView(strip_->view());
  root_->AddChildView(page_->page->view());
  window_->AddChildView(root_);
  window_->SetAccelerator(kExpandAccelerator, 'O', false, true, false, true);
  window_->Show();
  Lay();
  page_->page->Focus();
}

void MiniWindow::OnWindowDestroyed(CefRefPtr<CefWindow>) {
  destroyed_ = true;
  page_.reset();
  strip_.reset();
  root_ = nullptr;
  window_ = nullptr;
  CefRefPtr<MiniWindow> self(this);
  CefPostTask(TID_UI, new FnTask([self] { self->host_->MiniDestroyed(self.get()); }));
}

bool MiniWindow::CanClose(CefRefPtr<CefWindow>) {
  closing_ = true;
  bool ready = true;
  if (page_) ready = page_->page->TryCloseForWindow() && ready;
  if (strip_) ready = strip_->TryCloseForWindow() && ready;
  return ready;
}

CefRect MiniWindow::GetInitialBounds(CefRefPtr<CefWindow>) {
  // Stagger so several mini windows do not stack exactly.
  const int offset = (index_ % 6) * 24;
  return CefRect(160 + offset, 120 + offset, 900, 640);
}

cef_show_state_t MiniWindow::GetInitialShowState(CefRefPtr<CefWindow>) {
  if (platform::IsTestRun() && !platform::EnvOn("BIRCH_SHOW")) {
    return CEF_SHOW_STATE_MINIMIZED;  // never take focus on someone's desktop
  }
  return CEF_SHOW_STATE_NORMAL;
}

cef_runtime_style_t MiniWindow::GetWindowRuntimeStyle() {
  return CEF_RUNTIME_STYLE_ALLOY;
}

bool MiniWindow::OnAccelerator(CefRefPtr<CefWindow>, int command_id) {
  if (command_id != kExpandAccelerator) return false;
  Expand();
  return true;
}

}  // namespace birch::ui
