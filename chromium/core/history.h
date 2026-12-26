// History behaviour (spec/saved-data.md ▸ history.json; fixture
// history-behaviour; the Mac's Data.swift `History`), engine-free and
// without files: the app owns when it loads and saves (app/library_data.h).
//
// Only http(s) pages are recorded, one entry per exact address string; a
// visit adds 1 and sets `last` to now; an empty title keeps the old one.
// When more than 20,000 pages exist, saving keeps the newest 15,000.
// Private windows never reach this (the window refuses before recording).
//
// Owner: wave-3 agent 8 (cx-peek-split-library).
#ifndef BIRCH_CORE_HISTORY_H_
#define BIRCH_CORE_HISTORY_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/archive_history.h"

namespace birch::core {

constexpr size_t kHistoryCap = 20000;   // more than this ...
constexpr size_t kHistoryKeep = 15000;  // ... keeps this many, newest first

class History {
 public:
  // Replaces everything (the decoded history.json; a later duplicate wins).
  void Load(const std::vector<HistoryEntry>& entries);

  // A page finished loading. False (nothing changed) unless |url| is http(s).
  bool Record(const std::string& url, const std::string& title, int64_t now);

  // Each returns how many pages were forgotten.
  size_t RemoveSince(int64_t since);          // last >= since (0 = every page)
  size_t RemoveOlderThan(int64_t cutoff);     // last < cutoff
  size_t RemoveSite(const std::string& site_key);  // core::SiteKey of the host
  bool RemoveUrl(const std::string& url);
  // Clear Browsing Data / Forget This Site: pages last visited at or after
  // |since| (0 = any date) on |site_key| ("" = any site).
  size_t RemoveMatching(int64_t since, const std::string& site_key);

  // Browser import: a page already here keeps the larger visit count and the
  // later date (and its title unless it is empty). Returns how many were new.
  size_t Merge(const std::vector<HistoryEntry>& imported);

  size_t Count() const { return entries_.size(); }
  const HistoryEntry* Find(const std::string& url) const;
  // Every page, newest first; a query keeps pages whose address or title
  // holds every word.
  std::vector<HistoryEntry> List(const std::string& query, size_t limit) const;
  // The command bar's ranking (core/suggest.h SearchHistory).
  std::vector<HistoryEntry> Search(const std::string& query, size_t limit,
                                   int64_t now) const;
  // Text of 2+ characters without a space: the best-scoring page whose host
  // (without "www.") starts with it.
  std::optional<HistoryEntry> TopHostMatch(const std::string& text,
                                           int64_t now) const;

  // What to write: applies the 20,000 -> 15,000 cap first (dropping the
  // oldest), then returns every entry.
  std::vector<HistoryEntry> ForSave();

 private:
  std::map<std::string, HistoryEntry> entries_;
};

// "Today", "Yesterday", "Previous 7 Days" or "Earlier" for a date, as the
// Mac's Library: calendar days in the person's time zone (|utc_offset|
// seconds east of UTC), then "within the last 7 × 24 hours".
std::string LibraryGroup(int64_t when, int64_t now, int64_t utc_offset);

// <profile>/history.json. A missing file is an empty history (true); a file
// that does not decode strictly is also an empty history, as the spec says,
// but returns false so the app can log it, and is copied to
// history.unreadable-<unix seconds>.json first.
bool LoadHistoryFile(const std::string& profile_dir, History* history);
// Those copies hold browsing history too: deletes them all, or (|before| > 0)
// only the ones made before then. Returns how many went.
size_t ForgetUnreadableHistory(const std::string& profile_dir, int64_t before = 0);
bool SaveHistoryFile(const std::string& profile_dir, History* history);

}  // namespace birch::core

#endif  // BIRCH_CORE_HISTORY_H_
