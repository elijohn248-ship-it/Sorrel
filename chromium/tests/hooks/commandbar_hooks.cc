// App-level checks for the command bar, bangs, shortcuts and Control+Tab
// (wave 3, agent 6): BIRCH_TEST=commandbar. Typing is done through the bar
// page's own handlers (DevTools evaluates fixed expressions); only the local
// fixture server is used (a custom bang points at it, so no search engine is
// contacted). Real keyboard routing and typing feel are owner checks.
#include "tests/hooks/hooks.h"

#include <algorithm>
#include <cstdlib>
#include <set>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#include "app/shell.h"
#include "app/site_controls.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "core/json.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

struct Ids {
  std::string t1, t2, t3, t4, bg, extra;
  std::string order_join;
};

ui::MainWindow* M() { return Main(); }

engine::UiPage* BarPage() { return M() ? M()->command_bar_page() : nullptr; }

void Check(const std::string& what, bool ok) {
  Expect("commandbar", what, "yes", YesNo(ok));
}

#if defined(_WIN32)
// Where Windows looks a program up by name; volatile, and removed after use.
const wchar_t kFakeBrowserKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\fakebrowser.exe";

bool RegisterFakeBrowser(const std::string& exe) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, exe.c_str(), -1, nullptr, 0);
  if (n <= 0) return false;
  std::wstring wide(static_cast<size_t>(n), L'\0');  // with its ending zero
  MultiByteToWideChar(CP_UTF8, 0, exe.c_str(), -1, wide.data(), n);
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kFakeBrowserKey, 0, nullptr, REG_OPTION_VOLATILE, KEY_SET_VALUE,
                      nullptr, &key, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  const LSTATUS set = RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(wide.data()),
                                     static_cast<DWORD>(wide.size() * sizeof(wchar_t)));
  RegCloseKey(key);
  return set == ERROR_SUCCESS;
}
#endif

void BarEval(const std::string& name, const std::string& key, const std::string& expression,
             int timeout = 15000) {
  UiEvalStep(name, BarPage, key, expression, timeout);
}

// Polls |condition| (JS) in the bar page for up to 6 s, then yields |result|.
std::string WaitFor(const std::string& condition, const std::string& result) {
  return "new Promise(function(done){var n=0;(function go(){if(!(" + condition +
         ")&&n++<60){setTimeout(go,100);return}done(" + result + ")})()})";
}

std::string Type(const std::string& text) {
  return "(function(){var i=document.getElementById('text');i.focus();i.value=" +
         core::ui_channel::JsonQuote(text) +
         ";i.dispatchEvent(new Event('input',{bubbles:true}));return 'typed'})()";
}

std::string Key(const std::string& key, int times = 1) {
  return "(function(){var i=document.getElementById('text');for(var k=0;k<" + std::to_string(times) +
         ";k++)i.dispatchEvent(new KeyboardEvent('keydown',{key:" + core::ui_channel::JsonQuote(key) +
         ",bubbles:true}));return 'sent'})()";
}

const char kTileIds[] =
    "[].map.call(document.querySelectorAll('#tiles .tile'),function(e){return e.dataset.id}).join('|')";

bool SelectedAndSettled(const std::string& id) {
  return M()->selected_id() == id && Settled(SelectedPage(M()));
}

}  // namespace

BIRCH_TEST_SCENARIO(commandbar) {
  const auto ids = std::make_shared<Ids>();
  const std::string a = Site("a") + "/page1.html";

  // ---- files and registry --------------------------------------------------------------
  Then("a custom bang aimed at the fixture server; reload the config", [] {
    core::WriteFileAtomic(
        core::JoinPath(platform::ProfileDir(), "bangs.json"),
        "[{\"t\":\"tt\",\"s\":\"Test Search\",\"u\":\"" + Site("a") + "/page1.html?q=%s\"}]");
    M()->RunCommand("config.reload");
  });
  Then("keybinding files in the profile", [] {
    std::string defaults, user;
    core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "keybindings.default.json"), &defaults);
    core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "keybindings.json"), &user);
    core::Json parsed;
    bool ok = core::ParseJson(defaults, &parsed) && parsed.is_object();
    Check("keybindings.default.json lists the defaults",
          ok && parsed.value("ctrl+tab", "") == "tab.cycleNext" && parsed.value("ctrl+t", "") == "tab.new");
    Expect("commandbar", "keybindings.json starts empty and is kept", "{\n}\n", user);
    std::set<std::string> strokes = M()->accelerator_strokes();
    Check("Ctrl+T, Ctrl+L, Ctrl+Tab, Ctrl+Shift+Tab, Ctrl+1 and Alt+1 are registered",
          strokes.count("ctrl+t") && strokes.count("ctrl+l") && strokes.count("ctrl+tab") &&
              strokes.count("ctrl+shift+tab") && strokes.count("ctrl+1") && strokes.count("alt+1"));
    bool super_key = false;
    for (const std::string& s : strokes) super_key |= s.find("cmd") != std::string::npos;
    Check("no accelerator uses the Super key", !super_key);
  });

  // ---- four loaded tabs and a background one ---------------------------------------------
  LoadStep("tab 1", Main, a, [a](const std::string& url) { return url == a; });
  Then("remember tab 1", [ids] { ids->t1 = M()->selected_id().value_or(""); });
  Do("tab 2", [ids] { ids->t2 = M()->NewTab(Site("b") + "/page1.html", true); },
     [ids] { return SelectedAndSettled(ids->t2); });
  Do("tab 3", [ids] { ids->t3 = M()->NewTab(Site("c") + "/page1.html", true); },
     [ids] { return SelectedAndSettled(ids->t3); });
  Do("tab 4", [ids] { ids->t4 = M()->NewTab(Site("d") + "/page1.html", true); },
     [ids] { return SelectedAndSettled(ids->t4); });
  Then("a background tab that is never opened", [ids] {
    ids->bg = M()->NewTab(Site("e") + "/page1.html", false);
    ids->order_join = ids->t4 + "|" + ids->t3 + "|" + ids->t2 + "|" + ids->t1;
  });

  // ---- Control+Tab (spec/tab-recency.md) --------------------------------------------------
  Then("menu Next in Control+Tab order toggles the last two tabs", [ids] {
    M()->RunCommand("tab.cycleNext");
    Expect("commandbar", "first press goes to the previous tab", ids->t3, M()->selected_id().value_or("-"));
    Check("a menu press shows no switcher", M()->command_bar_mode() != "switcher");
    M()->RunCommand("tab.cycleNext");
    Expect("commandbar", "second press toggles back", ids->t4, M()->selected_id().value_or("-"));
  });
  Then("hold Control: three presses walk the order", [] {
    M()->RunCommand("tab.cycleNext", true);
    M()->RunCommand("tab.cycleNext", true);
    M()->RunCommand("tab.cycleNext", true);
  });
  BarEval("switcher tiles", "tiles", WaitFor("document.querySelectorAll('#tiles .tile').length>=4", kTileIds));
  BarEval("switcher selection caption", "switch-caption",
          "document.getElementById('switch-caption').textContent.endsWith('4 of 4')");
  BarEval("switcher list for screen readers", "switch-list",
          "(()=>{const l=document.getElementById('tiles'),o=[...l.querySelectorAll('[role=option]')];"
          "const on=o.filter(e=>e.getAttribute('aria-selected')==='true');"
          "return [l.getAttribute('role'),o.length===l.children.length,on.length,"
          "on[0]&&on[0].id===l.getAttribute('aria-activedescendant'),document.activeElement===l].join('|')})()");
  Then("the switcher is a list of choices", [] {
    Expect("commandbar", "a focused listbox, every tile an option, one selected and active",
           "listbox|true|1|true|true", Value("switch-list"));
  });
  Then("the switcher shows the order; the never-opened tab is left out", [ids] {
    Expect("commandbar", "switcher mode", "switcher", M()->command_bar_mode());
    Expect("commandbar", "tiles in recently used order, background tab left out", ids->order_join,
           Value("tiles"));
    Expect("commandbar", "the model's order is the same", ids->order_join,
           [] {
             std::string out;
             for (const std::string& id : M()->switcher_order()) out += (out.empty() ? "" : "|") + id;
             return out;
           }());
    Expect("commandbar", "three presses land on the oldest", ids->t1, M()->selected_id().value_or("-"));
    Expect("commandbar", "the caption includes the selected tab's place in the order",
           "true", Value("switch-caption"));
    Check("the switcher overlay sits inside the window and is not wider than it",
          M()->BarPanelBounds().width > 100 && M()->BarPanelBounds().x >= 0 &&
              M()->BarPanelBounds().x + M()->BarPanelBounds().width <= M()->cef_window()->GetBounds().width);
  });
  // A further press moves the choice: no second entrance, the same tiles.
  BarEval("watch the switcher", "switch-watch",
          "(()=>{const a=Element.prototype.animate;window.__swN=0;window.__swTile=document.querySelector('.tile');"
          "window.__swOn=document.querySelector('.chosen').dataset.id;"
          "Element.prototype.animate=function(...x){if(this.id==='switcher')window.__swN++;return a.apply(this,x)};return 'on'})()");
  Then("once round, then one back", [] {
    for (int i = 0; i < 4; ++i) M()->RunCommand("tab.cycleNext", true);
    M()->RunCommand("tab.cyclePrevious", true);
  });
  BarEval("the switcher after them", "switch-again",
          WaitFor("document.querySelector('.chosen')&&document.querySelector('.chosen').dataset.id!==window.__swOn",
                  "[window.__swN,window.__swTile===document.querySelector('.tile')].join('|')"));
  Then("check the further presses", [] {
    Expect("commandbar", "further presses replay no entrance and keep the tiles", "0|true", Value("switch-again"));
    M()->RunCommand("tab.cycleNext", true);
  });
  Then("marker for the switcher screenshot", [] { platform::Log("commandbar: switcher screenshot"); });
  Sleep(3500);
  BarEval("release Control", "release",
          "(function(){document.dispatchEvent(new KeyboardEvent('keyup',{key:'Control',bubbles:true}));return 'sent'})()");
  Do("switcher goes away on release", [] {}, [] { return M()->command_bar_mode() == "hidden"; }, 5000);
  Then("release keeps the selection", [ids] {
    Expect("commandbar", "selection after release", ids->t1, M()->selected_id().value_or("-"));
  });
  Then("Control+Shift+Tab walks back", [ids] {
    M()->RunCommand("tab.cyclePrevious", true);
    Expect("commandbar", "shift press goes to the newest of the others", ids->t4,
           M()->selected_id().value_or("-"));
    M()->RunCommand("tab.cycleNext", true);
    Check("a held cycle shows the switcher", M()->command_bar_mode() == "switcher");
    M()->SelectTab(ids->t2);  // a click on a tab ends the held cycle
    Check("a click ends the held cycle and hides the switcher",
          M()->command_bar_mode() == "hidden" && M()->switcher_order().empty());
  });
  Then("press again then Escape", [] { M()->RunCommand("tab.cycleNext", true); });
  BarEval("Escape", "escape", WaitFor("!document.getElementById('switcher').hidden",
          "(function(){document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));return 'sent'})()"));
  Do("switcher hides on Escape", [] {}, [] { return M()->command_bar_mode() == "hidden"; }, 5000);
  Then("Escape kept whatever the press selected", [ids] {
    Check("a tab of the cycle is selected", M()->selected_id().has_value() && *M()->selected_id() != ids->bg);
    M()->SelectTab(ids->t4);
  });

  // ---- the centred bar (Ctrl+T) ------------------------------------------------------------------
  auto bar_top = std::make_shared<int>();
  Then("tab.new opens the command bar", [] { M()->RunCommand("tab.new"); });
  BarEval("empty bar lists recent tabs", "recent",
          WaitFor("document.querySelectorAll('#results .row').length>=4", "document.querySelectorAll('#results .row').length"));
  Then("check the bar", [bar_top] {
    Expect("commandbar", "mode", "new", M()->command_bar_mode());
    Expect("commandbar", "empty bar offers the other four tabs", "4", Value("recent"));
    CefRect b = M()->BarPanelBounds();
    CefRect w = M()->cef_window()->GetBounds();
    Check("bar is centred in the window", std::abs(2 * b.x + b.width - w.width) <= 2 && b.y > 0 &&
          b.y + b.height < w.height);
    *bar_top = b.y;
  });
  BarEval("type a custom bang", "bangtyped", Type("!tt hello world"));
  BarEval("bang row", "bangrow", WaitFor("document.querySelector('#results .row .title')&&"
          "document.querySelector('#results .row .title').textContent.indexOf('hello world')>=0",
          "document.querySelector('#results .row .title').textContent"));
  Then("the bang row", [bar_top] {
    Expect("commandbar", "first row is the bang", "Search Test Search for \xE2\x80\x9C" "hello world\xE2\x80\x9D",
           Value("bangrow"));
    Check("the field stays anchored as the result count changes", M()->BarPanelBounds().y == *bar_top);
  });
  Then("marker for the bar screenshot", [] { platform::Log("commandbar: bar screenshot"); });
  Sleep(3500);
  auto tabs_before = std::make_shared<size_t>();
  Then("count tabs", [tabs_before] { *tabs_before = M()->sidebar_titles().size(); });
  BarEval("Return accepts the first result", "enter", Key("Enter"));
  const std::string bang_url = Site("a") + "/page1.html?q=hello+world";
  Do("the bang opens a new tab with the query", [] {}, [bang_url] {
       return Settled(SelectedPage(M())) && SelectedPage(M())->committed_url() == bang_url;
     }, 20000);
  Then("bang opened", [tabs_before, bang_url, ids] {
    Expect("commandbar", "Return opens the bang's address", bang_url, SelectedPage(M())->committed_url());
    Expect("commandbar", "in a new tab", std::to_string(*tabs_before + 1), std::to_string(M()->sidebar_titles().size()));
    Expect("commandbar", "the bar closed", "hidden", M()->command_bar_mode());
    ids->extra = M()->selected_id().value_or("");
  });

  // Arrow to a tab row and pick it.
  Then("open the bar again", [] { M()->RunCommand("tab.new"); });
  BarEval("type a host that an open tab has", "hosttyped", Type("b.birch.test"));
  BarEval("rows for a host", "hostrows",
          WaitFor("[].some.call(document.querySelectorAll('#results .row .hint'),function(e){return e.textContent==='Switch to Tab'})",
                  "[].findIndex.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.hint').textContent==='Switch to Tab'})"));
  BarEval("arrow and Return", "pickkeys", "(function(){var rows=[...document.querySelectorAll('#results .row[data-key]')];"
          "var at=rows.findIndex(r=>r.querySelector('.hint').textContent==='Switch to Tab');"
          "var i=document.getElementById('text');for(var k=0;k<at;k++)i.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowDown',bubbles:true}));"
          "i.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));return at})()");
  Do("the picked tab is selected", [] {}, [ids] { return M()->selected_id() == ids->t2; }, 8000);
  Then("picked", [ids] {
    Expect("commandbar", "arrow + Return on a tab row switches to it", ids->t2, M()->selected_id().value_or("-"));
    Expect("commandbar", "bar closed after the pick", "hidden", M()->command_bar_mode());
  });

  // A command row with its shortcut.
  Then("open the bar for a command", [] { M()->RunCommand("tab.new"); });
  BarEval("type a command", "cmdtyped", Type("reload page"));
  BarEval("command row", "cmdrow", WaitFor("[].some.call(document.querySelectorAll('#results .row .subtitle'),function(e){return e.textContent==='Command'})",
          "[].filter.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.subtitle').textContent==='Command'})"
          ".map(function(r){return r.querySelector('.title').textContent+'|'+r.querySelector('.hint').textContent})[0]"));
  Then("the command row", [] {
    Expect("commandbar", "a command is listed with its Ctrl shortcut", "Reload Page|Ctrl+R", Value("cmdrow"));
  });
  BarEval("type copy link", "copytyped", Type("copy link"));
  BarEval("copy link row", "copyrow", WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent==='Copy Link'})",
          "[].filter.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.title').textContent==='Copy Link'})"
          ".map(function(r){return r.querySelector('.title').textContent+'|'+r.querySelector('.hint').textContent})[0]"));
  Then("the copy link command row", [] {
    Expect("commandbar", "Copy Link is listed with Ctrl+Shift+C", "Copy Link|Ctrl+Shift+C", Value("copyrow"));
  });
  BarEval("type pin or unpin", "pintyped", Type("pin or unpin"));
  BarEval("pin command row", "pinrow", WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent==='Pin or Unpin Tab'})",
          "[].filter.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.title').textContent==='Pin or Unpin Tab'})"
          ".map(function(r){return r.querySelector('.title').textContent+'|'+r.querySelector('.hint').textContent})[0]"));
  Then("the pin command row", [] {
    Expect("commandbar", "Pin or Unpin Tab is listed with Ctrl+D", "Pin or Unpin Tab|Ctrl+D", Value("pinrow"));
  });
  BarEval("type duplicate tab", "duptyped", Type("duplicate tab"));
  BarEval("duplicate command row", "duprow", WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent==='Duplicate Tab'})",
          "[].filter.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.title').textContent==='Duplicate Tab'})"
          ".map(function(r){return r.querySelector('.title').textContent})[0]"));
  Then("the duplicate command row", [] {
    Expect("commandbar", "Duplicate Tab is listed in command bar", "Duplicate Tab", Value("duprow"));
  });
  BarEval("retype Manage Website Data", "managedata", Type("Manage Website Data"));
  BarEval("wait Manage Website Data row", "managedatawait",
          WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent==='Manage Website Data\\u2026'})", "'ok'"));
  BarEval("retype Forget This Site", "forgetsite", Type("Forget This Site"));
  BarEval("wait Forget This Site row", "forgetsitewait",
          WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent==='Forget This Site\\u2026'})", "'ok'"));
  Then("website data commands listed", [] {
    Expect("commandbar", "Manage Website Data is listed in command bar", "ok", Value("managedatawait"));
    Expect("commandbar", "Forget This Site is listed in command bar", "ok", Value("forgetsitewait"));
  });
  BarEval("retype reload page", "reloadagain", Type("reload page"));
  BarEval("wait reload row", "reloadwait", WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent==='Reload Page'})", "'ok'"));
  BarEval("pick the command", "cmdpick", "(function(){var rows=[...document.querySelectorAll('#results .row[data-key]')];"
          "var at=rows.findIndex(r=>r.querySelector('.title').textContent==='Reload Page');"
          "var i=document.getElementById('text');for(var k=0;k<at;k++)i.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowDown',bubbles:true}));"
          "i.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));return at})()");
  Do("the command ran", [] {}, [] { return M()->last_command() == "tab.reload"; }, 6000);
  Then("command ran", [] {
    Expect("commandbar", "choosing a command row runs it", "tab.reload", M()->last_command());
    Expect("commandbar", "and puts the bar away", "hidden", M()->command_bar_mode());
  });

  // Escape and forged picks.
  Then("open and forge", [] { M()->RunCommand("tab.new"); });
  BarEval("a pick for a row the app never sent", "forged",
          WaitFor("!document.getElementById('bar').hidden", "(Birch.send('commandbar.pick',{key:'tab:deadbeef'}),'sent')"));
  Sleep(300);
  Then("forged pick ignored", [] {
    Expect("commandbar", "a pick for an unknown key does nothing", "new", M()->command_bar_mode());
  });
  BarEval("Escape closes the bar", "esc", Key("Escape"));
  Do("bar closes", [] {}, [] { return M()->command_bar_mode() == "hidden"; }, 5000);

  // ---- in-place editing (Ctrl+L) -----------------------------------------------------------------
  Then("tab.editURL", [] { M()->RunCommand("tab.editURL"); });
  BarEval("edit field", "edit", WaitFor("document.getElementById('text').value.length>0",
          "document.getElementById('text').value+'|'+document.getElementById('text').selectionStart+'|'+document.getElementById('text').selectionEnd"));
  const std::string c2 = Site("c") + "/page2.html";
  auto tab_count = std::make_shared<size_t>();
  Then("check edit mode", [tab_count] {
    Expect("commandbar", "mode", "edit", M()->command_bar_mode());
    std::string current = SelectedPage(M())->committed_url();
    Expect("commandbar", "the field holds the full address, all selected",
           current + "|0|" + std::to_string(current.size()), Value("edit"));
    Expect("commandbar", "anchored at the left, under the address pill", "8", std::to_string(M()->BarPanelBounds().x));
    *tab_count = M()->sidebar_titles().size();
  });
  BarEval("type a new address and Return", "editgo",
          Type(c2) + ";" + Key("Enter"));
  Do("the same tab loads it", [] {}, [c2] { return Settled(SelectedPage(M())) && SelectedPage(M())->committed_url() == c2; }, 20000);
  Then("edited", [tab_count] {
    Expect("commandbar", "no extra tab", std::to_string(*tab_count), std::to_string(M()->sidebar_titles().size()));
    Expect("commandbar", "bar closed", "hidden", M()->command_bar_mode());
  });

  // ---- keybindings.json -----------------------------------------------------------------------------
  Then("a user keybindings file", [] {
    core::WriteFileAtomic(core::JoinPath(platform::ProfileDir(), "keybindings.json"),
                          "{\"ctrl+t\": null, \"ctrl+alt+j\": \"tab.new\"}");
    M()->RunCommand("config.reload");
    Check("ctrl+alt+j is registered as an accelerator", M()->accelerator_strokes().count("ctrl+alt+j") == 1);
    Check("the default Ctrl+T is switched off", !M()->HandleStroke("ctrl+t"));
    Check("the person's stroke runs the command", M()->HandleStroke("ctrl+alt+j") &&
                                                  M()->command_bar_mode() == "new");
    M()->CloseCommandBar(false);
    core::WriteFileAtomic(core::JoinPath(platform::ProfileDir(), "keybindings.json"), "{\n}\n");
    M()->RunCommand("config.reload");
    Check("Ctrl+T works again after the file is emptied", M()->HandleStroke("ctrl+t") &&
                                                           M()->command_bar_mode() == "new");
    M()->CloseCommandBar(false);
    Check("a stroke nobody uses is left to the page", !M()->HandleStroke("ctrl+alt+q"));
  });
  LoadStep("open a cacheable page", M, Site("a") + "/reload-check",
           [](const std::string& url) { return EndsWith(url, "/reload-check"); });
  Do("wait for the initial cacheable response", [] {}, [] {
    return SelectedPage(M())->title() == "initial load";
  });
  Do("hard reload through its default shortcut", [] {
    Check("Ctrl+Shift+R handles hard reload", M()->HandleStroke("ctrl+shift+r"));
  }, [] { return SelectedPage(M())->title() == "cache bypassed"; });
  Then("close and reopen the fixture tab using shortcuts", [] {
    Check("Ctrl+W closes the fixture tab", M()->HandleStroke("ctrl+w"));
    Check("Ctrl+Shift+T reopens a tab", M()->HandleStroke("ctrl+shift+t"));
  });
  Do("reopened tab loads the saved address", [] {}, [] {
    const auto* page = SelectedPage(M());
    return page && EndsWith(page->committed_url(), "/reload-check");
  });

  // ---- search suggestions (setting off by default, cookie-less, cancel stale, never private) ----
  Then("searchSuggestions defaults to off", [] {
    Check("searchSuggestions defaults to off", !app::Shell::Get().settings().searchSuggestions);
    M()->RunCommand("tab.new");
  });
  BarEval("type while suggestions are off", "sug_off",
          WaitFor("!document.getElementById('bar').hidden", Type("offtest")));
  Sleep(400);
  BarEval("no suggestion rows when off", "sug_off_rows",
          "[].filter.call(document.querySelectorAll('#results .row .subtitle'),"
          "function(e){return e.textContent==='Suggestion'}).length");
  Then("close bar after off check", [] {
    Expect("commandbar", "no suggestions when setting is off", "0", Value("sug_off_rows"));
    M()->CloseCommandBar(false);
  });
  // Set a cookie on suggest.birch.test in the normal profile, then turn suggestions on.
  LoadStep("cookie on suggestion host", M, Site("suggest") + "/storage?role=suggest&nonce=77",
           [](const std::string& u) { return EndsWith(u, "/storage?role=suggest&nonce=77"); });
  Then("enable searchSuggestions and open bar", [] {
    app::Shell::Get().ChangeSettingBool("searchSuggestions", true);
    M()->RunCommand("tab.new");
  });
  BarEval("type ap for live suggestions", "sug_on_type",
          WaitFor("!document.getElementById('bar').hidden", Type("ap")));
  BarEval("wait for live suggestion rows", "sug_on_rows",
          WaitFor("[].some.call(document.querySelectorAll('#results .row .subtitle'),function(e){return e.textContent==='Suggestion'})",
                  "[].filter.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.subtitle').textContent==='Suggestion'})"
                  ".map(function(r){return r.querySelector('.title').textContent}).join('|')"));
  Then("check live suggestions", [] {
    Expect("commandbar", "live search suggestions shown", "ap alpha|ap beta|ap gamma", Value("sug_on_rows"));
    M()->CloseCommandBar(false);
  });
  BarEval("wait for bar to hide before reopening", "sug_closed",
          WaitFor("document.getElementById('bar').hidden", "'hidden'"));
  Then("reopen command bar for carryover and cancel checks", [] {
    M()->RunCommand("tab.new");
  });
  BarEval("reopened bar carries nothing from previous opening", "sug_reopen",
          WaitFor("!document.getElementById('bar').hidden",
                  "document.getElementById('text').value+'|'+"
                  "[].filter.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.subtitle').textContent==='Suggestion'}).length"));
  BarEval("type slow1 then replace with slow2", "sug_slow1", Type("slow1"));
  Sleep(250);
  BarEval("type slow2 to cancel/supersede slow1", "sug_slow2", Type("slow2"));
  BarEval("wait for slow2 suggestions", "sug_slow2_rows",
          WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent==='slow2 alpha'})",
                  "document.querySelectorAll('#results .row .title').length"));
  Sleep(700);
  BarEval("slow1 never overwrites slow2", "sug_stale_check",
          "[].filter.call(document.querySelectorAll('#results .row'),function(r){return r.querySelector('.subtitle').textContent==='Suggestion'})"
          ".map(function(r){return r.querySelector('.title').textContent}).join('|')");
  Then("check reopen and stale cancellation", [] {
    Expect("commandbar", "nothing carried between openings", "|0", Value("sug_reopen"));
    Expect("commandbar", "stale request cancelled/ignored; only slow2 shown",
           "slow2 alpha|slow2 beta|slow2 gamma", Value("sug_stale_check"));
    M()->CloseCommandBar(false);
  });
  // Private window never sends search suggestion requests even when setting is on.
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  Do("open private window for suggestion check",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window() && (*priv)->command_bar_page(); }, 10000);
  Then("open bar in private window", [priv] { (*priv)->RunCommand("tab.new"); });
  UiEvalStep("type in private command bar", [priv] { return (*priv)->command_bar_page(); }, "priv_type",
             WaitFor("!document.getElementById('bar').hidden", Type("privtest")));
  Sleep(450);
  UiEvalStep("private command bar has no network suggestions",
             [priv] { return (*priv)->command_bar_page(); }, "priv_sugs",
             "[].filter.call(document.querySelectorAll('#results .row .subtitle'),"
             "function(e){return e.textContent==='Suggestion'}).length");
  Then("check private and clean up", [priv] {
    Expect("commandbar", "private window shows no search suggestions", "0", Value("priv_sugs"));
    (*priv)->Close();
    app::Shell::Get().ChangeSettingBool("searchSuggestions", false);
  });
  // ---- commands the Mac has that make sense here (cx-commands) -------------------------------
  // Each is listed in the bar (found by its title) and runs. The fallback
  // browser is a fake one in the test profile: a script put first on PATH, or
  // on Windows a small program registered under App Paths (the
  // platform layer refuses to start anything outside the profile under test).
  Then("a fake backup browser", [] {
    const std::string bin = core::JoinPath(platform::ProfileDir(), "fakebin");
    core::MakeDirectories(bin);
#if defined(_WIN32)
    const std::string exe = core::JoinPath(bin, "fakebrowser.exe");
    Check("the fake browser is in place", core::CopyFileUtf8Path(BIRCH_FAKE_BROWSER, exe) && RegisterFakeBrowser(exe));
#else
    const std::string script = core::JoinPath(bin, "fakebrowser");
    core::WriteFileAtomic(script, "#!/bin/sh\nprintf '%s' \"$1\" > \"" +
                                      core::JoinPath(platform::ProfileDir(), "fallback.out") + "\"\n");
    chmod(script.c_str(), 0755);
    const char* old_path = std::getenv("PATH");
    setenv("PATH", (bin + ":" + (old_path ? old_path : "")).c_str(), 1);
#endif
    Check("the backup browser name is saved", app::Shell::Get().ChangeFallbackBrowser("Fakebrowser").empty());
  });
  struct Listed { const char* id; const char* title; };
  static const Listed kListed[] = {
      {"tab.openInFallback", "Open Page in Fakebrowser"}, {"tab.print", "Print Page…"}, {"window.show", "Show Main Window"},
      {"config.open", "Open Settings Folder"}, {"cache.empty", "Empty Cache"},
      {"blocking.toggleSite", "Turn Ad Blocking Off or On for This Site"},
      {"extensions.manage", "Manage Extensions…"},
#if defined(__linux__)
      {"updates.check", "Check for Updates…"},
#endif
      {"data.clear", "Clear Cookies and Website Data…"},
      {"history.clear", "Clear Browsing History…"}};
  Then("open the bar for the listing check", [] { M()->RunCommand("tab.new"); });
  for (const Listed& c : kListed) {
    const std::string id = c.id, title = c.title;
    BarEval("type " + id, "ct_" + id, Type(title));
    BarEval("row for " + id, "cr_" + id,
            WaitFor("[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent===" +
                        core::ui_channel::JsonQuote(title) + "})",
                    "[].some.call(document.querySelectorAll('#results .row .title'),function(e){return e.textContent===" +
                        core::ui_channel::JsonQuote(title) + "})?'yes':'no'"));
    Then("listed " + id, [id] { Expect("commandbar", id + " is listed in the bar", "yes", Value("cr_" + id)); });
  }
  Then("close the bar", [] { M()->CloseCommandBar(false); });
  Then("tab.openInFallback starts the backup browser with the address", [] {
    Check("tab.openInFallback runs", M()->RunCommand("tab.openInFallback"));
  });
  Do("the fake browser received the address", [] {}, [] {
    std::string got;
    return core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "fallback.out"), &got) &&
           got == SelectedPage(M())->committed_url();
  });
  Then("a browser that is not installed", [] {
#if defined(_WIN32)
    RegDeleteKeyW(HKEY_CURRENT_USER, kFakeBrowserKey);
#endif
    Check("the name is saved", app::Shell::Get().ChangeFallbackBrowser("Nonexistent Browser").empty());
    Check("tab.openInFallback refuses", !M()->RunCommand("tab.openInFallback"));
    Expect("commandbar", "the toast names the browser", "Nonexistent Browser isn\u2019t installed", M()->last_toast());
  });
  Then("tab.print asks Chromium to print the page", [] {
    const int before = engine::PrintRequestsForTest();
    Check("tab.print runs", M()->RunCommand("tab.print"));
    Expect("commandbar", "one print request recorded", std::to_string(before + 1),
           std::to_string(engine::PrintRequestsForTest()));
  });
  Then("window.show and config.open", [] {
    Check("window.show runs", M()->RunCommand("window.show"));
    Check("config.open runs", M()->RunCommand("config.open") && M()->last_action() == "folder");
  });
  Then("cache.empty", [] { Check("cache.empty runs", M()->RunCommand("cache.empty")); });
  Do("cache.empty reports", [] {}, [] { return M()->last_toast() == "Cache emptied"; });
  Then("blocking.toggleSite switches the site off and on", [] {
    const std::string url = SelectedPage(M())->committed_url();
    Check("the site starts with blocking on", !app::site_controls::IsOff(url, false));
    Check("blocking.toggleSite runs", M()->RunCommand("blocking.toggleSite"));
    Check("the site is off", app::site_controls::IsOff(url, false));
    Check("the toast says off", M()->last_toast().find("Ad blocking is off for ") == 0);
    Check("blocking.toggleSite runs again", M()->RunCommand("blocking.toggleSite"));
    Check("the site is on again", !app::site_controls::IsOff(url, false));
    Check("the toast says on", M()->last_toast().find("Ad blocking is on for ") == 0);
  });
  Then("extensions.manage opens Settings", [] {
    Check("extensions.manage runs", M()->RunCommand("extensions.manage") && M()->settings_open());
  });
#if defined(__linux__)
  Then("updates.check opens Settings", [] {
    Check("updates.check runs", M()->RunCommand("updates.check") && M()->settings_open());
  });
#endif
  Then("data.clear and history.clear", [] {
    Check("data.clear runs", M()->RunCommand("data.clear"));
    Check("history.clear runs", M()->RunCommand("history.clear"));
  });

  Then("hold for the owner", [] { platform::Log("commandbar: hold"); });
}

}  // namespace birch::tests
