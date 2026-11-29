// Import from Another Browser (command `import.browser`): what the Mac's
// Importer does for bookmarks, spaces and pinned tabs, engine-free so it can
// be unit-tested (tests/unit/import_tests.cc). Three readers turn a file's
// text into a Plan, and Store::ImportMerge puts a Plan into the profile.
//
//  * Arc: StorableSidebar.json -> spaces (name, emoji, colours), pinned tabs,
//    folders, splits, unpinned tabs and favorites (topAppsContainerIDs).
//  * Chromium-family browsers: one profile's `Bookmarks` JSON.
//  * Any exported bookmarks HTML file (Netscape format).
//
// Rules this file keeps (CLAUDE.md ▸ Chromium edition ▸ Browser import):
//  * Only http(s) addresses are imported; everything else is counted as
//    rejected and dropped. Cookies, passwords and history are never read
//    here (history needs SQLite: not imported yet).
//  * Hostile input never crashes: JSON nesting is checked before parsing,
//    every walk is depth- and count-limited, strings are checked for valid
//    UTF-8 and cut to a fixed size, and nothing recurses on untrusted depth.
//  * Merging is idempotent: a space with the same name is filled in,
//    same-named folders merge, a page already in that space (or already a
//    favorite) is skipped, so importing twice adds nothing.
//  * Logs get counts only (never a title or an address).
//
// Owner: wave-3 agent 8 (cx-peek-split-library).
#ifndef BIRCH_CORE_IMPORT_H_
#define BIRCH_CORE_IMPORT_H_

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "core/model.h"

namespace birch::core::importer {

// A file larger than this is refused unread (app/import_files.cc enforces it
// while reading; the parsers refuse text above it as well).
inline constexpr size_t kMaxFileBytes = 50u * 1024u * 1024u;
// Deepest JSON nesting accepted (checked before the parser runs).
inline constexpr size_t kMaxJsonDepth = 128;
// Deepest folder nesting kept; deeper levels are flattened into their parent.
inline constexpr int kMaxTreeDepth = 24;
// Most pages one file may bring in; the rest are dropped and `truncated` set.
inline constexpr size_t kMaxItems = 50000;
inline constexpr size_t kMaxUrlBytes = 4096;
inline constexpr size_t kMaxTitleBytes = 512;

// One page, folder or split of the plan.
struct Node {
  enum class Kind { kTab, kFolder, kSplit };
  Kind kind = Kind::kTab;
  std::string title;
  std::string url;             // kTab only; always http(s)
  std::vector<Node> children;  // kFolder: contents; kSplit: 2-4 tabs
};

struct ParseStats {
  size_t items = 0;     // pages kept
  size_t rejected = 0;  // dropped: not http(s), too long, bad UTF-8
  bool truncated = false;  // stopped at kMaxItems
};

struct PlanSpace {
  std::string name;
  std::string icon;                 // "" = the default
  std::optional<Theme> theme;       // nullopt = the next preset
  std::vector<Node> pinned;         // pinned area (folders and splits allowed)
  std::vector<Node> today;          // unpinned tabs
};

struct Plan {
  std::vector<PlanSpace> spaces;
  std::vector<Node> favorites;      // shared across spaces (single tabs)
  ParseStats stats;
};

// What an import added. `skipped` = pages that were already there.
struct Counts {
  int spaces = 0, folders = 0, pinned = 0, splits = 0, tabs = 0, favorites = 0;
  int skipped = 0;
  int Total() const { return spaces + folders + pinned + splits + tabs + favorites; }
};

// "12 pinned tabs, 3 folders, 2 spaces" (zero parts left out; singular where
// it is 1); "Nothing new to import" when nothing was added.
std::string CountsText(const Counts& counts);

// ---- the places an import can start from (the card's first step) ---------------------------
enum class SourceKind { kArc, kChromium, kHtml };
struct Source {
  const char* id;    // arc, chrome, chromium, brave, edge, vivaldi, helium, html
  const char* name;  // "Arc", "Google Chrome", …; also the space bookmarks go into
  SourceKind kind;
  const char* icon;  // the space's emoji
};
const std::vector<Source>& Sources();
const Source* FindSource(const std::string& id);

// ---- readers ---------------------------------------------------------------------------------
// Each returns false with a short reason in |error| (no file content in it)
// when the text is not what it claims to be. Plain pages are never lost to a
// bad neighbour: one hostile entry is dropped, not the whole file.
bool ParseArc(const std::string& text, Plan* out, std::string* error);
bool ParseChromiumBookmarks(const std::string& text, std::vector<Node>* out,
                            ParseStats* stats, std::string* error);
bool ParseBookmarksHtml(const std::string& text, std::vector<Node>* out,
                        ParseStats* stats, std::string* error);

// A browser's profiles' bookmarks -> a plan: one space named |space_name|;
// one profile's bookmarks go straight into it, several become a folder each.
struct ProfileTree {
  std::string profile;
  std::vector<Node> nodes;
};
Plan BookmarksPlan(const std::string& space_name, const std::string& icon,
                   std::vector<ProfileTree> trees, const ParseStats& stats);

// ---- small checks (also used by the tests) -----------------------------------------------------
bool ValidUtf8(const std::string& s);
// |url| trimmed, when it is a plain http(s) address (<= kMaxUrlBytes, valid
// UTF-8, no spaces or control characters, a host); nullopt otherwise.
std::optional<std::string> CleanUrl(const std::string& url);
// Valid UTF-8 only ("" otherwise), control characters become spaces, runs of
// spaces collapse, cut at kMaxTitleBytes on a character boundary.
std::string CleanTitle(const std::string& title);
// False when |text| nests arrays/objects deeper than |limit|.
bool JsonDepthOk(const std::string& text, size_t limit = kMaxJsonDepth);
// Number of pages (tabs) in |nodes|, any depth.
size_t CountTabs(const std::vector<Node>& nodes);

}  // namespace birch::core::importer

#endif  // BIRCH_CORE_IMPORT_H_
