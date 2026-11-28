#include "ui/main_window.h"

#include "core/codec.h"
#include "core/json.h"
#include "include/cef_parser.h"
#include "platform/platform.h"

namespace birch::ui {
namespace {

std::string ArchivePath() {
  return core::JoinPath(platform::ProfileDir(), "archive.json");
}

bool CanRestoreUrl(const std::string& url) {
  CefURLParts parts;
  if (!CefParseURL(url, parts) || !parts.host.length) return false;
  const auto scheme = CefString(&parts.scheme).ToString();
  return scheme == "https" || scheme == "http";
}

}  // namespace

void MainWindow::ShowArchive(const std::string& message) {
  if (ctx_.is_private || closing_window_ || destroyed_) return;
  library_section_ = "archive";
  if (sidebar_mode_ == "hidden") {
    core::ui_channel::Message reveal;
    reveal.action = "sidebar.mode";
    reveal.text = "peeking";
    SidebarAction(reveal);
  }
  const auto path = ArchivePath();
  archive_snapshot_.clear();
  std::vector<core::ArchivedTab> entries;
  std::string error;
  const bool readable = !core::FileExists(path) ||
      (core::ReadFileUtf8Path(path, &archive_snapshot_) &&
       core::DecodeArchive(archive_snapshot_, &entries, &error));
  archive_generation_ = core::NewUuid();
  core::Json rows = core::Json::array();
  for (const auto& tab : entries) {
    const auto* space = ctx_.store->FindSpace(tab.space_id);
    rows.push_back({{"title", tab.title}, {"url", tab.url}, {"date", tab.date},
                    {"space", space ? space->name : "Removed space"},
                    {"canRestore", space && CanRestoreUrl(tab.url)}});
    if (rows.size() == 300) break;
  }
  core::Json payload = {{"rows", rows}, {"generation", archive_generation_},
                        {"message", readable ? message : "Could not read the archive."}};
  sidebar_->page()->Send("archive.list", payload.dump());
  sidebar_->page()->Focus();
}

void MainWindow::ChangeArchivedTab(const core::ui_channel::Message& request) {
  if (ctx_.is_private || closing_window_ || destroyed_ || archive_generation_.empty() ||
      request.id != archive_generation_ || request.index >= 300) return;
  const auto path = ArchivePath();
  std::string current, error;
  std::vector<core::ArchivedTab> entries;
  if (!core::ReadFileUtf8Path(path, &current) || current != archive_snapshot_ ||
      !core::DecodeArchive(current, &entries, &error) || request.index >= entries.size()) {
    ShowArchive("The archive changed. Choose a tab again.");
    return;
  }
  const auto& entry = entries[request.index];
  const bool restore = request.action == "archive.restore";
  std::string restored_id;
  if (restore) {
    if (!CanRestoreUrl(entry.url) || !ctx_.store->FindSpace(entry.space_id)) {
      ShowArchive("This tab cannot be restored to its original space.");
      return;
    }
    restored_id = ctx_.store->AddTab(entry.space_id, entry.url, entry.title);
    SelectTab(restored_id);
    // Keep the archive copy until the reopened tab is durable.
    if (!ctx_.host->SaveNow()) {
      ShowArchive("Tab opened. Its archive copy was kept because saving failed.");
      return;
    }
  }
  entries.erase(entries.begin() + request.index);
  if (!core::WriteFileAtomic(path, core::EncodeArchive(entries))) {
    ShowArchive(restore ? "Tab opened. Its archive copy could not be removed." :
                          "Could not remove this entry.");
    return;
  }
  if (restore) {
    archive_generation_.clear();
    archive_snapshot_.clear();
    sidebar_->page()->Send("archive.restored", "{}");
    if (auto* page = PageFor(restored_id)) page->Focus();
  } else {
    ShowArchive("");
  }
}

}  // namespace birch::ui
