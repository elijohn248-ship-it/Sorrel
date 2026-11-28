#include "core/site_controls.h"

#include "core/json.h"

namespace birch::core::site_controls {

std::string StateJson(const State& s) {
  Json out = {{"id", s.tab_id},          {"site", s.site},
              {"canToggle", s.can_toggle}, {"off", s.off},
              {"builtIn", s.built_in},     {"private", s.is_private},
              {"canClear", s.can_clear}, {"ubol", s.can_open_ubol}};
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string ResultJson(const std::string& text, bool ok) {
  Json out = {{"text", text}, {"ok", ok}};
  return out.dump(-1, ' ', false, Json::error_handler_t::replace);
}

}  // namespace birch::core::site_controls
