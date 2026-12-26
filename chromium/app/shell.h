// The application: loads the profile (settings.json, state.json), opens
// windows when CEF is ready, saves state (debounced, and on quit), and quits
// when the last window has closed. Owner: shared (wave 2); keep it thin.
#ifndef BIRCH_APP_SHELL_H_
#define BIRCH_APP_SHELL_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/favicon_store.h"
#include "core/memory_pressure.h"
#include "core/settings.h"
#include "core/site_origins.h"
#include "core/store.h"
#include "ui/main_window.h"
#include "ui/mini/mini_window.h"
#include "ui/popup/popup_window.h"
#include "ui/update/update_host.h"

namespace birch::app {

class Shell : public ui::WindowHost, public ui::MiniHost, public ui::PopupHost {
 public:
  static Shell& Get();

  // Before CEF starts: reads the profile folder.
  void Load(const std::string& profile_dir);
  // CEF is ready (UI thread): restore windows, start test hooks.
  void OnEngineReady();
  // Aureo was started again with this profile.
  void OnRelaunch();
  // Links other apps handed Aureo (a launch with an address, or a second
  // launch forwarded here): each opens a small mini window (http/https only).
  void OpenLinks(const std::vector<std::string>& links);
  ui::MiniWindow* OpenMini(const std::string& url);
  std::vector<ui::MiniWindow*> mini_windows() const;

  // ui::MiniHost
  void MiniOpenInBirch(ui::MiniWindow* window) override;
  void MiniDestroyed(ui::MiniWindow* window) override;
  void MiniLoaded(const std::string& url, const std::string& title) override;

  // Sign-in pop-ups (engine::SetPopupHandler): a small window per pop-up.
  bool OpenPopup(std::unique_ptr<engine::Page>& page, const engine::PopupInfo& info);
  std::vector<ui::PopupWindow*> popup_windows() const;
  // ui::PopupHost
  void PopupDestroyed(ui::PopupWindow* window) override;
  void PopupLoaded(const std::string& url, const std::string& title) override;

  // Closes every window; the message loop ends once all pages are gone.
  void Quit(const std::string& why);
  // After the message loop: the final save.
  void FinalSave();

  const std::string& profile_dir() const { return profile_dir_; }
  const core::Settings& settings() const { return settings_; }
  core::Store& store() { return *store_; }
  // The first normal window (nullptr when none is open).
  ui::MainWindow* main_window() const;
  // |url|: its first tab (empty: the usual empty window that asks for an address).
  ui::MainWindow* OpenPrivate(const std::string& url = std::string());
  ui::MainWindow* OpenNormal();
  std::vector<ui::MainWindow*> windows() const;
  bool quitting() const { return quitting_; }

  // Writes state.json now (normal windows only).
  bool SaveNow() override;

  // ui::WindowHost
  void StoreChanged(ui::MainWindow* window) override;
  void OpenNormalWindow() override { OpenNormal(); }
  void ShowMainWindow() override;
  void UpdateSidebarSettings(double edge,double overshoot,double delay,double speed) override;
  void SetAutomaticUpdateChecks(bool enabled) override;
  // The Settings window (ui/settings/): saved to settings.json and applied now.
  std::string ChangeSettingBool(const std::string& name, bool value) override;
  std::string ChangeSettingDrm(bool enabled) override;
  std::string ChangeSettingNumber(const std::string& name, double value) override;
  std::string ChangeSearchEngine(const std::string& name, const std::string& tmpl) override;
  std::string ChangeFallbackBrowser(const std::string& name) override;
  void UnblockSite(const std::string& site) override;
  std::string ChangeSettingList(const std::string& list, const std::string& site, bool add) override;
  size_t SiteZoomCount() const override { return zoom_ ? zoom_->site_count() : 0; }
  void ResetSiteZooms() override;
  void EmptyCache(std::function<void()> done) override;
  platform::DefaultBrowserInfo DefaultBrowserStatus() const override;
  std::string MakeDefaultBrowser() override;
  void ListWebsiteData(std::function<void(std::vector<core::WebsiteDataRow>)> done) override;
  void RemoveWebsiteData(const std::vector<std::string>& sites,
                         std::function<void()> done) override;
  core::ZoomStore* zoom_store() { return zoom_.get(); }
  void KeybindingsChanged() override;
  void CheckForUpdates() override {if(updater_) updater_->Check();}
  // The timer (ScheduleUpdateCheck).
  void CheckForUpdatesAutomatically() {if(updater_) updater_->Check(/*automatic=*/true);}
  void InstallUpdate() override {if(updater_) updater_->Install();}
  bool UpdateInstalling() const override {return updater_ && updater_->installing();}
  std::string UpdateStatus() const override {
    core::Json state;
    if(!updater_ || !core::ParseJson(updater_->Status(),&state)) return "{\"supported\":false}";
    state["automatic"]=settings_.checkForUpdates;return state.dump();
  }
  void OpenPrivateWindow() override { OpenPrivate(); }
  core::FaviconStore* Favicons() override { return favicons_.get(); }
  void IconsChanged() override;
  void OpenBlankMiniWindow(ui::MainWindow* source) override;
  std::string MiniDestination(const std::string& text) const override;
  std::set<std::string> ProtectedTabs(bool archive = true) const override;
  bool FocusExistingTab(ui::MainWindow* source,const std::string& id) override;
  ui::MainWindow* OtherWindowWithPage(ui::MainWindow* window, const std::string& id) const override;
  void EvictTab(const std::string& id) override;
  void DeleteSpace(ui::MainWindow* origin, const std::string& id) override;
  void RetireLogins(const std::optional<std::string>& profile_id);
  void SetSpaceLogins(ui::MainWindow* origin, const std::string& id,
                      bool separate) override;
  size_t SleepSpace(ui::MainWindow* origin, const std::string& id) override;
  bool HasLiveTab(const std::string& id) const override;
  void FreeUpMemory(ui::MainWindow* origin) override;
  // Linux memory pressure (core/memory_pressure.h): the last level seen and how
  // many tabs it put to sleep (tests read these).
  core::MemoryPressure pressure_level() const { return pressure_level_; }
  size_t pressure_slept() const { return pressure_slept_; }
  // One check now: |text| is /proc/pressure/memory's content; returns tabs slept.
  size_t ApplyPressureText(const std::string& text);
  bool TabShownElsewhere(ui::MainWindow* window, const std::string& id) const override;
  int DownloadsLostByClosing(ui::MainWindow* window) const override;
  void FindUnsavedTabs(const std::vector<std::string>& ids,
                       std::function<void(std::set<std::string>)> done) override;
  void WindowClosing(ui::MainWindow* window) override;
  void WindowDestroyed(ui::MainWindow* window) override;

 private:
  ui::MiniWindow* CreateMini(ui::MainWindow* source, const std::string& url);
  void ScheduleUpdateCheck(int64_t delay_ms);
  void SchedulePrune(int64_t delay_ms);
  void ApplySiteTweaks();  // engine/site_tweaks.h, from settings_
  std::string SaveSettingsChange();
  void NotifySettingsChanged();
  void SchedulePressureCheck(int64_t delay_ms);
  void SnapshotOpenWindows(ui::MainWindow* closing);
  void MaybeQuit();
  // The last normal window is gone: Aureo quits, once every private, mini and
  // sign-in window still open agrees (a page with unsaved changes is asked
  // about). Cancel keeps those windows, and Aureo, open until they close.
  void LastWindowClosed();
  void AskRemaining();

  std::unique_ptr<ui::UpdateHost> updater_;
  std::string profile_dir_;
  core::Settings settings_;
  std::unique_ptr<core::Store> store_;
  // Site icons for normal windows (never private ones).
  std::unique_ptr<core::FaviconStore> favicons_;
  std::unique_ptr<core::ZoomStore> zoom_;  // zoom.json: per-site zoom
  std::unique_ptr<core::SiteOrigins> site_origins_;  // site-origins.json, for clearing site data
  // Private windows each have their own store, never saved.
  std::vector<std::unique_ptr<core::Store>> private_stores_;
  std::vector<CefRefPtr<ui::MainWindow>> windows_;
  std::vector<CefRefPtr<ui::MiniWindow>> minis_;
  std::vector<CefRefPtr<ui::PopupWindow>> popups_;
  int popups_opened_ = 0;
  int minis_opened_ = 0;
  std::string pressure_path_;
  core::MemoryPressure pressure_level_ = core::MemoryPressure::kNormal;
  size_t pressure_slept_ = 0;
  bool save_pending_ = false;
  bool quitting_ = false;
  bool quit_asking_ = false, quit_held_ = false;  // LastWindowClosed: under way; cancelled
  bool quit_posted_ = false;
  bool quit_cache_pending_ = false, cache_emptied_ = false;
};

}  // namespace birch::app

#endif  // BIRCH_APP_SHELL_H_
