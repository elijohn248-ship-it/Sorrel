// The UI-only channel's message list (owner-approved exception to AGENTS.md
// rule 4, 2026-11-25; limits in CLAUDE.md ▸ Chromium edition ▸ UI host).
// Engine-free: engine/ checks WHO sent a message (only a UI browser's main
// frame on its own birch-ui:// page); this file checks WHAT was sent. Every
// message from a UI page is a fixed name plus one JSON object whose keys and
// types are listed here; anything else is refused. No message runs script,
// touches files or returns page content.
//
// App -> UI data is built here too, as JSON (never as JavaScript source).
//
// Owner: shared. Wave-3 agents add their own names (one line in kSchemas in
// ui_channel.cc, a Kind and a field if needed) and say so in their handoff.
#ifndef BIRCH_CORE_UI_CHANNEL_H_
#define BIRCH_CORE_UI_CHANNEL_H_

#include <optional>
#include <map>
#include <string>
#include <vector>

#include "core/site.h"
#include "core/store.h"
#include "core/suggest.h"

namespace birch::core::ui_channel {

// Hard limits, checked before parsing.
constexpr size_t kMaxNameBytes = 40;
constexpr size_t kMaxArgsBytes = 16 * 1024;
constexpr size_t kMaxTextBytes = 4096;
constexpr size_t kMaxShortTextBytes = 256;  // history.search

// UI -> app.
enum class Kind {
  kUpdateCheck, kUpdateInstall, kUpdateAutomatic,
  kSidebarAction,   // sidebar.action: typed sidebar operation
  kUiReady,         // ui.ready        {}
  kTabSelect,       // tab.select      {id: uuid}
  kTabClose,        // tab.close       {id: uuid}
  kTabNew,          // tab.new         {}            (the "+ New Tab" row)
  kNavBack,         // nav.back        {}
  kNavForward,      // nav.forward     {}
  kNavReload,       // nav.reload      {}
  kAddressSubmit,   // address.submit  {text: string}
  kAddressCancel,   // address.cancel  {}            (Escape: back to the page)
  kAddressBlur,     // address.blur    {}            (focus left the field)
  kAskAnswer,       // ask.answer      {id: uuid, allow: bool, silence: bool, text}
  kAskSignIn,         // ask.signin {id, text, password}      a website's sign-in (HTTP Basic, Digest, NTLM)
  kSiteBlockSet,    // siteblock.set   {id: uuid, enabled: bool}  (tab shown; enabled = blocking on)
  kClearRun,        // clear.run       {range: text, history, siteData, cache: bool}
  kClearForget,     // clear.forget    {id: uuid}                 (tab shown: Forget This Site)
  kSiteForget,      // site.forget     {site}                     confirm Forget This Site for active tab's site
  kWebsiteDataList,   // websitedata.list   {}                   list sites with stored data (normal profiles)
  kWebsiteDataRemove, // websitedata.remove {site}                 remove cookies and site storage for one site
  // The site panel and blocked pop-ups (owner-approved 2026-12-06; names are lowercase, as the channel requires: popup.openall, popup.allowsite, popup.setsite; PARITY row
  // 2026-12-04). Ids are rows the app made for the blocked pop-ups it last
  // showed (never an address); the app acts on the selected tab it showed.
  kSitePanelOpen,   // sitepanel.open  {}                    site button or right-click on the address box
  kPopupOpen,       // popup.open      {id: uuid}            one blocked pop-up as a new tab
  kPopupOpenAll,    // popup.openall   {}
  kPopupAllowSite,  // popup.allowsite {site}                Always Allow: add the site, open them (::text)
  kPopupSetSite,    // popup.setsite   {site, allowed}       the panel's switch (::text, ::enabled)
  kUbolOpen,        // ubol.open       {id: uuid}                 (tab shown: open uBOL's settings page in a new tab)
  // The Library's Downloads and History sections (wave 3, agent 8). Ids are
  // row ids the app made for what it last showed (never an address, a file
  // name or a path); the app looks the real thing up in its own records.
  kLibraryShow,      // library.show     {section: downloads|history|archive}
  kHistorySearch,    // history.search   {text ≤ 256}  History section's search box
  kHistoryRemove,    // history.remove   {id: uuid}    × on a history row
  kHistoryForget,    // history.forget   {id: uuid}    Forget This Site for a row
  kDownloadOpen,     // download.open    {id: uuid}
  kDownloadShow,     // download.show    {id: uuid}    show in the file manager
  kDownloadRemove,   // download.remove  {id: uuid}    off the list (file stays)
  // The command bar page (wave 3, agent 6). The host acts only on rows it
  // sent (keys) and tabs it shows (ids); none of these carries a path or script.
  kCommandBarQuery,   // commandbar.query   {text}  typed text: send the rows
  kCommandBarSubmit,  // commandbar.submit  {text}  Return with no row chosen
  kCommandBarPick,    // commandbar.pick    {key}   Return/click on a row sent
  kCommandBarCancel,  // commandbar.cancel  {}      Escape or focus left
  kSwitcherRelease,   // switcher.release   {}      the modifier came up
  kSwitcherPick,      // switcher.pick      {id}    a tile was clicked
  kSwitcherCancel,    // switcher.cancel    {}      Escape
  // Peek and mini windows (prompt 8 part 2). No addresses, ids or paths: the
  // window acts on the one preview (or mini page) it is showing.
  kPeekClose,         // peek.close   {}  the x button
  kPeekExpand,        // peek.expand  {}  open the preview as a tab
  kPeekSplit,         // peek.split   {}  open it beside the tab (split view hook)
  kMiniExpand,        // mini.expand  {}  "Open in Aureo" on a mini window
  // The sidebar media player (owner-approved 2026-12-05). No ids or values
  // from the page: the window acts on the one source tab it shows.
  kMediaToggle,       // media.toggle {}               play or pause
  kMediaMute,         // media.mute   {}               mute or unmute the tab
  kMediaSeek,         // media.seek   {forward: bool}  15 s forward or back
  kMediaSelect,       // media.select {}               show the source tab
  // A History row in the Library: opens that page in a new tab. Ids only;
  // the window looks the address up in the rows it sent.
  kHistoryOpen,       // history.open {id: uuid}
  // A split view divider's own page: how far the pointer has travelled.
  kSplitDrag,         // split.drag   {phase: start|move|end, delta: number}  (Message::text, ::value)
  // The display's frames as the sidebar page draws them, only while the app
  // slides the sidebar natively and asked for them (motion.frames).
  kMotionFrame,       // motion.frame {run, at}  the slide's number, ms since its first frame (::index, ::value)
  // Find on page (the floating bar's own page). The query is typed text
  // (Message::text, <= 256 bytes, no control characters); nothing else travels.
  kFindQuery,         // find.query    {text}  a new or edited query ("" clears)
  kFindNext,          // find.next     {}      Enter
  kFindPrevious,      // find.previous {}      Shift+Enter
  kFindClose,         // find.close    {}      Esc or Done
  // Import from Another Browser (the card's own page). Ids and choices only:
  // never a path or an address. The file a person picks comes from a native
  // dialog the app opens itself.
  kImportSource,      // import.source {source: arc|chrome|chromium|brave|edge|vivaldi|helium|html}  (Message::text)
  kImportToggle,      // import.toggle {id: uuid}  tick or untick a row the app sent
  kImportRun,         // import.run    {}          Import what is ticked
  kImportBack,        // import.back   {}          back to the list of browsers
  kImportClose,       // import.close  {}          Esc, Done or Cancel
  // The Settings window's own page. Each change names a known setting and
  // carries a typed value in its range (core/settings_edit); no address, path
  // or script travels, except the search engine's address template, which is
  // checked (https only, holds %s, length) and only ever filled with typed text.
  kSettingsBool,      // settings.bool   {setting, enabled}   (Message::text, ::enabled)
  kSettingsNumber,    // settings.number {setting, value}     (Message::text, ::value)
  kSettingsFallback,  // settings.fallback {name}   Backup browser (Message::text = name)
  kSettingsSearch,    // settings.search {name, template}     (Message::target = name, ::text = template)
  kSettingsUnblock,   // settings.blocked.remove {site}       blocking back on for a site (::text)
  kSettingsClose,     // settings.close  {}
  kSettingsClear,     // settings.clear  {}   open Clear Browsing Data
  kSettingsImport,    // settings.import {}   open Import from Another Browser
  kSettingsUbol,      // settings.ubol   {}   open uBlock Origin Lite's settings page
  kSettingsFreeMemory,  // settings.freememory {}  Free Up Memory
  kSettingsSection,   // settings.section {section: general|privacy|websites|tabs|sidebar|memory|extensions|shortcuts|updates}  (::text)
  kSettingsZoomReset,   // settings.zoom.resetall {}   every site back to the default zoom
  kSettingsListAdd,     // settings.list.add    {list, site}  (::target = a list from a fixed set, ::text = a site key)
  kSettingsListRemove,  // settings.list.remove {list, site}
  kSettingsHistory,     // settings.history {}       open the history (Library)
  kSettingsEmptyCache,  // settings.cache.empty {}   empty the HTTP cache
  kSettingsDefaultBrowser,  // settings.defaultbrowser {} open OS default-browser setting
  kShortcutSet,       // shortcut.set    {command, stroke}    (::target = command id, ::text = one stroke or "")
  kShortcutReset,     // shortcut.reset  {command}            (::target)
  kShortcutResetAll,  // shortcut.resetall {}
  kShortcutRecord,    // shortcut.record {enabled}            the page is (not) recording a key press
  // Sidebar pill Copy Link button and browser-side clipboard copy helper.
  kTabCopyUrl,        // tab.copyurl     {}                   copy the active page's committed URL
  kClipboardReady,    // clipboard.ready {}                   off-screen readonly field is selected for Copy()
};

struct Message {
  Kind kind = Kind::kUiReady;
  std::string name;
  std::string id;    // tab.select / tab.close: an item id, uppercase UUID
  std::string text;  // address.submit
  std::string action, target, extra;  // ask.signin: |extra| is the password
  size_t index = 0;
  double value = 0;
  bool enabled = false;
  bool silence = false;  // ask.answer: "Don't let this page show more dialogs"
  bool history = false, site_data = false, cache = false;  // clear.run (range in |text|)
};

struct ParseResult {
  std::optional<Message> message;
  std::string error;  // why it was refused (for the log; no argument values)
};

// Validates one message from a UI page. |args_json| must be a JSON object
// with exactly the keys the name allows, each of the right type and size.
ParseResult Parse(const std::string& name, const std::string& args_json);

// Every accepted name, in order (tests, docs).
std::vector<std::string> Names();

// ---- app -> UI ---------------------------------------------------------------------------

// What the sidebar shows. Only what is on screen: titles, ids, the address
// box text (real origin) and the selected tab's full address for editing.
struct SidebarSpaceInfo {
  bool has_live_tabs = false;
  size_t tab_count = 0;
};

struct SidebarState {
  std::string space_title;
  std::vector<Space> spaces;
  std::map<std::string, SidebarSpaceInfo> space_info;
  std::string current_space, sidebar_mode = "pinned";
  Theme theme;
  bool native_hover = false;
  int width = 250;  // the panel's width; the view may be narrower while it slides
  double reveal_width = 14, overshoot = 90, hide_delay = .12, slide_speed = .2;
  bool is_private = false;
  std::vector<std::string> colors;  // the space's "#RRGGBB" colours
  std::string background;           // "#RRGGBB": the page card's surround
  std::vector<SidebarRow> rows;
  std::string selected_id;
  AddressBox address;
  std::string full_url;       // the selected tab's address, for editing
  std::string copy_shortcut;  // e.g. "Ctrl+Shift+C", empty when unbound
  bool can_go_back = false;
  bool can_go_forward = false;
  bool can_reload = false;
  bool loading = false;
  bool selected_can_split = false;
};
// {"space":{…},"rows":[…],"selected":…,"address":{…},"nav":{…}}
std::string SidebarStateJson(const SidebarState& state);
// The sidebar page's place on the window's backdrop (ui/backdrop.h):
// {"space":"window"|"own","window":{"width","height"},"origin":{"x","y"}}.
// "window": the page paints the window-wide gradient, its own top left at
// |x|, |y| in the window (pinned, or hidden to its edge strip). "own": it
// paints the gradient over its own box, as the Mac's floating sidebar does
// (peeking, or sliding). "card":{"top","bottom","radius"}: the page card's
// top and bottom edges in the window and its corner radius; in window space
// the page draws the card's 0.5 pt line along its right edge, which the
// card's left edge meets. Points; numbers only.
std::string SidebarBackdropJson(bool window_space, int window_width, int window_height,
                                int x, int y, int card_top = 0, int card_bottom = 0,
                                int card_radius = 0);
// {"newTab":bool,"full":"…"}: put the keyboard in the address field.
std::string FocusAddressJson(bool new_tab, const std::string& full_url);

// ---- command bar and Control+Tab switcher (app -> UI) -----------------------------------
struct SwitcherTab {
  std::string id, title, host;
};
// {"mode":"new"|"edit","text":…,"private":bool,"colors":[…],"background":"#RRGGBB"}
std::string CommandBarShowJson(const std::string& mode, const std::string& text,
                               bool is_private,
                               const std::vector<std::string>& colors,
                               const std::string& background);
// {"text":…,"results":[{"key","kind","title","subtitle","hint","host"}…]};
// the page never sees URLs or ids, only what it draws (and a tab or history
// row's host, for its icon).
std::string CommandBarResultsJson(const std::string& text,
                                  const std::vector<SuggestResult>& results);
// {"tabs":[{"id","title","host"}…],"selected":id,"modifier":"Control",…}
std::string SwitcherShowJson(const std::vector<SwitcherTab>& tabs,
                             const std::string& selected_id,
                             const std::string& modifier, bool is_private,
                             const std::vector<std::string>& colors,
                             const std::string& background);

// ---- a split view's divider (app -> UI) ----------------------------------------------------
// {"stacked":bool,"private":bool,"background":"#RRGGBB"}: which way the divider
// runs and the colour of the gap it sits in.
struct SplitState {
  bool stacked = false, is_private = false;
  std::string background;
  // For assistive technology: the first pane's share of the two panes beside
  // this divider, and its limits, in percent.
  double value = 50, min = 0, max = 100;
};
std::string SplitStateJson(const SplitState& state);

// ---- Peek and mini window header (app -> UI) --------------------------------------------
// {"mode":"peek"|"mini"|"popup","host":…,"title":…,"secure":bool,"loading":bool,
//  "split":bool,"private":bool,"colors":[…],"background":"#RRGGBB"}; the page
// shows host and title as text. |host| is the real address-box text.
struct PeekState {
  std::string mode = "peek", host, title;
  bool secure = true, loading = false, split = false, is_private = false;
  // "private" mode only: the strip draws the Linux caption buttons.
  bool window_controls = false;
  std::vector<std::string> colors;
  std::string background;
};
std::string PeekStateJson(const PeekState& state);

// ---- Site icons (app -> UI: the sidebar, never in a private window) ---------------------------
// {"reset":bool,"icons":{"host":"data:image/png;base64,…"}}: PNG bytes from
// core::FaviconStore (re-encoded by Chromium, at most 64 KiB). Hosts that are
// not core::FaviconStore::ValidHost and bytes that are not a PNG are left out.
std::string IconsJson(bool reset, const std::map<std::string, std::string>& png_by_host);

// ---- The sidebar media player (app -> UI) -----------------------------------------------------
// {"shown":bool,"title":…,"host":…,"site":…,"playing":bool,"muted":bool}:
// the source tab's title and address-box host as text, never its address.
struct MediaPlayerState {
  bool shown = false, playing = false, muted = false;
  std::string title, host, site;
};
std::string MediaStateJson(const MediaPlayerState& state);

// ---- Find on page (app -> UI) ---------------------------------------------------------------
// {"private":bool,"colors":[…],"background":"#RRGGBB","text":…}: the bar slides
// up with |text| (the last query of this window, "" at first) in the field.
std::string FindShowJson(bool is_private, const std::vector<std::string>& colors,
                         const std::string& background, const std::string& text);
// {"active":n,"total":n,"label":…}: what Chromium reported, and the words
// the bar shows ("3 of 12", "No matches", "" for an empty query).
std::string FindResultJson(int active, int total, const std::string& label);
// The count line for a query: "" when |query_empty|, "No matches" for no
// match, "n of N" once Chromium has said which match is current, else
// "N matches" (or "1 match").
std::string FindCountText(bool query_empty, int active, int total);

// ---- Import from Another Browser (app -> UI) ----------------------------------------------
struct ImportSourceRow {
  std::string id, name, kind, icon;  // kind: arc, chromium or html
  bool found = false;                // a Chromium-family browser with bookmarks on this computer
};
struct ImportEntryRow {
  std::string id, title, detail;  // per-snapshot id (a UUID); never an address
  bool checked = true;
};
struct ImportState {
  std::string step = "pick";  // pick, choose, working, done, error
  bool is_private = false;
  std::vector<std::string> colors;
  std::string background;
  std::vector<ImportSourceRow> sources;
  ImportSourceRow chosen;           // choose, done and error steps
  std::vector<ImportEntryRow> entries;
  std::string summary;              // done: "12 pinned tabs, 3 folders, 2 spaces"
  std::string detail;               // done: "4 were already there."
  std::string message;              // error or status sentence
  std::string note;                 // "History is not imported yet. ..."
  std::vector<std::string> wash;    // done: the new space's colours ("#RRGGBB"), if known
};
// {"step","private","colors","background","sources":[…],"chosen":{…},"entries":[…],"summary","detail","message","note"}
std::string ImportStateJson(const ImportState& state);

// ---- Library (app -> UI) ----------------------------------------------------------------
// Only text the page puts in with textContent; row ids are per-snapshot UUIDs.
struct LibraryHistoryRow {
  std::string id, title, url, site, group;  // group: Today, Yesterday, ...
  int64_t last = 0;
  int64_t visits = 0;
};
// {"rows":[{id,title,url,site,group,last,visits}…],"query":…,"total":N,"message":…}
std::string LibraryHistoryJson(const std::vector<LibraryHistoryRow>& rows,
                               const std::string& query, size_t total,
                               const std::string& message);
struct LibraryDownloadRow {
  std::string id, name;
  std::string state;  // running, done, failed, missing
  double fraction = 0;  // 0..1; running with an unknown size: -1
  int64_t received = 0, total = 0, finished = 0;
  std::string group;
  bool can_open = false;  // finished and still where Aureo saved it
};
// {"rows":[…],"message":…}
std::string LibraryDownloadsJson(const std::vector<LibraryDownloadRow>& rows,
                                 const std::string& message);
// The sidebar's progress ring and strip: {"running":N,"fraction":x|-1,
// "rows":[{id,name,state,fraction}…]} (running ones plus just-finished).
std::string DownloadsStateJson(int running, double fraction,
                               const std::vector<LibraryDownloadRow>& rows);

// The window colour around the page card for |colors| (a light tint of the
// space's last colour; private windows are dark). Shared by the sidebar's
// gradient (its right edge) and the native panel behind the page.
std::string SurroundColor(const std::vector<std::string>& colors,
                          bool is_private);

// A JSON string literal for |text| (tests build fixed DevTools expressions
// with it; app code never builds script).
std::string JsonQuote(const std::string& text);

}  // namespace birch::core::ui_channel

#endif  // BIRCH_CORE_UI_CHANNEL_H_
