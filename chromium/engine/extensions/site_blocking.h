// Per-site "blocking off" for Birch's built-in list (spec S7: a broken site
// gets a per-site toggle, never a global off switch). Two lists of sites, set
// by app/site_controls.h and read on the IO thread by the built-in handler:
// one for normal contexts (saved: settings.json blockingDisabledSites) and one
// for private windows (this session only, memory). A page's subresource
// requests are exempt when the page's own top-level host is on the list that
// matches its context; every other site stays blocked.
//
// This covers only Birch's built-in list (private windows and separate-login
// spaces). uBlock Origin Lite, which runs in the normal profile, has no way
// to be told to skip a site from outside its own package and pop-up, so it
// keeps blocking there (CLAUDE.md ▸ Chromium edition ▸ Navigation policy).
#ifndef BIRCH_ENGINE_EXTENSIONS_SITE_BLOCKING_H_
#define BIRCH_ENGINE_EXTENSIONS_SITE_BLOCKING_H_

#include <string>
#include <vector>

namespace birch::engine::extensions {

// Any thread. |sites|: site keys or hosts (core::SiteHostIsIn matching).
void SetBlockingOffSites(bool is_private, const std::vector<std::string>& sites);
// Any thread. |page_host|: the host of the tab's main-frame address.
bool BlockingOffForHost(bool is_private, const std::string& page_host);
// For tests and logs: requests the built-in list let through because of it.
int BuiltInExemptedCount();
void NoteBuiltInExempted();

}  // namespace birch::engine::extensions

#endif  // BIRCH_ENGINE_EXTENSIONS_SITE_BLOCKING_H_
