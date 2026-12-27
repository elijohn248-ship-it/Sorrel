#include "core/history.h"

#include <algorithm>
#include <charconv>

#include "core/clear_data.h"
#include "core/codec.h"
#include "core/site.h"
#include "core/suggest.h"

namespace birch::core {

namespace {

bool IsWebAddress(const std::string& url) {
  return StartsWithNoCase(url, "http://") || StartsWithNoCase(url, "https://");
}

std::vector<std::string> Words(const std::string& query) {
  std::vector<std::string> out;
  for (const std::string& w : Split(ToLowerAscii(query), ' ')) {
    if (!w.empty()) out.push_back(w);
  }
  return out;
}

bool NewerFirst(const HistoryEntry& a, const HistoryEntry& b) {
  return a.last != b.last ? a.last > b.last : a.url < b.url;
}

int64_t FloorDiv(int64_t a, int64_t b) {
  int64_t q = a / b;
  return (a % b != 0 && (a < 0)) ? q - 1 : q;
}

}  // namespace

void History::Load(const std::vector<HistoryEntry>& entries) {
  entries_.clear();
  for (const HistoryEntry& e : entries) entries_[e.url] = e;
}

bool History::Record(const std::string& url, const std::string& title,
                     int64_t now) {
  if (!IsWebAddress(url)) return false;
  auto it = entries_.find(url);
  if (it == entries_.end()) {
    HistoryEntry e;
    e.url = url;
    it = entries_.emplace(url, std::move(e)).first;
  }
  it->second.visits += 1;
  it->second.last = now;
  if (!title.empty()) it->second.title = title;
  return true;
}

size_t History::RemoveSince(int64_t since) {
  size_t removed = 0;
  for (auto it = entries_.begin(); it != entries_.end();) {
    if (since <= 0 || it->second.last >= since) {
      it = entries_.erase(it);
      removed++;
    } else {
      ++it;
    }
  }
  return removed;
}

size_t History::RemoveOlderThan(int64_t cutoff) {
  size_t removed = 0;
  for (auto it = entries_.begin(); it != entries_.end();) {
    if (it->second.last < cutoff) {
      it = entries_.erase(it);
      removed++;
    } else {
      ++it;
    }
  }
  return removed;
}

size_t History::RemoveSite(const std::string& site_key) {
  size_t removed = 0;
  for (auto it = entries_.begin(); it != entries_.end();) {
    if (SiteKeyOf(it->first) == site_key) {
      it = entries_.erase(it);
      removed++;
    } else {
      ++it;
    }
  }
  return removed;
}

size_t History::RemoveMatching(int64_t since, const std::string& site_key) {
  size_t removed = 0;
  for (auto it = entries_.begin(); it != entries_.end();) {
    const bool in_range = since <= 0 || it->second.last >= since;
    const bool on_site = site_key.empty() || SiteKeyOf(it->first) == site_key;
    if (in_range && on_site) {
      it = entries_.erase(it);
      removed++;
    } else {
      ++it;
    }
  }
  return removed;
}

bool History::RemoveUrl(const std::string& url) {
  return entries_.erase(url) > 0;
}

size_t History::Merge(const std::vector<HistoryEntry>& imported) {
  size_t added = 0;
  for (const HistoryEntry& e : imported) {
    auto it = entries_.find(e.url);
    if (it == entries_.end()) {
      entries_[e.url] = e;
      added++;
    } else {
      it->second.visits = std::max(it->second.visits, e.visits);
      it->second.last = std::max(it->second.last, e.last);
      if (it->second.title.empty()) it->second.title = e.title;
    }
  }
  return added;
}

const HistoryEntry* History::Find(const std::string& url) const {
  auto it = entries_.find(url);
  return it == entries_.end() ? nullptr : &it->second;
}

std::vector<HistoryEntry> History::List(const std::string& query,
                                        size_t limit) const {
  const std::vector<std::string> words = Words(query);
  std::vector<HistoryEntry> pool;
  for (const auto& kv : entries_) {
    const HistoryEntry& e = kv.second;
    bool ok = true;
    if (!words.empty()) {
      const std::string u = ToLowerAscii(e.url), t = ToLowerAscii(e.title);
      for (const std::string& w : words) {
        if (u.find(w) == std::string::npos && t.find(w) == std::string::npos) {
          ok = false;
          break;
        }
      }
    }
    if (ok) pool.push_back(e);
  }
  std::sort(pool.begin(), pool.end(), NewerFirst);
  if (pool.size() > limit) pool.resize(limit);
  return pool;
}

std::vector<HistoryEntry> History::Search(const std::string& query,
                                          size_t limit, int64_t now) const {
  std::vector<HistoryEntry> all;
  all.reserve(entries_.size());
  for (const auto& kv : entries_) all.push_back(kv.second);
  return SearchHistory(all, query, limit, now);
}

std::optional<HistoryEntry> History::TopHostMatch(const std::string& text,
                                                  int64_t now) const {
  const std::string q = ToLowerAscii(text);
  if (q.size() < 2 || q.find(' ') != std::string::npos) return std::nullopt;
  for (const HistoryEntry& e : Search(q, 5, now)) {
    std::string host = ToLowerAscii(UrlHost(e.url).value_or(""));
    size_t pos;
    while ((pos = host.find("www.")) != std::string::npos) host.erase(pos, 4);
    if (host.rfind(q, 0) == 0) return e;
  }
  return std::nullopt;
}

std::vector<HistoryEntry> History::ForSave() {
  if (entries_.size() > kHistoryCap) {
    std::vector<HistoryEntry> all;
    all.reserve(entries_.size());
    for (const auto& kv : entries_) all.push_back(kv.second);
    std::sort(all.begin(), all.end(), NewerFirst);
    all.resize(kHistoryKeep);
    entries_.clear();
    for (const HistoryEntry& e : all) entries_[e.url] = e;
  }
  std::vector<HistoryEntry> out;
  out.reserve(entries_.size());
  for (const auto& kv : entries_) out.push_back(kv.second);
  return out;
}

std::string LibraryGroup(int64_t when, int64_t now, int64_t utc_offset) {
  const int64_t day = FloorDiv(when + utc_offset, 86400);
  const int64_t today = FloorDiv(now + utc_offset, 86400);
  if (day == today) return "Today";
  if (day == today - 1) return "Yesterday";
  if (when > now - 7 * 86400) return "Previous 7 Days";
  return "Earlier";
}

constexpr char kUnreadablePrefix[] = "history.unreadable-";

bool LoadHistoryFile(const std::string& profile_dir, History* history) {
  const std::string path = JoinPath(profile_dir, "history.json");
  history->Load({});
  if (!FileExists(path)) return true;
  std::string text, error;
  std::vector<HistoryEntry> list;
  if (!ReadFileUtf8Path(path, &text) || !DecodeHistory(text, &list, &error)) {
    CopyFileUtf8Path(path, JoinPath(profile_dir, kUnreadablePrefix + std::to_string(NowSeconds()) + ".json"));
    return false;
  }
  history->Load(list);
  return true;
}

size_t ForgetUnreadableHistory(const std::string& profile_dir, int64_t before) {
  const std::string prefix = kUnreadablePrefix, suffix = ".json";
  size_t removed = 0;
  for (const std::string& name : ListDirectory(profile_dir)) {
    if (name.size() <= prefix.size() + suffix.size() || !name.starts_with(prefix) || !name.ends_with(suffix)) continue;
    int64_t made = 0;
    const char* end = name.data() + name.size() - suffix.size();
    const auto parsed = std::from_chars(name.data() + prefix.size(), end, made);
    if (parsed.ec != std::errc() || parsed.ptr != end || (before > 0 && made >= before)) continue;
    if (RemoveFileUtf8Path(JoinPath(profile_dir, name))) ++removed;
  }
  return removed;
}

bool SaveHistoryFile(const std::string& profile_dir, History* history) {
  return WriteFileAtomic(JoinPath(profile_dir, "history.json"),
                         EncodeHistory(history->ForSave()));
}

}  // namespace birch::core
