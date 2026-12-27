// BIRCH_TEST=library (needs BIRCH_PERSIST=1 and BIRCH_DOWNLOADS): history,
// the downloads list and the Library (prompt 8, part 1).
//
//  * page visits are recorded on load finish (visits, title), saved to
//    history.json after 3 s; an error page records nothing;
//  * the Library's History section (opened through the command) lists them
//    grouped Today / Previous 7 Days / Earlier, searches, deletes one entry
//    through its × button, and "Forget This Site" (right-click, click twice)
//    clears that site's history through app::ForgetSite;
//  * a download appears in the list with the right state, in progress with a
//    known size (ring, strip and the Library row), then finished and saved
//    to downloads.json; Open / Show in folder go only to the recorded file
//    (test runs launch nothing: the app records "would open"); a program is
//    shown in its folder, never opened; ids the window didn't send are
//    refused; × removes a finished entry (file stays) and cancels a running
//    one;
//  * a private window records no history and no downloads.json entry, lists
//    its own download only to itself, and the list drops it when the window
//    closes;
//  * Clear Browsing Data by each range removes exactly the right history
//    entries (and the downloads list), and the files follow.
// The harness (run_tests.py ▸ test_library) then reads history.json and
// downloads.json from outside after Aureo quits.
#include <memory>

#include "app/clear_data.h"
#include "app/library_data.h"
#include "app/shell.h"
#include "core/archive_history.h"
#include "core/codec.h"
#include "core/downloads.h"
#include "core/history.h"
#include "core/ui_channel.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }
using WindowRef = std::shared_ptr<CefRefPtr<ui::MainWindow>>;

std::string Url(const std::string& path) { return Site("lib") + path; }

std::string ProfileFile(const std::string& name) {
  return core::JoinPath(platform::ProfileDir(), name);
}

std::string ReadProfile(const std::string& name) {
  std::string text;
  return core::ReadFileUtf8Path(ProfileFile(name), &text) ? text : std::string("<missing>");
}

bool Has(const std::string& hay, const std::string& needle) {
  return hay.find(needle) != std::string::npos;
}

// history.json as saved: "visits/title" of |url|, "absent" or "unreadable".
std::string SavedHistory(const std::string& url) {
  std::string text, error;
  std::vector<core::HistoryEntry> list;
  if (!core::ReadFileUtf8Path(ProfileFile("history.json"), &text)) return "no-file";
  if (!core::DecodeHistory(text, &list, &error)) return "unreadable";
  for (const auto& e : list) {
    if (e.url == url) return std::to_string(e.visits) + "/" + e.title;
  }
  return "absent";
}

size_t SavedHistoryCount() {
  std::string text, error;
  std::vector<core::HistoryEntry> list;
  if (!core::ReadFileUtf8Path(ProfileFile("history.json"), &text) ||
      !core::DecodeHistory(text, &list, &error)) return 9999;
  return list.size();
}

// downloads.json as saved: the file names, "|"-joined, or "no-file"/"unreadable".
std::string SavedDownloads() {
  std::string text, error;
  std::vector<core::SavedDownload> list;
  if (!core::ReadFileUtf8Path(ProfileFile("downloads.json"), &text)) return "no-file";
  if (!core::DecodeDownloads(text, &list, &error)) return "unreadable";
  std::string out;
  for (const auto& s : list) out += (out.empty() ? "" : "|") + core::FileNameOf(s.path);
  return out.empty() ? "none" : out;
}

const core::DownloadRecord* FindDownload(const std::string& name, bool is_private,
                                         core::DownloadRecord* storage) {
  for (const auto& r : app::library::Downloads().Visible(is_private)) {
    if (r.name == name) {
      *storage = r;
      return storage;
    }
  }
  return nullptr;
}

bool DownloadIs(const std::string& name, bool is_private, core::DownloadRecord::State state) {
  core::DownloadRecord r;
  return FindDownload(name, is_private, &r) && r.state == state;
}

bool HasDownload(const std::string& name, bool is_private) {
  core::DownloadRecord r;
  return FindDownload(name, is_private, &r) != nullptr;
}

void Seed(const std::string& url, int64_t age_seconds) {
  app::library::SetClockForTest(core::NowSeconds() - age_seconds);
  app::library::RecordVisit(url, "Seed " + url);
  app::library::SetClockForTest(0);
}

bool InHistory(const std::string& url) { return app::library::History().Find(url) != nullptr; }

// A fixed page-side poll: runs |result| once |cond| holds (up to |tries| x 100 ms).
std::string Poll(const std::string& cond, const std::string& result, int tries = 80) {
  return "new Promise(function(done){var n=0;(function go(){var ok=false;try{ok=!!(" + cond +
         ")}catch(e){}if(!ok&&n++<" + std::to_string(tries) + "){setTimeout(go,100);return}"
         "try{done(String(" + result + "))}catch(e){done('error')}})()})";
}

// Clicks |selector| inside the Library row (|rows| = the list's CSS id) whose
// title text is |name| (a test constant).
std::string RowClick(const std::string& rows, const std::string& name, const std::string& selector) {
  return Poll("[].some.call(document.querySelectorAll('#" + rows + " .lib-row'),function(r){return "
              "r.querySelector('.lib-title').textContent===" + core::ui_channel::JsonQuote(name) + "&&"
              "r.querySelector(" + core::ui_channel::JsonQuote(selector) + ")})",
              "(function(){var r=[].find.call(document.querySelectorAll('#" + rows + " .lib-row'),function(r){"
              "return r.querySelector('.lib-title').textContent===" + core::ui_channel::JsonQuote(name) + "});"
              "var b=r&&r.querySelector(" + core::ui_channel::JsonQuote(selector) + ");"
              "if(!b)return 'missing';b.click();return 'clicked'})()");
}

struct Cleared {
  bool done = false;
  app::ClearReport report;
};
Cleared g_clear;

void ClearStep(const std::string& name, core::ClearRange range) {
  Do(name,
     [range] {
       g_clear = Cleared();
       app::ClearRequest request;
       request.range = range;
       request.history = true;
       app::ClearBrowsingData(request, [](const app::ClearReport& r) {
         g_clear.report = r;
         g_clear.done = true;
       });
     },
     [] { return g_clear.done; }, 30000);
}

std::string Present(const std::vector<std::string>& urls) {
  std::string out;
  for (const auto& u : urls) out += InHistory(u) ? "1" : "0";
  return out;
}

}  // namespace

BIRCH_TEST_SCENARIO(library) {
  WindowRef priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto privw = [priv] { return priv->get(); };  // for SidebarEvalStep
  const std::string page1 = Url("/page1.html"), page2 = Url("/page2.html");
  const std::string beta1 = "http://www.beta.example/one", beta2 = "http://sub.beta.example/two";
  const std::string alpha = "http://alpha.example/a", gamma = "http://gamma.example/g";

  // ---- visits recorded, saved after 3 s ------------------------------------------------
  Then("start empty", [] {
    Expect("library", "a fresh profile starts with no history", "0",
           std::to_string(app::library::History().Count()));
  });
  LoadStep("visit page 1", M, page1, [page1](const std::string& u) { return u == page1; });
  Sleep(500);
  LoadStep("visit page 2", M, page2, [page2](const std::string& u) { return u == page2; });
  Sleep(500);
  LoadStep("visit page 1 again", M, page1, [page1](const std::string& u) { return u == page1; });
  Sleep(500);
  Then("visits recorded", [page1, page2] {
    const auto* p1 = app::library::History().Find(page1);
    const auto* p2 = app::library::History().Find(page2);
    Expect("library", "page 1 visited twice", "2", p1 ? std::to_string(p1->visits) : "missing");
    Expect("library", "page 1 keeps the page's title", "Aureo fixture page 1", p1 ? p1->title : "missing");
    Expect("library", "page 2 visited once", "1", p2 ? std::to_string(p2->visits) : "missing");
    Expect("library", "exactly the two web pages are in history", "2",
           std::to_string(app::library::History().Count()));
    Expect("library", "last visit is recent", "yes",
           YesNo(p1 && core::NowSeconds() - p1->last < 120));
  });
  LoadStep("an error page", M, "http://127.0.0.1:1/refused",
           [](const std::string& u) { return StartsWith(u, "aureo://error"); });
  Sleep(500);
  Then("error page not recorded", [] {
    Expect("library", "a failed load leaves no history entry", "2",
           std::to_string(app::library::History().Count()));
  });
  Sleep(3600);
  Then("saved after three seconds", [page1, page2] {
    Expect("library", "history.json holds page 1 with its visits and title",
           "2/Aureo fixture page 1", SavedHistory(page1));
    Expect("library", "history.json holds page 2", "1/Aureo fixture page 2", SavedHistory(page2));
    Expect("library", "history.json has exactly the two pages", "2", std::to_string(SavedHistoryCount()));
  });

  // ---- the Library's History section --------------------------------------------------------
  Then("seed older history", [=] {
    Seed(alpha, 3 * 86400);
    Seed(gamma, 10 * 86400);
    Seed(beta1, 2 * 3600);
    Seed(beta2, 3 * 86400);
    Expect("library", "seeded history", "6", std::to_string(app::library::History().Count()));
    Expect("library", "the History command opens", "yes", YesNo(M()->RunCommand("history.show")));
  });
  SidebarEvalStep("History section shows grouped rows", M, "history-open",
                  Poll("document.querySelectorAll('#history-rows .lib-row').length>=6",
                       "document.getElementById('archive').open+':'+"
                       "(document.getElementById('lib-history').hidden?'hidden':'shown')+':'+"
                       "document.querySelectorAll('#history-rows .lib-row').length+':'+"
                       "[].map.call(document.querySelectorAll('#history-rows .lib-group'),"
                       "function(e){return e.textContent}).join(',')"));
  Then("check the History section", [] {
    const std::string v = Value("history-open");
    Expect("library", "History is open, shown, with 6 rows", "true:shown:6", v.substr(0, v.find_last_of(':')));
    const std::string groups = v.substr(v.find_last_of(':') + 1);
    Expect("library", "grouped like the Mac: Today first", "Today", groups.substr(0, groups.find(',')));
    Expect("library", "has Previous 7 Days", "yes", YesNo(Has(groups, "Previous 7 Days")));
    Expect("library", "has Earlier", "yes", YesNo(Has(groups, "Earlier")));
  });
  SidebarEvalStep("search history", M, "search-page2",
                  "new Promise(function(done){var i=document.getElementById('history-search');"
                  "i.value='PAGE2.HTML';i.dispatchEvent(new Event('input',{bubbles:true}));var n=0;"
                  "(function go(){var r=document.querySelectorAll('#history-rows .lib-row');"
                  "if(r.length!==1&&n++<50){setTimeout(go,100);return}"
                  "done(r.length+':'+(r[0]?r[0].querySelector('.lib-title').textContent:''))})()})");
  Then("check the search", [] {
    Expect("library", "search matches every word in title or address", "1:Aureo fixture page 2",
           Value("search-page2"));
  });
  SidebarEvalStep("search with no match", M, "search-none",
                  "new Promise(function(done){var i=document.getElementById('history-search');"
                  "i.value='nothing-here';i.dispatchEvent(new Event('input',{bubbles:true}));var n=0;"
                  "(function go(){var r=document.querySelectorAll('#history-rows .lib-row');"
                  "if(r.length!==0&&n++<50){setTimeout(go,100);return}"
                  "var e=document.querySelector('#history-rows .lib-empty');done(r.length+':'+(e?e.textContent:''))})()})");
  Then("check the empty search", [] {
    Expect("library", "no match says so", "0:No matches", Value("search-none"));
  });
  SidebarEvalStep("search again for page 2", M, "search-again",
                  "new Promise(function(done){var i=document.getElementById('history-search');"
                  "i.value='page2.html';i.dispatchEvent(new Event('input',{bubbles:true}));var n=0;"
                  "(function go(){var r=document.querySelectorAll('#history-rows .lib-row');"
                  "if(r.length!==1&&n++<50){setTimeout(go,100);return}done(r.length)})()})");
  SidebarClickStep("delete page 2 with its ×", M, "delete-click", "#history-rows .lib-row .lib-act:last-child");
  Do("page 2 is forgotten", [] {}, [page2] { return !InHistory(page2); }, 10000);
  Then("check the deletion", [page1, page2] {
    Expect("library", "the other pages stay", "yes", YesNo(InHistory(page1) && app::library::History().Count() == 5));
    Expect("library", "history.json follows at once", "absent", SavedHistory(page2));
    Expect("library", "history.json keeps page 1", "2/Aureo fixture page 1", SavedHistory(page1));
    // A row id the window never sent is refused and nothing changes.
    auto bad = core::ui_channel::Parse("history.remove", "{\"id\":\"0F8FAD5B-D9CB-469F-A165-70867728950E\"}");
    if (bad.message) M()->LibraryAction(*bad.message);
    Expect("library", "a history id the window didn't send is refused", "5",
           std::to_string(app::library::History().Count()));
    auto forget = core::ui_channel::Parse("history.forget", "{\"id\":\"0F8FAD5B-D9CB-469F-A165-70867728950E\"}");
    if (forget.message) M()->LibraryAction(*forget.message);
    Expect("library", "a forget id the window didn't send is refused", "5",
           std::to_string(app::library::History().Count()));
    Expect("library", "History command again", "yes", YesNo(M()->RunCommand("history.show")));
  });
  SidebarEvalStep("History rows after reopening", M, "history-again",
                  Poll("document.querySelectorAll('#history-rows .lib-row').length===5 && "
                       "document.getElementById('history-search').value===''",
                       "document.querySelectorAll('#history-rows .lib-row').length"));
  SidebarEvalStep("Forget This Site (right-click, click twice)", M, "forget-click",
                  "new Promise(function(done){var row=[].find.call(document.querySelectorAll("
                  "'#history-rows .lib-row'),function(r){return r.querySelector('.lib-sub').textContent"
                  ".indexOf('www.beta.example')>=0});if(!row){done('no-row');return}"
                  "row.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true}));"
                  "var f=row.parentElement.querySelector('.lib-forget');if(!f||f.hidden){done('no-menu');return}"
                  "f.click();var armed=f.classList.contains('armed')&&f.textContent.indexOf('beta.example')>=0;"
                  "f.click();done(armed?'sent':'not-armed')})");
  SidebarEvalStep("Forget result line", M, "forget-message",
                  Poll("document.getElementById('history-message').textContent.indexOf('Forgot beta.example')>=0",
                       "document.getElementById('history-message').textContent.indexOf('Forgot beta.example')>=0", 200),
                  25000);
  Then("check Forget This Site", [=] {
    Expect("library", "the menu armed on the first click and sent on the second", "sent", Value("forget-click"));
    Expect("library", "the Library shows the result", "true", Value("forget-message"));
    Expect("library", "the site's pages are gone, others stay", "00111", Present({beta1, beta2, alpha, gamma, page1}));
    Expect("library", "history.json follows", "absent", SavedHistory(beta1));
    Expect("library", "history.json keeps other sites", "yes", YesNo(SavedHistory(alpha) != "absent"));
  });
  SidebarClickStep("close the Library", M, "close-library-1", "#close-archive");

  // ---- downloads: a finished one -----------------------------------------------------------
  Do("download a pdf", [] { SelectedPage(M())->Load(Url("/download/library-test.pdf")); },
     [] { return DownloadIs("library-test.pdf", false, core::DownloadRecord::State::kDone); }, 25000);
  Then("check the finished download", [] {
    core::DownloadRecord r;
    FindDownload("library-test.pdf", false, &r);
    Expect("library", "the list has the download, 1,280 bytes, finished", "1280:done",
           std::to_string(r.received) + ":" + (r.state == core::DownloadRecord::State::kDone ? "done" : "other"));
    Expect("library", "its file is in the Downloads folder", "yes",
           YesNo(core::IsDirectlyIn(r.path, platform::DownloadsDir()) && core::FileExists(r.path)));
    Expect("library", "downloads.json lists it", "library-test.pdf", SavedDownloads());
    Expect("library", "the Downloads command opens", "yes", YesNo(M()->RunCommand("library.downloads")));
  });
  SidebarEvalStep("Downloads section shows the row", M, "dl-open",
                  Poll("document.querySelectorAll('#downloads-rows .lib-row[data-state=\"done\"]').length===1",
                       "document.getElementById('archive').open+':'+"
                       "(document.getElementById('lib-downloads').hidden?'hidden':'shown')+':'+"
                       "document.querySelector('#downloads-rows .lib-title').textContent+':'+"
                       "document.querySelector('#downloads-rows .lib-group').textContent"));
  Then("check the Downloads section", [] {
    Expect("library", "Downloads shows the file, grouped Today", "true:shown:library-test.pdf:Today",
           Value("dl-open"));
  });
  SidebarEvalStep("click Open", M, "dl-open-click", RowClick("downloads-rows", "library-test.pdf", ".lib-main"));
  Do("Open reached the recorded file", [] {},
     [] { return app::library::LastActionForTest() == "open:library-test.pdf"; }, 8000);
  SidebarEvalStep("click Show in folder", M, "dl-show-click",
                  RowClick("downloads-rows", "library-test.pdf", ".lib-act[title^=\"Show \"]"));
  Do("Show reached the recorded file", [] {},
     [] { return app::library::LastActionForTest() == "show:library-test.pdf"; }, 8000);
  Then("an unknown download id is refused", [] {
    auto before = app::library::LastActionForTest();
    for (const char* name : {"download.open", "download.show", "download.remove"}) {
      auto r = core::ui_channel::Parse(name, "{\"id\":\"0F8FAD5B-D9CB-469F-A165-70867728950E\"}");
      if (r.message) M()->LibraryAction(*r.message);
    }
    Expect("library", "ids the window didn't send do nothing", before, app::library::LastActionForTest());
    Expect("library", "and nothing was removed", "yes", YesNo(HasDownload("library-test.pdf", false)));
  });
  Do("download a program", [] { SelectedPage(M())->Load(Url("/download/library-run.sh")); },
     [] { return DownloadIs("library-run.sh", false, core::DownloadRecord::State::kDone); }, 25000);
  SidebarEvalStep("click Open on the program", M, "dl-risky-click",
                  RowClick("downloads-rows", "library-run.sh", ".lib-main"));
  Do("the program was only shown in its folder", [] {},
     [] { return app::library::LastActionForTest() == "show:library-run.sh"; }, 8000);
  SidebarEvalStep("the program's note", M, "dl-risky-note",
                  Poll("document.getElementById('downloads-message').textContent.length>0",
                       "document.getElementById('downloads-message').textContent"));
  Then("check the program note", [] {
    Expect("library", "the Library says programs are not opened", "yes",
           YesNo(Has(Value("dl-risky-note"), "aren't opened")));
  });
  SidebarEvalStep("remove the program from the list", M, "dl-remove-click",
                  RowClick("downloads-rows", "library-run.sh", ".lib-act[title^=\"Remove from list\"]"));
  Do("the program left the list", [] {}, [] { return !HasDownload("library-run.sh", false); }, 8000);
  Then("check the removal", [] {
    Expect("library", "the file stays in Downloads", "yes",
           YesNo(core::FileExists(core::JoinPath(platform::DownloadsDir(), "library-run.sh"))));
    Expect("library", "downloads.json no longer lists it", "library-test.pdf", SavedDownloads());
  });

  // ---- downloads: in progress ------------------------------------------------------------------
  Do("start a slow download", [] { SelectedPage(M())->Load(Url("/slowdownload/library-slow.pdf")); },
     [] {
       core::DownloadRecord r;
       return FindDownload("library-slow.pdf", false, &r) &&
              r.state == core::DownloadRecord::State::kRunning && r.received > 0 && r.total == 200000;
     }, 20000);
  Then("running download is not saved", [] {
    Expect("library", "a running download is not in downloads.json", "library-test.pdf", SavedDownloads());
  });
  SidebarEvalStep("ring, strip and row show progress", M, "dl-progress",
                  Poll("(function(){var b=document.getElementById('library-button');"
                       "return b.dataset.running==='1'&&/^[0-9]+$/.test(b.dataset.fraction||'')&&"
                       "!document.getElementById('downloads-strip').hidden&&"
                       "document.querySelectorAll('#downloads-strip .strip-row').length===1&&"
                       "document.querySelector('#downloads-rows .lib-row[data-state=\"running\"] .bar')})()",
                       "'ring+strip+row'"), 20000);
  Then("check the progress", [] {
    Expect("library", "ring, strip and Library row show the running download", "ring+strip+row",
           Value("dl-progress"));
    platform::Log("library: downloads screenshot");
  });
  // The strip may only hide once its last row has left.
  SidebarEvalStep("watch the strip's exit", M, "strip-watch",
                  "(()=>{const s=document.getElementById('downloads-strip');window.__stripBad=false;window.__stripGone=false;"
                  "new MutationObserver(()=>{if(s.hidden){window.__stripGone=true;if(s.querySelector('.strip-row'))window.__stripBad=true}})"
                  ".observe(s,{attributes:true,attributeFilter:['hidden']});return 'on'})()");
  Do("the slow download finishes", [] {},
     [] { return DownloadIs("library-slow.pdf", false, core::DownloadRecord::State::kDone); }, 25000);
  SidebarEvalStep("ring and strip settle", M, "dl-settled",
                  Poll("document.getElementById('library-button').dataset.running==='0'&&"
                       "document.getElementById('downloads-strip').hidden&&"
                       "document.querySelector('#downloads-rows .lib-row[data-state=\"done\"] .lib-title')",
                       "'settled'"), 20000);
  SidebarEvalStep("the strip's exit", M, "strip-exit", "window.__stripGone+'|'+window.__stripBad");
  Then("check the finished slow download", [] {
    Expect("library", "the strip went only after its last row had left", "true|false", Value("strip-exit"));
    core::DownloadRecord r;
    FindDownload("library-slow.pdf", false, &r);
    Expect("library", "the slow download finished with all its bytes", "200000", std::to_string(r.received));
    Expect("library", "the ring and strip went quiet", "settled", Value("dl-settled"));
    Expect("library", "downloads.json lists both, newest first", "library-slow.pdf|library-test.pdf",
           SavedDownloads());
  });
  Do("start another slow download", [] { SelectedPage(M())->Load(Url("/slowdownload/library-cancel.pdf")); },
     [] { return DownloadIs("library-cancel.pdf", false, core::DownloadRecord::State::kRunning); }, 20000);
  SidebarEvalStep("cancel it with ×", M, "dl-cancel-click",
                  RowClick("downloads-rows", "library-cancel.pdf", ".lib-act[title^=\"Cancel and remove\"]"));
  Do("it left the list", [] {}, [] { return !HasDownload("library-cancel.pdf", false); }, 8000);
  Sleep(2500);
  Then("a cancelled download does not come back", [] {
    Expect("library", "no record of the cancelled download", "no", YesNo(HasDownload("library-cancel.pdf", false)));
    bool leftover = false;
    for (const auto& f : core::ListDirectory(platform::DownloadsDir())) {
      if (Has(f, "library-cancel")) leftover = true;
    }
    Expect("library", "no cancelled file is left in Downloads", "no", YesNo(leftover));
    Expect("library", "downloads.json is unchanged", "library-slow.pdf|library-test.pdf", SavedDownloads());
  });
  SidebarClickStep("close the Library again", M, "close-library-2", "#close-archive");

  // ---- private window: nothing recorded ---------------------------------------------------------
  const std::string private_page = Site("privvisit") + "/page1.html";
  Do("open a private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("private visit", [priv, private_page] { (*priv)->NewTab(private_page, true); },
     [priv, private_page] {
       engine::Page* p = SelectedPage(priv->get());
       return Settled(p) && p->committed_url() == private_page;
     }, 20000);
  Sleep(600);
  Do("private download", [priv] { (*priv)->NewTab(Site("privdl") + "/download/library-private.pdf", true); },
     [] { return DownloadIs("library-private.pdf", true, core::DownloadRecord::State::kDone); }, 25000);
  Then("private window leaves nothing in the lists", [private_page, priv] {
    Expect("library", "a private visit is not in history", "no", YesNo(InHistory(private_page)));
    Expect("library", "the private download is not in the normal list", "no",
           YesNo(HasDownload("library-private.pdf", false)));
    Expect("library", "the private download is in the private list", "yes",
           YesNo(HasDownload("library-private.pdf", true)));
    Expect("library", "the private window has no History section", "no", YesNo((*priv)->RunCommand("history.show")));
    Expect("library", "the private window's Downloads command opens", "yes",
           YesNo((*priv)->RunCommand("library.downloads")));
  });
  SidebarEvalStep("private Library shows only the private download", privw, "priv-dl",
                  Poll("document.querySelectorAll('#downloads-rows .lib-row').length===1",
                       "document.querySelector('#downloads-rows .lib-title').textContent+':'+"
                       "document.getElementById('show-history').hidden+':'+"
                       "document.getElementById('lib-tab-history').hidden+':'+"
                       "document.getElementById('lib-tab-archive').hidden"));
  Then("check the private Library", [] {
    Expect("library", "private Library lists its own download; History and Archive are hidden",
           "library-private.pdf:true:true:true", Value("priv-dl"));
  });
  Sleep(3700);  // longer than the 3 s history save
  Then("nothing private on disk", [] {
    const std::string h = ReadProfile("history.json"), d = ReadProfile("downloads.json");
    Expect("library", "history.json names no private page", "no",
           YesNo(Has(h, "privvisit") || Has(h, "privdl")));
    Expect("library", "downloads.json names no private download", "no",
           YesNo(Has(d, "library-private") || Has(d, "privdl")));
    Expect("library", "downloads.json is unchanged", "library-slow.pdf|library-test.pdf", SavedDownloads());
  });
  Do("close the private window", [priv] { (*priv)->Close(); },
     [priv] { return priv->get()->destroyed(); }, 15000);
  Do("private list is forgotten", [] {},
     [] { return app::library::Downloads().Visible(true).empty(); }, 5000);
  Then("check the forgotten private list", [] {
    Expect("library", "closing the private window drops its downloads", "0",
           std::to_string(app::library::Downloads().Visible(true).size()));
    Expect("library", "the person's file stays", "yes",
           YesNo(core::FileExists(core::JoinPath(platform::DownloadsDir(), "library-private.pdf"))));
  });

  // ---- Clear Browsing Data by range ------------------------------------------------------------------
  const std::vector<std::string> ranged = {
      "http://r30m.example/", "http://r3h.example/", "http://r2d.example/",
      "http://r10d.example/", "http://r40d.example/"};
  Then("seed history by age", [ranged] {
    Seed(ranged[0], 30 * 60);
    Seed(ranged[1], 3 * 3600);
    Seed(ranged[2], 2 * 86400);
    Seed(ranged[3], 10 * 86400);
    Seed(ranged[4], 40 * 86400);
    Expect("library", "all five seeded", "11111", Present(ranged));
  });
  ClearStep("clear the last hour", core::ClearRange::kHour);
  Then("check the last hour", [ranged] {
    Expect("library", "last hour removes only the 30-minute page", "01111", Present(ranged));
    Expect("library", "...and reports history entries removed", "yes", YesNo(g_clear.report.history_removed >= 1));
    Expect("library", "...and the recent downloads from the list", "yes", YesNo(g_clear.report.downloads_removed >= 2));
    Expect("library", "the downloads list is empty", "0", std::to_string(app::library::Downloads().Visible(false).size()));
    Expect("library", "downloads.json follows", "none", SavedDownloads());
    Expect("library", "history.json follows", "absent", SavedHistory(ranged[0]));
    Expect("library", "the clearing left the files themselves", "yes",
           YesNo(core::FileExists(core::JoinPath(platform::DownloadsDir(), "library-test.pdf"))));
  });
  ClearStep("clear the last 24 hours", core::ClearRange::kDay);
  Then("check 24 hours", [ranged] {
    Expect("library", "24 hours also removes the 3-hour page", "00111", Present(ranged));
  });
  ClearStep("clear the last 7 days", core::ClearRange::kWeek);
  Then("check 7 days", [ranged] {
    Expect("library", "7 days also removes the 2-day page", "00011", Present(ranged));
  });
  ClearStep("clear the last 4 weeks", core::ClearRange::kFourWeeks);
  Then("check 4 weeks", [ranged] {
    Expect("library", "4 weeks also removes the 10-day page, not the 40-day one", "00001", Present(ranged));
    Expect("library", "history.json keeps the 40-day page", "yes", YesNo(SavedHistory(ranged[4]) != "absent"));
  });
  const std::string archive_path = core::JoinPath(platform::ProfileDir(), "archive.json");
  Then("seed the archive and open it", [archive_path, page1] {
    core::WriteFileAtomic(archive_path, core::EncodeArchive({
        {page1, "Archived page", M()->session().current_space_id, core::NowSeconds()}}));
    M()->RunCommand("library.archive");
  });
  SidebarClickStep("open Clear Browsing Data from the Archive", M, "archive-clear", "#archive-clear-data");
  SidebarEvalStep("review the archive clear choices", M, "archive-choices",
                  "[document.getElementById('clear-card').hidden,"
                  "document.getElementById('clear-history').checked,"
                  "document.getElementById('clear-site-data').checked,"
                  "document.getElementById('clear-cache').checked,document.activeElement.id].join('|')");
  Then("verify that no records were removed before confirmation", [ranged] {
    // Only History starts ticked; the range is never preset to all time.
    Expect("library", "the archive ticks only the existing History choice",
           "false|true|false|false|clear-range", Value("archive-choices"));
    Expect("library", "opening the form keeps browsing history", "00001", Present(ranged));
  });
  // Closed and opened again before its exit is over: it stays.
  SidebarEvalStep("close the card and open it again at once", M, "archive-reopen",
                  "(async()=>{document.getElementById('clear-close').click();"
                  "await new Promise(d=>setTimeout(d,40));document.getElementById('archive-clear-data').click();"
                  "await new Promise(d=>setTimeout(d,500));const c=document.getElementById('clear-card');"
                  "return [c.hidden,getComputedStyle(c).opacity,document.activeElement.id].join('|')})()");
  Then("check it stayed", [] {
    Expect("library", "the clear card reopened during its exit stays, on the time range", "false|1|clear-range",
           Value("archive-reopen"));
  });
  SidebarEvalStep("choose all time on purpose", M, "archive-range",
                  "(()=>{const r=document.getElementById('clear-range');r.value='all';"
                  "r.dispatchEvent(new Event('change',{bubbles:true}));return r.value;})()");
  SidebarClickStep("confirm the existing clear-history operation", M, "archive-confirm", "#clear-run");
  Do("the clear finishes", [] {}, [] {
    return app::library::History().Count() == 0;
  }, 10000);
  Then("check all time", [ranged] {
    Expect("library", "all time removes everything", "00000", Present(ranged));
    Expect("library", "history is empty", "0", std::to_string(app::library::History().Count()));
    Expect("library", "history.json is empty", "0", std::to_string(SavedHistoryCount()));
  });
  Then("the archive was cleared as well", [archive_path] {
    std::string contents, error;
    std::vector<core::ArchivedTab> entries;
    Expect("library", "all-time History clearing also empties the archive", "yes",
           YesNo(core::ReadFileUtf8Path(archive_path, &contents) &&
                 core::DecodeArchive(contents, &entries, &error) && entries.empty()));
  });

  // ---- a last normal visit and download, for the harness to read from outside after quit --------
  LoadStep("final visit", M, page2, [page2](const std::string& u) { return u == page2; });
  Do("final download", [] { SelectedPage(M())->Load(Url("/download/library-final.pdf")); },
     [] { return DownloadIs("library-final.pdf", false, core::DownloadRecord::State::kDone); }, 25000);
  Sleep(3700);
  Then("final files", [page2] {
    Expect("library", "history.json holds the last visit", "1/Aureo fixture page 2", SavedHistory(page2));
    Expect("library", "downloads.json holds the last download", "library-final.pdf", SavedDownloads());
  });
}

}  // namespace birch::tests
