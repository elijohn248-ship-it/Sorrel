// MainWindow: a page's own fullscreen (a video's button, the Fullscreen API).
// The page takes the whole window (no sidebar, no border, no rounded corners;
// spec/visual, the Mac's ContentCard at radius 0) and the window the whole
// screen. Esc, another tab, or the window leaving fullscreen brings all back.
#include <functional>
#include <utility>

#include "include/cef_task.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {
namespace {
class FocusTask : public CefTask {
 public:
  explicit FocusTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FocusTask);
};
}  // namespace

void MainWindow::PageFullscreen(const std::string& tab_id, bool on) {
  if (destroyed_ || closing_window_ || !window_) return;
  if (!on) {
    if (fullscreen_tab_ == tab_id) LeaveFullscreen();
    return;
  }
  if (fullscreen_tab_ == tab_id) return;
  engine::Page* page = PageFor(tab_id);
  if (!page) return;
  if (selected_id() != tab_id || peek_open()) {
    page->ExitFullscreen();  // only the page in front may take the screen
    return;
  }
  LeaveFullscreen();
  CloseCommandBar(false);
  CloseSitePanel();
  if (find_open()) find_->Close(false);
  if (settings_open()) settings_->Close(false);
  if (import_ && import_->is_open()) import_->Close(false);
  fullscreen_tab_ = tab_id;
  fullscreen_before_ = window_->IsFullscreen();
  ApplyFullscreen();
  if (!fullscreen_before_) {
    fullscreen_changing_ = true;
    window_->SetFullscreen(true);
    fullscreen_changing_ = false;
  }
  page->Focus();
}

void MainWindow::LeaveFullscreen() {
  if (fullscreen_tab_.empty()) return;
  const std::string tab = std::exchange(fullscreen_tab_, std::string());
  if (destroyed_ || closing_window_ || !window_) return;
  if (engine::Page* page = PageFor(tab)) page->ExitFullscreen();
  // A window that was fullscreen before the page asked stays so.
  if (!fullscreen_before_ && window_->IsFullscreen()) {
    fullscreen_changing_ = true;
    window_->SetFullscreen(false);
    fullscreen_changing_ = false;
  }
  ApplyFullscreen();
  // The change of size takes the keyboard from the page's native view while
  // Views still counts it as focused, so asking for focus alone does nothing:
  // it goes by way of the sidebar, as after a copy (CopyClipboardReady).
  CefPostDelayedTask(TID_UI, new FocusTask([self = CefRefPtr<MainWindow>(this), tab] {
    engine::Page* page = self->PageFor(tab);
    if (!page || self->destroyed_ || self->closing_window_ || self->selected_id() != tab ||
        !self->fullscreen_tab_.empty() || !self->ask_id_.empty() || self->peek_open() ||
        self->find_open() || self->settings_open() || self->command_bar_mode() != "hidden" ||
        !self->window_->IsActive()) {
      return;
    }
    self->sidebar_->page()->Focus();
    self->NoteFocusRequest(tab);
    page->Focus();
  }), 150);
}

void MainWindow::ApplyFullscreen() {
  const bool filling = !fullscreen_tab_.empty();
  for (const CefRefPtr<CefView>& strip : strips_) strip->SetVisible(!filling);
  SyncEscape();
  LayoutSidebar();
  PlacePrivateStrip();
  window_->Layout();
  LayoutPanes();
  UpdateDownloadsFx();
  Refresh();
}

void MainWindow::OnWindowFullscreenTransition(CefRefPtr<CefWindow>, bool is_completed) {
  // The person or the desktop took the window out of fullscreen.
  if (is_completed && !fullscreen_changing_ && !fullscreen_tab_.empty() && window_ &&
      !window_->IsFullscreen()) {
    LeaveFullscreen();
  }
}

}  // namespace birch::ui
