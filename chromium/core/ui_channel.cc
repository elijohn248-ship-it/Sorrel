#include "core/favicon_store.h"
#include "core/ui_channel.h"

#include <cstdio>
#include <cmath>
#include <set>

#include "core/codec.h"
#include "core/import.h"
#include "core/theme.h"
#include "core/json.h"
#include "core/keybindings.h"
#include "core/settings_edit.h"

namespace birch::core::ui_channel {

namespace {

enum class Type { kUuid, kText, kBool, kShortText, kSection, kNumber, kCount, kPhase, kImportSource,
                  kSettingBool, kSettingNumber, kSearchName, kBrowserName, kSearchTemplate, kSite, kCommand, kStroke,
                  kSettingsSection, kSettingList, kPassword };

struct Field {
  const char* key;
  Type type;
};

struct Schema {
  const char* name;
  Kind kind;
  std::vector<Field> fields;  // all required; no other key is allowed
};

// The fixed list. Adding a name: one line here, a Kind in the header.
const std::vector<Schema>& Schemas() {
  static const std::vector<Schema> schemas = {
      {"ui.ready", Kind::kUiReady, {}},
      {"update.check",Kind::kUpdateCheck,{}},
      {"update.install",Kind::kUpdateInstall,{}},
      {"update.automatic",Kind::kUpdateAutomatic,{{"enabled",Type::kBool}}},
      {"tab.select", Kind::kTabSelect, {{"id", Type::kUuid}}},
      {"tab.close", Kind::kTabClose, {{"id", Type::kUuid}}},
      {"tab.new", Kind::kTabNew, {}},
      {"nav.back", Kind::kNavBack, {}},
      {"nav.forward", Kind::kNavForward, {}},
      {"nav.reload", Kind::kNavReload, {}},
      {"address.submit", Kind::kAddressSubmit, {{"text", Type::kText}}},
      {"address.cancel", Kind::kAddressCancel, {}},
      {"address.blur", Kind::kAddressBlur, {}},
      {"ask.answer", Kind::kAskAnswer, {{"id", Type::kUuid}, {"allow", Type::kBool}, {"silence", Type::kBool}, {"text", Type::kText}}},
      // A website's sign-in: the name (text) and password go straight to the
      // page's engine callback; never logged, kept or sent back.
      {"ask.signin", Kind::kAskSignIn, {{"id", Type::kUuid}, {"text", Type::kText}, {"password", Type::kPassword}}},
      {"siteblock.set", Kind::kSiteBlockSet, {{"id", Type::kUuid}, {"enabled", Type::kBool}}},
      {"clear.run", Kind::kClearRun, {{"range", Type::kText}, {"history", Type::kBool}, {"siteData", Type::kBool}, {"cache", Type::kBool}}},
      {"clear.forget", Kind::kClearForget, {{"id", Type::kUuid}}},
      {"site.forget", Kind::kSiteForget, {{"site", Type::kSite}}},
      {"websitedata.list", Kind::kWebsiteDataList, {}},
      {"websitedata.remove", Kind::kWebsiteDataRemove, {{"site", Type::kSite}}},
      {"sitepanel.open", Kind::kSitePanelOpen, {}},
      {"popup.open", Kind::kPopupOpen, {{"id", Type::kUuid}}},
      {"popup.openall", Kind::kPopupOpenAll, {}},
      {"popup.allowsite", Kind::kPopupAllowSite, {{"site", Type::kSite}}},
      {"popup.setsite", Kind::kPopupSetSite, {{"site", Type::kSite}, {"allowed", Type::kBool}}},
      {"ubol.open", Kind::kUbolOpen, {{"id", Type::kUuid}}},
      {"library.show", Kind::kLibraryShow, {{"section", Type::kSection}}},
      {"history.search", Kind::kHistorySearch, {{"text", Type::kShortText}}},
      {"history.remove", Kind::kHistoryRemove, {{"id", Type::kUuid}}},
      {"history.forget", Kind::kHistoryForget, {{"id", Type::kUuid}}},
      {"download.open", Kind::kDownloadOpen, {{"id", Type::kUuid}}},
      {"download.show", Kind::kDownloadShow, {{"id", Type::kUuid}}},
      {"download.remove", Kind::kDownloadRemove, {{"id", Type::kUuid}}},
      {"commandbar.query", Kind::kCommandBarQuery, {{"text", Type::kText}}},
      {"commandbar.submit", Kind::kCommandBarSubmit, {{"text", Type::kText}}},
      {"commandbar.pick", Kind::kCommandBarPick, {{"key", Type::kText}}},
      {"commandbar.cancel", Kind::kCommandBarCancel, {}},
      {"switcher.release", Kind::kSwitcherRelease, {}},
      {"switcher.pick", Kind::kSwitcherPick, {{"id", Type::kUuid}}},
      {"switcher.cancel", Kind::kSwitcherCancel, {}},
      {"peek.close", Kind::kPeekClose, {}},
      {"peek.expand", Kind::kPeekExpand, {}},
      {"peek.split", Kind::kPeekSplit, {}},
      {"mini.expand", Kind::kMiniExpand, {}},
      {"media.toggle", Kind::kMediaToggle, {}},
      {"media.mute", Kind::kMediaMute, {}},
      {"media.seek", Kind::kMediaSeek, {{"forward", Type::kBool}}},
      {"media.select", Kind::kMediaSelect, {}},
      {"history.open", Kind::kHistoryOpen, {{"id", Type::kUuid}}},
      // A divider between split panes (its own small page, one per divider):
      // the pointer's travel in screen pixels since the press. The window
      // knows which divider and which split it is; nothing else travels.
      {"split.drag", Kind::kSplitDrag, {{"phase", Type::kPhase}, {"delta", Type::kNumber}}},
      // One display frame during a native sidebar slide: which slide, and the
      // milliseconds since its first frame. The window drops any other slide's.
      {"motion.frame", Kind::kMotionFrame, {{"run", Type::kCount}, {"at", Type::kNumber}}},
      // Find on page: the query is typed text (short, no control characters);
      // the others carry nothing. The window searches its own focused page.
      {"find.query", Kind::kFindQuery, {{"text", Type::kShortText}}},
      {"find.next", Kind::kFindNext, {}},
      {"find.previous", Kind::kFindPrevious, {}},
      {"find.close", Kind::kFindClose, {}},
      // Import from Another Browser: a browser id from a fixed list, a row id
      // the app sent, and three buttons. No path and no address ever travels.
      {"import.source", Kind::kImportSource, {{"source", Type::kImportSource}}},
      {"import.toggle", Kind::kImportToggle, {{"id", Type::kUuid}}},
      {"import.run", Kind::kImportRun, {}},
      {"import.back", Kind::kImportBack, {}},
      {"import.close", Kind::kImportClose, {}},
      // The Settings window. Names of settings and commands come from fixed
      // lists, values are typed and range-checked (core/settings_edit).
      {"settings.bool", Kind::kSettingsBool, {{"setting", Type::kSettingBool}, {"enabled", Type::kBool}}},
      {"settings.number", Kind::kSettingsNumber, {{"setting", Type::kSettingNumber}, {"value", Type::kNumber}}},
      {"settings.search", Kind::kSettingsSearch, {{"name", Type::kSearchName}, {"template", Type::kSearchTemplate}}},
      {"settings.fallback", Kind::kSettingsFallback, {{"name", Type::kBrowserName}}},
      {"settings.blocked.remove", Kind::kSettingsUnblock, {{"site", Type::kSite}}},
      {"settings.close", Kind::kSettingsClose, {}},
      {"settings.clear", Kind::kSettingsClear, {}},
      {"settings.import", Kind::kSettingsImport, {}},
      {"settings.ubol", Kind::kSettingsUbol, {}},
      {"settings.freememory", Kind::kSettingsFreeMemory, {}},
      {"settings.section", Kind::kSettingsSection, {{"section", Type::kSettingsSection}}},
      {"shortcut.set", Kind::kShortcutSet, {{"command", Type::kCommand}, {"stroke", Type::kStroke}}},
      {"shortcut.reset", Kind::kShortcutReset, {{"command", Type::kCommand}}},
      {"shortcut.resetall", Kind::kShortcutResetAll, {}},
      {"shortcut.record", Kind::kShortcutRecord, {{"enabled", Type::kBool}}},
      // Sidebar pill Copy Link button and browser-side clipboard copy helper.
      {"tab.copyurl", Kind::kTabCopyUrl, {}},
      {"clipboard.ready", Kind::kClipboardReady, {}},
      // Websites ▸ Reset All (per-site zooms), the Link Previews exclusions
      // (a fixed list name and one site key), Memory & Storage's History
      // Show and Cache Empty. Nothing else travels.
      {"settings.zoom.resetall", Kind::kSettingsZoomReset, {}},
      {"settings.list.add", Kind::kSettingsListAdd, {{"list", Type::kSettingList}, {"site", Type::kSite}}},
      {"settings.list.remove", Kind::kSettingsListRemove, {{"list", Type::kSettingList}, {"site", Type::kSite}}},
      {"settings.history", Kind::kSettingsHistory, {}},
      {"settings.cache.empty", Kind::kSettingsEmptyCache, {}},
      {"settings.defaultbrowser", Kind::kSettingsDefaultBrowser, {}},
      {"settings.drm", Kind::kSettingsDrm, {{"enabled", Type::kBool}}},
  };
  return schemas;
}

bool NameCharsOk(const std::string& name) {
  if (name.empty() || name.size() > kMaxNameBytes) {
    return false;
  }
  for (char c : name) {
    if (!((c >= 'a' && c <= 'z') || c == '.')) {
      return false;
    }
  }
  return true;
}

// Printable text only: no control characters (U+0000–U+001F, U+007F). The
// JSON parser has already rejected invalid UTF-8.
bool TextOk(const std::string& s) {
  if (s.size() > kMaxTextBytes) {
    return false;
  }
  for (unsigned char c : s) {
    if (c < 0x20 || c == 0x7F) {
      return false;
    }
  }
  return true;
}

size_t Utf8Chars(const std::string& s) {
  size_t count = 0;
  for (unsigned char c : s) {
    if ((c & 0xC0) != 0x80) ++count;
  }
  return count;
}

ParseResult Refuse(const std::string& why) {
  ParseResult r;
  r.error = why;
  return r;
}

const char* KindName(SidebarRow::Kind k) {
  switch (k) {
    case SidebarRow::Kind::kFavorite:
      return "favorite";
    case SidebarRow::Kind::kPinned:
      return "pinned";
    case SidebarRow::Kind::kFolder:
      return "folder";
    case SidebarRow::Kind::kSplit:
      return "split";
    case SidebarRow::Kind::kSeparator:
      return "separator";
    case SidebarRow::Kind::kToday:
      return "today";
  }
  return "today";
}

bool ParseHex(const std::string& s, int rgb[3]) {
  if (s.size() != 7 || s[0] != '#') {
    return false;
  }
  for (int i = 0; i < 3; ++i) {
    int v = 0;
    for (int j = 0; j < 2; ++j) {
      char c = s[1 + i * 2 + j];
      int d = (c >= '0' && c <= '9')   ? c - '0'
              : (c >= 'a' && c <= 'f') ? c - 'a' + 10
              : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                                       : -1;
      if (d < 0) {
        return false;
      }
      v = v * 16 + d;
    }
    rgb[i] = v;
  }
  return true;
}

}  // namespace

ParseResult Parse(const std::string& name, const std::string& args_json) {
  if (!NameCharsOk(name)) {
    return Refuse("bad name");
  }
  const Schema* schema = nullptr;
  for (const Schema& s : Schemas()) {
    if (name == s.name) {
      schema = &s;
    }
  }
  if (name == "sidebar.action") {
    if (args_json.size() > kMaxArgsBytes) return Refuse("arguments too large");
    Json a;
    if (!ParseJson(args_json, &a) || !a.is_object() || a.size() != 7)
      return Refuse("bad sidebar arguments");
    for (const char* key : {"action", "id", "target", "text", "extra"}) {
      if (!a.contains(key) || !a[key].is_string() || !TextOk(a[key].get<std::string>()))
        return Refuse("bad sidebar text");
    }
    if (!a.contains("index") || !a["index"].is_number_integer() ||
        a["index"].get<double>() < 0 || a["index"].get<double>() > 1000000 ||
        !a.contains("value") || !a["value"].is_number() || !std::isfinite(a["value"].get<double>()))
      return Refuse("bad sidebar number");
    static const std::set<std::string> actions = {"space.select", "space.create", "space.edit",
#if defined(__linux__)
      "window.minimize", "window.maximize", "window.close",
#endif
      "space.move", "space.delete", "space.sleep", "space.logins", "folder.create", "folder.createInside", "folder.toggle", "folder.ungroup", "item.move", "item.rename", "sidebar.mode", "sidebar.settings", "sidebar.hold", "motion.reduced", "archive.now", "archive.show", "archive.restore", "archive.remove", "tabs.sleepNow", "tabs.clearToday",
      "tab.pin", "tab.favorite", "tab.duplicate", "tab.copyURL", "tab.moveToSpace", "tab.sleep", "tab.sleepOthers", "tab.closeUnpin", "tab.backToPinned", "tab.pinHere",
      "split.open", "split.separate", "split.stacked", "split.swap", "split.rotate", "split.removeTab", "split.pin", "split.moveToSpace",
      "import.open", "settings.open"};
    if (!actions.count(a["action"].get<std::string>())) return Refuse("unknown sidebar action");
    // Import and Settings open their window only, and Clear closes what the app
    // itself lists: nothing else may ride along.
    if (a["action"].get<std::string>() == "import.open" || a["action"].get<std::string>() == "settings.open" ||
        a["action"].get<std::string>() == "tabs.clearToday") {
      for (const char* key : {"id", "target", "text", "extra"}) {
        if (!a[key].get<std::string>().empty()) return Refuse("that action takes no arguments");
      }
    }
    const std::string& act = a["action"].get_ref<const std::string&>();
    if (act == "motion.reduced" && a["value"].get<double>() != 0 && a["value"].get<double>() != 1)
      return Refuse("motion.reduced is 0 or 1");
    if (act == "space.delete" || act == "space.sleep" || act == "space.logins") {
      std::string upper;
      const std::string id = a["id"].get<std::string>();
      if (id.size() != 36 || !ParseUuid(id, &upper)) return Refuse("space action needs an id");
      for (const char* key : {"target", "text", "extra"}) {
        if (!a[key].get<std::string>().empty()) return Refuse("that space action takes no text");
      }
      if (a["index"].get<double>() != 0.0) return Refuse("that space action takes no index");
      const double val = a["value"].get<double>();
      if (act == "space.logins") {
        if (val != 0.0 && val != 1.0) return Refuse("space.logins takes 0 or 1");
      } else if (val != 0.0) {
        return Refuse("that space action takes no value");
      }
      a["id"] = upper;
    }
    // Row menu actions (tab.* and split.*) act on one shown tab/split id (plus
    // an optional/required target UUID where needed); no arbitrary text/paths.
    const bool is_tab_or_split =
        act.rfind("tab.", 0) == 0 || act.rfind("split.", 0) == 0;
    if (is_tab_or_split) {
      std::string upper_id;
      const std::string id = a["id"].get<std::string>();
      if (id.size() != 36 || !ParseUuid(id, &upper_id)) {
        return Refuse("tab/split action needs an id");
      }
      a["id"] = upper_id;
      if (!a["text"].get<std::string>().empty() ||
          !a["extra"].get<std::string>().empty() ||
          a["index"].get<size_t>() != 0) {
        return Refuse("unexpected tab/split arguments");
      }
      const std::string target = a["target"].get<std::string>();
      const bool needs_target =
          (act == "tab.moveToSpace" || act == "split.moveToSpace" ||
           act == "split.removeTab");
      const bool optional_target = (act == "split.open");
      if (needs_target || (optional_target && !target.empty())) {
        std::string upper_target;
        if (target.size() != 36 || !ParseUuid(target, &upper_target)) {
          return Refuse("tab/split action needs a target id");
        }
        a["target"] = upper_target;
      } else if (!target.empty()) {
        return Refuse("unexpected target argument");
      }
      const double val = a["value"].get<double>();
      if (act == "split.open") {
        if (val != 0.0 && val != 1.0) return Refuse("bad split.open value");
      } else if (val != 0.0) {
        return Refuse("unexpected value argument");
      }
    } else if (act == "item.rename") {
      std::string upper_id;
      const std::string id = a["id"].get<std::string>();
      if (id.size() != 36 || !ParseUuid(id, &upper_id)) {
        return Refuse("item.rename needs an id");
      }
      a["id"] = upper_id;
      if (Utf8Chars(a["text"].get<std::string>()) > 96) {
        return Refuse("item.rename text too long");
      }
      if (!a["target"].get<std::string>().empty() ||
          !a["extra"].get<std::string>().empty() ||
          a["index"].get<size_t>() != 0 ||
          a["value"].get<double>() != 0.0) {
        return Refuse("unexpected item.rename arguments");
      }
    } else if (act == "folder.ungroup" || act == "folder.createInside") {
      std::string upper_id;
      const std::string id = a["id"].get<std::string>();
      if (id.size() != 36 || !ParseUuid(id, &upper_id)) {
        return Refuse("folder action needs an id");
      }
      a["id"] = upper_id;
      if (!a["target"].get<std::string>().empty() ||
          !a["text"].get<std::string>().empty() ||
          !a["extra"].get<std::string>().empty() ||
          a["index"].get<size_t>() != 0 ||
          a["value"].get<double>() != 0.0) {
        return Refuse("unexpected folder arguments");
      }
    }
    Message m; m.kind = Kind::kSidebarAction; m.name = name;
    m.action = a["action"]; m.id = a["id"]; m.target = a["target"];
    m.text = a["text"]; m.extra = a["extra"]; m.index = a["index"].get<size_t>(); m.value = a["value"];
    return {std::move(m), {}};
  }
  if (!schema) {
    return Refuse("unknown name");
  }
  if (args_json.size() > kMaxArgsBytes) {
    return Refuse("arguments too large");
  }
  Json args;
  if (!ParseJson(args_json, &args) || !args.is_object()) {
    return Refuse("arguments are not a JSON object");
  }
  if (args.size() != schema->fields.size()) {
    return Refuse("wrong number of arguments");
  }
  Message m;
  m.kind = schema->kind;
  m.name = schema->name;
  for (const Field& f : schema->fields) {
    auto it = args.find(f.key);
    if (f.type == Type::kNumber) {
      if (it == args.end() || !it->is_number() || !std::isfinite(it->get<double>()) ||
          std::fabs(it->get<double>()) > 100000) {
        return Refuse("missing or bad number");
      }
      m.value = it->get<double>();
      continue;
    }
    if (f.type == Type::kCount) {
      if (it == args.end() || !it->is_number_integer() || it->get<double>() < 0 || it->get<double>() > 1000000) {
        return Refuse("missing or bad count");
      }
      m.index = static_cast<size_t>(it->get<int64_t>());
      continue;
    }
    if(f.type==Type::kBool) {
      if(it==args.end() || !it->is_boolean()) return Refuse("missing or non-boolean setting");
      const std::string key=f.key; const bool on=it->get<bool>();
      if(key=="silence") m.silence=on; else if(key=="history") m.history=on;
      else if(key=="siteData") m.site_data=on; else if(key=="cache") m.cache=on; else m.enabled=on;
      continue;
    }
    if (it == args.end() || !it->is_string()) {
      return Refuse(std::string("missing or non-string '") + f.key + "'");
    }
    const std::string& v = it->get_ref<const std::string&>();
    switch (f.type) {
      case Type::kBool: case Type::kNumber: case Type::kCount: break;
      case Type::kSettingBool:
        if (!settings_edit::IsBoolSetting(v)) return Refuse("unknown on/off setting");
        m.text = v;
        break;
      case Type::kSettingNumber:
        if (!settings_edit::IsNumberSetting(v)) return Refuse("unknown number setting");
        m.text = v;
        break;
      case Type::kSearchName:
        if (!settings_edit::ValidSearchName(v)) return Refuse("bad search engine name");
        m.target = v;
        break;
      case Type::kBrowserName:
        if (!settings_edit::ValidBrowserName(v)) return Refuse("bad browser name");
        m.text = v;
        break;
      case Type::kSearchTemplate:
        if (!settings_edit::ValidSearchTemplate(v)) return Refuse("bad search engine address");
        m.text = v;
        break;
      case Type::kSite:
        if (!settings_edit::ValidSite(v)) return Refuse("not a site");
        m.text = v;
        break;
      case Type::kCommand:
        if (!settings_edit::IsCommand(v)) return Refuse("unknown command");
        m.target = v;
        break;
      case Type::kStroke: {
        // One stroke in its normal form, or "" (take the shortcut away). Whether
        // it may be used is the app's call (settings_edit::CheckShortcut).
        if (!settings_edit::ValidStrokeForm(v)) return Refuse("not a key combination");
        m.text = v;
        break;
      }
      case Type::kSettingsSection:
        if (v != "general" && v != "blocking" && v != "privacy" && v != "websites" && v != "tabs" && v != "sidebar" &&
            v != "memory" && v != "extensions" && v != "shortcuts" && v != "updates") {
          return Refuse("not a settings section");
        }
        m.text = v;
        break;
      case Type::kSettingList:
        if (!settings_edit::IsListSetting(v)) return Refuse("not a settings list");
        m.target = v;
        break;
      case Type::kPhase:
        if (v != "start" && v != "move" && v != "end") {
          return Refuse(std::string("'") + f.key + "' is not a drag phase");
        }
        m.text = v;
        break;
      case Type::kUuid: {
        std::string upper;
        if (v.size() != 36 || !ParseUuid(v, &upper)) {
          return Refuse(std::string("'") + f.key + "' is not an id");
        }
        m.id = upper;
        break;
      }
      case Type::kText:
        if (!TextOk(v)) {
          return Refuse(std::string("'") + f.key + "' too long or has control characters");
        }
        m.text = v;
        break;
      case Type::kPassword:
        if (v.size() > kMaxShortTextBytes || !TextOk(v)) return Refuse("bad password field");
        m.extra = v;
        break;
      case Type::kShortText:
        if (v.size() > kMaxShortTextBytes || !TextOk(v)) {
          return Refuse(std::string("'") + f.key + "' too long or has control characters");
        }
        m.text = v;
        break;
      case Type::kImportSource:
        if (!importer::FindSource(v)) {
          return Refuse(std::string("'") + f.key + "' is not an import source");
        }
        m.text = v;
        break;
      case Type::kSection:
        if (v != "downloads" && v != "history" && v != "archive") {
          return Refuse(std::string("'") + f.key + "' is not a Library section");
        }
        m.text = v;
        break;
    }
  }
  if (m.kind == Kind::kSettingsNumber && !settings_edit::NumberInRange(m.text, m.value)) {
    return Refuse("number out of range");
  }
  ParseResult r;
  r.message = std::move(m);
  return r;
}

std::vector<std::string> Names() {
  std::vector<std::string> out;
  for (const Schema& s : Schemas()) {
    out.push_back(s.name);
  }
  out.push_back("sidebar.action");
  return out;
}

std::string SidebarStateJson(const SidebarState& s) {
  Json rows = Json::array();
  for (const SidebarRow& r : s.rows) {
    rows.push_back({{"kind", KindName(r.kind)},
                    {"id", r.item_id},
                    {"target", r.target_id},
                    {"title", r.title},
                    {"depth", r.depth}, {"parent",r.parent_id}, {"index",r.index},
                    {"expanded",r.expanded}, {"section",r.section}, {"panes", r.panes},
                    {"asleep", r.asleep}, {"loading", r.loading}, {"host", r.host},
                    {"pinned", r.pinned}, {"favorite", r.favorite}, {"loaded", r.loaded},
                    {"onScreen", r.on_screen}, {"canSleep", r.can_sleep},
                    {"canCopy", r.can_copy}, {"canDuplicate", r.can_duplicate},
                    {"canSplit", r.can_split}, {"pinnedUrlDiffers", r.pinned_url_differs},
                    {"otherLoaded", r.other_loaded}, {"stacked", r.stacked},
                    {"paneTitles", r.pane_titles}});
  }
  Json colors = Json::array();
  for (const std::string& c : s.colors) {
    int rgb[3];
    if (ParseHex(c, rgb)) {
      colors.push_back(c);
    }
  }
  Json address = {{"text", s.address.text ? Json(*s.address.text) : Json(nullptr)},
                  {"full", s.full_url},
                  {"notSecure", s.address.not_secure_lock},
                  {"bundled", s.address.is_bundled},
                  {"canCopy", s.address.can_copy},
                  {"copyShortcut", s.copy_shortcut}};
  Json out = {{"space",
               {{"title", s.space_title},
                {"private", s.is_private},
                {"colors", colors},
                {"background", s.background}}},
              {"rows", rows},
              {"selected", s.selected_id},
              {"address", address},
              {"nav",
               {{"back", s.can_go_back},
                {"forward", s.can_go_forward},
                {"reload", s.can_reload},
                {"loading", s.loading}}}};
  Json spaces = Json::array();
  for (const Space& sp : s.spaces) {
    auto info_it = s.space_info.find(sp.id);
    const bool has_live = info_it != s.space_info.end() && info_it->second.has_live_tabs;
    const size_t tab_count = info_it != s.space_info.end() ? info_it->second.tab_count : 0;
    spaces.push_back({{"id", sp.id},
                      {"name", sp.name},
                      {"icon", sp.icon},
                      {"separateLogins", sp.profile_id.has_value()},
                      {"hasLiveTabs", has_live},
                      {"tabCount", tab_count}});
  }
#if defined(__linux__)
  out["windowControls"] = true;
#endif
  out["spaces"] = spaces; out["currentSpace"] = s.current_space; out["sidebarMode"] = s.sidebar_mode;
  out["selectedCanSplit"] = s.selected_can_split;
  out["settings"] = {{"sidebarHoverEdgeWidth",s.reveal_width},{"sidebarOvershootReach",s.overshoot},
    {"sidebarHideDelay",s.hide_delay},{"sidebarAnimationDuration",s.slide_speed},{"nativeHover",s.native_hover},{"sidebarWidth",s.width}};
  out["theme"] = {{"colors",s.theme.colors},{"angle",s.theme.angle},{"intensity",s.theme.intensity},
    {"grain",GrainAmount(s.theme)},{"brightness",s.theme.brightness.value_or(0)},
    {"separateLogins",false}};
  for (bool dark : {false,true}) {
    Json stops=Json::array(), locations=Json::array();
    auto gradient=GradientStops(s.theme,dark);
    for (size_t i=0;i<gradient.size();++i) {
      const auto& c=gradient[i]; stops.push_back({{"r",c.r},{"g",c.g},{"b",c.b},{"a",1}});
      locations.push_back(static_cast<double>(i)/15);
    }
    out["theme"][dark?"dark":"light"]={{"stops",stops},{"locations",locations},{"grain",GrainAmount(s.theme)}};
  }
  for (const Space& sp : s.spaces) if (sp.id == s.current_space)
    out["theme"]["separateLogins"] = sp.profile_id.has_value();
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string SidebarBackdropJson(bool window_space, int window_width, int window_height,
                                int x, int y, int card_top, int card_bottom, int card_radius) {
  Json out = {{"space", window_space ? "window" : "own"},
              {"window", {{"width", window_width}, {"height", window_height}}},
              {"origin", {{"x", x}, {"y", y}}},
              {"card", {{"top", card_top}, {"bottom", card_bottom}, {"radius", card_radius}}}};
  return out.dump();
}

std::string FocusAddressJson(bool new_tab, const std::string& full_url) {
  Json out = {{"newTab", new_tab}, {"full", full_url}};
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

namespace {
Json ValidColors(const std::vector<std::string>& colors) {
  Json out = Json::array();
  for (const std::string& c : colors) {
    int rgb[3];
    if (ParseHex(c, rgb)) out.push_back(c);
  }
  return out;
}
std::string Dump(const Json& j) {
  return j.dump(-1, ' ', false, Json::error_handler_t::replace);
}
}  // namespace

std::string CommandBarShowJson(const std::string& mode, const std::string& text,
                               bool is_private,
                               const std::vector<std::string>& colors,
                               const std::string& background) {
  return Dump({{"mode", mode == "edit" ? "edit" : "new"}, {"text", text},
               {"private", is_private}, {"colors", ValidColors(colors)},
               {"background", background}});
}

std::string ImportStateJson(const ImportState& s) {
  auto source = [](const ImportSourceRow& r) {
    return Json{{"id", r.id}, {"name", r.name}, {"kind", r.kind}, {"icon", r.icon}, {"found", r.found}};
  };
  Json sources = Json::array();
  for (const ImportSourceRow& r : s.sources) sources.push_back(source(r));
  Json entries = Json::array();
  for (const ImportEntryRow& e : s.entries) {
    entries.push_back({{"id", e.id}, {"title", e.title}, {"detail", e.detail}, {"checked", e.checked}});
  }
  return Dump({{"step", s.step}, {"private", s.is_private}, {"colors", ValidColors(s.colors)},
               {"background", s.background}, {"sources", sources}, {"chosen", source(s.chosen)},
               {"entries", entries}, {"summary", s.summary}, {"detail", s.detail},
               {"message", s.message}, {"note", s.note}, {"wash", ValidColors(s.wash)}});
}

std::string FindShowJson(bool is_private, const std::vector<std::string>& colors,
                         const std::string& background, const std::string& text) {
  return Dump({{"private", is_private}, {"colors", ValidColors(colors)},
               {"background", background}, {"text", text}});
}

std::string FindResultJson(int active, int total, const std::string& label) {
  return Dump({{"active", active}, {"total", total}, {"label", label}});
}

std::string FindCountText(bool query_empty, int active, int total) {
  if (query_empty) return std::string();
  if (total <= 0) return "No matches";
  if (active >= 1 && active <= total) {
    return std::to_string(active) + " of " + std::to_string(total);
  }
  return total == 1 ? std::string("1 match") : std::to_string(total) + " matches";
}

std::string SplitStateJson(const SplitState& s) {
  return Dump({{"stacked", s.stacked}, {"private", s.is_private}, {"background", s.background},
               {"value", s.value}, {"min", s.min}, {"max", s.max}});
}

namespace {
std::string Base64(const std::string& in) {
  static const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const unsigned v = (static_cast<unsigned char>(in[i]) << 16) |
                       (static_cast<unsigned char>(in[i + 1]) << 8) | static_cast<unsigned char>(in[i + 2]);
    out += kAlphabet[(v >> 18) & 63]; out += kAlphabet[(v >> 12) & 63];
    out += kAlphabet[(v >> 6) & 63]; out += kAlphabet[v & 63];
  }
  if (i < in.size()) {
    unsigned v = static_cast<unsigned char>(in[i]) << 16;
    if (i + 1 < in.size()) v |= static_cast<unsigned char>(in[i + 1]) << 8;
    out += kAlphabet[(v >> 18) & 63]; out += kAlphabet[(v >> 12) & 63];
    out += i + 1 < in.size() ? kAlphabet[(v >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}
}  // namespace

std::string IconsJson(bool reset, const std::map<std::string, std::string>& png_by_host) {
  Json icons = Json::object();
  for (const auto& [host, png] : png_by_host) {
    if (!FaviconStore::ValidHost(host) || png.size() > FaviconStore::kMaxBytes || png.size() < 8 ||
        png.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) != 0) {
      continue;
    }
    icons[host] = "data:image/png;base64," + Base64(png);
  }
  return Dump({{"reset", reset}, {"icons", icons}});
}

std::string MediaStateJson(const MediaPlayerState& s) {
  return Dump({{"shown", s.shown}, {"playing", s.playing}, {"muted", s.muted},
               {"title", s.shown ? s.title : std::string()}, {"host", s.shown ? s.host : std::string()},
               {"site", s.shown ? s.site : std::string()}});
}

std::string PeekStateJson(const PeekState& s) {
  const std::string mode = s.mode == "mini" || s.mode == "popup" ? s.mode : "peek";
  return Dump({{"mode", mode},
               {"host", s.host},
               {"title", s.title}, {"secure", s.secure}, {"loading", s.loading},
               {"split", s.split}, {"private", s.is_private},
               {"colors", ValidColors(s.colors)}, {"background", s.background}});
}

std::string CommandBarResultsJson(const std::string& text,
                                  const std::vector<SuggestResult>& results) {
  Json rows = Json::array();
  for (const SuggestResult& r : results) {
    rows.push_back({{"key", r.key}, {"kind", r.kind}, {"title", r.title},
                    {"subtitle", r.subtitle}, {"hint", r.hint}, {"host", r.host}});
  }
  return Dump({{"text", text}, {"results", rows}});
}

std::string SwitcherShowJson(const std::vector<SwitcherTab>& tabs,
                             const std::string& selected_id,
                             const std::string& modifier, bool is_private,
                             const std::vector<std::string>& colors,
                             const std::string& background) {
  Json rows = Json::array();
  for (const SwitcherTab& t : tabs) {
    rows.push_back({{"id", t.id}, {"title", t.title}, {"host", t.host}});
  }
  return Dump({{"tabs", rows}, {"selected", selected_id},
               {"modifier", modifier}, {"private", is_private},
               {"colors", ValidColors(colors)}, {"background", background}});
}

std::string LibraryHistoryJson(const std::vector<LibraryHistoryRow>& rows,
                               const std::string& query, size_t total,
                               const std::string& message) {
  Json list = Json::array();
  for (const LibraryHistoryRow& r : rows) {
    list.push_back({{"id", r.id}, {"title", r.title}, {"url", r.url},
                    {"site", r.site}, {"group", r.group}, {"last", r.last},
                    {"visits", r.visits}});
  }
  return Dump({{"rows", list}, {"query", query}, {"total", total},
               {"message", message}});
}

namespace {
Json DownloadRowJson(const LibraryDownloadRow& r) {
  return {{"id", r.id}, {"name", r.name}, {"state", r.state},
          {"fraction", r.fraction}, {"received", r.received},
          {"total", r.total}, {"finished", r.finished}, {"group", r.group},
          {"canOpen", r.can_open}};
}
}  // namespace

std::string LibraryDownloadsJson(const std::vector<LibraryDownloadRow>& rows,
                                 const std::string& message) {
  Json list = Json::array();
  for (const LibraryDownloadRow& r : rows) list.push_back(DownloadRowJson(r));
  return Dump({{"rows", list}, {"message", message}});
}

std::string DownloadsStateJson(int running, double fraction,
                               const std::vector<LibraryDownloadRow>& rows) {
  Json list = Json::array();
  for (const LibraryDownloadRow& r : rows) list.push_back(DownloadRowJson(r));
  return Dump({{"running", running}, {"fraction", fraction}, {"rows", list}});
}

std::string SurroundColor(const std::vector<std::string>& colors,
                          bool is_private) {
  if (is_private) {
    return "#26232E";
  }
  int rgb[3] = {0xB9, 0xB2, 0xE8};  // lavender when a space has no colour
  if (!colors.empty()) {
    int parsed[3];
    if (ParseHex(colors.back(), parsed)) {
      rgb[0] = parsed[0];
      rgb[1] = parsed[1];
      rgb[2] = parsed[2];
    }
  }
  // 30 % of the colour over a near-white base (#F7F5FA).
  const int base[3] = {0xF7, 0xF5, 0xFA};
  char buf[8];
  int mixed[3];
  for (int i = 0; i < 3; ++i) {
    mixed[i] = (rgb[i] * 30 + base[i] * 70 + 50) / 100;
  }
  std::snprintf(buf, sizeof buf, "#%02X%02X%02X", mixed[0], mixed[1], mixed[2]);
  return buf;
}

std::string JsonQuote(const std::string& text) {
  return Json(text).dump(-1, ' ', false, Json::error_handler_t::replace);
}

}  // namespace birch::core::ui_channel
