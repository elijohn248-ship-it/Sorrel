#include "core/store.h"

#include <algorithm>
#include <set>

#include "core/codec.h"
#include "core/lifecycle.h"

namespace birch::core {

namespace {

const Item* FindIn(const std::vector<Item>& items, const std::string& id) {
  for (const Item& it : items) {
    if (it.id == id) {
      return &it;
    }
    if (const Item* c = FindIn(it.children, id)) {
      return c;
    }
  }
  return nullptr;
}

Item* FindInMutable(std::vector<Item>& items, const std::string& id) {
  for (Item& it : items) {
    if (it.id == id) {
      return &it;
    }
    if (Item* c = FindInMutable(it.children, id)) {
      return c;
    }
  }
  return nullptr;
}

// Removes or extracts an item at any depth. A split left with one pane
// dissolves into that tab.
bool RemoveFrom(std::vector<Item>& items, const std::string& id,
                Item* removed = nullptr) {
  for (size_t i = 0; i < items.size(); ++i) {
    if (items[i].id == id) {
      if (removed) {
        *removed = std::move(items[i]);
      }
      items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
      return true;
    }
    if (RemoveFrom(items[i].children, id, removed)) {
      if (items[i].IsSplit()) {
        if (items[i].children.empty()) {
          items.erase(items.begin() + static_cast<std::ptrdiff_t>(i));
        } else if (items[i].children.size() == 1) {
          Item only = std::move(items[i].children.front());
          items[i] = std::move(only);
        } else {
          items[i].split->fractions.clear();
        }
      }
      return true;
    }
  }
  return false;
}

const Item* SplitWithPane(const std::vector<Item>& items, const std::string& id) {
  for (const Item& item : items) {
    if (item.IsSplit() && FindIn(item.children, id)) {
      return &item;
    }
    if (item.is_folder) {
      if (const Item* split = SplitWithPane(item.children, id)) {
        return split;
      }
    }
  }
  return nullptr;
}

void UpdatePinnedAddresses(Item& item, bool pinned) {
  if (item.IsTab()) {
    if (!pinned) {
      item.pinned_url.reset();
    } else if (!item.pinned_url) {
      item.pinned_url = item.url;
    }
    return;
  }
  for (Item& child : item.children) {
    UpdatePinnedAddresses(child, pinned);
  }
}

bool ResetPinnedAddress(Item& item) {
  if (item.IsTab()) {
    if (item.pinned_url && item.url != item.pinned_url) {
      item.url = item.pinned_url;
      return true;
    }
    return false;
  }
  bool changed = false;
  for (Item& child : item.children) {
    changed = ResetPinnedAddress(child) || changed;
  }
  return changed;
}

void AddRows(const std::vector<Item>& items, SidebarRow::Kind kind, int depth,
             const std::string& section, const std::string& parent_id,
             std::vector<SidebarRow>* rows) {
  for (size_t index = 0; index < items.size(); ++index) {
    const Item& it = items[index];
    SidebarRow row;
    row.item_id = it.id;
    row.title = it.DisplayTitle();
    row.depth = depth;
    row.parent_id = parent_id;
    row.index = index;
    row.section = section;
    row.pinned = (section == "pinned");
    row.favorite = (kind == SidebarRow::Kind::kFavorite);
    if (it.is_folder) {
      row.kind = SidebarRow::Kind::kFolder;
      row.expanded = it.expanded;
      rows->push_back(row);
      if (it.expanded) {
        AddRows(it.children, kind, depth + 1, section, it.id, rows);
      }
      continue;
    }
    if (it.IsSplit()) {
      row.kind = SidebarRow::Kind::kSplit;
      row.target_id = it.children.empty() ? std::string() : it.children[0].id;
      row.stacked = it.split ? it.split->stacked : false;
      for (const Item& pane : it.children) {
        row.panes.push_back(pane.id);
        row.pane_titles.push_back(pane.DisplayTitle());
      }
    } else {
      row.kind = kind;
      row.target_id = it.id;
    }
    rows->push_back(row);
  }
}

}  // namespace

std::optional<std::string> WindowSession::SelectedIn(
    const std::string& space_id) const {
  for (const auto& p : selections) {
    if (p.first == space_id) {
      return p.second;
    }
  }
  return std::nullopt;
}

void WindowSession::SetSelected(const std::string& space_id,
                                const std::optional<std::string>& item_id) {
  for (size_t i = 0; i < selections.size(); ++i) {
    if (selections[i].first == space_id) {
      if (item_id) {
        selections[i].second = *item_id;
      } else {
        selections.erase(selections.begin() + static_cast<std::ptrdiff_t>(i));
      }
      return;
    }
  }
  if (item_id) {
    selections.emplace_back(space_id, *item_id);
  }
}

Store::Store(AppState state) : state_(std::move(state)) {}

std::vector<WindowSession> Store::RestoreWindows() const {
  std::vector<WindowSession> out;
  if (state_.windows && !state_.windows->empty()) {
    for (const BrowserWindowState& w : *state_.windows) {
      out.push_back({w.id, w.current_space_id, w.selections});
    }
  } else {
    WindowSession s;
    s.id = NewUuid();
    s.current_space_id = state_.current_space_id;
    for (const Space& sp : state_.spaces) {
      if (sp.selected_id) {
        s.selections.emplace_back(sp.id, *sp.selected_id);
      }
    }
    out.push_back(s);
  }
  std::set<std::string> shown;
  for (WindowSession& w : out) {
    if (!FindSpace(w.current_space_id) && !state_.spaces.empty()) {
      w.current_space_id = state_.spaces[0].id;
    }
    std::vector<std::pair<std::string, std::string>> kept;
    for (const auto& p : w.selections) {
      const Space* sp = FindSpace(p.first);
      bool ok = sp && (IsFavorite(p.second) ||
                       FindIn(sp->pinned, p.second) ||
                       FindIn(sp->today, p.second));
      if (ok) {
        kept.push_back(p);
      }
    }
    w.selections = kept;
    if (std::optional<std::string> sel = w.SelectedIn(w.current_space_id)) {
      if (shown.count(*sel)) {
        w.SetSelected(w.current_space_id, std::nullopt);
      } else {
        shown.insert(*sel);
      }
    }
  }
  return out;
}

size_t Store::FocusedRestoredWindow() const {
  if (!state_.windows) return 0;
  const Space* current = FindSpace(state_.current_space_id);
  if (!current) return 0;
  for (size_t i = 0; i < state_.windows->size(); ++i) {
    const BrowserWindowState& w = (*state_.windows)[i];
    if (w.current_space_id != current->id) continue;
    const WindowSession session{w.id, w.current_space_id, w.selections};
    if (session.SelectedIn(current->id) == current->selected_id) return i;
  }
  return 0;
}

void Store::SnapshotWindows(const std::vector<WindowSession>& open,
                            const WindowSession& focused) {
  std::vector<BrowserWindowState> windows;
  for (const WindowSession& w : open) {
    windows.push_back({w.id, w.current_space_id, w.selections});
  }
  state_.windows = windows;
  state_.current_space_id = focused.current_space_id;
  for (Space& sp : state_.spaces) {
    sp.selected_id = focused.SelectedIn(sp.id);
  }
  dirty_ = true;
}

const Space* Store::FindSpace(const std::string& space_id) const {
  for (const Space& sp : state_.spaces) {
    if (sp.id == space_id) {
      return &sp;
    }
  }
  return nullptr;
}

const Space& Store::CurrentSpace(const WindowSession& session) const {
  const Space* sp = FindSpace(session.current_space_id);
  return sp ? *sp : state_.spaces.front();
}

const Item* Store::FindItem(const std::string& item_id) const {
  if (const Item* f = FindIn(state_.favorites, item_id)) {
    return f;
  }
  for (const Space& sp : state_.spaces) {
    if (const Item* it = FindIn(sp.pinned, item_id)) {
      return it;
    }
    if (const Item* it = FindIn(sp.today, item_id)) {
      return it;
    }
  }
  return nullptr;
}

const Space* Store::SpaceOf(const std::string& item_id) const {
  for (const Space& sp : state_.spaces) {
    if (FindIn(sp.pinned, item_id) || FindIn(sp.today, item_id)) {
      return &sp;
    }
  }
  return nullptr;
}

bool Store::IsFavorite(const std::string& item_id) const {
  return FindIn(state_.favorites, item_id) != nullptr;
}

bool Store::IsPinned(const std::string& item_id) const {
  const Space* space = SpaceOf(item_id);
  return space && FindIn(space->pinned, item_id);
}

std::vector<SidebarRow> Store::SidebarRows(const std::string& space_id) const {
  std::vector<SidebarRow> rows;
  AddRows(state_.favorites, SidebarRow::Kind::kFavorite, 0, "favorites", {}, &rows);
  const Space* sp = FindSpace(space_id);
  if (!sp) {
    return rows;
  }
  AddRows(sp->pinned, SidebarRow::Kind::kPinned, 0, "pinned", {}, &rows);
  SidebarRow sep;
  sep.kind = SidebarRow::Kind::kSeparator;
  rows.push_back(sep);
  AddRows(sp->today, SidebarRow::Kind::kToday, 0, "today", {}, &rows);
  return rows;
}

std::string Store::AddSpace(const std::string& name, const std::string& icon,
                            const std::optional<Theme>& theme) {
  Space space;
  space.id = NewUuid();
  space.name = TrimSpaces(name).empty() ? "New Space" : name;
  space.icon = icon.empty() ? "✨" : icon;
  const auto& presets = Theme::Presets();
  space.theme = theme.value_or(presets[state_.spaces.size() % presets.size()]);
  state_.spaces.push_back(std::move(space));
  dirty_ = true;
  return state_.spaces.back().id;
}

bool Store::EditSpace(const std::string& space_id,
                      const std::optional<std::string>& name,
                      const std::optional<std::string>& icon,
                      const std::optional<Theme>& theme) {
  Space* space = MutableSpace(space_id);
  if (!space) {
    return false;
  }
  if (name && !TrimSpaces(*name).empty() && space->name != *name) {
    space->name = *name;
    dirty_ = true;
  }
  if (icon && !icon->empty() && space->icon != *icon) {
    space->icon = *icon;
    dirty_ = true;
  }
  if (theme) {
    space->theme = *theme;
    dirty_ = true;
  }
  return true;
}

bool Store::MoveSpace(const std::string& space_id, size_t index) {
  auto& spaces = state_.spaces;
  const auto source = std::find_if(spaces.begin(), spaces.end(),
      [&space_id](const Space& space) { return space.id == space_id; });
  if (source == spaces.end()) {
    return false;
  }
  const auto target = spaces.begin() +
      static_cast<std::ptrdiff_t>(std::min(index, spaces.size() - 1));
  if (source < target) {
    std::rotate(source, source + 1, target + 1);
  } else if (source > target) {
    std::rotate(target, source, source + 1);
  } else {
    return true;
  }
  dirty_ = true;
  return true;
}

bool Store::DeleteSpace(std::string space_id, std::string* next_space_id) {
  auto& spaces = state_.spaces;
  if (spaces.size() <= 1) {
    return false;
  }
  const auto it = std::find_if(spaces.begin(), spaces.end(),
      [&space_id](const Space& space) { return space.id == space_id; });
  if (it == spaces.end()) {
    return false;
  }
  const size_t idx = static_cast<size_t>(it - spaces.begin());
  spaces.erase(it);
  const std::string replacement = spaces[idx > 0 ? idx - 1 : 0].id;
  if (state_.current_space_id == space_id) {
    state_.current_space_id = replacement;
  }
  if (state_.windows) {
    for (BrowserWindowState& w : *state_.windows) {
      if (w.current_space_id == space_id) {
        w.current_space_id = replacement;
      }
    }
  }
  PruneSavedSelections();
  dirty_ = true;
  if (next_space_id) {
    *next_space_id = replacement;
  }
  return true;
}

namespace {
void CollectLeafIds(const std::vector<Item>& items,
                    std::vector<std::string>* out) {
  for (const Item& item : items) {
    if (item.IsTab()) {
      out->push_back(item.id);
    } else {
      CollectLeafIds(item.children, out);
    }
  }
}
}  // namespace

std::vector<std::string> Store::SpaceTabIds(const std::string& space_id) const {
  std::vector<std::string> out;
  const Space* space = FindSpace(space_id);
  if (!space) {
    return out;
  }
  CollectLeafIds(space->pinned, &out);
  CollectLeafIds(space->today, &out);
  return out;
}

size_t Store::SpaceConfirmTabCount(const std::string& space_id) const {
  const Space* space = FindSpace(space_id);
  if (!space) {
    return 0;
  }
  std::vector<std::string> pinned_tabs;
  CollectLeafIds(space->pinned, &pinned_tabs);
  return pinned_tabs.size() + space->today.size();
}

bool Store::SetSeparateLogins(const std::string& space_id, bool separate) {
  Space* space = MutableSpace(space_id);
  if (!space) {
    return false;
  }
  if (separate != space->profile_id.has_value()) {
    space->profile_id = separate ? std::optional{NewUuid()} : std::nullopt;
    dirty_ = true;
  }
  return true;
}

std::string Store::AddFolder(const std::string& space_id,
                             const std::string& title,
                             const std::string& parent_folder_id) {
  Space* space = MutableSpace(space_id);
  if (!space) {
    return {};
  }
  std::vector<Item>* list = &space->pinned;
  if (!parent_folder_id.empty()) {
    Item* folder = FindInMutable(space->pinned, parent_folder_id);
    if (!folder || !folder->is_folder) {
      return {};
    }
    folder->expanded = true;
    list = &folder->children;
  }
  Item folder;
  folder.id = NewUuid();
  folder.is_folder = true;
  folder.title = title;
  folder.last_active = NowSeconds();
  list->push_back(std::move(folder));
  dirty_ = true;
  return list->back().id;
}

bool Store::RenameItem(const std::string& item_id, const std::string& text) {
  Item* it = MutableItem(item_id);
  if (!it || it->IsSplit()) {
    return false;
  }
  const std::string trimmed = TrimSpaces(text);
  if (it->is_folder) {
    if (!trimmed.empty() && it->title != trimmed) {
      it->title = trimmed;
      dirty_ = true;
    }
    return true;
  }
  const std::optional<std::string> next =
      (trimmed.empty() || trimmed == it->title)
          ? std::nullopt
          : std::optional<std::string>(trimmed);
  if (it->custom_title != next) {
    it->custom_title = next;
    dirty_ = true;
  }
  return true;
}

bool Store::SetFolderExpanded(const std::string& folder_id, bool expanded) {
  Item* folder = MutableItem(folder_id);
  if (!folder || !folder->is_folder) {
    return false;
  }
  if (folder->expanded != expanded) {
    folder->expanded = expanded;
    dirty_ = true;
  }
  return true;
}

bool Store::MoveItem(const std::string& item_id,
                     const SidebarDestination& destination,
                     std::optional<size_t> index) {
  const SidebarSection section = destination.section;
  std::vector<Item>* source = nullptr;
  if (IsFavorite(item_id)) {
    source = &state_.favorites;
  } else if (const Space* space = SpaceOf(item_id)) {
    Space* mutable_space = MutableSpace(space->id);
    source = FindIn(space->pinned, item_id) ? &mutable_space->pinned
                                           : &mutable_space->today;
  }
  if (!source || !MutableSidebarList(destination)) {
    return false;
  }

  Item* item = FindInMutable(*source, item_id);
  if (section != SidebarSection::kFavorites) {
    if (const Item* split = SplitWithPane(*source, item_id)) {
      item = FindInMutable(*source, split->id);
    }
  }
  if ((section == SidebarSection::kFavorites && !item->IsTab()) ||
      (section == SidebarSection::kToday && item->is_folder) ||
      (section == SidebarSection::kFolder &&
       (item->id == destination.folder_id ||
        FindIn(item->children, destination.folder_id)))) {
    return false;
  }

  Item moved;
  const std::string moving_id = item->id;
  RemoveFrom(*source, moving_id, &moved);
  // Erasing an item can shift the destination folder in its owning vector.
  auto& target = *MutableSidebarList(destination);
  UpdatePinnedAddresses(moved, section != SidebarSection::kToday);
  const size_t slot = std::min(index.value_or(target.size()), target.size());
  target.insert(target.begin() + static_cast<std::ptrdiff_t>(slot),
                std::move(moved));
  PruneSavedSelections();
  dirty_ = true;
  return true;
}

std::string Store::AddTab(const std::string& space_id, const std::string& url,
                          const std::string& title) {
  return AddTabAfter(space_id, url, title, {});
}

std::string Store::AddTabAfter(const std::string& space_id,
                               const std::string& url,
                               const std::string& title,
                               const std::string& after_id) {
  for (Space& sp : state_.spaces) {
    if (sp.id == space_id) {
      Item tab = Item::NewTab(bundled_page::Current(url), title);
      std::string id = tab.id;
      auto pos = sp.today.begin();
      if (!after_id.empty()) {
        const Item* split = SplitWithPane(sp.today, after_id);
        const std::string& unit_id = split ? split->id : after_id;
        auto it = std::find_if(sp.today.begin(), sp.today.end(),
                               [&](const Item& item) { return item.id == unit_id; });
        if (it != sp.today.end()) {
          pos = it + 1;
        }
      }
      sp.today.insert(pos, std::move(tab));
      dirty_ = true;
      return id;
    }
  }
  return std::string();
}

bool Store::SetPinnedUrl(const std::string& item_id, const std::string& url) {
  if (!IsFavorite(item_id) && !IsPinned(item_id)) {
    return false;
  }
  Item* it = MutableItem(item_id);
  if (!it || !it->IsTab()) {
    return false;
  }
  const std::string saved = bundled_page::Saved(url);
  if (it->pinned_url != saved) {
    it->pinned_url = saved;
    dirty_ = true;
  }
  return true;
}

bool Store::ResetToPinnedUrl(const std::string& item_id) {
  if (!IsFavorite(item_id) && !IsPinned(item_id)) {
    return false;
  }
  Item* it = MutableItem(item_id);
  if (!it || !it->IsTab() || !it->pinned_url) {
    return false;
  }
  if (it->url != it->pinned_url) {
    it->url = it->pinned_url;
    dirty_ = true;
  }
  return true;
}

Store::CloseResult Store::CloseTab(const std::string& item_id) {
  if (IsFavorite(item_id) || IsPinned(item_id)) {
    dirty_ = ResetPinnedAddress(*MutableItem(item_id)) || dirty_;
    return CloseResult::kKeptPinned;
  }
  // The supplied id may refer to an item erased by RemoveFrom.
  const std::string id = item_id;
  for (Space& sp : state_.spaces) {
    Item removed;
    if (RemoveFrom(sp.today, id, &removed)) {
      RememberClosed(removed, sp.id);
      PruneSavedSelections();
      dirty_ = true;
      return CloseResult::kRemoved;
    }
  }
  return CloseResult::kNotFound;
}

void Store::RememberClosed(const Item& item, const std::string& space_id) {
  if (item.IsTab() && item.url && !item.url->empty()) {
    closed_tabs_.push_back({space_id, *item.url, item.DisplayTitle()});
    if (closed_tabs_.size() > 50) closed_tabs_.pop_front();
  }
  for (const auto& child : item.children) RememberClosed(child, space_id);
}

std::optional<std::string> Store::ReopenClosedTab(
    const std::string& current_space_id) {
  while (!closed_tabs_.empty()) {
    ClosedTab tab = std::move(closed_tabs_.back());
    closed_tabs_.pop_back();
    // A tab closed before its Space was deleted reopens in the current Space.
    const std::string& destination = FindSpace(tab.space_id) ? tab.space_id :
        (current_space_id.empty() ? state_.current_space_id : current_space_id);
    auto id = AddTab(destination, tab.url, tab.title);
    if (!id.empty()) return id;
  }
  return std::nullopt;
}

std::optional<std::string> Store::NeighbourAfterClose(
    const std::string& space_id, const std::string& item_id,
    const std::function<bool(const std::string&)>& skip) const {
  const Space* sp = FindSpace(space_id);
  if (!sp) {
    return std::nullopt;
  }
  const std::vector<Item>& today = sp->today;
  for (size_t i = 0; i < today.size(); ++i) {
    bool here = today[i].id == item_id || FindIn(today[i].children, item_id);
    if (!here) {
      continue;
    }
    auto target = [](const Item& it) {
      return it.IsSplit() && !it.children.empty() ? it.children[0].id : it.id;
    };
    if (today[i].IsSplit() && today[i].children.size() > 1) {
      for (const Item& pane : today[i].children) {
        if (pane.id != item_id) {
          return pane.id;
        }
      }
    }
    for (size_t below = i + 1; below < today.size(); ++below) {
      if (!skip || !skip(target(today[below]))) return target(today[below]);
    }
    for (size_t above = i; above-- > 0;) {
      if (!skip || !skip(target(today[above]))) return target(today[above]);
    }
    return std::nullopt;
  }
  return std::nullopt;
}

void Store::UpdatePage(const std::string& item_id,
                       const std::optional<std::string>& url,
                       const std::optional<std::string>& title) {
  Item* it = MutableItem(item_id);
  if (!it) {
    return;
  }
  if (url && it->url != bundled_page::Saved(*url)) {
    it->url = bundled_page::Saved(*url);
    dirty_ = true;
  }
  if (title && it->title != *title) {
    it->title = *title;
    dirty_ = true;
  }
}

void Store::Touch(const std::string& item_id, int64_t now_seconds) {
  if (Item* it = MutableItem(item_id)) {
    it->last_active = now_seconds;
    dirty_ = true;
  }
}

std::vector<ArchivedTab> Store::ArchiveStale(
    int64_t now_seconds, double older_than_hours,
    const std::set<std::string>& protected_ids,
    std::vector<std::string>* removed_tab_ids,
    const std::function<bool(const std::vector<ArchivedTab>&)>& persist) {
  std::vector<ArchivedTab> archived;
  if (removed_tab_ids) {
    removed_tab_ids->clear();
  }
  std::set<std::string> removals;
  const auto can_archive = [&](const Item& tab) {
    return tab.IsTab() && !protected_ids.contains(tab.id) &&
           IsPastIdleLimit(tab.last_active, now_seconds, older_than_hours * 3600);
  };
  for (const Space& space : state_.spaces) {
    const auto archive_tab = [&](const Item& tab) {
      if (tab.url && IsWebAddress(*tab.url)) {
        archived.push_back({*tab.url, tab.DisplayTitle(), space.id, now_seconds});
      }
      if (removed_tab_ids) removed_tab_ids->push_back(tab.id);
    };
    for (const Item& entry : space.today) {
      if (entry.IsSplit()) {
        if (entry.children.empty() || protected_ids.contains(entry.id) ||
            !std::all_of(entry.children.begin(), entry.children.end(), can_archive)) continue;
        for (const Item& pane : entry.children) archive_tab(pane);
      } else {
        if (!can_archive(entry)) continue;
        archive_tab(entry);
      }
      removals.insert(entry.id);
    }
  }
  std::reverse(archived.begin(), archived.end());
  if (!archived.empty() && persist && !persist(archived)) {
    if (removed_tab_ids) removed_tab_ids->clear();
    return {};
  }
  if (!removals.empty()) {
    for (Space& space : state_.spaces) {
      std::erase_if(space.today, [&](const Item& entry) { return removals.contains(entry.id); });
    }
    PruneSavedSelections();
    dirty_ = true;
  }
  return archived;
}

Space* Store::MutableSpace(const std::string& space_id) {
  for (Space& space : state_.spaces) {
    if (space.id == space_id) {
      return &space;
    }
  }
  return nullptr;
}

std::vector<Item>* Store::MutableSidebarList(
    const SidebarDestination& destination) {
  if (destination.section == SidebarSection::kFavorites) {
    return &state_.favorites;
  }
  Space* space = MutableSpace(destination.space_id);
  if (!space) {
    return nullptr;
  }
  if (destination.section == SidebarSection::kPinned) {
    return &space->pinned;
  }
  if (destination.section == SidebarSection::kToday) {
    return &space->today;
  }
  Item* folder = FindInMutable(space->pinned, destination.folder_id);
  return folder && folder->is_folder ? &folder->children : nullptr;
}

void Store::PruneSavedSelections() {
  const auto valid = [&](const std::string& space_id, const std::string& item_id) {
    const Space* space = FindSpace(space_id);
    return space && (IsFavorite(item_id) || FindIn(space->pinned, item_id) ||
                     FindIn(space->today, item_id));
  };
  for (Space& space : state_.spaces) {
    if (space.selected_id && !valid(space.id, *space.selected_id)) {
      space.selected_id.reset();
    }
  }
  if (state_.windows) {
    for (BrowserWindowState& window : *state_.windows) {
      std::erase_if(window.selections, [&](const auto& selection) {
        return !valid(selection.first, selection.second);
      });
    }
  }
}

Item* Store::MutableItem(const std::string& item_id) {
  if (Item* f = FindInMutable(state_.favorites, item_id)) {
    return f;
  }
  for (Space& sp : state_.spaces) {
    if (Item* it = FindInMutable(sp.pinned, item_id)) {
      return it;
    }
    if (Item* it = FindInMutable(sp.today, item_id)) {
      return it;
    }
  }
  return nullptr;
}

}  // namespace birch::core

namespace birch::core {
bool Store::SetSidebarWidth(int width) {
  if (state_.sidebar_width == width) return false;
  state_.sidebar_width = width;
  dirty_ = true;
  return true;
}

void Store::SetSidebarCollapsed(bool collapsed) {
  if(state_.sidebar_collapsed!=collapsed) {state_.sidebar_collapsed=collapsed;dirty_=true;}
}
}

// ---- split view (spec/split-view.md) -----------------------------------------------------------
// A port of the Mac's Store split functions (Models.swift): the same rules in
// the same order, over this store's lists. Selection is the window session's.
namespace birch::core {
namespace {

// The list holding |id| (looking into folders, never into splits) and its index.
bool LocateIn(std::vector<Item>& items, const std::string& id,
              std::vector<Item>** list, size_t* index) {
  for (size_t i = 0; i < items.size(); ++i) {
    if (items[i].id == id) {
      *list = &items;
      *index = i;
      return true;
    }
    if (items[i].is_folder && LocateIn(items[i].children, id, list, index)) {
      return true;
    }
  }
  return false;
}

bool LocateTop(AppState& state, const std::string& id, std::vector<Item>** list,
               size_t* index) {
  if (LocateIn(state.favorites, id, list, index)) return true;
  for (Space& sp : state.spaces) {
    if (LocateIn(sp.pinned, id, list, index) || LocateIn(sp.today, id, list, index)) {
      return true;
    }
  }
  return false;
}

double UsedOf(const Item& item) {
  return std::max(item.used, static_cast<double>(item.last_active));
}

// The tabs under |items| in sidebar order (folders and splits opened up).
void CollectLeaves(const std::vector<Item>& items, std::vector<const Item*>* out) {
  for (const Item& item : items) {
    if (item.is_folder || item.IsSplit()) {
      CollectLeaves(item.children, out);
    } else {
      out->push_back(&item);
    }
  }
}

void ForgetSelections(WindowSession& session, const std::set<std::string>& ids) {
  std::erase_if(session.selections, [&](const auto& pair) { return ids.count(pair.second) > 0; });
}

void CollectIds(const Item& item, std::set<std::string>* ids) {
  ids->insert(item.id);
  for (const Item& child : item.children) CollectIds(child, ids);
}

}  // namespace

bool Store::CanSplit(const std::string& item_id) const {
  const Item* item = FindItem(item_id);
  return item && !item->is_folder && !item->IsSplit() && !IsFavorite(item_id) &&
         SpaceOf(item_id) != nullptr;
}

const Item* Store::SplitOf(const std::string& item_id) const {
  for (const Space& sp : state_.spaces) {
    if (const Item* split = SplitWithPane(sp.pinned, item_id)) return split;
    if (const Item* split = SplitWithPane(sp.today, item_id)) return split;
  }
  return nullptr;
}

std::vector<std::string> Store::PanesOf(const std::string& item_id) const {
  const Item* item = FindItem(item_id);
  const Item* split = item && item->IsSplit() ? item : SplitOf(item_id);
  std::vector<std::string> out;
  if (!split) {
    out.push_back(item_id);
    return out;
  }
  for (const Item& pane : split->children) out.push_back(pane.id);
  return out;
}

std::optional<std::string> Store::MostRecentPane(const std::string& split_id) const {
  const Item* split = FindItem(split_id);
  if (!split || !split->IsSplit() || split->children.empty()) return std::nullopt;
  const Item* best = &split->children[0];
  for (const Item& pane : split->children) {
    if (UsedOf(pane) > UsedOf(*best)) best = &pane;
  }
  return best->id;
}

std::optional<std::string> Store::MostRecentLoaded(
    const WindowSession& session, const std::set<std::string>& exclude,
    const HasPage& has_page) const {
  std::vector<const Item*> order;
  CollectLeaves(state_.favorites, &order);
  const Space& space = CurrentSpace(session);
  CollectLeaves(space.pinned, &order);
  CollectLeaves(space.today, &order);
  const Item* best = nullptr;
  for (const Item* item : order) {
    if (exclude.count(item->id) || !has_page || !has_page(item->id)) continue;
    if (!best || UsedOf(*item) > UsedOf(*best)) best = item;
  }
  return best ? std::optional<std::string>(best->id) : std::nullopt;
}

void Store::NoteSelected(const std::string& item_id, double now) {
  Item* item = MutableItem(item_id);
  if (!item) return;
  // Every pane of a split on screen is active, so none of them counts as idle.
  if (const Item* split = SplitOf(item_id)) {
    for (const Item& pane : split->children) {
      if (pane.id == item_id) continue;
      if (Item* other = MutableItem(pane.id)) {
        other->used = now - 0.001;
        other->last_active = static_cast<int64_t>(now);
      }
    }
  }
  item = MutableItem(item_id);
  item->used = now;
  item->last_active = static_cast<int64_t>(now);
  dirty_ = true;
}

std::string Store::SelectItem(WindowSession& session, const std::string& item_id,
                              double now) {
  const Item* item = FindItem(item_id);
  if (!item) return std::string();
  std::string target = item_id;
  if (item->IsSplit()) {
    std::optional<std::string> pane = MostRecentPane(item_id);
    if (!pane) return std::string();
    target = *pane;
  }
  if (const Space* sp = SpaceOf(target)) {
    if (sp->id != session.current_space_id) session.current_space_id = sp->id;
  }
  NoteSelected(target, now);
  session.SetSelected(CurrentSpace(session).id, target);
  return target;
}

namespace {
// Takes |id| out of its split. One pane left: the split becomes that tab.
// |list|/|index| are where the split (or the tab left behind) now sits.
bool DetachFromSplitIn(AppState& state, const std::string& id, Item* out,
                       std::vector<Item>** list, size_t* index) {
  Item* split = nullptr;
  std::vector<Item>* holder = nullptr;
  size_t at = 0;
  for (Space& sp : state.spaces) {
    for (std::vector<Item>* l : {&sp.pinned, &sp.today}) {
      if (const Item* found = SplitWithPane(*l, id)) {
        split = FindInMutable(*l, found->id);
        break;
      }
    }
    if (split) break;
  }
  if (!split || !LocateTop(state, split->id, &holder, &at)) return false;
  auto it = std::find_if(split->children.begin(), split->children.end(),
                         [&](const Item& c) { return c.id == id; });
  if (it == split->children.end()) return false;
  *out = std::move(*it);
  split->children.erase(it);
  split->split->fractions.clear();
  if (split->children.size() == 1) {
    Item last = std::move(split->children[0]);
    (*holder)[at] = std::move(last);
  }
  *list = holder;
  *index = at;
  return true;
}
}  // namespace

std::string Store::MakeSplit(WindowSession& session, const std::string& base,
                             const std::string& other, bool other_first,
                             std::optional<bool> stacked,
                             const std::optional<std::string>& focus, double now,
                             const std::function<bool(const std::string&)>& elsewhere) {
  if (base == other || !CanSplit(base) || !CanSplit(other)) return std::string();
  if (elsewhere && (elsewhere(base) || elsewhere(other))) return std::string();
  const std::string chosen_focus = focus.value_or(other);
  std::vector<Item>* list = nullptr;
  size_t index = 0;
  auto finish = [&](const std::string& split_id) {
    const bool pinned = IsPinned(split_id);
    if (Item* sv = MutableItem(split_id)) {
      for (Item& pane : sv->children) {
        if (pinned) {
          if (!pane.pinned_url) pane.pinned_url = pane.url;
        } else {
          pane.pinned_url.reset();
        }
      }
    }
    dirty_ = true;
    SelectItem(session, chosen_focus, now);
    return split_id;
  };
  if (const Item* existing = SplitOf(base)) {
    const std::string split_id = existing->id;
    const Item* other_split = SplitOf(other);
    if (other_split && other_split->id == split_id) {
      if (stacked) MutableItem(split_id)->split->stacked = *stacked;
      dirty_ = true;
      SelectItem(session, chosen_focus, now);
      return split_id;
    }
    if (existing->children.size() >= SplitLayout::kMaxPanes) return std::string();
    Item moved;
    if (other_split) {
      if (!DetachFromSplitIn(state_, other, &moved, &list, &index)) return std::string();
    } else {
      if (!LocateTop(state_, other, &list, &index)) return std::string();
      moved = std::move((*list)[index]);
      list->erase(list->begin() + static_cast<std::ptrdiff_t>(index));
    }
    Item* sv = MutableItem(split_id);
    if (!sv) return std::string();
    size_t at = sv->children.size() - 1;
    for (size_t i = 0; i < sv->children.size(); ++i) {
      if (sv->children[i].id == base) at = i;
    }
    sv->children.insert(sv->children.begin() +
                            static_cast<std::ptrdiff_t>(other_first ? at : at + 1),
                        std::move(moved));
    sv->split->fractions.clear();
    if (stacked) sv->split->stacked = *stacked;
    return finish(split_id);
  }
  // `other` leaves wherever it was first, so `base`'s place is read after that.
  Item moved;
  if (SplitOf(other)) {
    if (!DetachFromSplitIn(state_, other, &moved, &list, &index)) return std::string();
  } else {
    if (!LocateTop(state_, other, &list, &index)) return std::string();
    moved = std::move((*list)[index]);
    list->erase(list->begin() + static_cast<std::ptrdiff_t>(index));
  }
  if (!LocateTop(state_, base, &list, &index)) return std::string();
  Item base_item = std::move((*list)[index]);
  Item sv;
  sv.id = NewUuid();
  sv.split = SplitLayout{stacked.value_or(false), {}};
  sv.last_active = NowSeconds();
  if (other_first) {
    sv.children.push_back(std::move(moved));
    sv.children.push_back(std::move(base_item));
  } else {
    sv.children.push_back(std::move(base_item));
    sv.children.push_back(std::move(moved));
  }
  const std::string split_id = sv.id;
  (*list)[index] = std::move(sv);
  return finish(split_id);
}

bool Store::RemoveFromSplit(WindowSession& session, const std::string& item_id,
                            double now) {
  const Item* split = SplitOf(item_id);
  if (!split) return false;
  const bool was_selected =
      session.SelectedIn(CurrentSpace(session).id) == std::optional<std::string>(item_id);
  const Item* sibling = nullptr;
  for (const Item& pane : split->children) {
    if (pane.id != item_id && (!sibling || UsedOf(pane) > UsedOf(*sibling))) sibling = &pane;
  }
  const std::string sibling_id = sibling ? sibling->id : std::string();
  Item moved;
  std::vector<Item>* list = nullptr;
  size_t index = 0;
  if (!DetachFromSplitIn(state_, item_id, &moved, &list, &index)) return false;
  const bool today = list != nullptr && [&] {
    for (Space& sp : state_.spaces) {
      if (list == &sp.today) return true;
    }
    return false;
  }();
  if (today) {
    moved.pinned_url.reset();
  } else if (!moved.pinned_url) {
    moved.pinned_url = moved.url;
  }
  list->insert(list->begin() + static_cast<std::ptrdiff_t>(std::min(index + 1, list->size())),
               std::move(moved));
  dirty_ = true;
  // Focus stays with the tabs that are still side by side.
  if (was_selected && !sibling_id.empty()) SelectItem(session, sibling_id, now);
  return true;
}

bool Store::Unsplit(const std::string& split_id) {
  std::vector<Item>* list = nullptr;
  size_t index = 0;
  if (!LocateTop(state_, split_id, &list, &index) || !(*list)[index].IsSplit()) return false;
  std::vector<Item> kids = std::move((*list)[index].children);
  list->erase(list->begin() + static_cast<std::ptrdiff_t>(index));
  list->insert(list->begin() + static_cast<std::ptrdiff_t>(index),
               std::make_move_iterator(kids.begin()), std::make_move_iterator(kids.end()));
  dirty_ = true;
  return true;
}

bool Store::SetSplitStacked(const std::string& split_id, bool stacked) {
  Item* split = MutableItem(split_id);
  if (!split || !split->IsSplit()) return false;
  split->split->stacked = stacked;
  dirty_ = true;
  return true;
}

bool Store::SetSplitFractions(const std::string& split_id,
                              const std::vector<double>& fractions) {
  Item* split = MutableItem(split_id);
  if (!split || !split->IsSplit() || fractions.size() != split->children.size()) return false;
  split->split->fractions = fractions;
  dirty_ = true;
  return true;
}

bool Store::RotatePanes(const std::string& split_id) {
  Item* split = MutableItem(split_id);
  if (!split || !split->IsSplit() || split->children.size() < 2) return false;
  std::rotate(split->children.begin(), split->children.begin() + 1, split->children.end());
  std::vector<double>& f = split->split->fractions;
  if (f.size() == split->children.size()) std::rotate(f.begin(), f.begin() + 1, f.end());
  dirty_ = true;
  return true;
}

std::optional<std::string> Store::PaneAt(const WindowSession& session, int offset) const {
  std::optional<std::string> sel = session.SelectedIn(CurrentSpace(session).id);
  if (!sel) return std::nullopt;
  const Item* split = SplitOf(*sel);
  if (!split) return std::nullopt;
  const int n = static_cast<int>(split->children.size());
  int at = 0;
  for (int i = 0; i < n; ++i) {
    if (split->children[static_cast<size_t>(i)].id == *sel) at = i;
  }
  return split->children[static_cast<size_t>(((at + offset) % n + n) % n)].id;
}

std::optional<std::string> Store::FocusPane(WindowSession& session, int offset, double now) {
  std::optional<std::string> target = PaneAt(session, offset);
  if (!target) return std::nullopt;
  return SelectItem(session, *target, now);
}

Store::SplitOutcome Store::ClosePane(WindowSession& session, const std::string& item_id,
                                     const HasPage& has_page) {
  SplitOutcome out;
  const Item* split = SplitOf(item_id);
  if (!split) return out;
  const std::string split_id = split->id;
  const std::string space_id = SpaceOf(item_id)->id;
  const bool was_selected =
      session.SelectedIn(CurrentSpace(session).id) == std::optional<std::string>(item_id);
  out.done = true;
  if (!IsPinned(split_id)) {
    const Item* sibling = nullptr;
    for (const Item& pane : split->children) {
      if (pane.id != item_id && (!sibling || UsedOf(pane) > UsedOf(*sibling))) sibling = &pane;
    }
    const std::string sibling_id = sibling ? sibling->id : std::string();
    Item removed;
    std::vector<Item>* list = nullptr;
    size_t index = 0;
    if (!DetachFromSplitIn(state_, item_id, &removed, &list, &index)) {
      out.done = false;
      return out;
    }
    RememberClosed(removed, space_id);
    ForgetSelections(session, {item_id});
    PruneSavedSelections();
    dirty_ = true;
    out.removed = true;
    if (was_selected && !sibling_id.empty()) out.select = sibling_id;
    return out;
  }
  // A pinned split keeps its tabs: the pane sleeps and returns to its address.
  if (Item* pane = MutableItem(item_id)) {
    dirty_ = ResetPinnedAddress(*pane) || dirty_;
  }
  if (was_selected) {
    // In a pinned split view, focus moves to a pane that is still open.
    for (const Item& pane : FindItem(split_id)->children) {
      if (pane.id != item_id && has_page && has_page(pane.id)) {
        out.select = pane.id;
        break;
      }
    }
    if (!out.select) out.select = MostRecentLoaded(session, {item_id}, has_page);
  }
  return out;
}

Store::SplitOutcome Store::CloseAndUnpin(WindowSession& session, const std::string& item_id,
                                         const HasPage& has_page) {
  SplitOutcome out;
  const Item* item = FindItem(item_id);
  if (!item || item->is_folder || !IsPinned(item_id)) return out;
  const std::string space_id = SpaceOf(item_id)->id;
  const std::optional<std::string> selected = session.SelectedIn(CurrentSpace(session).id);
  std::set<std::string> gone;
  std::vector<Item>* list = nullptr;
  size_t index = 0;
  if (item->IsSplit()) {
    CollectIds(*item, &gone);
    if (!LocateTop(state_, item_id, &list, &index)) return out;
    Item split = std::move((*list)[index]);
    list->erase(list->begin() + static_cast<std::ptrdiff_t>(index));
    RememberClosed(split, space_id);
    out.done = out.removed = true;
    ForgetSelections(session, gone);
    PruneSavedSelections();
    dirty_ = true;
    if (selected && gone.count(*selected)) {
      out.select = MostRecentLoaded(session, gone, has_page);
    }
    return out;
  }
  const Item* split = SplitOf(item_id);
  std::string sibling_id;
  if (split) {
    const Item* sibling = nullptr;
    for (const Item& pane : split->children) {
      if (pane.id != item_id && has_page && has_page(pane.id) &&
          (!sibling || UsedOf(pane) > UsedOf(*sibling))) {
        sibling = &pane;
      }
    }
    if (sibling) sibling_id = sibling->id;
  }
  Item removed;
  if (split) {
    if (!DetachFromSplitIn(state_, item_id, &removed, &list, &index)) return out;
  } else {
    if (!LocateTop(state_, item_id, &list, &index)) return out;
    removed = std::move((*list)[index]);
    list->erase(list->begin() + static_cast<std::ptrdiff_t>(index));
  }
  RememberClosed(removed, space_id);
  out.done = out.removed = true;
  ForgetSelections(session, {item_id});
  PruneSavedSelections();
  dirty_ = true;
  if (selected == std::optional<std::string>(item_id)) {
    out.select = !sibling_id.empty() ? std::optional<std::string>(sibling_id)
                                     : MostRecentLoaded(session, {item_id}, has_page);
  }
  return out;
}

bool Store::ToggleFavorite(WindowSession& session, const std::string& item_id, double now) {
  const Item* item = FindItem(item_id);
  if (!item || item->is_folder || item->IsSplit()) return false;
  // Favorites are single tabs, so a tab leaves its split view first.
  if (SplitOf(item_id)) RemoveFromSplit(session, item_id, now);
  SidebarDestination dest;
  if (IsFavorite(item_id)) {
    dest.section = SidebarSection::kPinned;
    dest.space_id = CurrentSpace(session).id;
  } else {
    dest.section = SidebarSection::kFavorites;
  }
  return MoveItem(item_id, dest);
}

bool Store::TogglePin(const std::string& item_id) {
  const Item* split = SplitOf(item_id);
  const std::string unit = split ? split->id : item_id;  // a pane pins its whole split
  const Item* item = FindItem(unit);
  const Space* space = SpaceOf(unit);
  if (!item || item->is_folder || IsFavorite(unit) || !space) return false;
  SidebarDestination dest;
  dest.space_id = space->id;
  if (IsPinned(unit)) {
    dest.section = SidebarSection::kToday;
    return MoveItem(unit, dest, 0);
  }
  dest.section = SidebarSection::kPinned;
  return MoveItem(unit, dest);
}

bool Store::Ungroup(const std::string& folder_id) {
  std::vector<Item>* list = nullptr;
  size_t index = 0;
  if (!LocateTop(state_, folder_id, &list, &index) || !(*list)[index].is_folder) return false;
  std::vector<Item> kids = std::move((*list)[index].children);
  list->erase(list->begin() + static_cast<std::ptrdiff_t>(index));
  list->insert(list->begin() + static_cast<std::ptrdiff_t>(index),
               std::make_move_iterator(kids.begin()), std::make_move_iterator(kids.end()));
  dirty_ = true;
  return true;
}

}  // namespace birch::core
