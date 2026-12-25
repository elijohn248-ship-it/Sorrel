#include "core/clear_data.h"

#include <optional>

#include "core/codec.h"
#include "core/site.h"

namespace birch::core {

int64_t ClearRangeStart(ClearRange range, int64_t now_seconds) {
  switch (range) {
    case ClearRange::kHour: return now_seconds - 3600;
    case ClearRange::kDay: return now_seconds - 24 * 3600;
    case ClearRange::kWeek: return now_seconds - 7 * 24 * 3600;
    case ClearRange::kFourWeeks: return now_seconds - 28 * 24 * 3600;
    case ClearRange::kAll: return 0;
  }
  return 0;
}

bool ParseClearRange(const std::string& name, ClearRange* out) {
  static const struct { const char* name; ClearRange range; } kNames[] = {
      {"hour", ClearRange::kHour},       {"day", ClearRange::kDay},
      {"week", ClearRange::kWeek},       {"fourweeks", ClearRange::kFourWeeks},
      {"all", ClearRange::kAll}};
  for (const auto& n : kNames) {
    if (name == n.name) {
      *out = n.range;
      return true;
    }
  }
  return false;
}

std::string SiteKeyOf(const std::string& address_or_host) {
  std::optional<std::string> host = UrlHost(address_or_host);
  if (!host) {
    // A bare host has no scheme authority; give it one. A bare IPv6 address
    // (a key this function returned: "::1") needs its brackets back.
    const bool ipv6 = address_or_host.find(':') != address_or_host.rfind(':') &&
                      address_or_host.find_first_of("[/") == std::string::npos;
    host = UrlHost(ipv6 ? "https://[" + address_or_host + "]/"
                        : "https://" + address_or_host + "/");
  }
  std::optional<std::string> key = SiteSettingsKey(host);
  return key ? *key : std::string();
}

size_t RemoveArchivedTabs(std::vector<ArchivedTab>* list, int64_t since,
                          const std::string& site_key) {
  size_t removed = 0;
  std::vector<ArchivedTab> kept;
  for (auto& tab : *list) {
    bool in_range = since <= 0 || tab.date >= since;
    bool on_site = site_key.empty() || SiteKeyOf(tab.url) == site_key;
    if (in_range && on_site) {
      removed++;
    } else {
      kept.push_back(std::move(tab));
    }
  }
  *list = std::move(kept);
  return removed;
}

bool ClearArchiveFile(const std::string& profile_dir, int64_t since,
                      const std::string& site_key, size_t* removed) {
  *removed = 0;
  const std::string path = JoinPath(profile_dir, "archive.json");
  std::string text, error;
  if (!ReadFileUtf8Path(path, &text)) {
    return true;  // no archive yet
  }
  std::vector<ArchivedTab> list;
  if (!DecodeArchive(text, &list, &error)) {
    return false;
  }
  *removed = RemoveArchivedTabs(&list, since, site_key);
  if (*removed == 0) {
    return true;
  }
  return WriteFileAtomic(path, EncodeArchive(list));
}

std::string FormatSiteDataSummary(const std::set<std::string>& storage_types) {
  if (storage_types.empty()) return std::string();
  auto has_any = [&](std::initializer_list<const char*> names) {
    for (const char* name : names) {
      if (storage_types.count(name) > 0) return true;
    }
    return false;
  };
  std::vector<std::string> parts;
  if (has_any({"cookies"})) parts.push_back("Cookies");
  if (has_any({"local_storage", "session_storage"})) parts.push_back("Local storage");
  if (has_any({"indexeddb", "websql", "file_systems"})) parts.push_back("Databases");
  if (has_any({"service_workers"})) parts.push_back("Offline data");
  if (has_any({"cache_storage", "appcache"})) parts.push_back("Cache");
  if (parts.empty()) parts.push_back("Other data");
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i > 0) out += ", ";
    out += parts[i];
  }
  return out;
}

}  // namespace birch::core
