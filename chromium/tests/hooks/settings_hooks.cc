// BIRCH_TEST=settings: the Settings window (cx-peek-split-library). The page
// is driven through its own DOM handlers (clicks, value changes, key events),
// so every change travels the UI channel; results are read from the app's
// live settings, the files on disk and the page's DOM.
//
//  * opens from Ctrl+, (closes again with it), the command bar, the sidebar's
//    menu action and Esc closes; the sidebar menu has "Settings…" and no
//    longer carries the old Sidebar Settings dialog;
//  * HTTPS-first off: an upgradable http address (the privacy scenario's
//    mapped host) loads directly; on again: it is tried over https first and
//    Birch's warning shows; tracking parameters switch;
//  * search engine: a new name and template change what typed text resolves
//    to; an http, %s-less or hostile template is refused (page message and
//    channel);
//  * memory & storage: sleep / archive / history limits, empty cache on quit,
//    Free Up Memory and its result line; "remove history after" drops old pages;
//  * tabs and sidebar settings; blocked sites list and its Remove buttons;
//    the website-permissions place is reserved and empty;
//  * shortcuts: remap by recording a key (accelerators are off while recording,
//    keybindings.json updated, re-registered at once), conflicts, reserved keys,
//    keys without Ctrl/Alt and Escape are refused, reset one, reset all;
//  * invalid values sent through the channel are refused and change nothing;
//  * a private window has no card and no menu item and refuses the commands;
//  * BIRCH_SETTINGS_PHASE=relaunch (a fresh profile holding the copied
//    settings.json and keybindings.json): every value is still there, applied
//    at launch, and the page shows it.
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
      Expect("settings", "sleep after 30 minutes", "30", std::to_string(static_cast<int>(s.sleepTabsAfterMinutes)));
      Expect("settings", "archive after 48 hours", "48", std::to_string(static_cast<int>(s.archiveAfterHours)));
      Expect("settings", "remove history after 30 days", "30", std::to_string(static_cast<int>(s.removeHistoryAfterDays)));
      Expect("settings", "empty cache on quit", "yes", YesNo(s.emptyCacheOnQuit));
      Expect("settings", "recency off", "no", YesNo(s.controlTabUsesRecency));
      Expect("settings", "search engine name", "Fixture Search", s.searchEngineName);
      Expect("settings", "search engine template", kEngineTemplate, s.searchEngineURL);
      Expect("settings", "hide delay", "0.5", std::to_string(s.sidebarHideDelay).substr(0, 3));
      Expect("settings", "update checks stay on", "yes", YesNo(s.checkForUpdates));
      Expect("settings", "the remapped shortcut is registered", "yes", YesNo(M()->accelerator_strokes().count("ctrl+shift+j") > 0));
      Expect("settings", "the old default is not", "no", YesNo(M()->accelerator_strokes().count("ctrl+t") > 0));
    });
    // The navigation policy was applied at launch from the file: the plain http address loads directly.
    LoadStep("plain http with https-first off from the file", M, NoHttps("/page2.html"),
             [](const std::string& u) { return u == NoHttps("/page2.html"); });
    Then("loaded directly", [] { Expect("settings", "https-first off applied at launch", NoHttps("/page2.html"), Committed()); });
    Open("ctrl+,");
    Dom("page values", "values",
        "(function(){function c(s){return document.querySelector('[data-setting='+s+']')}"
        "return [c('httpsFirst').checked,c('stripTrackingParameters').checked,c('sleepTabsAfterMinutes').value,"
        "c('archiveAfterHours').value,c('removeHistoryAfterDays').value,c('emptyCacheOnQuit').checked,"
        "c('controlTabUsesRecency').checked,document.getElementById('engine-name').value,"
        "document.getElementById('engine-url').value,c('sidebarHideDelay').value].join('|')})()");
    Dom("shortcut row", "row",
        "document.querySelector('li[data-command=\"tab.new\"] .keys').textContent+'|'+document.querySelector('li[data-command=\"tab.new\"]').dataset.custom");
    Then("page shows them", [] {
      Expect("settings", "the page shows every saved value",
             std::string("false|false|30|48|30|true|false|Fixture Search|") + kEngineTemplate + "|0.5", Value("values"));
      Expect("settings", "the page shows the saved shortcut", "Ctrl+Shift+J|true", Value("row"));
    });
    Click("Memory & Storage section", "#nav [data-section=memory]");
    Sleep(600);
    Then("screenshot marker", [] { platform::Log("settings: shot relaunch"); });
    Sleep(4000);
    return;
  }

  // ---- opening ---------------------------------------------------------------------------------------------
  Open("ctrl+,");
  Dom("first look", "look",
      "(function(){var sel=document.querySelector('#nav [aria-selected=true]');"
      "return document.getElementById('card').getAttribute('role')+'|'+(sel?sel.textContent:'none')+'|'+"
      "document.querySelectorAll('#nav button').length+'|'+document.getElementById('update-group').hidden+'|'+"
      "document.getElementById('website-permissions').children.length+'|'+document.getElementById('website-permissions').dataset.reserved})()");
  Then("check the first look", [] {
    Expect("settings", "Ctrl+, opens the card", "yes", YesNo(Card() && Card()->is_open()));
    Expect("settings", "a dialog on General with six sections, no updater here, an empty reserved permissions place",
           "dialog|General|6|true|0|website-permissions", Value("look"));
  });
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
           [](const std::string& u) { return StartsWith(u, "birch://insecure/"); });
  Then("upgraded", [] {
    Expect("settings", "with https-first on it is tried over https and Birch's warning shows", "yes",
           YesNo(StartsWith(Committed(), "birch://insecure/")));
    Expect("settings", "...and the file says on again", "yes", YesNo(OnDisk().httpsFirst));
  });
  Click("turn tracking parameters off", "input[data-setting=stripTrackingParameters]");
  WaitSettings("tracking parameters off", [](const core::Settings& s) { return !s.stripTrackingParameters; });
  Then("check tracking", [] { Expect("settings", "settings.json has tracking removal off", "no", YesNo(OnDisk().stripTrackingParameters)); });

  // ---- search engine -----------------------------------------------------------------------------------------
  Dom("set the engine fields", "engine",
      std::string("(function(){var n=document.getElementById('engine-name'),u=document.getElementById('engine-url');"
                  "n.value='Fixture Search';u.value=") + Js(kEngineTemplate) +
          ";n.dispatchEvent(new Event('input',{bubbles:true}));u.dispatchEvent(new Event('input',{bubbles:true}));"
          "document.getElementById('engine-save').click();return 'saved'})()");
  WaitSettings("the engine changed", [](const core::Settings& s) { return s.searchEngineName == "Fixture Search"; });
  Dom("status", "searchstatus", Poll(StatusFor("search") + "!==''", StatusFor("search")));
  Then("typed text now searches the new engine", [] {
    Expect("settings", "the page says Saved.", "Saved.", Value("searchstatus"));
    M()->SubmitAddress("hello world", false);
    Expect("settings", "typed text resolves to the new engine's address",
           core::SearchUrl(kEngineTemplate, "hello world"), M()->last_load_for_test());
    Expect("settings", "...with the new name and template on disk", std::string("Fixture Search|") + kEngineTemplate,
           OnDisk().searchEngineName + "|" + OnDisk().searchEngineURL);
  });
  Dom("a template that is not https", "badengine",
      "(function(){var u=document.getElementById('engine-url');u.value='http://search.birch.test/?q=%s';"
      "document.getElementById('engine-save').click();return 'sent'})()");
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
    Expect("settings", "the name did not either", "Fixture Search", S().searchEngineName);
    g_refused = engine::UiStats().refused_message;
  });

  // ---- memory and storage --------------------------------------------------------------------------------------
  Click("Memory & Storage section", "#nav [data-section=memory]");
  Choose("sleep after 30 minutes", "select[data-setting=sleepTabsAfterMinutes]", "30");
  Choose("archive after 48 hours", "select[data-setting=archiveAfterHours]", "48");
  WaitSettings("sleep and archive changed", [](const core::Settings& s) { return s.sleepTabsAfterMinutes == 30 && s.archiveAfterHours == 48; });
  Then("check limits", [] {
    Expect("settings", "settings.json holds the sleep and archive limits", "30/48",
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
  });
  Click("empty the cache on quit", "input[data-setting=emptyCacheOnQuit]");
  WaitSettings("cache on quit", [](const core::Settings& s) { return s.emptyCacheOnQuit; });
  Then("check cache on quit", [] { Expect("settings", "settings.json holds it", "yes", YesNo(OnDisk().emptyCacheOnQuit)); });
  Click("Free Up Memory", "#free-memory");
  Dom("the result line", "freed", Poll("document.getElementById('freed').textContent.indexOf('sleep')>=0", "document.getElementById('freed').textContent"));
  Then("check the result", [] {
    Expect("settings", "the result line says what happened", "No background tabs to put to sleep", Value("freed"));
    Expect("settings", "...and the card keeps it", "No background tabs to put to sleep", Card()->freed());
  });

  // ---- tabs and sidebar ----------------------------------------------------------------------------------------------
  Click("Tabs section", "#nav [data-section=tabs]");
  Click("recency off", "input[data-setting=controlTabUsesRecency]");
  WaitSettings("recency off", [](const core::Settings& s) { return !s.controlTabUsesRecency; });
  Click("Sidebar section", "#nav [data-section=sidebar]");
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

  // ---- sites with blocking off ------------------------------------------------------------------------------------------
  Click("Privacy section", "#nav [data-section=privacy]");
  Then("two sites with blocking off", [] {
    std::string key;
    app::site_controls::SetOff("one-blocked.example", true, false, &key);
    app::site_controls::SetOff("two-blocked.example", true, false, &key);
    M()->SettingsChanged();
  });
  Dom("the list", "blocked",
      Poll("document.querySelectorAll('#blocked li').length==2",
           "Array.from(document.querySelectorAll('#blocked li')).map(function(l){return l.dataset.site}).join(',')+'|'+document.getElementById('blocked-empty').hidden"));
  Click("remove the first", "#blocked li[data-site=\"one-blocked.example\"] button");
  Wait("the first is back to blocking", [] { return S().blockingDisabledSites.size() == 1; });
  Dom("the list after", "blocked2",
      Poll("document.querySelectorAll('#blocked li').length==1", "Array.from(document.querySelectorAll('#blocked li')).map(function(l){return l.dataset.site}).join(',')"));
  Then("check the list", [] {
    Expect("settings", "both sites listed", "one-blocked.example,two-blocked.example|true", Value("blocked"));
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

  // ---- shortcuts -----------------------------------------------------------------------------------------------------------
  Click("Shortcuts section", "#nav [data-section=shortcuts]");
  Dom("the list of commands", "cmds",
      "document.querySelectorAll('#shortcuts li').length+'|'+document.querySelector('li[data-command=\"tab.new\"] .keys').textContent+'|'+"
      "document.querySelector('li[data-command=\"tab.cycleNext\"] .keys').textContent+'|'+document.querySelector('li[data-command=\"tab.new\"]').dataset.custom");
  Then("check the list of commands", [] {
    Expect("settings", "every command is listed with its binding (89 commands)", "89|Ctrl+T|Ctrl+Tab|false", Value("cmds"));
    platform::Log("settings: shot shortcuts");
  });
  Click("record a new shortcut for New Tab", "li[data-command=\"tab.new\"] [data-record]");
  Wait("recording started with the accelerators off", [] { return Card() && Card()->recording() && M()->accelerator_strokes().empty(); });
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
  Click("record for Close Tab", "li[data-command=\"tab.close\"] [data-record]");
  Wait("recording", [] { return Card()->recording(); });
  Key("press Ctrl+Shift+J again", "KeyJ", "J", true, false, true);
  Dom("the conflict", "conflict", Poll(StatusFor("shortcuts") + "!==''", StatusFor("shortcuts")));
  Then("check the conflict", [] {
    Expect("settings", "a stroke another command has is refused, naming it", "Ctrl+Shift+J is already used by New Tab.", Value("conflict"));
    Expect("settings", "keybindings.json is unchanged", "yes", YesNo(KeysFile() == keys_before));
    Expect("settings", "the accelerators are back", "yes", YesNo(!M()->accelerator_strokes().empty()));
  });
  Click("record for Close Tab again", "li[data-command=\"tab.close\"] [data-record]");
  Wait("recording again", [] { return Card()->recording(); });
  Key("press Ctrl+C", "KeyC", "c", true, false, false);
  Dom("reserved", "reserved", Poll(StatusFor("shortcuts") + ".indexOf('kept')>=0", StatusFor("shortcuts")));
  Click("record for Close Tab, bare key", "li[data-command=\"tab.close\"] [data-record]");
  Wait("recording a bare key", [] { return Card()->recording(); });
  Key("press J alone", "KeyJ", "j", false, false, false);
  Dom("no modifier", "nomod", Poll(StatusFor("shortcuts") + ".indexOf('needs Ctrl')>=0", StatusFor("shortcuts")));
  Click("record then Escape", "li[data-command=\"tab.close\"] [data-record]");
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
  Click("record once more", "li[data-command=\"tab.close\"] [data-record]");
  Wait("recording for Super", [] { return Card()->recording(); });
  Dom("press Super+J", "supersend",
      "(function(){document.dispatchEvent(new KeyboardEvent('keydown',{code:'KeyJ',key:'j',metaKey:true,bubbles:true,cancelable:true}));return 'sent'})()");
  Dom("the Super refusal", "superstatus", Poll(StatusFor("shortcuts") + ".indexOf('Super')>=0", StatusFor("shortcuts")));
  Then("check Super", [] {
    Expect("settings", "the Super key is refused", "The Super (Windows) key cannot be used.", Value("superstatus"));
    Expect("settings", "keybindings.json is still unchanged", "yes", YesNo(KeysFile() == keys_before));
  });
  // A command can lose its shortcut (x), and a message with a made-up command or stroke is refused.
  Click("remove the shortcut of Reopen Closed Tab", "li[data-command=\"tab.reopen\"] [data-clear]");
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
  Click("reset Reopen Closed Tab", "li[data-command=\"tab.reopen\"] [data-reset]");
  Wait("reset written", [] { return !Has(KeysFile(), "ctrl+shift+t"); });
  Then("check reset one", [] {
    Expect("settings", "the default is back after Reset", "yes", YesNo(M()->accelerator_strokes().count("ctrl+shift+t") > 0));
    Expect("settings", "the remap of New Tab is still there", "yes", YesNo(Has(KeysFile(), "\"ctrl+shift+j\": \"tab.new\"")));
  });
  Click("reset New Tab", "li[data-command=\"tab.new\"] [data-reset]");
  Wait("New Tab is back", [] { return M()->accelerator_strokes().count("ctrl+t") > 0; });
  Then("check reset New Tab", [] {
    Expect("settings", "Ctrl+T is back", "yes", YesNo(M()->accelerator_strokes().count("ctrl+t") > 0));
    Expect("settings", "Ctrl+Shift+J is gone", "no", YesNo(M()->accelerator_strokes().count("ctrl+shift+j") > 0));
    Expect("settings", "keybindings.json is an empty object", "{}", [] { std::string t = KeysFile(); while (!t.empty() && (t.back() == '\n' || t.back() == ' ')) t.pop_back(); return t; }());
  });
  // Reset all after two changes; this run ends with Ctrl+Shift+J on New Tab for the relaunch check.
  Click("record for Close Tab, to reset all", "li[data-command=\"tab.close\"] [data-record]");
  Wait("recording to reset all", [] { return Card()->recording(); });
  Key("press Ctrl+Alt+K", "KeyK", "k", true, true, false);
  Wait("Close Tab remapped", [] { return Has(KeysFile(), "ctrl+alt+k"); });
  Click("Reset All", "#shortcuts-reset-all");
  Wait("all reset", [] { return !Has(KeysFile(), "ctrl+alt+k"); });
  Then("check reset all", [] {
    Expect("settings", "Reset All puts the defaults back", "yes", YesNo(M()->accelerator_strokes().count("ctrl+w") > 0 && M()->accelerator_strokes().count("ctrl+alt+k") == 0));
  });
  Click("record the final remap", "li[data-command=\"tab.new\"] [data-record]");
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
      "Birch.send('settings.section',{section:'../../x'});setTimeout(function(){done('sent')},900)})");
  Then("check the refusals", [] {
    Expect("settings", "nine bad messages were refused by the channel", "9", std::to_string(engine::UiStats().refused_message - g_refused));
    Expect("settings", "no limit changed", "30/48/true",
           std::to_string(static_cast<int>(S().sleepTabsAfterMinutes)) + "/" + std::to_string(static_cast<int>(S().archiveAfterHours)) + "/" +
               (S().blockAds ? "true" : "false"));
    Expect("settings", "https-first is still on", "yes", YesNo(S().httpsFirst));
    Expect("settings", "the hide delay is still 0.5", "0.5", std::to_string(S().sidebarHideDelay).substr(0, 3));
  });
  // The final state the relaunch check reads: https-first off, strip off (already), the engine, limits.
  Click("Privacy section again", "#nav [data-section=privacy]");
  Click("turn HTTPS-first off for good", "input[data-setting=httpsFirst]");
  WaitSettings("https-first off", [](const core::Settings& s) { return !s.httpsFirst; });
  Then("screenshot marker", [] { platform::Log("settings: shot privacy"); });
  Sleep(2500);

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
    Expect("settings", "its sidebar menu hides Settings…", "true", Value("privmenu"));
    Expect("settings", "the normal window's card is unaffected", "yes", YesNo(Card() && Card()->is_open()));
  });
}

}  // namespace birch::tests
