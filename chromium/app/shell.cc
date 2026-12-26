#include "app/shell.h"
#include "app/clear_data.h"
#include "app/library_data.h"
#include "app/site_controls.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>

#include "include/cef_app.h"
#include "include/cef_task.h"

#include "core/codec.h"
#include "core/peek.h"
#include "core/retired_logins.h"
#include "core/settings_edit.h"
#include "engine/clear_data.h"
#include "core/state_file.h"
#include "engine/engine.h"
#include "engine/extensions/bundled.h"
#include "engine/media/media.h"
#include "engine/site_tweaks.h"
#include "platform/platform.h"
#ifdef BIRCH_TEST_HOOKS
#include "tests/hooks/hooks.h"
#endif

namespace birch::app {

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

constexpr int64_t kSaveDelayMs = 800;  // as the Mac's Store debouncer

}  // namespace

Shell& Shell::Get() {
  static Shell shell;
  return shell;
}

void Shell::Load(const std::string& profile_dir) {
  profile_dir_ = profile_dir;
  core::MakeDirectories(profile_dir_);
  core::SettingsLoad s = core::LoadSettings(profile_dir_);
  settings_ = s.loaded;
  site_controls::Init(&settings_, profile_dir_);
  library::Init(profile_dir_);
  favicons_ = std::make_unique<core::FaviconStore>(core::JoinPath(profile_dir_, "favicons"));
  zoom_ = std::make_unique<core::ZoomStore>(core::JoinPath(profile_dir_, "zoom.json"));
  zoom_->Load();
  engine::SetZoomStore(zoom_.get());
  site_origins_ = std::make_unique<core::SiteOrigins>(core::JoinPath(profile_dir_, "site-origins.json"));
  site_origins_->Load();
  engine::SetSiteOrigins(site_origins_.get());
  SetLoginProfiles([this] {
    std::vector<std::string> ids;
    for (const auto& space : store_->state().spaces) {
      if (space.profile_id) ids.push_back(*space.profile_id);
    }
    return ids;
  });
  SetIconClearer([this](int64_t since, const std::string& site_key) -> size_t {
    // Forget This Site also forgets the site's own zoom (the Mac's ZoomStore.forget).
    if (!site_key.empty() && zoom_ && zoom_->Forget(site_key) > 0) {
      for (ui::MainWindow* w : windows()) w->SettingsChanged();
    }
    const size_t n = favicons_ ? favicons_->Forget(since, site_key) : 0;
    if (n > 0) IconsChanged();
    return n;
  });
  platform::Log("profile: settings decoded=" +
                std::string(s.decoded ? "yes" : "no") +
                " rewritten=" + (s.file_rewritten ? "yes" : "no"));
  engine::NavigationPolicy policy;
  policy.https_first = settings_.httpsFirst;
  policy.strip_tracking_parameters = settings_.stripTrackingParameters;
  engine::SetNavigationPolicy(policy);
  core::LaunchState launch = core::LoadStateOnLaunch(profile_dir_);
  platform::Log("profile: state used_file=" +
                std::string(launch.used_file ? "yes" : "no") +
                " backup=" + (launch.backup_path.empty() ? "no" : "yes") +
                " spaces=" + std::to_string(launch.state.spaces.size()));
  library::PruneHistory(settings_.removeHistoryAfterDays);
  store_ = std::make_unique<core::Store>(launch.state);
  if (!launch.used_file) {
    core::SaveState(profile_dir_, store_->state());
  }
}

void Shell::OnEngineReady() {
  updater_=std::make_unique<ui::UpdateHost>([this] {
    for(const auto& window:windows_) window->RefreshUpdate();
  });
  engine::SetBrowserClosedListener([this] { MaybeQuit(); });
  library::SetChangeListener([this](library::Change change) {
    std::vector<CefRefPtr<ui::MainWindow>> windows = windows_;
    for (const auto& window : windows) {
      if (window->destroyed()) continue;
      if (change == library::Change::kDownloads) window->RefreshDownloads();
      else window->RefreshHistory();
    }
  });
  // Settings ▸ Websites: the default zoom and minimum font size, before the
  // first page.
  engine::SetPageDisplay({settings_.defaultPageZoom, static_cast<int>(settings_.minimumFontSize)});
  platform::RegisterUrlHandler();
  engine::extensions::SetCookieNoticeBlocking(settings_.blockCookieNotices,
                                              /*startup=*/true);
  ApplySiteTweaks();
  site_controls::SetChangeListener([this] { NotifySettingsChanged(); });
  site_controls::Exchange(/*delay_ms=*/4000);  // uBlock Origin Lite starts first
  // The engine is up, so this is the only Aureo on the profile, and no Space
  // has opened its storage yet.
  std::set<std::string> logins_in_use;
  for (const auto& space : store_->state().spaces) {
    if (space.profile_id) logins_in_use.insert(*space.profile_id);
  }
  core::DeleteRetiredLogins(profile_dir_, logins_in_use);
  std::vector<core::WindowSession> sessions = store_->RestoreWindows();
  // The window that had the focus opens last, so it is in front with the
  // focus again (Wayland gives a program no other way); then the list goes
  // back to the saved order.
  const size_t focused = std::min(store_->FocusedRestoredWindow(), sessions.size() - 1);
  std::rotate(sessions.begin() + static_cast<std::ptrdiff_t>(focused),
              sessions.begin() + static_cast<std::ptrdiff_t>(focused) + 1, sessions.end());
  for (const auto& session : sessions) {
    ui::WindowContext ctx;
    ctx.store = store_.get(); ctx.session = session;
    ctx.profile = engine::Profile::Normal(); ctx.settings = &settings_; ctx.host = this;
    CefRefPtr<ui::MainWindow> w = new ui::MainWindow(ctx);
    windows_.push_back(w); w->Open();
  }
  std::rotate(windows_.begin() + static_cast<std::ptrdiff_t>(focused), windows_.end() - 1, windows_.end());
  // Links other apps hand Aureo: this launch's address arguments, and those
  // of later launches (forwarded here by CEF).
  engine::SetLinkHandler([this](const std::vector<std::string>& links) { OpenLinks(links); });
  OpenLinks(engine::LaunchLinks());
  engine::SetPopupHandler([this](std::unique_ptr<engine::Page>& page, const engine::PopupInfo& info) {
    return OpenPopup(page, info);
  });
  if(platform::EnvOn("BIRCH_INTERACTIVE_TEST")) ScheduleUpdateCheck(30000);
  SchedulePrune(3600000);
#if defined(__linux__)
  // Linux memory pressure: the kernel's pressure-stall file, read every 10 s
  // (core/memory_pressure.h). Test runs read only the file BIRCH_PRESSURE_FILE
  // names (every 1 s), never the real machine's, so they stay deterministic.
  pressure_path_ = platform::IsTestRun() ? platform::Env("BIRCH_PRESSURE_FILE")
                                         : std::string("/proc/pressure/memory");
  if (!pressure_path_.empty() && core::FileExists(pressure_path_)) {
    SchedulePressureCheck(platform::IsTestRun() ? 1000 : 10000);
  }
#endif
#ifdef BIRCH_TEST_HOOKS
  if (platform::IsTestRun()) {
    tests::StartTests();
  }
#endif
}

void Shell::OnRelaunch() {
  if (ui::MainWindow* w = main_window()) {
    w->Activate();
  } else {
    OpenNormal();  // only a private or mini window was left open
  }
}

ui::MainWindow* Shell::main_window() const {
  for (const auto& w : windows_) {
    if (!w->is_private() && !w->destroyed()) {
      return w.get();
    }
  }
  return nullptr;
}

std::vector<ui::MainWindow*> Shell::windows() const {
  std::vector<ui::MainWindow*> out;
  for (const auto& w : windows_) {
    out.push_back(w.get());
  }
  return out;
}

ui::MainWindow* Shell::OpenPrivate(const std::string& url) {
  if (quitting_) {
    return nullptr;
  }
  core::Space space;
  space.id = core::NewUuid();
  space.name = "Private";
  space.icon = "\U0001F575\uFE0F";  // the Mac's detective
  core::AppState state;
  state.current_space_id = space.id;
  state.spaces.push_back(space);
  private_stores_.push_back(std::make_unique<core::Store>(state));
  ui::WindowContext ctx;
  ctx.store = private_stores_.back().get();
  ctx.session.id = core::NewUuid();
  ctx.session.current_space_id = space.id;
  if (!url.empty()) {
    ctx.session.SetSelected(space.id, private_stores_.back()->AddTab(space.id, url, ""));
  }
  ctx.profile = engine::Profile::NewPrivate();
  ctx.settings = &settings_;
  ctx.is_private = true;
  ctx.host = this;
  CefRefPtr<ui::MainWindow> w = new ui::MainWindow(ctx);
  windows_.push_back(w);
  w->Open();
  return w.get();
}

void Shell::StoreChanged(ui::MainWindow* window) {
  for (const auto& other:windows_) if (other.get()!=window && !other->destroyed() &&
      other->is_private()==window->is_private() && &other->store()==&window->store())
    other->SynchronizeSidebar();
  if (window->is_private() || save_pending_) {
    return;  // private windows are never saved
  }
  save_pending_ = true;
  Post(
      [this] {
        save_pending_ = false;
        SaveNow();
      },
      kSaveDelayMs);
}

void Shell::SnapshotOpenWindows(ui::MainWindow* closing) {
  std::vector<core::WindowSession> open;
  size_t focused = 0;  // the window that had the keyboard focus last
  uint64_t latest = 0;
  for (const auto& w : windows_) {
    if (w->is_private() || (w->destroyed() && w.get() != closing)) {
      continue;
    }
    if (w->last_activated() > latest) {
      latest = w->last_activated();
      focused = open.size();
    }
    open.push_back(w->session());
  }
  if (open.empty()) {
    return;  // keep the last snapshot (the window that closed last)
  }
  store_->SnapshotWindows(open, open[focused]);
}

bool Shell::SaveNow() {
  if (!store_) {
    return false;
  }
  SnapshotOpenWindows(nullptr);
  bool ok = core::SaveState(profile_dir_, store_->state());
  if (ok) store_->ClearDirty();
  platform::Log(std::string("profile: saved state.json ok=") +
                (ok ? "yes" : "no"));
  return ok;
}

void Shell::WindowClosing(ui::MainWindow* window) {
  if (window->is_private() || quitting_) return;
  std::vector<core::WindowSession> remaining;
  size_t focused = 0;
  uint64_t latest = 0;
  for (const auto& other : windows_) {
    if (other.get() == window || other->is_private() || other->destroyed()) continue;
    if (other->last_activated() > latest) {
      latest = other->last_activated();
      focused = remaining.size();
    }
    remaining.push_back(other->session());
  }
  if(remaining.empty()) SnapshotOpenWindows(window);
  else store_->SnapshotWindows(remaining,remaining[focused]);
  core::SaveState(profile_dir_,store_->state());
}

void Shell::WindowDestroyed(ui::MainWindow* window) {
  bool was_private = window->is_private();
  core::Store* private_store = was_private ? &window->store() : nullptr;
  windows_.erase(std::remove_if(windows_.begin(), windows_.end(),
                                [window](const CefRefPtr<ui::MainWindow>& w) {
                                  return w.get() == window;
                                }),
                 windows_.end());
  if (private_store) {
    // Post: the window object may still be finishing its own callbacks.
    Post(
        [this, private_store] {
          private_stores_.erase(
              std::remove_if(private_stores_.begin(), private_stores_.end(),
                             [private_store](const std::unique_ptr<core::Store>& s) {
                               return s.get() == private_store;
                             }),
              private_stores_.end());
        },
        0);
  }
  if (was_private) {
    bool more = false;
    for (const auto& w : windows_) more = more || w->is_private();
    if (!more) library::PrivateWindowsClosed();  // private downloads leave the list
  }
  platform::Log(std::string("app: window closed private=") +
                (was_private ? "yes" : "no") +
                " open=" + std::to_string(windows_.size()));
  if (!main_window()) {
    // The last normal window closed: Aureo quits (private windows too).
    LastWindowClosed();
  }
  MaybeQuit();
}

void Shell::LastWindowClosed() {
  if (quitting_ || quit_asking_ || main_window()) return;
  if (quit_held_ && !(windows_.empty() && minis_.empty() && popups_.empty())) return;
  quit_asking_ = true;
  AskRemaining();
}

void Shell::AskRemaining() {
  auto left = std::make_shared<int>(1);
  auto agreed = std::make_shared<bool>(true);
  const auto answer = [this, left, agreed](bool ok) {
    if (!ok) *agreed = false;
    if (--*left > 0) return;
    quit_asking_ = false;
    if (quitting_ || main_window()) return;  // a new window opened meanwhile
    if (*agreed) {
      Quit("last window closed");
    } else {
      quit_held_ = true;
      platform::Log("app: quit cancelled; the remaining windows stay open");
      LastWindowClosed();  // in case the last of them closed while this was asked
    }
  };
  const auto windows = windows_;
  const auto minis = minis_;
  const auto popups = popups_;
  *left += static_cast<int>(windows.size() + minis.size() + popups.size());
  for (const auto& w : windows) w->ConfirmClose(answer, /*ask_downloads=*/false);
  for (const auto& m : minis) m->ConfirmClose(answer);
  for (const auto& p : popups) p->ConfirmClose(answer);
  answer(true);
}

int Shell::DownloadsLostByClosing(ui::MainWindow* window) const {
  bool normal = false, priv = false;  // is another such window open?
  for (const auto& other : windows_) {
    if (other.get() == window || other->destroyed()) continue;
    (other->is_private() ? priv : normal) = true;
  }
  const core::DownloadList& list = library::Downloads();
  const bool quits = !normal && (!window->is_private() || !(priv || !minis_.empty() || !popups_.empty()));
  if (quits) return list.RunningCount(false) + list.RunningCount(true);
  return window->is_private() && !priv ? list.RunningCount(true) : 0;
}

void Shell::FindUnsavedTabs(const std::vector<std::string>& ids,
                            std::function<void(std::set<std::string>)> done) {
  auto unsaved = std::make_shared<std::set<std::string>>();
  auto left = std::make_shared<int>(1);
  const auto one = [left, unsaved, done] {
    if (--*left == 0) done(*unsaved);
  };
  for (const auto& window : std::vector<CefRefPtr<ui::MainWindow>>(windows_)) {
    for (const std::string& id : ids) {
      engine::Page* page = window->destroyed() ? nullptr : window->PageFor(id);
      if (!page) continue;
      ++*left;
      page->ConfirmLeave(
          [unsaved, id, one](bool ok) {
            if (!ok) unsaved->insert(id);
            one();
          },
          /*quiet=*/true);
    }
  }
  one();
}

void Shell::Quit(const std::string& why) {
  if (quitting_) {
    return;
  }
  if(UpdateInstalling()) return;
  if (settings_.emptyCacheOnQuit && !cache_emptied_) {
    // Settings ▸ Empty the cache when Aureo quits: the HTTP cache of every
    // storage context is emptied first (the whole cache: CEF cannot do less),
    // then the quit goes on. Never waits longer than 3 s.
    if (quit_cache_pending_) return;
    quit_cache_pending_ = true;
    platform::Log("app: emptying the cache before quitting");
    const std::string reason = why;
    auto finish = [this, reason](bool cleared) {
      if (cache_emptied_) return;
      cache_emptied_ = true;
      quit_cache_pending_ = false;
      platform::Log(std::string("app: cache ") + (cleared ? "emptied" : "not emptied in time") + " before quitting");
      Quit(reason);
    };
    engine::ClearScope scope;
    scope.cache = true;
    engine::ClearStoredData(scope, [finish](const engine::ClearOutcome& outcome) { finish(outcome.cache_cleared); });
    Post([finish] { finish(false); }, 3000);
    return;
  }
  if(updater_) updater_->CancelCheck();
  engine::extensions::ShutdownUbolSync();
  SaveNow();  // Freeze all normal-window selections before native teardown.
  library::SaveNow();
  quitting_ = true;
  platform::Log("app: shutdown (" + why + ")");
  std::vector<CefRefPtr<ui::MainWindow>> windows = windows_;
  for (auto& w : windows) {
    w->CloseNow();
  }
  std::vector<CefRefPtr<ui::MiniWindow>> minis = minis_;
  for (auto& m : minis) {
    m->CloseNow();
  }
  std::vector<CefRefPtr<ui::PopupWindow>> popups = popups_;
  for (auto& p : popups) {
    p->CloseNow();
  }
  Post(
      [this] {
        if (!quit_posted_) {
          platform::Log("app: shutdown forced after 15 s (live browsers=" +
                        std::to_string(engine::LiveBrowserCount()) + ")");
          quit_posted_ = true;
          CefQuitMessageLoop();
        }
      },
      15000);
  MaybeQuit();
}

void Shell::MaybeQuit() {
  if (quitting_ && !quit_posted_ && windows_.empty() && minis_.empty() && popups_.empty() &&
      engine::LiveBrowserCount() <= 0) {
    quit_posted_ = true;
    platform::Log("app: all browsers closed");
    CefQuitMessageLoop();
  }
}

void Shell::FinalSave() {
  library::SaveNow();
  if (store_) {
    core::SaveState(profile_dir_, store_->state());
  }
}

}  // namespace birch::app

namespace birch::app {
void Shell::IconsChanged() {
  for (const auto& w : windows_) {
    if (!w->destroyed() && !w->is_private()) w->SynchronizeSidebar();
  }
}

void Shell::FreeUpMemory(ui::MainWindow* origin) {
  if (favicons_) favicons_->TrimMemory();
  size_t slept = 0;
  const std::vector<CefRefPtr<ui::MainWindow>> windows = windows_;
  for (const auto& w : windows) {
    if (!w->destroyed()) slept += w->SleepTabs(core::SleepTrigger::kManual);
  }
  platform::Log("memory: free up memory put " + std::to_string(slept) + " tabs to sleep");
  if (origin && !origin->destroyed()) origin->FreeUpMemoryDone(slept);
}

size_t Shell::ApplyPressureText(const std::string& text) {
  core::PressureReading reading;
  if (!core::ParsePressure(text, &reading)) return 0;
  const core::MemoryPressure level = core::ClassifyPressure(reading);
  if (level != pressure_level_) {
    platform::Log(std::string("memory: pressure ") + core::PressureName(level));
    pressure_level_ = level;
  }
  if (level == core::MemoryPressure::kNormal) return 0;
  const core::SleepTrigger trigger = level == core::MemoryPressure::kCritical
                                         ? core::SleepTrigger::kCriticalPressure
                                         : core::SleepTrigger::kWarningPressure;
  size_t slept = 0;
  const std::vector<CefRefPtr<ui::MainWindow>> windows = windows_;
  for (const auto& w : windows) slept += w->RelieveMemoryPressure(trigger);
  if (slept) {
    pressure_slept_ += slept;
    platform::Log("memory: pressure " + std::string(core::PressureName(level)) + " put " +
                  std::to_string(slept) + " idle tabs to sleep");
  }
  return slept;
}

void Shell::SchedulePressureCheck(int64_t delay_ms) {
  Post([this, delay_ms] {
    if (quitting_) return;
    std::string text;
    if (core::ReadFileUtf8Path(pressure_path_, &text)) ApplyPressureText(text);
    SchedulePressureCheck(delay_ms);
  }, delay_ms);
}
}  // namespace birch::app

namespace birch::app {
std::set<std::string> Shell::ProtectedTabs(bool archive) const {
  std::set<std::string> ids;
  for (const auto& window: windows_) {
    auto visible = window->VisibleTabs(); ids.insert(visible.begin(),visible.end());
    if(archive) for (const auto& pair: window->session().selections) ids.insert(pair.second);
  }
  return ids;
}
ui::MainWindow* Shell::OtherWindowWithPage(ui::MainWindow* window, const std::string& id) const {
  if (window->is_private()) return nullptr;
  for (const auto& other : windows_) {
    if (other.get() != window && !other->is_private() && !other->closing() && other->PageFor(id)) {
      return other.get();
    }
  }
  return nullptr;
}
// A window shows a tab only while it has the tab's page: one that merely has
// it selected (its page moved on, or is still to come) shows nothing.
bool Shell::TabShownElsewhere(ui::MainWindow* window, const std::string& id) const {
  ui::MainWindow* other = OtherWindowWithPage(window, id);
  return other && other->VisibleTabs().count(id);
}
bool Shell::FocusExistingTab(ui::MainWindow* source,const std::string& id) {
  if (!TabShownElsewhere(source, id)) return false;
  OtherWindowWithPage(source, id)->Activate();
  return true;
}
bool Shell::HasLiveTab(const std::string& id) const {
  for (const auto& window: windows_) if (window->PageFor(id)) return true;
  return false;
}
} // namespace birch::app

namespace birch::app {
void Shell::EvictTab(const std::string& id) {
  for(const auto& window:windows_) window->SleepPage(id);
}

// Separate logins no Space uses any more: deleted at the next launch.
void Shell::RetireLogins(const std::optional<std::string>& profile_id) {
  if (!profile_id) return;
  for (const auto& space : store_->state().spaces) {
    if (space.profile_id == profile_id) return;
  }
  core::RetireLogins(profile_dir_, *profile_id);
  std::string id;
  if (site_origins_ && core::ParseUuid(*profile_id, &id)) site_origins_->RemoveContext(id);
}

void Shell::DeleteSpace(ui::MainWindow* origin, const std::string& id) {
  if (origin->is_private()) return;
  const auto tabs = store_->SpaceTabIds(id);
  const auto* space = store_->FindSpace(id);
  const auto logins = space ? space->profile_id : std::nullopt;
  std::string replacement;
  if (!store_->DeleteSpace(id, &replacement)) return;
  RetireLogins(logins);  // like macOS: a Space's separate logins go with it
  for (const auto& window : windows_) {
    if (!window->is_private()) window->SpaceDeleted(id, replacement, tabs);
  }
  StoreChanged(origin);
}

void Shell::SetSpaceLogins(ui::MainWindow* origin, const std::string& id,
                           bool separate) {
  if (origin->is_private()) return;
  const auto* space = store_->FindSpace(id);
  if (!space || space->profile_id.has_value() == separate) return;
  const auto logins = space->profile_id;
  if (!store_->SetSeparateLogins(id, separate)) return;
  RetireLogins(logins);
  const auto tabs = store_->SpaceTabIds(id);
  for (const auto& window : windows_) {
    if (!window->is_private()) window->ReloadSpacePages(id, tabs);
  }
  StoreChanged(origin);
}

size_t Shell::SleepSpace(ui::MainWindow* origin, const std::string& id) {
  if (!origin->store().FindSpace(id)) return 0;
  size_t slept = 0;
  for (const auto& window : windows_) {
    if (!window->destroyed() && &window->store() == &origin->store()) {
      slept += window->SleepTabs(core::SleepTrigger::kManual, id);
    }
  }
  StoreChanged(origin);
  return slept;
}
}

namespace birch::app {
ui::MainWindow* Shell::OpenNormal() {
  if(quitting_) return nullptr;
  quit_held_ = false;
  ui::WindowContext ctx;
  ctx.store=store_.get();ctx.session.id=core::NewUuid();
  ctx.session.current_space_id=store_->state().spaces.front().id;
  ctx.profile=engine::Profile::Normal();ctx.settings=&settings_;ctx.host=this;
  CefRefPtr<ui::MainWindow> window=new ui::MainWindow(ctx);
  windows_.push_back(window);window->Open();return window.get();
}
void Shell::ShowMainWindow() {
  if (ui::MainWindow* w = main_window()) w->Activate();
  else OpenNormal();
}
void Shell::UpdateSidebarSettings(double edge,double overshoot,double delay,double speed) {
  settings_.sidebarHoverEdgeWidth=edge;settings_.sidebarOvershootReach=overshoot;
  settings_.sidebarHideDelay=delay;settings_.sidebarAnimationDuration=speed;
  core::SaveSettings(profile_dir_,settings_);
  for(const auto& window:windows_) if(!window->destroyed()) window->SynchronizeSidebar();
}
}

namespace birch::app {
void Shell::SetAutomaticUpdateChecks(bool enabled) {
  settings_.checkForUpdates=enabled;core::SaveSettings(profile_dir_,settings_);
  for(const auto& window:windows_) window->RefreshUpdate();
}
void Shell::ScheduleUpdateCheck(int64_t delay_ms) {
  Post([this] {
    if(quitting_) return;
    if(settings_.checkForUpdates) CheckForUpdatesAutomatically();
    ScheduleUpdateCheck(1800000);
  },delay_ms);
}
}

namespace birch::app {

// ---- mini windows: links from other apps ---------------------------------------------

void Shell::OpenLinks(const std::vector<std::string>& links) {
  if (quitting_) return;
  for (const std::string& raw : links) {
    std::optional<std::string> valid = core::peek::LaunchTarget(raw);
    if (!valid) continue;
    if (settings_.externalLinksOpenInMiniWindow) {
      OpenMini(*valid);
    } else {
      // The window used last, not the one opened first.
      ui::MainWindow* w = nullptr;
      for (const auto& window : windows_) {
        if (window->is_private() || window->closing()) continue;
        if (!w || window->last_activated() > w->last_activated()) w = window.get();
      }
      if (!w) w = OpenNormal();
      if (w) {
        w->NewTab(*valid, true);
        w->Activate();
        platform::Log("app: opened a link from another app in a tab");
      }
    }
  }
}

ui::MiniWindow* Shell::OpenMini(const std::string& url) {
  if (quitting_ || !core::peek::LaunchTarget(url)) return nullptr;
  return CreateMini(main_window(), url);
}

void Shell::OpenBlankMiniWindow(ui::MainWindow* source) {
  if (quitting_ || !source || source->is_private()) return;
  CreateMini(source, "about:blank");
}

std::string Shell::MiniDestination(const std::string& text) const {
  return ui::MainWindow::ResolveAddress(text, settings_.searchEngineURL);
}

ui::MiniWindow* Shell::CreateMini(ui::MainWindow* source, const std::string& url) {
  std::vector<std::string> colors;
  std::shared_ptr<engine::Profile> profile = engine::Profile::Normal();
  if (source) {
    profile = source->CurrentProfile();
    colors = source->SpaceColors();
  }
  CefRefPtr<ui::MiniWindow> window =
      new ui::MiniWindow(this, profile, url, colors, minis_opened_++);
  minis_.push_back(window);
  platform::Log(url == "about:blank" ? "mini: opened a blank window"
                                    : "mini: opened a link from another app");
  window->Open();
  return window.get();
}

std::vector<ui::MiniWindow*> Shell::mini_windows() const {
  std::vector<ui::MiniWindow*> out;
  for (const auto& m : minis_) out.push_back(m.get());
  return out;
}

void Shell::MiniOpenInBirch(ui::MiniWindow* window) {
  ui::MainWindow* main = main_window();
  if (window->destroyed()) return;
  if (!main || !main->CanAdoptPage(window->page())) {
    window->ShowExpansionBlocked();
    return;
  }
  const std::string url = window->CurrentUrl();
  std::unique_ptr<engine::Page> page = window->ReleasePage();
  if (!page) return;
  platform::Log("mini: Open in Aureo");
  main->AdoptPage(std::move(page), url);
  main->Activate();
  window->Close();
}

void Shell::MiniLoaded(const std::string& url, const std::string& title) {
  library::RecordVisit(url, title);
}

bool Shell::OpenPopup(std::unique_ptr<engine::Page>& page, const engine::PopupInfo& info) {
  if (quitting_ || !page) return false;
  std::vector<std::string> colors;
  if (!page->is_private()) {
    if (ui::MainWindow* main = main_window()) colors = main->SpaceColors();
  }
  CefRefPtr<ui::PopupWindow> window = new ui::PopupWindow(
      this, std::move(page), colors, info.width, info.height, popups_opened_++);
  popups_.push_back(window);
  platform::Log("popup: window opened open=" + std::to_string(popups_.size()));
  window->Open();
  return true;
}

std::vector<ui::PopupWindow*> Shell::popup_windows() const {
  std::vector<ui::PopupWindow*> out;
  for (const auto& p : popups_) out.push_back(p.get());
  return out;
}

void Shell::PopupLoaded(const std::string& url, const std::string& title) {
  library::RecordVisit(url, title);
}

void Shell::PopupDestroyed(ui::PopupWindow* window) {
  popups_.erase(std::remove_if(popups_.begin(), popups_.end(),
                               [window](const CefRefPtr<ui::PopupWindow>& p) {
                                 return p.get() == window;
                               }),
                popups_.end());
  platform::Log("popup: window closed open=" + std::to_string(popups_.size()));
  if (quit_held_) LastWindowClosed();
  MaybeQuit();
}

void Shell::MiniDestroyed(ui::MiniWindow* window) {
  minis_.erase(std::remove_if(minis_.begin(), minis_.end(),
                              [window](const CefRefPtr<ui::MiniWindow>& m) {
                                return m.get() == window;
                              }),
               minis_.end());
  platform::Log("mini: window closed open=" + std::to_string(minis_.size()));
  if (quit_held_) LastWindowClosed();
  MaybeQuit();
}

}  // namespace birch::app

namespace birch::app {

// ---- the Settings window ------------------------------------------------------------------------

void Shell::NotifySettingsChanged() {
  const std::vector<CefRefPtr<ui::MainWindow>> windows = windows_;
  for (const auto& w : windows) {
    if (!w->destroyed()) w->SettingsChanged();
  }
}

std::string Shell::SaveSettingsChange() {
  if (!core::SaveSettings(profile_dir_, settings_)) {
    platform::Log("settings: settings.json could not be saved");
    return "The setting could not be saved.";
  }
  return std::string();
}

void Shell::ApplySiteTweaks() {
  engine::SiteTweaks tweaks;
  tweaks.youtube_keep_playing = settings_.youtubeKeepPlaying;
  tweaks.youtube_hide_shorts = settings_.youtubeHideShorts;
  tweaks.youtube_hide_suggested = settings_.youtubeHideSuggested;
  tweaks.scripts_off = settings_.scriptsBlockedSites;
  engine::SetSiteTweaks(tweaks);
}

std::string Shell::ChangeSettingBool(const std::string& name, bool value) {
  if (!core::settings_edit::ApplyBool(&settings_, name, value)) return "That setting cannot be changed.";
  const std::string error = SaveSettingsChange();
  if (name == "httpsFirst" || name == "stripTrackingParameters") {
    engine::NavigationPolicy policy;
    policy.https_first = settings_.httpsFirst;
    policy.strip_tracking_parameters = settings_.stripTrackingParameters;
    engine::SetNavigationPolicy(policy);
  } else if (name == "blockCookieNotices") {
    engine::extensions::SetCookieNoticeBlocking(settings_.blockCookieNotices,
                                                /*startup=*/false);
  }
  if (name.rfind("youtube", 0) == 0) ApplySiteTweaks();
  platform::Log("settings: " + name + (value ? " on" : " off"));
  NotifySettingsChanged();
  return error;
}

std::string Shell::ChangeSettingDrm(bool enabled) {
  const std::string error = engine::media::SetDrmEnabled(profile_dir_, enabled);
  NotifySettingsChanged();
  return error;
}

std::string Shell::ChangeSettingNumber(const std::string& name, double value) {
  if (!core::settings_edit::ApplyNumber(&settings_, name, value)) return "That value cannot be used.";
  const std::string error = SaveSettingsChange();
  platform::Log("settings: " + name + " changed");
  if (name == "removeHistoryAfterDays") library::PruneHistory(settings_.removeHistoryAfterDays);
  if (name == "defaultPageZoom" || name == "minimumFontSize") {
    // Every open page takes the new minimum font size, and the new default
    // zoom unless its site keeps a zoom of its own (the Mac's
    // applyDisplaySettings).
    engine::SetPageDisplay({settings_.defaultPageZoom, static_cast<int>(settings_.minimumFontSize)});
  }
  if (name == "sleepTabsAfterMinutes" || name == "archiveAfterHours") {
    // The new limit counts now, not at the next five-minute check.
    const std::vector<CefRefPtr<ui::MainWindow>> windows = windows_;
    for (const auto& w : windows) {
      if (!w->destroyed()) w->MaintainTabs();
    }
  }
  NotifySettingsChanged();
  return error;
}

std::string Shell::ChangeSearchEngine(const std::string& name, const std::string& tmpl) {
  std::string why;
  if (!core::settings_edit::ValidSearchName(name) || !core::settings_edit::ValidSearchTemplate(tmpl, &why)) {
    return why.empty() ? "That is not a valid search engine." : why;
  }
  settings_.searchEngineName = name;
  settings_.searchEngineURL = tmpl;
  const std::string error = SaveSettingsChange();
  platform::Log("settings: search engine changed");
  NotifySettingsChanged();
  return error;
}

std::string Shell::ChangeFallbackBrowser(const std::string& name) {
  std::string trimmed = name;
  trimmed.erase(0, trimmed.find_first_not_of(' '));
  trimmed.erase(trimmed.find_last_not_of(' ') + 1);
  if (!core::settings_edit::ValidBrowserName(trimmed)) return "That is not a browser name.";
  settings_.fallbackBrowser = trimmed;
  const std::string error = SaveSettingsChange();
  platform::Log("settings: backup browser changed");
  NotifySettingsChanged();
  return error;
}

void Shell::UnblockSite(const std::string& site) {
  std::string key;
  if (!core::settings_edit::ValidSite(site) || !site_controls::SetOff(site, false, false, &key)) return;
  NotifySettingsChanged();
}

std::string Shell::ChangeSettingList(const std::string& list, const std::string& site, bool add) {
  if (list == "blockingDisabledSites") {
    // The exact name typed, as the Mac's Exceptions field (not its site).
    if (!core::settings_edit::ValidSite(site)) return "That is not a site name.";
    site_controls::EditSite(site, add);
    NotifySettingsChanged();
    return std::string();
  }
  const bool changed = add ? core::settings_edit::ListAdd(&settings_, list, site)
                           : core::settings_edit::ListRemove(&settings_, list, site);
  if (!changed) return add ? "That is not a site name." : std::string();
  const std::string error = SaveSettingsChange();
  if (list == "scriptsBlockedSites") ApplySiteTweaks();
  platform::Log("settings: " + list + (add ? " gained a site" : " lost a site"));
  NotifySettingsChanged();
  return error;
}

void Shell::ResetSiteZooms() {
  engine::ResetSiteZooms();
  NotifySettingsChanged();
}

void Shell::EmptyCache(std::function<void()> done) {
  engine::ClearScope scope;
  scope.cache = true;
  engine::ClearStoredData(scope, [done](const engine::ClearOutcome& outcome) {
    platform::Log(std::string("settings: cache emptied=") + (outcome.cache_cleared ? "yes" : "no"));
    if (done) done();
  });
}

platform::DefaultBrowserInfo Shell::DefaultBrowserStatus() const {
  return platform::GetDefaultBrowser();
}

std::string Shell::MakeDefaultBrowser() {
  const std::string err = platform::SetDefaultBrowser();
  NotifySettingsChanged();
  return err;
}

void Shell::ListWebsiteData(std::function<void(std::vector<core::WebsiteDataRow>)> done) {
  app::ListWebsiteData(std::move(done));
}

void Shell::RemoveWebsiteData(const std::vector<std::string>& sites,
                              std::function<void()> done) {
  app::RemoveWebsiteData(sites, std::move(done));
}

void Shell::KeybindingsChanged() {
  bool first = true;
  const std::vector<CefRefPtr<ui::MainWindow>> windows = windows_;
  for (const auto& w : windows) {
    if (w->destroyed()) continue;
    w->ReloadKeys(first);
    first = false;
  }
  NotifySettingsChanged();
}

void Shell::SchedulePrune(int64_t delay_ms) {
  Post([this, delay_ms] {
    if (quitting_) return;
    library::PruneHistory(settings_.removeHistoryAfterDays);
    SchedulePrune(delay_ms);
  }, delay_ms);
}

}  // namespace birch::app
