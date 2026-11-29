// BIRCH_TEST=import: Import from Another Browser (cx-peek-split-library).
// Fixtures: tests/fixtures/import/ (a synthetic StorableSidebar.json, a
// Chromium config folder with two profiles, a bookmarks HTML). The harness
// gives BIRCH_IMPORT_ROOT (where the "installed browsers" are) and
// BIRCH_IMPORT_PICK (the path each file dialog returns, "" = cancelled), both
// honoured only with BIRCH_HOME set. The card is driven through its own DOM
// handlers on the UI page; the profile is read back from state.json.
//
//  * the command opens the card (sidebar menu action too); eight sources, only
//    the installed Chromium browser is enabled; a cancelled dialog reads nothing;
//  * Arc: three rows (two spaces and favorites), toggling, import -> counts
//    ("7 pinned tabs, 2 folders, …"), state.json has the spaces with their
//    icons/colours, folders, the split, unpinned tab and favorites; importing
//    the same file again adds nothing;
//  * Chromium family: no dialog, a row per profile, one folder each, twice = nothing;
//  * bookmarks HTML: toolbar unwrapped, hostile addresses dropped, twice = nothing;
//  * a file that is not bookmarks, a missing file and an unknown browser end
//    in an error step with no path in it; Back returns to the list;
//  * a message carrying a path or an unlisted browser is refused by the channel;
//  * Esc closes; a private window has no card and no menu item;
//  * the log holds counts only (the harness scans it for fixture titles).
#include <memory>
#include <sstream>

#include "app/shell.h"
#include "core/codec.h"
#include "core/state_file.h"
#include "core/ui_channel.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }
ui::ImportCard* Card() { return M() ? M()->import_card() : nullptr; }
engine::UiPage* CardPage() { return Card() ? Card()->page() : nullptr; }

std::string Js(const std::string& text) { return core::ui_channel::JsonQuote(text); }

size_t TabsIn(const std::vector<core::Item>& items) {
  size_t n = 0;
  for (const core::Item& i : items) {
    if (i.IsTab()) ++n;
    n += TabsIn(i.children);
  }
  return n;
}
size_t FoldersIn(const std::vector<core::Item>& items) {
  size_t n = 0;
  for (const core::Item& i : items) {
    if (i.is_folder) ++n;
    n += FoldersIn(i.children);
  }
  return n;
}
size_t SplitsIn(const std::vector<core::Item>& items) {
  size_t n = 0;
  for (const core::Item& i : items) {
    if (i.IsSplit()) ++n;
    n += SplitsIn(i.children);
  }
  return n;
}

// state.json as written right now: "spaces=N favorites=N" or, for a space,
// "tabs/folders/splits/unpinned/top-level".
bool Load(core::AppState* state) {
  app::Shell::Get().SaveNow();
  std::string text, error;
  return core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "state.json"), &text) &&
         core::DecodeAppState(text, state, &error);
}
std::string Totals() {
  core::AppState s;
  if (!Load(&s)) return "unreadable";
  return "spaces=" + std::to_string(s.spaces.size()) + " favorites=" + std::to_string(s.favorites.size());
}
std::string SpaceLine(const std::string& name) {
  core::AppState s;
  if (!Load(&s)) return "unreadable";
  for (const core::Space& sp : s.spaces) {
    if (sp.name != name) continue;
    return std::to_string(TabsIn(sp.pinned)) + "/" + std::to_string(FoldersIn(sp.pinned)) + "/" +
           std::to_string(SplitsIn(sp.pinned)) + "/" + std::to_string(sp.today.size()) + "/" +
           std::to_string(sp.pinned.size());
  }
  return "none";
}
std::string SpaceLook(const std::string& name) {
  core::AppState s;
  if (!Load(&s)) return "unreadable";
  for (const core::Space& sp : s.spaces) {
    if (sp.name == name) return sp.icon + "|" + (sp.theme.colors.empty() ? "" : sp.theme.colors[0]);
  }
  return "none";
}

// The card's DOM.
void ClickStep(const std::string& name, const std::string& selector) {
  UiEvalStep(name, [] { return CardPage(); }, "click",
             "(function(){var e=document.querySelector(" + Js(selector) +
                 ");if(!e)return 'missing';e.click();return 'clicked'})()");
}
void Wait(const std::string& what, std::function<bool()> cond, int timeout_ms = 15000) {
  Do("wait: " + what, [] {}, std::move(cond), timeout_ms);
}
void WaitStepIs(const std::string& step) {
  Wait("the card is at " + step, [step] { return Card() && Card()->step() == step; });
  // ... and drawn: the DOM shows that step too.
  UiEvalStep("drawn " + step, [] { return CardPage(); }, "drawn",
             "new Promise(function(done){var n=0;(function go(){var s=document.querySelector('#step');"
             "var ok={pick:'[data-source]',choose:'[data-entry]',done:'.done',error:'.fail'}[" + Js(step) +
             "];if(s&&s.querySelector(ok)||n++>60)return done(s&&s.querySelector(ok)?'yes':'no');setTimeout(go,100)})()})");
}
void DomStep(const std::string& name, const std::string& key, const std::string& expression) {
  UiEvalStep(name, [] { return CardPage(); }, key, expression);
}

void OpenCard(const std::string& how) {
  Do("open the card (" + how + ")",
     [how] {
       if (how == "command") {
         M()->RunCommand("import.browser");
       } else {
         core::ui_channel::Message m;
         m.kind = core::ui_channel::Kind::kSidebarAction;
         m.action = "import.open";
         M()->SidebarAction(m);
       }
     },
     [] { return Card() && Card()->is_open() && Card()->page()->ready() && Card()->step() == "pick"; });
  WaitStepIs("pick");
}

void CloseByDone() {
  ClickStep("press Done", "#actions button.primary");
  Wait("the card closes", [] { return Card() && !Card()->is_open(); });
}

const std::string kSummaryArc = "7 pinned tabs, 2 folders, 1 split view, 1 tab, 2 favorites, 2 spaces";

}  // namespace

BIRCH_TEST_SCENARIO(import) {
  // ---- the card opens from the command, with the eight sources --------------------------------------------
  OpenCard("command");
  DomStep("source rows", "rows",
          "Array.from(document.querySelectorAll('[data-source]')).map(function(r){return r.dataset.source+(r.disabled?'-':'+')}).join(',')");
  DomStep("the history and privacy note", "note", "document.getElementById('note').textContent");
  DomStep("card is a dialog", "dialog", "document.getElementById('card').getAttribute('role')+'/'+document.getElementById('card').hidden");
  Then("check the first step", [] {
    Expect("import", "the command opens the card", "yes", YesNo(Card() && Card()->is_open()));
    Expect("import", "eight sources; only arc, the bookmarks file and the installed Chrome are enabled",
           "arc+,chrome+,chromium-,brave-,edge-,vivaldi-,helium-,html+", Value("rows"));
    Expect("import", "the note says history is not imported and passwords never read", "yes",
           YesNo(Value("note").find("History is not imported yet") != std::string::npos &&
                 Value("note").find("never read") != std::string::npos));
    Expect("import", "the card is a dialog and visible", "dialog/false", Value("dialog"));
  });

  // ---- a cancelled dialog reads nothing ----------------------------------------------------------------
  ClickStep("pick Arc, then cancel the dialog", "[data-source=\"arc\"]");
  Wait("the dialog was asked", [] { return Card() && Card()->dialogs_opened() == 1; });
  Sleep(600);
  Then("check the cancel", [] {
    Expect("import", "a cancelled dialog leaves the list", "pick", Card()->step());
    Expect("import", "...and imported nothing", "spaces=1 favorites=0", Totals());
  });

  // ---- Arc ----------------------------------------------------------------------------------------------------
  ClickStep("pick Arc again", "[data-source=\"arc\"]");
  WaitStepIs("choose");
  DomStep("choose rows", "entries",
          "Array.from(document.querySelectorAll('[data-entry]')).map(function(r){return r.querySelector('.name').textContent+'='+"
          "r.querySelector('.sub').textContent+'='+r.getAttribute('aria-checked')}).join(';')");
  DomStep("choose header", "header", "document.getElementById('title').textContent+'|'+document.getElementById('head-icon').textContent");
  Then("check the choose step", [] {
    Expect("import", "a row per Arc space and the favorites, all ticked",
           "\xF0\x9F\x92\xBC Work Stuff=5 pages pinned, 1 page unpinned, 2 folders=true;"
           "\xF0\x9F\x8E\xB2 Play=2 pages pinned, 0 pages unpinned, 0 folders=true;"
           "Favorites=2 pages=true",
           Value("entries"));
    Expect("import", "the header names the browser and shows its icon", "Arc|\xF0\x9F\x8C\x88", Value("header"));
  });
  Sleep(700);  // the rows have risen and the icon has landed
  Then("screenshot marker", [] { platform::Log("import: shot choose"); });
  Sleep(5000);
  ClickStep("untick Favorites", "li:last-child [data-entry]");
  DomStep("after the untick", "unticked",
          "new Promise(function(done){setTimeout(function(){var r=document.querySelectorAll('[data-entry]');"
          "done(r[r.length-1].getAttribute('aria-checked')+'/'+document.querySelector('#actions .primary').disabled)},500)})");
  Then("check the toggle", [] {
    Expect("import", "a row toggles through the channel (id only)", "false/false", Value("unticked"));
  });
  ClickStep("tick Favorites again", "li:last-child [data-entry]");
  DomStep("a toggle for an id the app never sent changes nothing", "ghost",
          "new Promise(function(done){Birch.send('import.toggle',{id:'0F8FAD5B-D9CB-469F-A165-70867728950E'});"
          "setTimeout(function(){done(Array.from(document.querySelectorAll('[data-entry]')).map(function(r){return r.getAttribute('aria-checked')}).join(','))},500)})");
  Then("check the ghost id", [] { Expect("import", "an unknown row id is ignored", "true,true,true", Value("ghost")); });
  ClickStep("press Import", "#actions button.primary");
  WaitStepIs("done");
  DomStep("done text", "done", "document.querySelector('.summary').textContent+'|'+(document.querySelector('.detail')?document.querySelector('.detail').textContent:'')");
  Then("check the Arc import", [] {
    Expect("import", "the done step shows the counts", kSummaryArc + "|", Value("done"));
    Expect("import", "counts: pinned/folders/splits/tabs/favorites/spaces", "7/2/1/1/2/2",
           std::to_string(Card()->last_counts().pinned) + "/" + std::to_string(Card()->last_counts().folders) + "/" +
               std::to_string(Card()->last_counts().splits) + "/" + std::to_string(Card()->last_counts().tabs) + "/" +
               std::to_string(Card()->last_counts().favorites) + "/" + std::to_string(Card()->last_counts().spaces));
    Expect("import", "state.json: three spaces and two favorites", "spaces=3 favorites=2", Totals());
    Expect("import", "Work Stuff: 5 pinned tabs, 2 folders, 1 split, 1 unpinned, 3 top-level entries", "5/2/1/1/3", SpaceLine("Work Stuff"));
    Expect("import", "Play: 2 pinned tabs, no folders", "2/0/0/0/2", SpaceLine("Play"));
    Expect("import", "Work Stuff keeps its emoji and gradient colour", "\xF0\x9F\x92\xBC|#3366E6", SpaceLook("Work Stuff"));
    Expect("import", "Play: dice emoji, near-white falls back to the mid tone", "\xF0\x9F\x8E\xB2|#33B366", SpaceLook("Play"));
  });
  CloseByDone();

  // ---- the same file again adds nothing ----------------------------------------------------------------
  OpenCard("sidebar menu action");
  ClickStep("pick Arc a second time", "[data-source=\"arc\"]");
  WaitStepIs("choose");
  ClickStep("press Import again", "#actions button.primary");
  WaitStepIs("done");
  DomStep("second done text", "done2", "document.querySelector('.summary').textContent+'|'+(document.querySelector('.detail')?document.querySelector('.detail').textContent:'')");
  Then("check the second Arc import", [] {
    Expect("import", "importing twice adds nothing and says what was skipped", "Nothing new to import|10 pages were already there.", Value("done2"));
    Expect("import", "state.json is unchanged", "spaces=3 favorites=2", Totals());
    Expect("import", "Work Stuff is unchanged", "5/2/1/1/3", SpaceLine("Work Stuff"));
  });
  CloseByDone();

  // ---- a Chromium-family browser: no dialog, a row per profile -------------------------------------------
  OpenCard("command");
  Then("remember the dialogs", [] { Expect("import", "Arc used three dialogs so far", "3", std::to_string(Card()->dialogs_opened())); });
  ClickStep("pick Google Chrome", "[data-source=\"chrome\"]");
  WaitStepIs("choose");
  DomStep("chrome rows", "profiles",
          "Array.from(document.querySelectorAll('[data-entry]')).map(function(r){return r.querySelector('.name').textContent+'='+r.querySelector('.sub').textContent}).join(';')");
  Then("check the Chrome rows", [] {
    Expect("import", "no file dialog for an installed browser", "3", std::to_string(Card()->dialogs_opened()));
    Expect("import", "a row per profile with its page and folder counts",
           "Profile: Default=3 pages, 3 folders;Profile: Profile 1=2 pages, 1 folder", Value("profiles"));
  });
  ClickStep("import both profiles", "#actions button.primary");
  WaitStepIs("done");
  DomStep("chrome done", "chrome", "document.querySelector('.summary').textContent");
  Then("check the Chrome import", [] {
    Expect("import", "five pinned tabs, a folder per profile plus theirs, one space", "5 pinned tabs, 6 folders, 1 space", Value("chrome"));
    Expect("import", "state.json: a space named after the browser", "5/6/0/0/2", SpaceLine("Google Chrome"));
    Expect("import", "...and now five spaces", "spaces=4 favorites=2", Totals());
  });
  CloseByDone();
  OpenCard("command");
  ClickStep("pick Google Chrome twice", "[data-source=\"chrome\"]");
  WaitStepIs("choose");
  ClickStep("untick the first profile", "li:first-child [data-entry]");
  ClickStep("import only Profile 1", "#actions button.primary");
  Sleep(300);
  WaitStepIs("done");
  DomStep("chrome again", "chrome2", "document.querySelector('.summary').textContent");
  Then("check the second Chrome import", [] {
    Expect("import", "a profile imported again adds nothing", "Nothing new to import", Value("chrome2"));
    Expect("import", "state.json unchanged", "5/6/0/0/2", SpaceLine("Google Chrome"));
  });
  CloseByDone();

  // ---- a browser that is not installed ------------------------------------------------------------------
  OpenCard("command");
  DomStep("a disabled row cannot be pressed", "brave", "(function(){var r=document.querySelector('[data-source=\"brave\"]');r.click();return r.disabled+'/'+r.querySelector('.sub').textContent})()");
  Sleep(400);
  Then("check the disabled row", [] {
    Expect("import", "a browser with no profile cannot be picked", "true/Not found on this computer", Value("brave"));
    Expect("import", "...and stays on the list", "pick", Card()->step());
  });
  DomStep("an unlisted browser is refused by the channel", "unlisted",
          "new Promise(function(done){Birch.send('import.source',{source:'netscape'});Birch.send('import.source',{source:'/etc/passwd'});"
          "Birch.send('import.source',{source:'https://a.example/'});setTimeout(function(){done('sent')},500)})");
  static int refused_before = 0;
  Then("count refusals", [] { refused_before = engine::UiStats().refused_message; });
  DomStep("paths and unknown names are refused", "paths",
          "new Promise(function(done){Birch.send('import.source',{source:'/home/a/Bookmarks'});Birch.send('import.toggle',{id:'/etc/passwd'});"
          "Birch.send('import.run',{path:'/tmp/x'});Birch.send('import.pick',{});setTimeout(function(){done('sent')},600)})");
  Then("check the refusals", [] {
    Expect("import", "four more messages with a path or an unknown name are refused", "4",
           std::to_string(engine::UiStats().refused_message - refused_before));
    Expect("import", "the card did not move", "pick", Card()->step());
  });
  // Pressing Brave through the channel (a bypass of the disabled row): the app finds no profile.
  DomStep("Brave sent through the channel", "forced", "new Promise(function(done){Birch.send('import.source',{source:'brave'});setTimeout(function(){done('sent')},500)})");
  WaitStepIs("error");
  DomStep("error text", "failed", "document.querySelector('.fail').textContent");
  Then("check the not-installed error", [] {
    Expect("import", "no profile found says so, naming the browser only", "No bookmarks were found for Brave on this computer.", Value("failed"));
  });
  ClickStep("Back from the error", "#actions button.primary");
  WaitStepIs("pick");

  // ---- the bookmarks file (HTML) -----------------------------------------------------------------------------
  ClickStep("pick the bookmarks file", "[data-source=\"html\"]");
  WaitStepIs("choose");
  DomStep("html rows", "html", "Array.from(document.querySelectorAll('[data-entry]')).map(function(r){return r.querySelector('.name').textContent+'='+r.querySelector('.sub').textContent}).join(';')");
  ClickStep("import the file", "#actions button.primary");
  WaitStepIs("done");
  DomStep("html done", "htmldone", "document.querySelector('.summary').textContent+'|'+(document.querySelector('.detail')?document.querySelector('.detail').textContent:'')");
  Then("check the HTML import", [] {
    Expect("import", "one row for the file", "Bookmarks in this file=4 pages, 2 folders", Value("html"));
    Expect("import", "four pages (javascript: and data: dropped), two folders, a new space", "4 pinned tabs, 2 folders, 1 space|", Value("htmldone"));
    Expect("import", "state.json: toolbar unwrapped, empty folder dropped (3 top-level entries)", "4/2/0/0/3", SpaceLine("Imported Bookmarks"));
  });
  CloseByDone();
  OpenCard("command");
  ClickStep("pick the bookmarks file twice", "[data-source=\"html\"]");
  WaitStepIs("choose");
  ClickStep("import the file again", "#actions button.primary");
  WaitStepIs("done");
  DomStep("html again", "htmlagain", "document.querySelector('.summary').textContent");
  Then("check the second HTML import", [] {
    Expect("import", "the same bookmarks file again adds nothing", "Nothing new to import", Value("htmlagain"));
    Expect("import", "state.json unchanged", "spaces=5 favorites=2", Totals());
  });
  CloseByDone();

  // ---- files that are not what they claim to be ------------------------------------------------------------
  OpenCard("command");
  ClickStep("pick the bookmarks file, given the Arc file", "[data-source=\"html\"]");
  WaitStepIs("error");
  DomStep("not bookmarks", "notbm", "document.querySelector('.fail').textContent");
  Then("check the wrong file", [] {
    Expect("import", "a file that is not bookmarks is refused with a sentence", "This does not look like a bookmarks file.", Value("notbm"));
  });
  ClickStep("Back after the wrong file", "#actions button.primary");
  WaitStepIs("pick");
  ClickStep("pick Arc, given a missing file", "[data-source=\"arc\"]");
  WaitStepIs("error");
  DomStep("missing file", "missing", "document.querySelector('.fail').textContent");
  Then("check the missing file", [] {
    Expect("import", "a missing file says so without its path", "That file could not be found.", Value("missing"));
    Expect("import", "...and nothing changed", "spaces=5 favorites=2", Totals());
  });

  // ---- Esc closes; the keyboard goes back -----------------------------------------------------------------
  DomStep("Esc in the card", "esc", "new Promise(function(done){document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));setTimeout(function(){done('pressed')},300)})");
  Wait("the card closes on Esc", [] { return Card() && !Card()->is_open(); });
  Then("check Esc", [] { Expect("import", "Esc closes the card", "no", YesNo(Card()->is_open())); });
  OpenCard("command");
  ClickStep("the close button", "#close");
  Wait("the close button closes the card", [] { return Card() && !Card()->is_open(); });

  // ---- a private window has no card ------------------------------------------------------------------------
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  Do("open a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  UiEvalStep("the private sidebar hides the menu item", [priv] { return priv->get()->sidebar_page(); }, "privmenu",
             "new Promise(function(done){var n=0;(function go(){var b=document.getElementById('import-browser');"
             "if(b&&b.hidden||n++>50)return done(String(b&&b.hidden));setTimeout(go,100)})()})");
  Then("check the private window", [priv] {
    Expect("import", "a private window has no import card", "no", YesNo(priv->get()->import_card() != nullptr));
    Expect("import", "...the command does nothing there", "no", YesNo(priv->get()->RunCommand("import.browser")));
    Expect("import", "...and its sidebar menu hides the item", "true", Value("privmenu"));
  });
  UiEvalStep("the normal sidebar shows the menu item", [] { return M()->sidebar_page(); }, "normmenu",
             "String(!document.getElementById('import-browser').hidden)");
  Then("check the menu item", [] {
    Expect("import", "the normal window's sidebar menu has Import from Another Browser", "true", Value("normmenu"));
    Expect("import", "the test run supplied every dialog answer (no native dialog was opened)", "yes", YesNo(!platform::Env("BIRCH_IMPORT_PICK").empty()));
  });
}

}  // namespace birch::tests
