#include "core/settings_edit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

#include "core/commands.h"
#include "core/json.h"

namespace birch::core::settings_edit {

namespace {

struct BoolSetting {
  const char* name;
  bool Settings::*member;
};
struct NumberSetting {
  const char* name;
  double Settings::*member;
  double min, max;
};

// checkForUpdates travels as update.automatic; blockAds has no global off
// switch (per-site exceptions only).
const BoolSetting kBools[] = {
    {"httpsFirst", &Settings::httpsFirst},
    {"stripTrackingParameters", &Settings::stripTrackingParameters},
    {"blockCookieNotices", &Settings::blockCookieNotices},
    // Ad Blocking ▸ YouTube (engine/site_tweaks.h).
    {"youtubeKeepPlaying", &Settings::youtubeKeepPlaying},
    {"youtubeHideShorts", &Settings::youtubeHideShorts},
    {"youtubeHideSuggested", &Settings::youtubeHideSuggested},
    {"searchSuggestions", &Settings::searchSuggestions},
    {"externalLinksOpenInMiniWindow", &Settings::externalLinksOpenInMiniWindow},
    {"controlTabUsesRecency", &Settings::controlTabUsesRecency},
    {"emptyCacheOnQuit", &Settings::emptyCacheOnQuit},
    {"sidebarHoverWhenInactive", &Settings::sidebarHoverWhenInactive},
    // Websites ▸ Link Previews: the Mac's one menu is these two switches
    // ("From every tab" = both on, "From pinned tabs and favorites" = only
    // the second, "Never" = both off); the page sends both.
    {"peekLinksFromAllTabs", &Settings::peekLinksFromAllTabs},
    {"peekLinksFromPinnedTabs", &Settings::peekLinksFromPinnedTabs},
};
const NumberSetting kNumbers[] = {
    {"sleepTabsAfterMinutes", &Settings::sleepTabsAfterMinutes, 0, 43200},
    {"archiveAfterHours", &Settings::archiveAfterHours, 0, 8760},
    {"removeHistoryAfterDays", &Settings::removeHistoryAfterDays, 0, 3650},
    {"sidebarHoverEdgeWidth", &Settings::sidebarHoverEdgeWidth, 2, 80},
    {"sidebarOvershootReach", &Settings::sidebarOvershootReach, 0, 300},
    {"sidebarHideDelay", &Settings::sidebarHideDelay, 0, 2},
    {"sidebarAnimationDuration", &Settings::sidebarAnimationDuration, 0, 1},
    // Websites ▸ Page Display (spec 3.0.0): a zoom factor (1 = 100 %, the
    // Mac's menu 75-200 %) and a minimum font size in points (0 = none).
    {"defaultPageZoom", &Settings::defaultPageZoom, 0.5, 3},
    {"minimumFontSize", &Settings::minimumFontSize, 0, 72},
};

// Site lists the window edits one site at a time (settings.list.add/remove).
struct ListSetting {
  const char* name;
  StringList Settings::*member;
};
const ListSetting kLists[] = {
    {"peekExcludedSites", &Settings::peekExcludedSites},
    {"popupAllowedSites", &Settings::popupAllowedSites},
    // Ad Blocking ▸ Exceptions. The first is changed through
    // app/site_controls.h, which also tells the blockers.
    {"blockingDisabledSites", &Settings::blockingDisabledSites},
    {"scriptsBlockedSites", &Settings::scriptsBlockedSites},
};
const ListSetting* FindList(const std::string& name) {
  for (const ListSetting& l : kLists) {
    if (name == l.name) return &l;
  }
  return nullptr;
}

const BoolSetting* FindBool(const std::string& name) {
  for (const BoolSetting& b : kBools) {
    if (name == b.name) return &b;
  }
  return nullptr;
}
const NumberSetting* FindNumber(const std::string& name) {
  for (const NumberSetting& n : kNumbers) {
    if (name == n.name) return &n;
  }
  return nullptr;
}

bool Printable(const std::string& s) {
  for (unsigned char c : s) {
    if (c < 0x20 || c == 0x7F) return false;
  }
  return true;
}

struct StrokeForm {
  bool ctrl = false, alt = false, super = false, function_key = false;
  std::string key;
};

// One stroke in its normal form whose key the window can register.
bool ParseStrokeForm(const std::string& stroke, StrokeForm* out) {
  if (stroke.empty() || stroke.find(' ') != std::string::npos) return false;
  const std::optional<std::string> normal = Keybindings::NormalizeStroke(stroke);
  if (!normal || *normal != stroke) return false;
  size_t cut = 0;
  for (;;) {
    const size_t plus = stroke.find('+', cut);
    if (plus == std::string::npos || plus + 1 >= stroke.size()) break;
    const std::string part = stroke.substr(cut, plus - cut);
    if (part == "ctrl") out->ctrl = true;
    else if (part == "alt") out->alt = true;
    else if (part == "cmd") out->super = true;
    else if (part != "shift") return false;
    cut = plus + 1;
  }
  out->key = stroke.substr(cut);
  const std::string& key = out->key;
  static const std::set<std::string> named = {"tab", "enter", "escape", "space", "delete", "left",
                                              "right", "up", "down", "pageup", "pagedown", "home",
                                              "end", ",", "-", ".", "=", "[", "]", "\\", ";", "'",
                                              "/", "`", "+"};
  if (key.size() >= 2 && key.size() <= 3 && key[0] == 'f' && key[1] >= '0' && key[1] <= '9') {
    const int n = std::atoi(key.c_str() + 1);
    out->function_key = n >= 1 && n <= 12;
    return out->function_key;
  }
  return named.count(key) ||
         (key.size() == 1 && ((key[0] >= 'a' && key[0] <= 'z') || (key[0] >= '0' && key[0] <= '9')));
}

}  // namespace

bool ValidStrokeForm(const std::string& stroke) {
  StrokeForm form;
  return stroke.empty() || ParseStrokeForm(stroke, &form);
}

bool IsBoolSetting(const std::string& name) { return FindBool(name) != nullptr; }
bool IsNumberSetting(const std::string& name) { return FindNumber(name) != nullptr; }

bool NumberInRange(const std::string& name, double value) {
  const NumberSetting* n = FindNumber(name);
  return n && std::isfinite(value) && value >= n->min && value <= n->max;
}

bool ApplyBool(Settings* s, const std::string& name, bool value) {
  const BoolSetting* b = FindBool(name);
  if (!b) return false;
  s->*(b->member) = value;
  return true;
}

bool ApplyNumber(Settings* s, const std::string& name, double value) {
  const NumberSetting* n = FindNumber(name);
  if (!n || !NumberInRange(name, value)) return false;
  s->*(n->member) = value;
  return true;
}

bool IsListSetting(const std::string& name) { return FindList(name) != nullptr; }

bool ListAdd(Settings* s, const std::string& list, const std::string& site) {
  const ListSetting* l = FindList(list);
  if (!l || !ValidSite(site)) return false;
  StringList& items = s->*(l->member);
  if (std::find(items.begin(), items.end(), site) == items.end()) items.push_back(site);
  return true;
}

bool ListRemove(Settings* s, const std::string& list, const std::string& site) {
  const ListSetting* l = FindList(list);
  if (!l || !ValidSite(site)) return false;
  StringList& items = s->*(l->member);
  const size_t before = items.size();
  items.erase(std::remove(items.begin(), items.end(), site), items.end());
  return items.size() != before;
}

bool GetBool(const Settings& s, const std::string& name) {
  const BoolSetting* b = FindBool(name);
  return b && s.*(b->member);
}

double GetNumber(const Settings& s, const std::string& name) {
  const NumberSetting* n = FindNumber(name);
  return n ? s.*(n->member) : 0;
}

bool ValidSearchName(const std::string& name) {
  size_t first = name.find_first_not_of(' ');
  return !name.empty() && name.size() <= kMaxSearchNameBytes && first != std::string::npos &&
         Printable(name);
}

bool ValidBrowserName(const std::string& name) {
  return ValidSearchName(name) && name.find_first_of("/\\:\"<>|*?") == std::string::npos;
}

bool ValidSearchTemplate(const std::string& tmpl, std::string* why) {
  auto no = [&](const char* text) {
    if (why) *why = text;
    return false;
  };
  if (tmpl.size() > kMaxSearchTemplateBytes) return no("That address is too long.");
  for (unsigned char c : tmpl) {
    if (c <= 0x20 || c >= 0x7F || c == '"' || c == '<' || c == '>' || c == '\\' || c == '`') {
      return no("The address may only use plain characters, with no spaces.");
    }
  }
  static const char kScheme[] = "https://";
  if (tmpl.compare(0, sizeof(kScheme) - 1, kScheme) != 0) {
    return no("The address must start with https://");
  }
  const size_t auth_end = tmpl.find_first_of("/?#", sizeof(kScheme) - 1);
  const std::string authority =
      tmpl.substr(sizeof(kScheme) - 1, auth_end == std::string::npos ? std::string::npos
                                                                    : auth_end - (sizeof(kScheme) - 1));
  if (authority.empty()) return no("The address needs a website name.");
  for (char c : authority) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '-' || c == ':';
    if (!ok) return no("The website name has characters it cannot have.");
  }
  if (tmpl.find("%s") == std::string::npos) return no("The address must contain %s where the search goes.");
  if (authority.find('%') != std::string::npos) return no("The search cannot go in the website name.");
  return true;
}

bool ValidSite(const std::string& site) {
  if (site.empty() || site.size() > 253 || site.front() == '.' || site.back() == '.' ||
      site.front() == '-') {
    return false;
  }
  for (char c : site) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
    if (!ok) return false;
  }
  return true;
}

std::string CommandTitle(const std::string& command) {
  for (const CommandInfo& c : EditionCommands()) {
    if (command == c.id) return c.title;
  }
  return std::string();
}

bool IsCommand(const std::string& command) {
  for (const CommandInfo& c : EditionCommands()) {
    if (command == c.id) return true;
  }
  return false;
}

ShortcutCheck CheckShortcut(const Keybindings& keys, const std::string& command,
                            const std::string& stroke) {
  ShortcutCheck out;
  auto refuse = [&](ShortcutVerdict v, const std::string& message) {
    out.verdict = v;
    out.message = message;
    return out;
  };
  if (!IsCommand(command)) return refuse(ShortcutVerdict::kUnknownCommand, "That command does not exist.");
  if (stroke.empty()) return out;  // taking the shortcut away
  StrokeForm form;
  if (!ParseStrokeForm(stroke, &form)) {
    return refuse(ShortcutVerdict::kBadStroke, "That is not a key combination Aureo can use.");
  }
  const bool ctrl = form.ctrl, alt = form.alt, super = form.super, function_key = form.function_key;
  const std::string& key = form.key;
  if (super) return refuse(ShortcutVerdict::kSuperKey, "The Super (Windows) key cannot be used.");
  if (key == "escape") return refuse(ShortcutVerdict::kReserved, "Escape is kept for closing things.");
  if (!(ctrl || alt || function_key)) {
    return refuse(ShortcutVerdict::kNoModifier, "A shortcut needs Ctrl or Alt (or a function key), so typing is never taken.");
  }
  static const std::set<std::string> reserved = {"ctrl+c", "ctrl+x", "ctrl+v", "ctrl+a", "ctrl+z",
                                                 "ctrl+y", "ctrl+shift+z", "alt+f4", "ctrl+alt+delete"};
  if (reserved.count(stroke)) return refuse(ShortcutVerdict::kReserved, "That combination is kept for the system and for editing text.");
  if ((stroke == "ctrl+tab" && command != "tab.cycleNext") ||
      (stroke == "ctrl+shift+tab" && command != "tab.cyclePrevious")) {
    return refuse(ShortcutVerdict::kReserved, "Ctrl+Tab is kept for switching between recent tabs.");
  }
  if (const std::optional<std::string> other = keys.CommandOnStroke(stroke)) {
    if (*other != command) {
      out.other_command = *other;
      const std::string title = CommandTitle(*other);
      return refuse(ShortcutVerdict::kInUse,
                    Keybindings::Pretty(stroke, StrokeStyle::kPc) + " is already used by " +
                        (title.empty() ? *other : title) + ".");
    }
  }
  return out;
}

std::string SettingsStateJson(const SettingsView& v) {
  Json values = Json::object();
  for (const BoolSetting& b : kBools) values[b.name] = v.settings.*(b.member);
  for (const NumberSetting& n : kNumbers) values[n.name] = v.settings.*(n.member);
  values["searchEngineName"] = v.settings.searchEngineName;
  values["searchEngineURL"] = v.settings.searchEngineURL;
  values["fallbackBrowser"] = v.settings.fallbackBrowser;
  Json blocked = Json::array();
  for (const std::string& site : v.settings.blockingDisabledSites) blocked.push_back(site);
  Json colors = Json::array();
  for (const std::string& c : v.colors) colors.push_back(c);
  Json update = Json::object();
  if (!ParseJson(v.update_json, &update) || !update.is_object()) update = Json{{"supported", false}};
  Json rows = Json::array();
  for (const ShortcutRow& r : v.shortcuts) {
    Json strokes = Json::array();
    for (const std::string& s : r.strokes) strokes.push_back(s);
    rows.push_back({{"id", r.id}, {"title", r.title}, {"strokes", strokes}, {"shown", r.shown},
                    {"custom", r.customized}});
  }
  Json excluded = Json::array();
  for (const std::string& site : v.settings.peekExcludedSites) excluded.push_back(site);
  Json popup_allowed = Json::array();
  for (const std::string& site : v.settings.popupAllowedSites) popup_allowed.push_back(site);
  Json scripts_blocked = Json::array();
  for (const std::string& site : v.settings.scriptsBlockedSites) scripts_blocked.push_back(site);
  Json out = {{"private", v.is_private},
              {"colors", colors},
              {"background", v.background},
              {"section", v.section},
              {"values", values},
              {"blocked", blocked},
              {"update", update},
              {"ubol", v.ubol},
              {"freed", v.freed},
              {"message", {{"text", v.message}, {"for", v.message_for}, {"ok", v.message_ok}}},
              {"recording", v.recording},
              {"shortcuts", rows},
              {"peekExcluded", excluded},
              {"popupAllowed", popup_allowed},
              {"scriptsBlocked", scripts_blocked},
              {"zoomSites", v.zoom_sites},
              {"historyPages", v.history_pages},
              {"siteCount", v.site_count ? Json(*v.site_count) : Json(nullptr)},
              {"cache", v.cache},
              {"defaultBrowser", {{"supported", v.default_browser_supported},
                                  {"isDefault", v.is_default_browser},
                                  {"current", v.default_browser_name}}},
              {"drm", {{"enabled", v.drm_enabled},
                       {"restartRequired", v.drm_restart_required},
                       {"status", v.drm_status}}}};
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string WebsiteDataStateJson(bool loading, bool removing,
                                 const std::vector<WebsiteDataRow>& sites) {
  Json list = Json::array();
  for (const WebsiteDataRow& row : sites) {
    list.push_back({{"site", row.site}, {"summary", row.summary}});
  }
  Json out = {{"loading", loading}, {"removing", removing}, {"sites", list}};
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

}  // namespace birch::core::settings_edit
