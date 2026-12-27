// App-level checks for sidebar layout/order, isolated spaces and relaunch.
// These scenarios use only a fresh BIRCH_HOME and the local fixture server.
#include "tests/hooks/hooks.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "app/shell.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "engine/ui_page.h"
#include "include/cef_values.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

struct SidebarIds {
  std::string home;
  std::string home_tab;
  std::string lab;
  std::string folder;
  std::string favorite;
  std::string isolated;
  std::string pinned;
};

void Action(const std::string& action, const std::string& id = {},
            const std::string& target = {}, const std::string& text = {},
            const std::string& extra = {}) {
  core::ui_channel::Message message;
  message.kind = core::ui_channel::Kind::kSidebarAction;
  message.name = "sidebar.action";
  message.action = action;
  message.id = id;
  message.target = target;
  message.text = text;
  message.extra = extra;
  Main()->SidebarAction(message);
}

bool SelectedAndSettled(const std::string& id) {
  return !id.empty() && Main()->selected_id() == id && Settled(SelectedPage(Main()));
}

void ClickSpace(const std::string& id, const std::string& key) {
  SidebarClick(Main(), key, "#spaces button[data-space=\"" + id + "\"]");
}

void Check(const std::string& description, bool ok) {
  Expect("sidebar", description, "yes", YesNo(ok));
}

constexpr char kReadSharedCookie[] =
    "document.cookie.split('; ').includes('birchSpaceFixture=shared')";
constexpr char kReadLabCookie[] =
    "document.cookie.split('; ').includes('birchSpaceFixture=lab')";

void MoveSidebarMouse(int x, int y) {
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("type", "mouseMoved");
  params->SetInt("x", x);
  params->SetInt("y", y);
  if (engine::UiPage* ui = Main()->sidebar_page()) {
    ui->DevToolsForTest("Input.dispatchMouseEvent", params, [](bool, const std::string&) {});
  }
}

void EmulateSidebarScheme(const char* scheme) {
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  CefRefPtr<CefListValue> list = CefListValue::Create();
  CefRefPtr<CefDictionaryValue> feature = CefDictionaryValue::Create();
  feature->SetString("name", "prefers-color-scheme");
  feature->SetString("value", scheme);
  list->SetDictionary(0, feature);
  params->SetList("features", list);
  if (engine::UiPage* ui = Main()->sidebar_page()) {
    ui->DevToolsForTest("Emulation.setEmulatedMedia", params, [](bool, const std::string&) {});
  }
}

std::string ReadClipboardSync() {
#if defined(_WIN32)
  if (!OpenClipboard(nullptr)) return {};
  std::string out;
  if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
    if (const wchar_t* ws = static_cast<const wchar_t*>(GlobalLock(h))) {
      int bytes = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
      if (bytes > 1) {
        out.resize(static_cast<size_t>(bytes - 1));
        WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), bytes, nullptr, nullptr);
      }
      GlobalUnlock(h);
    }
  }
  CloseClipboard();
  return out;
#else
  const char* cmd =
      "if command -v xclip >/dev/null 2>&1; then "
      "xclip -selection clipboard -o 2>/dev/null; "
      "else GDK_BACKEND=x11 python3 -c \"import gi; gi.require_version('Gtk','3.0'); "
      "from gi.repository import Gtk, Gdk; "
      "print(Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD).wait_for_text() or '', end='')\" 2>/dev/null "
      "|| printf '(no clipboard reader: install xclip)'; fi";
  FILE* pipe = popen(cmd, "r");
  if (!pipe) return {};
  std::string out;
  char buf[512];
  while (size_t n = std::fread(buf, 1, sizeof(buf), pipe)) {
    out.append(buf, n);
  }
  pclose(pipe);
  return out;
#endif
}

// Reads the OS clipboard on a worker thread so the CEF UI thread stays free to
// answer X11 SelectionRequest events while Aureo owns the CLIPBOARD selection.
void ReadClipboardStep(const std::string& name, const std::shared_ptr<std::string>& out) {
  auto done = std::make_shared<std::atomic<bool>>(false);
  auto mu = std::make_shared<std::mutex>();
  Do(name,
     [out, done, mu] {
       done->store(false);
       std::thread([out, done, mu] {
         std::string text = ReadClipboardSync();
         {
           std::lock_guard<std::mutex> lock(*mu);
           *out = std::move(text);
         }
         done->store(true);
       }).detach();
     },
     [done] { return done->load(); }, 10000);
}

}  // namespace

BIRCH_TEST_SCENARIO(sidebar) {
  const auto ids = std::make_shared<SidebarIds>();
  const std::string page1 = Site("a") + "/page1.html";
  const std::string page2 = Site("a") + "/page2.html";

  Then("capture initial space", [ids] {
    ids->home = Main()->session().current_space_id;
    ids->favorite = Main()->selected_id().value_or("");
  });
  LoadStep("load shared profile in Home", Main, page1, [page1](const std::string& url) {
    return url == page1;
  });
  EvalStep("write shared login fixture", Main, "shared-cookie",
           "(document.cookie='birchSpaceFixture=shared; Path=/; SameSite=Lax',"
           "document.cookie.split('; ').includes('birchSpaceFixture=shared'))");
  Then("promote the shared tab to a favorite", [ids] {
    Expect("sidebar", "shared fixture cookie set", "true", Value("shared-cookie"));
    Action("item.move", ids->favorite, "favorites");
    Check("favorite added to shared section", Main()->store().IsFavorite(ids->favorite));
  });

  Do("create Home's own tab",
     [ids, page2] { ids->home_tab = Main()->NewTab(page2, true); },
     [ids] { return SelectedAndSettled(ids->home_tab); });

  Then("create and customize an isolated space", [ids] {
    Action("space.create", {}, {}, "Lab");
    ids->lab = Main()->session().current_space_id;
    Action("space.edit", ids->lab, {}, "Lab",
           R"({"icon":"🧪","colors":["#4265AD","#8CB5E4"],"angle":220,"grain":0.35,"brightness":0.4,"separateLogins":true})");
    Action("space.move", ids->lab);
    Action("folder.create", {}, {}, "Experiments");
    const auto* lab = Main()->store().FindSpace(ids->lab);
    Check("space gets its own login profile", lab && lab->profile_id.has_value());
    Check("space moved before Home", Main()->store().state().spaces.front().id == ids->lab);
    Check("space theme updated", lab && lab->theme.angle == 220);
    if (lab && !lab->pinned.empty()) {
      ids->folder = lab->pinned.front().id;
    }
    Check("folder created in Lab", !ids->folder.empty());
  });

  Do("load the same site in Lab",
     [ids, page1] { ids->isolated = Main()->NewTab(page1, true); },
     [ids] { return SelectedAndSettled(ids->isolated); });
  EvalStep("read shared cookie from the isolated profile", Main, "lab-before",
           kReadSharedCookie);
  EvalStep("write isolated login fixture", Main, "lab-cookie",
           "(document.cookie='birchSpaceFixture=lab; Path=/; SameSite=Lax',"
           "document.cookie.split('; ').includes('birchSpaceFixture=lab'))");
  Then("verify isolated cookie context", [] {
    Expect("sidebar", "isolated page cannot see Home cookie", "false",
           Value("lab-before"));
    Expect("sidebar", "isolated profile can store its own cookie", "true",
           Value("lab-cookie"));
  });

  Do("open a second tab in Lab",
     [ids, page2] { ids->pinned = Main()->NewTab(page2, true); },
     [ids] { return SelectedAndSettled(ids->pinned); });
  EvalStep("read isolated cookie from the second tab", Main, "lab-second",
           kReadLabCookie);
  Then("pin the second tab in the folder", [ids] {
    Expect("sidebar", "tabs within Lab share the isolated cookie", "true",
           Value("lab-second"));
    Action("item.move", ids->pinned, ids->folder);
    const auto* folder = Main()->store().FindItem(ids->folder);
    Check("pinned tab moved inside the folder", folder &&
          folder->children.size() == 1 && folder->children.front().id == ids->pinned);
  });
  SidebarMatchesStep("sidebar", "favorite, pinned folder and today order", Main);
  SidebarEvalStep("read the DOM's sidebar ordering", Main, "lab-order",
                  "Array.from(document.querySelectorAll('#tabs li.tab:not(.leaving)'),"
                  "row=>row.dataset.section).join('|')");
  Then("verify the DOM section order", [] {
    Expect("sidebar", "favorite precedes pinned and today", "favorites|pinned|today",
           Value("lab-order"));
  });

  Then("sleep backgound tabs", [ids] {
    Main()->SleepTabs(core::SleepTrigger::kManual);
    Check("visible page stays live", Main()->PageFor(ids->pinned) != nullptr);
    Check("background tab releases its page", Main()->PageFor(ids->isolated) == nullptr);
    Check("sleeping tab keeps its sidebar item", Main()->store().FindItem(ids->isolated));
    // N1: rows report the live state; the app, not the page, decides it.
    std::vector<core::SidebarRow> rows = Main()->store().SidebarRows(Main()->session().current_space_id);
    Main()->FillRowLiveState(&rows);
    bool sel_host = false, live_ok = false, slept_ok = true;
    for (const core::SidebarRow& r : rows) {
      if (r.target_id.empty()) continue;
      if (r.target_id == ids->pinned) live_ok = !r.asleep;
      if (r.target_id == ids->isolated) slept_ok = r.asleep;
      if (r.target_id == Main()->selected_id().value_or("") && !r.asleep && !r.host.empty()) sel_host = true;
    }
    Check("the live visible tab's row is awake", live_ok);
    Check("a slept tab's row is asleep", slept_ok);
    Check("the selected row has a display host", sel_host);
  });

  Do("open the shared favorite while on Lab",
     [ids] { SidebarClick(Main(), "favorite-click", RowSelector(ids->favorite)); },
     [ids] { return SelectedAndSettled(ids->favorite); });
  EvalStep("read favorite profile cookie", Main, "favorite-shared", kReadSharedCookie);
  EvalStep("check favorite has no isolated cookie", Main, "favorite-isolated",
           kReadLabCookie);
  Then("verify favorite uses the shared profile after waking", [ids] {
    Expect("sidebar", "favorite still sees Home cookie", "true", Value("favorite-shared"));
    Expect("sidebar", "favorite cannot see Lab cookie", "false", Value("favorite-isolated"));
    Main()->SelectTab(ids->pinned);
  });

  Do("click Home's space icon", [ids] { ClickSpace(ids->home, "home-click"); },
     [ids] {
       return Main()->session().current_space_id == ids->home &&
              SelectedAndSettled(ids->home_tab);
     });
  SidebarMatchesStep("sidebar", "Home has only its own tabs and shared favorite", Main);
  Do("click Lab's space icon", [ids] { ClickSpace(ids->lab, "lab-click"); },
     [ids] {
       return Main()->session().current_space_id == ids->lab &&
              SelectedAndSettled(ids->pinned);
     });
  Then("verify last tab selection for each space", [ids] {
    Check("Home selection remembered", Main()->session().SelectedIn(ids->home) == ids->home_tab);
    Check("Lab selection remembered", Main()->session().SelectedIn(ids->lab) == ids->pinned);
  });

  Then("archive stale today tabs", [ids, page1] {
    auto& store = Main()->store();
    const std::string archived = store.AddTab(ids->lab, page1, "Stale fixture");
    const auto old = core::NowSeconds() - 48 * 3600;
    store.Touch(archived, old);
    store.Touch(ids->pinned, old);
    store.Touch(ids->home_tab, old);
    Action("archive.now");
    Check("stale today tab leaves the store", !store.FindItem(archived));
    Check("pinned tab and other space's selection stay",
          store.FindItem(ids->pinned) && store.FindItem(ids->home_tab));

    std::string text;
    std::string error;
    std::vector<core::ArchivedTab> archive;
    const auto file = core::JoinPath(app::Shell::Get().profile_dir(), "archive.json");
    Check("archive.json records the stale tab's original space",
          core::ReadFileUtf8Path(file, &text) &&
              core::DecodeArchive(text, &archive, &error) && archive.size() == 1 &&
              archive.front().space_id == ids->lab && archive.front().url == page1);
  });

  Then("open the archive from another space", [ids] {
    Main()->SelectSpace(ids->home);
    Main()->RunCommand("library.archive");
  });
  SidebarEvalStep("read the archived tab", Main, "archived-title",
                  "document.querySelector('#archive[open] li button')?.title");
  Then("verify the archive row and simulate another window archiving a tab", [page1, ids] {
    Expect("sidebar", "archived row links to the saved address", page1, Value("archived-title"));
    const auto file = core::JoinPath(app::Shell::Get().profile_dir(), "archive.json");
    std::vector<core::ArchivedTab> entries;
    std::string text, error;
    if (core::ReadFileUtf8Path(file, &text) && core::DecodeArchive(text, &entries, &error)) {
      entries.insert(entries.begin(), {page1, "Another tab", ids->lab, core::NowSeconds()});
      core::WriteFileAtomic(file, core::EncodeArchive(entries));
    }
  });
  SidebarClickStep("try removing the stale archive row", Main, "stale-row",
                   "#archive-rows li button:last-child");
  SidebarEvalStep("read refreshed archive", Main, "entry-count",
                  "document.querySelectorAll('#archive-rows li').length");
  Then("verify stale click removed neither entry", [] {
    Expect("sidebar", "refreshed archive row count", "2", Value("entry-count"));
  });
  SidebarClickStep("remove the first entry", Main, "remove-row", "#archive-rows li button:last-child");
  SidebarClickStep("restore the remaining entry", Main, "restore-row", "#archive-rows li button:first-child");
  Do("wait for restored tab", [] {}, [page1, ids] {
    const auto* page = SelectedPage(Main());
    return Main()->session().current_space_id == ids->lab && page && page->committed_url() == page1;
  });
  Then("verify the archive after restoring", [ids] {
    const auto file = core::JoinPath(app::Shell::Get().profile_dir(), "archive.json");
    std::vector<core::ArchivedTab> entries;
    std::string text, error;
    Check("restored entry removed from disk", core::ReadFileUtf8Path(file, &text) &&
          core::DecodeArchive(text, &entries, &error) && entries.empty());
    Main()->SelectTab(ids->pinned);
  });

  SidebarClickStep("open the empty archive from sidebar actions", Main, "archive-from-menu", "#show-archive");
  SidebarEvalStep("read the empty archive message", Main, "empty-archive",
                  "document.querySelector('#archive[open] #archive-message')?.textContent");
  Then("verify the archive is empty", [] {
    Expect("sidebar", "empty archive message", "No archived tabs", Value("empty-archive"));
  });
  SidebarClickStep("dismiss the empty archive", Main, "close-archive", "#close-archive");

  const std::string hold = platform::Env("BIRCH_HOLD");
  if (!hold.empty()) {
    Then("show sidebar for screenshot", [] { platform::Log("sidebar: hold"); });
    Sleep(std::stoi(hold) * 1000);
  }

  // ---- Copy Link button, hover fade, toast, clipboard and Ctrl+Shift+C ----
  const auto pill_pos = std::make_shared<std::pair<int, int>>(120, 60);
  const auto clip = std::make_shared<std::string>();
  const auto blank_id = std::make_shared<std::string>();
  SidebarEvalStep("check copy button hidden at rest and locate pill", Main, "copy-rest",
                  "(()=>{const p=document.getElementById('address-pill').getBoundingClientRect();"
                  "const b=document.getElementById('copy-link');"
                  "return (b.hidden?'hidden':'shown')+'|'+Math.round(p.left+p.width/2)+'|'+Math.round(p.top+p.height/2);})()");
  Then("verify copy button is hidden at rest", [pill_pos] {
    const std::string v = Value("copy-rest");
    Expect("sidebar", "copy button is hidden at rest", "yes",
           YesNo(StartsWith(v, "hidden|")));
    size_t a = v.find('|'), b = a == std::string::npos ? std::string::npos : v.find('|', a + 1);
    if (a != std::string::npos && b != std::string::npos) {
      pill_pos->first = std::atoi(v.c_str() + a + 1);
      pill_pos->second = std::atoi(v.c_str() + b + 1);
    }
  });
  Then("hover over address pill", [pill_pos] {
    MoveSidebarMouse(pill_pos->first, pill_pos->second);
  });
  Sleep(250);
  SidebarEvalStep("check copy button visible and geometry on hover", Main, "copy-hover",
                  "(()=>{const b=document.getElementById('copy-link');"
                  "const inp=document.getElementById('address').getBoundingClientRect();"
                  "const r=b.getBoundingClientRect();"
                  "const sb=document.getElementById('site-button');const sc=document.getElementById('site-controls');"
                  "const next=sb&&!sb.hidden?sb:(sc&&!sc.hidden?sc:null);"
                  "const sr=next?next.getBoundingClientRect():null;"
                  "const gapIn=Math.round(r.left-inp.right);"
                  "const gapOut=sr?Math.round(sr.left-r.right):1;"
                  "return [!b.hidden,getComputedStyle(b).opacity,b.getAttribute('aria-label'),"
                  "b.title,Math.round(r.width),Math.round(r.height),gapIn,gapOut,"
                  "document.documentElement.classList.contains('dark')].join('|');})()");
  Then("verify copy button geometry, tooltip and light appearance", [] {
    Expect("sidebar", "copy button hover state, geometry and tooltip",
           "true|1|Copy link|Copy link (Ctrl+Shift+C)|24|24|4|1|false",
           Value("copy-hover"));
  });
  if (!hold.empty()) {
    Then("hover screenshot (light)", [] { platform::Log("sidebar: hover-light"); });
    Sleep(1200);
    Then("switch sidebar to dark for hover screenshot", [] { EmulateSidebarScheme("dark"); });
    Sleep(400);
    SidebarEvalStep("verify dark class on hover", Main, "copy-hover-dark",
                    "document.documentElement.classList.contains('dark')+'|'+(!document.getElementById('copy-link').hidden)");
    Then("hover screenshot (dark)", [] {
      Expect("sidebar", "copy button stays visible in dark mode", "true|true", Value("copy-hover-dark"));
      platform::Log("sidebar: hover-dark");
    });
    Sleep(1200);
    Then("restore light scheme", [] { EmulateSidebarScheme("light"); });
    Sleep(200);
  }
  Then("move pointer off address pill", [] { MoveSidebarMouse(4, 4); });
  Sleep(250);
  SidebarEvalStep("check copy button hides on pointer leave", Main, "copy-leave",
                  "document.getElementById('copy-link').hidden?'hidden':'shown'");
  Then("verify copy button hidden after leave", [] {
    Expect("sidebar", "copy button fades out on leave", "hidden", Value("copy-leave"));
  });

  Then("hover address pill to click copy button", [pill_pos] {
    MoveSidebarMouse(pill_pos->first, pill_pos->second);
  });
  Sleep(250);
  SidebarClickStep("click copy link button", Main, "copy-click", "#copy-link");
  SidebarEvalStep("wait for Link copied toast", Main, "copy-toast",
                  "new Promise(done=>{let n=0;(function go(){const t=document.getElementById('toast');"
                  "if((!t||t.hidden)&&n++<30){setTimeout(go,50);return}"
                  "done(t&&!t.hidden?t.textContent:'hidden');})()})");
  Sleep(150);
  ReadClipboardStep("read clipboard after clicking copy button", clip);
  Then("verify click copied exact URL and showed toast", [clip, page2] {
    Expect("sidebar", "toast text after clicking copy button", "Link copied", Value("copy-toast"));
    Expect("sidebar", "clipboard holds active URL after click", page2, *clip);
  });
  Then("move pointer away after copy click", [] { MoveSidebarMouse(4, 4); });

  Do("switch to favorite for Ctrl+Shift+C check", [ids] { Main()->SelectTab(ids->favorite); },
     [ids] { return SelectedAndSettled(ids->favorite); });
  Then("press Ctrl+Shift+C on another page", [] {
    Check("Ctrl+Shift+C handled", Main()->HandleStroke("ctrl+shift+c"));
    Expect("sidebar", "Ctrl+Shift+C shows Link copied toast", "Link copied", Main()->last_toast());
  });
  Sleep(150);
  ReadClipboardStep("read clipboard after Ctrl+Shift+C", clip);
  Then("verify Ctrl+Shift+C copied exact URL", [clip, page1] {
    Expect("sidebar", "clipboard holds favorite URL after Ctrl+Shift+C", page1, *clip);
  });

  Do("open blank tab for absent copy button check",
     [blank_id] { *blank_id = Main()->NewTab("about:blank", true); },
     [blank_id] { return Main()->selected_id() == *blank_id && SelectedPage(Main()) && SelectedPage(Main())->HasBrowser(); });
  Sleep(250);
  Then("hover address pill on blank tab", [pill_pos] {
    MoveSidebarMouse(pill_pos->first, pill_pos->second);
  });
  Sleep(250);
  SidebarEvalStep("check copy button absent on blank tab", Main, "copy-blank",
                  "document.getElementById('copy-link').hidden?'hidden':'shown'");
  Then("verify copy button absent and tab.copyURL ignored on blank tab", [blank_id, ids] {
    Expect("sidebar", "copy button absent on blank tab hover", "hidden", Value("copy-blank"));
    Check("tab.copyURL returns false on blank tab", !Main()->RunCommand("tab.copyURL"));
    MoveSidebarMouse(4, 4);
    Main()->CloseTab(*blank_id);
    Main()->SelectTab(ids->pinned);
  });
  Do("wait for pinned tab before continuing", [] {},
     [ids] { return SelectedAndSettled(ids->pinned); });

  // ---- Row context menus (normal, pinned, favorite) & −/× button -------------
  const auto rm1 = std::make_shared<std::string>();
  const auto rm2 = std::make_shared<std::string>();
  const auto dup_id = std::make_shared<std::string>();
  const std::string rm_url1 = Site("b") + "/page1.html";
  const std::string rm_url2 = Site("b") + "/page2.html";

  Do("create rm1 and settle",
     [rm1, rm_url1] { *rm1 = Main()->NewTab(rm_url1, true); },
     [rm1] { return SelectedAndSettled(*rm1); });
  Do("create rm2 and settle",
     [rm2, rm_url2] { *rm2 = Main()->NewTab(rm_url2, true); },
     [rm2] { return SelectedAndSettled(*rm2); });
  Do("select rm1 so rm2 is loaded and off-screen",
     [rm1] { Main()->SelectTab(*rm1); },
     [rm1] { return SelectedAndSettled(*rm1); });
  Sleep(250);

  SidebarEvalStep("open row menu on normal tab rm2", Main, "menu-normal",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab[data-kind=\"today\"]:not(.selected)');"
                  "if (!li) return 'NO_ROW';"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:Math.round(r.left+20),clientY:Math.round(r.top+r.height/2)}));"
                  "const m = document.getElementById('row-menu');"
                  "if (!m || m.hidden) return 'HIDDEN';"
                  "return [...m.children].map(el => el.getAttribute('role')==='separator'?'---':el.textContent+(el.disabled?'[disabled]':'')).join('|');"
                  "})()");
  Then("verify normal tab menu items match Mac", [] {
    Expect("sidebar", "normal tab row menu matches Mac",
           "Open in Split View|---|Copy Link|Duplicate|---|Pin Tab|Add to Favorites|Move to Space|Rename\xE2\x80\xA6|---|Put Tab to Sleep|Put Other Tabs to Sleep|Close Tab",
           Value("menu-normal"));
  });

  if (!hold.empty()) {
    Then("row menu screenshot (light)", [] { platform::Log("sidebar: rowmenu-light"); });
    Sleep(1200);
    Then("switch sidebar to dark for row menu screenshot", [] { EmulateSidebarScheme("dark"); });
    Sleep(400);
    SidebarEvalStep("verify dark class with row menu open", Main, "menu-dark-check",
                    "document.documentElement.classList.contains('dark')+'|'+(!document.getElementById('row-menu').hidden)");
    Then("row menu screenshot (dark)", [] {
      Expect("sidebar", "row menu stays visible in dark mode", "true|true", Value("menu-dark-check"));
      platform::Log("sidebar: rowmenu-dark");
    });
    Sleep(1200);
    Then("restore light scheme after row menu", [] { EmulateSidebarScheme("light"); });
    Sleep(200);
  }

  SidebarEvalStep("test keyboard navigation and submenu in row menu", Main, "menu-keys",
                  "(() => {"
                  "const m = document.getElementById('row-menu');"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowDown',bubbles:true}));"
                  "const active1 = document.activeElement?.textContent;"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowRight',bubbles:true}));"
                  "const sub = document.querySelector('.row-submenu');"
                  "const subOpen = Boolean(sub && !sub.hidden);"
                  "const subFirst = sub ? sub.querySelector('button')?.textContent : '';"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));"
                  "const subClosed = !document.querySelector('.row-submenu');"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'ArrowDown',bubbles:true}));"
                  "const active2 = document.activeElement?.textContent;"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));"
                  "return [active1, subOpen, subFirst, subClosed, active2, m.hidden].join('|');"
                  "})()");
  Then("verify row menu keyboard navigation", [] {
    Expect("sidebar", "row menu keyboard and submenu navigation",
           "Open in Split View|true|Beside Current Tab|true|Copy Link|true",
           Value("menu-keys"));
  });

  // Opened while the menu itself is still arriving: the submenu is placed from
  // the window, not from the moving menu, and a press in it is not "outside".
  SidebarEvalStep("submenu placed during the menu's entrance", Main, "submenu-place",
                  "(async () => {"
                  "const li = document.querySelector('#tabs li.tab[data-kind=\"today\"]:not(.selected)');"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const m = document.getElementById('row-menu');"
                  "m.querySelector('[aria-haspopup]').click();"
                  "const sub = document.querySelector('.row-submenu');"
                  "sub.getAnimations().forEach(a => a.finish());"
                  "const at = () => { const b = sub.getBoundingClientRect(); return [b.left, b.top].map(Math.round).join(); };"
                  "const first = at();"
                  "await new Promise(done => setTimeout(done, 400));"
                  "const still = first === at();"
                  "const b = sub.getBoundingClientRect();"
                  "const inside = b.left >= 0 && b.top >= 0 && b.right <= innerWidth && b.bottom <= innerHeight;"
                  "sub.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true}));"
                  "const kept = !m.hidden;"
                  "document.body.dispatchEvent(new PointerEvent('pointerdown',{bubbles:true}));"
                  "const closed = m.hidden;"
                  "await new Promise(done => setTimeout(done, 400));"
                  "return [still, inside, kept, closed, !document.querySelector('.row-submenu')].join('|');"
                  "})()");
  Then("verify the submenu's place", [] {
    Expect("sidebar", "a submenu stands still, inside the window, and belongs to its menu",
           "true|true|true|true|true", Value("submenu-place"));
  });

  SidebarEvalStep("click Copy Link in row menu for unselected rm2", Main, "menu-copy",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab[data-kind=\"today\"]:not(.selected)');"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const btn = [...document.querySelectorAll('#row-menu button')].find(b=>b.textContent==='Copy Link');"
                  "btn?.click(); return btn?'clicked':'missing';"
                  "})()");
  Sleep(150);
  ReadClipboardStep("read clipboard after row menu Copy Link", clip);
  Then("verify row menu Copy Link copied rm2 URL", [clip, rm_url2] {
    Expect("sidebar", "row menu Copy Link clicked", "clicked", Value("menu-copy"));
    Expect("sidebar", "row menu Copy Link toast", "Link copied", Main()->last_toast());
    Expect("sidebar", "clipboard holds rm2 URL", rm_url2, *clip);
  });

  SidebarEvalStep("click Duplicate in row menu for rm2", Main, "menu-dup",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab[data-kind=\"today\"]:not(.selected)');"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const btn = [...document.querySelectorAll('#row-menu button')].find(b=>b.textContent==='Duplicate');"
                  "btn?.click(); return btn?'clicked':'missing';"
                  "})()");
  Do("wait for duplicated tab to settle", [dup_id] {
    *dup_id = Main()->selected_id().value_or("");
  }, [dup_id, rm2] {
    return !dup_id->empty() && *dup_id != *rm2 && SelectedAndSettled(*dup_id);
  });
  Then("verify Duplicate inserted right after source and close dup", [rm2, dup_id, rm_url2] {
    const auto* lab = Main()->store().FindSpace(Main()->session().current_space_id);
    bool right_after = false;
    if (lab) {
      for (size_t i = 0; i + 1 < lab->today.size(); ++i) {
        if (lab->today[i].id == *rm2 && lab->today[i + 1].id == *dup_id) {
          right_after = true;
        }
      }
    }
    Check("Duplicate opens right after source tab", right_after);
    const auto* dup_item = Main()->store().FindItem(*dup_id);
    Expect("sidebar", "duplicated tab URL matches source", rm_url2,
           dup_item && dup_item->url ? *dup_item->url : "");
    Main()->CloseTab(*dup_id);
    Main()->SelectTab(*rm2);
  });
  Do("wait for rm2 selected before Ctrl+D", [] {}, [rm2] { return SelectedAndSettled(*rm2); });
  Then("Ctrl+D pins rm2", [rm2] {
    Check("Ctrl+D toggles pin on rm2", Main()->HandleStroke("ctrl+d"));
    Check("rm2 is now pinned", Main()->store().IsPinned(*rm2));
  });
  Sleep(250);
  SidebarEvalStep("check minus action button on loaded pinned rm2", Main, "btn-unload",
                  "(() => {"
                  "const b = document.querySelector('#tabs li.tab[data-kind=\"pinned\"].selected .close');"
                  "return b ? [b.dataset.mode, b.title, b.querySelector('use')?.getAttribute('href')].join('|') : 'MISSING';"
                  "})()");
  Then("verify loaded pinned tab button is unload minus", [] {
    Expect("sidebar", "loaded pinned tab action button is minus / Unload Tab",
           "unload|Unload Tab|shared/icons.svg#minimize", Value("btn-unload"));
  });

  // Move pinned rm2 away from pinned_url so Go Back / Pin Instead show up.
  EvalPageStep("navigate pinned rm2 to page1", [] { return SelectedPage(Main()); }, "rm2-nav",
               "location.href='/page1.html';'nav'");
  Do("rm2 settled on page1", [] {}, [rm_url1] {
    return SelectedPage(Main()) && SelectedPage(Main())->committed_url() == rm_url1 && Settled(SelectedPage(Main()));
  }, 15000);
  SidebarEvalStep("open row menu on moved pinned tab rm2", Main, "menu-pinned",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab[data-kind=\"pinned\"].selected');"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const m = document.getElementById('row-menu');"
                  "const list = [...m.children].map(el => el.getAttribute('role')==='separator'?'---':el.textContent+(el.disabled?'[disabled]':'')).join('|');"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));"
                  "return list;"
                  "})()");
  Then("verify pinned tab row menu matches Mac", [] {
    Expect("sidebar", "pinned tab row menu matches Mac",
           "Open in Split View|---|Copy Link|Duplicate|---|Unpin Tab|Add to Favorites|Move to Space|Rename\xE2\x80\xA6|Go Back to Pinned Page|Pin This Page Instead|---|Put Other Tabs to Sleep|Put Tab to Sleep|Close and Unpin",
           Value("menu-pinned"));
  });
  Then("test Go Back to Pinned Page and Pin This Page Instead", [rm2] {
    Action("tab.backToPinned", *rm2);
  });
  Do("rm2 returns to pinned_url page2", [] {}, [rm2, rm_url2] {
    return SelectedPage(Main()) && SelectedPage(Main())->committed_url() == rm_url2 && Settled(SelectedPage(Main()));
  }, 15000);
  EvalPageStep("navigate rm2 to page1 again for Pin This Page Instead", [] { return SelectedPage(Main()); }, "rm2-nav2",
               "location.href='/page1.html';'nav'");
  Do("rm2 settled on page1 again", [] {}, [rm_url1] {
    return SelectedPage(Main()) && SelectedPage(Main())->committed_url() == rm_url1 && Settled(SelectedPage(Main()));
  }, 15000);
  Then("Pin This Page Instead updates pinned_url", [rm2, rm_url1] {
    Action("tab.pinHere", *rm2);
    const auto* item = Main()->store().FindItem(*rm2);
    Expect("sidebar", "pinned_url updated to current page", rm_url1,
           item && item->pinned_url ? *item->pinned_url : "");
  });
  Sleep(200);

  // Click "−" to unload pinned rm2, test 350ms cooldown, then click "×" to Close and Unpin.
  SidebarEvalStep("click minus and immediately double-click within cooldown", Main, "btn-cooldown",
                  "new Promise(done => {"
                  "const rows = [...document.querySelectorAll('#tabs li.tab[data-kind=\"pinned\"]')];"
                  "const li = rows[rows.length - 1];"
                  "const b = li ? li.querySelector('.close') : null;"
                  "if (!b) { done('MISSING'); return; }"
                  "const obs = new MutationObserver(() => {"
                  "  if (b.dataset.mode === 'close') {"
                  "    obs.disconnect();"
                  "    b.click();"
                  "    done([b.dataset.mode, b.title, b.querySelector('use')?.getAttribute('href')].join('|'));"
                  "  }"
                  "});"
                  "obs.observe(b, { attributes: true, attributeFilter: ['data-mode'] });"
                  "b.click();"
                  "})");
  Sleep(100);
  Then("verify minus unloaded rm2 and cooldown protected x", [rm2] {
    Expect("sidebar", "asleep pinned tab button flipped to x / Close and Unpin",
           "close|Close and Unpin|shared/icons.svg#close-sm", Value("btn-cooldown"));
    Check("minus unloaded rm2 page", Main()->PageFor(*rm2) == nullptr);
    Check("cooldown ignored immediate click within 350ms", Main()->store().IsPinned(*rm2));
  });
  Sleep(450);
  Do("click x after cooldown to Close and Unpin rm2", [rm2] {
    SidebarClick(Main(), "click-unpin", "#tabs li.tab[data-target=\"" + *rm2 + "\"] .close");
  }, [rm2] { return Main()->store().FindItem(*rm2) == nullptr; }, 10000);
  Then("verify x after cooldown closed and unpinned rm2", [rm2] {
    Check("Close and Unpin removed rm2 from store", Main()->store().FindItem(*rm2) == nullptr);
  });

  // Favorite tile menu check.
  SidebarEvalStep("open row menu on favorite tile", Main, "menu-fav",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab.favorite');"
                  "if (!li) return 'NO_FAV';"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:Math.round(r.left+10),clientY:Math.round(r.top+10)}));"
                  "const m = document.getElementById('row-menu');"
                  "const list = [...m.children].map(el => el.getAttribute('role')==='separator'?'---':el.textContent+(el.disabled?'[disabled]':'')).join('|');"
                  "document.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true}));"
                  "return list;"
                  "})()");
  Then("verify favorite tile row menu matches Mac", [] {
    Expect("sidebar", "favorite tile row menu matches Mac",
           "Copy Link|Duplicate|---|Remove from Favorites|---|Put Other Tabs to Sleep|Put Tab to Sleep",
           Value("menu-fav"));
  });

  // Cross-profile Move to Space: refused while live, succeeds after Put Tab to Sleep.
  Then("cross-profile Move to Space refused while rm1 is live", [rm1, ids] {
    Action("tab.moveToSpace", *rm1, ids->home);
    Check("live rm1 stayed in Lab", Main()->store().SpaceOf(*rm1) &&
                                        Main()->store().SpaceOf(*rm1)->id == ids->lab);
    Main()->SelectTab(ids->pinned);
  });
  Do("select pinned before sleeping rm1", [] {}, [ids] { return SelectedAndSettled(ids->pinned); });
  Then("Put Tab to Sleep unloads rm1 and allows Move to Space", [rm1, ids] {
    Action("tab.sleep", *rm1);
    Check("tab.sleep unloaded rm1", Main()->PageFor(*rm1) == nullptr);
    Check("rm1 remains in sidebar", Main()->store().FindItem(*rm1) != nullptr);
    Action("tab.moveToSpace", *rm1, ids->home);
    Check("asleep rm1 moved to Home", Main()->store().SpaceOf(*rm1) &&
                                         Main()->store().SpaceOf(*rm1)->id == ids->home);
    app::Shell::Get().SaveNow();
    std::string state_json;
    core::ReadFileUtf8Path(core::JoinPath(platform::ProfileDir(), "state.json"), &state_json);
    Check("state.json saved after Move to Space", state_json.find(*rm1) != std::string::npos);
    Main()->CloseTab(*rm1);
  });
  Then("Put Other Tabs to Sleep sleeps remaining background tabs", [ids] {
    Action("tab.sleepOthers", ids->pinned);
    Check("tab.sleepOthers keeps pinned selected", Main()->selected_id() == ids->pinned);
    Check("tab.sleepOthers showed sleep toast",
          Main()->last_toast() == "The other tabs are already asleep" ||
          EndsWith(Main()->last_toast(), " asleep"));
  });
  Sleep(250);

  // ---- Folder context menu & inline rename (tabs + folders) ------------------
  SidebarEvalStep("open folder context menu on Experiments", Main, "menu-folder",
                  "(() => {"
                  "const li = [...document.querySelectorAll('#tabs li.folder')].find(e => e.querySelector('.title')?.textContent === 'Experiments');"
                  "if (!li) return 'NO_FOLDER';"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:Math.round(r.left+20),clientY:Math.round(r.top+r.height/2)}));"
                  "const m = document.getElementById('row-menu');"
                  "if (!m || m.hidden) return 'HIDDEN';"
                  "return [...m.children].map(el => el.getAttribute('role')==='separator'?'---':el.textContent+(el.disabled?'[disabled]':'')).join('|');"
                  "})()");
  Then("verify folder menu items match Mac", [] {
    Expect("sidebar", "folder row menu matches Mac",
           "New Folder Inside|Rename\xE2\x80\xA6|---|Remove Folder (Keep Tabs)",
           Value("menu-folder"));
  });
  if (!hold.empty()) {
    Then("folder menu screenshot (light)", [] { platform::Log("sidebar: foldermenu-light"); });
    Sleep(1200);
    Then("switch sidebar to dark for folder menu screenshot", [] { EmulateSidebarScheme("dark"); });
    Sleep(400);
    SidebarEvalStep("verify dark class with folder menu open", Main, "foldermenu-dark-check",
                    "document.documentElement.classList.contains('dark')+'|'+(!document.getElementById('row-menu').hidden)");
    Then("folder menu screenshot (dark)", [] {
      Expect("sidebar", "folder menu stays visible in dark mode", "true|true", Value("foldermenu-dark-check"));
      platform::Log("sidebar: foldermenu-dark");
    });
    Sleep(1200);
    Then("restore light scheme after folder menu", [] { EmulateSidebarScheme("light"); });
    Sleep(200);
  }

  const auto sub_folder = std::make_shared<std::string>();
  const auto tmp_tab = std::make_shared<std::string>();
  SidebarEvalStep("click New Folder Inside", Main, "folder-inside",
                  "(() => {"
                  "const btn = [...document.querySelectorAll('#row-menu button')].find(b=>b.textContent==='New Folder Inside');"
                  "btn?.click(); return btn?'clicked':'missing';"
                  "})()");
  Do("wait for nested folder and inline rename input", [] {}, [ids, sub_folder] {
    const auto* f = Main()->store().FindItem(ids->folder);
    if (f) {
      for (const auto& ch : f->children) {
        if (ch.is_folder) *sub_folder = ch.id;
      }
    }
    return !sub_folder->empty();
  });
  SidebarEvalStep("commit nested folder rename via Enter", Main, "nested-enter",
                  "new Promise(done => {"
                  "let n = 0;"
                  "(function wait() {"
                  "  const inp = document.querySelector('#tabs li.folder.renaming input.rename-input');"
                  "  if (!inp && n++ < 40) { setTimeout(wait, 25); return; }"
                  "  if (!inp) { done('NO_INPUT'); return; }"
                  "  const initial = inp.value;"
                  "  inp.value = '  Nested  ';"
                  "  inp.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));"
                  "  done(initial + '|' + Boolean(document.querySelector('#tabs li.folder.renaming')));"
                  "})();"
                  "})");
  Do("wait for nested folder rename saved", [] {}, [sub_folder] {
    const auto* f = Main()->store().FindItem(*sub_folder);
    return f && f->title == "Nested";
  });
  Then("verify New Folder Inside created and renamed subfolder", [sub_folder] {
    Expect("sidebar", "folder menu clicked", "clicked", Value("folder-inside"));
    Expect("sidebar", "New Folder Inside opened inline rename with New Folder",
           "New Folder|false", Value("nested-enter"));
    const auto* f = Main()->store().FindItem(*sub_folder);
    Check("nested folder renamed to Nested", f && f->title == "Nested");
  });

  // Put a temporary pinned tab inside Nested, then Remove Folder (Keep Tabs).
  Do("create and move temp tab into Nested", [tmp_tab, sub_folder, page1] {
    *tmp_tab = Main()->NewTab(page1, false);
    core::SidebarDestination dest{core::SidebarSection::kFolder, Main()->session().current_space_id, *sub_folder};
    Main()->store().MoveItem(*tmp_tab, dest);
    Main()->SynchronizeSidebar();
  }, [tmp_tab, sub_folder] {
    const auto* f = Main()->store().FindItem(*sub_folder);
    return f && f->children.size() == 1 && f->children.front().id == *tmp_tab;
  });
  Sleep(150);
  SidebarEvalStep("click Remove Folder (Keep Tabs) on Nested", Main, "folder-ungroup",
                  "(() => {"
                  "const li = [...document.querySelectorAll('#tabs li.folder')].find(e => e.querySelector('.title')?.textContent === 'Nested');"
                  "if (!li) return 'NO_SUB';"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const btn = [...document.querySelectorAll('#row-menu button')].find(b=>b.textContent==='Remove Folder (Keep Tabs)');"
                  "btn?.click(); return btn?'clicked':'missing';"
                  "})()");
  Do("wait for ungroup", [] {}, [sub_folder] { return Main()->store().FindItem(*sub_folder) == nullptr; });
  Then("verify Remove Folder (Keep Tabs) kept temp tab in Experiments and remove temp tab", [ids, tmp_tab] {
    Expect("sidebar", "Remove Folder clicked", "clicked", Value("folder-ungroup"));
    const auto* parent = Main()->store().FindItem(ids->folder);
    Check("ungroup kept child tab inside parent folder",
          parent && parent->children.size() == 2 && parent->children[1].id == *tmp_tab);
    Action("tab.closeUnpin", *tmp_tab);
  });
  Do("wait for temp tab removed", [] {}, [tmp_tab] { return Main()->store().FindItem(*tmp_tab) == nullptr; });

  // Double-click tab row to inline rename, Escape cancels, empty restores page title, Enter commits.
  SidebarEvalStep("folder Rename menu item + Escape cancels", Main, "folder-esc",
                  "(() => {"
                  "const li = [...document.querySelectorAll('#tabs li.folder')].find(e => e.querySelector('.title')?.textContent === 'Experiments');"
                  "if (!li) return 'NO_FOLDER';"
                  "const r = li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:20,clientY:Math.round(r.top+r.height/2)}));"
                  "const btn = [...document.querySelectorAll('#row-menu button')].find(b=>b.textContent==='Rename\\u2026');"
                  "btn?.click();"
                  "const inp = li.querySelector('input.rename-input');"
                  "if (!inp) return 'NO_INPUT';"
                  "const initial = inp.value;"
                  "inp.value = 'Canceled Name';"
                  "inp.dispatchEvent(new KeyboardEvent('keydown',{key:'Escape',bubbles:true,cancelable:true}));"
                  "return initial + '|' + li.classList.contains('renaming') + '|' + li.querySelector('.title').textContent;"
                  "})()");
  Then("verify Escape canceled folder rename", [ids] {
    Expect("sidebar", "Escape cancels folder rename", "Experiments|false|Experiments", Value("folder-esc"));
    Expect("sidebar", "store kept Experiments folder title", "Experiments",
           Main()->store().FindItem(ids->folder)->title);
  });

  SidebarEvalStep("double-click folder row to rename and restore", Main, "folder-dbl",
                  "(() => {"
                  "const li = [...document.querySelectorAll('#tabs li.folder')].find(e => e.querySelector('.title')?.textContent === 'Experiments');"
                  "if (!li) return 'NO_FOLDER';"
                  "li.dispatchEvent(new MouseEvent('dblclick',{bubbles:true,cancelable:true}));"
                  "const inp = li.querySelector('input.rename-input');"
                  "if (!inp) return 'NO_INPUT';"
                  "const sameFont = getComputedStyle(inp).fontSize === getComputedStyle(li).fontSize;"
                  "inp.value = '  Renamed Folder  ';"
                  "inp.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));"
                  "return String(sameFont);"
                  "})()");
  Do("wait for folder renamed to Renamed Folder", [] {}, [ids] {
    const auto* f = Main()->store().FindItem(ids->folder);
    return f && f->title == "Renamed Folder";
  });
  Then("rename folder back to Experiments", [ids] {
    Expect("sidebar", "rename input inherits row font size", "true", Value("folder-dbl"));
    Action("item.rename", ids->folder, "", "Experiments");
  });
  Do("wait for folder restored to Experiments", [] {}, [ids] {
    const auto* f = Main()->store().FindItem(ids->folder);
    return f && f->title == "Experiments";
  });

  SidebarEvalStep("double-click pinned tab to start inline rename", Main, "tab-dbl-open",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab[data-kind=\"pinned\"]');"
                  "if (!li) return 'NO_TAB';"
                  "li.dispatchEvent(new MouseEvent('dblclick',{bubbles:true,cancelable:true}));"
                  "const inp = li.querySelector('input.rename-input');"
                  "return inp ? (document.activeElement===inp) + '|' + li.draggable : 'NO_INPUT';"
                  "})()");
  Then("verify double-click opened focused rename input on tab", [] {
    Expect("sidebar", "tab double-click focuses input and disables drag", "true|false", Value("tab-dbl-open"));
  });
  if (!hold.empty()) {
    Then("inline rename screenshot (light)", [] { platform::Log("sidebar: rename-light"); });
    Sleep(1200);
    Then("switch sidebar to dark for inline rename screenshot", [] { EmulateSidebarScheme("dark"); });
    Sleep(400);
    SidebarEvalStep("verify dark class with inline rename open", Main, "rename-dark-check",
                    "document.documentElement.classList.contains('dark')+'|'+Boolean(document.querySelector('#tabs li.renaming input.rename-input'))");
    Then("inline rename screenshot (dark)", [] {
      Expect("sidebar", "inline rename stays visible in dark mode", "true|true", Value("rename-dark-check"));
      platform::Log("sidebar: rename-dark");
    });
    Sleep(1200);
    Then("restore light scheme after inline rename", [] { EmulateSidebarScheme("light"); });
    Sleep(200);
  }
  SidebarEvalStep("commit custom tab title via Enter", Main, "tab-rename-enter",
                  "(() => {"
                  "const inp = document.querySelector('#tabs li.tab.renaming input.rename-input');"
                  "if (!inp) return 'NO_INPUT';"
                  "inp.value = '  Custom Tab  ';"
                  "inp.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));"
                  "return 'sent';"
                  "})()");
  Do("wait for tab custom_title Custom Tab", [] {}, [ids] {
    const auto* it = Main()->store().FindItem(ids->pinned);
    return it && it->custom_title == "Custom Tab";
  });
  SidebarEvalStep("verify tab DOM shows custom title and empty restores page title", Main, "tab-rename-empty",
                  "(() => {"
                  "const li = document.querySelector('#tabs li.tab[data-kind=\"pinned\"]');"
                  "if (!li) return 'NO_TAB';"
                  "const shown = li.querySelector('.title').textContent;"
                  "li.dispatchEvent(new MouseEvent('dblclick',{bubbles:true,cancelable:true}));"
                  "const inp = li.querySelector('input.rename-input');"
                  "if (!inp) return shown + '|NO_INPUT';"
                  "inp.value = '   ';"
                  "inp.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));"
                  "return shown;"
                  "})()");
  Do("wait for empty rename to restore page title", [] {}, [ids] {
    const auto* it = Main()->store().FindItem(ids->pinned);
    return it && !it->custom_title.has_value();
  });
  Then("verify custom title displayed and empty restored page title, then set persisted rename", [ids] {
    Expect("sidebar", "tab DOM showed custom title", "Custom Tab", Value("tab-rename-empty"));
    const auto* it = Main()->store().FindItem(ids->pinned);
    Check("empty name restored page title", it && !it->custom_title.has_value() && !it->title.empty());
    Action("item.rename", ids->pinned, "", "Pinned Persisted");
  });
  Do("wait for Pinned Persisted", [] {}, [ids] {
    const auto* it = Main()->store().FindItem(ids->pinned);
    return it && it->custom_title == "Pinned Persisted";
  });

  Do("collapse the folder through the UI", [ids] {
    SidebarClick(Main(), "folder-click", "#tabs li.folder[data-item=\"" + ids->folder + "\"]");
  }, [ids] {
    const auto* folder = Main()->store().FindItem(ids->folder);
    return folder && !folder->expanded;
  });
  SidebarMatchesStep("sidebar", "folder collapsed", Main);
  Then("space shortcut commands and sidebar modes", [ids] {
    Main()->RunCommand("space.next");
    Check("next-space command selects Home",Main()->session().current_space_id==ids->home);
    Main()->RunCommand("space.previous");
    Check("previous-space command selects Lab",Main()->session().current_space_id==ids->lab);
    Main()->RunCommand("sidebar.toggle");
    Check("hide mode persists",Main()->store().state().sidebar_collapsed);
    Action("sidebar.mode", {}, {}, "peeking");
    Check("hover peek keeps hidden preference",Main()->store().state().sidebar_collapsed);
    Main()->RunCommand("sidebar.toggle");
    Check("pin mode restores sidebar preference",!Main()->store().state().sidebar_collapsed);
    core::ui_channel::Message message;message.action="sidebar.settings";
    message.extra=R"({"sidebarHoverEdgeWidth":18,"sidebarOvershootReach":70,"sidebarHideDelay":0.24,"sidebarAnimationDuration":0.3})";
    Main()->SidebarAction(message);
    Check("sidebar settings applied",app::Shell::Get().settings().sidebarHoverEdgeWidth==18 &&
      app::Shell::Get().settings().sidebarHideDelay==.24);
  });
  SidebarEvalStep("read where the sidebar paints the space's colours", Main,
                  "theme-blend", R"js((async () => {
    // The app's word that the page is pinned again travels apart from this
    // script: give it 5 s to arrive. |told| below still has to be true.
    for (let i = 0; i < 100 && document.body.dataset.backdrop !== 'window'; i++) {
      await new Promise((next) => setTimeout(next, 50));
    }
    const mode = document.body.dataset.mode;
    const space = document.body.dataset.backdrop;
    const surface = document.getElementById('sidebar-surface');
    const grain = document.getElementById('grain');
    const canvas = document.getElementById('backdrop');
    // Pinned: the app put this page on the window's backdrop, and its part
    // of the gradient is painted (an opaque pixel mid-canvas).
    const told = space === 'window';
    const painted = canvas.width > 0 && canvas.height > 0 &&
        canvas.getContext('2d').getImageData(canvas.width >> 1, canvas.height >> 1, 1, 1).data[3] === 255;
    document.body.dataset.mode = 'pinned';
    document.body.dataset.backdrop = 'window';
    // No flat surround blend any more: the surface is see-through over it.
    const pinned = getComputedStyle(surface).backgroundImage === 'none' &&
                   getComputedStyle(canvas).display !== 'none' &&
                   getComputedStyle(grain).display === 'none';
    document.body.dataset.mode = 'peeking';
    document.body.dataset.backdrop = 'own';
    const floatingBackground = getComputedStyle(surface).backgroundImage;
    const floating = floatingBackground.match(/linear-gradient\(/g)?.length === 1 &&
                     getComputedStyle(grain).maskImage === 'none' &&
                     getComputedStyle(canvas).display === 'none';
    document.body.dataset.mode = mode;
    document.body.dataset.backdrop = space;
    return [told, painted, pinned, floating].join('|');
  })())js");
  Then("verify the space's colours behind the pinned and floating sidebar", [] {
    Expect("sidebar", "pinned on the window backdrop, floating on its own gradient",
           "true|true|true|true", Value("theme-blend"));
  });
  const auto second=std::make_shared<CefRefPtr<ui::MainWindow>>();
  Do("open a second normal window",[second] {*second=app::Shell::Get().OpenNormal();},
     [second] {return *second && (*second)->sidebar_page() && (*second)->sidebar_page()->ready();});
  Do("second window selects Home independently",[second,ids] {
    (*second)->SelectSpace(ids->home);(*second)->SelectTab(ids->home_tab);
  },[second,ids] {return (*second)->selected_id()==ids->home_tab && Settled(SelectedPage(second->get()));});
  Then("window selections stay independent",[second,ids] {
    Check("two normal windows are alive",app::Shell::Get().windows().size()==2);
    Check("windows keep different spaces",Main()->session().current_space_id==ids->lab &&
      (*second)->session().current_space_id==ids->home);
  });
  const auto temporary = std::make_shared<std::string>();
  const auto temp_tab = std::make_shared<std::string>();
  const auto temp_profile = std::make_shared<std::shared_ptr<engine::Profile>>();
  const auto profile_markers = std::make_shared<std::vector<std::string>>();
  SidebarEvalStep("open the empty-area Space menu", Main, "space-area-menu", R"js((() => {
    document.querySelector('#tabs').dispatchEvent(new MouseEvent('contextmenu',
      {bubbles:true,cancelable:true,clientX:24,clientY:420}));
    return [...document.querySelectorAll('#row-menu > *')].map(
      e => e.getAttribute('role') === 'separator' ? '|' : e.textContent).join('/');
  })())js");
  SidebarClickStep("open the space-bar add menu", Main, "space-add", "#new-space");
  SidebarEvalStep("read the add menu and create a Space", Main, "space-add-menu", R"js((() => {
    const buttons = [...document.querySelectorAll('#row-menu:not([hidden]) > button')];
    const labels = buttons.map(button => button.textContent).join('/');
    buttons[0]?.click();
    return labels;
  })())js");
  Do("wait for the new Space", [] {}, [] { return Main()->store().state().spaces.size() == 3; });
  SidebarEvalStep("check the new Space opens Customize", Main, "space-new-editor",
                  "document.querySelector('#space-editor').open && "
                  "document.activeElement === document.querySelector('#space-name')");
  SidebarClickStep("close Customize", Main, "space-new-done", "#save-space");
  Then("verify empty and add menus", [temporary, ids] {
    Expect("sidebar", "empty-area Space menu mirrors the Mac",
           "Customize Space…/|/New Tab/New Folder/New Space", Value("space-area-menu"));
    Expect("sidebar", "Space-bar plus opens the add menu in Mac order",
           "New Space/New Folder/New Tab", Value("space-add-menu"));
    Expect("sidebar", "New Space opens Customize focused on its name", "true",
           Value("space-new-editor"));
    *temporary = Main()->session().current_space_id;
    Action("space.edit", *temporary, "", "Temporary", "{}");
    Main()->SelectSpace(ids->lab);
  });
  SidebarEvalStep("open the menu on a non-current Space icon and request deletion",
                  Main, "space-icon-menu", R"js((() => {
    document.querySelector('#spaces button[title=Temporary]')?.dispatchEvent(
      new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:90,clientY:620}));
    const items = [...document.querySelectorAll('#row-menu:not([hidden]) > *')];
    const labels = items.map(e => e.getAttribute('role') === 'separator' ?
      '|' : e.textContent + (e.disabled ? ' (disabled)' : '')).join('/');
    items.at(-1)?.click();
    return labels + '/' + document.querySelector('#delete-space-info').textContent;
  })())js");
  SidebarClickStep("cancel deleting the empty Space", Main, "space-delete-cancel", "#cancel-delete-space");
  Then("verify the inactive icon menu and empty confirmation", [temporary, ids] {
    Expect("sidebar", "non-current Space options and empty-Space confirmation",
           "Customize Space…/|/Keep Separate Logins/Put Tabs in This Space to Sleep (disabled)/|/"
           "Delete Space…/This space has no tabs.", Value("space-icon-menu"));
    Check("cancel keeps the inactive Space and current selection",
          Main()->store().FindSpace(*temporary) && Main()->session().current_space_id == ids->lab);
  });
  SidebarEvalStep("customize from the non-current Space icon", Main, "space-customize-icon", R"js((() => {
    document.querySelector('#spaces button[title=Temporary]')?.dispatchEvent(
      new MouseEvent('contextmenu',{bubbles:true,cancelable:true,clientX:90,clientY:620}));
    document.querySelector('#row-menu:not([hidden]) > button')?.click();
    return true;
  })())js");
  Do("wait for the customized Space to be selected", [] {}, [temporary] {
    return Main()->session().current_space_id == *temporary;
  });
  SidebarEvalStep("read the targeted Customize editor", Main, "space-customized",
                  "document.querySelector('#space-editor[open] #space-name')?.value");
  SidebarClickStep("close the targeted editor", Main, "space-customize-done", "#save-space");
  Then("check the right-click menu customized the named Space", [] {
    Expect("sidebar", "Customize opened for the Space that was clicked", "Temporary",
           Value("space-customized"));
  });
  SidebarClickStep("show add menu to create a folder", Main, "space-add-folder", "#new-space");
  SidebarClickStep("create and begin renaming a folder", Main, "space-add-folder-click",
                   "#row-menu:not([hidden]) > button:nth-child(2)");
  SidebarEvalStep("verify the folder is ready for inline rename", Main, "space-folder-rename",
                  "document.querySelector('#tabs li.folder input.rename-input')?.value");
  SidebarEvalStep("finish folder rename", Main, "space-folder-done", R"js((() => {
    const editor = document.querySelector('#tabs li.folder input.rename-input');
    editor?.dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true,cancelable:true}));
    return true;
  })())js");
  Then("check New Folder starts inline rename", [] {
    Expect("sidebar", "New Folder opens inline rename", "New Folder", Value("space-folder-rename"));
  });

  Do("open a live tab for the login switch",
     [temp_tab, page1] { *temp_tab = Main()->NewTab(page1, true); },
     [temp_tab] { return SelectedAndSettled(*temp_tab); });
  SidebarClickStep("open the header Space options", Main, "space-header", "#space-title");
  SidebarEvalStep("toggle Keep Separate Logins on", Main, "space-login-toggle", R"js((() => {
    const button = document.querySelector('#row-menu:not([hidden]) [role=menuitemcheckbox]');
    const value = button?.getAttribute('aria-checked');
    button?.click();
    return value;
  })())js");
  Do("wait for the tab to reload in its separate context", [] {}, [temp_tab, temporary] {
    const auto* space = Main()->store().FindSpace(*temporary);
    auto* page = Main()->PageFor(*temp_tab);
    return space && space->profile_id && page &&
        engine::Profile::ForSpace(*space->profile_id)->live_pages().count(page) &&
        Settled(page);
  });
  EvalStep("verify new login context has no shared cookie", Main, "space-switch-cookie",
           kReadSharedCookie);
  const auto background = std::make_shared<std::string>();
  const auto command_sleep = std::make_shared<std::string>();
  Do("load the tab to be put to sleep from the menu",
     [background, page2] { *background = Main()->NewTab(page2, true); },
     [background] { return SelectedAndSettled(*background); });
  Do("load the tab to be put to sleep by the command",
     [command_sleep, page2] { *command_sleep = Main()->NewTab(page2, true); },
     [command_sleep] { return SelectedAndSettled(*command_sleep); });
  Do("leave the command's target in the background",
     [temp_tab] { Main()->SelectTab(*temp_tab); },
     [command_sleep, background] {
       return Main()->TabCanSleepNow(*command_sleep) && Main()->TabCanSleepNow(*background);
     });
  Then("run the scoped Space sleep command", [background, command_sleep, temp_tab, second, ids] {
    Check("tabs.sleepSpace runs", Main()->RunCommand("tabs.sleepSpace"));
    Check("scoped sleep spares the visible tab and the other Space",
          !Main()->PageFor(*command_sleep) && !Main()->PageFor(*background) &&
          Main()->PageFor(*temp_tab) && (*second)->PageFor(ids->home_tab));
  });
  Do("wake one tab for the menu sleep action",
     [background] { Main()->SelectTab(*background); },
     [background] { return SelectedAndSettled(*background); });
  Do("leave that tab in the background",
     [temp_tab] { Main()->SelectTab(*temp_tab); },
     [background] { return Main()->TabCanSleepNow(*background); });
  SidebarClickStep("open the header menu again", Main, "space-header-again", "#space-title");
  SidebarEvalStep("verify the checkmark and click Sleep", Main, "space-menu-sleep", R"js((() => {
    const checked = document.querySelector('#row-menu:not([hidden]) [aria-checked=true]');
    const sleep = [...document.querySelectorAll('#row-menu:not([hidden]) button')]
      .find(button => button.textContent.startsWith('Put Tabs'));
    const value = checked?.textContent + '/' + !sleep?.disabled;
    sleep?.click();
    return value;
  })())js");
  Do("wait for the menu to put the background tab to sleep", [] {},
     [background] { return !Main()->PageFor(*background); });
  Then("verify login action and sleep state", [] {
    Expect("sidebar", "separate logins are initially off", "false", Value("space-login-toggle"));
    Expect("sidebar", "changing logins reloads the visible tab without shared cookies", "false",
           Value("space-switch-cookie"));
    Expect("sidebar", "login checkmark and active Sleep action", "Keep Separate Logins/true",
           Value("space-menu-sleep"));
  });

  Do("select the temporary Space in the second window and load a tab", [second, temporary, page2] {
    (*second)->SelectSpace(*temporary);
    (*second)->NewTab(page2, true);
  }, [second] { return Settled(SelectedPage(second->get())); });
  Then("mark the test profiles before deleting the Space", [profile_markers, temp_profile, temporary, ids] {
    const auto& store = Main()->store();
    const auto* space = store.FindSpace(*temporary);
    if (!space || !space->profile_id) return;
    *temp_profile = engine::Profile::ForSpace(*space->profile_id);
    Check("deleted Space starts with two live pages", (*temp_profile)->live_pages().size() == 2);
    const auto root = core::JoinPath(app::Shell::Get().profile_dir(), "Chromium");
    for (const auto& name : {"Space-" + *space->profile_id,
                            "Space-" + store.FindSpace(ids->lab)->profile_id.value_or(""),
                            std::string("Default")}) {
      const auto dir = core::JoinPath(root, name);
      const auto marker = core::JoinPath(dir, "birch-space-delete-fixture");
      Check("fixture profile exists and accepts marker", core::WriteFileAtomic(marker, name));
      profile_markers->push_back(marker);
    }
  });
  Then("raise the window that owns the Space menu", [] { Main()->Activate(); });
  SidebarClickStep("open Space options to delete the current Space", Main, "space-delete-open", "#space-title");
  if (!hold.empty()) {
    Then("show Space options for screenshot", [] { platform::Log("sidebar: space-options"); });
    Sleep(1200);
  }
  SidebarClickStep("open the delete confirmation", Main, "space-delete-inspect",
                   "#row-menu:not([hidden]) button:last-child");
  SidebarEvalStep("read the populated confirmation", Main, "space-delete-confirmation", R"js((() => {
    const dialog = document.querySelector('#delete-space[open]');
    return dialog?.querySelector('h1').textContent + '/' +
      dialog?.querySelector('p').textContent + '/' + document.activeElement.id;
  })())js");
  if (!hold.empty()) {
    Then("show Space delete confirmation for screenshot", [] { platform::Log("sidebar: space-delete"); });
    Sleep(1200);
  }
  SidebarClickStep("confirm deletion", Main, "space-delete-confirm", "#confirm-delete-space");
  Do("wait for the deleted Space's browsers to close", [] {}, [temporary, temp_profile] {
    return !Main()->store().FindSpace(*temporary) && *temp_profile &&
        (*temp_profile)->live_pages().empty();
  });
  Then("check Space deletion in both windows", [ids, second, temporary, profile_markers] {
    Expect("sidebar", "Mac confirmation names the Space and counts its tabs",
           "Delete “Temporary”?/Its 4 tabs and folders will be removed. This can’t be undone./cancel-delete-space",
           Value("space-delete-confirmation"));
    Check("deleting the current Space selects the previous Space in both windows",
          Main()->session().current_space_id == ids->home &&
          (*second)->session().current_space_id == ids->home);
    Check("deletion prunes both windows' remembered selections for the Space",
          !Main()->session().SelectedIn(*temporary) && !(*second)->session().SelectedIn(*temporary));
    Check("deleted Space and unrelated profile data survive page closure",
          profile_markers->size() == 3 &&
          std::all_of(profile_markers->begin(), profile_markers->end(), [](const std::string& path) {
            std::string saved;
            return core::ReadFileUtf8Path(path, &saved) &&
                core::JoinPath(core::JoinPath(core::JoinPath(app::Shell::Get().profile_dir(), "Chromium"), saved),
                               "birch-space-delete-fixture") == path;
          }));
    Main()->SelectSpace(ids->lab);
  });

  Then("save the sidebar profile", [] {
    app::Shell::Get().SaveNow();
    const auto& state=Main()->store().state();
    Check("both window sessions saved",state.windows && state.windows->size()==2);
  });
}

BIRCH_TEST_SCENARIO(sidebarrestore) {
  Then("check restored sidebar structures and session", [] {
    const auto& spaces = Main()->store().state().spaces;
    const auto windows=app::Shell::Get().windows();
    Check("both normal windows restored",windows.size()==2);
    if(windows.size()==2) Check("window spaces restored independently",
      windows[0]->session().current_space_id!=windows[1]->session().current_space_id);
    Check("deleted Space stays gone after relaunch",
          std::none_of(spaces.begin(), spaces.end(),
                       [](const core::Space& space) { return space.name == "Temporary"; }));
    Check("space order restored", spaces.size() == 2 &&
          spaces[0].name == "Lab" && spaces[1].name == "Home");
    if (spaces.size() != 2) {
      return;
    }
    const core::Space& lab = spaces[0];
    const core::Space& home = spaces[1];
    Check("renamed theme and isolated profile restored", lab.profile_id &&
          lab.theme.colors == std::vector<std::string>{"#4265AD", "#8CB5E4"} &&
          lab.theme.brightness == 0.4);
    Check("folder contents and collapsed state restored", lab.pinned.size() == 1 &&
          lab.pinned.front().title == "Experiments" && !lab.pinned.front().expanded &&
          lab.pinned.front().children.size() == 1 &&
          lab.pinned.front().children.front().pinned_url == Site("a") + "/page2.html" &&
          lab.pinned.front().children.front().custom_title == "Pinned Persisted" &&
          lab.pinned.front().children.front().DisplayTitle() == "Pinned Persisted");
    Check("favorite restored outside both spaces", Main()->store().state().favorites.size() == 1 &&
          Main()->store().state().favorites.front().pinned_url == Site("a") + "/page1.html");
    Check("active window restores Lab and its tab", Main()->session().current_space_id == lab.id &&
          Main()->selected_id() && SelectedPage(Main())->committed_url() == Site("a") + "/page2.html");
    Check("Home's selection restored independently", home.today.size() == 1 &&
          Main()->session().SelectedIn(home.id) == home.today.front().id);
  });
  SidebarMatchesStep("sidebar", "restored session", Main);
  SidebarClickStep("clear ordinary tabs in the current space", Main, "clear-today",
                   "#tabs .clear-today");
  Then("check the scope of Clear", [] {
    const auto& state = Main()->store().state();
    const auto& lab = Main()->store().CurrentSpace(Main()->session());
    Check("Clear closes the current space's ordinary tabs", lab.today.empty());
    Check("Clear preserves pinned tabs and shared favorites",
          !lab.pinned.empty() && state.favorites.size() == 1);
    Check("Clear preserves ordinary tabs in another space",
          state.spaces.size() == 2 && state.spaces[1].today.size() == 1);
  });
  SidebarEvalStep("track a short horizontal swipe", Main, "swipe-offset",
                  "(()=>{const t=document.querySelector('#tabs');"
                  "t.dispatchEvent(new WheelEvent('wheel',{deltaX:24,bubbles:true,cancelable:true}));"
                  "return matchMedia('(prefers-reduced-motion: reduce)').matches || "
                  "Math.abs(parseFloat(t.style.getPropertyValue('--swipe-offset'))+13.2)<0.1;})()");
  Sleep(250);
  Then("a short swipe keeps the same Space", [] {
    Expect("sidebar", "the sidebar follows a swipe when motion is enabled", "true", Value("swipe-offset"));
    Check("a short swipe leaves Lab selected", Main()->store().CurrentSpace(Main()->session()).name == "Lab");
  });
  SidebarEvalStep("swipe to the next Space", Main, "swipe-next",
                  "document.querySelector('#tabs').dispatchEvent(new WheelEvent('wheel',"
                  "{deltaX:90,bubbles:true,cancelable:true})); 'sent'");
  Do("wait for the next Space", [] {}, [] {
    return Main()->store().CurrentSpace(Main()->session()).name == "Home";
  });
  SidebarClickStep("open Space options", Main, "customize-menu", "#space-title");
  SidebarClickStep("open Customize Space", Main, "customize", "#row-menu:not([hidden]) button:first-child");
  SidebarClickStep("choose the Briefcase emoji", Main, "emoji", "#space-emoji-choices button:nth-child(2)");
  SidebarEvalStep("check the suggested emoji", Main, "emoji-picked",
                  "document.querySelector('#space-emoji-choices button:nth-child(2)').getAttribute('aria-pressed')");
  SidebarClickStep("browse the full emoji catalog", Main, "all-emoji", "#all-emoji");
  SidebarEvalStep("search the catalog by name", Main, "emoji-search",
                  "(()=>{const e=document.getElementById('emoji-search');e.value='rocket';"
                  "e.dispatchEvent(new Event('input',{bubbles:true}));"
                  "return document.querySelector('#emoji-results button').title;})()");
  SidebarClickStep("pick the search result", Main, "emoji-catalog", "#emoji-results button");
  SidebarClickStep("choose the Coral preset", Main, "preset", "#space-presets button:nth-child(4)");
  SidebarClickStep("save the Space", Main, "save-preset", "#save-space");
  Then("preset and emoji use the normal Space editor save", [] {
    const auto& home = Main()->store().CurrentSpace(Main()->session());
    Expect("sidebar", "the suggested emoji shows as selected", "true", Value("emoji-picked"));
    Expect("sidebar", "the catalog searches emoji names", "rocket", Value("emoji-search"));
    Check("the catalog result was applied", home.icon == "\xF0\x9F\x9A\x80");
    Check("the chosen preset sets color, angle and grain",
          home.theme.colors == std::vector<std::string>{"#f1535a"} &&
          home.theme.angle == 320 && home.theme.grain == 0.65);
    Check("the preset preserves the Space's login profile", !home.profile_id.has_value());
  });

  // A long host is cut at the front, so the end (whose site it is: the
  // registrable domain, "birch.test", 10 letters) shows, also beside "Not secure".
  const std::string long_url = Site("accounts.example.com.login-session.evil") + "/page1.html";
  const auto long_tab = std::make_shared<std::string>();
  Do("open a page on a long host", [long_tab, long_url] { *long_tab = Main()->NewTab(long_url, true); },
     [long_tab] { return SelectedAndSettled(*long_tab); });
  SidebarEvalStep("read the address box at rest and focused", Main, "long-host",
                  "new Promise(done=>{const i=document.getElementById('address'),h=document.getElementById('address-host'),"
                  "b=h.parentElement;let n=0;(function go(){"
                  "if(!h.textContent.startsWith('accounts.example.com.')&&n++<60){setTimeout(go,50);return}"
                  "const t=h.firstChild,r=document.createRange(),box=b.getBoundingClientRect();"
                  "r.selectNodeContents(t);const whole=r.getBoundingClientRect();"
                  "r.setStart(t,t.length-10);const end=r.getBoundingClientRect();"
                  "const shown=getComputedStyle(b).display!=='none'&&getComputedStyle(i).opacity==='0';"
                  "const out=[shown,whole.left<box.left,end.left>=box.left&&end.right<=box.right+1,"
                  "i.parentElement.title===h.textContent,i.value===h.textContent];"
                  "done(out.join('|'))})()})");
  Then("a long host shows its end", [] {
    Expect("sidebar", "the label shows, is cut at the front, keeps its registrable domain, tooltip and value whole",
           "true|true|true|true|true", Value("long-host"));
  });
}

}  // namespace birch::tests
