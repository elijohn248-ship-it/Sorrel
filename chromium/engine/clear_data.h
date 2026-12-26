// Clearing what Chromium stores for the person's sites: cookies, site
// storage and the HTTP cache, in every storage context Aureo has created
// (the normal profile and each separate-login space; private contexts live
// in memory and go with their last page). Used by app/clear_data.h for
// Clear Browsing Data and Forget This Site.
//
// What CEF 158 offers, and so what is exact and what is not:
//  - Cookies: CefCookieManager visiting with delete; each cookie carries
//    its creation time, so time ranges and per-site clearing are exact.
//  - HTTP cache: CefRequestContext::ClearHttpCache clears the whole cache
//    only. A time range or a single site therefore clears everything in the
//    cache (a cache holds nothing the person can't get again).
//  - Site storage (localStorage, IndexedDB, Cache Storage, service workers,
//    file systems, WebSQL): no direct CEF API. The only way is the DevTools
//    call Storage.clearDataForOrigin on a page of that context (engine.h
//    Page::ClearOriginStorage, the one production use of it besides the
//    fixed media subscriptions). It clears an origin completely, not by
//    time, so storage is cleared only for "all time" or for a whole site; a
//    bounded time range leaves site storage alone and says so
//    (storage_skipped_for_range). Chromium cannot say which origins stored
//    something, so Aureo names them: every origin a page of that context was
//    loaded from, in this run or an earlier one (core/site_origins.h, never
//    private pages), the addresses in History, and the hosts with a cookie.
//    An origin that only ever ran inside another site's page is not among
//    them. It needs a loaded page in that context; origins in a context with
//    no loaded page are counted in storage_unreachable and stay listed.
//  - Listing sites with stored data (ListStoredSites): visits cookies via
//    CefCookieManager::VisitAllCookies (exact across restarts) and queries
//    Storage.getUsageAndQuota for known_origins() when a live page exists
//    in that context (covers quota-managed storage: IndexedDB, FileSystem,
//    Service Workers, Cache Storage; Chromium's QuotaManager does not report
//    DOM localStorage). Private contexts are never included.
#ifndef BIRCH_ENGINE_CLEAR_DATA_H_
#define BIRCH_ENGINE_CLEAR_DATA_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace birch::engine {

struct StoredSite {
  std::string site;
  std::string summary;
  bool has_cookies = false;
};

struct ClearScope {
  bool cookies = false;
  bool site_storage = false;
  bool cache = false;
  // Unix seconds; only data from then on is cleared (0 = all time).
  int64_t since_seconds = 0;
  // core::SiteKey of the one site to clear ("" = every site).
  std::string site_key;
  // Addresses from History, taken before it was cleared: more origins whose
  // storage to clear.
  std::vector<std::string> history_urls;
};

struct ClearOutcome {
  int contexts = 0;             // storage contexts visited
  int cookies_deleted = 0;
  int storage_origins_cleared = 0;
  int storage_unreachable = 0;  // origins with no loaded page to clear through
  bool storage_skipped_for_range = false;
  bool cache_cleared = false;
};

// A separate-login space's storage exists on disk but is only opened with its
// first tab. Opens these (profile UUIDs), so that the calls below reach them.
void OpenStoredProfiles(const std::vector<std::string>& ids, std::function<void()> done);

// UI thread; |done| runs on the UI thread when everything finished.
void ClearStoredData(const ClearScope& scope,
                     std::function<void(const ClearOutcome&)> done);

// Lists every website with stored cookies or site storage across normal
// stored profiles (never private profiles), grouped by core::SiteKeyOf.
// UI thread; |done| runs on the UI thread.
void ListStoredSites(std::function<void(const std::vector<StoredSite>&)> done);

}  // namespace birch::engine

#endif  // BIRCH_ENGINE_CLEAR_DATA_H_
