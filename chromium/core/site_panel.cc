#include "core/site_panel.h"

#include "core/json.h"
#include "core/site.h"

namespace birch::core::site_panel {

std::string ButtonState(bool web_page, int blocked, bool location_allowed) {
  if (!web_page) return "none";
  if (blocked > 0) return "blocked";
  return location_allowed ? "location" : "quiet";
}

std::string ButtonJson(const std::string& tab_id, const std::string& state, int blocked,
                       const std::string& site) {
  Json out = {{"id", tab_id}, {"state", state}, {"count", blocked}, {"site", site}};
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string PopupLabel(const std::string& url) {
  const size_t scheme = url.find("://");
  std::string rest = scheme == std::string::npos ? url : url.substr(scheme + 3);
  const size_t cut = rest.find_first_of("?#");
  if (cut != std::string::npos) rest = rest.substr(0, cut);
  if (rest.size() > 80) rest = rest.substr(0, 79) + "\xE2\x80\xA6";
  return rest;
}

std::string PanelJson(const State& s) {
  Json popups = Json::array();
  for (const Popup& p : s.popups) popups.push_back({{"id", p.id}, {"label", p.label}});
  Json out = {{"id", s.tab_id},     {"site", s.site},       {"shown", s.shown},
              {"secure", s.secure}, {"popups", popups},     {"blocked", s.blocked},
              {"allowed", s.allowed}, {"canSave", s.can_save},
              {"location", s.location == "allowed" || s.location == "denied" || s.location == "unavailable"
                             ? s.location : std::string("none")},
              {"auto", s.by_itself}};
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

}  // namespace birch::core::site_panel
