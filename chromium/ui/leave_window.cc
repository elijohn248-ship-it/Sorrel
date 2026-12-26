// MainWindow: asking before anything is lost. Tabs and the window close in
// two steps: first every page is asked whether it may go (engine::Page::
// ConfirmLeave, which runs the page's own "unsaved changes" check) while
// everything is still in place, then they close without another question.
// Cancel at any point leaves the window exactly as it was.
#include <algorithm>
#include <memory>
#include <utility>

#include "core/codec.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

void MainWindow::ConfirmTabs(const std::vector<std::string>& ids, std::function<void()> then) {
  if (destroyed_ || closing_window_) return;
  CefRefPtr<MainWindow> self(this);
  engine::Page* page = nullptr;
  std::vector<std::string> rest = ids;
  // A preview over one of the tabs closes with it, so it is asked too.
  if (peek_open() && std::find(ids.begin(), ids.end(), peek_source_) != ids.end()) {
    page = peek_->page();
    page->ConfirmLeave([self, page, rest, then](bool ok) {
      if (!ok || self->destroyed_ || self->closing_window_) return;
      if (self->peek_open() && self->peek_->page() == page) self->ClosePeek();
      self->ConfirmTabs(rest, then);
    });
    return;
  }
  while (!page && !rest.empty()) {
    page = PageFor(rest.front());
    rest.erase(rest.begin());
  }
  if (!page) {
    then();
    return;
  }
  page->ConfirmLeave([self, rest, then](bool ok) {
    if (ok) self->ConfirmTabs(rest, then);
  });
}

void MainWindow::SleepPageIfSaved(const std::string& id) {
  engine::Page* page = PageFor(id);
  if (!page) return;
  page->ConfirmLeave(
      [self = CefRefPtr<MainWindow>(this), id, page](bool ok) {
        // The answer can come on a later turn: the tab may be in use by then.
        if (!ok || self->destroyed_ || self->closing_window_ || self->PageFor(id) != page ||
            self->VisibleTabs().count(id)) {
          return;
        }
        self->SleepPage(id);
        self->ScheduleSidebarRebuild();
      },
      /*quiet=*/true);
}

// ---- the whole window ---------------------------------------------------------------------

void MainWindow::ConfirmClose(std::function<void(bool ok)> done, bool ask_downloads) {
  if (destroyed_ || closing_window_ || close_ok_) {
    done(true);
    return;
  }
  close_waiters_.push_back(std::move(done));
  if (confirming_close_) return;  // the same question answers both
  confirming_close_ = true;
  close_ask_downloads_ = ask_downloads;
  close_asked_.clear();
  StepClose();
}

void MainWindow::StepClose() {
  if (!confirming_close_) return;
  CefRefPtr<MainWindow> self(this);
  const auto next = [self](bool ok) {
    if (!self->confirming_close_) return;
    if (ok) self->StepClose();
    else self->FinishConfirmClose(false);
  };
  if (std::exchange(close_ask_downloads_, false)) {
    if (const int running = ctx_.host->DownloadsLostByClosing(this); running > 0) {
      core::asks::Request request;
      request.kind = core::asks::Kind::kClose;
      request.what = ctx_.is_private ? "private" : "";
      request.count = running;
      platform::Log("window: closing would end running downloads; asking");
      if (AskInWindow(request, next)) return;
    }
  }
  // The page in front first, then the others.
  std::vector<engine::Page*> pages;
  if (peek_open()) pages.push_back(peek_->page());
  if (const std::optional<std::string> sel = selected_id(); sel && PageFor(*sel)) {
    pages.push_back(PageFor(*sel));
  }
  for (const auto& [id, live] : pages_) pages.push_back(live.page.get());
  for (engine::Page* page : pages) {
    if (!close_asked_.insert(page).second) continue;
    page->ConfirmLeave(next);
    return;
  }
  FinishConfirmClose(true);
}

void MainWindow::FinishConfirmClose(bool ok) {
  if (!confirming_close_) return;
  confirming_close_ = false;
  close_asked_.clear();
  if (!ok) platform::Log("window: close cancelled");
  for (const auto& done : std::exchange(close_waiters_, {})) done(ok);
}

void MainWindow::CloseNow() {
  close_ok_ = true;
  Close();
}

}  // namespace birch::ui
