// Peek (link preview): which navigation becomes a preview over the page.
// Spec: spec/peek.md; fixture: spec/fixtures/peek.json. Engine-free and
// UI-free; the engine reports a clicked link, the window asks this.
#ifndef BIRCH_CORE_PEEK_H_
#define BIRCH_CORE_PEEK_H_

#include <optional>
#include <string>
#include <vector>

namespace birch::core::peek {

enum class Navigation { kLinkClick, kTypedOrRedirect, kFormSubmit, kScript };
enum class Modifier { kNone, kCommand, kMiddle, kShift };
enum class Outcome { kPeek, kNavigate, kBackgroundTab, kAskOtherApp };

struct Input {
  std::string link;                  // the address being navigated to
  Navigation navigation = Navigation::kLinkClick;
  Modifier modifier = Modifier::kNone;
  // A sidebar tab (not a mini window, a Peek page, ...).
  bool page_is_a_tab = true;
  std::optional<std::string> page_url;    // the page's committed address
  std::optional<std::string> pinned_url;  // where a pinned tab returns
  bool pinned_or_favorite = false;
  bool peek_links_from_all_tabs = true;
  bool peek_links_from_pinned_tabs = true;
  std::vector<std::string> excluded_sites;
  std::string search_engine_url;     // template with %s
};

// spec/peek.md ▸ Decision, in order.
Outcome Decide(const Input& input);

// "peek", "navigate", "background tab", "ask to open another app".
const char* OutcomeName(Outcome outcome);

// A command-line argument another app handed Aureo (a link opened from
// another app): the address when it is a plain http:// or https:// address of
// at most 4096 bytes with a host and no control characters or spaces; else
// nothing (every other argument, scheme and file path is ignored).
std::optional<std::string> LaunchLink(const std::string& argument);

// The same, or a web page on this computer that the file manager opened with
// Aureo: file:///<path> ending in .html, .htm or .xhtml, never one on another
// computer. Only for what the system hands over: a website's own links to
// files are refused by Chromium and never come here.
std::optional<std::string> LaunchTarget(const std::string& argument);

}  // namespace birch::core::peek

#endif  // BIRCH_CORE_PEEK_H_
