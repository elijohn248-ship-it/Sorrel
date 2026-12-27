#include "app/library_data.h"

#include <filesystem>
#include <memory>

#include "include/cef_task.h"

#include "app/clear_data.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "platform/platform.h"

namespace birch::app::library {

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

void Post(std::function<void()> fn, int64_t delay_ms) {
  CefPostDelayedTask(TID_UI, new FnTask(std::move(fn)), delay_ms);
}

struct State {
  std::string profile_dir;
  core::History history;
  core::DownloadList downloads;
  std::function<void(Change)> listener;
  bool history_save_pending = false;
  bool downloads_notify_pending = false;
  std::string last_action;
  int64_t clock = 0;
};

State& S() {
  static State state;
  return state;
}

int64_t Now() { return S().clock ? S().clock : core::NowSeconds(); }

constexpr int64_t kHistorySaveDelayMs = 3000;  // spec/saved-data.md
constexpr int64_t kProgressNotifyMs = 150;

void Notify(Change change) {
  if (S().listener) S().listener(change);
}

void SaveHistory() {
  if (S().profile_dir.empty()) return;
  if (!core::SaveHistoryFile(S().profile_dir, &S().history)) {
    platform::Log("library: history.json could not be saved");
  }
}

void SaveDownloads() {
  if (S().profile_dir.empty()) return;
  if (!core::SaveDownloadsFile(S().profile_dir, S().downloads)) {
    platform::Log("library: downloads.json could not be saved");
  }
}

void ScheduleHistorySave() {
  if (S().history_save_pending) return;
  S().history_save_pending = true;
  Post(
      [] {
        S().history_save_pending = false;
        SaveHistory();
      },
      kHistorySaveDelayMs);
}

void NotifyDownloadsSoon() {
  if (S().downloads_notify_pending) return;
  S().downloads_notify_pending = true;
  Post(
      [] {
        S().downloads_notify_pending = false;
        Notify(Change::kDownloads);
      },
      kProgressNotifyMs);
}

void OnDownload(const engine::DownloadEvent& e) {
  core::DownloadList& list = S().downloads;
  if (e.started) {
    list.Start(e.id, e.path, e.is_private, Now());
    NotifyDownloadsSoon();
    return;
  }
  if (e.running) {
    list.Progress(e.id, e.is_private, e.bytes, e.total);
    NotifyDownloadsSoon();
    return;
  }
  list.Finish(e.id, e.path, e.complete, e.bytes, e.is_private, Now());
  if (!e.is_private) SaveDownloads();  // private downloads never touch the disk
  Notify(Change::kDownloads);
}

bool RegularFileInDownloads(const core::DownloadRecord& r) {
  if (r.state != core::DownloadRecord::State::kDone) return false;
  if (!core::IsDirectlyIn(r.path, platform::DownloadsDir())) return false;
  std::error_code ec;
  const auto status = std::filesystem::symlink_status(std::filesystem::path(reinterpret_cast<const char8_t*>(r.path.c_str())), ec);
  return !ec && status.type() == std::filesystem::file_type::regular;
}

OpenResult Act(const std::string& id, bool show) {
  const core::DownloadRecord* r = S().downloads.Find(id);
  if (!r || !core::IsDirectlyIn(r->path, platform::DownloadsDir()) ||
      r->state != core::DownloadRecord::State::kDone) {
    return OpenResult::kRefused;
  }
  if (!RegularFileInDownloads(*r)) {
    return core::FileExists(r->path) ? OpenResult::kRefused : OpenResult::kMissing;
  }
  const bool risky = !show && core::IsRiskyToOpen(r->name);
  const bool show_it = show || risky;
  S().last_action = std::string(show_it ? "show:" : "open:") + r->name;
  bool ok = true;
  if (platform::IsTestRun()) {
    platform::Log("library: would " + std::string(show_it ? "show " : "open ") + r->name);
  } else {
    ok = show_it ? platform::ShowInFileManager(r->path) : platform::OpenWithDefaultApp(r->path);
  }
  if (!ok) return OpenResult::kRefused;
  return show_it ? OpenResult::kShownInFolder : OpenResult::kOpened;
}

}  // namespace

void Init(const std::string& profile_dir) {
  State& s = S();
  s.profile_dir = profile_dir;
  if (!core::LoadHistoryFile(profile_dir, &s.history)) {
    platform::Log("library: history.json unreadable; copied aside; starting empty");
  }
  if (!core::LoadDownloadsFile(profile_dir, &s.downloads)) {
    platform::Log("library: downloads.json unreadable; starting empty");
  }
  platform::Log("library: loaded history=" + std::to_string(s.history.Count()) +
                " downloads=" + std::to_string(s.downloads.ForSave().size()));
  engine::SetDownloadObserver(OnDownload);
  SetHistoryClearer([](int64_t since, const std::string& site_key) -> size_t {
    const size_t n = S().history.RemoveMatching(since, site_key);
    core::ForgetUnreadableHistory(S().profile_dir);
    if (n > 0) {
      SaveHistory();
      Notify(Change::kHistory);
    }
    return n;
  });
  SetDownloadsClearer([](int64_t since, const std::string& site_key) -> size_t {
    // The list holds no addresses, so a site can't pick downloads out of it
    // (as the Mac: Forget This Site leaves the downloads list alone).
    if (!site_key.empty()) return 0;
    const size_t n = S().downloads.ClearFinished(since);
    if (n > 0) {
      SaveDownloads();
      Notify(Change::kDownloads);
    }
    return n;
  });
}

void SetChangeListener(std::function<void(Change)> listener) {
  S().listener = std::move(listener);
}

void SaveNow() {
  SaveHistory();
  SaveDownloads();
}

void RecordVisit(const std::string& url, const std::string& title) {
  if (S().history.Record(url, title, Now())) ScheduleHistorySave();
}

const core::History& History() { return S().history; }

size_t PruneHistory(double days) {
  if (!(days > 0)) return 0;
  const int64_t limit = Now() - static_cast<int64_t>(days * 86400.0);
  const size_t n = S().history.RemoveOlderThan(limit);
  core::ForgetUnreadableHistory(S().profile_dir, limit);
  if (n > 0) {
    SaveHistory();
    Notify(Change::kHistory);
    platform::Log("library: removed " + std::to_string(n) + " pages older than the history limit");
  }
  return n;
}

bool ForgetHistoryUrl(const std::string& url) {
  if (!S().history.RemoveUrl(url)) return false;
  core::ForgetUnreadableHistory(S().profile_dir);
  SaveHistory();
  Notify(Change::kHistory);
  return true;
}

const core::DownloadList& Downloads() { return S().downloads; }

bool RemoveDownload(const std::string& id) {
  const core::DownloadRecord* r = S().downloads.Find(id);
  if (!r) return false;
  const bool running = r->state == core::DownloadRecord::State::kRunning;
  const bool is_private = r->is_private;
  const uint32_t engine_id = r->engine_id;
  S().downloads.Remove(id);
  if (running) engine::CancelDownload(engine_id);
  if (!is_private) SaveDownloads();
  Notify(Change::kDownloads);
  return true;
}

OpenResult OpenDownload(const std::string& id) { return Act(id, false); }
OpenResult ShowDownload(const std::string& id) { return Act(id, true); }

void PrivateWindowsClosed() {
  if (!S().downloads.HasPrivate()) return;
  S().downloads.PurgePrivate();
  Notify(Change::kDownloads);
}

bool ShowDownloadsFolder() {
  const std::string dir = platform::DownloadsDir();
  core::MakeDirectories(dir);
  S().last_action = "folder";
  if (platform::IsTestRun()) {
    platform::Log("library: would show the Downloads folder");
    return true;
  }
  // The file manager action shows a file in its folder (Linux opens the
  // parent, Windows selects what it can and opens the folder otherwise), so
  // it is given a name inside the folder: the same call as ShowDownload.
  return platform::ShowInFileManager(core::JoinPath(dir, "Downloads"));
}

std::string LastActionForTest() { return S().last_action; }
void SetClockForTest(int64_t now) { S().clock = platform::IsTestRun() ? now : 0; }

}  // namespace birch::app::library
