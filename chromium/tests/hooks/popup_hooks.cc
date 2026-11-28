// BIRCH_TEST=popup: sign-in pop-ups (prompt 8, Task A). Hosts are
// *.birch.test (the app maps them to the fixture server).
//
//  * a click on the opener page runs window.open(url, 'x',
//    'width=500,height=600') to a second origin: a real pop-up browser in its
//    own small window (no tab added), with its opener (window.opener, the
//    name), in the opener's storage context (it sees a cookie the opener's
//    tab set), the same navigation policy (tracking parameters removed), the
//    same web identity (user agent), the page's real address in the strip;
//  * that page posts a message to window.opener and the opener receives it
//    (with the right origin), then calls window.close(): the window goes;
//  * window.open without features from a click is still a tab, not a pop-up;
//  * window.open without a user gesture is still blocked;
//  * a private window's pop-up is private (no cookie of the normal context);
//  * quitting with a pop-up open ends cleanly.
#include <memory>

#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"
#include "ui/popup/popup_window.h"

namespace birch::tests {

namespace {

ui::MainWindow* M() { return Main(); }

size_t Popups() { return app::Shell::Get().popup_windows().size(); }
engine::Page* PopupPage() {
  auto all = app::Shell::Get().popup_windows();
  return all.empty() || all.back()->destroyed() ? nullptr : all.back()->page();
}
size_t Tabs(ui::MainWindow* w) { return w->sidebar_titles().size(); }
std::string Committed(engine::Page* p) { return p ? p->committed_url() : std::string("none"); }

}  // namespace

BIRCH_TEST_SCENARIO(popup) {
  const std::string rp = Site("rp"), idp = Site("idp");
  auto st = std::make_shared<std::pair<size_t, int>>(0, 0);  // tabs, a counter
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };

  // The identity site sets a cookie in the normal context first.
  LoadStep("identity page (sets a cookie)", M, idp + "/popup-idp.html?stay=1",
           [](const std::string& u) { return EndsWith(u, "stay=1"); });
  EvalStep("set the normal cookie", M, "cookie",
           "(function(){document.cookie='birchpopupn=1; path=/';return document.cookie})()");
  LoadStep("the opener page", M, rp + "/popup-opener.html",
           [](const std::string& u) { return EndsWith(u, "/popup-opener.html"); });
  EvalStep("the opener's own user agent", M, "ua", "navigator.userAgent");

  // ---- a click opens a real pop-up that posts back and closes itself ------------------
  Then("note tabs and counters", [st] {
    st->first = Tabs(M());
    st->second = engine::Stats().popups_opened;
  });
  EvalStep("click: window.open with features", M, "open", "openFeatured('')", /*gesture=*/true);
  Do("the pop-up window opens", [] {}, [] { return Popups() == 1 && Settled(PopupPage()); }, 30000);
  Then("check the pop-up window", [st, idp] {
    Expect("popup", "window.open returned a window", "opened", Value("open"));
    Expect("popup", "a pop-up window opened", "1", std::to_string(Popups()));
    Expect("popup", "...and no tab was added", std::to_string(st->first), std::to_string(Tabs(M())));
    Expect("popup", "...counted by the engine", std::to_string(st->second + 1),
           std::to_string(engine::Stats().popups_opened));
    Expect("popup", "...showing the identity page", idp + "/popup-idp.html", Committed(PopupPage()));
  });
  EvalStep("the opener receives the message", M, "got2",
           "new Promise(function(done){var n=0;(function go(){if(window.got||n++>100){"
           "done(window.got||'none');return}setTimeout(go,100)})()})");
  Then("check the message", [idp] {
    const std::string got = Value("got2");
    Expect("popup", "the opener received the pop-up's message", "yes",
           YesNo(got.find("\"signin\":\"ok\"") != std::string::npos));
    Expect("popup", "...from the identity origin", "yes",
           YesNo(got.find("\"origin\":\"" + idp + "\"") != std::string::npos));
    Expect("popup", "...and the pop-up shared the opener's cookies", "yes",
           YesNo(got.find("birchpopupn=1") != std::string::npos));
  });
  Do("window.close() closes the window", [] {}, [] { return Popups() == 0; }, 20000);
  Then("pop-up gone", [st] {
    Expect("popup", "the pop-up window closed itself", "0", std::to_string(Popups()));
    Expect("popup", "...and no tab appeared", std::to_string(st->first), std::to_string(Tabs(M())));
  });

  // ---- a pop-up that stays: opener, policy, identity, strip -----------------------------------
  EvalStep("click: a pop-up that stays, with a tracking parameter", M, "open2",
           "openFeatured('?stay=1&utm_source=zz')", /*gesture=*/true);
  Do("the staying pop-up opens", [] {},
     [] { return Popups() == 1 && Settled(PopupPage()) && Committed(PopupPage()).find("stay=1") != std::string::npos; },
     30000);
  EvalPageStep("pop-up: window.opener and name", PopupPage, "pinfo",
               "String(!!window.opener)+'|'+window.name+'|'+navigator.userAgent");
  EvalStep("opener: the pop-up window handle", M, "handle", "String(!!window.ref && !window.ref.closed)");
  UiEvalStep("the strip shows the real address", [] {
    auto all = app::Shell::Get().popup_windows();
    return all.empty() ? nullptr : all.back()->strip();
  }, "strip", "new Promise(function(done){var n=0;(function go(){var h=document.getElementById('host').textContent;"
              "if(!h&&n++<30){setTimeout(go,100);return}done(h+'|'+document.body.dataset.mode+'|'+"
              "document.getElementById('close').hidden+'|'+document.getElementById('expand').hidden)})()})");
  Then("check the staying pop-up", [] {
    const std::string info = Value("pinfo");
    Expect("popup", "the pop-up has its opener and name", "true|x|", info.substr(0, 7));
    Expect("popup", "the tracking parameter was removed (same navigation policy)", "no",
           YesNo(Committed(PopupPage()).find("utm_source") != std::string::npos));
    Expect("popup", "the pop-up has the same user agent as a tab", Value("ua"),
           info.size() > 7 ? info.substr(7) : std::string());
    Expect("popup", "the opener sees a live window handle", "true", Value("handle"));
    const std::string strip = Value("strip");
    Expect("popup", "the strip shows the page's host and has no buttons", "yes",
           YesNo(strip.find("idp.birch.test") == 0 && strip.find("|popup|true|true") != std::string::npos));
  });
  EvalPageStep("the pop-up closes itself on request", PopupPage, "pclose", "window.close();'asked'");
  Do("window closes", [] {}, [] { return Popups() == 0; }, 20000);

  // ---- no features: a tab; no gesture: blocked ------------------------------------------------
  Then("note before the plain open", [st] {
    st->first = Tabs(M());
    st->second = engine::Stats().popups_opened;
  });
  EvalStep("click: window.open without features", M, "plain", "openPlain('?stay=1')", /*gesture=*/true);
  Do("it becomes a tab", [] {}, [st] { return Tabs(M()) == st->first + 1; }, 20000);
  Then("check the tab", [st] {
    Expect("popup", "window.open without features opens a tab", std::to_string(st->first + 1), std::to_string(Tabs(M())));
    Expect("popup", "...not a pop-up window", "0", std::to_string(Popups()));
    Expect("popup", "...and the engine opened no pop-up", std::to_string(st->second),
           std::to_string(engine::Stats().popups_opened));
  });
  Then("back to the opener tab", [st] {
    const std::string extra = M()->selected_id().value_or("");
    M()->CloseTab(extra);
  });
  Do("the opener tab is selected", [] {},
     [] { return Settled(SelectedPage(M())) && EndsWith(Committed(SelectedPage(M())), "/popup-opener.html"); }, 15000);
  // A fresh document (a click earlier gave the old one user activation).
  LoadStep("a fresh opener page (no user activation)", M, rp + "/popup-opener.html?fresh=1",
           [](const std::string& u) { return EndsWith(u, "?fresh=1"); });
  Then("note the blocked count", [st] {
    st->first = Tabs(M());
    st->second = engine::Stats().popups_blocked;
  });
  EvalStep("window.open with features and no gesture", M, "nogesture", "openFeatured('')", /*gesture=*/false);
  Sleep(1500);
  Then("check the blocked pop-up", [st] {
    Expect("popup", "a pop-up without a user gesture is blocked", "yes",
           YesNo(engine::Stats().popups_blocked > st->second || Value("nogesture") == "null"));
    Expect("popup", "...no window", "0", std::to_string(Popups()));
    Expect("popup", "...no tab", std::to_string(st->first), std::to_string(Tabs(M())));
  });

  // ---- a private window's pop-up is private -----------------------------------------------------
  Do("open a private window", [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("a private tab on the opener page", [priv, rp] { (*priv)->NewTab(rp + "/popup-opener.html", true); },
     [P] { return Settled(SelectedPage(P())); }, 30000);
  EvalStep("private opener: click opens a pop-up", P, "popen", "openFeatured('?stay=1')", /*gesture=*/true);
  Do("the private pop-up opens", [] {},
     [] { return Popups() == 1 && Settled(PopupPage()); }, 30000);
  EvalPageStep("the private pop-up's cookies", PopupPage, "pcookies", "'['+document.cookie+']'");
  Then("check the private pop-up", [P] {
    Expect("popup", "the private pop-up is a private page", "yes", YesNo(PopupPage() && PopupPage()->is_private()));
    Expect("popup", "...it sees none of the normal context's cookies", "[]", Value("pcookies"));
    Expect("popup", "...and left no tab in the private window", "1", std::to_string(Tabs(P())));
  });
  // Leave the pop-up open: quitting must close it and every browser cleanly.
}

}  // namespace birch::tests
