// BIRCH_TEST=motion (needs BIRCH_PERSIST=1 and BIRCH_HOSTMAP naming
// motiona.example and motionb.example): the Mac's motion rules in the
// Chromium edition (CLAUDE.md > Chromium edition > Motion pass).
//
// Every UI page is read through DevTools with fixed expressions only:
//  * the three curves and six durations in motion.css are what motion.js
//    uses, and the elements that move (tab rows, the Library ring, buttons,
//    the command bar's rows, the find bar's buttons, the Peek strip, the
//    split divider's grip, the cards' buttons) transition with exactly those
//    tokens (computed transition-duration / -timing-function);
//  * Reduce Motion (CSS media emulation of prefers-reduced-motion through the
//    test-only DevTools path): the movement durations are 0, the fade ones
//    stay, enter / leave / glide keep opacity and drop transform;
//  * the command bar's top edge never moves while its overlay height follows
//    a critically damped spring (no overshoot) and snaps with Reduce Motion;
//  * typing during an animation lands (command bar rows arriving, the find
//    bar sliding up);
//  * Peek opens with its four rounded corner masks (radius 10) and scales
//    in; with Reduce Motion it only fades; closing takes the masks away;
//  * mid-animation screenshots: the web animations are paused at a fixed
//    time, the native ones held (motion::HoldForTest), and the harness takes
//    the picture ("motion: shot ...").
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <sstream>
#include <vector>

#include "include/cef_parser.h"
#include "include/cef_task.h"
#include "include/cef_values.h"

#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/ui_page.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "ui/motion.h"
#include "ui/split/split_view.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }
std::string H(const std::string& host) { return "http://" + host + ":" + HttpPort(); }
std::string Js(const std::string& text) { return core::ui_channel::JsonQuote(text); }

std::map<std::string, std::string>& Local() {
  static std::map<std::string, std::string> m;
  return m;
}
std::string L(const std::string& key) {
  auto it = Local().find(key);
  return it == Local().end() ? std::string("unset") : it->second;
}

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};
void Post(std::function<void()> fn, int ms) {
  CefPostDelayedTask(TID_UI, new FnTask(std::move(fn)), ms);
}

std::string ValueOf(const std::string& json) {
  CefRefPtr<CefValue> root = CefParseJSON(json, JSON_PARSER_RFC);
  if (!root || root->GetType() != VTYPE_DICTIONARY) return "unparsable";
  CefRefPtr<CefDictionaryValue> d = root->GetDictionary();
  if (d->HasKey("exceptionDetails")) return "exception";
  CefRefPtr<CefDictionaryValue> r = d->GetDictionary("result");
  if (!r || !r->HasKey("value")) return "undefined";
  CefRefPtr<CefValue> v = r->GetValue("value");
  switch (v->GetType()) {
    case VTYPE_STRING: return v->GetString().ToString();
    case VTYPE_BOOL: return v->GetBool() ? "true" : "false";
    case VTYPE_INT: return std::to_string(v->GetInt());
    default: return "other";
  }
}

using PageFn = std::function<engine::UiPage*()>;
using Done = std::function<void(const std::string&)>;

// Runtime.evaluate on a UI page; |done| gets the value.
void Eval(engine::UiPage* page, const std::string& expression, Done done) {
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("expression", expression);
  params->SetBool("returnByValue", true);
  params->SetBool("awaitPromise", true);
  params->SetBool("userGesture", true);
  const bool sent = page && page->DevToolsForTest("Runtime.evaluate", params,
                                                  [done](bool ok, const std::string& json) {
                                                    done(ok ? ValueOf(json) : "devtools-error");
                                                  });
  if (!sent) done("not-sent");
}

// Input.insertText into the focused element of a UI page (real typing).
void Insert(engine::UiPage* page, const std::string& text, std::function<void()> done) {
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("text", text);
  const bool sent = page && page->DevToolsForTest("Input.insertText", params,
                                                  [done](bool, const std::string&) { done(); });
  if (!sent) done();
}

// Emulates (or clears) prefers-reduced-motion on a UI page.
void Emulate(engine::UiPage* page, bool reduce, std::function<void()> done) {
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  CefRefPtr<CefListValue> list = CefListValue::Create();
  CefRefPtr<CefDictionaryValue> feature = CefDictionaryValue::Create();
  feature->SetString("name", "prefers-reduced-motion");
  feature->SetString("value", reduce ? "reduce" : "no-preference");
  list->SetDictionary(0, feature);
  params->SetList("features", list);
  const bool sent = page && page->DevToolsForTest("Emulation.setEmulatedMedia", params,
                                                  [done](bool, const std::string&) { done(); });
  if (!sent) done();
}

void EvalStep(const std::string& name, PageFn page, const std::string& key, const std::string& expression,
              int timeout_ms = 15000) {
  Do(name, [page, key, expression] {
       Local().erase(key);
       Eval(page(), expression, [key](const std::string& v) { Local()[key] = v; });
     },
     [key] { return Local().count(key) > 0; }, timeout_ms);
}

void EmulateStep(const std::string& name, PageFn page, bool reduce) {
  auto key = std::make_shared<std::string>("emulate:" + name);
  Do(name, [page, reduce, key] {
       Local().erase(*key);
       Emulate(page(), reduce, [key] { Local()[*key] = "ok"; });
     },
     [key] { return Local().count(*key) > 0; }, 8000);
}

// ---- what to read ----------------------------------------------------------------------

// Computed transitions of the elements in |selectors|: "sel=durations|ease".
// Durations in ms (a list per property), "glide" / "settle" / "leave" when
// every timing function is one of the shared curves.
std::string TransitionProbe(const std::vector<std::string>& selectors) {
  std::string list = "[";
  for (const auto& s : selectors) list += (list.size() > 1 ? "," : "") + Js(s);
  list += "]";
  return "(function(){var C={'cubic-bezier(0.22, 1, 0.36, 1)':'settle','cubic-bezier(0.4, 0, 1, 1)':'leave',"
         "'cubic-bezier(0.4, 0, 0.2, 1)':'glide'};return " + list +
         ".map(function(s){var e=document.querySelector(s);if(!e)return s+'=missing';"
         "var c=getComputedStyle(e);var d=c.transitionDuration.split(', ').map(function(x){"
         "return Math.round(parseFloat(x)*(x.indexOf('ms')>0?1:1000))});"
         "var t=c.transitionTimingFunction.split(/, (?=cubic|ease|linear|step)/).map(function(x){return C[x]||x});"
         "var u=t.filter(function(x,i){return t.indexOf(x)===i});"
         "return s+'='+d.join(',')+'|'+u.join(',')}).join(' ; ')})()";
}

// The shared helper's behaviour, read on whatever page loads motion.js:
// tokens, the same numbers in JS, and what enter / leave / fadeIn / glide
// keep when movement is dropped.
const char kHelperProbe[] =
    "(function(){var r=document.documentElement,cs=getComputedStyle(r);"
    "function v(n){return cs.getPropertyValue(n).trim()}"
    "var m=[v('--move-settle'),v('--move-leave'),v('--move-glide')].join('/');"
    "var f=[v('--fade-in'),v('--fade-out'),v('--fade-glide')].join('/');"
    "var cur=[v('--ease-settle'),v('--ease-leave'),v('--ease-glide')].join('/');"
    "var B=window.BirchMotion;if(!B)return 'no-BirchMotion';"
    "var jsf=[B.fades.in,B.fades.out,B.fades.glide].map(function(x){return x+'ms'}).join('/');"
    "var jsm=[B.durations.settle,B.durations.leave,B.durations.glide].map(function(x){return x+'ms'}).join('/');"
    "var jsc=[B.curves.settle,B.curves.leave,B.curves.glide].join('/');"
    "var t=document.createElement('div');document.body.appendChild(t);"
    "function d(a){var k=a.effect.getKeyframes(),tm=a.effect.getTiming();"
    "var out=(k.some(function(x){return 'transform' in x})?'T':'-')+(k.some(function(x){return 'opacity' in x})?'O':'-')"
    "+','+tm.duration+','+tm.easing;a.cancel();return out}"
    "var o=[d(B.enter(t)),"
    "d(B.animate(t,[{opacity:1,transform:'none'},{opacity:0,transform:'scale(0.97)'}],'leave')),"
    "d(B.fadeIn(t)),d(B.fadeOut(t)),"
    "d(B.animate(t,[{opacity:0.5,transform:'translateX(-12px)'},{opacity:1,transform:'none'}],'glide'))].join(' ; ');"
    "t.remove();"
    "return 'reduced='+B.reduced()+'|move='+m+'|fade='+f+'|ease='+cur+'|js-fade='+jsf+'|js-move='+jsm"
    "+'|js-ease='+(jsc===cur?'same':jsc)+'|'+o})()";

const char kCurves[] =
    "cubic-bezier(0.22, 1, 0.36, 1)/cubic-bezier(0.4, 0, 1, 1)/cubic-bezier(0.4, 0, 0.2, 1)";

std::string HelperNormal() {
  return std::string("reduced=false|move=220ms/140ms/180ms|fade=140ms/120ms/160ms|ease=") + kCurves +
         "|js-fade=140ms/120ms/160ms|js-move=220ms/140ms/180ms|js-ease=same|"
         "TO,220,cubic-bezier(0.22, 1, 0.36, 1) ; TO,140,cubic-bezier(0.4, 0, 1, 1) ; "
         "-O,140,cubic-bezier(0.22, 1, 0.36, 1) ; -O,120,cubic-bezier(0.4, 0, 1, 1) ; "
         "TO,180,cubic-bezier(0.4, 0, 0.2, 1)";
}
// Reduce Motion: movement tokens 0, fades kept, transform dropped from every
// helper animation (the timing stays, so the fade runs as long as before).
std::string HelperReduced() {
  return std::string("reduced=true|move=0ms/0ms/0ms|fade=140ms/120ms/160ms|ease=") + kCurves +
         "|js-fade=140ms/120ms/160ms|js-move=220ms/140ms/180ms|js-ease=same|"
         "-O,220,cubic-bezier(0.22, 1, 0.36, 1) ; -O,140,cubic-bezier(0.4, 0, 1, 1) ; "
         "-O,140,cubic-bezier(0.22, 1, 0.36, 1) ; -O,120,cubic-bezier(0.4, 0, 1, 1) ; "
         "-O,180,cubic-bezier(0.4, 0, 0.2, 1)";
}

// Pauses every web animation on the page at |ms| (a frozen mid-animation frame).
std::string FreezeAt(int ms) {
  return "(function(){var n=0;document.getAnimations().forEach(function(a){a.pause();a.currentTime=" +
         std::to_string(ms) + ";n++});return String(n)})()";
}
const char kFinishAll[] =
    "(function(){document.getAnimations().forEach(function(a){try{a.finish()}catch(e){}});return 'ok'})()";

// The animation on |css| (its target): "<count>,<duration>,<easing>,<has transform>".
std::string AnimationOf(const std::string& css) {
  return "(function(){var a=document.getAnimations().filter(function(x){return x.effect&&x.effect.target&&"
         "x.effect.target.matches(" + Js(css) + ")});if(!a.length)return 'none';"
         "var t=a[0].effect.getTiming(),k=a[0].effect.getKeyframes();"
         "return a.length+','+t.duration+','+t.easing+','+(k.some(function(x){return 'transform' in x})?'T':'-')})()";
}
const char kSettle[] = "cubic-bezier(0.22, 1, 0.36, 1)";

struct Sample {
  int y, h, target;
  bool animating;
};
struct State {
  std::vector<Sample> samples;
  std::string typed;
  double scale_open = -1;
  bool animating_open = false;
  int masks_open = -1;
  std::string tab;
};

// Samples the command bar's overlay every ~8 ms for |ms|.
void SampleBar(std::shared_ptr<State> st, int ms) {
  auto until = std::make_shared<std::chrono::steady_clock::time_point>(
      std::chrono::steady_clock::now() + std::chrono::milliseconds(ms));
  auto loop = std::make_shared<std::function<void()>>();
  *loop = [st, until, loop] {
    if (std::chrono::steady_clock::now() > *until) return;
    const CefRect r = M()->BarOverlayBoundsForTest();
    st->samples.push_back({r.y, r.height, M()->BarBounds().height, M()->BarHeightAnimatingForTest()});
    Post([loop] { (*loop)(); }, 8);
  };
  (*loop)();
}

std::string Str(int v) { return std::to_string(v); }

// What a native motion showed, read every ~4 ms for |ms|.
struct Track {
  std::vector<std::vector<int>> frames;  // each different reading, in order
};
void Record(std::shared_ptr<Track> track, std::function<std::vector<int>()> read, int ms) {
  track->frames.clear();
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  auto loop = std::make_shared<std::function<void()>>();
  *loop = [track, read, until, loop] {
    std::vector<int> now = read();
    if (track->frames.empty() || track->frames.back() != now) track->frames.push_back(std::move(now));
    if (std::chrono::steady_clock::now() > until) return;
    Post([loop] { (*loop)(); }, 4);
  };
  (*loop)();
}
// Column |i| of a track: only ever going one way.
bool OneWay(const Track& t, size_t i) {
  bool up = true, down = true;
  for (size_t n = 1; n < t.frames.size(); ++n) {
    if (t.frames[n][i] < t.frames[n - 1][i]) up = false;
    if (t.frames[n][i] > t.frames[n - 1][i]) down = false;
  }
  return up || down;
}
std::string Column(const Track& t, size_t i) {
  std::string out;
  for (const auto& f : t.frames) out += (out.empty() ? "" : ",") + Str(f[i]);
  return out;
}

// Arms a look at the sidebar's rows at the moment the page changes them (a
// mutation's microtask, before the next frame): which row left and where it
// stands, and how the others are carried from their old places.
const char kArmRows[] =
    "(function(){var list=document.getElementById('tabs');var top=function(e){return Math.round(e.getBoundingClientRect().top)};"
    "var was=new Map([].map.call(list.children,function(e){return [e,top(e)]}));window.__rows=null;"
    "new MutationObserver(function(_,o){if(window.__rows)return;o.disconnect();"
    "var out={leaving:0,still:true,moved:0,held:true,fresh:0,flow:true,ms:''};"
    "[].forEach.call(list.children,function(e){var before=was.get(e);"
    "var a=e.getAnimations().filter(function(x){return !(x instanceof CSSTransition)&&!(x instanceof CSSAnimation)});"
    "if(e.classList.contains('row-leaving')){out.leaving++;if(Math.abs(top(e)-before)>1)out.still=false;"
    "if(getComputedStyle(e).position!=='absolute')out.flow=false;if(a[0])out.ms=String(a[0].effect.getTiming().duration)}"
    "else if(before===undefined){out.fresh++;if(a[0])out.ms=String(a[0].effect.getTiming().duration)}"
    "else if(a.length){out.moved++;if(Math.abs(top(e)-before)>1)out.held=false}});"
    "window.__rows=out}).observe(list,{childList:true,subtree:true,attributes:true,attributeFilter:['class']});return 'armed'})()";
const char kReadRows[] =
    "new Promise(function(done){var n=0;(function go(){if(!window.__rows&&n++<80){setTimeout(go,50);return}"
    "setTimeout(function(){var r=window.__rows||{};var list=document.getElementById('tabs');"
    "var left=list.querySelectorAll('.row-leaving').length;var held=0;"
    "[].forEach.call(list.children,function(e){held+=e.getAnimations().filter(function(x){return !(x instanceof CSSTransition)}).length});"
    "done('leaving='+r.leaving+' still='+r.still+' out-of-flow='+r.flow+' fresh='+r.fresh+' moved='+(r.moved>0)+"
    "' from-old-place='+r.held+' ms='+r.ms+' | after: leaving='+left+' animations='+held)},600)})()})";

}  // namespace

BIRCH_TEST_SCENARIO(motion) {
  auto st = std::make_shared<State>();
  const std::string a = H("motiona.example"), b = H("motionb.example");
  PageFn sidebar = [] { return M()->sidebar_page(); };
  PageFn bar_page = [] { return M()->command_bar_page(); };
  PageFn find_page = [] { return M()->find_bar() ? M()->find_bar()->page() : nullptr; };
  PageFn strip = [] { return M()->peek_strip(); };
  PageFn divider = [] { return M()->split_view() ? M()->split_view()->divider_page(0) : nullptr; };

  LoadStep("tab on site A", M, a + "/page1.html", [](const std::string& u) { return EndsWith(u, "/page1.html"); });
  Then("remember the tab", [st] { st->tab = M()->selected_id().value_or(""); });

  // ---- Ctrl+S: the sidebar and the page card glide together --------------------------------
  auto track = std::make_shared<Track>();
  auto glide = [] { const CefPoint p = M()->SidebarGlideForTest(); return std::vector<int>{p.x, p.y}; };
  for (const bool hide : {true, false}) {
    Then(hide ? "Ctrl+S hides the sidebar" : "Ctrl+S shows the sidebar", [track, glide] {
      Record(track, glide, 700);
      M()->HandleStroke("ctrl+s");
    });
    Sleep(1000);
    Then("check the glide", [track, hide] {
      const std::string what = hide ? "Ctrl+S (hide): " : "Ctrl+S (show): ";
      const Track& t = *track;
      Expect("motion", what + "the sidebar and the page glide (at least five frames between)", "yes",
             YesNo(t.frames.size() >= 7));
      Expect("motion", what + "both only ever move one way", "yes", YesNo(OneWay(t, 0) && OneWay(t, 1)));
      bool together = true;
      for (const auto& f : t.frames) {
        // Between the ends the card keeps its distance to the sidebar's edge.
        if (std::abs((f[1] - t.frames.back()[1]) - (f[0] - t.frames.back()[0])) > 12) together = false;
      }
      Expect("motion", what + "the page follows the sidebar's edge", "yes", YesNo(together));
      Expect("motion", what + "it ends in the new mode", hide ? "hidden" : "pinned", M()->sidebar_mode());
      platform::Log("motion: glide sidebar " + Column(t, 0));
      platform::Log("motion: glide page " + Column(t, 1));
    });
  }
  Then("Ctrl+S held mid-way", [] { ui::motion::HoldForTest(0.5); M()->HandleStroke("ctrl+s"); });
  Sleep(600);
  Then("a screenshot moment (glide)", [] { platform::Log("motion: shot glide"); });
  Sleep(2500);
  Then("let it go", [] { ui::motion::ReleaseForTest(); });
  Do("it lands hidden", [] {}, [] { return M()->sidebar_mode() == "hidden" && M()->SidebarGlideForTest().x < 20; }, 5000);
  Then("show it again", [] { M()->HandleStroke("ctrl+s"); });
  Do("it is back", [] {}, [] { return M()->sidebar_mode() == "pinned" && M()->SidebarGlideForTest().x > 100; }, 5000);
  Sleep(600);
  Then("Ctrl+S twice, the second mid-way", [track, glide] {
    Record(track, glide, 900);
    M()->HandleStroke("ctrl+s");
    Post([] { M()->HandleStroke("ctrl+s"); }, 90);
  });
  Sleep(1200);
  Then("check the turn", [track] {
    Expect("motion", "Ctrl+S again mid-way turns round and ends pinned at full width", "pinned|yes",
           M()->sidebar_mode() + "|" + YesNo(track->frames.back() == track->frames.front()));
  });
  Then("Ctrl+S with Reduce Motion", [track, glide] {
    ui::motion::ForceReducedForTest(1);
    Record(track, glide, 300);
    M()->HandleStroke("ctrl+s");
  });
  Sleep(500);
  Then("check it jumps", [track] {
    Expect("motion", "Reduce Motion: Ctrl+S does not glide", "yes", YesNo(track->frames.size() <= 3));
    M()->HandleStroke("ctrl+s");
    ui::motion::ForceReducedForTest(-1);
  });
  Do("pinned again", [] {}, [] { return M()->sidebar_mode() == "pinned"; }, 5000);
  Sleep(400);

  // ---- tab rows: neighbours glide, a closing row fades where it stood ------------------------
  Do("three more tabs", [a] { for (int i = 2; i < 5; ++i) Local()["tab" + Str(i)] = M()->NewTab(a + "/page2.html?" + Str(i), false); }, [] { return true; });
  Sleep(1500);
  EvalStep("arm the rows (open)", sidebar, "rows-arm", kArmRows);
  Then("open a tab", [a] { Local()["row-tab"] = M()->NewTab(a + "/page2.html?mid", false); });
  EvalStep("read the rows (open)", sidebar, "rows-open", kReadRows);
  Then("check opening", [] {
    Expect("motion", "opening a tab: its row arrives over 200 ms, the others glide from where they were",
           "leaving=0 still=true out-of-flow=true fresh=1 moved=true from-old-place=true ms=200 | after: leaving=0 animations=0",
           L("rows-open"));
  });
  EvalStep("arm the rows (close)", sidebar, "rows-arm", kArmRows);
  Then("close it", [] { M()->CloseTab(L("row-tab")); });
  EvalStep("read the rows (close)", sidebar, "rows-close", kReadRows);
  EvalStep("freeze the next change", sidebar, "rows-freeze",
           "(function(){var l=document.getElementById('tabs');new MutationObserver(function(_,o){"
           "if(!l.querySelector('.row-leaving'))return;o.disconnect();window.__frozen=document.getAnimations();"
           "window.__frozen.forEach(function(a){a.pause();a.currentTime=70})}).observe(l,{childList:true,subtree:true,attributes:true});return 'armed'})()");
  Then("close a middle tab, frozen", [] { M()->CloseTab(L("tab3")); });
  Sleep(500);
  Then("a screenshot moment (rows)", [] { platform::Log("motion: shot rows"); });
  Sleep(2500);
  EvalStep("let the rows go", sidebar, "rows-go",
           "(function(){(window.__frozen||[]).forEach(function(a){a.play()});return String((window.__frozen||[]).length)})()");
  Then("check closing", [] {
    Expect("motion", "closing a tab: its row fades where it stood over 200 ms, the others glide up",
           "leaving=1 still=true out-of-flow=true fresh=0 moved=true from-old-place=true ms=200 | after: leaving=0 animations=0",
           L("rows-close"));
  });

  // ---- another space: its colours crossfade while the sidebar is pinned ------------------------
  EvalStep("arm the colours", sidebar, "ghost-arm",
           "(function(){window.__ghost='none';new MutationObserver(function(_,o){var g=document.querySelector('.backdrop-ghost');"
           "if(!g)return;o.disconnect();var a=g.getAnimations()[0];var p=g.getContext('2d').getImageData(g.width>>1,g.height>>1,1,1).data;"
           "window.__ghost=(a?a.effect.getTiming().duration:'still')+'|'+(p[3]===255)}).observe(document.body,{childList:true});return 'armed'})()");
  Then("to a space of another colour", [track] {
    core::Theme theme;
    theme.colors = {"#D94F30"};
    const std::string home = M()->store().CurrentSpace(M()->session()).id;
    Local()["home-space"] = home;
    const std::string id = M()->store().AddSpace("Red", "R", theme);
    Record(track, [] { return std::vector<int>{static_cast<int>(M()->BackdropMixForTest() * 1000)}; }, 700);
    M()->SelectSpace(id);
  });
  Sleep(900);
  EvalStep("the page's copy", sidebar, "ghost", "window.__ghost+'|'+document.querySelectorAll('.backdrop-ghost').length");
  Then("check the colours", [track] {
    Expect("motion", "space colours (pinned): the sidebar's old colours fade out over 420 ms, then go", "420|true|0", L("ghost"));
    Expect("motion", "space colours: the window's crossfade with them (at least five steps, one way)", "yes",
           YesNo(track->frames.size() >= 7 && track->frames.back()[0] == 1000));
    platform::Log("motion: colours " + Column(*track, 0));
    ui::motion::HoldForTest(0.4);
    M()->SelectSpace(L("home-space"));
  });
  EvalStep("freeze the colours", sidebar, "ghost-freeze",
           "new Promise(function(done){var n=0;(function go(){var g=document.querySelector('.backdrop-ghost');"
           "if(!g&&n++<60){requestAnimationFrame(go);return}window.__frozen=document.getAnimations();"
           "window.__frozen.forEach(function(a){a.pause();a.currentTime=168});done(g?'frozen':'none')})()})");
  Sleep(400);
  Then("a screenshot moment (colours)", [] { platform::Log("motion: shot colours"); });
  Sleep(2500);
  Then("let the window's colours go", [] { ui::motion::ReleaseForTest(); });
  EvalStep("let the page's colours go", sidebar, "ghost-go",
           "(function(){(window.__frozen||[]).forEach(function(a){a.play()});return 'ok'})()");
  Sleep(900);

  // ---- going: Library, dialogs and menus fade, closed at once for everything else --------------
  EvalStep("Library, dialog, menus", sidebar, "going",
           "(async function(){var wait=function(ms){return new Promise(function(r){setTimeout(r,ms)})};var out=[];"
           "var look=async function(name,el,open,close){open();await wait(400);var r=el.getBoundingClientRect();close();"
           "getComputedStyle(el).opacity;var t=el.getAnimations().filter(function(a){return a.transitionProperty==='opacity'})[0];"
           "var s=el.getBoundingClientRect();var c=getComputedStyle(el);"
           "out.push(name+'='+(t?t.effect.getTiming().duration:'none')+','+(c.display!=='none')+','+c.pointerEvents+','"
           "+(Math.abs(r.top-s.top)<1&&Math.abs(r.left-s.left)<1&&Math.abs(r.width-s.width)<1));"
           "await wait(300);out.push(getComputedStyle(el).display)};"
           "var d=function(id){return document.getElementById(id)};"
           "var arch=d('archive');await look('library',arch,function(){arch.showModal()},function(){arch.close()});"
           "var ed=d('folder-editor');await look('dialog',ed,function(){ed.showModal();BirchMotion.release(BirchMotion.enter(ed),ed)},function(){ed.close()});"
           "var em=d('row-menu');await look('menu',em,function(){em.hidden=false},function(){BirchMotion.hide(em)});"
           "return out.join(' ')})()");
  Then("check what goes", [] {
    Expect("motion", "the Library (140 ms), a dialog and a menu (120 ms) fade where they stood, out of the pointer's way",
           "library=140,true,none,true none dialog=120,true,none,true none menu=120,true,none,true none", L("going"));
  });

  // ---- the sidebar: tokens, helper, transitions --------------------------------------------
  EvalStep("sidebar: helper probe", sidebar, "sidebar-helper", kHelperProbe);
  Then("check the sidebar's tokens and helper", [] {
    Expect("motion", "sidebar: tokens, JS numbers and the helper's animations are the shared ones",
           HelperNormal(), L("sidebar-helper"));
  });
  EvalStep("sidebar: transitions", sidebar, "sidebar-tx",
           TransitionProbe({".tabs li.tab.selected", ".tabs li.tab .close", "#back", "#library-button .ring-fill",
                            ".library-tabs button", ".site-block", "#ask-card button", "#clear-card button"}));
  Then("check the sidebar's transitions", [] {
    // The selected row: its highlight fades in over the Mac's 220 ms (a row
    // losing it takes 100 ms) and the press scale 180 ms; the close x
    // fades in 140 ms; buttons crossfade 160 ms; the download ring moves 250 ms.
    Expect("motion", "the selected row's highlight fades in over the Mac's 220 ms (fade-select), press move-glide",
           ".tabs li.tab.selected=220,180|glide", L("sidebar-tx").substr(0, L("sidebar-tx").find(" ; ")));
    const std::string tx = L("sidebar-tx");
    platform::Log("motion: sidebar transitions: " + tx);
    Expect("motion", "the close x fades in with fade-in", "yes",
           YesNo(tx.find(".tabs li.tab .close=140|glide") != std::string::npos));
    Expect("motion", "icon buttons crossfade with fade-glide and press with move-glide", "yes",
           YesNo(tx.find("#back=160,160,160,180|glide") != std::string::npos));
    Expect("motion", "the download ring's fill moves over the Mac's 250 ms", "yes",
           YesNo(tx.find("#library-button .ring-fill=250|glide") != std::string::npos));
    Expect("motion", "Library tabs crossfade with fade-glide", "yes",
           YesNo(tx.find(".library-tabs button=160,160|glide") != std::string::npos));
    Expect("motion", "every probed sidebar element exists", "no", YesNo(tx.find("=missing") != std::string::npos));
    Expect("motion", "the site-controls button (motion-glide) fades and moves with the glide tokens", "yes",
           YesNo(tx.find(".site-block=160,160,160,180|glide") != std::string::npos));
    Expect("motion", "the question and clear cards' buttons use the shared crossfade", "yes",
           YesNo(tx.find("#ask-card button=160,160,160,180|glide") != std::string::npos &&
                 tx.find("#clear-card button=160,160,160,180|glide") != std::string::npos));
  });

  // ---- Reduce Motion in the sidebar --------------------------------------------------------
  EmulateStep("sidebar: emulate Reduce Motion", sidebar, true);
  EvalStep("sidebar: helper probe (reduced)", sidebar, "sidebar-helper-r", kHelperProbe);
  EvalStep("sidebar: transitions (reduced)", sidebar, "sidebar-tx-r",
           TransitionProbe({".tabs li.tab.selected", "#library-button .ring-fill", "#back"}));
  Do("the native pieces follow the same setting", [] {}, [] { return ui::motion::ReducedMotion(); }, 5000);
  EmulateStep("sidebar: clear the emulation", sidebar, false);
  Do("...and its change back", [] {}, [] { return !ui::motion::ReducedMotion(); }, 5000);
  Then("check Reduce Motion in the sidebar", [] {
    Expect("motion", "Reduce Motion: movement tokens 0, fades kept, helpers drop transform",
           HelperReduced(), L("sidebar-helper-r"));
    Expect("motion", "Reduce Motion: the row's press scale and the ring stop moving, the fade stays",
           ".tabs li.tab.selected=220,0|glide ; #library-button .ring-fill=0|glide ; #back=160,160,160,0|glide",
           L("sidebar-tx-r"));
  });

  // ---- the command bar: rows, fades, the spring, typing ------------------------------------
  Do("Ctrl+T opens the bar", [] { M()->OpenCommandBar(false); },
     [] { return M()->command_bar_mode() == "new" && M()->command_bar_page() != nullptr; }, 15000);
  EvalStep("command bar: wait for the field", bar_page, "bar-ready",
           "new Promise(function(done){var n=0;(function go(){var b=document.getElementById('bar');"
           "if((b.hidden||document.activeElement!==document.getElementById('text'))&&n++<60){setTimeout(go,100);return}"
           "done(b.hidden?'hidden':(document.activeElement===document.getElementById('text')?'focused':'unfocused'))})()})");
  Then("check the bar opened", [] { Expect("motion", "the command bar's field has the keyboard", "focused", L("bar-ready")); });
  EvalStep("command bar: helper probe", bar_page, "bar-helper", kHelperProbe);
  // The open fade lasts 140 ms and may be over by the time this probe runs on a slow machine, so
  // replay the shared helper's fade on the bar (nothing else running) and read that animation.
  EvalStep("command bar: the card fades in (no movement)", bar_page, "bar-fade",
           "(function(){document.getAnimations().forEach(function(a){a.cancel()});"
           "BirchMotion.fadeIn(document.getElementById('bar'));return " + AnimationOf("#bar") + "})()");
  Then("check the bar's fade", [] {
    Expect("motion", "the bar's own animation: one, 140 ms (fade-in), settle curve, opacity only",
           std::string("1,140,") + kSettle + ",-", L("bar-fade"));
    Expect("motion", "command bar page: the shared helper numbers", HelperNormal(), L("bar-helper"));
  });
  // Type "wi", and the moment the rows show (their enter animation running)
  // type "k": it lands, in the field that kept the keyboard.
  Do("typing while the rows arrive",
     [st] {
       Local().erase("typed");
       st->samples.clear();
       SampleBar(st, 900);
       Eval(M()->command_bar_page(),
            "(function(){var i=document.getElementById('text');window.__t=[];"
            "i.addEventListener('input',function(){window.__t.push(performance.now())});return 'armed'})()",
            [](const std::string&) {
              Insert(M()->command_bar_page(), "wi", [] {
                Eval(M()->command_bar_page(),
                     "new Promise(function(done){var n=0;(function go(){var rows=document.querySelectorAll('#results .row');"
                     "if(!rows.length&&n++<600){requestAnimationFrame(go);return}"
                     "window.__seen=performance.now();"
                     "done(rows.length+'|'+document.getAnimations().filter(function(a){return a.playState==='running'}).length)})()})",
                     [](const std::string& seen) {
                       Insert(M()->command_bar_page(), "k", [seen] {
                         Eval(M()->command_bar_page(),
                              "(function(){var i=document.getElementById('text');"
                              "return i.value+'|'+(document.activeElement===i)+'|'+Math.round(window.__t[window.__t.length-1]-window.__seen)})()",
                              [seen](const std::string& after) { Local()["typed"] = seen + "|" + after; });
                       });
                     });
              });
            });
     },
     [] { return Local().count("typed") > 0; }, 20000);
  Then("check typing during the row animation", [] {
    const std::string v = L("typed");  // rows|running|value|focused|ms
    std::vector<std::string> p;
    std::stringstream ss(v);
    for (std::string s; std::getline(ss, s, '|');) p.push_back(s);
    Expect("motion", "typing 'k' while rows animate: the field holds 'wik' and keeps the keyboard", "wik|true",
           p.size() >= 4 ? p[2] + "|" + p[3] : v);
    Expect("motion", "...rows arrived with animations running", "yes",
           YesNo(p.size() >= 2 && std::atoi(p[0].c_str()) > 0 && std::atoi(p[1].c_str()) > 0));
    Expect("motion", "...and the keystroke landed within the 220 ms the rows take", "yes",
           YesNo(p.size() >= 5 && std::atoi(p[4].c_str()) >= 0 && std::atoi(p[4].c_str()) < 220));
  });
  Sleep(900);
  Then("check the list height spring", [st] {
    int top_min = 1 << 30, top_max = -1, start_h = 0, end_h = 0, target = 0, mid = 0;
    int low = 1 << 30, high = -1, max_step = 0;
    bool monotone = true, within = true;
    for (size_t i = 0; i < st->samples.size(); ++i) {
      const Sample& s = st->samples[i];
      top_min = std::min(top_min, s.y);
      top_max = std::max(top_max, s.y);
      if (i == 0) start_h = s.h;
      end_h = s.h;
      target = s.target;
      low = std::min({low, s.target, start_h});
      high = std::max({high, s.target, start_h});
      // Always nearer the target it has had for a moment (a new target may
      // find it still moving the other way: the letters come one by one, and
      // the list grows with the first and shrinks with the last).
      if (i > 3 && st->samples[i - 3].target == s.target &&
          std::abs(s.h - s.target) > std::abs(st->samples[i - 1].h - s.target) + 1) monotone = false;
      if (s.h != start_h && std::abs(s.h - s.target) > 2) mid++;
      max_step = std::max(max_step, i > 0 ? std::abs(s.h - st->samples[i - 1].h) : 0);
    }
    for (const Sample& s : st->samples) if (s.h < low - 1 || s.h > high + 1) within = false;
    Expect("motion", "command bar: the top edge never moved while the list grew", "yes",
           YesNo(!st->samples.empty() && top_min == top_max));
    Expect("motion", "...the height glided (frames between start and target), never beyond it", "yes",
           YesNo(high > low + 40 && mid >= 2 && max_step < high - low && within));
    Expect("motion", "...and settled exactly on the target", Str(target), Str(end_h));
    Expect("motion", "...with no jump back (critically damped)", "yes", YesNo(monotone));
    std::string heights;
    for (const Sample& s : st->samples) {
      const std::string one = Str(s.h) + ">" + Str(s.target);
      if (heights.size() < one.size() || heights.compare(heights.size() - one.size(), one.size(), one) != 0) {
        heights += " " + one;
      }
    }
    platform::Log("motion: heights (height>target)" + heights);
    platform::Log("motion: spring start=" + Str(start_h) + " end=" + Str(end_h) + " mid-frames=" + Str(mid) +
                  " samples=" + Str(static_cast<int>(st->samples.size())));
  });
  // Keep two rows leaving and entering singly: a prefix change swaps rows.
  EvalStep("command bar: rows transition", bar_page, "bar-rows",
           TransitionProbe({"#results .row", "#bar"}));
  Then("check the rows' crossfade", [] {
    Expect("motion", "command bar rows crossfade hover and selection with fade-glide", "yes",
           YesNo(L("bar-rows").find("#results .row=160,160,160|glide") != std::string::npos));
  });
  // Mid-animation picture: empty the field and type again, then freeze.
  Do("rows arrive again (for a picture)",
     [] {
       Local().erase("bar-shot");
       Eval(M()->command_bar_page(),
            "(function(){var i=document.getElementById('text');i.value='';i.dispatchEvent(new Event('input',{bubbles:true}));return 'cleared'})()",
            [](const std::string&) {
              Insert(M()->command_bar_page(), "bo", [] {
                Eval(M()->command_bar_page(),
                     "new Promise(function(done){var n=0;(function go(){if(!document.querySelector('#results .row')&&n++<600){"
                     "requestAnimationFrame(go);return}"
                     "document.getAnimations().forEach(function(a){a.pause();a.currentTime=110});done('frozen')})()})",
                     [](const std::string& v) { Local()["bar-shot"] = v; });
              });
            });
     },
     [] { return Local().count("bar-shot") > 0; }, 15000);
  Then("command bar frozen mid-animation", [] { platform::Log("motion: shot bar"); });
  Sleep(4000);
  EvalStep("command bar: resume", bar_page, "bar-resume", kFinishAll);
  // Reduce Motion: the overlay snaps (no gliding height) and rows only fade.
  Then("force Reduce Motion natively", [] { ui::motion::ForceReducedForTest(1); });
  EmulateStep("command bar: emulate Reduce Motion", bar_page, true);
  EvalStep("command bar: helper probe (reduced)", bar_page, "bar-helper-r", kHelperProbe);
  Do("change the rows with Reduce Motion on",
     [st] {
       Local().erase("typed-r");
       st->samples.clear();
       SampleBar(st, 700);
       Eval(M()->command_bar_page(),
            "(function(){var i=document.getElementById('text');i.value='';i.dispatchEvent(new Event('input',{bubbles:true}));return 'cleared'})()",
            [](const std::string&) { Local()["typed-r"] = "done"; });
     },
     [] { return Local().count("typed-r") > 0; }, 8000);
  Sleep(800);
  Then("check Reduce Motion in the command bar", [st] {
    int growth_frames = 0, hmin = 1 << 30, hmax = 0;
    for (size_t i = 1; i < st->samples.size(); ++i) {
      hmin = std::min(hmin, st->samples[i].h);
      hmax = std::max(hmax, st->samples[i].h);
      if (st->samples[i].animating) growth_frames++;
    }
    Expect("motion", "Reduce Motion: the command bar's helper drops movement, keeps fades", HelperReduced(),
           L("bar-helper-r"));
    Expect("motion", "Reduce Motion: the list height never glides (no spring running)", "0", Str(growth_frames));
    Expect("motion", "Reduce Motion: the overlay height is the target", Str(M()->BarBounds().height),
           Str(M()->BarOverlayBoundsForTest().height));
  });
  EmulateStep("command bar: clear the emulation", bar_page, false);
  // Closing: over at once for the app, on screen for the Mac's 130 ms.
  Then("close the bar", [track] {
    ui::motion::ForceReducedForTest(-1);
    Record(track, [] {
      const bool shown = M()->BarOverlayVisibleForTest();
      return std::vector<int>{shown ? M()->BarOverlayBoundsForTest().height : 0};
    }, 400);
    M()->CloseCommandBar(true);
    Expect("motion", "closing the command bar: closed at once, its picture still there", "hidden|yes",
           (M()->command_bar_mode().empty() ? "hidden" : M()->command_bar_mode()) + "|" +
               YesNo(M()->BarOverlayVisibleForTest()));
  });
  EvalStep("the page fades it", bar_page, "bar-going",
           "new Promise(function(done){var n=0;(function go(){var a=document.getElementById('bar').getAnimations()"
           ".filter(function(x){return !(x instanceof CSSTransition)}).pop();if((!a||a.effect.getTiming().duration===140)&&n++<10){setTimeout(go,8);return}"
           "var t=a?a.effect.getTiming():{};setTimeout(function(){done(t.duration+'|'+t.easing+'|'+document.getElementById('bar').hidden)},300)})()})");
  Sleep(500);
  Then("check the bar went", [track] {
    Expect("motion", "closing the command bar: its page fades over 130 ms (leave), then clears",
           "130|cubic-bezier(0.4, 0, 1, 1)|true", L("bar-going"));
    Expect("motion", "closing the command bar: gone after it", "0", Str(track->frames.back()[0]));
    platform::Log("motion: bar closing " + Column(*track, 0));
  });

  // ---- find on page: slides up, typing lands ------------------------------------------------
  Do("Ctrl+F opens the find bar", [] { M()->HandleStroke("ctrl+f"); },
     [] { return M()->find_open() && M()->find_bar() && M()->find_bar()->page(); }, 15000);
  Do("typing while the find bar slides up",
     [] {
       Local().erase("find-typed");
       Eval(M()->find_bar()->page(),
            "new Promise(function(done){var n=0,i=document.getElementById('text');window.__t=[];"
            "i.addEventListener('input',function(){window.__t.push(performance.now())});"
            "(function go(){var b=document.getElementById('bar');if(b.hidden&&n++<600){requestAnimationFrame(go);return}"
            "window.__seen=performance.now();"
            "done(document.getAnimations().filter(function(a){return a.playState==='running'}).length+'|'+(document.activeElement===i))})()})",
            [](const std::string& seen) {
              Insert(M()->find_bar()->page(), "alp", [seen] {
                Eval(M()->find_bar()->page(),
                     "(function(){var i=document.getElementById('text');return i.value+'|'+(document.activeElement===i)+'|'+"
                     "Math.round(window.__t[window.__t.length-1]-window.__seen)})()",
                     [seen](const std::string& after) { Local()["find-typed"] = seen + "|" + after; });
              });
            });
     },
     [] { return Local().count("find-typed") > 0; }, 20000);
  Then("check typing into the sliding find bar", [] {
    std::vector<std::string> p;
    std::stringstream ss(L("find-typed"));  // running|focused|value|focused|ms
    for (std::string s; std::getline(ss, s, '|');) p.push_back(s);
    Expect("motion", "find bar: the field had the keyboard and an animation was running when it showed", "yes",
           YesNo(p.size() >= 2 && std::atoi(p[0].c_str()) >= 1 && p[1] == "true"));
    Expect("motion", "find bar: typing during the slide lands ('alp') and the field keeps the keyboard", "alp|true",
           p.size() >= 4 ? p[2] + "|" + p[3] : L("find-typed"));
    Expect("motion", "find bar: ...within the 220 ms slide", "yes",
           YesNo(p.size() >= 5 && std::atoi(p[4].c_str()) >= 0 && std::atoi(p[4].c_str()) < 220));
  });
  EvalStep("find bar: helper probe", find_page, "find-helper", kHelperProbe);
  EvalStep("find bar: nothing held once it is in", find_page, "find-rest",
           "new Promise(function(done){setTimeout(function(){done(" + AnimationOf("#bar") + ")},300)})");
  EvalStep("find bar: transitions", find_page, "find-tx", TransitionProbe({"#done", "#next", "#previous"}));
  Then("check the find bar", [] {
    Expect("motion", "find bar: its arrival lets go of it", "none", L("find-rest"));
    Expect("motion", "find bar page: the shared helper numbers", HelperNormal(), L("find-helper"));
    Expect("motion", "find bar buttons crossfade with fade-glide", "#done=160,160,160|glide ; #next=160,160,160|glide ; #previous=160,160,160|glide",
           L("find-tx"));
  });
  // Close and open again frozen mid-slide for a picture.
  Then("Esc closes the find bar", [] { M()->HandleEscape(); });
  Sleep(500);
  Do("Ctrl+F again", [] { M()->HandleStroke("ctrl+f"); }, [] { return M()->find_open(); }, 8000);
  EvalStep("find bar: freeze mid-slide", find_page, "find-frozen",
           "new Promise(function(done){var n=0;(function go(){var b=document.getElementById('bar');"
           "if((b.hidden||!document.getAnimations().length)&&n++<300){requestAnimationFrame(go);return}"
           "var a=" + AnimationOf("#bar") + ";" + FreezeAt(90) + ";done(a)})()})");
  Then("find bar frozen mid-slide", [] {
    Expect("motion", "find bar: one slide-up animation, 220 ms (move-settle), settle curve, with movement",
           std::string("1,220,") + kSettle + ",T", L("find-frozen")); platform::Log("motion: shot find"); });
  Sleep(4000);
  EvalStep("find bar: resume", find_page, "find-resume", kFinishAll);
  // Reduce Motion: no slide.
  Then("close the find bar", [] { M()->HandleEscape(); });
  Sleep(500);
  EmulateStep("find bar: emulate Reduce Motion", find_page, true);
  Do("Ctrl+F with Reduce Motion", [] { M()->HandleStroke("ctrl+f"); }, [] { return M()->find_open(); }, 8000);
  EvalStep("find bar: its animation (reduced)", find_page, "find-anim-r",
           "new Promise(function(done){var n=0;(function go(){var b=document.getElementById('bar');"
           "if(b.hidden&&n++<600){requestAnimationFrame(go);return}done(" +
               AnimationOf("#bar") + ")})()})");
  EmulateStep("find bar: clear the emulation", find_page, false);
  Then("check the find bar with Reduce Motion", [] {
    Expect("motion", "Reduce Motion: the find bar is simply there", "none", L("find-anim-r"));
  });
  Then("Esc closes the find bar again", [] { M()->HandleEscape(); });
  Sleep(400);

  // ---- Peek: rounded corners, settles in, fades with Reduce Motion ----------------------------
  Then("open a preview, held a little way in", [st, b] {
    ui::motion::HoldForTest(0.12);
    M()->OpenPeek(b + "/page2.html");
    st->scale_open = 0;
    const CefSize page = M()->PeekPageSizeForTest();
    Local()["peek-page"] = Str(page.width) + "x" + Str(page.height);
  });
  Then("read the card at the first frame", [st] {
    Expect("motion", "Peek: a preview is open", "yes", YesNo(M()->peek_open()));
    st->scale_open = M()->peek_scale_for_test();
    st->animating_open = M()->peek_animating_for_test();
    st->masks_open = M()->peek_corner_masks_for_test();
    Expect("motion", "Peek: the card starts smaller than its final size (it scales in)", "yes",
           YesNo(st->scale_open < 0.99 && st->scale_open > 0.9));
    Expect("motion", "Peek: ...while the motion runs", "yes", YesNo(st->animating_open));
    Expect("motion", "Peek: the card is rounded (four corner masks of radius 10, the Mac's)", "4|10",
           Str(st->masks_open) + "|" + Str(M()->peek_corner_radius_for_test()));
    const std::string card = M()->peek_card_for_test();
    Expect("motion", "Peek: the card's final place is over the page", "yes", YesNo(!card.empty()));
  });
  Do("the strip is up", [] {}, [] { return M()->peek_strip() && M()->peek_strip()->ready(); }, 15000);
  // It may be over by now: replayed, as the command bar's fade.
  EvalStep("peek strip: its settle", strip, "strip-anim",
           "(function(){document.getAnimations().forEach(function(a){a.cancel()});"
           "BirchMotion.enter(document.getElementById('bar'));return " + AnimationOf("#bar") + "})()");
  Then("peek frozen part-way", [] { platform::Log("motion: shot peek"); });
  Sleep(4500);
  Then("release the held animation", [] { ui::motion::ReleaseForTest(); });
  Do("the card settles", [] {}, [] { return !M()->peek_animating_for_test(); }, 5000);
  Then("check the settled card", [] {
    const CefSize page = M()->PeekPageSizeForTest();
    Expect("motion", "Peek: the page had its full size from the first frame (never laid out again)",
           Str(page.width) + "x" + Str(page.height), L("peek-page"));
    Expect("motion", "Peek: settled at full size", "1.00", [] {
      char buf[16];
      snprintf(buf, sizeof buf, "%.2f", M()->peek_scale_for_test());
      return std::string(buf);
    }());
    Expect("motion", "Peek: the corners stay on", "4", Str(M()->peek_corner_masks_for_test()));
    Expect("motion", "Peek strip: one enter animation, 220 ms settle curve", std::string("1,220,") + kSettle + ",T",
           L("strip-anim"));
  });
  Then("peek settled", [] { platform::Log("motion: shot settled"); });
  Sleep(3000);
  EvalStep("peek strip: helper probe", strip, "strip-helper", kHelperProbe);
  EvalStep("peek strip: transitions", strip, "strip-tx", TransitionProbe({"#expand", "#close"}));
  Then("check the strip page", [] {
    Expect("motion", "peek strip page: the shared helper numbers", HelperNormal(), L("strip-helper"));
    Expect("motion", "peek strip buttons crossfade with fade-glide", "#expand=160,160,160|glide ; #close=160,160,160|glide",
           L("strip-tx"));
  });
  Then("close the preview", [] { M()->ClosePeek(); });
  Do("the card is taken away", [] {},
     [] { return M()->peek_card_for_test().empty() && M()->peek_corner_masks_for_test() == 0; }, 5000);
  Then("check the card left", [] {
    Expect("motion", "Peek: closing takes the card and its corners away", "|0",
           M()->peek_card_for_test() + "|" + Str(M()->peek_corner_masks_for_test()));
  });
  // Reduce Motion: only the dim fades; the card never scales.
  Then("open a preview with Reduce Motion", [st, b] {
    ui::motion::ForceReducedForTest(1);
    M()->OpenPeek(b + "/page1.html");
    st->scale_open = M()->peek_scale_for_test();
    st->animating_open = M()->peek_animating_for_test();
  });
  Then("check Reduce Motion in Peek", [st] {
    Expect("motion", "Reduce Motion: the card opens at full size and only the dim fades", "1.00|yes", [&] {
      char buf[16];
      snprintf(buf, sizeof buf, "%.2f", st->scale_open);
      return std::string(buf) + "|" + YesNo(st->animating_open);
    }());
    Expect("motion", "Reduce Motion: the corners are still rounded", "4", Str(M()->peek_corner_masks_for_test()));
  });
  Sleep(600);
  Then("expand it into a tab", [] { M()->ExpandPeek(); });
  Then("check the expand", [] {
    Expect("motion", "expanding takes the card and its corners away at once (the tab takes over)", "|0",
           M()->peek_card_for_test() + "|" + Str(M()->peek_corner_masks_for_test()));
    ui::motion::ForceReducedForTest(-1);
  });
  Sleep(600);

  // ---- split: the divider's grip fades -----------------------------------------------------
  Then("make a split of two tabs", [st, a, b] {
    const std::string first = M()->selected_id().value_or("");
    const std::string second = M()->NewTab(b + "/page2.html", false);
    M()->MakeSplitOf(first, second);
  });
  Do("the split shows", [] {}, [] { return M()->split_shown() && M()->split_view()->divider_page(0) != nullptr; }, 30000);
  EvalStep("divider: ready, transitions", divider, "divider-tx",
           "new Promise(function(done){var n=0;(function go(){if((!window.Birch||!Birch.available)&&n++<50){setTimeout(go,100);return}done(" +
               TransitionProbe({"#grip"}) + ")})()})");
  EvalStep("divider: helper probe", divider, "divider-helper", kHelperProbe);
  Then("check the divider", [] {
    Expect("motion", "split divider: the grip fades with fade-glide and move-glide (motion-glide)",
           "#grip=160,160,160,180|glide", L("divider-tx"));
    Expect("motion", "split divider page: the shared helper numbers", HelperNormal(), L("divider-helper"));
    Expect("motion", "split panes are placed natively and snap (documented: no animation)", "yes",
           YesNo(M()->split_shown()));
  });
  Then("a screenshot moment (split)", [] { platform::Log("motion: shot split"); });
  Sleep(1500);
  Then("separate the split", [] { M()->HandleStroke("ctrl+shift+-"); });
  Do("the split is gone", [] {}, [] { return !M()->split_shown(); }, 8000);
}

}  // namespace birch::tests
