// Clear Browsing Data and Forget This Site, the engine/core side (no UI yet:
// a later sidebar/Library UI calls these; tests/hooks/clear_hooks.cc drives
// them). Mirrors the Mac's Cleanup.swift (CLAUDE.md ▸ "Clearing and freeing
// up"): ranges last hour / 24 h / 7 days / 4 weeks / all; history (pages +
// downloads list + archived tabs), cookies and site data, cache. Forget This
// Site: that site's history, archive entries, site data and cache.
//
// Today "history" means the archived tabs (archive.json). The Chromium
// edition has no history.json or downloads list yet; their owners register a
// clearer with SetHistoryClearer / SetDownloadsClearer and both entry points
// call it. Private windows need nothing (in-memory contexts).
#ifndef BIRCH_APP_CLEAR_DATA_H_
#define BIRCH_APP_CLEAR_DATA_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/clear_data.h"
#include "engine/clear_data.h"

namespace birch::app {

struct ClearRequest {
  core::ClearRange range = core::ClearRange::kAll;
  bool history = false;    // pages, downloads list, archived tabs
  bool site_data = false;  // cookies and site storage
  bool cache = false;
};

struct ClearReport {
  size_t archived_removed = 0;
  size_t history_removed = 0;    // from a registered history clearer
  size_t downloads_removed = 0;  // from a registered downloads clearer
  bool archive_failed = false;   // archive.json existed but couldn't be read/written
  engine::ClearOutcome engine;
};

// A registered clearer removes entries dated at or after |since| (unix
// seconds, 0 = all) on |site_key| ("" = every site) and returns how many.
using ListClearer = std::function<size_t(int64_t since, const std::string& site_key)>;
void SetHistoryClearer(ListClearer clearer);
void SetDownloadsClearer(ListClearer clearer);
// Site icons (core::FaviconStore): cleared with the cache and by Forget This Site.
void SetIconClearer(ListClearer clearer);
// The separate-login spaces' profile UUIDs: their storage is cleared and listed
// as well, whether or not a tab of theirs is open.
void SetLoginProfiles(std::function<std::vector<std::string>()> list);

// UI thread; |done| runs on the UI thread. |now_seconds| lets tests pin the
// clock (0 = the real time).
void ClearBrowsingData(const ClearRequest& request,
                       std::function<void(const ClearReport&)> done,
                       int64_t now_seconds = 0);
// |address_or_host|: a page address or a host; its site is core::SiteKey
// (example.com covers its subdomains). Clears that site's history, archive
// entries, cookies, site storage and cache (the whole HTTP cache: CEF can't
// clear one site's). False when no site can be read from it.
bool ForgetSite(const std::string& address_or_host,
                std::function<void(const ClearReport&)> done);

// Manage Website Data: lists sites with stored cookies/storage across normal
// profiles, and removes stored cookies/storage for selected site keys (leaving
// history, archived tabs, icons and zoom intact, as on the Mac).
void ListWebsiteData(std::function<void(std::vector<core::WebsiteDataRow>)> done);
void RemoveWebsiteData(const std::vector<std::string>& sites,
                       std::function<void()> done);

}  // namespace birch::app

#endif  // BIRCH_APP_CLEAR_DATA_H_
