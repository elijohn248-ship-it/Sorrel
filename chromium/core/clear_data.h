// Clear Browsing Data / Forget This Site: the parts that need no engine
// (CLAUDE.md ▸ "Clearing and freeing up"; the Mac's Cleanup.swift). Time
// ranges, and filtering the archived-tabs list (archive.json) by time and
// by site. Engine data (cookies, site storage, cache) is cleared by
// engine/clear_data.h; app/clear_data.h puts both together.
#ifndef BIRCH_CORE_CLEAR_DATA_H_
#define BIRCH_CORE_CLEAR_DATA_H_

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/archive_history.h"

namespace birch::core {

enum class ClearRange { kHour, kDay, kWeek, kFourWeeks, kAll };

// Unix seconds from which data counts as "in the range" ending now:
// now minus 1 h / 24 h / 7 d / 28 d; 0 for kAll (everything).
int64_t ClearRangeStart(ClearRange range, int64_t now_seconds);
// "hour", "day", "week", "fourweeks", "all" -> range; false for anything else.
bool ParseClearRange(const std::string& name, ClearRange* out);

// Removes from |list| every archived tab dated at or after |since| (0 = all
// dates) and, when |site_key| is not empty, on that site (core/site.h
// SiteSettingsKey: example.com covers www.example.com and every subdomain).
// Returns how many were removed.
size_t RemoveArchivedTabs(std::vector<ArchivedTab>* list, int64_t since,
                          const std::string& site_key);

// The same on <profile_dir>/archive.json. A missing file is zero removals;
// an unreadable one is left alone (false). Rewrites the file only when
// something was removed.
bool ClearArchiveFile(const std::string& profile_dir, int64_t since,
                      const std::string& site_key, size_t* removed);

// The site key of an address or a bare host ("https://www.a.example.com/x",
// "a.example.com" -> "example.com"); "" when it has none. A numeric address
// stays whole, so forgetting 192.168.0.1 leaves 10.0.0.1 alone.
std::string SiteKeyOf(const std::string& address_or_host);

// Summarizes Chromium storage kinds ("cookies", "local_storage", "indexeddb",
// "service_workers", "cache_storage", ...) using the Mac's Manage Website Data
// labels ("Cookies, Local storage, Databases, Offline data, Cache" or "Other data").
std::string FormatSiteDataSummary(const std::set<std::string>& storage_types);

// One site with stored data (Manage Website Data: core/settings_edit + UI).
struct WebsiteDataRow {
  std::string site;
  std::string summary;
};

}  // namespace birch::core

#endif  // BIRCH_CORE_CLEAR_DATA_H_
