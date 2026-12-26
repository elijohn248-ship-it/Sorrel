// BIRCH_TEST=settings: the Settings window (cx-peek-split-library; redesigned
// as the Mac's on cx-settings-redesign). The page is driven through its own
// DOM handlers (clicks, value changes, key events), so every change travels
// the UI channel; results are read from the app's live settings, the files on
// disk, the pages' DOM and Chromium's own zoom.
//
//  * the Mac's ten pages in its order and names; arrow keys move through
//    them; searching filters the pages as the Mac's does (every word,
//    ignoring case and accents), marks matching rows, shows "No Results",
//    and Esc in the field clears it;
//  * opens from Ctrl+, (closes again with it), the command bar, the sidebar's
//    menu action and Esc closes; the sidebar menu has "Settings…" and no
//    longer carries the old Sidebar Settings dialog;
//  * HTTPS-first off: an upgradable http address (the privacy scenario's
//    mapped host) loads directly; on again: it is tried over https first and
//    Aureo's warning shows; tracking parameters switch;
//  * search engine: a new name and template change what typed text resolves
//    to; an http, %s-less or hostile template is refused (page message and
//    channel);
//  * memory & storage: sleep / archive / history limits, empty cache on quit,
//    Free Up Memory and its result line; "remove history after" drops old pages;
//  * tabs and sidebar settings; blocked sites list and its Remove buttons;
//    the website-permissions place is reserved and empty;
//  * Websites: the default page zoom applies at once to an open page; Ctrl+=
//    gives a site its own level (zoom.json, every page on it follows, other
//    sites keep the default), Ctrl+0 returns to the default, Reset All
//    forgets every site; Chromium keeps no per-host list of its own; the
//    minimum font size applies at once to an open page; Link Previews'
//    menu and its exclusions list;
//  * screenshots of every page in light and dark and of the search;
//  * shortcuts: remap by recording a key (accelerators are off while recording,
//    keybindings.json updated, re-registered at once), conflicts, reserved keys,
//    keys without Ctrl/Alt and Escape are refused, reset one, reset all;
//  * invalid values sent through the channel are refused and change nothing;
//  * a private window has no card and no menu item and refuses the commands;
//    its zoom is its own, never written to zoom.json;
//  * BIRCH_SETTINGS_PHASE=relaunch (a fresh profile holding the copied
//    settings.json and keybindings.json): every value is still there, applied
//    at launch, and the page shows it.
#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

#include "app/shell.h"
#include "core/codec.h"
#include "core/json.h"
#include "core/settings.h"
#include "core/typed_url.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "app/library_data.h"
#include "app/site_controls.h"

namespace birch::tests {

namespace {

const char kNoHttpsHost[] = "nohttps.birch-fixture.example.com";
const char kEngineTemplate[] = "https://search.birch.test/find?q=%s";

ui::MainWindow* M() { return Main(); }
ui::SettingsCard* Card() { return M() ? M()->settings_card() : nullptr; }
engine::UiPage* CardPage() { return Card() ? Card()->page() : nullptr; }
const core::Settings& S() { return app::Shell::Get().settings(); }

std::string Js(const std::string& text) { return core::ui_channel::JsonQuote(text); }

std::string NoHttps(const std::string& path) { return std::string("http://") + kNoHttpsHost + path; }
std::string Committed() {
  engine::Page* p = SelectedPage(M());
  return p ? p->committed_url() : std::string();
}

// settings.json and keybindings.json as they are on disk right now.
core::Settings OnDisk() {
  core::Settings s;
  std::string text, error;
  if (core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "settings.json"), &text)) {
    core::DecodeSettings(text, &s, &error);
  }
  return s;
}
std::string ZoomFile() {
  std::string text;
  core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "zoom.json"), &text);
  return text;
}
double PageZoom() {
  engine::Page* p = SelectedPage(M());
  return p ? p->zoom_factor() : 0;
}
bool ZoomIs(double factor) { return std::fabs(PageZoom() - factor) < 0.005; }
std::string KeysFile() {
  std::string text;
  core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "keybindings.json"), &text);
  return text;
}
bool Has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

void Wait(const std::string& what, std::function<bool()> cond, int timeout_ms = 15000) {
  Do("wait: " + what, [] {}, std::move(cond), timeout_ms);
}
void Dom(const std::string& name, const std::string& key, const std::string& expression) {
  UiEvalStep(name, [] { return CardPage(); }, key, expression);
}
// A promise that polls |cond| (up to 4 s) and then answers |result|.
std::string Poll(const std::string& cond, const std::string& result) {
  return "new Promise(function(done){var n=0;(function go(){if(!(" + cond + ")&&n++<40){setTimeout(go,100);return}done(" +
         result + ")})()})";
}
// Picks a row of the shortcuts table and presses one of the buttons under it.
void ShortcutButton(const std::string& name, const std::string& command, const std::string& button) {
  Dom(name, "shortcut:" + name,
      "(function(){var li=document.querySelector('#shortcuts li[data-command=\"" + command +
          "\"]');if(!li)return 'missing';li.click();var b=document.getElementById(" + Js(button) +
          ");if(!b||b.hidden||b.disabled)return 'no button';b.click();return 'clicked'})()");
}
void Record(const std::string& name, const std::string& command) { ShortcutButton(name, command, "shortcut-record"); }
void Page(const std::string& section) {
  Dom("page " + section, "page:" + section,
      "(function(){var e=document.querySelector('#list .item[data-section=" + section +
          "]');if(!e)return 'missing';e.click();return 'clicked'})()");
}
// Types into the sidebar's search field; answers the visible pages, the
// selected one, the page's matching rows and its title.
void Search(const std::string& name, const std::string& key, const std::string& text) {
  Dom(name, key,
      "(function(){var f=document.getElementById('finder');f.value=" + Js(text) +
          ";f.dispatchEvent(new Event('input',{bubbles:true}));"
          "return [...document.querySelectorAll('#list .item:not([hidden]) .label')].map(function(e){return e.textContent}).join(',')+'|'+"
          "document.querySelector('#list .item[aria-selected=true]').dataset.section+'|'+"
          "[...document.querySelectorAll('.pane:not([hidden]) .row.matched .name')].map(function(e){return e.firstChild.textContent.trim()}).join(',')+'|'+"
          "document.getElementById('title').textContent+'|'+!document.getElementById('no-results').hidden})()");
}
void Click(const std::string& name, const std::string& selector) {
  Dom(name, "click:" + name,
      "(function(){var e=document.querySelector(" + Js(selector) + ");if(!e)return 'missing';e.click();return 'clicked'})()");
}
void Choose(const std::string& name, const std::string& selector, const std::string& value) {
  Dom(name, "choose:" + name,
      "(function(){var e=document.querySelector(" + Js(selector) + ");if(!e)return 'missing';e.value=" + Js(value) +
          ";e.dispatchEvent(new Event('change',{bubbles:true}));return e.value})()");
}
void Key(const std::string& name, const std::string& code, const std::string& key, bool ctrl, bool alt, bool shift) {
  Dom(name, "key:" + name,
      std::string("(function(){document.dispatchEvent(new KeyboardEvent('keydown',{code:") + Js(code) + ",key:" + Js(key) +
          ",ctrlKey:" + (ctrl ? "true" : "false") + ",altKey:" + (alt ? "true" : "false") + ",shiftKey:" + (shift ? "true" : "false") +
          ",bubbles:true,cancelable:true}));return 'sent'})()");
}
void Open(const std::string& how) {
  Do("open settings (" + how + ")",
     [how] {
       if (how == "ctrl+,") {
         M()->HandleStroke("ctrl+,");
       } else if (how == "command bar") {
         M()->BarRunCommand("settings.open");
       } else if (how == "storage") {
         M()->RunCommand("settings.storage");
       } else {
         core::ui_channel::Message m;
         m.kind = core::ui_channel::Kind::kSidebarAction;
         m.action = "settings.open";
         M()->SidebarAction(m);
       }
     },
     [] { return Card() && Card()->is_open() && Card()->page()->ready(); });
  Dom("drawn (" + how + ")", "drawn:" + how, Poll("document.querySelector('#card') && !document.querySelector('#card').hidden && document.querySelectorAll('#shortcuts li').length>50", "String(document.querySelectorAll('#shortcuts li').length>50)"));
}
void WaitSettings(const std::string& what, std::function<bool(const core::Settings&)> cond) {
  Wait(what, [cond] { return cond(S()); });
}

std::string StatusFor(const std::string& scope) {
  return "document.querySelector('.status[data-for=" + scope + "]').textContent";
}

int g_refused = 0;

}  // namespace

BIRCH_TEST_SCENARIO(settings) {
  if (platform::Env("BIRCH_SETTINGS_PHASE") == "relaunch") {
    // ---- a fresh profile with the copied settings.json and keybindings.json ----------------------------
    Then("persisted values", [] {
      const core::Settings& s = S();
      Expect("settings", "https-first off at launch", "no", YesNo(s.httpsFirst));
      Expect("settings", "tracking parameters off", "no", YesNo(s.stripTrackingParameters));
      Expect("settings", "hide cookie notices on at launch", "yes", YesNo(s.blockCookieNotices));
      Expect("settings", "search suggestions on at launch", "yes", YesNo(s.searchSuggestions));
      Expect("settings", "external links in mini window off at launch", "no", YesNo(s.externalLinksOpenInMiniWindow));
      Expect("settings", "sleep after 30 minutes", "30", std::to_string(static_cast<int>(s.sleepTabsAfterMinutes)));
      Expect("settings", "archive after 7 days", "168", std::to_string(static_cast<int>(s.archiveAfterHours)));
      Expect("settings", "remove history after 30 days", "30", std::to_string(static_cast<int>(s.removeHistoryAfterDays)));
      Expect("settings", "empty cache on quit", "yes", YesNo(s.emptyCacheOnQuit));
      Expect("settings", "recency off", "no", YesNo(s.controlTabUsesRecency));
      Expect("settings", "search engine name (the address's website, as on the Mac)", "search.birch.test", s.searchEngineName);
      Expect("settings", "search engine template", kEngineTemplate, s.searchEngineURL);
      Expect("settings", "hide delay", "0.5", std::to_string(s.sidebarHideDelay).substr(0, 3));
      Expect("settings", "update checks stay on", "yes", YesNo(s.checkForUpdates));
      Expect("settings", "default page zoom 110 %", "1.10", [&] { char b[16]; std::snprintf(b, sizeof b, "%.2f", s.defaultPageZoom); return std::string(b); }());
      Expect("settings", "minimum font size 12", "12", std::to_string(static_cast<int>(s.minimumFontSize)));
      Expect("settings", "no site keeps its own zoom", "0", std::to_string(app::Shell::Get().SiteZoomCount()));
      Expect("settings", "the remapped shortcut is registered", "yes", YesNo(M()->accelerator_strokes().count("ctrl+shift+j") > 0));
      Expect("settings", "the old default is not", "no", YesNo(M()->accelerator_strokes().count("ctrl+t") > 0));
    });
    // The navigation policy was applied at launch from the file: the plain http address loads directly.
    LoadStep("plain http with https-first off from the file", M, NoHttps("/page2.html"),
             [](const std::string& u) { return u == NoHttps("/page2.html"); });
    Then("loaded directly", [] { Expect("settings", "https-first off applied at launch", NoHttps("/page2.html"), Committed()); });
    LoadStep("the fonts page", M, Site("zoom-relaunch") + "/fonts.html", [](const std::string& u) { return EndsWith(u, "/fonts.html"); });
    Wait("the default zoom from the file is applied", [] { return ZoomIs(1.1); });
    EvalStep("the page at launch", M, "launchfonts",
             "window.devicePixelRatio.toFixed(2)+'|'+(document.getElementById('tiny').getBoundingClientRect().height>=12)");
    Then("display settings applied at launch", [] {
      Expect("settings", "the page shows 110 % and the 12 pt minimum from the file", "1.10|true", Value("launchfonts"));
    });
    Open("ctrl+,");
    Dom("page values", "values",
        "(function(){function c(s){return document.querySelector('[data-setting='+s+']')}"
        "return [c('httpsFirst').checked,c('stripTrackingParameters').checked,c('sleepTabsAfterMinutes').value,"
        "c('archiveAfterHours').value,c('removeHistoryAfterDays').value,c('emptyCacheOnQuit').checked,"
        "c('controlTabUsesRecency').checked,document.getElementById('engine-preset').selectedOptions[0].textContent,"
        "document.getElementById('engine-url').value,c('sidebarHideDelay').value,c('defaultPageZoom').value,c('minimumFontSize').value,"
        "c('blockCookieNotices').checked,c('searchSuggestions').checked,c('externalLinksOpenInMiniWindow').checked].join('|')})()");
    Dom("shortcut row", "row",
        "document.querySelector('li[data-command=\"tab.new\"] .keys').textContent+'|'+document.querySelector('li[data-command=\"tab.new\"]').dataset.custom");
    Then("page shows them", [] {
      Expect("settings", "the page shows every saved value",
             std::string("false|false|30|168|30|true|false|Custom…|") + kEngineTemplate + "|0.5|1.1|12|true|true|false", Value("values"));
      Expect("settings", "the page shows the saved shortcut", "Ctrl+Shift+J|true", Value("row"));
    });
    Page("memory");
    Sleep(600);
    Then("screenshot marker", [] { platform::Log("settings: shot relaunch"); });
    Sleep(4000);
    return;
  }

  // ---- opening ---------------------------------------------------------------------------------------------
  Open("ctrl+,");
  Dom("first look", "look",
      "(function(){var sel=document.querySelector('#list .item[aria-selected=true] .label');"
      "return document.getElementById('card').getAttribute('role')+'|'+(sel?sel.textContent:'none')+'|'+"
      "[...document.querySelectorAll('#list .item .label')].map(function(e){return e.textContent}).join(',')+'|'+"
      "document.getElementById('title').textContent+'|'+"
      "document.getElementById('website-permissions').children.length+'|'+document.getElementById('website-permissions').dataset.reserved})()");
  Then("check the first look", [] {
    Expect("settings", "Ctrl+, opens the card", "yes", YesNo(Card() && Card()->is_open()));
    Expect("settings", "a dialog on General; the Mac's ten pages in its order and names; an empty reserved permissions place",
           "dialog|General|General,Privacy & Security,Ad Blocking,Websites,Tabs,Sidebar,Memory & Storage,Extensions,Keyboard Shortcuts,Updates|General|0|website-permissions",
           Value("look"));
  });
  // Arrow keys move through the pages (the Mac's sidebar list).
  Dom("arrow down from General", "arrow",
      "(function(){document.getElementById('card').focus();document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowDown',bubbles:true,cancelable:true}));"
      "return document.querySelector('#list .item[aria-selected=true]').dataset.section+'|'+(document.activeElement.dataset.section||'none')+'|'+document.getElementById('title').textContent})()");
  Wait("the app heard the page change", [] { return Card() && Card()->section() == "privacy"; });
  Dom("arrow up again", "arrowup",
      "(function(){document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowUp',bubbles:true,cancelable:true}));"
      "return document.querySelector('#list .item[aria-selected=true]').dataset.section})()");
  Then("check the arrow keys", [] {
    Expect("settings", "ArrowDown selects and focuses Privacy & Security, and the header follows", "privacy|privacy|Privacy & Security", Value("arrow"));
    Expect("settings", "ArrowUp goes back to General", "general", Value("arrowup"));
  });
  // Search: the Mac's matching (every word, ignoring case and accents).
  Search("search for zoom", "zoom", "zoom");
  Search("search for two words with accents and capitals", "words", "Trâcking CÖDES");
  Search("search for nothing that exists", "nothing", "xyzzy");
  Dom("Esc in the search field clears it", "escsearch",
      "(function(){var f=document.getElementById('finder');f.focus();document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true,cancelable:true}));"
      "return f.value+'|'+document.querySelectorAll('#list .item:not([hidden])').length+'|'+document.getElementById('no-results').hidden})()");
  Then("check the search", [] {
    Expect("settings", "\"zoom\" leaves Websites and Keyboard Shortcuts, selects Websites and marks its two zoom rows",
           "Websites,Keyboard Shortcuts|websites|Default page zoom,Sites with their own zoom|Websites|false", Value("zoom"));
    Expect("settings", "every word must match, ignoring case and accents",
           "Privacy & Security|privacy|Remove tracking codes from links|Privacy & Security|false", Value("words"));
    Expect("settings", "no page matches: none listed, the page stays, No Results shows", "|privacy||Privacy & Security|true", Value("nothing"));
    Expect("settings", "Esc empties the field and every page is back; the card stays open", "|10|true", Value("escsearch"));
    Expect("settings", "...still open", "yes", YesNo(Card() && Card()->is_open()));
  });
  Page("general");
  Then("Ctrl+, again", [] { M()->HandleStroke("ctrl+,"); });
  Wait("Ctrl+, closes it", [] { return Card() && !Card()->is_open(); });
  Open("command bar");
  Key("Escape closes", "Escape", "Escape", false, false, false);
  Wait("Esc closes the card", [] { return Card() && !Card()->is_open(); });
  Open("sidebar menu action");
  UiEvalStep("the sidebar menu", [] { return M()->sidebar_page(); }, "menu",
             "(function(){var b=document.getElementById('open-settings');return (b?b.textContent:'none')+'|'+"
             "!!document.getElementById('settings-editor')+'|'+!!document.getElementById('sidebar-settings')})()");
  Then("check the sidebar menu", [] {
    Expect("settings", "the sidebar menu opened the card", "yes", YesNo(Card() && Card()->is_open()));
    Expect("settings", "its menu says Settings… and the old Sidebar Settings dialog is gone", "Settings…|false|false", Value("menu"));
  });

  // ---- HTTPS-first and tracking parameters -----------------------------------------------------------------
  Click("turn HTTPS-first off", "input[data-setting=httpsFirst]");
  WaitSettings("https-first is off", [](const core::Settings& s) { return !s.httpsFirst; });
  Then("check the file", [] { Expect("settings", "settings.json has https-first off", "no", YesNo(OnDisk().httpsFirst)); });
  LoadStep("upgradable http with https-first off", M, NoHttps("/page2.html"),
           [](const std::string& u) { return u == NoHttps("/page2.html"); });
  Then("loaded directly", [] {
    Expect("settings", "with https-first off the http address loads directly", NoHttps("/page2.html"), Committed());
  });
  Click("turn HTTPS-first on", "input[data-setting=httpsFirst]");
  WaitSettings("https-first is on", [](const core::Settings& s) { return s.httpsFirst; });
  LoadStep("upgradable http with https-first on", M, NoHttps("/page1.html"),
           [](const std::string& u) { return StartsWith(u, "aureo://insecure/"); });
  Then("upgraded", [] {
    Expect("settings", "with https-first on it is tried over https and Aureo's warning shows", "yes",
           YesNo(StartsWith(Committed(), "aureo://insecure/")));
    Expect("settings", "...and the file says on again", "yes", YesNo(OnDisk().httpsFirst));
  });
  Click("turn tracking parameters off", "input[data-setting=stripTrackingParameters]");
  WaitSettings("tracking parameters off", [](const core::Settings& s) { return !s.stripTrackingParameters; });
  Then("check tracking", [] { Expect("settings", "settings.json has tracking removal off", "no", YesNo(OnDisk().stripTrackingParameters)); });

  // ---- search engine -----------------------------------------------------------------------------------------
  Page("general");
  Dom("choose Custom… and type an address", "engine",
      std::string("(function(){var p=document.getElementById('engine-preset');p.value=String(p.options.length-1);"
                  "p.dispatchEvent(new Event('change',{bubbles:true}));var shown=!document.getElementById('engine-custom-row').hidden;"
                  "var u=document.getElementById('engine-url');u.value=") + Js(kEngineTemplate) +
          ";u.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));return String(shown)})()");
  WaitSettings("the engine changed", [](const core::Settings& s) { return s.searchEngineURL == kEngineTemplate; });
  Dom("status", "searchstatus", Poll(StatusFor("search") + "!==''", StatusFor("search")));
  Then("typed text now searches the new engine", [] {
    Expect("settings", "Custom… shows the address field", "true", Value("engine"));
    Expect("settings", "the page says Saved.", "Saved.", Value("searchstatus"));
    M()->SubmitAddress("hello world", false);
    Expect("settings", "typed text resolves to the new engine's address",
           core::SearchUrl(kEngineTemplate, "hello world"), M()->last_load_for_test());
    Expect("settings", "...with the website as its name and the template on disk", std::string("search.birch.test|") + kEngineTemplate,
           OnDisk().searchEngineName + "|" + OnDisk().searchEngineURL);
  });
  Dom("a template that is not https", "badengine",
      "(function(){var u=document.getElementById('engine-url');u.value='http://search.birch.test/?q=%s';"
      "u.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));return 'sent'})()");
  Dom("the refusal", "badstatus", Poll(StatusFor("search") + ".indexOf('https')>=0", StatusFor("search")));
  Then("check the refused template", [] {
    Expect("settings", "the page explains", "The address must start with https://", Value("badstatus"));
    Expect("settings", "the engine did not change", kEngineTemplate, S().searchEngineURL);
  });
  Dom("a template without %s and a hostile one sent through the channel", "badchannel",
      "new Promise(function(done){Birch.send('settings.search',{name:'X',template:'https://a.example/'});"
      "Birch.send('settings.search',{name:'X',template:'javascript:alert(1)//%s'});"
      "Birch.send('settings.search',{name:'X',template:'https://%s.example/'});setTimeout(function(){done('sent')},700)})");
  Then("check the channel", [] {
    Expect("settings", "the engine still did not change", kEngineTemplate, S().searchEngineURL);
    Expect("settings", "the name did not either", "search.birch.test", S().searchEngineName);
    g_refused = engine::UiStats().refused_message;
  });

  // ---- memory and storage --------------------------------------------------------------------------------------
  LoadStep("seed website data site a", M, Site("a") + "/storage?role=seta&nonce=s1",
           [](const std::string& u) { return Has(u, "/storage"); });
  Sleep(400);
  LoadStep("seed website data site b", M,
           std::string("http://siteb.example:") + HttpPort() + "/storage?role=setb&nonce=s2",
           [](const std::string& u) { return Has(u, "/storage"); });
  Sleep(400);
  Page("tabs");
  Choose("sleep after 30 minutes", "select[data-setting=sleepTabsAfterMinutes]", "30");
  Choose("archive after 7 days", "select[data-setting=archiveAfterHours]", "168");
  WaitSettings("sleep and archive changed", [](const core::Settings& s) { return s.sleepTabsAfterMinutes == 30 && s.archiveAfterHours == 168; });
  Page("memory");
  Then("check limits", [] {
    Expect("settings", "settings.json holds the sleep and archive limits", "30/168",
           std::to_string(static_cast<int>(OnDisk().sleepTabsAfterMinutes)) + "/" + std::to_string(static_cast<int>(OnDisk().archiveAfterHours)));
    // Old and new history entries; removal applies at once.
    app::library::SetClockForTest(core::NowSeconds() - 100 * 86400);
    app::library::RecordVisit("https://old.birch.test/", "Old");
    app::library::SetClockForTest(0);
    app::library::RecordVisit("https://new.birch.test/", "New");
    Expect("settings", "two pages in the history before", "yes",
           YesNo(app::library::History().Find("https://old.birch.test/") && app::library::History().Find("https://new.birch.test/")));
  });
  Choose("remove history after 30 days", "select[data-setting=removeHistoryAfterDays]", "30");
  WaitSettings("history limit changed", [](const core::Settings& s) { return s.removeHistoryAfterDays == 30; });
  Then("check history", [] {
    Expect("settings", "the old page was forgotten at once", "no", YesNo(app::library::History().Find("https://old.birch.test/") != nullptr));
    Expect("settings", "the recent page stays", "yes", YesNo(app::library::History().Find("https://new.birch.test/") != nullptr));
    M()->SettingsChanged();
  });
  Dom("the history row", "historyrow",
      Poll("document.getElementById('history-pages').textContent!==''", "document.getElementById('history-pages').textContent"));
  Then("check the history row", [] {
    Expect("settings", "Storage ▸ History counts the pages", std::to_string(app::library::History().Count()) +
           (app::library::History().Count() == 1 ? " page" : " pages"), Value("historyrow"));
  });
  Click("empty the cache", "#empty-cache");
  Dom("the cache row", "cacherow", Poll("document.getElementById('cache-status').textContent==='Emptied'", "document.getElementById('cache-status').textContent"));
  Then("check the cache row", [] { Expect("settings", "Storage ▸ Cache ▸ Empty empties it and says so", "Emptied", Value("cacherow")); });
  Click("empty the cache on quit", "input[data-setting=emptyCacheOnQuit]");
  WaitSettings("cache on quit", [](const core::Settings& s) { return s.emptyCacheOnQuit; });
  Then("check cache on quit", [] { Expect("settings", "settings.json holds it", "yes", YesNo(OnDisk().emptyCacheOnQuit)); });
  Dom("site data row count", "siterow",
      Poll("document.getElementById('site-data-count').textContent==='2 sites'",
           "document.getElementById('site-data-count').textContent"));
  Click("open Manage Website Data", "#open-manage");
  Dom("website data rows listed", "wdlist",
      Poll("document.querySelectorAll('#wd-rows li').length===2 && document.getElementById('wd-status').textContent==='2 websites'",
           "Array.from(document.querySelectorAll('#wd-rows li')).map(function(l){return l.dataset.site+':'+l.querySelector('.wd-stored').textContent}).join('|')+'|'+document.getElementById('wd-status').textContent"));
  Then("shot websitedata", [] { platform::Log("settings: shot websitedata"); });
  Sleep(900);
  Dom("search website data", "wdsearch",
      "(function(){var i=document.getElementById('wd-search');i.value='siteb';i.dispatchEvent(new Event('input',{bubbles:true}));"
      "var shown=Array.from(document.querySelectorAll('#wd-rows li')).map(function(l){return l.dataset.site}).join(',');"
      "var btn=document.getElementById('wd-remove-all').textContent;"
      "i.value='';i.dispatchEvent(new Event('input',{bubbles:true}));"
      "return shown+'|'+btn+'|'+document.getElementById('wd-remove-all').textContent})()");
  Click("select siteb.example", "#wd-rows li[data-site=\"siteb.example\"]");
  Click("remove selected site", "#wd-remove");
  Dom("after single site removal", "wdafter1",
      Poll("document.querySelectorAll('#wd-rows li').length===1 && document.getElementById('wd-status').textContent==='1 website'",
           "Array.from(document.querySelectorAll('#wd-rows li')).map(function(l){return l.dataset.site}).join(',')+'|'+document.getElementById('site-data-count').textContent"));
  Click("click Remove All", "#wd-remove-all");
  Dom("confirm Remove All", "wdconfirm",
      Poll("document.getElementById('wd-confirm').open",
           "document.getElementById('wd-confirm-title').textContent+'|'+document.getElementById('wd-confirm-info').textContent"));
  Click("confirm removal", "#wd-confirm-run");
  Dom("after Remove All", "wdafterall",
      Poll("document.querySelectorAll('#wd-rows li').length===0 && document.getElementById('wd-status').textContent==='No website data'",
           "document.getElementById('wd-status').textContent+'|'+document.getElementById('site-data-count').textContent"));
  Click("close Manage Website Data", "#wd-done");
  Wait("Manage Website Data closed", [] { return Card() && Card()->is_open(); });
  Dom("website data dialog closed", "wdclosed",
      Poll("!document.getElementById('website-data').open", "String(!document.getElementById('website-data').open)"));
  Then("test data.manage command", [] {
    Card()->Close(false);
    Expect("settings", "data.manage runs", "yes", YesNo(M()->RunCommand("data.manage")));
  });
  Dom("data.manage opened Settings and Website Data", "wdmanage",
      Poll("document.getElementById('website-data').open && document.querySelector('#list .item[aria-selected=true]')?.dataset.section==='memory'",
           "String(document.getElementById('website-data').open)"));
  Click("close Manage Website Data after data.manage", "#wd-done");
  Dom("website data closed after data.manage", "wdclosed2",
      Poll("!document.getElementById('website-data').open", "String(!document.getElementById('website-data').open)"));
  Then("check website data UI", [] {
    Expect("settings", "Storage ▸ Cookies and site data counts 2 sites", "2 sites", Value("siterow"));
    Expect("settings", "Manage Website Data lists both sites with kinds",
           "yes", YesNo(Has(Value("wdlist"), "birch.test:Cookies") &&
                        Has(Value("wdlist"), "siteb.example:Cookies") &&
                        Has(Value("wdlist"), "2 websites")));
    Expect("settings", "Manage Website Data search filters and toggles Remove All Shown",
           "siteb.example|Remove All Shown|Remove All", Value("wdsearch"));
    Expect("settings", "removing one site leaves the other", "birch.test|1 site", Value("wdafter1"));
    Expect("settings", "Remove All confirmation shows Mac wording",
           "Remove data stored by all websites?|You will be signed out of them, and their saved data and cached files are erased. History is not affected.",
           Value("wdconfirm"));
    Expect("settings", "Remove All empties the list", "No website data|0 sites", Value("wdafterall"));
    Expect("settings", "data.manage opens Memory & Storage and Website Data", "true|true|true",
           Value("wdclosed") + "|" + Value("wdmanage") + "|" + Value("wdclosed2"));
  });
  Click("Free Up Memory", "#free-memory");
  Dom("the result line", "freed", Poll("document.getElementById('freed').textContent.indexOf('sleep')>=0", "document.getElementById('freed').textContent"));
  Then("check the result", [] {
    Expect("settings", "the result line says what happened", "No background tabs to put to sleep", Value("freed"));
    Expect("settings", "...and the card keeps it", "No background tabs to put to sleep", Card()->freed());
  });

  // ---- tabs and sidebar ----------------------------------------------------------------------------------------------
  Page("tabs");
  Click("recency off", "input[data-setting=controlTabUsesRecency]");
  WaitSettings("recency off", [](const core::Settings& s) { return !s.controlTabUsesRecency; });
  Page("sidebar");
  Dom("slide the hide delay", "slider",
      "(function(){var r=document.querySelector('[data-setting=sidebarHideDelay]');r.value='0.5';r.dispatchEvent(new Event('input',{bubbles:true}));"
      "r.dispatchEvent(new Event('change',{bubbles:true}));return document.querySelector('output[data-for=sidebarHideDelay]').textContent})()");
  Dom("slide the reveal width", "slider2",
      "(function(){var r=document.querySelector('[data-setting=sidebarHoverEdgeWidth]');r.value='20';"
      "r.dispatchEvent(new Event('change',{bubbles:true}));return r.value})()");
  Click("reveal only in the active window", "input[data-setting=sidebarHoverWhenInactive]");
  WaitSettings("sidebar values", [](const core::Settings& s) { return s.sidebarHideDelay == 0.5 && s.sidebarHoverEdgeWidth == 20 && !s.sidebarHoverWhenInactive; });
  Then("check tabs and sidebar", [] {
    Expect("settings", "the readout follows the slider", "0.50 s", Value("slider"));
    Expect("settings", "settings.json holds recency off and the sidebar values", "no/0.5/20/no",
           std::string(OnDisk().controlTabUsesRecency ? "yes" : "no") + "/" + std::to_string(OnDisk().sidebarHideDelay).substr(0, 3) + "/" +
               std::to_string(static_cast<int>(OnDisk().sidebarHoverEdgeWidth)) + "/" + (OnDisk().sidebarHoverWhenInactive ? "yes" : "no"));
  });

  // ---- Websites: default zoom, a site's own zoom, Ctrl+0, Reset All, minimum font size -----------------------------------
  LoadStep("a page to zoom", M, Site("zoom-a") + "/fonts.html", [](const std::string& u) { return EndsWith(u, "/fonts.html"); });
  EvalStep("the page before", M, "before",
           "String(window.devicePixelRatio)+'|'+Math.round(document.getElementById('tiny').getBoundingClientRect().height)");
  Then("check the page before", [] {
    Expect("settings", "the page starts at 100 % with its 6 px text small", "yes",
           YesNo(ZoomIs(1) && StartsWith(Value("before"), "1|") && std::atoi(Value("before").substr(2).c_str()) < 10));
  });
  Page("websites");
  Choose("default page zoom 125 %", "select[data-setting=defaultPageZoom]", "1.25");
  WaitSettings("the default zoom is 1.25", [](const core::Settings& s) { return std::fabs(s.defaultPageZoom - 1.25) < 1e-9; });
  Wait("the open page follows at once", [] { return ZoomIs(1.25); });
  EvalStep("the page's own view of it", M, "dpr125", "window.devicePixelRatio.toFixed(2)");
  Then("check the default zoom", [] {
    Expect("settings", "the open page shows 125 % (Chromium's zoom and the page's devicePixelRatio)", "1.25", Value("dpr125"));
    Expect("settings", "settings.json holds it", "yes", YesNo(std::fabs(OnDisk().defaultPageZoom - 1.25) < 1e-9));
    Expect("settings", "no site has a zoom of its own yet", "0", std::to_string(app::Shell::Get().SiteZoomCount()));
    Expect("settings", "Chromium keeps no per-host zoom list of its own", "{}", engine::ChromiumHostZoomsForTest());
  });
  Then("Ctrl+= on the page", [] { M()->HandleStroke("ctrl+="); });
  Wait("the site zooms in by the Mac's step", [] { return ZoomIs(1.375); });
  Dom("the Websites page counts it", "zoomcount",
      Poll("document.getElementById('zoom-count').textContent.indexOf('1 site')===0",
           "document.getElementById('zoom-count').textContent+'|'+document.getElementById('zoom-reset').disabled"));
  Then("check the site's own zoom", [] {
    Expect("settings", "Ctrl+= runs Zoom In", "view.zoomIn", M()->last_command());
    Expect("settings", "zoom.json keeps the site's level", "yes", YesNo(Has(ZoomFile(), "\"zoom-a.birch.test\": 1.375")));
    Expect("settings", "Settings counts one site and Reset All is enabled", "1 site keeps its own zoom level.|false", Value("zoomcount"));
  });
  LoadStep("another site", M, Site("zoom-b") + "/fonts.html", [](const std::string& u) { return Has(u, "zoom-b.birch.test") && EndsWith(u, "/fonts.html"); });
  Wait("another site uses the default", [] { return ZoomIs(1.25); });
  Then("check Chromium's list", [] {
    Expect("settings", "visiting a site at the default leaves nothing in Chromium's per-host list", "no",
           YesNo(Has(engine::ChromiumHostZoomsForTest(), "zoom-b")));
  });
  LoadStep("back to the zoomed site", M, Site("zoom-a") + "/fonts.html", [](const std::string& u) { return Has(u, "zoom-a.birch.test"); });
  Wait("it keeps its own level", [] { return ZoomIs(1.375); });
  Then("Ctrl+0 on the page", [] { M()->HandleStroke("ctrl+0"); });
  Wait("Ctrl+0 returns to the default zoom", [] { return ZoomIs(1.25); });
  Then("check Ctrl+0", [] {
    Expect("settings", "Ctrl+0 runs Actual Size", "view.zoomReset", M()->last_command());
    Expect("settings", "...and the site is forgotten", "0|no", std::to_string(app::Shell::Get().SiteZoomCount()) + "|" + YesNo(Has(ZoomFile(), "zoom-a")));
  });
  Then("Ctrl+- on the page", [] { M()->HandleStroke("ctrl+-"); });
  Wait("the site zooms out", [] { return std::fabs(PageZoom() - 1.25 / 1.1) < 0.005; });
  Wait("Settings shows one site again", [] { return app::Shell::Get().SiteZoomCount() == 1; });
  Click("Reset All", "#zoom-reset");
  Wait("Reset All puts the page back to the default", [] { return ZoomIs(1.25); });
  Dom("the count after Reset All", "zoomreset",
      Poll("document.getElementById('zoom-count').textContent.indexOf('Every')===0",
           "document.getElementById('zoom-count').textContent+'|'+document.getElementById('zoom-reset').disabled"));
  Then("check Reset All", [] {
    Expect("settings", "every site is forgotten (zoom.json, Chromium's list) and the button is off", "0|yes|{}|Every site uses the default zoom.|true",
           std::to_string(app::Shell::Get().SiteZoomCount()) + "|" + YesNo(!Has(ZoomFile(), "birch.test")) + "|" +
               engine::ChromiumHostZoomsForTest() + "|" + Value("zoomreset"));
  });
  // The minimum font size reaches the open page without a reload.
  Choose("minimum font size 16 pt", "select[data-setting=minimumFontSize]", "16");
  WaitSettings("the minimum font size is 16", [](const core::Settings& s) { return s.minimumFontSize == 16; });
  EvalStep("the open page's small text", M, "fontafter",
           "new Promise(function(done){var n=0;(function go(){var h=document.getElementById('tiny').getBoundingClientRect().height;"
           "if(h<16&&n++<50){setTimeout(go,100);return}done(String(Math.round(h)>=16))})()})");
  Then("check the minimum font size", [] {
    Expect("settings", "6 px text on the open page is drawn at least 16 px tall now", "true", Value("fontafter"));
    Expect("settings", "settings.json holds it", "16", std::to_string(static_cast<int>(OnDisk().minimumFontSize)));
  });
  // Link Previews: the Mac's menu is two settings; its exclusions are one site at a time.
  Choose("previews from pinned tabs only", "#preview-mode", "1");
  WaitSettings("pinned only", [](const core::Settings& s) { return !s.peekLinksFromAllTabs && s.peekLinksFromPinnedTabs; });
  Choose("no previews", "#preview-mode", "2");
  WaitSettings("never", [](const core::Settings& s) { return !s.peekLinksFromAllTabs && !s.peekLinksFromPinnedTabs; });
  Dom("the exclusions hide with Never", "exclhidden", "String(document.getElementById('excluded-row').hidden)");
  Choose("previews from every tab", "#preview-mode", "0");
  WaitSettings("every tab", [](const core::Settings& s) { return s.peekLinksFromAllTabs && s.peekLinksFromPinnedTabs; });
  Dom("add an excluded site", "excladd",
      "(function(){var i=document.getElementById('excluded-add');i.value='Example.org';"
      "i.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));return 'sent'})()");
  WaitSettings("the site was added", [](const core::Settings& s) {
    return std::find(s.peekExcludedSites.begin(), s.peekExcludedSites.end(), "example.org") != s.peekExcludedSites.end();
  });
  Click("remove google", "#excluded li[data-site=google] button");
  WaitSettings("google was removed", [](const core::Settings& s) {
    return std::find(s.peekExcludedSites.begin(), s.peekExcludedSites.end(), "google") == s.peekExcludedSites.end();
  });
  Then("check Link Previews", [] {
    Expect("settings", "Never hides the exclusions", "true", Value("exclhidden"));
    const core::StringList excluded = OnDisk().peekExcludedSites;
    auto listed = [&](const char* site) { return std::find(excluded.begin(), excluded.end(), site) != excluded.end(); };
    Expect("settings", "settings.json has example.org and no google", "yes|no",
           YesNo(listed("example.org")) + "|" + YesNo(listed("google")));
    g_refused = engine::UiStats().refused_message;
  });
  Dom("forged list messages", "forgedlist",
      "new Promise(function(done){Birch.send('settings.list.add',{list:'searchEngineURL',site:'a.example'});"
      "Birch.send('settings.list.add',{list:'peekExcludedSites',site:'https://a.example/'});"
      "Birch.send('settings.list.remove',{list:'peekExcludedSites',site:'../x'});"
      "Birch.send('settings.zoom.resetall',{site:'a.example'});setTimeout(function(){done('sent')},700)})");
  Then("check forged list messages", [] {
    Expect("settings", "four forged list and zoom messages are refused", "4", std::to_string(engine::UiStats().refused_message - g_refused));
  });
  // Websites ▸ Pop-ups allowed on: the same list messages, saved to settings.json.
  Dom("add a pop-up site", "popadd",
      "(function(){var i=document.getElementById('popups-add');i.value='Popups.Example.org';"
      "i.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));return 'sent'})()");
  WaitSettings("the pop-up site was added", [](const core::Settings& s) {
    return std::find(s.popupAllowedSites.begin(), s.popupAllowedSites.end(), "popups.example.org") != s.popupAllowedSites.end();
  });
  Dom("the pop-up list shows it", "poplist",
      Poll("document.querySelectorAll('#popups-allowed li').length==1",
           "Array.from(document.querySelectorAll('#popups-allowed li')).map(function(l){return l.dataset.site}).join(',')"));
  Click("remove the pop-up site", "#popups-allowed li[data-site=\"popups.example.org\"] button");
  WaitSettings("the pop-up site was removed", [](const core::Settings& s) { return s.popupAllowedSites.empty(); });
  Then("check the pop-up list", [] {
    Expect("settings", "the page listed the pop-up site (lower case)", "popups.example.org", Value("poplist"));
    Expect("settings", "settings.json has no pop-up site after the removal", "0", std::to_string(OnDisk().popupAllowedSites.size()));
  });
  // The values the relaunch reads: 110 % and 12 pt.
  Choose("default page zoom 110 %", "select[data-setting=defaultPageZoom]", "1.1");
  Choose("minimum font size 12 pt", "select[data-setting=minimumFontSize]", "12");
  WaitSettings("110 % and 12 pt", [](const core::Settings& s) { return std::fabs(s.defaultPageZoom - 1.1) < 1e-9 && s.minimumFontSize == 12; });
  Wait("the open page follows to 110 %", [] { return ZoomIs(1.1); });

  // ---- sites with blocking off ------------------------------------------------------------------------------------------
  Page("blocking");
  Then("two sites with blocking off", [] {
    std::string key;
    app::site_controls::SetOff("one-blocked.example", true, false, &key);
    app::site_controls::SetOff("two-blocked.example", true, false, &key);
    M()->SettingsChanged();
  });
  Dom("the list", "blocked",
      Poll("document.querySelectorAll('#blocked li').length==2",
           "Array.from(document.querySelectorAll('#blocked li')).map(function(l){return l.dataset.site}).join(',')"));
  Click("remove the first", "#blocked li[data-site=\"one-blocked.example\"] button");
  Wait("the first is back to blocking", [] { return S().blockingDisabledSites.size() == 1; });
  Dom("the list after", "blocked2",
      Poll("document.querySelectorAll('#blocked li').length==1", "Array.from(document.querySelectorAll('#blocked li')).map(function(l){return l.dataset.site}).join(',')"));
  Then("check the list", [] {
    Expect("settings", "both sites listed", "one-blocked.example,two-blocked.example", Value("blocked"));
    Expect("settings", "Remove puts blocking back on for that site only", "two-blocked.example", Value("blocked2"));
    Expect("settings", "settings.json agrees", "two-blocked.example",
           OnDisk().blockingDisabledSites.size() == 1 ? OnDisk().blockingDisabledSites[0] : std::string("x"));
    std::string key;
    app::site_controls::SetOff("two-blocked.example", false, false, &key);
    M()->SettingsChanged();
  });
  Dom("a made-up site sent through the channel", "madeup",
      "new Promise(function(done){Birch.send('settings.blocked.remove',{site:'never-listed.example'});"
      "Birch.send('settings.blocked.remove',{site:'https://a.example/x'});setTimeout(function(){done('sent')},500)})");

  // ---- Ad Blocking: the fields, the switches and the YouTube choices ------------------------------------------------
  Dom("type two sites in the fields", "blockadd",
      "(function(){function put(id,t){var e=document.getElementById(id);e.focus();e.value=t;"
      "e.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}))}"
      "put('blocked-add','Typed.example.org');put('scripts-add','noscript.example, google');return 'sent'})()");
  Wait("the sites were saved", [] {
    return S().blockingDisabledSites.size() == 1 && S().scriptsBlockedSites.size() == 2;
  });
  Dom("a field refuses an address", "blockbad",
      "(function(){var e=document.getElementById('scripts-add');e.value='https://a.example/x';"
      "e.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));"
      "return document.querySelector('.status[data-for=scriptsBlockedSites]').textContent})()");
  Dom("the scripts list", "scriptlist",
      Poll("document.querySelectorAll('#scripts-blocked li').length==2",
           "Array.from(document.querySelectorAll('#scripts-blocked li')).map(function(l){return l.dataset.site}).join(',')"));
  Click("Hide Shorts on", "input[data-setting=youtubeHideShorts]");
  Click("Hide suggested videos on", "input[data-setting=youtubeHideSuggested]");
  Click("keep playing off", "input[data-setting=youtubeKeepPlaying]");
  WaitSettings("the YouTube choices", [](const core::Settings& s) {
    return s.youtubeHideShorts && s.youtubeHideSuggested && !s.youtubeKeepPlaying;
  });
  Then("check Ad Blocking", [] {
    Expect("settings", "a typed site is saved exactly as named", "typed.example.org",
           OnDisk().blockingDisabledSites.size() == 1 ? OnDisk().blockingDisabledSites[0] : std::string("x"));
    Expect("settings", "the scripts list shows both names", "noscript.example,google", Value("scriptlist"));
    Expect("settings", "an address is refused with a reason", "yes",
           YesNo(Value("blockbad").find("is not a site name") != std::string::npos));
    Expect("settings", "a site with scripts off never became a blocking exception", "1",
           std::to_string(OnDisk().blockingDisabledSites.size()));
  });
  Click("remove the typed site", "#blocked li button");
  Click("remove a scripts site", "#scripts-blocked li[data-site=google] button");
  Wait("both were removed", [] { return S().blockingDisabledSites.empty() && S().scriptsBlockedSites.size() == 1; });
  Click("remove the other scripts site", "#scripts-blocked li button");
  Click("Hide Shorts off again", "input[data-setting=youtubeHideShorts]");
  Click("Hide suggested videos off again", "input[data-setting=youtubeHideSuggested]");
  Click("keep playing on again", "input[data-setting=youtubeKeepPlaying]");
  WaitSettings("all as before", [](const core::Settings& s) {
    return !s.youtubeHideShorts && !s.youtubeHideSuggested && s.youtubeKeepPlaying && s.scriptsBlockedSites.empty();
  });

  // ---- shortcuts -----------------------------------------------------------------------------------------------------------
  Page("shortcuts");
  Dom("the list of commands", "cmds",
      "document.querySelectorAll('#shortcuts li').length+'|'+document.querySelector('li[data-command=\"tab.new\"] .keys').textContent+'|'+"
      "document.querySelector('li[data-command=\"tab.cycleNext\"] .keys').textContent+'|'+document.querySelector('li[data-command=\"tab.new\"]').dataset.custom");
  Then("check the list of commands", [] {
    Expect("settings", "every command is listed with its binding (94 commands)", "94|Ctrl+T|Ctrl+Tab|false", Value("cmds"));
    platform::Log("settings: shot shortcuts");
  });
  Record("record a new shortcut for New Tab", "tab.new");
  Wait("recording started with the accelerators off", [] { return Card() && Card()->recording() && M()->accelerator_strokes().empty(); });
  Dom("the key cap waits", "waiting",
      "document.querySelector('#shortcuts li[data-command=\"tab.new\"] .keys').textContent+'|'+document.querySelector('#shortcuts li[data-command=\"tab.new\"]').classList.contains('recording')");
  Then("check the waiting key cap", [] { Expect("settings", "the row's key cap says Press keys…", "Press keys…|true", Value("waiting")); });
  Key("press Ctrl+Shift+J", "KeyJ", "J", true, false, true);
  Wait("the shortcut was saved", [] { return Has(KeysFile(), "ctrl+shift+j"); });
  Wait("the accelerators are back", [] { return !M()->accelerator_strokes().empty() && !Card()->recording(); });
  Then("check the remap", [] {
    Expect("settings", "keybindings.json holds the new stroke and switches the old default off", "yes",
           YesNo(Has(KeysFile(), "\"ctrl+shift+j\": \"tab.new\"") && Has(KeysFile(), "\"ctrl+t\": null")));
    Expect("settings", "the new stroke is registered at once", "yes", YesNo(M()->accelerator_strokes().count("ctrl+shift+j") > 0));
    Expect("settings", "the old default is not", "no", YesNo(M()->accelerator_strokes().count("ctrl+t") > 0));
    M()->HandleStroke("ctrl+shift+j");
    Expect("settings", "the new stroke runs New Tab", "tab.new", M()->last_command());
    Expect("settings", "the old stroke does nothing", "no", YesNo(M()->HandleStroke("ctrl+t")));
  });
  Wait("the new tab bar is up", [] { return M()->command_bar_mode() == "new"; });
  Then("close the bar", [] { M()->CloseCommandBar(true); });
  Dom("the row now", "rowafter",
      Poll("document.querySelector('li[data-command=\"tab.new\"]').dataset.custom==='true'",
           "document.querySelector('li[data-command=\"tab.new\"] .keys').textContent+'|'+document.querySelector('li[data-command=\"tab.new\"]').dataset.custom"));
  Then("check the row", [] { Expect("settings", "the row shows the new binding and can be reset", "Ctrl+Shift+J|true", Value("rowafter")); });

  // Conflicts and reserved keys are refused and change nothing.
  static std::string keys_before;
  Then("note the file", [] { keys_before = KeysFile(); });
  Record("record for Close Tab", "tab.close");
  Wait("recording", [] { return Card()->recording(); });
  Key("press Ctrl+Shift+J again", "KeyJ", "J", true, false, true);
  Dom("the conflict", "conflict", Poll(StatusFor("shortcuts") + "!==''", StatusFor("shortcuts")));
  Then("check the conflict", [] {
    Expect("settings", "a stroke another command has is refused, naming it", "Ctrl+Shift+J is already used by New Tab.", Value("conflict"));
    Expect("settings", "keybindings.json is unchanged", "yes", YesNo(KeysFile() == keys_before));
    Expect("settings", "the accelerators are back", "yes", YesNo(!M()->accelerator_strokes().empty()));
  });
  Record("record for Close Tab again", "tab.close");
  Wait("recording again", [] { return Card()->recording(); });
  Key("press Ctrl+C", "KeyC", "c", true, false, false);
  Dom("reserved", "reserved", Poll(StatusFor("shortcuts") + ".indexOf('kept')>=0", StatusFor("shortcuts")));
  Record("record for Close Tab, bare key", "tab.close");
  Wait("recording a bare key", [] { return Card()->recording(); });
  Key("press J alone", "KeyJ", "j", false, false, false);
  Dom("no modifier", "nomod", Poll(StatusFor("shortcuts") + ".indexOf('needs Ctrl')>=0", StatusFor("shortcuts")));
  Record("record then Escape", "tab.close");
  Wait("recording, to cancel", [] { return Card()->recording(); });
  Key("press Escape", "Escape", "Escape", false, false, false);
  Wait("Escape cancelled the recording", [] { return !Card()->recording() && !M()->accelerator_strokes().empty(); });
  Then("check reserved keys", [] {
    Expect("settings", "Ctrl+C is reserved", "yes", YesNo(Value("reserved").find("kept") != std::string::npos));
    Expect("settings", "a key without Ctrl or Alt is refused", "yes", YesNo(Value("nomod").find("needs Ctrl or Alt") != std::string::npos));
    Expect("settings", "Escape only cancels; the card is still open", "yes", YesNo(Card()->is_open()));
    Expect("settings", "none of that changed keybindings.json", "yes", YesNo(KeysFile() == keys_before));
  });
  // The page's recorder maps the Super key to cmd, which the app refuses.
  Record("record once more", "tab.close");
  Wait("recording for Super", [] { return Card()->recording(); });
  Dom("press Super+J", "supersend",
      "(function(){document.dispatchEvent(new KeyboardEvent('keydown',{code:'KeyJ',key:'j',metaKey:true,bubbles:true,cancelable:true}));return 'sent'})()");
  Dom("the Super refusal", "superstatus", Poll(StatusFor("shortcuts") + ".indexOf('Super')>=0", StatusFor("shortcuts")));
  Then("check Super", [] {
    Expect("settings", "the Super key is refused", "The Super (Windows) key cannot be used.", Value("superstatus"));
    Expect("settings", "keybindings.json is still unchanged", "yes", YesNo(KeysFile() == keys_before));
  });
  // A command can lose its shortcut (x), and a message with a made-up command or stroke is refused.
  ShortcutButton("remove the shortcut of Reopen Closed Tab", "tab.reopen", "shortcut-remove");
  Wait("it was written", [] { return Has(KeysFile(), "\"ctrl+shift+t\": null"); });
  Then("check removal", [] {
    Expect("settings", "the shortcut is gone from the table at once", "no", YesNo(M()->accelerator_strokes().count("ctrl+shift+t") > 0));
    g_refused = engine::UiStats().refused_message;
  });
  Dom("forged shortcut messages", "forged",
      "new Promise(function(done){Birch.send('shortcut.set',{command:'tab.explode',stroke:'ctrl+j'});"
      "Birch.send('shortcut.set',{command:'tab.close',stroke:'https://a.example/'});"
      "Birch.send('shortcut.set',{command:'tab.close',stroke:'ctrl+k ctrl+j'});"
      "Birch.send('shortcut.set',{command:'../../etc/passwd',stroke:'ctrl+j'});setTimeout(function(){done('sent')},700)})");
  Then("check forged shortcuts", [] {
    Expect("settings", "four forged shortcut messages are refused by the channel", "4", std::to_string(engine::UiStats().refused_message - g_refused));
    Expect("settings", "keybindings.json did not gain them", "no", YesNo(Has(KeysFile(), "tab.explode") || Has(KeysFile(), "etc/passwd")));
  });
  // The same stroke can be given to another command once the first let it go (conflict then success).
  ShortcutButton("reset Reopen Closed Tab", "tab.reopen", "shortcut-reset");
  Wait("reset written", [] { return !Has(KeysFile(), "ctrl+shift+t"); });
  Then("check reset one", [] {
    Expect("settings", "the default is back after Reset", "yes", YesNo(M()->accelerator_strokes().count("ctrl+shift+t") > 0));
    Expect("settings", "the remap of New Tab is still there", "yes", YesNo(Has(KeysFile(), "\"ctrl+shift+j\": \"tab.new\"")));
  });
  ShortcutButton("reset New Tab", "tab.new", "shortcut-reset");
  Wait("New Tab is back", [] { return M()->accelerator_strokes().count("ctrl+t") > 0; });
  Then("check reset New Tab", [] {
    Expect("settings", "Ctrl+T is back", "yes", YesNo(M()->accelerator_strokes().count("ctrl+t") > 0));
    Expect("settings", "Ctrl+Shift+J is gone", "no", YesNo(M()->accelerator_strokes().count("ctrl+shift+j") > 0));
    Expect("settings", "keybindings.json is an empty object", "{}", [] { std::string t = KeysFile(); while (!t.empty() && (t.back() == '\n' || t.back() == ' ')) t.pop_back(); return t; }());
  });
  // Reset all after two changes; this run ends with Ctrl+Shift+J on New Tab for the relaunch check.
  Record("record for Close Tab, to reset all", "tab.close");
  Wait("recording to reset all", [] { return Card()->recording(); });
  Key("press Ctrl+Alt+K", "KeyK", "k", true, true, false);
  Wait("Close Tab remapped", [] { return Has(KeysFile(), "ctrl+alt+k"); });
  Click("Reset All", "#shortcuts-reset-all");
  Wait("all reset", [] { return !Has(KeysFile(), "ctrl+alt+k"); });
  Then("check reset all", [] {
    Expect("settings", "Reset All puts the defaults back", "yes", YesNo(M()->accelerator_strokes().count("ctrl+w") > 0 && M()->accelerator_strokes().count("ctrl+alt+k") == 0));
  });
  Record("record the final remap", "tab.new");
  Wait("recording the final remap", [] { return Card()->recording(); });
  Key("press Ctrl+Shift+J for the relaunch check", "KeyJ", "J", true, false, true);
  Wait("final remap saved", [] { return Has(KeysFile(), "ctrl+shift+j"); });

  // ---- invalid values through the channel --------------------------------------------------------------------------
  Then("note refusals", [] { g_refused = engine::UiStats().refused_message; });
  Dom("bad values", "bad",
      "new Promise(function(done){Birch.send('settings.number',{setting:'sleepTabsAfterMinutes',value:-5});"
      "Birch.send('settings.number',{setting:'archiveAfterHours',value:100000});"
      "Birch.send('settings.number',{setting:'sidebarHideDelay',value:99});"
      "Birch.send('settings.number',{setting:'sleepTabsAfterMinutes',value:'30'});"
      "Birch.send('settings.number',{setting:'settingsVersion',value:3});"
      "Birch.send('settings.bool',{setting:'blockAds',enabled:false});"
      "Birch.send('settings.bool',{setting:'httpsFirst',enabled:'no'});"
      "Birch.send('settings.bool',{setting:'httpsFirst',enabled:true,path:'/tmp/x'});"
      "Birch.send('websitedata.remove',{site:'https://a.example/'});"
      "Birch.send('websitedata.list',{site:'a.example'});"
      "Birch.send('settings.section',{section:'../../x'});setTimeout(function(){done('sent')},900)})");
  Then("check the refusals", [] {
    Expect("settings", "eleven bad messages were refused by the channel", "11", std::to_string(engine::UiStats().refused_message - g_refused));
    Expect("settings", "no limit changed", "30/168/true",
           std::to_string(static_cast<int>(S().sleepTabsAfterMinutes)) + "/" + std::to_string(static_cast<int>(S().archiveAfterHours)) + "/" +
               (S().blockAds ? "true" : "false"));
    Expect("settings", "https-first is still on", "yes", YesNo(S().httpsFirst));
    Expect("settings", "the hide delay is still 0.5", "0.5", std::to_string(S().sidebarHideDelay).substr(0, 3));
  });
  // ---- Default browser, Search suggestions, External links, and Hide cookie notices ----
  Page("general");
  Dom("default browser row", "defbrowser",
      "(!document.getElementById('default-browser-row').hidden)+'|'+document.getElementById('default-browser-status').textContent");
  Click("click Make Default", "#make-default");
  Click("turn Search suggestions on", "input[data-setting=searchSuggestions]");
  Click("turn external links mini window off", "input[data-setting=externalLinksOpenInMiniWindow]");
  WaitSettings("searchSuggestions and externalLinks changed", [](const core::Settings& s) {
    return s.searchSuggestions && !s.externalLinksOpenInMiniWindow;
  });
  Page("privacy");
  Click("turn Hide cookie notices on", "input[data-setting=blockCookieNotices]");
  WaitSettings("blockCookieNotices changed", [](const core::Settings& s) { return s.blockCookieNotices; });
  Then("check General and Cookie notice switches", [] {
    Expect("settings", "Default browser row is shown with status", "yes",
           YesNo(StartsWith(Value("defbrowser"), "true|") && Value("defbrowser").size() > 5));
    Expect("settings", "settings.json saved searchSuggestions, externalLinksOpenInMiniWindow, blockCookieNotices",
           "yes|no|yes",
           YesNo(OnDisk().searchSuggestions) + "|" +
               YesNo(OnDisk().externalLinksOpenInMiniWindow) + "|" +
               YesNo(OnDisk().blockCookieNotices));
  });

  // The final state the relaunch check reads: https-first off, strip off (already), the engine, limits.
  Page("privacy");
  Click("turn HTTPS-first off for good", "input[data-setting=httpsFirst]");
  WaitSettings("https-first off", [](const core::Settings& s) { return !s.httpsFirst; });
  // ---- screenshots: every page in light and dark, and the search ------------------------------------------------------
  // The harness captures the screen at each "settings: shot <name>" line.
  static const char* kPages[] = {"general", "blocking", "privacy", "websites", "tabs", "sidebar", "memory", "extensions", "shortcuts", "updates"};
  for (const char* look : {"light", "dark"}) {
    if (std::string(look) == "dark") {
      Then("a dark space", [] {
        // The sidebar's own Space editor message: one dark colour.
        core::ui_channel::Message edit;
        edit.kind = core::ui_channel::Kind::kSidebarAction;
        edit.action = "space.edit";
        edit.id = M()->store().CurrentSpace(M()->session()).id;
        edit.extra = "{\"colors\":[\"#26252b\"]}";
        M()->SidebarAction(edit);
        M()->SettingsChanged();
      });
      Sleep(800);
    }
    for (const char* page : kPages) {
      Page(page);
      Sleep(900);
      Then(std::string("shot ") + page + " " + look, [page, look] { platform::Log(std::string("settings: shot ") + page + "-" + look); });
      Sleep(1600);
    }
    Search(std::string("search zoom (") + look + ")", std::string("shotsearch-") + look, "zoom");
    Sleep(900);
    Then(std::string("shot search ") + look, [look] { platform::Log(std::string("settings: shot search-") + look); });
    Sleep(1600);
    Search(std::string("clear the search (") + look + ")", std::string("shotclear-") + look, "");
  }
  Dom("the dark look", "darklook", "String(document.documentElement.classList.contains('dark'))");
  Then("check the dark look", [] { Expect("settings", "a dark space gives Settings its dark look", "true", Value("darklook")); });

  // ---- a private window has no settings ---------------------------------------------------------------------------------
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  Do("open a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window() && priv->get()->sidebar_page() && priv->get()->sidebar_page()->ready(); }, 15000);
  UiEvalStep("the private menu", [priv] { return priv->get()->sidebar_page(); }, "privmenu",
             "new Promise(function(done){var n=0;(function go(){var b=document.getElementById('open-settings');"
             "if(b&&b.hidden||n++>50)return done(String(b&&b.hidden));setTimeout(go,100)})()})");
  Then("check the private window", [priv] {
    Expect("settings", "a private window has no settings card", "no", YesNo(priv->get()->settings_card() != nullptr));
    Expect("settings", "settings.open does nothing there", "no", YesNo(priv->get()->RunCommand("settings.open")));
    Expect("settings", "Ctrl+, does nothing there", "no", YesNo(priv->get()->HandleStroke("ctrl+,")));
    Expect("settings", "settings.storage does nothing there", "no", YesNo(priv->get()->RunCommand("settings.storage")));
    Expect("settings", "data.manage does nothing there", "no", YesNo(priv->get()->RunCommand("data.manage")));
    Expect("settings", "site.forget does nothing there", "no", YesNo(priv->get()->RunCommand("site.forget")));
    Expect("settings", "its sidebar menu hides Settings…", "true", Value("privmenu"));
    Expect("settings", "the normal window's card is unaffected", "yes", YesNo(Card() && Card()->is_open()));
  });
  // A private window zooms with the same keys, but its sites' levels stay in
  // memory: zoom.json never hears of them.
  Do("a page in the private window", [priv] { priv->get()->NewTab(Site("zoom-private") + "/fonts.html", true); },
     [priv] { engine::Page* p = SelectedPage(priv->get()); return p && Settled(p) && EndsWith(p->committed_url(), "/fonts.html"); });
  Wait("the private page takes the default zoom", [priv] {
    engine::Page* p = SelectedPage(priv->get());
    return p && std::fabs(p->zoom_factor() - 1.1) < 0.005;
  });
  Then("Ctrl+= in the private window", [priv] { priv->get()->HandleStroke("ctrl+="); });
  Wait("the private page zooms in", [priv] {
    engine::Page* p = SelectedPage(priv->get());
    return p && std::fabs(p->zoom_factor() - 1.21) < 0.005;
  });
  Then("check private zoom", [] {
    Expect("settings", "a private site's zoom is never written and not counted", "no|0",
           YesNo(Has(ZoomFile(), "zoom-private")) + "|" + std::to_string(app::Shell::Get().SiteZoomCount()));
  });
}

}  // namespace birch::tests
