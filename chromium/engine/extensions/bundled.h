// Extensions Birch ships: uBlock Origin Lite, the built-in ad and tracker
// blocker (spec S7: blocking is on by default). The official Chromium build,
// pinned in chromium/deps.json and unpacked unmodified by
// tools/fetch_deps.py, is copied beside the executable as extensions/ubol at
// build time, copied into the profile (BundledBlockerDir) and loaded from
// there at every start. It updates only with Birch (a new pin), so no
// extension update check reaches the network.
#ifndef BIRCH_ENGINE_EXTENSIONS_BUNDLED_H_
#define BIRCH_ENGINE_EXTENSIONS_BUNDLED_H_

#include <string>

#include "include/cef_command_line.h"
#include "include/cef_resource_request_handler.h"

namespace birch::engine::extensions {

// The folder uBOL is loaded from: <profile>/extensions/ubol, a copy of
// <executable dir>/extensions/ubol made because Chromium writes beside an
// unpacked extension (the installed copy may be read-only). The installed
// folder when the copy can't be made; "" when Birch ships none.
std::string BundledBlockerDir();

// Browser process only: adds the bundled blocker to --load-extension, keeping
// any test fixture already listed there. Logs whether it was found.
void AddBundledExtensions(CefRefPtr<CefCommandLine> command_line);

// Birch's built-in list (core/block_list.h) for contexts uBOL doesn't run
// in. Prepare: UI thread, once, before the first such page is created
// (reads uBOL's default rule files). The handler (IO thread) cancels
// subresource requests whose host is on the list; top-level pages load, as
// with uBOL. Nothing is fetched or saved.
void PrepareBuiltInBlocking();
// |is_private|: which per-site "blocking off" list applies (site_blocking.h).
CefRefPtr<CefResourceRequestHandler> BuiltInBlockingHandler(bool is_private = false);
// For tests and logs: domains on the list, requests cancelled so far.
size_t BuiltInListSize();
int BuiltInBlockedCount();

// Turns uBOL's bundled cookie-notice ruleset ("annoyances-cookies") and the
// matching built-in rules on or off from settings.blockCookieNotices.
// |startup|: true at launch (skips launching uBOL helper when already off).
void SetCookieNoticeBlocking(bool enabled, bool startup = false);
bool CookieNoticeSyncBusy();
void ShutdownUbolSync();

}  // namespace birch::engine::extensions

#endif  // BIRCH_ENGINE_EXTENSIONS_BUNDLED_H_
