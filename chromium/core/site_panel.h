// What the sidebar's site button and site panel are told (app -> UI, as JSON)
// and the rule that says whether a site may open pop-ups. Engine-free. The
// page only gets display text (set with textContent), counts and row ids it
// sends back; never an address it could act on.
//
// Facts (owner-approved 2026-12-06):
//   sitebutton.state {id, state: none|quiet|blocked|location, count, site}
//   sitepanel.show   {id, site, shown, secure, popups: [{id, label}], blank,
//                     allowed, canSave, location: none|denied|allowed|unavailable, auto}
//   sitepanel.close  {}
#ifndef BIRCH_CORE_SITE_PANEL_H_
#define BIRCH_CORE_SITE_PANEL_H_

#include <string>
#include <vector>

namespace birch::core::site_panel {

struct Popup {
  std::string id;     // row id (uppercase UUID) the app made
  std::string label;  // display text: host (punycode-safe) and path, shortened
};

struct State {
  std::string tab_id;     // selected tab ("" = no site to show)
  std::string site;       // site key, e.g. "example.com"
  std::string shown;      // the host as the address box shows it
  bool secure = false;
  std::vector<Popup> popups;
  int blocked = 0;        // popups.size() plus blank windows
  bool allowed = false;   // pop-ups allowed on this site now
  bool can_save = false;  // false in a private window: the switch lasts this session
  // How this page's last location question was answered (never remembered):
  // "none", "denied" or "allowed"; cleared when the page navigates or reloads.
  // "unavailable" while the edition does not ask (see engine::LocationAsksEnabled).
  std::string location = "none";
  bool by_itself = false; // opened because of a block (auto-closes)
};

// "none" when nothing to show, "quiet" for a web page, "blocked" with a count,
// "location" while the page may use the location (the Mac's location.fill).
std::string ButtonState(bool web_page, int blocked, bool location_allowed);
std::string ButtonJson(const std::string& tab_id, const std::string& state, int blocked,
                       const std::string& site);
std::string PanelJson(const State& state);
// A blocked pop-up's address as a short label: host and path, no query.
std::string PopupLabel(const std::string& url);

}  // namespace birch::core::site_panel

#endif  // BIRCH_CORE_SITE_PANEL_H_
