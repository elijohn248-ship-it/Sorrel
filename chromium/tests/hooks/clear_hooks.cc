// Clear Browsing Data and Forget This Site (app/clear_data.h), engine/core
// side. BIRCH_TEST=clear needs BIRCH_PERSIST=1 (real on-disk storage) and
// BIRCH_HOSTMAP=siteb.example (a second site, since a.birch.test and
// b.birch.test are the same site). It checks, from inside the pages, that a
// cookie, localStorage and a cached script exist before and are gone after;
// that a bounded range is exact for cookies, leaves site storage alone and
// says so; that Forget This Site removes only that site (cookie, storage,
// archived tabs); and that archived tabs are cleared by time range.
#include <memory>

#include "app/clear_data.h"
#include "core/archive_history.h"
#include "core/clear_data.h"
#include "core/codec.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

const char kOtherHost[] = "siteb.example";

std::string SiteB(const std::string& path) {
  return std::string("http://") + kOtherHost + ":" + HttpPort() + path;
}

std::string ArchivePath() {
  return core::JoinPath(platform::ProfileDir(), "archive.json");
}

// What the page at the current origin holds, as "cookie/storage".
std::string Holds(const std::string& role, const std::string& nonce) {
  return "(document.cookie.indexOf('birch" + role + "_" + nonce +
         "=1')>=0?'cookie':'no-cookie')+'/'+(localStorage.getItem('birch" +
         role + "')==='" + nonce + "'?'storage':'no-storage')";
}

void SeedArchive() {
  const int64_t now = core::NowSeconds();
  std::vector<core::ArchivedTab> list;
  auto add = [&](const std::string& url, int64_t age_seconds) {
    core::ArchivedTab t;
    t.url = url;
    t.title = "t";
    t.space_id = "11111111-2222-3333-4444-555555555555";
    t.date = now - age_seconds;
    list.push_back(t);
  };
  add("http://a.birch.test/1", 30 * 60);          // 30 min
  add("http://www.siteb.example/2", 3 * 3600);    // 3 h
  add("http://a.birch.test/3", 2 * 86400);        // 2 days
  add("http://sub.siteb.example/4", 10 * 86400);  // 10 days
  add("http://a.birch.test/5", 40 * 86400);       // 40 days
  core::WriteFileAtomic(ArchivePath(), core::EncodeArchive(list));
}

std::string ArchiveLeft() {
  std::string text, error;
  std::vector<core::ArchivedTab> list;
  if (!core::ReadFileUtf8Path(ArchivePath(), &text)) return "missing";
  if (!core::DecodeArchive(text, &list, &error)) return "unreadable";
  std::string out;
  for (const auto& t : list) out += t.url.substr(t.url.size() - 1);
  // newest first as seeded: the digits kept
  return out.empty() ? "none" : out;
}

struct Cleared {
  bool done = false;
  app::ClearReport report;
};
Cleared g_clear;

void ClearStep(const std::string& name, app::ClearRequest request,
               int64_t now_offset_seconds = 0) {
  Do(name,
     [request, now_offset_seconds] {
       g_clear = Cleared();
       app::ClearBrowsingData(request,
                              [](const app::ClearReport& r) {
                                g_clear.report = r;
                                g_clear.done = true;
                              },
                              core::NowSeconds() + now_offset_seconds);
     },
     [] { return g_clear.done; }, 30000);
}

void ForgetStep(const std::string& name, const std::string& address) {
  Do(name,
     [address] {
       g_clear = Cleared();
       if (!app::ForgetSite(address, [](const app::ClearReport& r) {
             g_clear.report = r;
             g_clear.done = true;
           })) {
         g_clear.done = true;
       }
     },
     [] { return g_clear.done; }, 30000);
}

void Visit(const std::string& name, const std::string& url) {
  LoadStep(name, M, url, [url](const std::string& u) { return u == url; });
  Sleep(600);  // the page's script has run
}

std::string CacheProbe(const std::string& nonce) {
  const std::string path = "/cacheable.js?role=a&nonce=" + nonce;
  return "fetch('" + path + "').then(function(r){return r.text()}).then(function(){"
         "var e=performance.getEntriesByName(location.origin+'" + path +
         "');return e.length?(e[e.length-1].transferSize>0?'network':'cache'):'none'})";
}

}  // namespace

BIRCH_TEST_SCENARIO(clear) {
  const std::string a_store = Site("a") + "/storage?role=a&nonce=n1";
  const std::string a_page = Site("a") + "/page1.html";
  const std::string b_store = SiteB("/storage?role=b&nonce=n2");
  const std::string b_page = SiteB("/page1.html");
  app::ClearRequest data_only;
  data_only.site_data = true;

  // ---- both sites hold a cookie and localStorage ----
  Visit("site a storage page", a_store);
  Visit("site b storage page", b_store);
  Visit("site a page", a_page);
  EvalStep("a holds", M, "a0", Holds("a", "n1"));
  Visit("site b page", b_page);
  EvalStep("b holds", M, "b0", Holds("b", "n2"));
  Then("before clearing", [] {
    Expect("clear", "site a has its cookie and storage before", "cookie/storage", Value("a0"));
    Expect("clear", "site b has its cookie and storage before", "cookie/storage", Value("b0"));
  });

  // ---- cache: cached after the first fetch, gone after clearing it ----
  Visit("site a (cache)", a_page);
  EvalStep("first fetch", M, "c1", CacheProbe("c1"));
  EvalStep("second fetch", M, "c2", CacheProbe("c1"));
  app::ClearRequest cache_only;
  cache_only.cache = true;
  ClearStep("clear cache only", cache_only);
  EvalStep("third fetch", M, "c3", CacheProbe("c1"));
  Visit("site a after cache clear", a_page);
  EvalStep("a still holds", M, "a1", Holds("a", "n1"));
  Then("cache", [] {
    Expect("clear", "first fetch used the network", "network", Value("c1"));
    Expect("clear", "second fetch came from the cache", "cache", Value("c2"));
    Expect("clear", "cache cleared", "yes", YesNo(g_clear.report.engine.cache_cleared));
    Expect("clear", "fetch after clearing used the network", "network", Value("c3"));
    Expect("clear", "clearing only the cache keeps cookies and storage",
           "cookie/storage", Value("a1"));
  });

  // ---- time ranges: cookies are exact, site storage is skipped and said so ----
  data_only.range = core::ClearRange::kHour;
  Visit("site b (range)", b_page);  // not the site being checked
  ClearStep("last hour, clock two hours ahead", data_only, 7200);
  Then("range ahead report", [] {
    Expect("clear", "no cookie is in a range that starts later", "0",
           std::to_string(g_clear.report.engine.cookies_deleted));
    Expect("clear", "site storage skipped for a bounded range", "yes",
           YesNo(g_clear.report.engine.storage_skipped_for_range));
  });
  Visit("site a (range)", a_page);
  EvalStep("a after future range", M, "a2", Holds("a", "n1"));
  Visit("site b (range 2)", b_page);
  ClearStep("last hour", data_only);
  Visit("site a after last hour", a_page);
  EvalStep("a after last hour", M, "a3", Holds("a", "n1"));
  Then("range", [] {
    Expect("clear", "cookies in the range are kept when it starts later",
           "cookie/storage", Value("a2"));
    Expect("clear", "last hour removes the recent cookies but not site storage",
           "no-cookie/storage", Value("a3"));
    Expect("clear", "storage skipped again", "yes",
           YesNo(g_clear.report.engine.storage_skipped_for_range));
  });

  // ---- Forget This Site: only that site ----
  Visit("site a storage page again", a_store);
  Visit("site b storage page again", b_store);
  Visit("site a (forget)", a_page);  // site b's page isn't loaded
  Then("seed archive", [] { SeedArchive(); });
  ForgetStep("forget site b", "https://www.siteb.example/anything");
  Then("forget report", [] {
    Expect("clear", "forgot site b's archived tabs", "2",
           std::to_string(g_clear.report.archived_removed));
    Expect("clear", "site b's storage origin cleared", "yes",
           YesNo(g_clear.report.engine.storage_origins_cleared >= 1));
    Expect("clear", "cache cleared", "yes", YesNo(g_clear.report.engine.cache_cleared));
    Expect("clear", "site a's archive entries stay", "135", ArchiveLeft());
  });
  EvalStep("a after forgetting b", M, "a4", Holds("a", "n1"));
  Visit("site b after forgetting", b_page);
  EvalStep("b after forgetting", M, "b4", Holds("b", "n2"));
  Then("forget result", [] {
    Expect("clear", "forgetting site b keeps site a's cookie and storage",
           "cookie/storage", Value("a4"));
    Expect("clear", "site b's cookie and storage are gone", "no-cookie/no-storage",
           Value("b4"));
  });

  // ---- archived tabs by range (history only) ----
  app::ClearRequest history;
  history.history = true;
  struct Case { core::ClearRange range; const char* name; const char* left; size_t removed; };
  static const Case kCases[] = {
      {core::ClearRange::kHour, "last hour", "2345", 1},
      {core::ClearRange::kDay, "24 hours", "345", 1},
      {core::ClearRange::kWeek, "7 days", "45", 1},
      {core::ClearRange::kFourWeeks, "4 weeks", "5", 1},
      {core::ClearRange::kAll, "all time", "none", 1}};
  Then("seed archive again", [] { SeedArchive(); });
  for (const Case& c : kCases) {
    app::ClearRequest r = history;
    r.range = c.range;
    ClearStep(std::string("archive: ") + c.name, r);
    Then(std::string("archive result: ") + c.name, [c] {
      Expect("clear", std::string("archived tabs removed, ") + c.name,
             std::to_string(c.removed), std::to_string(g_clear.report.archived_removed));
      Expect("clear", std::string("archived tabs left, ") + c.name, c.left, ArchiveLeft());
    });
  }

  // ---- all time: everything in site data goes ----
  Visit("site a storage page last", a_store);
  Visit("site b storage page last", b_store);
  app::ClearRequest everything;
  everything.history = everything.site_data = everything.cache = true;
  ClearStep("clear everything", everything);
  Visit("site a at the end", a_page);
  EvalStep("a at the end", M, "a5", Holds("a", "n1"));
  Visit("site b at the end", b_page);
  EvalStep("b at the end", M, "b5", Holds("b", "n2"));
  Then("all time", [] {
    Expect("clear", "all time removed every cookie and storage of site a",
           "no-cookie/no-storage", Value("a5"));
    Expect("clear", "all time removed every cookie and storage of site b",
           "no-cookie/no-storage", Value("b5"));
    Expect("clear", "nothing was skipped for a range", "no",
           YesNo(g_clear.report.engine.storage_skipped_for_range));
    Expect("clear", "no origin was out of reach", "0",
           std::to_string(g_clear.report.engine.storage_unreachable));
  });
}

}  // namespace birch::tests
