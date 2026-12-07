// Clearing cookies, site storage and the cache (engine/clear_data.h says what
// CEF can and cannot do). Everything runs on the UI thread, one storage
// context after the other.
#include "engine/clear_data.h"

#include <map>
#include <memory>
#include <set>
#include <vector>

#include "core/clear_data.h"
#include "engine/cef/internal.h"
#include "engine/engine.h"
#include "include/cef_cookie.h"
#include "include/cef_task.h"
#include "platform/platform.h"

namespace birch::engine {

namespace {

// Chromium times: microseconds since 1601-01-01.
constexpr int64_t kWindowsToUnixSeconds = 11644473600LL;

// One step finishes at most once, even if its timeout also fires.
std::function<void()> Once(std::function<void()> next) {
  auto fired = std::make_shared<bool>(false);
  return [fired, next] {
    if (*fired) return;
    *fired = true;
    next();
  };
}

class Job : public std::enable_shared_from_this<Job> {
 public:
  Job(const ClearScope& scope, std::function<void(const ClearOutcome&)> done)
      : scope_(scope), done_(std::move(done)),
        profiles_(Profile::AllStored()) {}

  void Start() {
    if (scope_.site_storage && scope_.since_seconds > 0 && scope_.site_key.empty()) {
      outcome_.storage_skipped_for_range = true;
    }
    Next();
  }

 private:

  void Next() {
    if (index_ >= profiles_.size()) {
      platform::Log("clear: cookies=" + std::to_string(outcome_.cookies_deleted) +
                    " storage=" + std::to_string(outcome_.storage_origins_cleared) +
                    " unreachable=" + std::to_string(outcome_.storage_unreachable) +
                    " cache=" + (outcome_.cache_cleared ? "yes" : "no"));
      done_(outcome_);
      return;
    }
    profile_ = profiles_[index_++];
    outcome_.contexts++;
    Cookies();
  }

  // ---- cookies -----------------------------------------------------------------
  class Visitor : public CefCookieVisitor {
   public:
    Visitor(const ClearScope& scope, std::function<void(int)> finished)
        : scope_(scope), finished_(std::move(finished)) {}
    ~Visitor() override {
      auto finished = finished_;
      int deleted = deleted_;
      PostUI([finished, deleted] { finished(deleted); });
    }
    bool Visit(const CefCookie& cookie, int, int, bool& delete_cookie) override {
      int64_t created = cookie.creation.val / 1000000 - kWindowsToUnixSeconds;
      std::string domain = CefString(&cookie.domain).ToString();
      if (!domain.empty() && domain[0] == '.') domain.erase(0, 1);
      bool in_range = scope_.since_seconds <= 0 || created >= scope_.since_seconds;
      bool on_site = scope_.site_key.empty() ||
                     core::SiteKeyOf(domain) == scope_.site_key;
      if (in_range && on_site) {
        delete_cookie = true;
        deleted_++;
      }
      return true;
    }

   private:
    ClearScope scope_;
    std::function<void(int)> finished_;
    int deleted_ = 0;
    IMPLEMENT_REFCOUNTING(Visitor);
  };

  class Completion : public CefCompletionCallback {
   public:
    explicit Completion(std::function<void()> done) : done_(std::move(done)) {}
    void OnComplete() override { done_(); }

   private:
    std::function<void()> done_;
    IMPLEMENT_REFCOUNTING(Completion);
  };

  void Cookies() {
    if (!scope_.cookies) return Storage();
    auto self = shared_from_this();
    CefRefPtr<CefCookieManager> manager = profile_->context()->GetCookieManager(nullptr);
    auto next = Once([self] { self->Storage(); });
    auto flushed = [self, next](int deleted) {
      self->outcome_.cookies_deleted += deleted;
      CefRefPtr<CefCookieManager> m = self->profile_->context()->GetCookieManager(nullptr);
      if (!m || !m->FlushStore(new Completion(next))) next();
    };
    if (!manager || !manager->VisitAllCookies(new Visitor(scope_, flushed))) {
      next();
      return;
    }
    PostUI(next, 10000);
  }

  // ---- site storage ----------------------------------------------------------------
  void Storage() {
    // A bounded range can't be honoured by origin-wide clearing.
    if (!scope_.site_storage || (scope_.since_seconds > 0 && scope_.site_key.empty())) {
      return CacheStep();
    }
    std::vector<std::string> origins;
    for (const std::string& origin : profile_->visited_origins()) {
      if (origin.rfind("http", 0) != 0) continue;
      if (scope_.site_key.empty() || core::SiteKeyOf(origin) == scope_.site_key) {
        origins.push_back(origin);
      }
    }
    Page* page = nullptr;
    for (Page* p : profile_->live_pages()) {
      if (p->HasBrowser() && !p->closed()) { page = p; break; }
    }
    if (origins.empty()) return CacheStep();
    if (!page) {
      outcome_.storage_unreachable += static_cast<int>(origins.size());
      return CacheStep();
    }
    auto self = shared_from_this();
    auto next = Once([self] { self->CacheStep(); });
    auto remaining = std::make_shared<int>(0);
    for (const std::string& origin : origins) {
      ++*remaining;
      bool sent = page->ClearOriginStorage(origin, [self, next, remaining](bool ok) {
        if (ok) self->outcome_.storage_origins_cleared++;
        else self->outcome_.storage_unreachable++;
        if (--*remaining == 0) next();
      });
      if (!sent) {
        --*remaining;
        outcome_.storage_unreachable++;
      }
    }
    if (*remaining == 0) return next();
    PostUI(next, 10000);
  }

  // ---- cache -------------------------------------------------------------------------
  void CacheStep() {
    if (!scope_.cache) return Next();
    auto self = shared_from_this();
    auto fired = std::make_shared<bool>(false);
    auto step = [self, fired](bool cleared) {
      if (*fired) return;
      *fired = true;
      if (cleared) self->outcome_.cache_cleared = true;
      self->Next();
    };
    profile_->context()->ClearHttpCache(new Completion([step] { step(true); }));
    PostUI([step] { step(false); }, 10000);
  }

  ClearScope scope_;
  std::function<void(const ClearOutcome&)> done_;
  std::vector<std::shared_ptr<Profile>> profiles_;
  std::shared_ptr<Profile> profile_;
  size_t index_ = 0;
  ClearOutcome outcome_;
};

class ListJob : public std::enable_shared_from_this<ListJob> {
 public:
  explicit ListJob(std::function<void(const std::vector<StoredSite>&)> done)
      : done_(std::move(done)), profiles_(Profile::AllStored()) {}

  void Start() { Next(); }

 private:
  class CookieLister : public CefCookieVisitor {
   public:
    explicit CookieLister(std::function<void(std::set<std::string>)> finished)
        : finished_(std::move(finished)) {}
    ~CookieLister() override {
      auto finished = finished_;
      std::set<std::string> sites = std::move(sites_);
      PostUI([finished, sites = std::move(sites)] { finished(sites); });
    }
    bool Visit(const CefCookie& cookie, int, int, bool&) override {
      std::string domain = CefString(&cookie.domain).ToString();
      if (!domain.empty() && domain[0] == '.') domain.erase(0, 1);
      const std::string key = core::SiteKeyOf(domain);
      if (!key.empty()) sites_.insert(key);
      return true;
    }

   private:
    std::function<void(std::set<std::string>)> finished_;
    std::set<std::string> sites_;
    IMPLEMENT_REFCOUNTING(CookieLister);
  };

  void Next() {
    if (index_ >= profiles_.size()) {
      std::vector<StoredSite> out;
      out.reserve(site_types_.size());
      for (const auto& [site, types] : site_types_) {
        StoredSite entry;
        entry.site = site;
        entry.summary = core::FormatSiteDataSummary(types);
        entry.has_cookies = types.count("cookies") > 0;
        out.push_back(std::move(entry));
      }
      done_(out);
      return;
    }
    profile_ = profiles_[index_++];
    Cookies();
  }

  void Cookies() {
    auto self = shared_from_this();
    CefRefPtr<CefCookieManager> manager = profile_->context()->GetCookieManager(nullptr);
    auto next = Once([self] { self->Storage(); });
    auto collected = [self, next](const std::set<std::string>& sites) {
      for (const std::string& site : sites) {
        self->site_types_[site].insert("cookies");
      }
      next();
    };
    if (!manager || !manager->VisitAllCookies(new CookieLister(collected))) {
      next();
      return;
    }
    PostUI(next, 10000);
  }

  void Storage() {
    std::vector<std::string> origins;
    for (const std::string& origin : profile_->visited_origins()) {
      if (origin.rfind("http", 0) == 0 && !core::SiteKeyOf(origin).empty()) {
        origins.push_back(origin);
      }
    }
    Page* page = nullptr;
    for (Page* p : profile_->live_pages()) {
      if (p->HasBrowser() && !p->closed()) { page = p; break; }
    }
    if (origins.empty() || !page) return Next();

    auto self = shared_from_this();
    auto next = Once([self] { self->Next(); });
    auto remaining = std::make_shared<int>(0);
    for (const std::string& origin : origins) {
      const std::string site = core::SiteKeyOf(origin);
      ++*remaining;
      bool sent = page->GetOriginStorageUsage(
          origin, [self, next, remaining, site](bool ok, const std::vector<std::string>& types) {
            if (ok) {
              for (const std::string& t : types) {
                self->site_types_[site].insert(t);
              }
            }
            if (--*remaining == 0) next();
          });
      if (!sent) --*remaining;
    }
    if (*remaining == 0) return next();
    PostUI(next, 10000);
  }

  std::function<void(const std::vector<StoredSite>&)> done_;
  std::vector<std::shared_ptr<Profile>> profiles_;
  std::shared_ptr<Profile> profile_;
  size_t index_ = 0;
  std::map<std::string, std::set<std::string>> site_types_;
};

}  // namespace

void ClearStoredData(const ClearScope& scope,
                     std::function<void(const ClearOutcome&)> done) {
  std::make_shared<Job>(scope, std::move(done))->Start();
}

void ListStoredSites(std::function<void(const std::vector<StoredSite>&)> done) {
  std::make_shared<ListJob>(std::move(done))->Start();
}

}  // namespace birch::engine
