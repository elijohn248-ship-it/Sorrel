#include "app/site_controls.h"

#include <algorithm>
#include <vector>

#include "core/clear_data.h"
#include "core/site.h"
#include "engine/extensions/site_blocking.h"
#include "platform/platform.h"

namespace birch::app::site_controls {

namespace {

core::Settings* g_settings = nullptr;
std::string g_profile_dir;
std::vector<std::string> g_private_off;  // this session only, never saved

std::optional<std::string> HostOf(const std::string& address_or_host) {
  std::optional<std::string> host = core::UrlHost(address_or_host);
  if (!host && address_or_host.find('/') == std::string::npos &&
      address_or_host.find(':') == std::string::npos) {
    host = address_or_host;
  }
  return host;
}

std::vector<std::string>& ListFor(bool is_private) {
  static std::vector<std::string> none;
  if (is_private) return g_private_off;
  return g_settings ? g_settings->blockingDisabledSites : none;
}

std::string Count(int n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

}  // namespace

void Init(core::Settings* settings, const std::string& profile_dir) {
  g_settings = settings;
  g_profile_dir = profile_dir;
  g_private_off.clear();
  engine::extensions::SetBlockingOffSites(false, settings->blockingDisabledSites);
  engine::extensions::SetBlockingOffSites(true, g_private_off);
}

bool IsOff(const std::string& address_or_host, bool is_private) {
  std::optional<std::string> host = HostOf(address_or_host);
  return host && core::SiteHostIsIn(host, ListFor(is_private));
}

bool SetOff(const std::string& address_or_host, bool off, bool is_private,
            std::string* site) {
  std::optional<std::string> host = HostOf(address_or_host);
  std::optional<std::string> key = core::SiteSettingsKey(host);
  if (!host || !key || (!is_private && !g_settings)) {
    return false;
  }
  if (site) *site = *key;
  std::vector<std::string>& list = ListFor(is_private);
  if (off) {
    if (!core::SiteHostIsIn(host, list)) list.push_back(*key);
  } else {
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const std::string& entry) {
                                return core::SiteHostIsIn(host, {entry});
                              }),
               list.end());
  }
  engine::extensions::SetBlockingOffSites(is_private, list);
  if (!is_private && !core::SaveSettings(g_profile_dir, *g_settings)) {
    platform::Log("site controls: settings.json could not be saved");
  }
  platform::Log(std::string("site controls: blocking ") + (off ? "off" : "on") +
                " for one site" + (is_private ? " (private, this session)" : ""));
  return true;
}

std::string ClearResultText(const ClearRequest& request, const ClearReport& report) {
  std::vector<std::string> done;
  if (request.history) {
    done.push_back(report.archive_failed
                       ? std::string("archived tabs could not be read")
                       : Count(static_cast<int>(report.archived_removed +
                                                report.history_removed +
                                                report.downloads_removed),
                               "history item removed", "history items removed"));
  }
  if (request.site_data) {
    done.push_back(Count(report.engine.cookies_deleted, "cookie deleted", "cookies deleted"));
    if (!report.engine.storage_skipped_for_range) {
      done.push_back(Count(report.engine.storage_origins_cleared,
                           "site's storage cleared", "sites' storage cleared"));
    }
  }
  if (request.cache) {
    done.push_back(report.engine.cache_cleared ? "cache emptied" : "cache not emptied");
  }
  std::string text = "Cleared: ";
  for (size_t i = 0; i < done.size(); ++i) text += (i ? ", " : "") + done[i];
  text += ".";
  if (request.site_data && report.engine.storage_skipped_for_range) {
    text += " Site storage (local data, IndexedDB, service workers) was left alone: "
            "it can only be cleared for all time or for a whole site.";
  }
  if (request.site_data && report.engine.storage_unreachable > 0) {
    text += " " + Count(report.engine.storage_unreachable, "site's storage", "sites' storage") +
            " could not be reached (no page of it is open in that profile).";
  }
  if (request.cache && request.range != core::ClearRange::kAll) {
    text += " The cache can't be cleared by time, so all of it was emptied.";
  }
  return text;
}

std::string ForgetResultText(const std::string& site_key, const ClearReport& report) {
  std::string text = "Forgot " + site_key + ": " +
      Count(static_cast<int>(report.archived_removed + report.history_removed +
                             report.downloads_removed),
            "history item", "history items") + ", " +
      Count(report.engine.cookies_deleted, "cookie", "cookies") + ", " +
      Count(report.engine.storage_origins_cleared, "storage origin", "storage origins") +
      " removed; the whole cache was emptied.";
  if (report.archive_failed) text += " Archived tabs could not be read.";
  if (report.engine.storage_unreachable > 0) {
    text += " Some of its storage could not be reached (no page of it is open).";
  }
  return text;
}

}  // namespace birch::app::site_controls
