// What the sidebar's site controls are told (app -> UI, as JSON): the per-site
// blocking toggle for the selected tab and whether Clear Browsing Data is
// available. Engine-free. The page only ever gets the tab's id (to send back),
// the site's display name (set with textContent) and three flags.
#ifndef BIRCH_CORE_SITE_CONTROLS_H_
#define BIRCH_CORE_SITE_CONTROLS_H_

#include <string>

namespace birch::core::site_controls {

struct State {
  std::string tab_id;     // the selected tab (uppercase UUID), "" if none
  std::string site;       // its site key, e.g. "example.com"; "" if none
  bool can_toggle = false;  // an http(s) page is selected
  bool off = false;         // blocking is off for this site in this window
  bool built_in = false;    // this window's blocking is Birch's built-in list
                            // (private window, separate-login space); false =
                            // uBlock Origin Lite, which the toggle can't reach
  bool is_private = false;  // the "off" lasts only until Birch quits
  bool can_clear = false;   // Clear Browsing Data / Forget (not in private)
  bool can_open_ubol = false;  // uBlock Origin Lite runs here and has a settings page
};

// {"id":…,"site":…,"canToggle":…,"off":…,"builtIn":…,"private":…,"canClear":…,"ubol":…}
std::string StateJson(const State& state);
// {"text":…,"ok":bool}: the result line of a clear.
std::string ResultJson(const std::string& text, bool ok);

}  // namespace birch::core::site_controls

#endif  // BIRCH_CORE_SITE_CONTROLS_H_
