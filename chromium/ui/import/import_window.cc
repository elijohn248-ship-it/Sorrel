// MainWindow's side of Import from Another Browser (ui/import/import_card.*):
// the card's colours and where an import goes (the window's own store; the
// merge rules are core::Store::ImportMerge). The command (`import.browser`)
// is in MainWindow::RunCommand; the sidebar menu sends the `import.open`
// sidebar action. Private windows have no card.
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

void MainWindow::ImportLook(std::vector<std::string>* colors, std::string* background) {
  *colors = SpaceColors();
  *background = ThemeSurround();
}

core::importer::Counts MainWindow::ImportApply(const core::importer::Plan& plan) {
  if (ctx_.is_private || destroyed_ || closing_window_) return {};
  const core::importer::Counts counts = ctx_.store->ImportMerge(plan);
  if (counts.Total() > 0) {
    // New spaces, pins and favorites: save soon and redraw the sidebar.
    SynchronizeSidebar();
    ctx_.host->StoreChanged(this);
    Refresh();
  }
  return counts;
}

}  // namespace birch::ui
