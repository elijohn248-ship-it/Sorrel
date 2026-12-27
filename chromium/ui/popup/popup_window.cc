#include "ui/popup/popup_window.h"

#include <algorithm>
#include <memory>
#include <utility>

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
constexpr int kStripHeight = 44;
constexpr int kFullscreenEscape = 3;  // Esc, only while the page fills the screen
constexpr int kFindBase = 10;  // FindBar::kAcceleratorCount ids
int Clamp(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }
}  // namespace

// The page's reports: the strip follows its address, title and loading.
class PopupWindow::PageWatcher : public engine::PageObserver {
 public:
  explicit PageWatcher(PopupWindow* window) : window_(window) {}
  void OnPageAddress(const std::string& url, bool) override {
    window_->PushState();
    if (window_->find_) window_->find_->PageAddress(window_->page(), url);
  }
  void OnPageTitle(const std::string&) override { window_->PushState(); }
  void OnPageLoading(bool, bool, bool) override { window_->PushState(); }
  void OnPageLoadFinished(const std::string& url, const std::string& title) override {
    // History: never for a private pop-up.
    if (window_->page_ && !window_->page_->page->is_private()) {
      window_->host_->PopupLoaded(url, title);
    }
  }
  void OnPageCrashed() override {
    window_->PageFullscreen(false);
    window_->PushState();
  }
  void OnPageFullscreen(bool on) override { window_->PageFullscreen(on); }
  // window.close() (or the engine closing the page): the window goes too.
  void OnPageClosed() override {
    window_->closing_ = true;
    window_->RetryClose();
  }
  // A link opened in a new tab from a pop-up loads in the pop-up.
  void OnPageWantsNewTab(const std::string& url, bool) override {
    if (window_->page_ && !window_->closing_) window_->page_->page->Load(url);
  }

 private:
  PopupWindow* window_;
};

PopupWindow::PopupWindow(PopupHost* host, std::unique_ptr<engine::Page> page,
                         std::vector<std::string> colors, int width, int height,
                         int index)
    : host_(host), colors_(std::move(colors)),
      width_(width > 0 ? Clamp(width, 320, 1100) : 500),
      height_(height > 0 ? Clamp(height, 300, 900) : 600), index_(index) {
  strip_ = engine::UiPage::Create("peek", this, 0, false);
  page_ = std::make_unique<Slot>();
  page_->watcher = std::make_unique<PageWatcher>(this);
  page_->page = std::move(page);
  page_->page->SetObserver(page_->watcher.get());
}

PopupWindow::~PopupWindow() = default;

void PopupWindow::Open() { CefWindow::CreateTopLevelWindow(this); }

void PopupWindow::Close() {
  if (window_ && !window_->IsClosed()) window_->Close();
}

void PopupWindow::PushState() {
  if (!page_ || !strip_) return;
  uc::PeekState state;
  state.mode = "popup";
  const std::string& shown = page_->page->display_url();
  const core::AddressBox box = core::AddressBoxFor(shown);
  state.host = box.text.value_or(std::string());
  state.title = page_->page->title();
  state.secure = !box.not_secure_lock;
  state.loading = page_->page->IsLoading();
  state.is_private = page_->page->is_private();
  state.colors = colors_;
  if (strip_->ready()) strip_->Send("peek.show", uc::PeekStateJson(state));
}

void PopupWindow::OnUiMessage(const uc::Message& m) {
  if (m.kind == uc::Kind::kUiReady) PushState();
  // The strip has no buttons; nothing else is acted on.
}

void PopupWindow::RetryClose() {
  if (closing_ && window_ && !destroyed_) window_->Close();
}

void PopupWindow::Lay() {
  if (!root_ || !page_) return;
  const CefSize size = root_->GetSize();
  if (size.width <= 0 || size.height <= 0) return;
  const int top = fullscreen_ ? 0 : kStripHeight;
  strip_->view()->SetVisible(!fullscreen_);
  strip_->view()->SetBounds(CefRect(0, 0, size.width, kStripHeight));
  if (CefRefPtr<CefView> view = page_->page->view()) {
    view->SetBounds(CefRect(0, top, size.width, std::max(1, size.height - top)));
  }
  if (find_) find_->Place();
}

void PopupWindow::FindLook(std::vector<std::string>* colors, std::string* background) {
  *colors = colors_;
  background->clear();
}

void PopupWindow::FindOpenChanged(bool open) { FindBar::SetEscape(window_, kFindBase, open); }

bool PopupWindow::OnAccelerator(CefRefPtr<CefWindow>, int command_id) {
  if (command_id == kFullscreenEscape) {
    PageFullscreen(false);
    return true;
  }
  if (command_id < kFindBase || command_id >= kFindBase + FindBar::kAcceleratorCount) return false;
  return find_ && !closing_ && find_->HandleAccelerator(command_id, kFindBase);
}

void PopupWindow::OnLayoutChanged(CefRefPtr<CefView> view, const CefRect&) {
  if (root_ && view->IsSame(root_)) Lay();
}

CefSize PopupWindow::GetPreferredSize(CefRefPtr<CefView>) {
  return CefSize(width_, height_ + kStripHeight);
}

void PopupWindow::OnWindowCreated(CefRefPtr<CefWindow> window) {
  window_ = window;
  window_->SetTitle(page_->page->is_private() ? "Aureo Private" : "Aureo");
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
  find_ = std::make_unique<FindBar>(this, page_->page->is_private());
  find_->Attach(window_);
  FindBar::RegisterAccelerators(window_, kFindBase);
  window_->Show();
  Lay();
  page_->page->Focus();
}

void PopupWindow::PageFullscreen(bool on) {
  if (!window_ || closing_ || destroyed_ || on == fullscreen_) return;
  if (on && find_) find_->Close(false);
  fullscreen_ = on;
  if (on) {
    fullscreen_before_ = window_->IsFullscreen();
    window_->SetAccelerator(kFullscreenEscape, 0x1B, false, false, false, true);
  } else {
    window_->RemoveAccelerator(kFullscreenEscape);
    if (page_) page_->page->ExitFullscreen();
  }
  if (!fullscreen_before_) {
    fullscreen_changing_ = true;
    window_->SetFullscreen(on);
    fullscreen_changing_ = false;
  }
  Lay();
}

void PopupWindow::OnWindowFullscreenTransition(CefRefPtr<CefWindow>, bool is_completed) {
  if (is_completed && !fullscreen_changing_ && fullscreen_ && window_ && !window_->IsFullscreen()) {
    PageFullscreen(false);
  }
}

void PopupWindow::OnWindowDestroyed(CefRefPtr<CefWindow>) {
  destroyed_ = true;
  find_.reset();
  page_.reset();
  strip_.reset();
  root_ = nullptr;
  window_ = nullptr;
  CefRefPtr<PopupWindow> self(this);
  CefPostTask(TID_UI, new FnTask([self] { self->host_->PopupDestroyed(self.get()); }));
}

void PopupWindow::ConfirmClose(std::function<void(bool ok)> done) {
  if (!page_ || closing_ || close_ok_ || destroyed_) {
    done(true);
    return;
  }
  page_->page->ConfirmLeave(std::move(done));
}

void PopupWindow::CloseNow() {
  close_ok_ = true;
  Close();
}

bool PopupWindow::CanClose(CefRefPtr<CefWindow>) {
  if (!closing_ && !close_ok_) {
    auto now = std::make_shared<bool>(true);
    ConfirmClose([self = CefRefPtr<PopupWindow>(this), now](bool ok) {
      if (!ok) return;
      self->close_ok_ = true;
      if (!*now && self->window_) self->window_->Close();
    });
    *now = false;
    if (!close_ok_) return false;
  }
  closing_ = true;
  bool ready = true;
  if (page_) ready = page_->page->TryCloseForWindow() && ready;
  if (strip_) ready = strip_->TryCloseForWindow() && ready;
  if (find_) {
    find_->BeginWindowClose();
    ready = find_->closed() && ready;
  }
  return ready;
}

CefRect PopupWindow::GetInitialBounds(CefRefPtr<CefWindow>) {
  const int offset = (index_ % 6) * 24;
  return CefRect(220 + offset, 140 + offset, width_, height_ + kStripHeight);
}

cef_show_state_t PopupWindow::GetInitialShowState(CefRefPtr<CefWindow>) {
  if (platform::IsTestRun() && !platform::EnvOn("BIRCH_SHOW")) {
    return CEF_SHOW_STATE_MINIMIZED;  // never take focus on someone's desktop
  }
  return CEF_SHOW_STATE_NORMAL;
}

cef_runtime_style_t PopupWindow::GetWindowRuntimeStyle() {
  return CEF_RUNTIME_STYLE_ALLOY;
}

}  // namespace birch::ui
