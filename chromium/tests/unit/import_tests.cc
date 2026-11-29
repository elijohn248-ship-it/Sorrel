// core/import against synthetic files (tests/fixtures/import/) and hostile
// text, no CEF:  birch_import_tests <fixtures/import>
//   -> "import: <what> expected=… got=… -> PASS|FAIL"
// Covers the three readers (Arc StorableSidebar.json, Chromium Bookmarks,
// bookmarks HTML), strictness on hostile input (deep nesting, huge strings,
// non-http addresses, invalid UTF-8, cycles, size cap) and the merge rules
// (a second import adds nothing).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "core/codec.h"
#include "core/import.h"
#include "core/state_file.h"
#include "core/store.h"

namespace {

namespace imp = birch::core::importer;
using birch::core::AppState;
using birch::core::Item;
using birch::core::Space;
using birch::core::Store;

int g_checks = 0, g_failed = 0;

void Check(const std::string& what, const std::string& expected, const std::string& got) {
  ++g_checks;
  const bool ok = expected == got;
  if (!ok) ++g_failed;
  std::printf("import: %s expected=%s got=%s -> %s\n", what.c_str(), expected.c_str(), got.c_str(),
              ok ? "PASS" : "FAIL");
}
void Check(const std::string& what, long expected, long got) {
  Check(what, std::to_string(expected), std::to_string(got));
}
std::string YesNo(bool b) { return b ? "yes" : "no"; }

std::string Read(const std::string& dir, const std::string& name) {
  std::string text;
  if (!birch::core::ReadFileUtf8Path(birch::core::JoinPath(dir, name), &text)) {
    std::printf("import: cannot read %s -> FAIL\n", name.c_str());
    ++g_failed;
  }
  return text;
}

const Space* SpaceNamed(const AppState& s, const std::string& name) {
  for (const Space& sp : s.spaces) if (sp.name == name) return &sp;
  return nullptr;
}

size_t TabsIn(const std::vector<Item>& items) {
  size_t n = 0;
  for (const Item& i : items) {
    if (i.IsTab()) ++n;
    n += TabsIn(i.children);
  }
  return n;
}
size_t FoldersIn(const std::vector<Item>& items) {
  size_t n = 0;
  for (const Item& i : items) {
    if (i.is_folder) ++n;
    n += FoldersIn(i.children);
  }
  return n;
}
size_t SplitsIn(const std::vector<Item>& items) {
  size_t n = 0;
  for (const Item& i : items) {
    if (i.IsSplit()) ++n;
    n += SplitsIn(i.children);
  }
  return n;
}

std::string Repeat(const std::string& s, size_t n) {
  std::string out;
  out.reserve(s.size() * n);
  for (size_t i = 0; i < n; ++i) out += s;
  return out;
}

imp::Node Tab(const std::string& url, const std::string& title = "t") {
  imp::Node n;
  n.url = url;
  n.title = title;
  return n;
}
imp::Node Folder(const std::string& title, std::vector<imp::Node> kids) {
  imp::Node n;
  n.kind = imp::Node::Kind::kFolder;
  n.title = title;
  n.children = std::move(kids);
  return n;
}

imp::Plan OneSpace(const std::string& name, std::vector<imp::Node> pinned, std::vector<imp::Node> today = {}) {
  imp::Plan plan;
  imp::PlanSpace sp;
  sp.name = name;
  sp.pinned = std::move(pinned);
  sp.today = std::move(today);
  plan.spaces.push_back(std::move(sp));
  return plan;
}

double Seconds(std::chrono::steady_clock::time_point since) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - since).count();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf("usage: birch_import_tests <fixtures/import>\n");
    return 2;
  }
  const std::string dir = argv[1];

  // ---- small checks ----------------------------------------------------------------------
  Check("http address", "http://a.example/", imp::CleanUrl(" http://a.example/ ").value_or("-"));
  Check("https address, upper-case scheme", "HTTPS://A.example/x?y=1#z", imp::CleanUrl("HTTPS://A.example/x?y=1#z").value_or("-"));
  for (const char* bad : {"ftp://a.example/", "file:///etc/passwd", "javascript:alert(1)", "data:text/html,x",
                          "about:blank", "arc://x", "chrome://settings", "birch://welcome", "mailto:a@b.c",
                          "http://", "https:///path", "http:// a.example/", "https://a.example/\n", "",
                          "//a.example/", "a.example", "https://a b.example/", "http://a\x01.example/"}) {
    std::string label = bad[0] ? bad : "(empty)";
    for (char& c : label) if (static_cast<unsigned char>(c) < 0x20) c = '?';
    Check("refused: " + label, "-", imp::CleanUrl(bad).value_or("-"));
  }
  Check("address of 4096 bytes", "yes", YesNo(imp::CleanUrl("http://a.example/" + std::string(4096 - 17, 'a')).has_value()));
  Check("address of 4097 bytes", "no", YesNo(imp::CleanUrl("http://a.example/" + std::string(4097 - 17, 'a')).has_value()));
  Check("address with invalid UTF-8", "no", YesNo(imp::CleanUrl("http://a.example/\xFF").has_value()));
  Check("address with valid UTF-8", "yes", YesNo(imp::CleanUrl("http://a.example/caf\xC3\xA9").has_value()));
  Check("title: control characters and runs of spaces", "a b c", imp::CleanTitle("  a\t\tb\n  c \x01"));
  Check("title: invalid UTF-8 dropped", "", imp::CleanTitle("ab\xC3("));
  Check("title: truncated overlong 2-byte lead", "", imp::CleanTitle("\xC0\x80"));
  Check("title: surrogate dropped", "", imp::CleanTitle("\xED\xA0\x80"));
  Check("title: 4-byte emoji kept", "\xF0\x9F\x98\x80", imp::CleanTitle("\xF0\x9F\x98\x80"));
  Check("title: lone lead byte at the end", "", imp::CleanTitle("abc\xE2\x82"));
  {
    const std::string t = imp::CleanTitle(Repeat("\xC3\xA9", 2000));
    Check("title: cut at a character boundary", "yes", YesNo(t.size() <= imp::kMaxTitleBytes && imp::ValidUtf8(t) && t.size() > 500));
    Check("title: huge string", "yes", YesNo(imp::CleanTitle(std::string(20u * 1024 * 1024, 'x')).size() == imp::kMaxTitleBytes));
  }
  Check("json depth: shallow", "yes", YesNo(imp::JsonDepthOk("{\"a\":[1,{\"b\":[]}]}")));
  Check("json depth: brackets inside strings do not count", "yes", YesNo(imp::JsonDepthOk("[\"" + std::string(500, '[') + "\"]")));
  Check("json depth: escaped quote inside a string", "yes", YesNo(imp::JsonDepthOk("[\"\\\"" + std::string(500, '[') + "\"]")));
  Check("json depth: too deep", "no", YesNo(imp::JsonDepthOk(Repeat("[", 200))));
  Check("counts text", "12 pinned tabs, 3 folders, 2 spaces",
        imp::CountsText({2, 3, 12, 0, 0, 0, 0}));
  Check("counts text, singular", "1 pinned tab, 1 folder, 1 split view, 1 tab, 1 favorite, 1 space",
        imp::CountsText({1, 1, 1, 1, 1, 1, 9}));
  Check("counts text, nothing", "Nothing new to import", imp::CountsText({}));
  Check("sources", 8, static_cast<long>(imp::Sources().size()));
  Check("source lookup", "Brave", imp::FindSource("brave") ? imp::FindSource("brave")->name : "-");
  Check("source lookup, unknown", "-", imp::FindSource("../x") ? "found" : "-");

  // ---- Arc fixture ---------------------------------------------------------------------------
  imp::Plan arc;
  std::string error;
  const std::string arc_text = Read(dir, "StorableSidebar.json");
  Check("arc parses", "yes", YesNo(imp::ParseArc(arc_text, &arc, &error)));
  Check("arc: spaces", 2, static_cast<long>(arc.spaces.size()));
  if (arc.spaces.size() == 2) {
    const imp::PlanSpace& work = arc.spaces[0];
    const imp::PlanSpace& play = arc.spaces[1];
    Check("arc: space name", "Work Stuff", work.name);
    Check("arc: emoji_v2", "\xF0\x9F\x92\xBC", work.icon);
    Check("arc: gradient keeps its base colours", "#3366E6,#E64D80",
          work.theme && work.theme->colors.size() == 2 ? work.theme->colors[0] + "," + work.theme->colors[1] : "none");
    Check("arc: pinned tabs", 5, static_cast<long>(imp::CountTabs(work.pinned)));
    Check("arc: top-level pinned entries (tab, folder, split)", 3, static_cast<long>(work.pinned.size()));
    Check("arc: folder nesting", "Docs/Nested",
          work.pinned.size() > 1 && work.pinned[1].children.size() > 1
              ? work.pinned[1].title + "/" + work.pinned[1].children[1].title : "none");
    Check("arc: a split of two", 2, work.pinned.size() > 2 ? static_cast<long>(work.pinned[2].children.size()) : -1);
    Check("arc: split kind", "yes", YesNo(work.pinned.size() > 2 && work.pinned[2].kind == imp::Node::Kind::kSplit));
    Check("arc: unpinned tabs (file: dropped)", 1, static_cast<long>(imp::CountTabs(work.today)));
    Check("arc: integer emoji", "\xF0\x9F\x8E\xB2", play.icon);
    Check("arc: near-white falls back to the mid tone", "#33B366",
          play.theme && !play.theme->colors.empty() ? play.theme->colors[0] : "none");
    Check("arc: second space's pinned tabs", 2, static_cast<long>(imp::CountTabs(play.pinned)));
  }
  Check("arc: favorites", 2, static_cast<long>(arc.favorites.size()));
  Check("arc: rejected (arc:, javascript:, file:)", 3, static_cast<long>(arc.stats.rejected));
  Check("arc: not truncated", "no", YesNo(arc.stats.truncated));

  // ---- Chromium Bookmarks fixtures ---------------------------------------------------------
  std::vector<imp::Node> def, p1;
  imp::ParseStats stats_a, stats_b;
  Check("chromium default parses", "yes",
        YesNo(imp::ParseChromiumBookmarks(Read(dir, "config/chrome/Default/Bookmarks"), &def, &stats_a, &error)));
  Check("chromium: pages of Default (javascript:/ftp: dropped)", 3, static_cast<long>(imp::CountTabs(def)));
  Check("chromium: rejected", 2, static_cast<long>(stats_a.rejected));
  Check("chromium: bar pages at the top, Other as a folder", "Example,News,Other bookmarks",
        def.size() == 3 ? def[0].title + "," + def[1].title + "," + def[2].title : "none");
  Check("chromium profile 1 parses", "yes",
        YesNo(imp::ParseChromiumBookmarks(Read(dir, "config/chrome/Profile 1/Bookmarks"), &p1, &stats_b, &error)));
  Check("chromium: pages of Profile 1", 2, static_cast<long>(imp::CountTabs(p1)));

  // ---- bookmarks HTML ---------------------------------------------------------------------
  std::vector<imp::Node> html;
  imp::ParseStats stats_h;
  Check("html parses", "yes", YesNo(imp::ParseBookmarksHtml(Read(dir, "bookmarks.html"), &html, &stats_h, &error)));
  Check("html: pages", 4, static_cast<long>(imp::CountTabs(html)));
  Check("html: toolbar unwrapped, empty folder dropped", "Top & first,Recipes,Travel",
        html.size() == 3 ? html[0].title + "," + html[1].title + "," + html[2].title : "none");
  Check("html: entities and tags in titles", "Soup \xE2\x98\x83|Bread loaf",
        html.size() == 3 && html[1].children.size() == 2 ? html[1].children[0].title + "|" + html[1].children[1].title : "none");
  Check("html: rejected (javascript:, data:)", 2, static_cast<long>(stats_h.rejected));

  // ---- hostile input ----------------------------------------------------------------------
  {
    imp::Plan p;
    std::vector<imp::Node> n;
    imp::ParseStats st;
    for (const char* name : {"empty", "garbage", "not json", "array"}) {
      const std::string text = std::string(name) == "empty" ? "" : std::string(name) == "array" ? "[1,2,3]" : name;
      Check(std::string("arc refuses ") + name, "no", YesNo(imp::ParseArc(text, &p, &error)));
      Check(std::string("chromium refuses ") + name, "no", YesNo(imp::ParseChromiumBookmarks(text, &n, &st, &error)));
      Check(std::string("html refuses ") + name, "no", YesNo(imp::ParseBookmarksHtml(text, &n, &st, &error)));
    }
    const std::string deep = Repeat("[", 100000);
    Check("arc: 100000 nested arrays", "no", YesNo(imp::ParseArc(deep, &p, &error)));
    Check("chromium: 100000 nested arrays", "no", YesNo(imp::ParseChromiumBookmarks(deep, &n, &st, &error)));
    const std::string deep_obj = Repeat("{\"a\":", 5000) + "1" + Repeat("}", 5000);
    Check("arc: 5000 nested objects", "no", YesNo(imp::ParseArc(deep_obj, &p, &error)));
    // Nesting just under the limit is read and its pages survive, flattened.
    // (nesting built from the inside out)
    std::string clean = "[{\"type\":\"url\",\"name\":\"deep\",\"url\":\"https://deep.example/\"}]";
    for (int i = 0; i < 50; ++i) clean = "[{\"type\":\"folder\",\"name\":\"f\",\"children\":" + clean + "}]";
    const std::string deep_ok = "{\"roots\":{\"bookmark_bar\":{\"children\":" + clean + "}}}";
    Check("chromium: 50 nested folders parse", "yes", YesNo(imp::ParseChromiumBookmarks(deep_ok, &n, &st, &error)));
    Check("chromium: the deep page survives", 1, static_cast<long>(imp::CountTabs(n)));
    size_t depth = 0;
    for (const imp::Node* c = n.empty() ? nullptr : &n[0]; c && !c->children.empty(); c = &c->children[0]) ++depth;
    Check("chromium: folders deeper than the limit are flattened", "yes",
          YesNo(depth <= static_cast<size_t>(imp::kMaxTreeDepth) + 1));

    // A huge title and a long address inside a valid file.
    const std::string huge = "{\"roots\":{\"bookmark_bar\":{\"children\":[{\"type\":\"url\",\"name\":\"" +
                             std::string(8u * 1024 * 1024, 'T') + "\",\"url\":\"https://huge.example/\"},"
                             "{\"type\":\"url\",\"name\":\"x\",\"url\":\"https://long.example/" + std::string(100000, 'a') +
                             "\"}]}}}";
    Check("chromium: huge title parses", "yes", YesNo(imp::ParseChromiumBookmarks(huge, &n, &st, &error)));
    Check("chromium: huge title is cut", "yes", YesNo(n.size() == 1 && n[0].title.size() == imp::kMaxTitleBytes));
    Check("chromium: 100000-byte address refused", 1, static_cast<long>(st.rejected));

    // Invalid UTF-8 and control characters.
    const std::string bad_utf8 = "{\"roots\":{\"bookmark_bar\":{\"children\":[{\"type\":\"url\",\"name\":\"a\xFF\",\"url\":\"https://a.example/\"}]}}}";
    Check("chromium: invalid UTF-8 in the file is refused", "no", YesNo(imp::ParseChromiumBookmarks(bad_utf8, &n, &st, &error)));
    Check("arc: invalid UTF-8 in the file is refused", "no", YesNo(imp::ParseArc("{\"sidebar\":\"\xFF\"}", &p, &error)));
    const std::string ctrl = "{\"roots\":{\"bookmark_bar\":{\"children\":[{\"type\":\"url\",\"name\":\"a\\u0000b\\u0007\",\"url\":\"https://a.example/\\u0000\"},"
                             "{\"type\":\"url\",\"name\":\"c\\u0001d\",\"url\":\"https://b.example/\"}]}}}";
    Check("chromium: NUL in an address refused, control in a title replaced", "c d",
          imp::ParseChromiumBookmarks(ctrl, &n, &st, &error) && n.size() == 1 ? n[0].title : "none");
    // Wrong types everywhere.
    const std::string types = "{\"roots\":{\"bookmark_bar\":{\"children\":[1,null,\"x\",[],{\"type\":5},{\"type\":\"url\",\"url\":7,\"name\":[]},"
                              "{\"type\":\"folder\",\"children\":\"no\"},{\"type\":\"folder\"}]},\"other\":7,\"synced\":{\"children\":{}}}}";
    Check("chromium: wrong types are skipped, not fatal", "yes", YesNo(imp::ParseChromiumBookmarks(types, &n, &st, &error) && n.empty()));
    const std::string arc_types =
        "{\"sidebar\":{\"containers\":[{\"spaces\":[\"S\",{\"title\":5,\"newContainerIDs\":7,\"customInfo\":[]},1,2,null,{\"id\":\"T\",\"title\":\"ok\","
        "\"newContainerIDs\":[{\"pinned\":{}},\"C\",{\"pinned\":{}},\"C\"]}],"
        "\"items\":[\"C\",{\"childrenIds\":\"x\"},\"D\",5,{\"id\":\"E\",\"data\":7}],\"topAppsContainerIDs\":[1,\"C\",\"missing\"]}]}}";
    Check("arc: wrong types are skipped, not fatal", "yes", YesNo(imp::ParseArc(arc_types, &p, &error)));
    Check("arc: a space named by a number gets a default name", "Arc Space", p.spaces.empty() ? "none" : p.spaces[0].name);
    // A folder that lists itself and a cycle between two folders.
    const std::string loop =
        "{\"sidebar\":{\"containers\":[{\"spaces\":[\"S\",{\"title\":\"Loop\",\"newContainerIDs\":[{\"pinned\":{}},\"P\"]}],"
        "\"items\":[\"P\",{\"childrenIds\":[\"A\",\"P\"]},"
        "\"A\",{\"title\":\"A\",\"data\":{\"list\":{}},\"childrenIds\":[\"B\",\"A\",\"T\"]},"
        "\"B\",{\"title\":\"B\",\"data\":{\"list\":{}},\"childrenIds\":[\"A\",\"T\"]},"
        "\"T\",{\"data\":{\"tab\":{\"savedURL\":\"https://loop.example/\",\"savedTitle\":\"t\"}},\"childrenIds\":[]}]}]}}";
    Check("arc: cycles parse", "yes", YesNo(imp::ParseArc(loop, &p, &error)));
    Check("arc: a cycle's page is imported once", 1, p.spaces.empty() ? -1 : static_cast<long>(imp::CountTabs(p.spaces[0].pinned)));

    // HTML.
    const auto t0 = std::chrono::steady_clock::now();
    Check("html: 100000 nested lists parse", "yes",
          YesNo(imp::ParseBookmarksHtml(Repeat("<DL><DT><H3>x</H3>", 100000) + "<A HREF=\"https://a.example/\">a</A>", &n, &st, &error)));
    Check("html: nested lists are bounded", "yes", YesNo(imp::CountTabs(n) <= 1));
    Check("html: 200000 unclosed links", "yes", YesNo(imp::ParseBookmarksHtml("<DL>" + Repeat("<A HREF=\"https://a.example/\">", 200000), &n, &st, &error)));
    Check("html: 200000 unclosed headings", "yes", YesNo(imp::ParseBookmarksHtml("<DL>" + Repeat("<H3>x", 200000), &n, &st, &error)));
    Check("html: lone and half tags", "yes", YesNo(imp::ParseBookmarksHtml("<DL><<<<A <A HREF=<< <! <!-- <DL", &n, &st, &error)));
    Check("html: entity bombs", "yes",
          YesNo(imp::ParseBookmarksHtml("<DL><A HREF=\"https://e.example/\">&#99999999999999;&#x110000;&#xD800;&#0;&#;&amp</A>", &n, &st, &error)));
    Check("html: entity bomb page kept", 1, static_cast<long>(imp::CountTabs(n)));
    Check("html: NUL bytes", "yes",
          YesNo(imp::ParseBookmarksHtml(std::string("<DL><A HREF=\"https://n.example/") + std::string(1, '\0') + "\">a" + std::string(1, '\0') + "b</A>", &n, &st, &error)));
    Check("html: NUL in an address refused", 0, static_cast<long>(imp::CountTabs(n)));
    Check("html: invalid UTF-8 in a title drops the title only", "|1",
          imp::ParseBookmarksHtml("<DL><A HREF=\"https://u.example/\">a\xFF</A>", &n, &st, &error) && n.size() == 1
              ? n[0].title + "|" + std::to_string(imp::CountTabs(n)) : "none");
    Check("html: invalid UTF-8 in an address refused", 0,
          imp::ParseBookmarksHtml("<DL><A HREF=\"https://u.example/\xFF\">a</A>", &n, &st, &error) ? static_cast<long>(imp::CountTabs(n)) : -1);
    Check("html: 8 MB attribute", "yes",
          YesNo(imp::ParseBookmarksHtml("<DL><A HREF=\"" + std::string(8u << 20, 'h') + "\">a</A>", &n, &st, &error)));
    Check("html: quote-heavy attributes", "yes",
          YesNo(imp::ParseBookmarksHtml("<DL><A X='\"' Y=\"'\" HREF='https://q.example/' Z>a</A>", &n, &st, &error) && imp::CountTabs(n) == 1));
    Check("html: script in a title is plain text", "<script>alert(1)</script>",
          imp::ParseBookmarksHtml("<DL><A HREF=\"https://s.example/\">&lt;script&gt;alert(1)&lt;/script&gt;</A>", &n, &st, &error) && n.size() == 1
              ? n[0].title : "none");
    Check("html: 60000 links stop at the cap", "yes",
          YesNo(imp::ParseBookmarksHtml("<DL>" + [] { std::string s; for (int i = 0; i < 60000; ++i) s += "<DT><A HREF=\"https://c.example/" + std::to_string(i) + "\">x</A>\n"; return s; }(), &n, &st, &error) &&
                st.truncated && st.items == imp::kMaxItems && imp::CountTabs(n) == imp::kMaxItems));
    const std::string big(imp::kMaxFileBytes + 1, ' ');
    Check("html: over 50 MB refused", "no", YesNo(imp::ParseBookmarksHtml(big, &n, &st, &error)));
    Check("chromium: over 50 MB refused", "no", YesNo(imp::ParseChromiumBookmarks(big, &n, &st, &error)));
    Check("arc: over 50 MB refused", "no", YesNo(imp::ParseArc(big, &p, &error)));
    Check("hostile html finishes quickly", "yes", YesNo(Seconds(t0) < 25));
  }

  // ---- merging ----------------------------------------------------------------------------
  {
    AppState seed = birch::core::SeedState();
    Store store(seed);
    const size_t spaces_before = store.state().spaces.size();
    const imp::Counts first = store.ImportMerge(arc);
    Check("arc import: spaces", 2, first.spaces);
    Check("arc import: pinned tabs", 7, first.pinned);
    Check("arc import: folders", 2, first.folders);
    Check("arc import: splits", 1, first.splits);
    Check("arc import: unpinned tabs", 1, first.tabs);
    Check("arc import: favorites", 2, first.favorites);
    Check("arc import: summary", "7 pinned tabs, 2 folders, 1 split view, 1 tab, 2 favorites, 2 spaces", imp::CountsText(first));
    Check("arc import: spaces in the profile", static_cast<long>(spaces_before + 2), static_cast<long>(store.state().spaces.size()));
    const Space* work = SpaceNamed(store.state(), "Work Stuff");
    Check("arc import: space exists with its icon and colours", "\xF0\x9F\x92\xBC|#3366E6",
          work ? work->icon + "|" + work->theme.colors[0] : "none");
    Check("arc import: pinned tabs in the space (split panes included)", 5, work ? static_cast<long>(TabsIn(work->pinned)) : -1);
    Check("arc import: folders in the space", 2, work ? static_cast<long>(FoldersIn(work->pinned)) : -1);
    Check("arc import: split in the space", 1, work ? static_cast<long>(SplitsIn(work->pinned)) : -1);
    Check("arc import: unpinned tabs in the space", 1, work ? static_cast<long>(work->today.size()) : -1);
    bool pinned_ok = true;
    if (work) for (const Item& i : work->pinned) if (i.IsTab() && i.pinned_url != i.url) pinned_ok = false;
    Check("arc import: pinned tabs return to their address", "yes", YesNo(pinned_ok));
    Check("arc import: favorites", 2, static_cast<long>(store.state().favorites.size()));
    // The result is a valid state file.
    AppState back;
    std::string decode_error;
    Check("arc import: state.json round trip", "yes",
          YesNo(birch::core::DecodeAppState(birch::core::EncodeAppState(store.state()), &back, &decode_error)));
    // Twice: nothing added.
    store.ClearDirty();
    const imp::Counts second = store.ImportMerge(arc);
    Check("arc import twice: nothing added", 0, second.Total());
    Check("arc import twice: pages skipped", "yes", YesNo(second.skipped >= 10));
    Check("arc import twice: store stays clean", "no", YesNo(store.dirty()));
    Check("arc import twice: still the same spaces", static_cast<long>(spaces_before + 2), static_cast<long>(store.state().spaces.size()));

    // Bookmarks from two Chromium profiles: one space, a folder each.
    std::vector<imp::ProfileTree> trees;
    trees.push_back({"Default", def});
    trees.push_back({"Profile 1", p1});
    const imp::Plan chrome = imp::BookmarksPlan("Google Chrome", "\xF0\x9F\x8C\x90", trees, stats_a);
    const imp::Counts c1 = store.ImportMerge(chrome);
    Check("chrome import: space", 1, c1.spaces);
    Check("chrome import: pinned tabs", 5, c1.pinned);
    Check("chrome import: folders (2 profiles, News x2, Other, Reading)", 6, c1.folders);
    const Space* cs = SpaceNamed(store.state(), "Google Chrome");
    Check("chrome import: top level is a folder per profile", "Default,Profile 1",
          cs && cs->pinned.size() == 2 ? cs->pinned[0].title + "," + cs->pinned[1].title : "none");
    const imp::Counts c2 = store.ImportMerge(chrome);
    Check("chrome import twice: nothing added", 0, c2.Total());
    // A single profile goes straight into the space; the space is filled in.
    std::vector<imp::ProfileTree> single;
    single.push_back({"Default", def});
    const imp::Counts c3 = store.ImportMerge(imp::BookmarksPlan("google chrome", "", single, stats_a));
    Check("single profile into the same-named space (case-insensitive): nothing new, no new space", 0, c3.Total());
    Check("single profile: still one Chrome space", 1,
          static_cast<long>(std::count_if(store.state().spaces.begin(), store.state().spaces.end(),
                                          [](const Space& s) { return s.name == "Google Chrome"; })));

    // HTML into a fresh space, then a different file with overlap.
    const imp::Counts h1 = store.ImportMerge(imp::BookmarksPlan("Imported Bookmarks", "", {{"x", html}}, stats_h));
    Check("html import: pinned/folders/spaces", "4/2/1", std::to_string(h1.pinned) + "/" + std::to_string(h1.folders) + "/" + std::to_string(h1.spaces));
    const imp::Counts h2 = store.ImportMerge(imp::BookmarksPlan("Imported Bookmarks", "", {{"x", html}}, stats_h));
    Check("html import twice: nothing added", 0, h2.Total());
    // A page already pinned in the space, in a different folder, is skipped; a new folder is not created for nothing.
    imp::Plan overlap = OneSpace("Imported Bookmarks", {Folder("Elsewhere", {Tab("https://travel.example/maps"), Tab("https://new.example/")})});
    const imp::Counts h3 = store.ImportMerge(overlap);
    Check("overlap: only the new page, in a new folder", "1/1/1", std::to_string(h3.pinned) + "/" + std::to_string(h3.folders) + "/" + std::to_string(h3.skipped));
    imp::Plan only_known = OneSpace("Imported Bookmarks", {Folder("Brand New Folder", {Tab("https://travel.example/maps")})});
    const imp::Counts h4 = store.ImportMerge(only_known);
    Check("a folder holding only known pages is not created", 0, h4.Total());
    // Same-named folders merge (case-insensitive), nested.
    imp::Plan merge = OneSpace("Imported Bookmarks", {Folder("recipes", {Tab("https://recipes.example/new")})});
    const imp::Counts h5 = store.ImportMerge(merge);
    Check("same-named folder is filled in", "1/0", std::to_string(h5.pinned) + "/" + std::to_string(h5.folders));
    const Space* is = SpaceNamed(store.state(), "Imported Bookmarks");
    size_t recipes = 0;
    if (is) for (const Item& i : is->pinned) if (i.is_folder && birch::core::ToLowerAscii(i.title) == "recipes") ++recipes;
    Check("only one Recipes folder", 1, static_cast<long>(recipes));

    // A page that is already a favorite is skipped (pins and favorites).
    imp::Plan fav = OneSpace("Favs Test", {Tab("https://fav.example/one"), Tab("https://fav2.example/")});
    fav.favorites = {Tab("https://fav.example/one"), Tab("https://fav3.example/")};
    const imp::Counts f1 = store.ImportMerge(fav);
    Check("already a favorite: not pinned, not favorited twice", "1/1/2", std::to_string(f1.pinned) + "/" + std::to_string(f1.favorites) + "/" + std::to_string(f1.skipped));
    // Duplicates inside one plan.
    const imp::Counts d1 = store.ImportMerge(OneSpace("Dup Test", {Tab("https://d.example/"), Tab("https://d.example/"), Folder("f", {Tab("https://d.example/")})}));
    Check("duplicate pages in one file are added once", "1/0/2", std::to_string(d1.pinned) + "/" + std::to_string(d1.folders) + "/" + std::to_string(d1.skipped));
    // A split with a known page falls apart into plain tabs; one left is a plain tab.
    imp::Node split;
    split.kind = imp::Node::Kind::kSplit;
    split.children = {Tab("https://d.example/"), Tab("https://s2.example/")};
    const imp::Counts s1 = store.ImportMerge(OneSpace("Dup Test", {split}));
    Check("split with one page already there becomes a plain tab", "1/0", std::to_string(s1.pinned) + "/" + std::to_string(s1.splits));
    // An empty plan and an empty space.
    Check("empty plan adds nothing", 0, store.ImportMerge(imp::Plan()).Total());
    Check("an Arc space with nothing in it is still a space", 1, store.ImportMerge(OneSpace("Empty One", {})).spaces);
    // The profile stays valid after all of it.
    AppState again;
    Check("state stays valid", "yes", YesNo(birch::core::DecodeAppState(birch::core::EncodeAppState(store.state()), &again, &decode_error)));
  }

  std::printf("import: summary checks=%d failed=%d\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
