// uBlock Origin Lite's own pages, opened from Birch's side. Alloy-style CEF
// browsers have no extension toolbar button and chrome.tabs can't see them
// (CEF 158 has no extension handler API), so uBOL's pop-up can't learn the
// tab honestly. Birch instead opens uBOL's settings page (its manifest's
// options_page) in a normal tab, where the person adds a site to uBOL's
// trusted sites themselves. The address is built here from Birch's own
// record of where uBOL lives; no channel message carries it.
#ifndef BIRCH_ENGINE_EXTENSIONS_UBOL_PAGE_H_
#define BIRCH_ENGINE_EXTENSIONS_UBOL_PAGE_H_

#include <string>

namespace birch::engine::extensions {

// chrome-extension://<id>/<options_page>, or "" when uBOL isn't bundled or its
// manifest names no safe options page. Computed once.
std::string UbolSettingsUrl();
// Just the id (32 letters), or "".
std::string UbolId();

}  // namespace birch::engine::extensions

#endif  // BIRCH_ENGINE_EXTENSIONS_UBOL_PAGE_H_
