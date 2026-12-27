// The command bar's engine-free parts: the Windows/Linux shortcut table,
// chords, suggestions and the JSON the page receives, and the names downloads
// are saved under (no CEF).
//   birch_commandbar_tests   -> "commandbar: <what> expected=… got=… -> PASS|FAIL"
#include <cstdio>
#include <set>
#include <string>

#include "core/bangs.h"
#include "core/client_certificate.h"
#include "core/commands.h"
#include "core/file_name.h"
#include "core/keybindings.h"
#include "core/link_label.h"
#include "core/settings_edit.h"
#include "core/suggest.h"
#include "core/ui_channel.h"

namespace {

int g_checks = 0, g_failed = 0;

void Check(const std::string& what, const std::string& expected, const std::string& got) {
  ++g_checks;
  bool ok = expected == got;
  g_failed += ok ? 0 : 1;
  std::printf("commandbar: %s expected=%s got=%s -> %s\n", what.c_str(), expected.c_str(),
              got.c_str(), ok ? "PASS" : "FAIL");
}

std::string N(size_t n) { return std::to_string(n); }

}  // namespace

int main() {
  using namespace birch::core;

  // ---- the Windows/Linux defaults -------------------------------------------------
  {
    std::set<std::string> ids;
    for (const CommandInfo& c : EditionCommands()) ids.insert(c.id);
    size_t unnormalized = 0, unknown = 0, clashes = 0;
    std::set<std::string> seen;
    for (const auto& d : Keybindings::PcDefaults()) {
      auto seq = Keybindings::NormalizeSequence(d.first);
      std::string joined;
      for (const auto& s : seq) joined += s + " ";
      if (seq.size() != 1 || seq[0] != d.first) ++unnormalized;
      if (!ids.count(d.second)) ++unknown;
      if (!seen.insert(d.first).second) ++clashes;
    }
    Check("PC defaults are normalized strokes", "0", N(unnormalized));
    Check("PC defaults name known commands", "0", N(unknown));
    Check("PC defaults never reuse a stroke", "0", N(clashes));
    Keybindings kb(Keybindings::PcDefaults());
    Check("Ctrl+T is tab.new", "tab.new", kb.CommandOnStroke("ctrl+t").value_or("-"));
    Check("Ctrl+L is tab.editURL", "tab.editURL", kb.CommandOnStroke("ctrl+l").value_or("-"));
    Check("Ctrl+Tab is tab.cycleNext", "tab.cycleNext", kb.CommandOnStroke("ctrl+tab").value_or("-"));
    Check("Ctrl+Shift+Tab is tab.cyclePrevious", "tab.cyclePrevious",
          kb.CommandOnStroke("ctrl+shift+tab").value_or("-"));
    Check("Ctrl+1 is the first favorite or pinned tab", "tab.select.1", kb.CommandOnStroke("ctrl+1").value_or("-"));
    Check("Alt+1 is the first space", "space.1", kb.CommandOnStroke("alt+1").value_or("-"));
    for (const char* stroke : {"ctrl+=", "ctrl++", "ctrl+shift+="}) {
      Check(std::string(stroke) + " zooms in", "view.zoomIn", kb.CommandOnStroke(stroke).value_or("-"));
    }
    Check("Split View keeps its own stroke", "Alt+=", kb.DisplayAll("split.add", StrokeStyle::kPc));
    Check("the plus key's stroke can be recorded in Settings", "yes",
          birch::core::settings_edit::ValidStrokeForm("ctrl++") ? "yes" : "no");
    Check("Windows/Super is never used by a default", "0", N([&] {
            size_t n = 0;
            for (const auto& d : Keybindings::PcDefaults()) n += d.first.find("cmd") != std::string::npos;
            return n;
          }()));
    Check("PC display", "Ctrl+Shift+T", Keybindings::Pretty("ctrl+shift+t", StrokeStyle::kPc));
    Check("PC display of Ctrl+Tab", "Ctrl+Tab", kb.DisplayAll("tab.cycleNext", StrokeStyle::kPc));
    kb.Reload("{\"ctrl+t\": null, \"ctrl+alt+j\": \"tab.new\"}");
    Check("keybindings.json can move a command", "tab.new", kb.CommandOnStroke("ctrl+alt+j").value_or("-"));
    Check("keybindings.json can switch a default off", "-", kb.CommandOnStroke("ctrl+t").value_or("-"));
  }

  // ---- chords (the Mac table has two) ---------------------------------------------
  {
    Keybindings kb(Keybindings::MacDefaults());
    std::string cmd;
    auto r1 = kb.OnStroke("cmd+k", 1000, &cmd);
    Check("first stroke of a chord is pending", "pending", r1 == Keybindings::Dispatch::kPending ? "pending" : "other");
    auto r2 = kb.OnStroke("cmd+t", 1500, &cmd);
    Check("second stroke runs the chord", "theme.edit", r2 == Keybindings::Dispatch::kRun ? cmd : "other");
    kb.OnStroke("cmd+k", 5000, &cmd);
    auto r3 = kb.OnStroke("cmd+t", 7000, &cmd);  // 2 s later: too late, runs tab.new alone
    Check("a late second stroke is its own shortcut", "tab.new", r3 == Keybindings::Dispatch::kRun ? cmd : "other");
    kb.OnStroke("cmd+k", 9000, &cmd);
    auto r4 = kb.OnStroke("cmd+d", 9100, &cmd);
    Check("a stroke that does not continue the chord is tried alone", "tab.togglePin",
          r4 == Keybindings::Dispatch::kRun ? cmd : "other");
    auto r5 = kb.OnStroke("cmd+q", 9200, &cmd);
    Check("an unbound stroke is not ours", "none", r5 == Keybindings::Dispatch::kNone ? "none" : "other");
  }

  // ---- suggestions ----------------------------------------------------------------
  {
    Bangs bangs;
    bangs.Ingest("[{\"t\":\"w\",\"s\":\"Wikipedia\",\"u\":\"https://wikipedia.org/w/index.php?search={{{s}}}\"}]");
    SuggestInput in;
    in.bangs = &bangs;
    in.now = 2000000000;
    in.selected_id = "A";
    in.tabs = {{"A", "Current", "https://current.example/", "Home", 5},
               {"B", "Cat pictures", "https://cats.example/", "Home", 9},
               {"C", "Dog news", "https://dogs.example/", "Lab", 8}};
    in.recent = {"A", "B", "C"};
    HistoryEntry h;
    h.url = "https://catalog.example/";
    h.title = "Catalog";
    h.visits = 4;
    h.last = in.now - 3600;
    in.history = {h};
    in.commands = {{"tab.new", "New Tab", "Ctrl+T"}, {"nav.back", "Back", "Alt+Left"}};

    in.text = "";
    auto r = Suggest(in);
    Check("empty bar lists recent tabs without the current one", "Cat pictures|Dog news",
          r.size() == 2 ? r[0].title + "|" + r[1].title : N(r.size()));
    Check("keys are opaque", "no", r.size() == 2 && r[0].key.find('B') == std::string::npos &&
                                         r[0].key.rfind("tab:", 0) == 0 ? "no" : "yes");
    in.text = "!w cats";
    r = Suggest(in);
    Check("a bang comes first", "bang", r.empty() ? "-" : r[0].kind);
    Check("the bang's address is held by the app, not the page", "https://wikipedia.org/w/index.php?search=cats",
          r.empty() ? "-" : r[0].target);
    in.text = "example.com/x";
    r = Suggest(in);
    Check("an address then a search", "address|search", r.size() >= 2 ? r[0].kind + "|" + r[1].kind : "-");
    Check("the address row opens https", "https://example.com/x", r.empty() ? "-" : r[0].target);
    in.text = "cat";
    r = Suggest(in);
    std::string kinds;
    for (const auto& x : r) kinds += x.kind + ",";
    Check("a word: top host match, search, matching tab", "url,search,tab,", kinds);
    in.text = "back";
    r = Suggest(in);
    Check("commands match by title", "command", r.empty() ? "-" : r.back().kind);
    Check("a command row carries its shortcut", "Alt+Left", r.empty() ? "-" : r.back().hint);
    in.text = "cat";
    std::string json = birch::core::ui_channel::CommandBarResultsJson("cat", Suggest(in));
    Check("the page's JSON holds no address or id", "no", json.find("https://") == std::string::npos &&
                                                               json.find("target") == std::string::npos
                                                           ? "no" : "yes");
    std::set<std::string> keys;
    in.text = "a";
    for (const auto& x : Suggest(in)) keys.insert(x.key);
    Check("row keys are unique", N(Suggest(in).size()), N(keys.size()));

    // ---- search engine suggestions ----------------------------------------------
    Check("suggestion url (DuckDuckGo)", "https://duckduckgo.com/ac/?type=list&q=hello%20world",
          SuggestionUrl("https://duckduckgo.com/?q=%s", "hello world"));
    Check("suggestion url (Google)",
          "https://suggestqueries.google.com/complete/search?client=firefox&q=hello%20world",
          SuggestionUrl("https://www.google.com/search?q=%s", "hello world"));
    Check("suggestion url (Brave)", "https://search.brave.com/api/suggest?q=hello%20world",
          SuggestionUrl("https://search.brave.com/search?q=%s", "hello world"));
    Check("suggestion url (other falls back to DuckDuckGo)",
          "https://duckduckgo.com/ac/?type=list&q=a%2Bb",
          SuggestionUrl("https://kagi.com/search?q=%s", "a+b"));
    auto parsed = ParseSuggestionsJson("[\"ca\",[\"ca\",\"cat\",\"cat food\",\"car\",\"cake\",\"cab\",\"camp\"]]");
    Check("parse suggestions json count", "7", N(parsed.size()));
    Check("parse suggestions json rejects invalid", "0", N(ParseSuggestionsJson("{\"a\":1}").size()));
    SuggestInput si = in;
    si.text = "ca";
    si.suggestions = {"ca", "cat", "cat food", "car", "cake", "cab"};
    si.suggestions_for = "ca";
    auto sr = Suggest(si);
    int sug_count = 0;
    bool exact_skipped = true;
    for (const auto& x : sr) {
      if (x.subtitle == "Suggestion") {
        ++sug_count;
        if (x.title == "ca") exact_skipped = false;
      }
    }
    Check("suggestions capped at 4 and exact match skipped", "4|yes",
          N(sug_count) + "|" + (exact_skipped ? "yes" : "no"));
    si.text = "cat";
    sr = Suggest(si);
    std::string prefix_titles;
    for (const auto& x : sr) {
      if (x.subtitle == "Suggestion") prefix_titles += x.title + "|";
    }
    Check("prefix filtering carries matching suggestions while typing", "cat food|", prefix_titles);
    si.text = "!w ca";
    sr = Suggest(si);
    int bang_sugs = 0;
    for (const auto& x : sr) if (x.subtitle == "Suggestion") ++bang_sugs;
    Check("bang input shows no search suggestions", "0", N(bang_sugs));
  }

  // ---- page tools ------------------------------------------------------------------
  {
    Keybindings kb(Keybindings::PcDefaults());
    Check("F11, F12 and Ctrl+Shift+I", "window.fullscreen page.devTools page.devTools",
          kb.CommandOnStroke("f11").value_or("-") + " " + kb.CommandOnStroke("f12").value_or("-") + " " +
              kb.CommandOnStroke("ctrl+shift+i").value_or("-"));
    Check("Chromium's own commands stay out of the shared list", N(AllCommands().size() + 5),
          N(EditionCommands().size()));
    Check("a link", "https://example.org/a?b=1", LinkLabel("https://example.org/a?b=1", 90));
    Check("a bare site has no slash", "https://example.org", LinkLabel("https://example.org/", 90));
    Check("a sign-in name can't pose as the site", "https://evil.example/x",
          LinkLabel("https://bank.example%2Flogin@evil.example/x", 90));
    Check("a script link says only that", "javascript:", LinkLabel("javascript:alert(1)", 90));
    Check("a data link says only that", "data:", LinkLabel("data:text/html,hello", 90));
    Check("a control character shows nothing", "", LinkLabel("https://a.example/\nb", 90));
    Check("a long address is cut at its end", "https://example.org/aaaaaaaaa\xE2\x80\xA6",
          LinkLabel("https://example.org/" + std::string(200, 'a'), 30));
    const std::string deep = LinkLabel("https://" + std::string(60, 'x') + ".evil.example/", 40);
    Check("a very long host keeps its real end", ".evil.example",
          deep.size() > 13 ? deep.substr(deep.size() - 13) : deep);
    Check("translate a public page, without its fragment",
          "https://translate.google.com/translate?sl=auto&tl=en&u=https%3A%2F%2Fexample.org%2Fa%3Fb%3D1%262",
          TranslateUrl("https://example.org/a?b=1&2#part", "en"));
    for (const char* no : {"https://user:pw@example.org/", "http://localhost/", "http://192.168.1.1/x",
                           "http://printer/", "http://nas.local/", "http://[::1]/", "file:///etc/passwd",
                           "aureo://welcome", "about:blank", ""}) {
      Check(std::string("never translated: ") + no, "", TranslateUrl(no, "en"));
    }
    std::string needs;
    for (int code : {-110, -117, -15, -100, -101, -102, -105, -202}) {
      needs += NeedsClientCertificate(code, false) ? "1" : "0";
      needs += NeedsClientCertificate(code, true) ? "1 " : "0 ";
    }
    Check("a certificate from the visitor was wanted (not asked, asked)", "11 11 01 01 01 00 00 00 ", needs);
  }

  // ---- file names of downloads (core/file_name) -------------------------------------
  {
    using birch::core::FileNameType;
    using birch::core::SafeFileName;
    using birch::core::ShortenFileName;
    Check("a file's type", ".pdf", FileNameType("report.pdf"));
    Check("a compressed tar's type is both parts", ".TAR.gz", FileNameType("a.b.TAR.gz"));
    Check("no type", "|||", FileNameType("README") + "|" + FileNameType(".bashrc") + "|" +
          FileNameType("end.") + "|" + FileNameType("Mr. Smith goes to town"));
    Check("a short name is left alone", "report (1).tar.gz", SafeFileName("report (1).tar.gz"));
    Check("a path can't get through", "_.._.._etc_passwd", SafeFileName("/../../etc/passwd"));
    Check("a hidden file gets a name", "download.bashrc", SafeFileName(".bashrc"));
    // U+202E, U+2066, U+200F and U+061C turn text round; U+0085 is a control.
    Check("characters that disguise a type are dropped", "photogpj.exe",
          SafeFileName("photo\xE2\x80\xAE" "gpj\xE2\x81\xA6\xE2\x80\x8F\xD8\x9C\xC2\x85.exe"));
    Check("other scripts stay", "r\xC3\xA9sum\xC3\xA9 \xE6\x97\xA5.pdf",
          SafeFileName("r\xC3\xA9sum\xC3\xA9 \xE6\x97\xA5.pdf"));
    Check("a device name gets a prefix", "_CON.txt", SafeFileName("CON.txt"));
    const std::string n(300, 'n');
    Check("a long name keeps .pdf", std::string(196, 'n') + ".pdf", SafeFileName(n + ".pdf"));
    Check("a long name keeps .tar.gz", std::string(193, 'n') + ".tar.gz", SafeFileName(n + ".tar.gz"));
    Check("a long name without a type is cut", std::string(200, 'n'), SafeFileName(n));
    using birch::core::WindowsFileNameRoom;
    Check("Windows: an ordinary Downloads folder leaves the full 200", N(200), N(WindowsFileNameRoom(26)));
    Check("Windows: the last folder length that does", N(200) + "|" + N(199),
          N(WindowsFileNameRoom(35)) + "|" + N(WindowsFileNameRoom(36)));
    Check("Windows: a deep folder shortens the name", N(169), N(WindowsFileNameRoom(66)));
    Check("Windows: a folder with no room left keeps a short name", N(32), N(WindowsFileNameRoom(4000)));
    Check("a long last part is no type", N(200), N(SafeFileName("a." + n).size()));
    Check("the end that says what a program is stays", ".exe",
          FileNameType(SafeFileName("invoice.pdf" + std::string(300, ' ') + ".exe")));
    Check("shortening never makes a hidden file", "download.pdf", SafeFileName(std::string(300, ' ') + ".pdf"));
    std::string snow;
    for (int i = 0; i < 100; ++i) snow += "\xE2\x98\x83";  // 3 bytes each
    std::string kept;
    for (int i = 0; i < 65; ++i) kept += "\xE2\x98\x83";
    Check("never cut inside a character", kept + ".pdf", SafeFileName(snow + ".pdf"));
    Check("a type longer than the room gives way", "ab", ShortenFileName("abcdef.pdf", 2));
  }

  std::printf("commandbar: summary checks=%d failed=%d\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
