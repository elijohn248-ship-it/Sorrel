#include "tests/spec/history_spec.h"

#include <cmath>
#include <cstdint>

#include "core/archive_history.h"
#include "core/clear_data.h"
#include "core/codec.h"
#include "core/downloads.h"
#include "core/history.h"

namespace birch::core::spec {

namespace {

constexpr int64_t kNow = 1800000000;  // a fixed "now" (2027-01-15)

int64_t Ago(double days) {
  return kNow - static_cast<int64_t>(std::llround(days * 86400));
}

Json Urls(const std::vector<HistoryEntry>& list) {
  Json a = Json::array();
  for (const HistoryEntry& e : list) a.push_back(e.url);
  return a;
}

std::vector<HistoryEntry> Seed(const Json& rows) {
  std::vector<HistoryEntry> out;
  for (const Json& r : rows) {
    HistoryEntry e;
    e.url = r["url"].get<std::string>();
    e.title = r["title"].get<std::string>();
    e.visits = r["visits"].get<int64_t>();
    e.last = Ago(r["days_ago"].get<double>());
    out.push_back(e);
  }
  return out;
}

void Add(std::vector<CaseOut>* out, const std::string& name, Json expected, Json got) {
  CaseOut c;
  c.name = name;
  c.expected = std::move(expected);
  c.got = std::move(got);
  out->push_back(std::move(c));
}

std::string YesNo(bool b) { return b ? "yes" : "no"; }

void Extras(std::vector<CaseOut>* out) {
  auto check = [&](const std::string& what, const Json& expected, const Json& got) {
    Add(out, "extra: " + what, expected, got);
  };

  // history.json: strict decoding, one entry per exact URL.
  std::vector<HistoryEntry> list;
  std::string error;
  check("history decodes", "yes",
        YesNo(DecodeHistory("[{\"url\":\"https://a.example/\",\"title\":\"A\",\"visits\":2,"
                            "\"last\":\"2027-01-15T08:00:00Z\"}]", &list, &error) &&
              list.size() == 1 && list[0].visits == 2));
  check("history with a missing key is refused", "no",
        YesNo(DecodeHistory("[{\"url\":\"https://a.example/\",\"title\":\"A\",\"visits\":2}]",
                            &list, &error)));
  check("history with a wrong type is refused", "no",
        YesNo(DecodeHistory("[{\"url\":\"u\",\"title\":\"A\",\"visits\":\"2\","
                            "\"last\":\"2027-01-15T08:00:00Z\"}]", &list, &error)));
  check("history that is not an array is refused", "no", YesNo(DecodeHistory("{}", &list, &error)));
  History h;
  h.Load({{"https://a.example/", "old", 1, 10}, {"https://a.example/", "new", 5, 20}});
  check("a later duplicate address wins", "1:new", std::to_string(h.Count()) + ":" + h.Find("https://a.example/")->title);

  // Recording: https/http only, case of the scheme ignored, exact addresses.
  History r;
  check("ftp is not recorded", "no", YesNo(r.Record("ftp://a.example/", "t", 5)));
  check("view-source is not recorded", "no", YesNo(r.Record("view-source:https://a.example/", "t", 5)));
  check("chrome-extension is not recorded", "no", YesNo(r.Record("chrome-extension://abc/p.html", "t", 5)));
  check("two addresses differing by a fragment are two pages", "2",
        std::to_string((r.Record("https://a.example/p", "t", 5), r.Record("https://a.example/p#x", "t", 6), r.Count())));
  r.Record("https://a.example/p", "", 9);
  check("a visit adds one and sets last", "2:9",
        std::to_string(r.Find("https://a.example/p")->visits) + ":" +
            std::to_string(r.Find("https://a.example/p")->last));

  // The 20,000 cap keeps the newest 15,000, dropping the oldest.
  History cap;
  std::vector<HistoryEntry> many;
  for (int i = 0; i < 20000; ++i) many.push_back({"https://c.example/" + std::to_string(i), "", 1, 1000 + i});
  cap.Merge(many);
  check("exactly 20,000 pages are all kept", "20000", std::to_string(cap.ForSave().size()));
  cap.Merge({{"https://c.example/new", "", 1, 99999}});
  check("20,001 pages keep 15,000", "15000", std::to_string(cap.ForSave().size()));
  check("the oldest went, the newest stayed", "no:yes",
        YesNo(cap.Find("https://c.example/0") != nullptr) + ":" + YesNo(cap.Find("https://c.example/new") != nullptr));

  // Removal by range and site for Clear Browsing Data / Forget This Site.
  History c;
  c.Load({{"https://www.a.example/1", "", 1, 100}, {"https://b.a.example/2", "", 1, 200},
          {"https://other.example/3", "", 1, 300}, {"https://bbc.co.uk/n", "", 1, 400},
          {"https://www.bbc.co.uk/s", "", 1, 500}});
  check("range and site together", "1", std::to_string(c.RemoveMatching(150, "a.example")));
  check("a whole site, any date", "2", std::to_string(c.RemoveMatching(0, "bbc.co.uk")));
  check("a range, any site", "1", std::to_string(c.RemoveMatching(250, "")));
  check("what is left", "1", std::to_string(c.Count()));
  const bool first = c.RemoveUrl("https://www.a.example/1");
  const bool second = c.RemoveUrl("https://www.a.example/1");
  check("remove one address", "yes:no", YesNo(first) + ":" + YesNo(second));

  // Library grouping (the Mac's Library.group): calendar days in the
  // person's time zone, then the last 7 x 24 hours.
  const int64_t noon = 1800000000 - (1800000000 % 86400) + 12 * 3600;  // 12:00 UTC
  check("today", "Today", LibraryGroup(noon - 3600, noon, 0));
  check("earlier today", "Today", LibraryGroup(noon - 12 * 3600, noon, 0));
  check("yesterday", "Yesterday", LibraryGroup(noon - 13 * 3600, noon, 0));
  check("two days ago", "Previous 7 Days", LibraryGroup(noon - 40 * 3600, noon, 0));
  check("six days ago", "Previous 7 Days", LibraryGroup(noon - 6 * 86400, noon, 0));
  check("eight days ago", "Earlier", LibraryGroup(noon - 8 * 86400, noon, 0));
  check("time zone moves the day line", "Yesterday", LibraryGroup(noon - 3600, noon, -12 * 3600));
  check("a future date is not Earlier", "Previous 7 Days", LibraryGroup(noon + 2 * 86400, noon, 0));

  // downloads.json: strict decoding and the list's rules.
  std::vector<SavedDownload> saved;
  check("downloads decode", "yes",
        YesNo(DecodeDownloads("[{\"path\":\"/d/a.pdf\",\"bytes\":10,\"finished\":\"2027-01-15T08:00:00Z\"}]",
                              &saved, &error) && saved.size() == 1 && saved[0].bytes == 10));
  check("downloads with a missing key are refused", "no",
        YesNo(DecodeDownloads("[{\"path\":\"/d/a.pdf\",\"bytes\":10}]", &saved, &error)));
  check("downloads with a string size are refused", "no",
        YesNo(DecodeDownloads("[{\"path\":\"/d/a.pdf\",\"bytes\":\"10\",\"finished\":\"2027-01-15T08:00:00Z\"}]",
                              &saved, &error)));
  check("downloads encode", "yes",
        YesNo(EncodeDownloads({{"/d/a.pdf", 10, 1800000000}}).find("\"/d/a.pdf\"") != std::string::npos));

  DownloadList d;
  const std::string a = d.Start(1, "/d/a.pdf", false, 100);
  const std::string p = d.Start(2, "/d/secret.pdf", true, 101);
  const std::string f = d.Start(3, "/d/f.pdf", false, 102);
  check("running ones are not saved", "0", std::to_string(d.ForSave().size()));
  d.Progress(1, false, 50, 200);
  check("progress fraction", "0.25", std::to_string(d.Find(a)->Fraction()).substr(0, 4));
  check("running count for a normal window", "2", std::to_string(d.RunningCount(false)));
  check("running count for a private window", "1", std::to_string(d.RunningCount(true)));
  d.Finish(1, "/d/a.pdf", true, 200, false, 110);
  d.Finish(2, "/d/secret.pdf", true, 300, true, 111);
  d.Finish(3, "/d/f.pdf", false, 5, false, 112);
  check("only finished normal downloads are saved", "1:/d/a.pdf", std::to_string(d.ForSave().size()) + ":" + d.ForSave()[0].path);
  check("private download is shown to a private window only", "1:2",
        std::to_string(d.Visible(true).size()) + ":" + std::to_string(d.Visible(false).size()));
  d.PurgePrivate();
  check("private downloads are forgotten", "0:no", std::to_string(d.Visible(true).size()) + ":" + YesNo(d.HasPrivate()));
  check("clear by date keeps a newer one", "0", std::to_string(d.ClearFinished(113)));
  check("clear by date removes older ones", "2", std::to_string(d.ClearFinished(105)));
  const std::string r1 = d.Start(7, "/d/r.bin", false, 200);
  d.Remove(r1);
  d.Finish(7, "/d/r.bin", false, 1, false, 201);
  check("a removed running download does not come back", "0", std::to_string(d.Visible(false).size()));
  d.Finish(8, "", false, 0, false, 202);
  check("a refused download leaves no row", "0", std::to_string(d.Visible(false).size()));
  DownloadList many_dl;
  for (int i = 0; i < 40; ++i) {
    many_dl.Start(static_cast<uint32_t>(i + 1), "/d/f" + std::to_string(i), false, i);
    many_dl.Finish(static_cast<uint32_t>(i + 1), "/d/f" + std::to_string(i), true, 1, false, i);
  }
  check("at most 30 are saved, newest first", "30:/d/f39", std::to_string(many_dl.ForSave().size()) + ":" + many_dl.ForSave()[0].path);

  // What may be opened: only files Aureo saved directly in Downloads; programs only shown.
  check("file name of a path", "b.pdf:b.pdf", FileNameOf("/a/b.pdf") + ":" + FileNameOf("C:\\a\\b.pdf"));
  check("a pdf opens", "no", YesNo(IsRiskyToOpen("a.PDF")));
  check("an exe is risky", "yes", YesNo(IsRiskyToOpen("setup.EXE")));
  check("a shell script is risky", "yes", YesNo(IsRiskyToOpen("run.sh")));
  check("a desktop entry is risky", "yes", YesNo(IsRiskyToOpen("x.desktop")));
  check("a file with no type is risky", "yes", YesNo(IsRiskyToOpen("README")));
  check("a file directly in the folder", "yes", YesNo(IsDirectlyIn("/home/p/Downloads/a.pdf", "/home/p/Downloads")));
  check("a file in a sub folder is refused", "no", YesNo(IsDirectlyIn("/home/p/Downloads/x/a.pdf", "/home/p/Downloads")));
  check("a path outside is refused", "no", YesNo(IsDirectlyIn("/etc/passwd", "/home/p/Downloads")));
  check("a dot-dot path is refused", "no", YesNo(IsDirectlyIn("/home/p/Downloads/../a.pdf", "/home/p/Downloads")));
  check("a lookalike folder is refused", "no", YesNo(IsDirectlyIn("/home/p/Downloads2/a.pdf", "/home/p/Downloads")));
  check("the folder itself is refused", "no", YesNo(IsDirectlyIn("/home/p/Downloads", "/home/p/Downloads")));
}

}  // namespace

std::vector<CaseOut> RunHistoryBehaviour(const Json& doc) {
  std::vector<CaseOut> out;
  History h;
  std::vector<HistoryEntry> seeded;
  for (const Json& cs : doc["cases"]) {
    const std::string name = cs["name"].get<std::string>();
    const Json& in = cs["input"];
    CaseOut c;
    c.name = name;
    c.expected = cs["expected"];
    if (in.contains("history")) {
      if (seeded.empty()) {
        seeded = Seed(in["history"]);
        h.Load(seeded);
      }
    }
    if (name == "list all, newest first" || name.rfind("list matching", 0) == 0) {
      c.got = {{"urls", Urls(h.List(in["query"].get<std::string>(), in["limit"].get<size_t>()))}};
    } else if (name.rfind("search ranking", 0) == 0) {
      c.got = {{"urls", Urls(h.Search(in["query"].get<std::string>(), in["limit"].get<size_t>(), kNow))}};
    } else if (name.rfind("topHostMatch", 0) == 0) {
      auto top = h.TopHostMatch(in["text"].get<std::string>(), kNow);
      c.got = {{"url", top ? Json(top->url) : Json(nullptr)}};
    } else if (name.rfind("merge keeps", 0) == 0) {
      const Json& imp = in["imported"];
      h.Merge({{imp["url"].get<std::string>(), imp["title"].get<std::string>(),
                imp["visits"].get<int64_t>(), Ago(imp["days_ago"].get<double>())},
               {"https://new.example/", "New", 1, Ago(5)}});
      const auto merged = h.List("swift.example/", 1);
      c.got = {{"title", merged.empty() ? Json(nullptr) : Json(merged[0].title)},
               {"visits", merged.empty() ? Json(nullptr) : Json(merged[0].visits)},
               {"last_is_imported_date",
                !merged.empty() && std::llabs(merged[0].last - Ago(0.1)) < 1},
               {"count_after", h.Count()}};
    } else if (name.rfind("record:", 0) == 0) {
      h.Record("file:///tmp/x.html", "File", kNow);
      h.Record("aureo://welcome", "Welcome", kNow);
      h.Record("https://news.example/today", "", kNow);
      const auto news = h.List("news.example/today", 1);
      c.got = {{"count", h.Count()},
               {"news_visits", news.empty() ? Json(nullptr) : Json(news[0].visits)},
               {"news_title", news.empty() ? Json(nullptr) : Json(news[0].title)}};
    } else if (name.rfind("remove site", 0) == 0) {
      size_t removed = h.RemoveSite(in["site"].get<std::string>());
      c.got = {{"removed", removed}, {"count_after", h.Count()}};
    } else if (name.rfind("remove older", 0) == 0) {
      size_t removed = h.RemoveOlderThan(Ago(in["days"].get<double>()));
      c.got = {{"removed", removed}, {"count_after", h.Count()}};
    } else if (name.rfind("remove since", 0) == 0) {
      size_t removed = h.RemoveSince(Ago(in["days"].get<double>()));
      c.got = {{"removed", removed}, {"remaining", Urls(h.List("", 50))}};
    } else if (name == "cap on save") {
      History cap;
      std::vector<HistoryEntry> pages;
      const size_t n = in["pages"].get<size_t>();
      for (size_t i = 0; i < n; ++i) {
        pages.push_back({"https://cap.example/" + std::to_string(i), "", 1,
                         Ago(static_cast<double>(i) / 1000)});
      }
      cap.Merge(pages);
      const size_t after = cap.ForSave().size();
      const auto newest = cap.List("", 1);
      const auto all = cap.List("", n);
      c.got = {{"count_after_save", after},
               {"newest_kept", newest.empty() ? Json(nullptr) : Json(newest[0].url)},
               {"oldest_kept", all.empty() ? Json(nullptr) : Json(all.back().url)}};
    } else {
      c.got = "no handler for this case";
    }
    out.push_back(std::move(c));
  }
  Extras(&out);
  return out;
}

}  // namespace birch::core::spec
