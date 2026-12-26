// MainWindow's side of Find on page (ui/find/find_bar.*): which page the bar
// searches (the selected tab = the focused pane), how it follows focus between
// the panes of a split, and what closes it (another tab, a split coming apart
// or forming, the page leaving). The commands themselves (find.show,
// find.next, find.previous) are in MainWindow::RunCommand.
//
// Rules this file keeps:
//  * The bar searches only the selected tab's page; a preview is never searched.
//  * Selecting another pane of the same split moves the bar and searches again;
//    selecting any other tab, or the split changing, closes it.
//  * Esc is held (one accelerator, shared with Peek) only while the bar is open.
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

engine::Page* MainWindow::FindPage() {
  if (destroyed_ || closing_window_) return nullptr;
  const std::optional<std::string> sel = selected_id();
  return sel ? PageFor(*sel) : nullptr;
}

bool MainWindow::FindHasPage(engine::Page* page) {
  for (const auto& kv : pages_) {
    if (kv.second.page.get() == page) return true;
  }
  return false;
}

void MainWindow::FindLook(std::vector<std::string>* colors, std::string* background) {
  *colors = SpaceColors();
  *background = ThemeSurround();
}

void MainWindow::FindOpenChanged(bool open) {
  if (open) find_split_ = selected_split();
  SyncEscape();
}

void MainWindow::SyncEscape() { SetPeekEscape(peek_open() || find_open() || site_panel_open_ || !fullscreen_tab_.empty()); }

void MainWindow::FindSelectionChanging(const std::string& next) {
  if (!find_open()) return;
  const std::optional<std::string> current = selected_id();
  if (current && *current == next) return;
  const core::Item* a = current ? ctx_.store->SplitOf(*current) : nullptr;
  const core::Item* b = ctx_.store->SplitOf(next);
  if (a && b && a->id == b->id) return;  // another pane of the same split
  find_->Close(false);
}

// A page about to leave the window (closed, asleep, retired): if the bar is
// searching it, the bar goes first, while the page can still be told.
void MainWindow::FindTabLeaving(const std::string& item_id) {
  if (!find_open()) return;
  engine::Page* page = PageFor(item_id);
  if (page && page == find_->target()) find_->Close(false);
}

void MainWindow::FindCheckContext() {
  if (find_open() && selected_split() != find_split_) find_->Close(false);
}

}  // namespace birch::ui
