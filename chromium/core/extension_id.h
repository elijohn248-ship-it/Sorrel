// The id Chromium gives an unpacked extension that has no "key": 32 letters
// a-p made from the first 16 bytes of the SHA-256 of its absolute path. Birch
// loads uBlock Origin Lite from a fixed folder, so it can name the
// extension's own pages (chrome-extension://<id>/dashboard.html) without
// asking Chromium or any page. Engine-free.
#ifndef BIRCH_CORE_EXTENSION_ID_H_
#define BIRCH_CORE_EXTENSION_ID_H_

#include <string>

namespace birch::core {

// |path_bytes|: the path exactly as Chromium hashes it (UTF-8 on Linux, the
// UTF-16 code units of the path on Windows).
std::string ExtensionIdForPathBytes(const std::string& path_bytes);

// A page file name that is safe to put after the id: letters, digits, '-',
// '_', '.', and '/' inside only; no "..", no leading '/', no scheme, query
// or fragment. Returns it, or "" when it isn't.
std::string SafeExtensionPagePath(const std::string& relative);

// May a page at |from_url| take the main frame (or a new tab) to |to_url|? Any
// address that isn't chrome-extension:// is not this function's business
// (true). An extension address is allowed only when the navigation is
// Birch's own (|browser_initiated|: a typed or opened address, a tab Birch
// opens, back/forward, reload) or the page is already one of that same
// extension's pages. A web page never gets there.
bool ExtensionNavigationAllowed(const std::string& from_url,
                                const std::string& to_url, bool browser_initiated);

}  // namespace birch::core

#endif  // BIRCH_CORE_EXTENSION_ID_H_
