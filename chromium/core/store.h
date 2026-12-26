// The in-memory profile (spaces, tabs, favorites) and each window's session
// (current space, selected tab per space), with the tab operations the
// wave-2 shell needs. Engine-free and UI-free: the app keeps live pages by
// item id and calls these when pages report changes.
//
// Owners: wave-3 agent 5 extends spaces/favorites/folders/pinning/archive/
// sleep here; agent 8 adds split and closed-tab behaviour. Keep each
// addition a separate method so parallel branches merge cleanly.
#ifndef BIRCH_CORE_STORE_H_
#define BIRCH_CORE_STORE_H_

#include <deque>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/archive_history.h"
#include "core/import.h"
#include "core/model.h"

namespace birch::core {

// One window's selections. Saved as BrowserWindowState for normal windows.
struct WindowSession {
  std::string id;
  std::string current_space_id;
  std::vector<std::pair<std::string, std::string>> selections;  // space->tab

  std::optional<std::string> SelectedIn(const std::string& space_id) const;
  void SetSelected(const std::string& space_id,
                   const std::optional<std::string>& item_id);
};

// A row of the plain sidebar (wave 2). Agent 5 replaces the sidebar; the
// rows stay a convenient flattening of the current space.
struct SidebarRow {
  enum class Kind { kFavorite, kPinned, kFolder, kSplit, kSeparator, kToday };
  Kind kind = Kind::kToday;
  std::string item_id;    // for kSplit: the split; select() takes |target_id|
  std::string target_id;  // the tab a click selects ("" = not selectable)
  std::string title;
  int depth = 0;
  std::string parent_id;  // folder id for nested rows
  size_t index = 0;       // position within the section or folder
  bool expanded = false;
  std::string section;   // favorites, pinned or today
  std::vector<std::string> panes;  // kSplit: the panes' tab ids, in order
  // Live state, filled by the window (the store knows no engine pages). Split
  // rows report their selected pane. Defaults mean "not asleep, idle, no host".
  bool asleep = false;   // selectable but has no live engine page
  bool loading = false;
  std::string host;      // display host of the target; empty for folders and bundled pages
  // Row-menu & action-button facts (filled by Store::SidebarRows and MainWindow).
  bool pinned = false;
  bool favorite = false;
  bool loaded = false;
  bool on_screen = false;
  bool can_sleep = false;
  bool can_copy = false;
  bool can_duplicate = false;
  bool can_split = false;
  bool pinned_url_differs = false;
  bool other_loaded = false;
  bool stacked = false;
  std::vector<std::string> pane_titles;
};

enum class SidebarSection { kFavorites, kPinned, kToday, kFolder };

struct SidebarDestination {
  SidebarSection section;
  std::string space_id;   // ignored for favorites
  std::string folder_id;  // used only for kFolder
};

class Store {
 public:
  explicit Store(AppState state);

  const AppState& state() const { return state_; }
  // Set by every change; the app saves (debounced) and clears it.
  bool dirty() const { return dirty_; }
  void ClearDirty() { dirty_ = false; }

  // ---- windows ----------------------------------------------------------------
  // The saved windows (or one built from the legacy fields), each cleaned per
  // spec/saved-data.md ▸ On launch: unknown current space -> first space;
  // selections of missing tabs or tabs in another space (favorites excepted)
  // dropped; a tab shown in an earlier window loses its later selection.
  std::vector<WindowSession> RestoreWindows() const;
  // Which of RestoreWindows() had the focus. The file marks it by giving
  // |currentSpaceID| and the spaces' |selectedID| that window's values.
  size_t FocusedRestoredWindow() const;
  // Records |open| (normal windows, |focused| first) for saving.
  void SnapshotWindows(const std::vector<WindowSession>& open,
                       const WindowSession& focused);

  // ---- lookups ------------------------------------------------------------------
  const Space* FindSpace(const std::string& space_id) const;
  // The current space of |session| (first space when unknown).
  const Space& CurrentSpace(const WindowSession& session) const;
  const Item* FindItem(const std::string& item_id) const;
  // The space holding |item_id| (nullptr for favorites or unknown).
  const Space* SpaceOf(const std::string& item_id) const;
  bool IsFavorite(const std::string& item_id) const;
  bool IsPinned(const std::string& item_id) const;
  void SetSidebarCollapsed(bool collapsed);
  bool SetSidebarWidth(int width);
  // Rows for the plain sidebar: favorites, pinned (folders expanded),
  // separator, today.
  std::vector<SidebarRow> SidebarRows(const std::string& space_id) const;

  // ---- sidebar editing ------------------------------------------------------------
  // The caller selects a new space in its window session.
  std::string AddSpace(const std::string& name = "New Space",
                       const std::string& icon = "✨",
                       const std::optional<Theme>& theme = std::nullopt);
  bool EditSpace(const std::string& space_id,
                 const std::optional<std::string>& name,
                 const std::optional<std::string>& icon,
                 const std::optional<Theme>& theme = std::nullopt);
  bool MoveSpace(const std::string& space_id, size_t index);
  // Removes |space_id| unless it is the last space. Updates saved selections
  // and returns the space that should replace it when a window showed it.
  bool DeleteSpace(std::string space_id,
                   std::string* next_space_id = nullptr);
  // Leaf tab ids in |space_id| (pinned then today, folders/splits opened).
  std::vector<std::string> SpaceTabIds(const std::string& space_id) const;
  // Number of tabs shown in the Delete Space confirmation (pinned leaf tabs +
  // unpinned entries, matching Mac Sidebar.swift confirmDelete).
  size_t SpaceConfirmTabCount(const std::string& space_id) const;
  // The caller must rebuild any live pages with the new engine context.
  bool SetSeparateLogins(const std::string& space_id, bool separate);
  std::string AddFolder(const std::string& space_id,
                        const std::string& title = "New Folder",
                        const std::string& parent_folder_id = {});
  bool RenameItem(const std::string& item_id, const std::string& text);
  bool SetFolderExpanded(const std::string& folder_id, bool expanded);
  // The index is the final slot within the destination, after removal.
  // With no index the item goes at the end. Panes move with their split
  // unless an individual pane is moved to favorites.
  bool MoveItem(const std::string& item_id,
                const SidebarDestination& destination,
                std::optional<size_t> index = std::nullopt);

  // ---- tab operations -------------------------------------------------------------
  // A new unpinned tab at the top of |space_id|'s today list. Returns its id.
  std::string AddTab(const std::string& space_id, const std::string& url,
                     const std::string& title);
  // A new unpinned tab right after |after_id| in |space_id|'s today list (or
  // at the top when |after_id| is pinned, a favorite, or not in |space_id|).
  std::string AddTabAfter(const std::string& space_id, const std::string& url,
                          const std::string& title, const std::string& after_id);
  bool SetPinnedUrl(const std::string& item_id, const std::string& url);
  bool ResetToPinnedUrl(const std::string& item_id);
  enum class CloseResult { kRemoved, kKeptPinned, kNotFound };
  // Unpinned tabs and favorites-free tabs are removed; pinned tabs and
  // favorites stay in the sidebar (the app unloads their page).
  CloseResult CloseTab(const std::string& item_id);
  std::optional<std::string> ReopenClosedTab(
      const std::string& current_space_id = {});
  // The tab to select after |item_id| closes in |space_id|: the next today
  // tab below it, else above, else nullopt. Call before CloseTab. |skip|:
  // tabs that can't be selected (on screen in another window).
  std::optional<std::string> NeighbourAfterClose(
      const std::string& space_id, const std::string& item_id,
      const std::function<bool(const std::string&)>& skip = nullptr) const;
  // A committed navigation or a new title. Bundled pages are saved under
  // their current aureo:// name.
  void UpdatePage(const std::string& item_id,
                  const std::optional<std::string>& url,
                  const std::optional<std::string>& title);
  void Touch(const std::string& item_id, int64_t now_seconds);
  // Protect every visible pane and the focused window's per-space selections.
  // Returns newest-first HTTP(S) records and optionally all removed leaf IDs.
  std::vector<ArchivedTab> ArchiveStale(
      int64_t now_seconds, double older_than_hours,
      const std::set<std::string>& protected_ids,
      std::vector<std::string>* removed_tab_ids = nullptr,
      const std::function<bool(const std::vector<ArchivedTab>&)>& persist = {});

  // ---- split view (spec/split-view.md; the Mac's Store split functions) -------------
  // Selection lives in the window's |session| (the Mac's Store.selections);
  // |now| is seconds since 1970 as a double. A split is one sidebar item whose
  // children are its 2-4 panes; the selected tab is the focused pane.
  using HasPage = std::function<bool(const std::string&)>;
  // What a close or a leaving split asks the caller to do: |select| (when
  // set) is the tab to select next (the caller selects it with SelectItem or
  // its own window logic); |removed| is false when a pinned tab only slept.
  struct SplitOutcome {
    bool done = false;
    bool removed = false;
    std::optional<std::string> select;
  };
  bool CanSplit(const std::string& item_id) const;
  // The split holding |item_id| as a pane (nullptr: not a pane, or unknown).
  const Item* SplitOf(const std::string& item_id) const;
  // The panes of the split |item_id| is in (or is), else just {item_id}.
  std::vector<std::string> PanesOf(const std::string& item_id) const;
  // The pane of split |split_id| used most recently (ties: the first).
  std::optional<std::string> MostRecentPane(const std::string& split_id) const;
  // The tab of the current space (favorites, pinned, today; panes included)
  // with a page used most recently, not in |exclude| (ties: the first).
  std::optional<std::string> MostRecentLoaded(
      const WindowSession& session, const std::set<std::string>& exclude,
      const HasPage& has_page) const;
  // Selects |item_id| (a split selects its most recently used pane): the
  // session's selection and current space, and "used" stamps (every pane of a
  // split on screen counts as active). Returns the tab selected ("" if none).
  std::string SelectItem(WindowSession& session, const std::string& item_id,
                         double now);
  // Makes |other| a pane next to |base| (right after it, before it with
  // |other_first|). Returns the split's id, "" when refused: same tab, a
  // folder/split/favorite, not in a space, shown in another window
  // (|elsewhere|), the split already has 4 panes. |focus| (default |other|)
  // is selected.
  std::string MakeSplit(WindowSession& session, const std::string& base,
                        const std::string& other, bool other_first,
                        std::optional<bool> stacked,
                        const std::optional<std::string>& focus, double now,
                        const std::function<bool(const std::string&)>& elsewhere = {});
  bool RemoveFromSplit(WindowSession& session, const std::string& item_id, double now);
  bool Unsplit(const std::string& split_id);
  bool SetSplitStacked(const std::string& split_id, bool stacked);
  // Ignored unless there is one fraction per pane.
  bool SetSplitFractions(const std::string& split_id, const std::vector<double>& fractions);
  bool RotatePanes(const std::string& split_id);
  // The pane |offset| places from the selected one (wrapping), without
  // selecting it.
  std::optional<std::string> PaneAt(const WindowSession& session, int offset) const;
  // The same, selected.
  std::optional<std::string> FocusPane(WindowSession& session, int offset, double now);
  // Closing a pane: of an unpinned split the tab closes (reopenable) and the
  // split dissolves at one pane; of a pinned split the tab stays, its address
  // returns to its pinned address (the caller tears its page down).
  SplitOutcome ClosePane(WindowSession& session, const std::string& item_id,
                         const HasPage& has_page);
  // x on a pinned tab or split: it leaves the sidebar (Reopen Closed Tab
  // brings its tabs back unpinned, one by one).
  SplitOutcome CloseAndUnpin(WindowSession& session, const std::string& item_id,
                             const HasPage& has_page);
  // Favoriting takes a pane out of its split first; a favorite goes back to
  // the current space's pinned list.
  bool ToggleFavorite(WindowSession& session, const std::string& item_id, double now);
  // Pinning a pane pins its whole split.
  bool TogglePin(const std::string& item_id);
  // A folder goes; what was inside takes its place.
  bool Ungroup(const std::string& folder_id);
  // A tab was selected: its stamps (and a split's other panes') move to |now|.
  void NoteSelected(const std::string& item_id, double now);
  // Import from Another Browser (core/import.h): fills spaces, folders, pins,
  // splits, unpinned tabs and favorites from |plan| by the merging rules
  // there (same-named space filled in, same-named folders merge, a page already
  // in the space or favorites is skipped: importing twice adds nothing).
  importer::Counts ImportMerge(const importer::Plan& plan);

 private:
  Space* MutableSpace(const std::string& space_id);
  std::vector<Item>* MutableSidebarList(const SidebarDestination& destination);
  void PruneSavedSelections();
  Item* MutableItem(const std::string& item_id);

  struct ClosedTab { std::string space_id, url, title; };
  void RememberClosed(const Item& item, const std::string& space_id);
  std::deque<ClosedTab> closed_tabs_;  // Session only, scoped to this store.
  AppState state_;
  bool dirty_ = false;
};

}  // namespace birch::core

#endif  // BIRCH_CORE_STORE_H_
