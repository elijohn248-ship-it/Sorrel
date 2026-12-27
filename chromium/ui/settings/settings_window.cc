// MainWindow's side of the Settings window (ui/settings/settings_card.*): the
// card's colours, what each change does and the shortcut list. The app
// (app/shell.cc) saves and applies every setting for all windows; shortcuts
// are written to keybindings.json here, as spec/keybindings.md says Settings
// ▸ Shortcuts does (core::Keybindings::SetShortcut / ResetShortcut). Private
// windows have no card.
#include "platform/platform.h"
#include "ui/main_window.h"

#include "core/codec.h"
#include "core/commands.h"
#include "core/keybindings.h"
#include "app/library_data.h"
#include "app/site_controls.h"
#include "engine/extensions/ubol_page.h"
#include "engine/media/media.h"

namespace birch::ui {

namespace se = core::settings_edit;

namespace {

std::string UserKeysPath() { return core::JoinPath(platform::ProfileDir(), "keybindings.json"); }

std::string ReadUserKeys() {
  std::string text;
  if (!core::FileExists(UserKeysPath()) || !core::ReadFileUtf8Path(UserKeysPath(), &text)) {
    return core::Keybindings::kEmptyUserFile;
  }
  return text;
}

}  // namespace

void MainWindow::SettingsLook(std::vector<std::string>* colors, std::string* background) {
  *colors = SpaceColors();
  *background = ThemeSurround();
}

std::string MainWindow::SettingsUpdateJson() {
  return ctx_.is_private ? std::string("{\"supported\":false}") : ctx_.host->UpdateStatus();
}

bool MainWindow::SettingsUbolAvailable() {
  return !ctx_.is_private && !ctx_.store->CurrentSpace(ctx_.session).profile_id.has_value() &&
         !engine::extensions::UbolSettingsUrl().empty();
}

std::string MainWindow::SettingsSetBool(const std::string& name, bool value) {
  return ctx_.is_private ? "Settings are not available in a private window." : ctx_.host->ChangeSettingBool(name, value);
}

void MainWindow::SettingsDrmStatus(bool* enabled, bool* restart_required, std::string* status) {
  const engine::media::MediaStatus ms = engine::media::CurrentStatus();
  *enabled = ms.drm_enabled;
  *restart_required = ms.drm_restart_required;
  if (!ms.drm_enabled) {
    *status = ms.drm_restart_required
                  ? "Off. Restart Aureo to unload Widevine DRM."
                  : "Off. Widevine DRM is disabled and never contacts update servers.";
  } else if (ms.drm_restart_required) {
    *status = ms.widevine.found
                  ? "On. Restart Aureo to load Widevine CDM (" +
                        (ms.widevine.version.empty() ? ms.widevine.source
                                                     : ms.widevine.version) +
                        ")."
                  : "On. Restart Aureo to enable on-demand Widevine CDM download.";
  } else if (ms.widevine.found) {
    *status = "Widevine CDM ready (" +
              (ms.widevine.version.empty() ? ms.widevine.source
                                           : ms.widevine.version) +
              ", " + ms.widevine.source + ").";
  } else {
    *status = "Enabled. Widevine CDM will be downloaded on demand if not installed on this system.";
  }
}

std::string MainWindow::SettingsSetDrm(bool enabled) {
  return ctx_.is_private ? "Settings are not available in a private window." : ctx_.host->ChangeSettingDrm(enabled);
}

std::string MainWindow::SettingsSetNumber(const std::string& name, double value) {
  return ctx_.is_private ? "Settings are not available in a private window." : ctx_.host->ChangeSettingNumber(name, value);
}

std::string MainWindow::SettingsSetSearch(const std::string& name, const std::string& tmpl) {
  return ctx_.is_private ? "Settings are not available in a private window." : ctx_.host->ChangeSearchEngine(name, tmpl);
}

std::string MainWindow::SettingsSetFallback(const std::string& name) {
  return ctx_.is_private ? "Settings are not available in a private window." : ctx_.host->ChangeFallbackBrowser(name);
}

void MainWindow::SettingsUnblock(const std::string& site) {
  if (!ctx_.is_private) ctx_.host->UnblockSite(site);
}

void MainWindow::SettingsBlockingShown() {
  if (!ctx_.is_private) app::site_controls::Exchange();
}

void MainWindow::SettingsOpenClear() {
  if (settings_) settings_->Close(false);
  ShowClearData();
}

void MainWindow::SettingsOpenImport() {
  if (settings_) settings_->Close(false);
  RunCommand("import.browser");
}

void MainWindow::SettingsOpenUbol() {
  // uBlock Origin Lite's own settings page, opened from this side only: the
  // address is built by the app, never sent by the page.
  const std::string page = engine::extensions::UbolSettingsUrl();
  if (ctx_.is_private || page.empty() || !SettingsUbolAvailable()) {
    platform::Log("settings: uBlock Origin Lite settings request refused");
    return;
  }
  if (settings_) settings_->Close(false);
  NewTab(page, true);
}

void MainWindow::SettingsFreeMemory() {
  if (ctx_.is_private) return;
  ctx_.host->FreeUpMemory(this);
}

std::string MainWindow::SettingsListChange(const std::string& list, const std::string& site, bool add) {
  return ctx_.is_private ? "Settings are not available in a private window."
                         : ctx_.host->ChangeSettingList(list, site, add);
}

size_t MainWindow::SettingsZoomSites() { return ctx_.is_private ? 0 : ctx_.host->SiteZoomCount(); }

void MainWindow::SettingsZoomReset() {
  if (!ctx_.is_private) ctx_.host->ResetSiteZooms();
}

size_t MainWindow::SettingsHistoryPages() { return ctx_.is_private ? 0 : app::library::History().Count(); }

void MainWindow::SettingsOpenHistory() {
  if (ctx_.is_private) return;
  if (settings_) settings_->Close(false);
  ShowLibrary("history");
}

void MainWindow::SettingsEmptyCache(std::function<void()> done) {
  if (ctx_.is_private) return;
  ctx_.host->EmptyCache(std::move(done));
}

void MainWindow::SettingsWebsiteDataList(std::function<void(std::vector<core::WebsiteDataRow>)> done) {
  if (ctx_.is_private) {
    done({});
    return;
  }
  ctx_.host->ListWebsiteData(std::move(done));
}

void MainWindow::SettingsWebsiteDataRemove(const std::vector<std::string>& sites,
                                           std::function<void()> done) {
  if (ctx_.is_private) {
    done();
    return;
  }
  ctx_.host->RemoveWebsiteData(sites, std::move(done));
}

std::vector<se::ShortcutRow> MainWindow::SettingsShortcuts() {
  const std::string user = ReadUserKeys();
  const core::Keybindings& keys = SharedKeys();
  std::vector<se::ShortcutRow> rows;
  for (const core::CommandInfo& c : core::EditionCommands()) {
    se::ShortcutRow row;
    row.id = c.id;
    row.title = c.title;
    row.strokes = keys.StrokesFor(c.id);
    row.shown = keys.DisplayAll(c.id, core::StrokeStyle::kPc);
    row.customized = keys.Customized(c.id, user);
    rows.push_back(std::move(row));
  }
  return rows;
}

se::ShortcutCheck MainWindow::SettingsShortcutChange(ShortcutOp op, const std::string& command,
                                                     const std::string& stroke) {
  se::ShortcutCheck check;
  if (ctx_.is_private) {
    check.verdict = se::ShortcutVerdict::kReserved;
    check.message = "Settings are not available in a private window.";
    return check;
  }
  const core::Keybindings& keys = SharedKeys();
  const std::string user = ReadUserKeys();
  std::string next;
  if (op == ShortcutOp::kResetAll) {
    next = "{}\n";
  } else if (op == ShortcutOp::kReset) {
    if (!se::IsCommand(command)) {
      check.verdict = se::ShortcutVerdict::kUnknownCommand;
      check.message = "That command does not exist.";
      return check;
    }
    next = keys.ResetShortcut(command, user);
  } else {
    check = se::CheckShortcut(keys, command, stroke);
    if (check.verdict != se::ShortcutVerdict::kOk) return check;
    next = keys.SetShortcut(stroke.empty() ? std::nullopt : std::optional<std::string>(stroke), command, user);
  }
  if (!core::WriteFileAtomic(UserKeysPath(), next)) {
    check.verdict = se::ShortcutVerdict::kReserved;
    check.message = "keybindings.json could not be saved.";
    return check;
  }
  platform::Log(op == ShortcutOp::kResetAll ? "settings: shortcuts reset" : "settings: shortcut saved");
  ctx_.host->KeybindingsChanged();
  return check;
}

platform::DefaultBrowserInfo MainWindow::SettingsDefaultBrowser() {
  return ctx_.is_private ? platform::DefaultBrowserInfo{}
                         : ctx_.host->DefaultBrowserStatus();
}

std::string MainWindow::SettingsMakeDefaultBrowser() {
  return ctx_.is_private ? "Settings are not available in a private window."
                         : ctx_.host->MakeDefaultBrowser();
}

void MainWindow::SettingsRecording(bool on) {
  if (!window_) return;
  if (on) {
    // Accelerators swallow their keys; off while the page listens for one.
    window_->RemoveAllAccelerators();
    accel_strokes_.clear();
    SyncEscape();
  } else {
    RegisterShortcuts();
  }
}

void MainWindow::SettingsChanged() {
  if (settings_) settings_->Refresh();
  if (!destroyed_ && !closing_window_) {
    PushSiteControls();
    SynchronizeSidebar();
  }
}

}  // namespace birch::ui
