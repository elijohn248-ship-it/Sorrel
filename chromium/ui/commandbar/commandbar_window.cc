// MainWindow's side of the command bar, the shortcut registry and Control+Tab
// (wave 3, agent 6): opening and placing the bar, turning accelerators into
// commands through core::Keybindings, the tab cycle and its switcher. Kept
// out of main_window.cc so that file's diff stays small.
#include <algorithm>
#include <cmath>
#include <string_view>
#include <chrono>
#include <cstdlib>
#include <map>
#include <functional>
#include <set>

#include "core/archive_history.h"
#include "core/bangs.h"
#include "core/codec.h"
#include "core/commands.h"
#include "core/keybindings.h"
#include "core/typed_url.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

namespace {

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void ReadKeysFromDisk(core::Keybindings* kb) {
  const std::string dir = platform::ProfileDir();
  core::MakeDirectories(dir);
  // The reference copy of the defaults, rewritten at every launch; the
  // person's own file is created empty once and never rewritten.
  core::WriteFileAtomic(core::JoinPath(dir, "keybindings.default.json"), kb->DefaultsFileText());
  const std::string user_path = core::JoinPath(dir, "keybindings.json");
  std::string text;
  if (!core::FileExists(user_path)) {
    core::WriteFileAtomic(user_path, core::Keybindings::kEmptyUserFile);
    text = core::Keybindings::kEmptyUserFile;
  } else {
    core::ReadFileUtf8Path(user_path, &text);
  }
  kb->Reload(text);
}

void ReadBangsFromDisk(core::Bangs* bangs) {
  bangs->Clear();
  std::string text;
  if (core::ReadFileUtf8Path(core::JoinPath(platform::ExecutableDir(), "bangs.json"), &text)) {
    bangs->Ingest(text);
  }
  const std::string custom = core::JoinPath(platform::ProfileDir(), "bangs.json");
  if (!core::FileExists(custom)) {
    core::MakeDirectories(platform::ProfileDir());
    core::WriteFileAtomic(custom, "[\n]\n");
  } else if (core::ReadFileUtf8Path(custom, &text)) {
    bangs->Ingest(text);  // the person's bangs win over the bundled list
  }
}

core::Keybindings& Keys() {
  static core::Keybindings kb(core::Keybindings::PcDefaults());
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    ReadKeysFromDisk(&kb);
  }
  return kb;
}

core::Bangs& BangTable() {
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    ReadBangsFromDisk(&core::SharedBangs());
  }
  return core::SharedBangs();
}

struct Accel {
  int vk;
  bool shift, ctrl, alt;
};

// Windows virtual-key codes (CEF uses them on every OS). Only strokes with
// Ctrl or Alt (or a function key) become accelerators, so typing is never
// swallowed; strokes with `cmd` (the Super key) cannot be registered.
std::vector<Accel> AccelsFor(const std::string& stroke) {
  std::vector<std::string> parts;
  size_t start = 0;
  for (;;) {
    size_t plus = stroke.find('+', start);
    if (plus == std::string::npos) {
      parts.push_back(stroke.substr(start));
      break;
    }
    parts.push_back(stroke.substr(start, plus - start));
    start = plus + 1;
  }
  if (core::EndsWith(stroke, "++")) {  // "ctrl++": the plus key itself
    parts.pop_back();
    parts.back() = "+";
  }
  if (parts.size() < 2 && stroke.find('+') != std::string::npos) {
    return {};
  }
  std::string key = parts.back();
  bool shift = false, ctrl = false, alt = false;
  for (size_t i = 0; i + 1 < parts.size(); ++i) {
    if (parts[i] == "shift") shift = true;
    else if (parts[i] == "ctrl") ctrl = true;
    else if (parts[i] == "alt") alt = true;
    else return {};  // cmd / empty
  }
  static const std::map<std::string, int> named = {
      {"tab", 0x09}, {"enter", 0x0D}, {"escape", 0x1B}, {"space", 0x20},
      {"left", 0x25}, {"up", 0x26}, {"right", 0x27}, {"down", 0x28},
      {"pageup", 0x21}, {"pagedown", 0x22}, {"end", 0x23}, {"home", 0x24},
      {",", 0xBC}, {"-", 0xBD}, {".", 0xBE}, {"=", 0xBB}, {"[", 0xDB},
      {"]", 0xDD}, {"\\", 0xDC}, {";", 0xBA}, {"'", 0xDE}, {"/", 0xBF}, {"`", 0xC0}};
  std::vector<int> vks;
  bool function_key = false;
  if (key == "delete") {
    vks = {0x08, 0x2E};  // Backspace (the Mac's delete) and Delete
  } else if (key == "+") {
    vks = {0x6B};  // the number pad's; the main keyboard's is "=" (0xBB)
  } else if (named.count(key)) {
    vks = {named.at(key)};
  } else if (key.size() == 1 && ((key[0] >= 'a' && key[0] <= 'z') || (key[0] >= '0' && key[0] <= '9'))) {
    vks = {key[0] >= 'a' ? key[0] - 'a' + 0x41 : key[0]};
  } else if (key.size() >= 2 && key[0] == 'f' && key.size() <= 3) {
    int n = std::atoi(key.c_str() + 1);
    if (n < 1 || n > 12) return {};
    vks = {0x70 + n - 1};
    function_key = true;
  } else {
    return {};
  }
  if (!(ctrl || alt || function_key)) {
    return {};
  }
  // The number pad's - and 0 are the same strokes as the main keyboard's.
  // Not with Alt, where Windows types characters by number.
  if (ctrl && !alt) {
    if (key == "-") vks.push_back(0x6D);
    if (key == "0") vks.push_back(0x60);
  }
  std::vector<Accel> out;
  for (int vk : vks) out.push_back({vk, shift, ctrl, alt});
  return out;
}

// What this window can run today (the rest of the Mac's ids belong to
// features other agents are still porting). Listed in the command bar.
const std::set<std::string>& Supported() {
  static const std::set<std::string> ids = [] {
    std::set<std::string> s = {"window.new", "window.close", "private.new", "tab.new",
                               "tab.editURL", "tab.copyURL", "tab.togglePin", "tab.toggleFavorite", "tab.duplicate", "tab.close", "tab.reopen", "tab.reload", "tab.hardReload", "nav.back",
                               "nav.forward", "tab.cycleNext", "tab.cyclePrevious",
                               "tab.next", "tab.previous", "space.next", "space.previous",
                               "sidebar.toggle", "mini.expand", "split.add", "split.separate", "split.removeTab",
                               "split.focusNext", "split.focusPrevious", "split.rotate", "split.swap", "split.peek", "library.archive", "library.open", "library.downloads", "downloads.show", "history.show", "archive.now", "tabs.sleepNow", "tabs.sleepSpace", "config.reload",
                               "find.show", "find.next", "find.previous", "import.browser",
                               "settings.open", "settings.storage", "data.clearRecent", "data.manage", "site.forget",
                               "mini.new", "space.new",
                               "tab.print", "window.show", "config.open", "cache.empty", "blocking.toggleSite",
                               "extensions.manage", "data.clear", "history.clear", "tab.openInFallback",
                               "video.pictureInPicture", "folder.new", "theme.edit",
                               "sidebar.resize", "split.resize", "window.fullscreen", "page.devTools", "page.translate"};
#if defined(__linux__)
    s.insert("updates.check");  // the Linux test updater; Windows has none
#endif
    for (int i = 1; i <= 9; ++i) {
      s.insert("tab.select." + std::to_string(i));
      s.insert("space." + std::to_string(i));
    }
    return s;
  }();
  return ids;
}

void Leaves(const core::Item& item, std::vector<const core::Item*>* out) {
  if (item.IsTab()) {
    out->push_back(&item);
  } else {
    for (const core::Item& c : item.children) Leaves(c, out);
  }
}

}  // namespace

core::Bangs& MainWindow::BangsTable() { return BangTable(); }

std::string MainWindow::ResolveAddress(const std::string& text, const std::string& search_url) {
  return core::Destination(text, search_url, &BangTable());
}

// ---- shortcuts ---------------------------------------------------------------------------

void MainWindow::RegisterShortcuts() {
  if (!window_) return;
  window_->RemoveAllAccelerators();
  accel_strokes_.clear();
  for (const std::string& stroke : Keys().AllStrokes()) {
    for (const Accel& a : AccelsFor(stroke)) {
      int id = kAcceleratorBase + static_cast<int>(accel_strokes_.size());
      accel_strokes_.push_back(stroke);
      window_->SetAccelerator(id, a.vk, a.shift, a.ctrl, a.alt, true);
    }
  }
  SyncEscape();  // RemoveAllAccelerators dropped Esc
}

std::set<std::string> MainWindow::accelerator_strokes() const {
  return std::set<std::string>(accel_strokes_.begin(), accel_strokes_.end());
}

bool MainWindow::HandleStroke(const std::string& stroke) {
  std::string command;
  switch (Keys().OnStroke(stroke, NowMs(), &command)) {
    case core::Keybindings::Dispatch::kPending:
      return true;
    case core::Keybindings::Dispatch::kNone:
      return false;
    case core::Keybindings::Dispatch::kRun:
      break;
  }
  if (command == "tab.cycleNext" || command == "tab.cyclePrevious") {
    cycle_modifier_ = stroke.rfind("ctrl", 0) == 0 ? "Control"
                      : stroke.rfind("alt", 0) == 0 ? "Alt" : "Shift";
  }
  return RunCommand(command, /*physical=*/true);
}

core::Keybindings& MainWindow::SharedKeys() { return Keys(); }

void MainWindow::ReloadKeys(bool read_disk) {
  if (read_disk) ReadKeysFromDisk(&Keys());
  RegisterShortcuts();
  ScheduleSidebarRebuild();
}

void MainWindow::ReloadConfig() {
  ReadKeysFromDisk(&Keys());
  ReadBangsFromDisk(&core::SharedBangs());
  RegisterShortcuts();
  ScheduleSidebarRebuild();
}

// ---- the command bar -----------------------------------------------------------------------

std::string MainWindow::command_bar_mode() const {
  if (!bar_) return "none";
  switch (bar_->mode()) {
    case CommandBarHost::Mode::kNew: return "new";
    case CommandBarHost::Mode::kEdit: return "edit";
    case CommandBarHost::Mode::kSwitcher: return "switcher";
    case CommandBarHost::Mode::kHidden: break;
  }
  return "hidden";
}

engine::UiPage* MainWindow::command_bar_page() const {
  return bar_ ? bar_->page() : nullptr;
}

namespace {
// Room around a see-through bar's panel for its shadow (the Mac's: 30 px
// blur, 10 px down). The page insets its panel by exactly these.
constexpr int kBarGlassX = 28, kBarGlassTop = 16, kBarGlassBottom = 40;
CefRect WithGlass(CefRect r) {
  return CefRect(r.x - kBarGlassX, r.y - kBarGlassTop, r.width + 2 * kBarGlassX,
                 r.height + kBarGlassTop + kBarGlassBottom);
}
}  // namespace

CefRect MainWindow::BarBounds() const {
  CefRect r = BarPanelBounds();
  return bar_ && bar_->glass() && !r.IsEmpty() ? WithGlass(r) : r;
}

CefRect MainWindow::BarPanelBounds() const {
  if (!window_ || !bar_) return CefRect();
  const CefRect win = window_->GetBounds();
  const int w_all = win.width, h_all = win.height;
#if defined(__linux__)
  const int reserved = sidebar_spacer_->GetBounds().width;
#else
  const int width = SidebarWidth();
  const int reserved = sidebar_mode_ == "pinned" ? width : 0;
#endif
  const int rows = static_cast<int>(bar_->row_count());
  constexpr int kNewFieldHeight = 50;
  constexpr int kNewRowHeight = 40;
  constexpr int kNewResultsPadding = 6;
  constexpr int kVisibleRows = 8;
  constexpr int kVerticalMargin = 24;
  switch (bar_->mode()) {
    // The Mac's metrics (CommandBar.swift): centred, a 50 px field and 40 px
    // rows, up to 660 wide; in place, the address box's 34 px field and rows.
    case CommandBarHost::Mode::kNew: {
      const int w = std::clamp(w_all - 60, 1, 660);
      const int full = kNewFieldHeight + kVisibleRows * kNewRowHeight +
                       kNewResultsPadding;
      // Keep the field in one place as results arrive. On short windows move
      // it up so the full list can fit, then let the list scroll if needed.
      const int top = std::max(kVerticalMargin, std::min(
          (h_all - kNewFieldHeight) / 2, h_all - kVerticalMargin - full));
      const int desired = kNewFieldHeight + (rows ?
          std::min(rows, kVisibleRows) * kNewRowHeight + kNewResultsPadding : 0);
      const int available = std::max(kNewFieldHeight, h_all - top - kVerticalMargin);
      return CefRect((w_all - w) / 2, top, w, std::min(desired, available));
    }
    case CommandBarHost::Mode::kEdit: {
      int w = std::clamp(std::max(reserved - 16, 420), 320, std::max(320, w_all - 16));
      // On a short window the list ends above its edge and scrolls.
      int h = std::min(34 + (rows ? rows * 34 + 8 : 0), std::max(34, h_all - 46 - 8));
      return CefRect(8, 46, w, h);
    }
    case CommandBarHost::Mode::kSwitcher: {
      // TabSwitcher.swift: 112 px per tile plus the caption under them.
      int n = static_cast<int>(bar_switcher_count_);
      int w = std::min(std::max(240, n * 112 + 28), std::clamp(w_all - 48, 1, 872));
      return CefRect((w_all - w) / 2, std::max(20, h_all / 2 - 76), w, 152);
    }
    case CommandBarHost::Mode::kHidden:
      break;
  }
  return CefRect();
}

void MainWindow::PlaceBar() {
  if (!bar_overlay_ || !bar_) return;
  if (bar_->mode() == CommandBarHost::Mode::kHidden) {
    if (bar_placed_) LeaveBar();
    else if (!bar_leaving_.running()) bar_overlay_->SetVisible(false);
    bar_height_.Snap(0);
    bar_placed_ = false;
    bar_placed_mode_ = CommandBarHost::Mode::kHidden;
    return;
  }
  bar_leaving_.Cancel();  // opened again before the last one was gone
  CefRect bounds = BarBounds();
  // Opening (or another kind of bar) jumps to its height; later changes of
  // the row count glide: the top edge stays, the height follows a spring.
  const bool glide = bar_placed_ && bar_placed_mode_ == bar_->mode() &&
                     bar_->mode() != CommandBarHost::Mode::kSwitcher;
  if (!glide) {
    bar_height_.Snap(bounds.height);
  } else if (bar_height_.target() != bounds.height) {
    bar_height_.Retarget(bounds.height, [this](double) {
      if (!bar_overlay_ || !bar_ || bar_->mode() == CommandBarHost::Mode::kHidden) return;
      CefRect now = BarBounds();
      now.height = static_cast<int>(std::lround(bar_height_.value()));
      bar_overlay_->SetBounds(now);
    });
  }
  if (bar_height_.running()) bounds.height = static_cast<int>(std::lround(bar_height_.value()));
  bar_overlay_->SetBounds(bounds);
  bar_overlay_->SetVisible(true);
  bar_placed_ = true;
  bar_placed_mode_ = bar_->mode();
}

// The bar and the switcher are closed (mode, keyboard) at once; their picture
// takes the Mac's 130 and 140 ms to go. The page fades what it draws. A
// see-through page needs nothing else; an opaque one (stock CEF) would leave
// an empty card behind, so that folds away under the fade: the bar up to its
// top edge, the switcher to its middle. Reduce Motion: the fade alone.
void MainWindow::LeaveBar() {
  const bool switcher = bar_placed_mode_ == CommandBarHost::Mode::kSwitcher;
  const bool fold = !bar_->glass() && !motion::ReducedMotion();
  const CefRect from = bar_overlay_->GetBounds();
  bar_leaving_.Start(switcher ? motion::kSwitcherCloseMs : motion::kBarCloseMs, motion::Curve::kLeave,
    [this, from, fold, switcher](double t) {
      if (!fold || t <= 0 || !bar_overlay_ || !bar_overlay_->IsValid()) return;
      CefRect now = from;
      now.height = std::max(1, static_cast<int>(std::lround(from.height * (1 - t))));
      if (switcher) now.y += (from.height - now.height) / 2;
      bar_overlay_->SetBounds(now);
    },
    [this] { if (bar_overlay_ && bar_overlay_->IsValid()) bar_overlay_->SetVisible(false); }, 8);
}

void MainWindow::OpenCommandBar(bool edit) {
  if (destroyed_ || closing_window_ || !bar_) return;
  ClosePeek();  // the bar sits above everything else; a preview would cover it
  sidebar_->EndAddressEditing();
  recency_.End();
  if (edit && !selected_id()) edit = false;
  bar_split_ = false;  // OpenSplitPick turns it on after this
  bar_history_.clear();
  if (!ctx_.is_private) {
    std::string text;
    if (core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "history.json"), &text)) {
      std::string error;
      core::DecodeHistory(text, &bar_history_, &error);
    }
  }
  BangTable();  // loaded before the first keystroke
  const core::Space& space = ctx_.store->CurrentSpace(ctx_.session);
  bar_->ShowBar(edit, edit ? AddressForEditing() : std::string(),
                ctx_.is_private ? std::vector<std::string>() : space.theme.colors, ThemeSurround());
  PlaceBar();
  bar_->page()->Focus();
}

void MainWindow::CloseCommandBar(bool focus_page) {
  if (!bar_ || bar_->mode() == CommandBarHost::Mode::kHidden) return;
  bar_split_ = false;
  bar_->Hide();
  PlaceBar();
  if (focus_page && !destroyed_) CancelAddress();
}

core::SuggestInput MainWindow::BarSuggestInput(const std::string& text) {
  core::SuggestInput in;
  in.text = text;
  in.search_engine_name = ctx_.settings->searchEngineName;
  in.search_template = ctx_.settings->searchEngineURL;
  in.bangs = &BangTable();
  in.now = core::NowSeconds();
  in.history = bar_history_;
  if (auto sel = selected_id()) in.selected_id = *sel;
  auto add = [&](const core::Item& item, const std::string& place) {
    std::vector<const core::Item*> leaves;
    Leaves(item, &leaves);
    for (const core::Item* t : leaves) {
      core::SuggestTab st;
      st.id = t->id;
      st.title = t->DisplayTitle();
      st.url = t->url.value_or("");
      st.place = place;
      st.last_active = t->last_active;
      in.tabs.push_back(st);
    }
  };
  for (const core::Item& f : ctx_.store->state().favorites) add(f, "Favorites");
  for (const core::Space& sp : ctx_.store->state().spaces) {
    for (const core::Item& i : sp.pinned) add(i, sp.icon + " " + sp.name);
    for (const core::Item& i : sp.today) add(i, sp.icon + " " + sp.name);
  }
  std::vector<std::string> recent = CycleOrder();
  std::stable_sort(recent.begin(), recent.end(), [&](const std::string& a, const std::string& b) {
    const core::Item* x = ctx_.store->FindItem(a);
    const core::Item* y = ctx_.store->FindItem(b);
    return (x ? x->last_active : 0) > (y ? y->last_active : 0);
  });
  in.recent = recent;
  for (const core::CommandInfo& c : core::EditionCommands()) {
    const std::string_view id = c.id;
    if (id == "sidebar.resize" && sidebar_mode_ != "pinned") continue;
    if (id == "split.resize" && !split_shown()) continue;
    if (!Supported().count(c.id) ||
        (ctx_.is_private && (id == "library.archive" || id == "history.show" ||
                            id == "import.browser" || id == "settings.open" ||
                            id == "settings.storage" || id == "data.clearRecent" ||
                            id == "data.manage" || id == "site.forget" ||
                            id == "tab.openInFallback" || id == "config.open" || id == "cache.empty" || id == "extensions.manage" ||
                            id == "updates.check" || id == "data.clear" || id == "history.clear" ||
                            id == "mini.new" || id == "space.new" ||
                            id == "folder.new" || id == "theme.edit" || id == "page.translate" ||
                            id == "tab.togglePin" || id == "tab.toggleFavorite"))) continue;
    std::string hint = Keys().DisplayAll(c.id, core::StrokeStyle::kPc);
    size_t gap = hint.find("   ");
    in.commands.push_back({c.id, id == "tab.openInFallback" ? "Open Page in " + ctx_.settings->fallbackBrowser : std::string(c.title), gap == std::string::npos ? hint : hint.substr(0, gap)});
  }
  return in;
}

void MainWindow::BarGo(const std::string& url) {
  const bool in_new_tab = bar_->mode() == CommandBarHost::Mode::kNew;
  const bool pick = bar_split_;
  CloseCommandBar(false);
  if (pick) {
    SplitBesideNewTab(url);
    return;
  }
  LoadAddress(url, in_new_tab);
}

void MainWindow::BarSubmit(const std::string& text) {
  const bool in_new_tab = bar_->mode() == CommandBarHost::Mode::kNew;
  const bool pick = bar_split_;
  CloseCommandBar(false);
  if (pick) {
    SplitBesideNewTab(core::Destination(text, ctx_.settings->searchEngineURL, &BangsTable()));
    return;
  }
  SubmitAddress(text, in_new_tab);
}

void MainWindow::BarSelectTab(const std::string& id) {
  const bool pick = bar_split_;
  const std::optional<std::string> base = selected_id();
  CloseCommandBar(false);
  if (pick && base) {
    // The picked tab opens beside the one the person was on; a refusal says why.
    if (!MakeSplitOf(*base, id)) SelectTab(*base);
    return;
  }
  SelectTab(id);
}

// Split pick: an address (or search) typed instead of a tab opens as a new
// tab beside the selected one.
void MainWindow::SplitBesideNewTab(const std::string& url) {
  const std::optional<std::string> base = selected_id();
  if (!base) return;
  const std::string id = NewTab(url, false);
  if (!id.empty() && !MakeSplitOf(*base, id)) SelectTab(id);
}

void MainWindow::BarRunCommand(const std::string& id) {
  CloseCommandBar(false);
  RunCommand(id);
}

void MainWindow::BarCancelled() { CloseCommandBar(true); }
void MainWindow::BarRowsChanged(size_t) {
  PlaceBar();
  if (!bar_) return;
  std::vector<std::string> hosts;
  for (const core::SuggestResult& r : bar_->results()) if (!r.host.empty()) hosts.push_back(r.host);
  SendIcons(bar_->page(), hosts);
}

// ---- Control+Tab -------------------------------------------------------------------------

std::vector<std::string> MainWindow::CycleOrder() const {
  std::vector<std::string> out;
  std::vector<const core::Item*> leaves;
  for (const core::Item& f : ctx_.store->state().favorites) Leaves(f, &leaves);
  const core::Space& space = ctx_.store->CurrentSpace(ctx_.session);
  for (const core::Item& i : space.pinned) Leaves(i, &leaves);
  for (const core::Item& i : space.today) Leaves(i, &leaves);
  for (const core::Item* t : leaves) out.push_back(t->id);
  return out;
}

void MainWindow::CycleTabs(bool forward, bool physical) {
  core::CycleContext ctx;
  ctx.order = CycleOrder();
  for (const auto& kv : pages_) ctx.open.insert(kv.first);
  ctx.selected = selected_id();
  if (ctx.selected) ctx.open.insert(*ctx.selected);
  for (const std::string& id : ctx.order) {
    if (const core::Item* item = ctx_.store->FindItem(id)) ctx.last_active[id] = item->last_active;
  }
  std::optional<std::string> target =
      recency_.Press(ctx, forward, physical, ctx_.settings->controlTabUsesRecency);
  if (target) {
    cycling_select_ = true;
    SelectTab(*target);
    cycling_select_ = false;
  }
  if (physical && recency_.switcher().size() >= 2) {
    ShowSwitcher();
  } else {
    HideSwitcher();
  }
}

void MainWindow::ShowSwitcher() {
  if (!bar_) return;
  std::vector<core::ui_channel::SwitcherTab> tabs;
  for (const std::string& id : recency_.switcher()) {
    if (const core::Item* item = ctx_.store->FindItem(id)) {
      tabs.push_back({id, item->DisplayTitle(), item->Host().value_or("")});
    }
  }
  bar_switcher_count_ = tabs.size();
  const core::Space& space = ctx_.store->CurrentSpace(ctx_.session);
  bar_->ShowSwitcher(tabs, selected_id().value_or(""), cycle_modifier_,
                     ctx_.is_private ? std::vector<std::string>() : space.theme.colors,
                     ThemeSurround());
  PlaceBar();
  std::vector<std::string> hosts;
  for (const auto& t : tabs) if (!t.host.empty()) hosts.push_back(t.host);
  SendIcons(bar_->page(), hosts);
  bar_->page()->Focus();
}

void MainWindow::HideSwitcher() {
  if (bar_ && bar_->mode() == CommandBarHost::Mode::kSwitcher) {
    bar_->Hide();
    PlaceBar();
  }
}

void MainWindow::OnTabSelected(const std::optional<std::string>& previous, const std::string& id) {
  recency_.NoteSelected(previous, id);
  if (!cycling_select_) {  // a click, a command or a space change ends a held cycle
    recency_.End();
    HideSwitcher();
  }
}

void MainWindow::SwitcherReleased() {
  recency_.End();
  HideSwitcher();
  CancelAddress();
}

void MainWindow::SwitcherPicked(const std::string& id) {
  recency_.End();
  HideSwitcher();
  SelectTab(id);
}

void MainWindow::SwitcherCancelled() { SwitcherReleased(); }

void MainWindow::StepTab(bool forward) {
  // Sidebar order over every tab, sleeping ones included.
  std::vector<std::string> order = CycleOrder();
  if (order.empty()) return;
  auto sel = selected_id();
  size_t i = 0;
  if (sel) {
    auto it = std::find(order.begin(), order.end(), *sel);
    if (it != order.end()) {
      size_t at = static_cast<size_t>(it - order.begin());
      i = forward ? (at + 1) % order.size() : (at + order.size() - 1) % order.size();
    }
  }
  SelectTab(order[i]);
}

void MainWindow::SelectNumbered(size_t n) {
  // "Go to Favorite or Pinned Tab N": favorites, then pinned tabs.
  std::vector<const core::Item*> leaves;
  for (const core::Item& f : ctx_.store->state().favorites) Leaves(f, &leaves);
  const core::Space& space = ctx_.store->CurrentSpace(ctx_.session);
  for (const core::Item& i : space.pinned) Leaves(i, &leaves);
  if (n >= 1 && n <= leaves.size()) SelectTab(leaves[n - 1]->id);
}

}  // namespace birch::ui
