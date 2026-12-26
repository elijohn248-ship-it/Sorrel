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

void MainWindow::ConfirmTabs(const std::vector<std::string>& ids, std::function<void()> then,
                             std::function<void()> otherwise) {
  if (destroyed_ || closing_window_) return;
  CefRefPtr<MainWindow> self(this);
  engine::Page* page = nullptr;
  std::vector<std::string> rest = ids;
  // A preview over one of the tabs closes with it, so it is asked too.
  if (peek_open() && std::find(ids.begin(), ids.end(), peek_source_) != ids.end()) {
    page = peek_->page();
    page->ConfirmLeave([self, page, rest, then, otherwise](bool ok) {
      if (self->closing()) return;
      if (!ok) {
        if (otherwise) otherwise();
        return;
      }
      if (self->peek_open() && self->peek_->page() == page) self->ClosePeek();
      self->ConfirmTabs(rest, then, otherwise);
    });
    return;
  }
  while (!page && !rest.empty()) {
    const std::string id = rest.front();
    rest.erase(rest.begin());
    page = PageFor(id);
    if (page) break;
    if (MainWindow* there = ctx_.host->OtherWindowWithPage(this, id)) {
      // The page is in another window: that one asks (and comes forward if
      // there is a question), as the Mac passes the close to it.
      CefRefPtr<MainWindow> other(there);
      other->raise_for_ask_ = id;
      other->ConfirmTabs(
          {id},
          [self, other, rest, then, otherwise] {
            other->raise_for_ask_.clear();
            self->ConfirmTabs(rest, then, otherwise);
          },
          [other, otherwise] {
            other->raise_for_ask_.clear();
            if (otherwise) otherwise();
          });
      return;
    }
  }
  if (!page) {
    then();
    return;
  }
  page->ConfirmLeave([self, rest, then, otherwise](bool ok) {
    if (ok) self->ConfirmTabs(rest, then, otherwise);
    else if (otherwise) otherwise();
  });
}

void MainWindow::ClearToday() {
  if (closing()) return;
  const std::optional<std::string> sel = selected_id();
  std::vector<std::string> items, last;
  bool today = false;
  for (const core::SidebarRow& row :
       ctx_.store->SidebarRows(ctx_.store->CurrentSpace(ctx_.session).id)) {
    if (row.kind == core::SidebarRow::Kind::kSeparator) today = true;
    if (!today || (row.kind != core::SidebarRow::Kind::kToday &&
                   row.kind != core::SidebarRow::Kind::kSplit)) {
      continue;
    }
    const std::string id = row.kind == core::SidebarRow::Kind::kSplit ? row.item_id : row.target_id;
    if (id.empty()) continue;
    // The one on screen goes last, so that none of the others is loaded in
    // its place only to be closed next.
    const std::vector<std::string> panes = ctx_.store->PanesOf(id);
    const bool shown = sel && std::find(panes.begin(), panes.end(), *sel) != panes.end();
    (shown ? last : items).push_back(id);
  }
  items.insert(items.end(), last.begin(), last.end());
  ClearNext(std::move(items));
}

void MainWindow::ClearNext(std::vector<std::string> items) {
  if (closing() || items.empty()) return;
  const std::vector<std::string> panes = ctx_.store->PanesOf(items.front());
  items.erase(items.begin());
  CefRefPtr<MainWindow> self(this);
  ConfirmTabs(
      panes,
      [self, panes, items] {
        for (const std::string& id : panes) self->CloseTabNow(id);
        self->ClearNext(items);
      },
      [self, items] { self->ClearNext(items); });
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
