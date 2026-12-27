// BIRCH_TEST=everyday (needs BIRCH_DOWNLOADS): small everyday things, driven
// with real key presses and clicks where the fault was in how input travels.
//
//  * a Ctrl-clicked link starts loading at once in its background tab, hidden,
//    with the selection and the keyboard left alone;
//  * an open row menu stays while tabs report changes, and goes with its row;
//  * the Library button's ring is an outline, not a disc;
//  * a notice that arrives while the last one fades out stays;
//  * a long file name keeps its type (.tar.gz) when it is cut;
//  * the zoom keys: Ctrl with = + - 0, the number pad's too, and Ctrl+Shift+=;
//  * Return and Esc answer a page's own dialog and the page gets the keyboard
//    back; a question about another app takes it without Return ever
//    answering it;
//  * Ctrl+N in a private window opens a normal window.
#include <cstdlib>
#include <memory>
#include <string>

#include "app/shell.h"
#include "core/codec.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

constexpr int kReturn = 0x0D, kEsc = 0x1B, kPadPlus = 0x6B, kPadMinus = 0x6D,
              kEquals = 0xBB, kMinus = 0xBD;

#if !defined(__linux__)
constexpr int kPad0 = 0x60;
#endif

void Press(ui::MainWindow* w, int key, uint32_t flags = 0) {
  if (w && w->cef_window()) w->cef_window()->SendKeyPress(key, flags);
}

size_t Windows(bool is_private) {
  size_t n = 0;
  for (ui::MainWindow* w : app::Shell::Get().windows()) {
    if (w->is_private() == is_private && !w->destroyed()) n++;
  }
  return n;
}

// A link on the page, Ctrl-clicked as a mouse does.
void CtrlClickLink(const std::string& url) {
  EvalStep("add a link", M, "link",
           "(function(){var a=document.createElement('a');a.href=" +
               core::ui_channel::JsonQuote(url) +
               ";a.textContent='link';a.style.cssText='position:fixed;left:20px;"
               "top:20px;width:260px;height:44px;display:block;z-index:99999';"
               "document.body.appendChild(a);return 'ok'})()");
  Then("Ctrl-click it", [] {
    for (const char* type : {"mousePressed", "mouseReleased"}) {
      CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
      params->SetString("type", type);
      params->SetInt("x", 60);
      params->SetInt("y", 40);
      params->SetString("button", "left");
      params->SetInt("clickCount", 1);
      params->SetInt("modifiers", 2);  // Ctrl
      SelectedPage(M())->DevToolsForTest("Input.dispatchMouseEvent", params,
                                         [](bool, const std::string&) {});
    }
  });
}

// Waits (up to 8 s) for the sidebar's |condition|, then reads |value|.
std::string When(const std::string& condition, const std::string& value) {
  return "new Promise(function(done){var n=0;(function go(){if(!(" + condition +
         ")&&n++<80){setTimeout(go,100);return}done(String(" + value + "))})()})";
}

const char kCardShown[] = "!document.getElementById('ask-card').hidden";
const char kFocused[] =
    "document.hasFocus()+'|'+(document.activeElement?document.activeElement.id:'')";

// Asks |call| of the page (the evaluation returns while the dialog waits),
// then presses |key| once the card shows. The page's answer lands in |key_name|.
void DialogByKey(const std::string& name, std::function<ui::MainWindow*()> w,
                 const std::string& key_name, const std::string& call, int key) {
  Do(name + ": the page has the keyboard",
     [w] { SelectedPage(w())->Focus(); },
     [w] { return SelectedPage(w())->HasFocus(); }, 8000);
  EvalStep(name + ": ask", w, key_name + "-ask",
           "(window.answer='waiting',setTimeout(function(){window.answer=String(" +
               call + ")},0),'queued')");
  SidebarEvalStep(name + ": the card", w, key_name + "-card", When(kCardShown, kFocused));
  Then(name + ": press the key", [w, key] { Press(w(), key); });
  // Unanswered (a failure), the page would hang on its dialog: Cancel it.
  SidebarEvalStep(name + ": the card goes", w, key_name + "-gone",
                  "new Promise(function(done){var n=0,c=document.getElementById('ask-card');"
                  "(function go(){if(!c.hidden&&n++<30){setTimeout(go,100);return}"
                  "if(c.hidden){done('answered');return}"
                  "document.getElementById('ask-deny').click();done('ignored')})()})");
  EvalStep(name + ": the answer", w, key_name,
           "new Promise(function(r){setTimeout(function(){r(window.answer)},300)})");
}

void ZoomByKey(const std::string& what, int key, uint32_t flags, const std::string& command) {
  Do("press " + what,
     [key, flags] {
       M()->RunCommand("nav.forward");  // so the last command is another one
       Press(M(), key, flags);
     },
     [command] { return M()->last_command() == command || M()->command_bar_mode() != "hidden"; },
     3000);
  Then("check " + what, [what, command] {
    Expect("everyday", what, command + "|hidden", M()->last_command() + "|" + M()->command_bar_mode());
    if (M()->command_bar_mode() != "hidden") M()->CloseCommandBar(false);
  });
}

}  // namespace

BIRCH_TEST_SCENARIO(everyday) {
  const std::string first = Site("a") + "/page1.html", second = Site("b") + "/page2.html";
  auto tab = std::make_shared<std::string>();   // the tab on screen
  auto back = std::make_shared<std::string>();  // the background one

  // ---- a link opened in the background loads at once -----------------------------
  LoadStep("a page", M, first, [first](const std::string& u) { return u == first; });
  Do("the page has the keyboard", [] { SelectedPage(M())->Focus(); },
     [] { return SelectedPage(M())->HasFocus(); }, 8000);
  Then("note the tab", [tab] { *tab = M()->selected_id().value_or(""); });
  CtrlClickLink(second);
  Do("its page loads", [] {},
     [tab, back, second] {
       for (const core::Item& item : M()->store().CurrentSpace(M()->session()).today) {
         if (item.id != *tab && item.url == second) *back = item.id;
       }
       return !back->empty() && Settled(M()->PageFor(*back));
     }, 8000);
  Then("check the background tab", [tab, back, second] {
    engine::Page* page = M()->PageFor(*back);
    Expect("everyday", "a background tab loads without being selected", second,
           page ? page->committed_url() : "no page");
    Expect("everyday", "...hidden", "no", YesNo(page && page->view() && page->view()->IsVisible()));
    Expect("everyday", "...the tab on screen stays", *tab, M()->selected_id().value_or(""));
    Expect("everyday", "...and keeps the keyboard", "yes", YesNo(SelectedPage(M())->HasFocus()));
    const core::Item* item = M()->store().FindItem(*back);
    Expect("everyday", "...and its row has the page's title", "Aureo fixture page 2",
           item ? item->DisplayTitle() : "no tab");
  });
  EvalPageStep("the background page knows it is hidden", [back] { return M()->PageFor(*back); },
               "visibility", "document.visibilityState");
  Then("check its visibility", [] {
    Expect("everyday", "a background page is told it is hidden", "hidden", Value("visibility"));
  });

  // ---- the row menu ------------------------------------------------------------------
  SidebarEvalStep("open the background tab's menu", M, "menu-open",
                  "(function(){var li=[...document.querySelectorAll('#tabs li.tab')].find("
                  "function(e){return !e.classList.contains('selected')&&!e.classList.contains('leaving')"
                  "&&e.dataset.kind==='today'});if(!li)return 'no row';var r=li.getBoundingClientRect();"
                  "li.dispatchEvent(new MouseEvent('contextmenu',{bubbles:true,cancelable:true,"
                  "clientX:Math.round(r.left+20),clientY:Math.round(r.top+8)}));"
                  "return document.getElementById('row-menu').hidden?'closed':'open'})()");
  EvalStep("a tab's title changes", M, "retitle", "(document.title='New title','ok')");
  SidebarEvalStep("the sidebar hears of it", M, "menu-stays",
                  When("document.getElementById('tabs').textContent.includes('New title')",
                       "document.getElementById('tabs').textContent.includes('New title')+'|'+"
                       "(document.getElementById('row-menu').hidden?'closed':'open')"));
  Then("check the menu, then close its tab", [back] {
    Expect("everyday", "a row's menu opens", "open", Value("menu-open"));
    Expect("everyday", "another tab's new title leaves the menu open", "true|open", Value("menu-stays"));
    M()->CloseTab(*back);
  });
  SidebarEvalStep("the menu goes with its row", M, "menu-gone",
                  When("document.getElementById('row-menu').hidden",
                       "document.getElementById('row-menu').hidden"));
  Then("check it went", [] {
    Expect("everyday", "closing the tab closes its menu", "true", Value("menu-gone"));
  });

  // ---- the ring and the notice --------------------------------------------------------
  SidebarEvalStep("the ring", M, "ring",
                  "[...document.querySelectorAll('#library-button .ring circle')].map("
                  "function(c){return getComputedStyle(c).fill}).join('|')");
  Then("check the ring, show a notice", [] {
    Expect("everyday", "the download ring is an outline", "none|none", Value("ring"));
    M()->Toast("first notice");
  });
  // Holds the fade out part way, so the second notice surely lands in it.
  SidebarEvalStep("the notice starts to fade", M, "toast-fading",
                  "new Promise(function(done){var t=document.getElementById('toast'),n=0;(function go(){"
                  "var a=t.getAnimations().find(function(a){return a.playState==='running'&&"
                  "a.effect.getKeyframes()[0].opacity==='1'});if(a){a.pause();window.fading=a;"
                  "done(t.textContent);return}if(n++>400){done('never');return}setTimeout(go,10)})()})");
  Then("a second notice", [] { M()->Toast("second notice"); });
  SidebarEvalStep("the first finishes fading", M, "toast-second",
                  "new Promise(function(done){var t=document.getElementById('toast'),n=0;(function go(){"
                  "if(t.textContent!=='second notice'&&n++<100){setTimeout(go,20);return}"
                  "if(window.fading)window.fading.finish();setTimeout(function(){"
                  "done(t.textContent+'|'+(t.hidden?'hidden':'shown'))},400)})()})");
  Then("check the notices", [] {
    Expect("everyday", "the first notice fades", "first notice", Value("toast-fading"));
    Expect("everyday", "a notice that arrives meanwhile stays", "second notice|shown", Value("toast-second"));
  });
  SidebarEvalStep("the second goes in its own time", M, "toast-gone",
                  When("document.getElementById('toast').hidden", "document.getElementById('toast').hidden"));
  Then("check it went", [] {
    Expect("everyday", "...and goes after its own time", "true", Value("toast-gone"));
  });

  // ---- a long download name ----------------------------------------------------------------
  auto saved = std::make_shared<std::string>();
  Do("download a file with a long name",
     [saved] {
       engine::SetDownloadListener([saved](const engine::DownloadEvent& e) { *saved = e.path; });
       SelectedPage(M())->Load(Site("dl") + "/download/" + std::string(230, 'n') + ".tar.gz");
     },
     [saved] { return !saved->empty(); }, 20000);
  Then("check the name", [saved] {
    const std::string name = saved->substr(saved->find_last_of("/\\") + 1);
#if defined(_WIN32)
    // The whole path has to fit there: 259, less " (9999)" and ":Zone.Identifier".
    const size_t length = 259 - 7 - 16 - (platform::DownloadsDir().size() + 1);
#else
    const size_t length = 200;
#endif
    Expect("everyday", "a long file name keeps its type", std::string(length - 7, 'n') + ".tar.gz", name);
    Expect("everyday", "...and the file is there", "yes", YesNo(core::FileExists(*saved)));
    engine::SetDownloadListener(nullptr);
  });

  // ---- zoom ------------------------------------------------------------------------------------
  Do("the page has the keyboard for zoom", [] { SelectedPage(M())->Focus(); },
     [] { return SelectedPage(M())->HasFocus(); }, 8000);
  ZoomByKey("Ctrl+= zooms in", kEquals, EVENTFLAG_CONTROL_DOWN, "view.zoomIn");
  ZoomByKey("Ctrl+Shift+= zooms in", kEquals, EVENTFLAG_CONTROL_DOWN | EVENTFLAG_SHIFT_DOWN, "view.zoomIn");
  ZoomByKey("Ctrl and the number pad's + zooms in", kPadPlus, EVENTFLAG_CONTROL_DOWN, "view.zoomIn");
  ZoomByKey("Ctrl and the number pad's - zooms out", kPadMinus, EVENTFLAG_CONTROL_DOWN, "view.zoomOut");
  ZoomByKey("Ctrl+- zooms out", kMinus, EVENTFLAG_CONTROL_DOWN, "view.zoomOut");
  Do("press Ctrl and the number pad's 0",
     [] {
       M()->RunCommand("nav.forward");
#if defined(__linux__)
       // A made-up press has no Num Lock, so X11 reads this one as Insert:
       // run_tests.py presses it with xdotool.
       platform::Log("everyday: press ctrl+KP_0");
#else
       Press(M(), kPad0, EVENTFLAG_CONTROL_DOWN);
#endif
     },
     [] { return M()->last_command() == "view.zoomReset"; }, 10000);
  Then("check it", [] {
    Expect("everyday", "Ctrl and the number pad's 0 is actual size", "view.zoomReset", M()->last_command());
  });

  // ---- a page's dialogs ----------------------------------------------------------------------
  DialogByKey("Return", M, "yes", "confirm('go on?')", kReturn);
  DialogByKey("Esc", M, "no", "confirm('go on?')", kEsc);
  DialogByKey("Return in a prompt", M, "typed", "prompt('name?','start')", kReturn);
  Do("the page has the keyboard again", [] {}, [] { return SelectedPage(M())->HasFocus(); }, 4000);
  Then("check the answers", [] {
    Expect("everyday", "a page's confirm box has the keyboard, on OK", "true|ask-allow", Value("yes-card"));
    Expect("everyday", "Return answers OK", "answered|true", Value("yes-gone") + "|" + Value("yes"));
    Expect("everyday", "Esc answers Cancel", "answered|false", Value("no-gone") + "|" + Value("no"));
    Expect("everyday", "a prompt's field has the keyboard", "true|ask-input", Value("typed-card"));
    Expect("everyday", "Return sends the prompt's text", "answered|start", Value("typed-gone") + "|" + Value("typed"));
    Expect("everyday", "the page has the keyboard back", "yes", YesNo(SelectedPage(M())->HasFocus()));
  });
  EvalStep("the page opens another app", M, "app-ask", "(location.href='zoommtg://join/1','sent')");
  SidebarEvalStep("its card", M, "app-card", When(kCardShown, "document.hasFocus()+'|'+document.activeElement.id"));
  Then("Return is nobody's", [] {
    Expect("everyday", "a question about another app focuses its card, not a button", "true|ask-card",
           Value("app-card"));
    Press(M(), kReturn);
  });
  Sleep(600);
  SidebarEvalStep("the card after Return", M, "app-after", "document.getElementById('ask-card').hidden");
  Then("check it still waits", [] {
    Expect("everyday", "...so Return never says yes to it", "false|0",
           Value("app-after") + "|" + std::to_string(engine::Stats().apps_opened));
  });
  SidebarClickStep("Don't Open", M, "app-deny", "#ask-deny");

  // ---- a private window -------------------------------------------------------------------------
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto normal = std::make_shared<size_t>(0);
  auto P = [priv] { return priv->get(); };
  Do("open a private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate(Site("c") + "/page1.html")); },
     [P] { return P() && P()->cef_window() && Settled(SelectedPage(P())); }, 20000);
  // Its sidebar is hidden until the card brings it out.
  DialogByKey("Return in a private window", P, "private", "confirm('private?')", kReturn);
  Then("check the private answer", [] {
    Expect("everyday", "Return answers a private page's dialog, its sidebar hidden before",
           "true|ask-allow|answered|true",
           Value("private-card") + "|" + Value("private-gone") + "|" + Value("private"));
  });
  Do("Ctrl+N there",
     [P, normal] {
       *normal = Windows(false);
       SelectedPage(P())->Focus();
       Press(P(), 'N', EVENTFLAG_CONTROL_DOWN);
     },
     [normal] { return Windows(false) == *normal + 1; }, 5000);
  Then("check the new window", [normal] {
    Expect("everyday", "Ctrl+N in a private window opens a normal window", "1|1",
           std::to_string(Windows(false) - *normal) + "|" + std::to_string(Windows(true)));
  });
  Sleep(500);
}

}  // namespace birch::tests
