// BIRCH_TEST=mediaplayer: the sidebar media player (the Mac's
// SidebarMediaPlayer). A normal tab playing audible media (a silent WAV made
// on the page) shows the player while another tab is selected; its buttons
// pause, resume, mute and seek that tab's media, and its body selects the
// tab; a private window's media shows no player; closing the tab hides it.
// video.pictureInPicture opens and closes the browser's video PiP window for the
// page's video, and does nothing (a toast) on a page with none.
#include <memory>

#include "app/shell.h"
#include "engine/engine.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {
ui::MainWindow* M() { return Main(); }
const char kPlayer[] =
    "(function(){var c=document.getElementById('media-player');"
    "return [c.hidden?'hidden':'shown',document.getElementById('media-title').textContent,"
    "document.getElementById('media-detail').textContent,"
    "document.getElementById('media-play').getAttribute('aria-label')].join('|');})()";
std::string WaitPlayer(const std::string& want) {
  return "new Promise(function(done){var n=0;(function go(){var v=" + std::string(kPlayer) +
         ";if(v.indexOf('" + want + "')>=0||++n>60)return done(v);setTimeout(go,100);})();})";
}
// Polls for Picture in Picture being on or off in the page's document.
std::string WaitPip(bool on) {
  return std::string("new Promise(function(done){var n=0;(function go(){var v=!!document.pictureInPictureElement;"
         "if(v==") + (on ? "true" : "false") +
         "||++n>60)return done(String(v));setTimeout(go,100);})();})";
}
}  // namespace

BIRCH_TEST_SCENARIO(mediaplayer) {
  auto source = std::make_shared<std::string>();
  auto A = [source]() -> engine::Page* { return Main()->PageFor(*source); };
  const std::string media = Site("media") + "/media-play.html";

  Do("open the media tab", [source, media] { *source = M()->NewTab(media, true); },
     [A] { return Settled(A()); }, 20000);
  EvalStep("play it (a click)", M, "play", "document.getElementById('a').play().then(()=>'ok',e=>'err:'+e.name)", true);
  SidebarEvalStep("the player shows the playing tab", M, "shown", WaitPlayer("shown|"));
  Do("open another tab", [] { M()->NewTab(Site("other") + "/page1.html", true); },
     [] { return Settled(SelectedPage(Main())); }, 20000);
  Then("the player appears for the tab playing sound", [] {
    Expect("mediaplayer", "the page played", "ok", Value("play"));
    Expect("mediaplayer", "shown with the tab's title, site and Pause",
           "shown|Media player fixture|media.birch.test|Pause", Value("shown"));
  });

  SidebarClickStep("pause from the sidebar", M, "pause", "#media-play");
  Sleep(800);  // the tab is in the background: its timers are throttled, so read once
  EvalPageStep("the tab's media is paused", A, "paused", "String(document.getElementById('a').paused)");
  SidebarEvalStep("the player says Paused", M, "paused-ui", WaitPlayer("Paused"));
  SidebarClickStep("play from the sidebar", M, "resume", "#media-play");
  Sleep(800);
  EvalPageStep("the tab's media plays again", A, "resumed", "String(!document.getElementById('a').paused)");
  Then("play and pause drive the tab", [] {
    Expect("mediaplayer", "the sidebar paused the tab's media", "true", Value("paused"));
    Expect("mediaplayer", "the player then shows Paused and Play", "yes",
           YesNo(Value("paused-ui").find("Paused") != std::string::npos && EndsWith(Value("paused-ui"), "|Play")));
    Expect("mediaplayer", "the sidebar resumed it", "true", Value("resumed"));
  });

  SidebarClickStep("mute from the sidebar", M, "mute", "#media-mute");
  SidebarEvalStep("the player says Muted", M, "muted-ui", WaitPlayer("Muted"));
  Then("mute mutes the tab", [A] {
    Expect("mediaplayer", "the tab is muted", "yes", YesNo(A() && A()->media().muted));
    Expect("mediaplayer", "the player says Muted", "yes", YesNo(Value("muted-ui").find("|Muted") != std::string::npos));
  });
  SidebarClickStep("unmute", M, "unmute", "#media-mute");

  EvalPageStep("where the media is", A, "before", "String(Math.round(document.getElementById('a').currentTime))");
  SidebarClickStep("forward 15 seconds", M, "seek", "#media-forward");
  Sleep(600);
  EvalPageStep("where it is after the seek", A, "after", "String(Math.round(document.getElementById('a').currentTime))");
  Then("seek moves the tab's media", [] {
    const int before = std::atoi(Value("before").c_str()), after = std::atoi(Value("after").c_str());
    Expect("mediaplayer", "forward 15 s moved it at least 12 s", "yes", YesNo(after - before >= 12));
  });

  SidebarClickStep("click the player", M, "select", "#media-source");
  Do("the media tab is selected", [] {}, [source] {
    auto sel = Main()->HasSelectedTab() ? Main()->selected_id() : std::nullopt;
    return sel && *sel == *source;
  }, 5000);

  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  Do("open a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("the private window plays media", [P, media] { P()->NewTab(media, true); },
     [P] { return Settled(SelectedPage(P())); }, 20000);
  EvalStep("play in private", P, "private-play", "document.getElementById('a').play().then(()=>'ok',e=>'err:'+e.name)", true);
  Sleep(1500);
  SidebarEvalStep("the private window's player", P, "private-player", kPlayer);
  Then("a private window shows no player", [P] {
    Expect("mediaplayer", "private media played", "ok", Value("private-play"));
    Expect("mediaplayer", "no player in the private window", "yes", YesNo(StartsWith(Value("private-player"), "hidden")));
    P()->Close();
  });

  Then("close the media tab", [source] { Main()->CloseTab(*source); });
  SidebarEvalStep("the player after closing", M, "closed", WaitPlayer("hidden"));
  Then("closing the source hides the player", [] {
    Expect("mediaplayer", "the player is hidden", "yes", YesNo(StartsWith(Value("closed"), "hidden")));
  });

  // Picture in Picture: a page with no video, then the video fixture, then a private window.
  Do("open a page without video", [] { M()->NewTab(Site("other") + "/page1.html", true); },
     [] { return Settled(SelectedPage(Main())); }, 20000);
  Then("Picture in Picture on a page without video", [] { M()->RunCommand("video.pictureInPicture"); });
  Sleep(800);
  EvalStep("no PiP without a video", M, "pip-none", WaitPip(false), false);
  Then("nothing opens without a video", [] {
    Expect("mediaplayer", "no Picture in Picture window", "false", Value("pip-none"));
    Expect("mediaplayer", "the toast says why", "No accessible video on this page. For embedded players, use their own Picture in Picture control.", M()->last_toast());
  });
  Do("open the video tab", [] { M()->NewTab(Site("media") + "/video-play.html", true); },
     [] { return Settled(SelectedPage(Main())); }, 20000);
  EvalStep("play the video", M, "pip-play", "document.getElementById('v').play().then(()=>'ok',e=>'err:'+e.name)", false);
  EvalStep("the video has a size", M, "pip-size", "new Promise(r=>{var n=0;(function g(){var v=document.getElementById('v');if(v.videoWidth>0||++n>50)return r(v.videoWidth+'x'+v.videoHeight);setTimeout(g,100);})();})", false);
  Then("Picture in Picture opens", [] { M()->RunCommand("video.pictureInPicture"); });
  EvalStep("PiP on", M, "pip-on", WaitPip(true), false);
  Then("the command opens the window", [] {
    Expect("mediaplayer", "the video played", "ok", Value("pip-play"));
    Expect("mediaplayer", "the video has a size", "320x180", Value("pip-size"));
    Expect("mediaplayer", "Picture in Picture is on", "true", Value("pip-on"));
  });
  Then("Picture in Picture closes", [] { M()->RunCommand("video.pictureInPicture"); });
  EvalStep("PiP off", M, "pip-off", WaitPip(false), false);
  Then("the second invocation closes it", [] {
    Expect("mediaplayer", "Picture in Picture is off", "false", Value("pip-off"));
  });
}

}  // namespace birch::tests
