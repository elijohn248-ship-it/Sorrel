#include "tests/spec/split_spec.h"

#include <chrono>
#include <functional>
#include <map>
#include <set>

#include "core/codec.h"
#include "core/store.h"

namespace birch::core::spec {

namespace {

double Now() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// The fixture's tabs are named by their titles ("a".."h"). The runner stands
// in for the Mac's window: pages exist for the panes on screen, a pinned
// tab's close tears its page down, and a selection makes every pane of the
// split on screen get a page.
struct Lab {
  Store store;
  WindowSession session;
  std::string space_id;
  std::map<std::string, std::string> ids;  // label -> item id
  std::set<std::string> pages;             // item ids with a live page

  static AppState Make(std::string* space_id) {
    AppState state;
    Space space;
    space.id = NewUuid();
    space.name = "Spec split";
    *space_id = space.id;
    state.spaces.push_back(space);
    state.current_space_id = space.id;
    return state;
  }
  explicit Lab(std::string space) : store(Make(&space)), space_id(space) {
    session.id = NewUuid();
    session.current_space_id = space_id;
  }

  std::string Id(const std::string& label) const { return ids.at(label); }
  std::string Label(const std::string& id) const {
    for (const auto& kv : ids) {
      if (kv.second == id) return kv.first;
    }
    return std::string();
  }
  std::optional<std::string> Selected() const { return session.SelectedIn(space_id); }
  bool HasPage(const std::string& id) const { return pages.count(id) > 0; }
  // What the window does after any change: the panes on screen have pages.
  void Sync() {
    if (std::optional<std::string> sel = Selected()) {
      for (const std::string& pane : store.PanesOf(*sel)) pages.insert(pane);
    }
  }
  Store::HasPage Pages() const {
    return [this](const std::string& id) { return HasPage(id); };
  }
  void Select(const std::string& id) {
    store.SelectItem(session, id, Now());
    Sync();
  }

  Json Shape(const std::vector<Item>& list) const {
    Json out = Json::array();
    for (const Item& item : list) {
      if (item.IsSplit()) {
        Json titles = Json::array();
        for (const Item& c : item.children) titles.push_back(c.title);
        Json fractions = Json::array();
        for (double f : item.split->fractions) fractions.push_back(f);
        out.push_back({{"split", titles}, {"stacked", item.split->stacked}, {"fractions", fractions}});
      } else if (item.is_folder) {
        out.push_back({{"folder", item.title}, {"children", Shape(item.children)}});
      } else {
        out.push_back(item.title);
      }
    }
    return out;
  }
  Json Snapshot() const {
    const Space& sp = *store.FindSpace(space_id);
    Json favorites = Json::array();
    for (const Item& f : store.state().favorites) favorites.push_back(f.title);
    Json selected;  // null
    if (std::optional<std::string> sel = Selected()) {
      if (const Item* item = store.FindItem(*sel)) selected = item->title;
    }
    return {{"pinned", Shape(sp.pinned)}, {"today", Shape(sp.today)},
            {"favorites", favorites}, {"selected", selected}};
  }
};

void Add(std::vector<CaseOut>* out, const std::string& name, Json expected, Json got) {
  CaseOut c;
  c.name = name;
  c.expected = std::move(expected);
  c.got = std::move(got);
  out->push_back(std::move(c));
}

}  // namespace

std::vector<CaseOut> RunSplitView(const Json& doc) {
  std::vector<CaseOut> out;
  std::string space;
  Lab lab(space);
  // Eight unpinned tabs a..h, in sidebar order (each new tab goes on top).
  for (const char* label : {"h", "g", "f", "e", "d", "c", "b", "a"}) {
    const std::string id = lab.store.AddTab(lab.space_id, std::string("birch://spec-") + label, label);
    lab.store.UpdatePage(id, std::nullopt, label);
    lab.ids[label] = id;
  }
  auto L = [&](const char* l) { return lab.Id(l); };
  auto made = [](const std::string& id) { return Json(!id.empty()); };
  auto make = [&](const char* base, const char* other, bool other_first = false,
                  std::optional<bool> stacked = std::nullopt) {
    std::string id = lab.store.MakeSplit(lab.session, L(base), L(other), other_first, stacked,
                                         std::nullopt, Now());
    lab.Sync();
    return id;
  };
  // The split holding |label|, for the steps that act on "the split".
  auto split_of = [&](const char* label) { return lab.store.SplitOf(L(label))->id; };
  // Closing a pane the way the window does: the page goes, then the
  // selection the store asked for.
  auto close_pane = [&](const char* label) {
    Store::SplitOutcome r = lab.store.ClosePane(lab.session, L(label), lab.Pages());
    lab.pages.erase(L(label));
    if (r.select) lab.Select(*r.select);
    lab.Sync();
  };
  std::map<std::string, std::function<Json()>> steps;
  std::string split_eg, three;
  steps["start"] = [&]() { return Json(); };
  steps["split two tabs"] = [&]() { return made(make("a", "b")); };
  steps["third pane joins after the base"] = [&]() { return made(make("a", "c")); };
  steps["fourth pane"] = [&]() { return made(make("b", "d")); };
  steps["a fifth pane is refused"] = [&]() { return made(make("a", "e")); };
  steps["a tab can't split with itself"] = [&]() { return made(make("e", "e")); };
  steps["favorite made"] = [&]() { lab.store.ToggleFavorite(lab.session, L("f"), Now()); return Json(); };
  steps["favorites never go in a split (as base)"] = [&]() { return made(make("f", "e")); };
  steps["favorites never go in a split (as other)"] = [&]() { return made(make("e", "f")); };
  std::string folder;
  steps["folders can't split"] = [&]() {
    folder = lab.store.AddFolder(lab.space_id, "Box");
    return Json(lab.store.CanSplit(folder));
  };
  steps["closing a pane of an unpinned split closes that tab"] = [&]() {
    lab.store.Ungroup(folder);
    lab.Select(L("c"));
    close_pane("c");
    return Json();
  };
  steps["remove from split puts the tab right after the split"] = [&]() {
    lab.store.RemoveFromSplit(lab.session, L("d"), Now());
    lab.Sync();
    return Json();
  };
  steps["one tab left dissolves the split"] = [&]() { close_pane("b"); return Json(); };
  steps["stacked split, other first"] = [&]() { return made(make("a", "d", true, true)); };
  steps["pinning a pane pins the whole split"] = [&]() { lab.store.TogglePin(L("a")); return Json(); };
  steps["closing an on-screen pane of a pinned split returns it to its pinned address"] = [&]() {
    lab.pages.insert(L("d"));  // Engine.ensurePage(for: d)
    lab.Select(L("a"));
    lab.store.UpdatePage(L("a"), "https://moved.example/", std::nullopt);
    close_pane("a");
    return Json();
  };
  steps["closing a pane of a pinned split that is off screen puts it to sleep"] = [&]() {
    lab.Select(L("e"));
    lab.store.UpdatePage(L("a"), "https://moved.example/", std::nullopt);
    close_pane("a");
    return Json();
  };
  steps["a pane made a favorite leaves the split first"] = [&]() {
    lab.store.ToggleFavorite(lab.session, L("d"), Now());
    return Json();
  };
  steps["favorite back to pinned"] = [&]() {
    lab.store.ToggleFavorite(lab.session, L("d"), Now());
    return Json();
  };
  steps["a split can't become a favorite"] = [&]() {
    split_eg = make("e", "g");
    SidebarDestination dest;
    dest.section = SidebarSection::kFavorites;
    lab.store.MoveItem(split_eg, dest);
    return Json();
  };
  steps["separate"] = [&]() { lab.store.Unsplit(split_eg); return Json(); };
  steps["pane sizes"] = [&]() {
    make("e", "g");
    make("g", "h");
    three = split_of("e");
    lab.store.SetSplitFractions(three, {0.5, 0.3, 0.2});
    return Json();
  };
  steps["sizes with the wrong count are ignored"] = [&]() {
    lab.store.SetSplitFractions(three, {0.5, 0.5});
    return Json();
  };
  steps["rotate panes"] = [&]() { lab.store.RotatePanes(three); return Json(); };
  steps["focus next pane"] = [&]() {
    lab.Select(L("g"));
    lab.store.FocusPane(lab.session, 1, Now());
    lab.Sync();
    return Json();
  };
  steps["focus next pane wraps"] = [&]() {
    lab.store.FocusPane(lab.session, 1, Now());
    lab.Sync();
    return Json();
  };
  steps["splitting two panes already together only changes the layout"] = [&]() {
    make("e", "g", false, true);
    return Json();
  };
  steps["× on a pinned split removes it from the sidebar"] = [&]() {
    lab.store.TogglePin(L("e"));
    Store::SplitOutcome r = lab.store.CloseAndUnpin(lab.session, three, lab.Pages());
    for (const char* l : {"e", "g", "h"}) lab.pages.erase(L(l));
    if (r.select) lab.Select(*r.select);
    return Json();
  };

  for (const Json& cs : doc["cases"]) {
    const std::string name = cs["name"].get<std::string>();
    auto step = steps.find(name);
    if (step == steps.end()) {
      Add(&out, name, cs["expected"], Json("no runner step for this case"));
      continue;
    }
    Json result = step->second();
    Json got = Json::object();
    got["after"] = lab.Snapshot();
    const Json& expected = cs["expected"];
    if (expected.contains("result")) got["result"] = result;
    if (expected.contains("pinnedURL")) {
      Json urls = Json::object();
      for (const char* l : {"a", "d"}) {
        const Item* item = lab.store.FindItem(L(l));
        urls[l] = item && item->pinned_url ? Json(*item->pinned_url) : Json();
      }
      got["pinnedURL"] = urls;
    }
    if (expected.contains("a_has_page")) {
      got["a_has_page"] = lab.HasPage(L("a"));
      const Item* a = lab.store.FindItem(L("a"));
      got["a_url"] = a && a->url ? Json(*a->url) : Json();
    }
    Add(&out, name, expected, got);
  }
  return out;
}

}  // namespace birch::core::spec
