// Rules for changing settings from the Settings window (ui/settings/), pure
// and engine-free so the channel and the unit tests can use them: which
// settings the window may change and in what range, the search-engine
// template check, and the shortcut recorder's refusals. Every accepted
// change is saved by core::SaveSettings in the existing settings.json format
// (no new field) and applied by the app at once.
#ifndef BIRCH_CORE_SETTINGS_EDIT_H_
#define BIRCH_CORE_SETTINGS_EDIT_H_

#include <optional>
#include <string>
#include <vector>

#include "core/clear_data.h"
#include "core/keybindings.h"
#include "core/settings.h"

namespace birch::core::settings_edit {

// The on/off settings the window changes (settings.bool), and the numbers
// (settings.number) with their ranges. Anything else is refused.
bool IsBoolSetting(const std::string& name);
bool IsNumberSetting(const std::string& name);
bool NumberInRange(const std::string& name, double value);
// Writes the value into |s|; false for an unknown name or a number out of range.
bool ApplyBool(Settings* s, const std::string& name, bool value);
bool ApplyNumber(Settings* s, const std::string& name, double value);
bool GetBool(const Settings& s, const std::string& name);
// Site lists (settings.list.add / .remove): peekExcludedSites and popupAllowedSites. The site
// must pass ValidSite; adding a listed site or removing a missing one
// changes nothing (ListRemove then returns false).
bool IsListSetting(const std::string& name);
bool ListAdd(Settings* s, const std::string& list, const std::string& site);
bool ListRemove(Settings* s, const std::string& list, const std::string& site);
double GetNumber(const Settings& s, const std::string& name);

// Search engine: a display name (1-48 printable characters) and an address
// template that is https only, has a host that does not itself hold the
// query, contains %s, is at most 512 characters of plain printable ASCII.
// The template is data: it is only ever filled with typed text.
constexpr size_t kMaxSearchNameBytes = 48;
// The Backup browser's name (Settings ▸ General): printable text without
// path or drive characters; it is only ever looked up, never run as typed.
bool ValidBrowserName(const std::string& name);
constexpr size_t kMaxSearchTemplateBytes = 512;
bool ValidSearchName(const std::string& name);
bool ValidSearchTemplate(const std::string& tmpl, std::string* why = nullptr);
// A site key for the blocking-off list: lowercase letters, digits, dots and
// hyphens, no leading/trailing dot, at most 253 characters.
bool ValidSite(const std::string& site);

// Shortcuts. |stroke| is one normalized stroke ("" = take the shortcut away).
enum class ShortcutVerdict {
  kOk, kUnknownCommand, kBadStroke, kNoModifier, kSuperKey, kReserved, kInUse
};
struct ShortcutCheck {
  ShortcutVerdict verdict = ShortcutVerdict::kOk;
  std::string other_command;  // kInUse: the command that has the stroke
  std::string message;        // a sentence for the person
};
// The recorder's rules: a registrable key (the ones the window can register
// as accelerators), with Ctrl or Alt unless it is a function key (so typing
// is never swallowed), never the Super key, never Escape or the editing keys
// pages need (Ctrl+C/X/V/A/Z/Y), Alt+F4, Ctrl+Tab and Ctrl+Shift+Tab (kept
// for tab.cycleNext/tab.cyclePrevious), and never a stroke another command
// already has.
ShortcutCheck CheckShortcut(const Keybindings& keys, const std::string& command,
                            const std::string& stroke);
// One stroke in its normal form with a key the window can register, or ""
// (the channel's check; whether it may be used is CheckShortcut's).
bool ValidStrokeForm(const std::string& stroke);
// The title of a command id ("" for an unknown id).
std::string CommandTitle(const std::string& command);
bool IsCommand(const std::string& command);

// ---- what the page is told ----------------------------------------------------------------

struct ShortcutRow {
  std::string id, title;
  std::vector<std::string> strokes;  // normalized
  std::string shown;                 // "Ctrl+T   Alt+1"
  bool customized = false;
};
struct SettingsView {
  Settings settings;
  bool is_private = false;
  std::vector<std::string> colors;  // the space's "#RRGGBB" list
  std::string background;           // "#RRGGBB"
  std::string section = "general";
  std::string update_json = "{\"supported\":false}";  // the updater's own JSON
  bool ubol = false;                // uBlock Origin Lite's settings can be opened
  std::string freed;                // the last Free Up Memory result line
  std::string message, message_for;  // a refusal or note, and what it belongs to
  bool message_ok = false;
  bool recording = false;
  std::vector<ShortcutRow> shortcuts;
  size_t zoom_sites = 0;            // sites keeping a zoom of their own
  size_t history_pages = 0;         // pages in the history
  std::optional<size_t> site_count; // websites with stored data (nullopt = not yet known)
  std::string cache;                // the cache row's status ("" or "Emptying…")
  bool default_browser_supported = true;
  bool is_default_browser = false;
  std::string default_browser_name;
  bool drm_enabled = false;
  bool drm_restart_required = false;
  std::string drm_status;
};
std::string SettingsStateJson(const SettingsView& view);
std::string WebsiteDataStateJson(bool loading, bool removing,
                                 const std::vector<WebsiteDataRow>& sites);

}  // namespace birch::core::settings_edit

#endif  // BIRCH_CORE_SETTINGS_EDIT_H_
