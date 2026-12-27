#include "ui/main_window.h"
#include "include/cef_task.h"
#include "core/codec.h"
#include "core/archive_history.h"
#include "platform/platform.h"
#include <algorithm>
#include <functional>

namespace birch::ui {
namespace {
class MaintenanceTask : public CefTask {
 public:
  explicit MaintenanceTask(std::function<void()> fn):fn_(std::move(fn)) {}
  void Execute() override { fn_(); }
 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(MaintenanceTask);
};
bool Contains(const core::Item& item,const std::string& id) {
  if(item.id==id) return true;
  for(const auto& child:item.children) if(Contains(child,id)) return true;
  return false;
}
void Leaves(const core::Item& item,std::set<std::string>& ids) {
  if(item.IsTab()) ids.insert(item.id);
  else for(const auto& child:item.children) Leaves(child,ids);
}
}
std::set<std::string> MainWindow::VisibleTabs() const {
  std::set<std::string> ids;
  auto selected=selected_id();
  if(!selected) return ids;
  ids.insert(*selected);
  const auto& space=ctx_.store->CurrentSpace(ctx_.session);
  std::function<void(const std::vector<core::Item>&)> visit=[&](const auto& items) {
    for(const auto& item:items) {
      if(item.IsSplit() && Contains(item,*selected)) Leaves(item,ids);
      else visit(item.children);
    }
  };
  visit(space.pinned);visit(space.today);
  return ids;
}
size_t MainWindow::SleepTabs(core::SleepTrigger trigger, const std::string& space_id) {
  if (destroyed_ || closing_window_) return 0;
  auto protected_ids=ctx_.host->ProtectedTabs(false);
  std::vector<std::string> sleep;
  for(const auto& kv:pages_) {
    const auto* item=ctx_.store->FindItem(kv.first);
    if(!item) continue;
    if (!space_id.empty()) {
      const auto* owner = ctx_.store->SpaceOf(kv.first);
      if (!owner || owner->id != space_id) continue;
    }
    core::SleepPageState state;
    state.has_page=true;state.on_screen=protected_ids.count(kv.first)>0;
    state.loading=kv.second.page->IsLoading();
    state.playing_media=!kv.second.page->SafeToSleep();
    state.url=kv.second.page->committed_url();
    if(core::ShouldSleep(state,item->last_active,core::NowSeconds(),
                         ctx_.settings->sleepTabsAfterMinutes,trigger)) sleep.push_back(kv.first);
  }
  for(const auto& id:sleep) SleepPageIfSaved(id);
  Refresh();
  return sleep.size();
}
void MainWindow::FreeUpMemoryDone(size_t slept) {
  if(destroyed_ || closing_window_) return;
  if(settings_) settings_->Freed(core::FreeUpMemoryText(slept));
  if(settings_open()) return;  // the Settings window shows the result line itself
  RevealSidebarForLibrary();
  Toast(core::FreeUpMemoryText(slept));
}
size_t MainWindow::RelieveMemoryPressure(core::SleepTrigger trigger) {
  if(destroyed_ || closing_window_) return 0;
  return SleepTabs(trigger);
}
void MainWindow::MaintainTabs(bool manual_archive,bool manual_sleep,bool include_sleep) {
  if(destroyed_ || closing_window_) return;
  if(manual_sleep) {ctx_.host->FreeUpMemory(this);return;}
  if(include_sleep && !manual_archive) SleepTabs(core::SleepTrigger::kMaintenance);
  if(ctx_.is_private) return;
  double hours=ctx_.settings->archiveAfterHours;
  if(manual_archive && hours<=0) hours=24;
  // The tabs that are due, worked out on a copy: one whose page has unsaved
  // changes stays.
  std::vector<std::string> due;
  core::Store(ctx_.store->state()).ArchiveStale(core::NowSeconds(), hours, ctx_.host->ProtectedTabs(), &due, nullptr);
  if (due.empty()) return;
  ctx_.host->FindUnsavedTabs(due, [self = CefRefPtr<MainWindow>(this), hours](std::set<std::string> unsaved) {
    if (!self->destroyed_ && !self->closing_window_) self->ArchiveDueTabs(hours, unsaved);
  });
}
void MainWindow::ArchiveDueTabs(double hours, const std::set<std::string>& unsaved) {
  std::set<std::string> keep = ctx_.host->ProtectedTabs();
  keep.insert(unsaved.begin(), unsaved.end());
  std::vector<std::string> removed;
  const auto persist = [](const std::vector<core::ArchivedTab>& records) {
    const auto path = core::JoinPath(platform::ProfileDir(), "archive.json");
    std::string text, error;
    std::vector<core::ArchivedTab> archive;
    if (core::FileExists(path) && (!core::ReadFileUtf8Path(path, &text) ||
        !core::DecodeArchive(text, &archive, &error))) return false;
    archive.insert(archive.begin(), records.begin(), records.end());
    if (archive.size() > 500) archive.resize(500);
    return core::WriteFileAtomic(path, core::EncodeArchive(archive));
  };
  ctx_.store->ArchiveStale(core::NowSeconds(), hours, keep, &removed, persist);
  for (const auto& id : removed) ctx_.host->EvictTab(id);
  if(!removed.empty()) {ctx_.host->StoreChanged(this);Refresh();}
}
void MainWindow::ScheduleMaintenance(int64_t delay_ms) {
  CefRefPtr<MainWindow> self(this);
  CefPostDelayedTask(TID_UI,new MaintenanceTask([self,delay_ms] {
    if(self->destroyed_ || self->closing_window_) return;
    self->MaintainTabs(false,false,delay_ms!=20000);
    self->ScheduleMaintenance(delay_ms==20000?280000:300000);
  }),delay_ms);
}
} // namespace birch::ui
