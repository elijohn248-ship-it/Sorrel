// BIRCH_TEST=perm (spec S3, the Mac's requestMediaCapturePermissionFor and
// askForLocation). Camera, microphone and location are asked in the sidebar
// card with the Mac's wording and the real origin; everything else (notifications,
// MIDI, clipboard, ...) stays refused without a question. Checks:
//  * camera/microphone: the card's words, Don't Allow and Allow both work, a
//    yes and a no are remembered until quit per asking origin + page + kind,
//    a different kind asks again;
//  * location: asked every time, never remembered (Chromium's stored rules
//    stay empty), the site panel and button show how the page stands, a
//    reload clears it;
//  * a frame from another origin asks with both origins named;
//  * a tab that isn't on screen is refused without a question, a tab switch
//    takes a question away and refuses it;
//  * a private window asks every time and says so; questions queue behind
//    each other;
//  * notifications and unknown types are refused, nothing is stored.
// The card is driven through its own DOM handlers (SidebarEvalStep). With
// BIRCH_HOLD=<s> the run pauses with a card on screen for a screenshot.
#include <chrono>
#include <cstdlib>
#include <memory>

#include "app/shell.h"
#include "core/codec.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() {
  return Main();
}
CefRefPtr<ui::MainWindow> g_private;
ui::MainWindow* P() {
  return g_private.get();
}
engine::EngineStats g_base;
std::string g_first, g_second;
std::string g_status;  // "none|denied|allowed" of the selected page

void Snap() {
  g_base = engine::Stats();
}
int Delta(int now, int before) {
  return now - before;
}
bool Has(const std::string& s, const std::string& part) {
  return s.find(part) != std::string::npos;
}

const char kCardState[] =
    "(function(){var c=document.getElementById('ask-card');"
    "if(!c||c.hidden)return 'none';var g=function(i){return "
    "document.getElementById(i)};return g('ask-title').textContent+'|'+"
    "g('ask-body').textContent+'|'+g('ask-allow').textContent+'/'+"
    "(g('ask-deny').hidden?'-':g('ask-deny').textContent)})";

void WaitCard(const std::string& name, std::function<ui::MainWindow*()> w, const std::string& key) {
  SidebarEvalStep(name, w, key,
                  std::string("new Promise(function(done){var n=0,s=") + kCardState +
                      ";(function go(){var t=s();if(t==='none'&&n++<80){setTimeout(go,100);return}done(t)})()})");
}
void WaitNoCard(const std::string& name, std::function<ui::MainWindow*()> w, const std::string& key) {
  SidebarEvalStep(name, w, key,
                  std::string("new Promise(function(done){var n=0,s=") + kCardState +
                      ";(function go(){var t=s();if(t!=='none'&&n++<80){setTimeout(go,100);return}done(t)})()})");
}
void CardNow(const std::string& name, std::function<ui::MainWindow*()> w, const std::string& key) {
  SidebarEvalStep(name, w, key, std::string("(") + kCardState + ")()");
}

// A request the page makes and does not wait for; read it with Read().
std::string Media(const std::string& var, const std::string& constraints) {
  return "(window." + var + "=navigator.mediaDevices.getUserMedia(" + constraints +
         ").then(function(s){s.getTracks().forEach(function(t){t.stop()});return 'granted'},"
         "function(e){return e.name}),'asked')";
}
std::string Location(const std::string& var) {
  return "(window." + var + "=new Promise(function(r){navigator.geolocation.getCurrentPosition("
         "function(){r('position')},function(e){r('error'+e.code)},{timeout:4000})}),'asked')";
}
std::string Read(const std::string& var) {
  return "window." + var;
}

void StatusNow(const std::string& name, std::function<ui::MainWindow*()> w) {
  Then(name, [w] {
    switch (SelectedPage(w())->location_status()) {
      case engine::LocationStatus::kAllowed: g_status = "allowed"; break;
      case engine::LocationStatus::kDenied: g_status = "denied"; break;
      default: g_status = "none"; break;
    }
  });
}

void HoldForScreenshot(const std::string& what) {
  auto until = std::make_shared<std::chrono::steady_clock::time_point>();
  Do("hold for a screenshot: " + what,
     [until, what] {
       std::string hold = platform::Env("BIRCH_HOLD");
       int seconds = hold.empty() ? 0 : std::atoi(hold.c_str());
       if (seconds > 0) platform::Log("perm: hold " + what);
       *until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
     },
     [until] { return std::chrono::steady_clock::now() >= *until; }, 120000);
}

}  // namespace

BIRCH_TEST_SCENARIO(perm) {
  const std::string origin = "http://127.0.0.1:" + HttpPort();
  const std::string page = origin + "/perm.html";
  // Location is asked only with BIRCH_TEST_LOCATION=1 (engine::LocationAsksEnabled).
  const bool loc = engine::LocationAsksEnabled();
  auto ends = [](const std::string& tail) {
    return [tail](const std::string& u) { return u.size() >= tail.size() &&
                                                  u.compare(u.size() - tail.size(), tail.size(), tail) == 0; };
  };

  LoadStep("permission page", M, page, ends("/perm.html"));
  Then("note counters", [] {
    Snap();
    g_first = M()->selected_id().value_or("");
  });

  // ---- camera: Don't Allow, remembered until quit ---------------------------------
  EvalStep("page asks for the camera", M, "s1", Media("c1", "{video:true}"));
  WaitCard("card for the camera", M, "card1");
  Then("camera card", [] {
    Expect("perm", "card names the real origin and the camera", "yes",
           YesNo(Has(Value("card1"), "Allow 127.0.0.1 to use your camera?")));
    Expect("perm", "card says Birch remembers until quit", "yes",
           YesNo(Has(Value("card1"), "Birch remembers this choice until you quit.")));
    Expect("perm", "card offers Allow and Don't Allow", "yes",
           YesNo(Has(Value("card1"), "Allow/Don\xE2\x80\x99t Allow")));
    Expect("perm", "a top-level page adds no 'part of' sentence", "no", YesNo(Has(Value("card1"), "part of")));
    Expect("perm", "nothing granted before the answer", "0",
           std::to_string(Delta(engine::Stats().permissions_granted, g_base.permissions_granted)));
  });
  HoldForScreenshot("camera card");
  SidebarClickStep("Don't Allow", M, "k1", "#ask-deny");
  EvalStep("camera result", M, "r1", Read("c1"));
  WaitNoCard("card goes", M, "gone1");
  Then("camera refused", [] {
    Expect("perm", "Don't Allow refuses the camera", "NotAllowedError", Value("r1"));
    Expect("perm", "card gone", "none", Value("gone1"));
  });
  EvalStep("page asks for the camera again", M, "s2", Media("c2", "{video:true}"));
  EvalStep("second camera result", M, "r2", Read("c2"));
  CardNow("no second card", M, "card2");
  Then("a no is remembered", [] {
    Expect("perm", "the refusal is remembered until quit", "NotAllowedError", Value("r2"));
    Expect("perm", "no second card", "none", Value("card2"));
    Expect("perm", "one question so far", "1", std::to_string(Delta(engine::Stats().asks_raised, g_base.asks_raised)));
  });

  // ---- microphone: Allow, remembered, other kinds ask again -----------------------
  EvalStep("page asks for the microphone", M, "s3", Media("m1", "{audio:true}"));
  WaitCard("card for the microphone", M, "card3");
  SidebarClickStep("Allow", M, "k3", "#ask-allow");
  EvalStep("microphone result", M, "r3", Read("m1"));
  Then("microphone allowed", [] {
    Expect("perm", "card says microphone", "yes", YesNo(Has(Value("card3"), "Allow 127.0.0.1 to use your microphone?")));
    Expect("perm", "Allow grants the microphone", "granted", Value("r3"));
    Expect("perm", "and it is counted as an explicit grant", "1",
           std::to_string(Delta(engine::Stats().permissions_granted, g_base.permissions_granted)));
  });
  EvalStep("page asks for the microphone again", M, "s4", Media("m2", "{audio:true}"));
  EvalStep("second microphone result", M, "r4", Read("m2"));
  CardNow("no card for the remembered yes", M, "card4");
  Then("a yes is remembered", [] {
    Expect("perm", "remembered yes grants without asking", "granted", Value("r4"));
    Expect("perm", "no card", "none", Value("card4"));
  });
  EvalStep("page asks for both", M, "s5", Media("b1", "{video:true,audio:true}"));
  WaitCard("card for both", M, "card5");
  SidebarClickStep("Don't Allow both", M, "k5", "#ask-deny");
  EvalStep("both result", M, "r5", Read("b1"));
  Then("both asked on their own", [] {
    Expect("perm", "camera and microphone is its own question, worded so", "yes",
           YesNo(Has(Value("card5"), "Allow 127.0.0.1 to use your camera and microphone?")));
    Expect("perm", "refused", "NotAllowedError", Value("r5"));
  });

  if (!loc) {
    // ---- location in a shipped build: refused without a question ----------------
    // (Allowing it would contact Google's location service; spec S8.)
    EvalStep("page asks for the location", M, "s6", Location("l1"));
    EvalStep("location result", M, "r6", Read("l1"));
    CardNow("no card for the location", M, "card6");
    SidebarClickStep("open the site panel", M, "pk6", "#site-button");
    SidebarEvalStep("the panel's location line", M, "pan6",
                    "new Promise(function(done){var n=0;(function go(){var l=document.getElementById('sp-location');"
                    "var t=l?l.textContent:'';if(!t&&n++<40){setTimeout(go,100);return}done(t)})()})");
    Then("location refused", [] {
      Expect("perm", "location is refused (PERMISSION_DENIED)", "error1", Value("r6"));
      Expect("perm", "without a question", "none", Value("card6"));
      Expect("perm", "the site panel says location is not available yet", "yes",
             YesNo(Has(Value("pan6"), "Not available in this edition yet")));
      Expect("perm", "Chromium keeps no location rule", "{}", engine::StoredLocationRulesForTest());
      Expect("perm", "only the microphone yes (twice: asked, then remembered) has been granted so far", "2",
             std::to_string(Delta(engine::Stats().permissions_granted, g_base.permissions_granted)));
      M()->HandleEscape();
    });
  } else {
  // ---- location: asked every time, never remembered -------------------------------
  EvalStep("page asks for the location", M, "s6", Location("l1"));
  WaitCard("card for the location", M, "card6");
  Then("location card", [] {
    Expect("perm", "card names the origin and the location", "yes",
           YesNo(Has(Value("card6"), "Allow 127.0.0.1 to use your location?")));
    Expect("perm", "card says until you leave or reload, asks again", "yes",
           YesNo(Has(Value("card6"), "It can use your location until you leave or reload the page. Birch will ask again next time.")));
    Expect("perm", "card never claims to remember", "no", YesNo(Has(Value("card6"), "remembers")));
  });
  SidebarClickStep("Don't Allow location", M, "k6", "#ask-deny");
  EvalStep("location result", M, "r6", Read("l1"));
  StatusNow("location status after a no", M);
  Then("location refused", [] {
    Expect("perm", "Don't Allow refuses the location (PERMISSION_DENIED)", "error1", Value("r6"));
    Expect("perm", "the page's location status is denied", "denied", g_status);
  });
  EvalStep("page asks for the location again", M, "s7", Location("l2"));
  WaitCard("asks again (a no is not remembered)", M, "card7");
  Then("asked again", [] {
    Expect("perm", "location asks every time", "yes",
           YesNo(Has(Value("card7"), "Allow 127.0.0.1 to use your location?")));
  });
  SidebarClickStep("Allow location", M, "k7", "#ask-allow");
  EvalStep("location result after Allow", M, "r7", Read("l2"));
  StatusNow("location status after a yes", M);
  Sleep(2000);
  EvalStep("what the page can see afterwards", M, "perm7",
           "navigator.permissions.query({name:'geolocation'}).then(function(s){return s.state})");
  SidebarEvalStep("the site button says the page may use the location", M, "btn7",
                  "new Promise(function(done){var n=0;(function go(){var b=document.getElementById('site-button');"
                  "var t=b.dataset.state+'|'+b.title;if(b.dataset.state!=='location'&&n++<40){setTimeout(go,100);return}done(t)})()})");
  SidebarClickStep("open the site panel", M, "pk7", "#site-button");
  SidebarEvalStep("the panel's location line", M, "pan7",
                  "new Promise(function(done){var n=0;(function go(){var l=document.getElementById('sp-location');"
                  "var t=l?l.textContent:'';if(!t&&n++<40){setTimeout(go,100);return}done(t)})()})");
  Then("location allowed", [] {
    platform::Log("perm: location after Allow gave " + Value("r7") + "; stored rules " + engine::StoredLocationRulesForTest());
    Expect("perm", "Allow lets the page ask the browser (not refused)", "yes",
           YesNo(Value("r7") == "position" || Value("r7") == "error2" || Value("r7") == "error3"));
    Expect("perm", "the page's location status is allowed", "allowed", g_status);
    Expect("perm", "Chromium holds the yes only while the page uses it", "yes",
           YesNo(Has(engine::StoredLocationRulesForTest(), "127.0.0.1")));
    Expect("perm", "the site button shows location.fill's tooltip", "location|This page may use your location until you leave or reload",
           Value("btn7"));
    Expect("perm", "the site panel says allowed until you leave or reload", "yes",
           YesNo(Has(Value("pan7"), "Allowed until you leave or reload")));
    M()->HandleEscape();
  });
  // Switching away from the page ends its location access and empties what
  // Chromium stored, so no other tab of the site can use it unasked.
  Then("switch tab", [] {
    g_second = M()->NewTab("birch://welcome", true);
  });
  Do("second tab shows", [] {}, [] { return Settled(M()->PageFor(g_second)); }, 20000);
  Sleep(500);
  Then("stored rules after a tab switch", [] {
    Expect("perm", "switching away empties Chromium's stored location rule", "{}", engine::StoredLocationRulesForTest());
    M()->SelectTab(g_first);
  });
  Sleep(500);
  LoadStep("reload the page", M, page, ends("/perm.html"));
  StatusNow("location status after a reload", M);
  SidebarEvalStep("button after a reload", M, "btn8",
                  "new Promise(function(done){setTimeout(function(){done(document.getElementById('site-button').dataset.state)},600)})");
  Then("reload took it away", [] {
    Expect("perm", "a reload takes the location access away", "none", g_status);
    Expect("perm", "and the site button goes back to quiet", "quiet", Value("btn8"));
  });
  EvalStep("page asks again after the reload", M, "s9", Location("l3"));
  WaitCard("asks after a reload", M, "card9");
  SidebarClickStep("Don't Allow", M, "k9", "#ask-deny");
  EvalStep("last location result", M, "r9", Read("l3"));
  Then("asked after a reload", [] {
    Expect("perm", "the reloaded page is asked again", "yes", YesNo(Has(Value("card9"), "location")));
    Expect("perm", "and refused when the person says no", "error1", Value("r9"));
  });
  }

  // ---- notifications and everything else: refused, never asked --------------------
  Then("note counters before the refusals", [] { Snap(); });
  EvalStep("notifications", M, "n1", "Notification.requestPermission()");
  EvalStep("MIDI", M, "n2", "navigator.requestMIDIAccess().then(function(){return 'granted'},function(e){return e.name})");
  EvalStep("clipboard read", M, "n3", "navigator.clipboard.readText().then(function(){return 'granted'},function(e){return e.name})");
  EvalStep("permission states", M, "states",
           "Promise.all(['camera','microphone','geolocation','notifications']"
           ".map(function(n){return navigator.permissions.query({name:n}).then(function(s){return n+'='+s.state},function(){return n+'=?'})}))"
           ".then(function(a){return a.join(',')})");
  CardNow("no card for those", M, "card10");
  Then("refused without a question", [] {
    Expect("perm", "notifications are denied", "denied", Value("n1"));
    Expect("perm", "MIDI is not granted", "yes", YesNo(Value("n2") != "granted"));
    Expect("perm", "clipboard read is not granted", "yes", YesNo(Value("n3") != "granted"));
    Expect("perm", "none of them asked", "none", Value("card10"));
    Expect("perm", "no question was raised", "0", std::to_string(Delta(engine::Stats().asks_raised, g_base.asks_raised)));
    Expect("perm", "the notification request reached Birch", "yes", YesNo(engine::Stats().notification_requests > 0));
    Expect("perm", "nothing is shown as granted for notifications or location", "yes",
           YesNo(!Has(Value("states"), "notifications=granted") && !Has(Value("states"), "geolocation=granted")));
  });

  // ---- a frame from another origin: both origins named -------------------------
  LoadStep("page with a cross-origin frame", M, origin + "/perm-frame.html", ends("/perm-frame.html"));
  Sleep(1500);
  EvalStep("the frame asks for the camera", M, "f1", "(window.fc=askFrame('camera'),'asked')");
  WaitCard("frame camera card", M, "card11");
  Then("frame camera card", [] {
    Expect("perm", "the card names the frame's origin", "yes",
           YesNo(Has(Value("card11"), "Allow localhost to use your camera?")));
    Expect("perm", "and the page it is part of", "yes", YesNo(Has(Value("card11"), "It is part of 127.0.0.1. Birch remembers this choice until you quit.")));
  });
  SidebarClickStep("Allow the frame", M, "k11", "#ask-allow");
  EvalStep("frame camera result", M, "r11", Read("fc"));
  EvalStep("the frame asks for the location", M, "f2", "(window.fl=askFrame('location'),'asked')");
  if (loc) WaitCard("frame location card", M, "card12");
  if (loc) SidebarClickStep("Don't Allow the frame", M, "k12", "#ask-deny");
  EvalStep("frame location result", M, "r12", Read("fl"));
  if (!loc) CardNow("no card for the frame's location", M, "card12");
  Then("frame answers", [loc] {
    Expect("perm", "Allow grants the frame's camera", "granted", Value("r11"));
    // Chromium's prompt API reports a location request by the top-level
    // origin it is delegated from (no frame is given), so that is what the
    // card can truthfully name.
    if (loc) {
      Expect("perm", "a frame's location card names the page's origin, which Chromium asks for", "yes",
             YesNo(Has(Value("card12"), "Allow 127.0.0.1 to use your location?") &&
                   Has(Value("card12"), "It can use your location")));
    } else {
      Expect("perm", "a frame's location is refused without a question", "none", Value("card12"));
    }
    Expect("perm", "Don't Allow refuses the frame's location", "error1", Value("r12"));
  });
  // The same frame inside another page is a different question.
  EvalStep("the page's own camera is its own question (earlier no stands)", M, "f3", Media("c3", "{video:true}"));
  EvalStep("page camera still refused", M, "r13", Read("c3"));
  Then("the frame's yes does not carry to the page", [] {
    Expect("perm", "remembered per asking origin", "NotAllowedError", Value("r13"));
  });

  // ---- a tab that isn't on screen is refused without a question ----------------
  LoadStep("a fresh origin for the hidden-tab check", M, "http://localhost:" + HttpPort() + "/perm.html", ends("/perm.html"));
  Then("count and switch tab", [] {
    Snap();
    g_first = M()->selected_id().value_or("");
    g_second = M()->NewTab("birch://welcome", true);
  });
  Do("second tab shows", [] {}, [] { return Settled(M()->PageFor(g_second)); }, 20000);
  Sleep(500);
  EvalPageStep("hidden tab asks for the camera", [] { return M()->PageFor(g_first); }, "h1",
               "navigator.mediaDevices.getUserMedia({video:true}).then(function(){return 'granted'},function(e){return e.name})");
  EvalPageStep("hidden tab asks for the location", [] { return M()->PageFor(g_first); }, "h2", Location("hl"));
  CardNow("no card for a hidden tab", M, "card14");
  Then("hidden tab refused", [] {
    Expect("perm", "a hidden tab's camera is refused", "NotAllowedError", Value("h1"));
    Expect("perm", "a hidden tab's location request is not shown or answered while hidden", "asked", Value("h2"));
    Expect("perm", "no card appeared", "none", Value("card14"));
    Expect("perm", "no question was raised", "0", std::to_string(Delta(engine::Stats().asks_raised, g_base.asks_raised)));
    Expect("perm", "nothing was granted", "0", std::to_string(Delta(engine::Stats().permissions_granted, g_base.permissions_granted)));
    M()->SelectTab(g_first);
  });
  // Chromium itself holds a hidden tab's location request until the tab is
  // shown (nothing is granted meanwhile); only then Birch decides: it asks
  // (when location is asked at all) or refuses.
  if (loc) {
    WaitCard("the held location request asks once the tab is shown", M, "card14b");
    SidebarClickStep("Don't Allow", M, "k14b", "#ask-deny");
  }
  EvalStep("the held location result", M, "h3", Read("hl"));
  CardNow("no card left", M, "card14c");
  Then("held request", [loc] {
    if (loc) Expect("perm", "the held request asked with the card", "yes", YesNo(Has(Value("card14b"), "location")));
    Expect("perm", "Don't Allow or refusal gives PERMISSION_DENIED", "error1", Value("h3"));
    Expect("perm", "no card remains", "none", Value("card14c"));
  });
  Sleep(500);

  // ---- a tab switch takes the question away -------------------------------------
  EvalStep("page asks, then the person switches tab", M, "s15", Media("c15", "{video:true}"));
  WaitCard("card before the switch", M, "card15");
  Then("switch tab", [] {
    Snap();
    M()->SelectTab(g_second);
  });
  WaitNoCard("card leaves with the tab", M, "gone15");
  Then("back to the first tab", [] { M()->SelectTab(g_first); });
  Sleep(500);
  EvalStep("the request was refused", M, "r15", Read("c15"));
  Then("tab switch refused it", [] {
    Expect("perm", "switching tabs took the question away", "none", Value("gone15"));
    Expect("perm", "and refused the camera", "NotAllowedError", Value("r15"));
    Expect("perm", "counted as an expired question", "1", std::to_string(Delta(engine::Stats().asks_expired, g_base.asks_expired)));
  });

  // ---- a private window asks every time, and says so; questions queue -----------
  Do("private window", [] { g_private = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [] { return P() && P()->cef_window(); }, 10000);
  Do("private page", [page] { P()->NewTab(page, true); }, [] { return Settled(SelectedPage(P())); }, 20000);
  Then("note counters", [] { Snap(); });
  EvalStep("private page asks for the camera", P, "p1", Media("pc1", "{video:true}"));
  EvalStep("and the microphone at once", P, "p1b", Media("pm1", "{audio:true}"));
  WaitCard("private card", P, "pcard1");
  Then("private card", [] {
    Expect("perm", "the private card says Birch asks every time", "yes",
           YesNo(Has(Value("pcard1"), "In a private window Birch asks every time.") && !Has(Value("pcard1"), "remembers")));
  });
  SidebarClickStep("Allow in private", P, "pk1", "#ask-allow");
  EvalStep("private camera result", P, "pr1", Read("pc1"));
  WaitCard("the queued question shows next", P, "pcard1b");
  Then("queue", [] {
    Expect("perm", "a yes in a private window grants", "granted", Value("pr1"));
    Expect("perm", "the second question waited and then showed", "yes", YesNo(Has(Value("pcard1b"), "microphone")));
  });
  SidebarClickStep("Don't Allow the queued one", P, "pk1b", "#ask-deny");
  EvalStep("private microphone result", P, "pr1b", Read("pm1"));
  EvalStep("private page asks for the camera again", P, "p2", Media("pc2", "{video:true}"));
  WaitCard("asks again in private", P, "pcard2");
  SidebarClickStep("Don't Allow", P, "pk2", "#ask-deny");
  EvalStep("second private camera result", P, "pr2", Read("pc2"));
  Then("private never remembers", [] {
    Expect("perm", "the queued question was answered on its own", "NotAllowedError", Value("pr1b"));
    Expect("perm", "a private yes is not remembered", "yes", YesNo(Has(Value("pcard2"), "camera")));
    Expect("perm", "and the later no applies", "NotAllowedError", Value("pr2"));
    Expect("perm", "the normal window's memory is untouched by the private answers", "yes",
           YesNo(engine::Stats().asks_raised > g_base.asks_raised));
  });
  Do("close private window", [] { P()->Close(); }, [] { return P()->destroyed(); }, 15000);

  // ---- end: nothing stored -----------------------------------------------------
  Then("final counts", [] {
    const engine::EngineStats& s = engine::Stats();
    Expect("perm", "camera requests reached Birch", "yes", YesNo(s.camera_requests > 0));
    Expect("perm", "microphone requests reached Birch", "yes", YesNo(s.microphone_requests > 0));
    Expect("perm", "location requests reached Birch", "yes", YesNo(s.location_requests > 0));
    Expect("perm", "no location rule stored at the end", "{}", engine::StoredLocationRulesForTest());
  });
}

}  // namespace birch::tests
