#include "app/clear_data.h"

#include <memory>

#include "app/library_data.h"
#include "core/codec.h"
#include "core/history.h"
#include "platform/platform.h"

namespace birch::app {

namespace {

ListClearer& HistoryClearer() { static ListClearer c; return c; }
ListClearer& DownloadsClearer() { static ListClearer c; return c; }
ListClearer& IconClearer() { static ListClearer c; return c; }
std::function<std::vector<std::string>()>& LoginProfiles() {
  static std::function<std::vector<std::string>()> f;
  return f;
}

// |then| once every separate-login space's storage is open too.
void WithAllProfiles(std::function<void()> then) {
  engine::OpenStoredProfiles(LoginProfiles() ? LoginProfiles()() : std::vector<std::string>(),
                             std::move(then));
}

std::vector<std::string> HistoryUrls() {
  std::vector<std::string> urls;
  for (const core::HistoryEntry& e : library::History().List("", core::kHistoryCap + 1)) {
    urls.push_back(e.url);
  }
  return urls;
}

void Run(const ClearRequest& request, int64_t since, const std::string& site_key,
         std::function<void(const ClearReport&)> done) {
  auto report = std::make_shared<ClearReport>();
  engine::ClearScope scope;
  if (request.site_data) scope.history_urls = HistoryUrls();  // before it goes
  if (request.history) {
    size_t removed = 0;
    if (core::ClearArchiveFile(platform::ProfileDir(), since, site_key, &removed)) {
      report->archived_removed = removed;
    } else {
      report->archive_failed = true;
    }
    if (HistoryClearer()) report->history_removed = HistoryClearer()(since, site_key);
    if (DownloadsClearer()) report->downloads_removed = DownloadsClearer()(since, site_key);
  }
  if (request.cache && IconClearer()) IconClearer()(since, site_key);
  scope.cookies = request.site_data;
  scope.site_storage = request.site_data;
  scope.cache = request.cache;
  scope.since_seconds = since;
  scope.site_key = site_key;
  WithAllProfiles([scope, report, done] {
    engine::ClearStoredData(scope, [report, done](const engine::ClearOutcome& outcome) {
      report->engine = outcome;
      done(*report);
    });
  });
}

}  // namespace

void SetHistoryClearer(ListClearer clearer) { HistoryClearer() = std::move(clearer); }
void SetDownloadsClearer(ListClearer clearer) { DownloadsClearer() = std::move(clearer); }
void SetIconClearer(ListClearer clearer) { IconClearer() = std::move(clearer); }
void SetLoginProfiles(std::function<std::vector<std::string>()> list) {
  LoginProfiles() = std::move(list);
}

void ClearBrowsingData(const ClearRequest& request,
                       std::function<void(const ClearReport&)> done,
                       int64_t now_seconds) {
  if (now_seconds == 0) now_seconds = core::NowSeconds();
  Run(request, core::ClearRangeStart(request.range, now_seconds), "", std::move(done));
}

bool ForgetSite(const std::string& address_or_host,
                std::function<void(const ClearReport&)> done) {
  const std::string key = core::SiteKeyOf(address_or_host);
  if (key.empty()) return false;
  ClearRequest everything;
  everything.history = everything.site_data = everything.cache = true;
  Run(everything, 0, key, std::move(done));
  return true;
}

void ListWebsiteData(std::function<void(std::vector<core::WebsiteDataRow>)> done) {
  WithAllProfiles([done = std::move(done)] {
    engine::ListStoredSites([done](const std::vector<engine::StoredSite>& sites) {
      std::vector<core::WebsiteDataRow> rows;
      rows.reserve(sites.size());
      for (const engine::StoredSite& s : sites) {
        rows.push_back({s.site, s.summary});
      }
      done(std::move(rows));
    });
  });
}

namespace {

class RemoveWebsiteJob : public std::enable_shared_from_this<RemoveWebsiteJob> {
 public:
  RemoveWebsiteJob(std::vector<std::string> sites, std::function<void()> done)
      : sites_(std::move(sites)), done_(std::move(done)), history_urls_(HistoryUrls()) {}

  void Next() {
    if (index_ >= sites_.size()) {
      done_();
      return;
    }
    engine::ClearScope scope;
    scope.cookies = true;
    scope.site_storage = true;
    scope.site_key = sites_[index_++];
    scope.history_urls = history_urls_;
    auto self = shared_from_this();
    engine::ClearStoredData(scope, [self](const engine::ClearOutcome&) { self->Next(); });
  }

 private:
  std::vector<std::string> sites_;
  std::function<void()> done_;
  std::vector<std::string> history_urls_;
  size_t index_ = 0;
};

}  // namespace

void RemoveWebsiteData(const std::vector<std::string>& sites,
                       std::function<void()> done) {
  auto job = std::make_shared<RemoveWebsiteJob>(sites, std::move(done));
  WithAllProfiles([job] { job->Next(); });
}

}  // namespace birch::app
