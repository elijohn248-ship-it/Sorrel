#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/codec.h"
#include "core/lifecycle.h"
#include "core/memory_pressure.h"
#include "core/retired_logins.h"
#include "core/site_origins.h"
#include "core/state_file.h"
#include "core/store.h"

namespace {

using namespace birch::core;

int checks = 0;
int failed = 0;

void Check(const char* what, bool ok) {
  ++checks;
  if (!ok) {
    ++failed;
  }
  std::printf("sidebar-store: %s expected=true got=%s -> %s\n", what,
              ok ? "true" : "false", ok ? "PASS" : "FAIL");
}

void SidebarEditing() {
  Store store(SeedState());
  const std::string home = store.state().current_space_id;
  const std::string lab = store.AddSpace("Research", "🔬");
  const std::string folder = store.AddFolder(lab, "Projects");
  const std::string nested = store.AddFolder(lab, "Current", folder);
  const SidebarDestination favorites{SidebarSection::kFavorites, {}, {}};
  const SidebarDestination pinned{SidebarSection::kPinned, lab, {}};
  const SidebarDestination today{SidebarSection::kToday, lab, {}};
  const SidebarDestination in_folder{SidebarSection::kFolder, lab, folder};
  const SidebarDestination in_nested{SidebarSection::kFolder, lab, nested};

  Check("new space uses next theme and leaves window selection independent",
        store.FindSpace(lab)->theme.colors == Theme::Presets()[1].colors &&
        store.RestoreWindows().front().current_space_id == home);
  Check("edit and reorder space", store.EditSpace(lab, "Lab", "🧪") &&
        store.MoveSpace(lab, 0) && store.state().spaces.front().id == lab &&
        store.FindSpace(lab)->name == "Lab" && store.FindSpace(lab)->icon == "🧪");
  Check("separate login generates a profile", store.SetSeparateLogins(lab, true) &&
        store.FindSpace(lab)->profile_id.has_value());
  const auto profile = store.FindSpace(lab)->profile_id;
  Check("separate login keeps its profile on repeated enable",
        store.SetSeparateLogins(lab, true) && store.FindSpace(lab)->profile_id == profile);
  Check("shared login clears the space profile", store.SetSeparateLogins(lab, false) &&
        !store.FindSpace(lab)->profile_id);
  Check("a space without a folder cannot be a nested destination",
        store.AddFolder(home, "Wrong space", folder).empty());

  store.ClearDirty();
  Check("cycle, self-parent and wrong section are refused without editing",
        !store.MoveItem(folder, in_nested) && !store.MoveItem(folder, in_folder) &&
        !store.MoveItem(folder, favorites) && !store.MoveItem(folder, today) &&
        !store.dirty());

  const std::string tab = store.AddTab(lab, "https://start.example/", "Start");
  const std::string other = store.AddTab(lab, "https://other.example/", "Other");
  Check("reorder uses the final index",
        store.MoveItem(other, today, 1) && store.FindSpace(lab)->today.front().id == tab);
  Check("pin records the current URL",
        store.MoveItem(tab, pinned, 0) && store.IsPinned(tab) &&
        store.FindItem(tab)->pinned_url == "https://start.example/");
  store.UpdatePage(tab, "https://next.example/", "Next");
  Check("moving to a folder preserves the pinned URL",
        store.MoveItem(tab, in_nested) &&
        store.FindItem(tab)->pinned_url == "https://start.example/");

  const auto rows = store.SidebarRows(lab);
  const auto row = std::find_if(rows.begin(), rows.end(), [&](const SidebarRow& entry) {
    return entry.item_id == tab;
  });
  Check("nested row exposes its parent, depth and sibling index",
        row != rows.end() && row->parent_id == nested && row->depth == 2 &&
        row->index == 0 && row->section == "pinned");
  Check("collapsed folder hides descendants in sidebar",
        store.SetFolderExpanded(nested, false) &&
        store.SidebarRows(lab).size() + 1 == rows.size());
  Check("favorite is shared and keeps the pin address",
        store.MoveItem(tab, favorites) && store.IsFavorite(tab) &&
        store.SidebarRows(home).front().item_id == tab &&
        store.FindItem(tab)->pinned_url == "https://start.example/");
  Check("close restores the pinned address",
        store.CloseTab(tab) == Store::CloseResult::kKeptPinned &&
        store.FindItem(tab)->url == "https://start.example/");

  Check("closing a favorite leaves the reopen stack empty", !store.ReopenClosedTab());
  store.CloseTab(other);
  Check("a different store cannot reopen this session's tab",
        !Store(store.state()).ReopenClosedTab());
  const auto restored_tab = store.ReopenClosedTab();
  Check("reopen restores the closed tab in its original space",
        restored_tab && store.SpaceOf(*restored_tab)->id == lab &&
        store.FindItem(*restored_tab)->url == "https://other.example/" &&
        store.FindItem(*restored_tab)->title == "Other" && !store.ReopenClosedTab());

  WindowSession window = store.RestoreWindows().front();
  window.SetSelected(home, tab);
  store.SnapshotWindows({window}, window);
  Check("moving favorite to a different space clears stale saved selections",
        store.MoveItem(tab, in_folder) &&
        !store.RestoreWindows().front().SelectedIn(home) &&
        !store.FindSpace(home)->selected_id);
  Check("unpin clears the pinned address",
        store.MoveItem(tab, today, 0) && !store.FindItem(tab)->pinned_url);

  window.current_space_id = lab;
  window.SetSelected(home, std::nullopt);
  window.SetSelected(lab, tab);
  store.SnapshotWindows({window}, window);
  AppState reopened;
  std::string error;
  Check("store state round trips",
        DecodeAppState(EncodeAppState(store.state()), &reopened, &error));
  Store restored(std::move(reopened));
  const auto windows = restored.RestoreWindows();
  Check("reopened state retains order, expansion, theme and selection",
        restored.state().spaces.size() == 2 && restored.state().spaces.front().id == lab &&
        restored.FindSpace(lab)->today.front().id == tab &&
        restored.FindSpace(lab)->theme.colors == Theme::Presets()[1].colors &&
        restored.FindItem(nested) && !restored.FindItem(nested)->expanded &&
        windows.front().current_space_id == lab && windows.front().SelectedIn(lab) == tab);
}

void SplitEditingAndArchive() {
  AppState state = SeedState();
  Space& space = state.spaces.front();
  space.today.clear();
  constexpr int64_t now = 1'800'000'000;
  const auto tab = [](const std::string& url) {
    Item item = Item::NewTab(url, url);
    item.last_active = now - 25 * 3600;
    return item;
  };
  const Item first = tab("https://first.example/");
  const Item second = tab("https://second.example/");
  const Item bundled = tab("aureo://welcome");
  const Item protected_tab = tab("https://protected.example/");
  Item split;
  split.id = NewUuid();
  split.split = SplitLayout{false, {0.5, 0.5}};
  split.children = {first, second};
  space.today = {split, bundled, protected_tab};
  const std::string id = space.id;
  Store store(std::move(state));

  Check("pinning a split pane pins the full split",
        store.MoveItem(first.id, {SidebarSection::kPinned, id, {}}) &&
        store.IsPinned(split.id) && store.FindItem(second.id)->pinned_url == second.url);
  Check("favoriting a pane dissolves its two-pane split and preserves sibling",
        store.MoveItem(first.id, {SidebarSection::kFavorites, {}, {}}) &&
        store.IsFavorite(first.id) && !store.FindItem(split.id) && store.IsPinned(second.id));

  std::vector<std::string> removed;
  Check("Never setting removes no tabs", store.ArchiveStale(now, 0, {}, &removed).empty() &&
        removed.empty() && store.FindItem(bundled.id));
  Check("archive removes bundled pages without a record and protects selections",
        store.ArchiveStale(now, 24, {protected_tab.id}, &removed).empty() &&
        removed == std::vector<std::string>{bundled.id} && store.FindItem(protected_tab.id) &&
        store.FindItem(first.id) && store.FindItem(second.id));
  Check("unsaved archive leaves tabs in their original positions",
        store.ArchiveStale(now, 24, {}, &removed, [](const auto&) { return false; }).empty() &&
        removed.empty() && store.FindItem(protected_tab.id));
  const auto archive = store.ArchiveStale(now, 24, {}, &removed);
  Check("archive records the original space and time",
        archive.size() == 1 && archive.front().url == protected_tab.url &&
        archive.front().space_id == id && archive.front().date == now &&
        removed == std::vector<std::string>{protected_tab.id});
}

void SleepGuards() {
  SleepPageState page;
  constexpr int64_t now = 1000;
  const auto sleep = [&](SleepTrigger trigger, double minutes, int64_t idle) {
    return ShouldSleep(page, now - idle, now, minutes, trigger);
  };
  Check("unloaded tab cannot sleep", !sleep(SleepTrigger::kManual, 0, 0));
  page.has_page = true;
  Check("manual sleep ignores age and never setting", sleep(SleepTrigger::kManual, 0, 0));
  Check("normal pressure does not sleep tabs", !sleep(SleepTrigger::kNormalPressure, 1, 600));
  Check("warning uses five minutes, strictly past the cutoff",
        !sleep(SleepTrigger::kWarningPressure, 120, 300) &&
        sleep(SleepTrigger::kWarningPressure, 120, 301));
  Check("critical uses the smaller configured interval",
        !sleep(SleepTrigger::kCriticalPressure, 0.25, 15) &&
        sleep(SleepTrigger::kCriticalPressure, 0.25, 16));
  for (const auto& [description, field] :
      {std::pair{"visible page", &SleepPageState::on_screen},
       std::pair{"playing media", &SleepPageState::playing_media},
       std::pair{"picture in picture", &SleepPageState::in_picture_in_picture},
       std::pair{"camera capture", &SleepPageState::capturing_camera},
       std::pair{"microphone capture", &SleepPageState::capturing_microphone},
       std::pair{"loading", &SleepPageState::loading}}) {
    page.*field = true;
    Check(description, !sleep(SleepTrigger::kManual, 0, 0));
    page.*field = false;
  }
  page.url = "chrome-extension://abc/index.html";
  Check("extension page does not sleep", !sleep(SleepTrigger::kManual, 0, 0));
  page.url = "aureo://welcome";
  Check("bundled page does not sleep", !sleep(SleepTrigger::kManual, 0, 0));
  page.url = "https://example.test/";
  Check("web page sleeps", sleep(SleepTrigger::kManual, 0, 0));
}

// Free Up Memory's line and Linux memory pressure (PSI text -> level).
void FreeUpMemoryAndPressure() {
  Check("free up memory: none", FreeUpMemoryText(0) == "No background tabs to put to sleep");
  Check("free up memory: one", FreeUpMemoryText(1) == "Put 1 tab to sleep");
  Check("free up memory: many", FreeUpMemoryText(7) == "Put 7 tabs to sleep");
  PressureReading r;
  Check("pressure text parses", ParsePressure(
      "some avg10=12.50 avg60=3.00 avg300=1.00 total=100\nfull avg10=4.25 avg60=0.00 avg300=0.00 total=90\n", &r) &&
      r.some10 == 12.5 && r.full10 == 4.25);
  Check("12.5/4.25 is normal", ClassifyPressure(r) == MemoryPressure::kNormal);
  Check("some 20 is warning", ParsePressure("some avg10=20.00 avg60=0 avg300=0 total=1\n", &r) &&
        ClassifyPressure(r) == MemoryPressure::kWarning);
  Check("full 5 is warning", ParsePressure("some avg10=1.00 avg60=0 avg300=0 total=1\nfull avg10=5.00 avg60=0 avg300=0 total=1\n", &r) &&
        ClassifyPressure(r) == MemoryPressure::kWarning);
  Check("some 50 is critical", ParsePressure("some avg10=50.00 avg60=0 avg300=0 total=1\n", &r) &&
        ClassifyPressure(r) == MemoryPressure::kCritical);
  Check("full 15 is critical", ParsePressure("some avg10=1.00 avg60=0 avg300=0 total=1\nfull avg10=15.00 avg60=0 avg300=0 total=1\n", &r) &&
        ClassifyPressure(r) == MemoryPressure::kCritical);
  PressureReading kept;
  kept.some10 = 7;
  Check("no some line is refused", !ParsePressure("full avg10=1.00 avg60=0 avg300=0 total=1\n", &kept) && kept.some10 == 7);
  Check("garbage is refused", !ParsePressure("hello", &kept) && !ParsePressure("", &kept));
  Check("bad number is refused", !ParsePressure("some avg10=abc avg60=0\n", &kept));
  Check("out of range is refused", !ParsePressure("some avg10=500.00 avg60=0\n", &kept));
  Check("level names", std::string(PressureName(MemoryPressure::kWarning)) == "warning" &&
        std::string(PressureName(MemoryPressure::kCritical)) == "critical" &&
        std::string(PressureName(MemoryPressure::kNormal)) == "normal");
  // The warning and critical policies the levels feed (existing core/lifecycle).
  SleepPageState page;
  page.has_page = true;
  page.url = "https://example.test/";
  const int64_t now = 1000000;
  Check("warning sleeps a tab idle 6 minutes", ShouldSleep(page, now - 360, now, 120, SleepTrigger::kWarningPressure));
  Check("warning keeps a tab idle 4 minutes", !ShouldSleep(page, now - 240, now, 120, SleepTrigger::kWarningPressure));
  Check("critical sleeps a tab idle 2 minutes", ShouldSleep(page, now - 120, now, 120, SleepTrigger::kCriticalPressure));
  Check("critical respects Never", !ShouldSleep(page, now - 99999, now, 0, SleepTrigger::kCriticalPressure));
  Check("critical keeps a tab on screen", !ShouldSleep([&] { auto p = page; p.on_screen = true; return p; }(),
                                                       now - 99999, now, 120, SleepTrigger::kCriticalPressure));
}

void RowMenuStoreHelpers() {
  Store store(SeedState());
  const std::string home = store.state().current_space_id;
  const std::string a = store.AddTab(home, "https://a.example/", "A");
  const std::string b = store.AddTab(home, "https://b.example/", "B");
  // Today list is [b, a, ...]; duplicating b inserts right after b, before a.
  const std::string dup_b = store.AddTabAfter(home, "https://b.example/", "B", b);
  const auto& today = store.FindSpace(home)->today;
  Check("AddTabAfter inserts right after source",
        today.size() >= 3 && today[0].id == b && today[1].id == dup_b && today[2].id == a);

  Check("SetPinnedUrl refuses unpinned tab", !store.SetPinnedUrl(b, "https://b.example/2"));
  Check("ResetToPinnedUrl refuses unpinned tab", !store.ResetToPinnedUrl(b));
  Check("TogglePin pins tab", store.TogglePin(b) && store.IsPinned(b));
  const std::string dup_pinned = store.AddTabAfter(home, "https://b.example/", "B", b);
  Check("AddTabAfter on pinned tab inserts at top of today",
        store.FindSpace(home)->today.front().id == dup_pinned);
  Check("SetPinnedUrl updates pinned_url and normalizes bundled url",
        store.SetPinnedUrl(b, "aureo://welcome/") &&
        store.FindItem(b)->pinned_url == "aureo://welcome");
  store.UpdatePage(b, "https://moved.example/", "Moved");
  Check("ResetToPinnedUrl restores pinned_url",
        store.ResetToPinnedUrl(b) && store.FindItem(b)->url == "aureo://welcome");
  const auto rows = store.SidebarRows(home);
  const auto pinned_row = std::find_if(rows.begin(), rows.end(),
                                       [&](const SidebarRow& r) { return r.item_id == b; });
  Check("SidebarRows populates pinned/favorite flags",
        pinned_row != rows.end() && pinned_row->pinned && !pinned_row->favorite);
}

void RenameAndFolderMenuHelpers() {
  Store store(SeedState());
  const std::string home = store.state().current_space_id;
  const std::string folder = store.AddFolder(home, "Projects");
  const std::string nested = store.AddFolder(home, "Subfolder", folder);
  Check("AddFolder creates nested folder inside parent and expands parent",
        !nested.empty() && store.FindItem(folder)->expanded &&
        store.FindItem(folder)->children.size() == 1 &&
        store.FindItem(folder)->children.front().id == nested);

  const std::string tab = store.AddTab(home, "https://docs.example/", "Docs");
  Check("MoveItem places tab inside nested folder",
        store.MoveItem(tab, {SidebarSection::kFolder, home, nested}));

  Check("RenameItem sets trimmed custom_title on tab",
        store.RenameItem(tab, "  My Docs  ") &&
        store.FindItem(tab)->custom_title == "My Docs" &&
        store.FindItem(tab)->DisplayTitle() == "My Docs");

  store.UpdatePage(tab, "https://docs.example/v2", "Docs V2");
  Check("UpdatePage keeps custom_title intact",
        store.FindItem(tab)->title == "Docs V2" &&
        store.FindItem(tab)->custom_title == "My Docs" &&
        store.FindItem(tab)->DisplayTitle() == "My Docs");

  Check("RenameItem matching page title clears custom_title",
        store.RenameItem(tab, "Docs V2") &&
        !store.FindItem(tab)->custom_title.has_value() &&
        store.FindItem(tab)->DisplayTitle() == "Docs V2");

  Check("RenameItem sets custom_title then empty/spaces restores page title",
        store.RenameItem(tab, "Custom") &&
        store.FindItem(tab)->custom_title == "Custom" &&
        store.RenameItem(tab, "   ") &&
        !store.FindItem(tab)->custom_title.has_value() &&
        store.FindItem(tab)->DisplayTitle() == "Docs V2");

  Check("RenameItem renames folder and ignores empty folder name",
        store.RenameItem(folder, "  Work  ") &&
        store.FindItem(folder)->title == "Work" &&
        store.RenameItem(folder, "   ") &&
        store.FindItem(folder)->title == "Work");

  // RenameItem refuses splits and unknown ids.
  const std::string t1 = store.AddTab(home, "https://one.example/", "One");
  const std::string t2 = store.AddTab(home, "https://two.example/", "Two");
  WindowSession win = store.RestoreWindows().front();
  const std::string split_id = store.MakeSplit(win, t1, t2, false, std::nullopt, std::nullopt, 10.0);
  Check("RenameItem refuses split and unknown ids",
        !split_id.empty() && !store.RenameItem(split_id, "Split") &&
        !store.RenameItem("00000000-0000-4000-8000-000000000000", "Nope"));

  // Round-trip renamed tab customTitle and folder title through state.json.
  Check("RenameItem before round-trip", store.RenameItem(tab, "Saved Tab"));
  AppState decoded;
  std::string err;
  Check("state with renamed tab round-trips",
        DecodeAppState(EncodeAppState(store.state()), &decoded, &err) &&
        Store(decoded).FindItem(tab)->custom_title == "Saved Tab" &&
        Store(decoded).FindItem(folder)->title == "Work");

  // Ungroup nested folder keeps its child tab in place inside parent folder.
  const std::string sibling = store.AddTab(home, "https://sib.example/", "Sibling");
  Check("MoveItem places sibling after nested folder",
        store.MoveItem(sibling, {SidebarSection::kFolder, home, folder}));
  Check("Ungroup keeps children in place at folder position",
        store.Ungroup(nested) && !store.FindItem(nested) &&
        store.FindItem(folder)->children.size() == 2 &&
        store.FindItem(folder)->children[0].id == tab &&
        store.FindItem(folder)->children[1].id == sibling);
}

void SpaceDeletion() {
  Store store(SeedState());
  const std::string home = store.state().current_space_id;
  Check("cannot delete the only Space", !store.DeleteSpace(home) && !store.dirty());
  const std::string work = store.AddSpace("Work");
  const std::string lab = store.AddSpace("Lab");
  const std::string folder = store.AddFolder(work, "Projects");
  const std::string pinned = store.AddTab(work, "https://pinned.example/", "Pinned");
  store.MoveItem(pinned, {SidebarSection::kFolder, work, folder});
  const std::string ordinary = store.AddTab(work, "https://tab.example/", "Ordinary");
  const std::string closed = store.AddTab(work, "https://closed.example/", "Previously closed");
  const std::string other = store.AddTab(lab, "https://lab.example/", "Lab");
  store.CloseTab(closed);
  store.SetSeparateLogins(work, true);
  Check("delete confirmation counts pinned descendants and ordinary tabs",
        store.SpaceConfirmTabCount(work) == 2 &&
        store.SpaceTabIds(work) == std::vector<std::string>{pinned, ordinary});

  WindowSession first = store.RestoreWindows().front();
  first.current_space_id = work;
  first.SetSelected(work, pinned);
  first.SetSelected(lab, other);
  WindowSession second{NewUuid(), lab, {{lab, other}, {work, ordinary}}};
  store.SnapshotWindows({first, second}, second);
  Check("the saved file says the second window had the focus", store.FocusedRestoredWindow() == 1);
  store.SnapshotWindows({first, second}, first);
  Check("the saved file says the first window had the focus", store.FocusedRestoredWindow() == 0);
  std::string replacement;
  Check("delete selects the previous Space and removes the whole subtree",
        store.DeleteSpace(work, &replacement) && replacement == home &&
        store.state().current_space_id == home && !store.FindItem(folder) &&
        !store.FindItem(pinned) && !store.FindItem(ordinary));
  const auto windows = store.RestoreWindows();
  Check("saved windows keep surviving selections and lose deleted selections",
        windows.size() == 2 && windows[0].current_space_id == home &&
        windows[1].current_space_id == lab && !windows[0].SelectedIn(work) &&
        !windows[1].SelectedIn(work) && windows[0].SelectedIn(lab) == other &&
        windows[1].SelectedIn(lab) == other);
  const auto reopened = store.ReopenClosedTab(lab);
  Check("a previously closed tab can reopen in the current Space after deletion",
        reopened && store.SpaceOf(*reopened)->id == lab &&
        store.FindItem(*reopened)->title == "Previously closed");
  Check("tabs removed with their Space do not enter Reopen Closed Tab",
        !store.ReopenClosedTab());
  Check("deleting the first Space selects the new first Space",
        store.DeleteSpace(home, &replacement) && replacement == lab &&
        store.state().current_space_id == lab && !store.DeleteSpace(lab));
}

}  // namespace

namespace {

// Separate logins of deleted Spaces (core/retired_logins.h).
void RetiredSpaceLogins() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / ("birch-retired-" + NewUuid());
  const std::string profile = dir.string();
  const std::string gone = NewUuid(), kept = NewUuid(), other = NewUuid();
  for (const std::string& id : {gone, kept, other}) {
    fs::create_directories(dir / "Chromium" / ("Space-" + id) / "Network");
  }
  Check("nothing retired, nothing deleted", DeleteRetiredLogins(profile, {}) == 0);
  Check("a name that is no UUID is refused", !RetireLogins(profile, "../../x"));
  Check("two sets of logins retired",
        RetireLogins(profile, gone) && RetireLogins(profile, kept));
  Check("only the unused set is deleted", DeleteRetiredLogins(profile, {kept}) == 1 &&
        !fs::exists(dir / "Chromium" / ("Space-" + gone)) &&
        fs::exists(dir / "Chromium" / ("Space-" + kept)));
  Check("logins never retired are untouched",
        fs::exists(dir / "Chromium" / ("Space-" + other)));
  Check("the list is finished", !fs::exists(dir / "retired-logins.txt") &&
        DeleteRetiredLogins(profile, {}) == 0 &&
        fs::exists(dir / "Chromium" / ("Space-" + kept)));
  std::error_code error;
  fs::remove_all(dir, error);
}

// The tab after a closed one, without those another window shows.
void NeighbourSkips() {
  Store store(SeedState());
  const std::string space = store.AddSpace("Research", "🔬");
  const std::string c = store.AddTab(space, "https://c.example/", "c");
  const std::string b = store.AddTab(space, "https://b.example/", "b");
  const std::string a = store.AddTab(space, "https://a.example/", "a");  // on top
  const auto skip = [](std::vector<std::string> ids) {
    return [ids](const std::string& id) {
      return std::find(ids.begin(), ids.end(), id) != ids.end();
    };
  };
  Check("the next tab is the one below", store.NeighbourAfterClose(space, a) == b);
  Check("one shown elsewhere is passed over", store.NeighbourAfterClose(space, a, skip({b})) == c);
  Check("then those above, nearest first", store.NeighbourAfterClose(space, c, skip({b})) == a);
  Check("none left", !store.NeighbourAfterClose(space, a, skip({b, c})));
}

// Which sites may have storage (core/site_origins.h).
void SiteOriginsList() {
  namespace fs = std::filesystem;
  const std::string path =
      (fs::temp_directory_path() / ("birch-origins-" + NewUuid() + ".json")).string();
  const std::string normal = SiteOrigins::kNormal, space = NewUuid();
  {
    SiteOrigins list(path);
    list.Load();
    list.Add(normal, "https://a.example");
    list.Add(normal, "http://127.0.0.1:8080");
    list.Add(space, "https://b.example");
    for (const char* bad : {"", "https://", "https://a.example/path", "https://u@a.example",
                            "ftp://a.example", "https://A.example", "about:blank"}) {
      list.Add(normal, bad);
    }
    Check("only origins are kept, never an address", list.Of(normal).size() == 2);
  }
  SiteOrigins list(path);
  list.Load();
  Check("the list is there in the next run, per space",
        list.Of(normal).size() == 2 && list.Of(space).count("https://b.example"));
  list.Remove(normal, {"https://a.example"});
  list.RemoveContext(space);
  SiteOrigins again(path);
  again.Load();
  Check("cleared origins and retired logins leave the file",
        again.Of(normal) == std::set<std::string>{"http://127.0.0.1:8080"} && again.Of(space).empty());
  std::map<std::string, std::set<std::string>> out;
  Check("one damaged line does not lose the others",
        SiteOrigins::Decode(R"({"normal":[1,"x","https://a.example"]})", &out) &&
        out["normal"].size() == 1);
  Check("a damaged file is refused whole", !SiteOrigins::Decode("[", &out));
  std::error_code error;
  fs::remove(path, error);
}

}  // namespace

int main() {
  NeighbourSkips();
  SiteOriginsList();
  RetiredSpaceLogins();
  FreeUpMemoryAndPressure();
  SidebarEditing();
  SpaceDeletion();
  SplitEditingAndArchive();
  SleepGuards();
  RowMenuStoreHelpers();
  RenameAndFolderMenuHelpers();
  std::printf("sidebar-store: %d/%d passed\n", checks - failed, checks);
  return failed == 0 ? 0 : 1;
}
