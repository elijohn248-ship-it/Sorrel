#include "app/site_controls.h"

#include <algorithm>
#include <vector>

#include "core/clear_data.h"
#include "core/site.h"
#include "engine/extensions/bundled.h"
#include "engine/extensions/site_blocking.h"
#include "include/cef_task.h"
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

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};
void Post(std::function<void()> fn, int64_t delay_ms) {
  CefPostDelayedTask(TID_UI, new FnTask(std::move(fn)), delay_ms);
}

std::function<void()> g_listener;
int g_waiting = 0;  // changes on their way to uBOL

void SaveNow() {
  if (!core::SaveSettings(g_profile_dir, *g_settings)) {
    platform::Log("site controls: settings.json could not be saved");
  }
}

bool HasDot(const std::string& s) { return s.find('.') != std::string::npos; }

// uBOL's list becomes the saved one. Names without a dot ("google") mean
// something only to Aureo and stay; the order the person knows is kept.
bool Adopt(const std::vector<std::string>& theirs) {
  std::vector<std::string>& ours = g_settings->blockingDisabledSites;
  std::vector<std::string> next;
  for (const std::string& s : ours) {
    if (!HasDot(s) || std::find(theirs.begin(), theirs.end(), s) != theirs.end()) next.push_back(s);
  }
  for (const std::string& s : theirs) {
    if (std::find(next.begin(), next.end(), s) == next.end()) next.push_back(s);
  }
  if (next == ours) return false;
  ours = next;
  engine::extensions::SetBlockingOffSites(false, ours);
  return true;
}

// The answer to a change or exchange. While another change waits, uBOL's list
// is out of date and must not replace what the person just chose.
void Settle(const engine::extensions::UbolSiteAnswer& answer) {
  if (!answer.ok || g_waiting > 0) return;
  bool changed = false;
  if (answer.has_list) {
    changed = Adopt(answer.off);
    if (g_settings->blockingSitesSync != "done") {
      g_settings->blockingSitesSync = "done";
      SaveNow();
    } else if (changed) {
      SaveNow();
    }
  }
  if (changed && g_listener) g_listener();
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

void SetChangeListener(std::function<void()> listener) { g_listener = std::move(listener); }

void Exchange(int64_t delay_ms) {
  if (delay_ms > 0) {
    Post([] { Exchange(0); }, delay_ms);
    return;
  }
  if (!g_settings || g_waiting > 0 || !engine::extensions::UbolSitesAvailable()) return;
  engine::extensions::UbolSiteChange change;
  const std::string& state = g_settings->blockingSitesSync;
  if (state != "done") {
    change.off = g_settings->blockingDisabledSites;
    change.exact = state == "pending";
  }
  ++g_waiting;
  engine::extensions::ChangeUbolSites(change, [](const engine::extensions::UbolSiteAnswer& answer) {
    --g_waiting;
    Settle(answer);
  });
}

bool IsOff(const std::string& address_or_host, bool is_private) {
  std::optional<std::string> host = HostOf(address_or_host);
  return host && core::SiteHostIsIn(host, ListFor(is_private));
}

namespace {
// |list| (saved, or this session's private one) was |before| and has changed:
// every blocker follows, settings.json is saved.
void Commit(const std::vector<std::string>& before, bool is_private, std::function<void(bool)> done) {
  std::vector<std::string>& list = ListFor(is_private);
  engine::extensions::SetBlockingOffSites(is_private, list);
  // The names that went, and the one that came: what uBOL is told.
  engine::extensions::UbolSiteChange change;
  for (const std::string& s : before) {
    if (HasDot(s) && std::find(list.begin(), list.end(), s) == list.end()) change.on.push_back(s);
  }
  for (const std::string& s : list) {
    if (HasDot(s) && std::find(before.begin(), before.end(), s) == before.end()) change.off.push_back(s);
  }
  const bool tell = !is_private && !(change.on.empty() && change.off.empty());
  if (tell && !engine::extensions::UbolSitesAvailable() && g_settings->blockingSitesSync == "done") {
    g_settings->blockingSitesSync = "pending";
  }
  const bool send = tell && engine::extensions::UbolSitesAvailable();
  if (send) {
    // Never exchanged yet: what uBOL already had off is joined first.
    if (g_settings->blockingSitesSync == "new") change.off = list;
    else g_settings->blockingSitesSync = "pending";  // until the answer, also across a crash
  }
  if (!is_private) SaveNow();
  if (send) {
    ++g_waiting;
    engine::extensions::ChangeUbolSites(
        change, [before, done](const engine::extensions::UbolSiteAnswer& answer) {
          --g_waiting;
          if (!answer.ok && g_waiting == 0) {
            // Blocking that is running is never shown as off (nor the reverse).
            g_settings->blockingDisabledSites = before;
            engine::extensions::SetBlockingOffSites(false, before);
            SaveNow();
            if (g_listener) g_listener();
          }
          Settle(answer);
          if (done) done(answer.ok);
        });
  } else if (done) {
    Post([done] { done(true); }, 0);
  }
}
}  // namespace

bool SetOff(const std::string& address_or_host, bool off, bool is_private,
            std::string* site, std::function<void(bool)> done) {
  std::optional<std::string> host = HostOf(address_or_host);
  std::optional<std::string> key = core::SiteKey(host);
  if (!host || !key || (!is_private && !g_settings)) {
    return false;
  }
  if (site) *site = *key;
  std::vector<std::string>& list = ListFor(is_private);
  const std::vector<std::string> before = list;
  if (off) {
    if (!core::SiteHostIsIn(host, list)) list.push_back(*key);
  } else {
    list.erase(std::remove_if(list.begin(), list.end(),
                              [&](const std::string& entry) {
                                return core::SiteHostIsIn(host, {entry});
                              }),
               list.end());
  }
  Commit(before, is_private, std::move(done));
  platform::Log(std::string("site controls: blocking ") + (off ? "off" : "on") +
                " for one site" + (is_private ? " (private, this session)" : ""));
  return true;
}

void EditSite(const std::string& site, bool add) {
  if (!g_settings) return;
  std::vector<std::string>& list = g_settings->blockingDisabledSites;
  const std::vector<std::string> before = list;
  list.erase(std::remove(list.begin(), list.end(), site), list.end());
  if (add) list.push_back(site);
  if (list == before) return;
  Commit(before, false, nullptr);
  platform::Log(std::string("site controls: exceptions ") + (add ? "gained" : "lost") + " a site");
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
