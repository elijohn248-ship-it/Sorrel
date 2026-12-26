// The Settings window: a card (the UI page chromium/ui/web/settings/) in a
// window overlay, opened by Ctrl+, (`settings.open`), the sidebar's ⋯ menu and
// the command bar. Normal windows only; private windows have none.
//
// Rules this file keeps (CLAUDE.md ▸ Chromium edition ▸ Settings window):
//  * The page sends one typed change at a time (core/ui_channel: settings.*,
//    shortcut.*, update.*); every value is checked again here (core/
//    settings_edit) and by the app that applies it. No path, script or
//    address travels, except the search engine's template, which is validated
//    and used only as data.
//  * Every accepted change is saved by the app through core/settings (strict,
//    atomic, the existing settings.json) or to keybindings.json, and applied
//    at once, in every window, without a restart.
//  * While a shortcut is being recorded the window's accelerators are off so
//    the key reaches the page; they come back when recording ends.
//
// Owner: wave-3 agent 8 (cx-peek-split-library), with ui/web/settings/.
#ifndef BIRCH_UI_SETTINGS_SETTINGS_CARD_H_
#define BIRCH_UI_SETTINGS_SETTINGS_CARD_H_

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_window.h"

#include "core/settings.h"
#include "core/settings_edit.h"
#include "core/ui_channel.h"
#include "engine/ui_page.h"
#include "platform/platform.h"

namespace birch::ui {

// What the card asks its window (the window asks the app).
class SettingsHost {
 public:
  virtual ~SettingsHost() = default;
  virtual void SettingsLook(std::vector<std::string>* colors, std::string* background) = 0;
  virtual const core::Settings& SettingsNow() const = 0;
  virtual std::string SettingsUpdateJson() = 0;
  virtual bool SettingsUbolAvailable() = 0;
  // Each change returns "" when applied and saved, else a sentence saying why not.
  virtual std::string SettingsSetBool(const std::string& name, bool value) = 0;
  virtual std::string SettingsSetNumber(const std::string& name, double value) = 0;
  virtual std::string SettingsSetSearch(const std::string& name, const std::string& tmpl) = 0;
  virtual std::string SettingsSetFallback(const std::string& name) = 0;
  virtual void SettingsUnblock(const std::string& site) = 0;
  // Ad Blocking is on screen: uBlock Origin Lite's own list may have changed.
  virtual void SettingsBlockingShown() {}
  virtual void SettingsUpdateCheck() = 0;
  virtual void SettingsUpdateInstall() = 0;
  virtual void SettingsUpdateAutomatic(bool enabled) = 0;
  virtual void SettingsOpenClear() = 0;
  virtual void SettingsOpenImport() = 0;
  virtual void SettingsOpenUbol() = 0;
  virtual void SettingsFreeMemory() = 0;
  // Websites ▸ Link Previews' exclusions (a fixed list) gain or lose a site.
  virtual std::string SettingsListChange(const std::string& list, const std::string& site, bool add) = 0;
  // Websites ▸ Page Display: sites with a zoom of their own, Reset All.
  virtual size_t SettingsZoomSites() = 0;
  virtual void SettingsZoomReset() = 0;
  // Memory & Storage: the history's size and Show, and the cache's Empty.
  virtual size_t SettingsHistoryPages() = 0;
  virtual void SettingsOpenHistory() = 0;
  virtual void SettingsEmptyCache(std::function<void()> done) = 0;
  // Memory & Storage ▸ Cookies and site data ▸ Manage…: lists and removes
  // websites with stored cookies/storage.
  virtual void SettingsWebsiteDataList(std::function<void(std::vector<core::WebsiteDataRow>)> done) = 0;
  virtual void SettingsWebsiteDataRemove(const std::vector<std::string>& sites,
                                         std::function<void()> done) = 0;
  virtual std::vector<core::settings_edit::ShortcutRow> SettingsShortcuts() = 0;
  enum class ShortcutOp { kSet, kReset, kResetAll };
  virtual core::settings_edit::ShortcutCheck SettingsShortcutChange(
      ShortcutOp op, const std::string& command, const std::string& stroke) = 0;
  virtual platform::DefaultBrowserInfo SettingsDefaultBrowser() = 0;
  virtual std::string SettingsMakeDefaultBrowser() = 0;
  virtual void SettingsDrmStatus(bool* enabled, bool* restart_required, std::string* status) = 0;
  virtual std::string SettingsSetDrm(bool enabled) = 0;
  // The page starts/stops recording a key press: accelerators off/on.
  virtual void SettingsRecording(bool on) = 0;
  // The card closed from the keyboard: give the keyboard back to the page.
  virtual void SettingsGiveBack() = 0;
  virtual void SettingsPieceClosed() {}
};

class SettingsCard : public engine::UiPageObserver {
 public:
  explicit SettingsCard(SettingsHost* host);
  ~SettingsCard() override;

  // Adds the (hidden) overlay to |window|. Call once, in OnWindowCreated.
  void Attach(CefRefPtr<CefWindow> window);
  // Opens the card (on |section|, or the one it last showed); when it is
  // already open only the section changes.
  void Show(const std::string& section = std::string());
  // Opens Settings on Memory & Storage and opens the Manage Website Data dialog.
  void ShowWebsiteData();
  void Close(bool give_back);
  // Puts the overlay where it belongs (after a layout).
  void Place();
  // Something the card shows changed elsewhere (a setting, the updater, a
  // shortcut): sends the page its state again.
  void Refresh();
  // Free Up Memory finished: the line under its button.
  void Freed(const std::string& text);

  bool is_open() const { return open_; }
  bool recording() const { return recording_; }
  const std::string& section() const { return section_; }
  const std::string& freed() const { return freed_; }

  // The window is closing: remove the overlay and close the card's page.
  void BeginWindowClose();
  bool closed() const;

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message& message) override;
  void OnUiCrashed() override;
  void OnUiClosed() override { host_->SettingsPieceClosed(); }

  engine::UiPage* page() const { return page_.get(); }

 private:
  void SetOverlayVisible(bool visible);
  void Say(const std::string& scope, const std::string& text, bool ok);
  void Deliver(const std::string& name, const std::string& json);
  void Send();
  void LoadWebsiteData(bool notify_loading = true);
  void SendWebsiteData();
  void DrainWebsiteRemoveQueue();
  void StopRecording();

  SettingsHost* host_;
  std::unique_ptr<engine::UiPage> page_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefOverlayController> overlay_;
  bool open_ = false, overlay_visible_ = false, closing_ = false, recording_ = false;
  int generation_ = 0;
  std::string section_ = "general", freed_, message_, message_for_, cache_;
  bool message_ok_ = false;
  std::optional<size_t> site_count_;
  std::vector<core::WebsiteDataRow> website_sites_;
  bool website_loading_ = false, website_removing_ = false;
  std::vector<std::string> remove_queue_;
  std::vector<std::pair<std::string, std::string>> pending_;  // until ui.ready
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_SETTINGS_SETTINGS_CARD_H_
