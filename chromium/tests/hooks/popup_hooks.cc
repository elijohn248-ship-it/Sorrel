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
//  * blocked pop-ups: the engine keeps each target per tab, the sidebar's site
//    button turns to its blocked state with the count and tooltip, the site
//    panel opens by itself and by a right-click on the address box, Esc closes
//    it, Open / Open All / Always Allow open tabs in the space (never windows),
//    the panel's switch is saved for a normal window and never for a private
//    one, and a navigation clears the list.
//  * quitting with a pop-up open ends cleanly.
#include <memory>

#include "app/shell.h"
#include "core/settings.h"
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


  // ---- blocked pop-ups: the site button, the site panel and its actions --------------------------------
  // The fixture's blocked pop-up goes to idp.birch.test; the opener's site is birch.test.
  struct PanelRun {
    std::string opener;
    size_t tabs = 0;
    int blocked = 0;
    int allowed_stat = 0;
  };
  auto pr = std::make_shared<PanelRun>();
  // JS for the sidebar: waits (6 s) for |cond|, then returns |value|.
  auto Wait = [](const std::string& cond, const std::string& value) {
    return "new Promise(function(done){var n=0;(function go(){var ok=false;try{ok=!!(" + cond +
           ")}catch(e){}if(!ok&&n++<60){setTimeout(go,100);return}done(" + value + ")})()})";
  };
  auto PopupsSaved = []() {
    return app::Shell::Get().settings().popupAllowedSites;
  };
  LoadStep("a fresh opener page for the panel", M, rp + "/popup-opener.html?panel=1",
           [](const std::string& u) { return EndsWith(u, "?panel=1"); });
  Then("note the opener tab", [pr] {
    pr->opener = M()->selected_id().value_or("");
    pr->tabs = Tabs(M());
  });
  EvalStep("a pop-up without a gesture", M, "pn1", "openFeatured('?stay=1&one=1')", /*gesture=*/false);
  Do("the engine holds the blocked pop-up", [] {},
     [] { return SelectedPage(M()) && SelectedPage(M())->blocked_popup_count() == 1; }, 10000);
  Then("check the engine's list", [] {
    engine::Page* page = SelectedPage(M());
    Expect("popup", "one blocked pop-up is held for the tab", "1", std::to_string(page->blocked_popup_count()));
    Expect("popup", "...with its real origin", "yes",
           YesNo(!page->blocked_popups().empty() &&
                 page->blocked_popups().back().url.find("://idp.birch.test:") != std::string::npos));
    Expect("popup", "...and no tab or window", "0", std::to_string(Popups()));
  });
  SidebarEvalStep("the site button shows the block", M, "btn1",
                  Wait("document.getElementById('site-button').dataset.state==='blocked'",
                       "document.getElementById('site-button').dataset.state+'|'+document.getElementById('site-button').title+"
                       "'|'+document.getElementById('site-button').hidden"));
  SidebarEvalStep("the panel opened by itself", M, "pan1",
                  Wait("!document.getElementById('site-panel').hidden && document.getElementById('sp-blocked')",
                       "String(!document.getElementById('site-panel').hidden)+'|'+document.getElementById('sp-blocked').textContent+'|'+"
                       "document.getElementById('sp-location').textContent"));
  Then("check the button and panel", [] {
    Expect("popup", "the site button is in its blocked state with the tooltip", "blocked|Pop-up blocked on rp.birch.test|false",
           Value("btn1"));
    const std::string panel = Value("pan1");
    Expect("popup", "the panel is showing", "true|", panel.substr(0, 5));
    Expect("popup", "...naming the block and offering Open and Always Allow", "yes",
           YesNo(panel.find("Pop-up blocked") != std::string::npos && panel.find("Open") != std::string::npos &&
                 panel.find("Always Allow") != std::string::npos));
    Expect("popup", "...and the location line says location is not available yet", "yes",
           YesNo(panel.find("Not available in this edition yet") != std::string::npos));
    Expect("popup", "the window knows the panel is open", "yes", YesNo(M()->site_panel_open()));
  });
  // Esc closes it.
  Then("Esc closes the panel", [] { M()->HandleEscape(); });
  SidebarEvalStep("the panel is gone", M, "pan2",
                  Wait("document.getElementById('site-panel').hidden", "String(document.getElementById('site-panel').hidden)"));
  Then("check Esc", [] {
    Expect("popup", "Esc closed the panel", "true", Value("pan2"));
    Expect("popup", "...in the window too", "no", YesNo(M()->site_panel_open()));
    Expect("popup", "...and the button keeps its blocked state", "yes",
           YesNo(SelectedPage(M())->blocked_popup_count() == 1));
  });
  // A right-click on the address box opens it again.
  SidebarEvalStep("right-click the address box", M, "ctx",
                  "(function(){var e=new MouseEvent('contextmenu',{bubbles:true,cancelable:true,button:2});"
                  "document.getElementById('address-pill').dispatchEvent(e);return String(e.defaultPrevented)})()");
  SidebarEvalStep("the right-click opened the panel", M, "pan3",
                  Wait("!document.getElementById('site-panel').hidden", "String(!document.getElementById('site-panel').hidden)"));
  Then("check the right-click", [] {
    Expect("popup", "the address box's right-click opened the panel", "true|true", Value("ctx") + "|" + Value("pan3"));
  });
  // Open: a tab in the current space.
  SidebarClickStep("Open the blocked pop-up", M, "open1", ".sp-open");
  Do("it opens as a tab", [] {}, [pr] { return Tabs(M()) == pr->tabs + 1; }, 20000);
  Then("check Open", [pr] {
    Expect("popup", "Open added one tab and no window", std::to_string(pr->tabs + 1) + "|0",
           std::to_string(Tabs(M())) + "|" + std::to_string(Popups()));
    M()->SelectTab(pr->opener);
  });
  Do("back on the opener", [] {}, [pr] { return M()->selected_id().value_or("") == pr->opener; }, 10000);
  Then("the list is empty after Open", [] {
    Expect("popup", "Open took it off the page's list", "0", std::to_string(SelectedPage(M())->blocked_popup_count()));
  });
  // Open All.
  Then("note tabs before Open All", [pr] { pr->tabs = Tabs(M()); });
  EvalStep("two more blocked pop-ups", M, "pn2", "openFeatured('?stay=1&a=1')+openFeatured('?stay=1&b=1')", /*gesture=*/false);
  Do("both are held", [] {}, [] { return SelectedPage(M()) && SelectedPage(M())->blocked_popup_count() == 2; }, 10000);
  SidebarEvalStep("the panel offers Open All", M, "all1",
                  Wait("document.getElementById('sp-open-all')", "document.getElementById('sp-blocked').textContent"));
  SidebarClickStep("Open All", M, "all2", "#sp-open-all");
  Do("both open as tabs", [] {}, [pr] { return Tabs(M()) == pr->tabs + 2; }, 20000);
  Then("check Open All", [pr] {
    Expect("popup", "the panel said 2 pop-ups blocked", "yes", YesNo(Value("all1").find("2 pop-ups blocked") != std::string::npos));
    Expect("popup", "Open All added two tabs and no window", std::to_string(pr->tabs + 2) + "|0",
           std::to_string(Tabs(M())) + "|" + std::to_string(Popups()));
    M()->SelectTab(pr->opener);
  });
  Do("back on the opener again", [] {}, [pr] { return M()->selected_id().value_or("") == pr->opener; }, 10000);
  // Always Allow: the site is saved, what was blocked opens, later ones open on their own.
  Then("note tabs before Always Allow", [pr, PopupsSaved] {
    pr->tabs = Tabs(M());
    pr->allowed_stat = engine::Stats().popups_site_allowed;
    Expect("popup", "nothing is allowed yet", "0", std::to_string(PopupsSaved().size()));
  });
  EvalStep("one more blocked pop-up", M, "pn3", "openFeatured('?stay=1&c=1')", /*gesture=*/false);
  Do("it is held", [] {}, [] { return SelectedPage(M()) && SelectedPage(M())->blocked_popup_count() == 1; }, 10000);
  SidebarEvalStep("the panel is showing", M, "pan4",
                  Wait("!document.getElementById('site-panel').hidden && document.getElementById('sp-always')", "'yes'"));
  SidebarClickStep("Always Allow", M, "al1", "#sp-always");
  Do("it opens as a tab", [] {}, [pr] { return Tabs(M()) == pr->tabs + 1; }, 20000);
  Then("check Always Allow", [pr, PopupsSaved] {
    const auto saved = PopupsSaved();
    Expect("popup", "the site was saved", "birch.test", saved.size() == 1 ? saved[0] : std::to_string(saved.size()));
    Expect("popup", "what was blocked opened as a tab", std::to_string(pr->tabs + 1), std::to_string(Tabs(M())));
    M()->SelectTab(pr->opener);
  });
  Do("back on the opener for the allowed site", [] {}, [pr] { return M()->selected_id().value_or("") == pr->opener; }, 10000);
  Then("note tabs for an allowed pop-up", [pr] { pr->tabs = Tabs(M()); });
  EvalStep("a pop-up from the allowed site", M, "pn4", "openFeatured('?stay=1&d=1')", /*gesture=*/false);
  Do("the allowed pop-up opens as a tab", [] {}, [pr] { return Tabs(M()) == pr->tabs + 1; }, 20000);
  Then("check the allowed site", [pr] {
    Expect("popup", "a gesture-less pop-up from an allowed site is a tab", std::to_string(pr->tabs + 1) + "|0",
           std::to_string(Tabs(M())) + "|" + std::to_string(Popups()));
    Expect("popup", "...counted as allowed by site", std::to_string(pr->allowed_stat + 1),
           std::to_string(engine::Stats().popups_site_allowed));
    M()->SelectTab(pr->opener);
  });
  Do("back on the opener for the switch", [] {}, [pr] { return M()->selected_id().value_or("") == pr->opener; }, 10000);
  // The switch: off removes the site, on adds it again.
  SidebarClickStep("open the panel with the site button", M, "sb1", "#site-button");
  SidebarEvalStep("the switch is on", M, "sw1",
                  Wait("!document.getElementById('site-panel').hidden && document.getElementById('sp-switch')",
                       "document.getElementById('sp-switch').getAttribute('aria-checked')"));
  SidebarClickStep("turn the switch off", M, "sw2", "#sp-switch");
  SidebarEvalStep("the switch is off", M, "sw3",
                  Wait("document.getElementById('sp-switch').getAttribute('aria-checked')==='false'", "'off'"));
  Then("check the switch off", [PopupsSaved] {
    Expect("popup", "the switch showed the site allowed", "true", Value("sw1"));
    Expect("popup", "turning it off removed the site", "0", std::to_string(PopupsSaved().size()));
  });
  SidebarClickStep("turn the switch on", M, "sw4", "#sp-switch");
  SidebarEvalStep("the switch is on again", M, "sw5",
                  Wait("document.getElementById('sp-switch').getAttribute('aria-checked')==='true'", "'on'"));
  Then("check the switch on", [PopupsSaved] {
    const auto saved = PopupsSaved();
    Expect("popup", "turning it on saved the site", "birch.test", saved.size() == 1 ? saved[0] : std::to_string(saved.size()));
  });
  Then("close the panel with Esc", [] { M()->HandleEscape(); });
  // A navigation clears the list and the button.
  Then("allow nothing for the clear check", [] {});
  SidebarClickStep("block pop-ups again (open the panel)", M, "sb2", "#site-button");
  SidebarClickStep("block pop-ups again (switch)", M, "sb3", "#sp-switch");
  // The allowed pop-up's tab holds the name "x", so the next window.open would load in it.
  EvalStep("the page closes the tab it opened", M, "cl5", "(window.ref.close(),'asked')", /*gesture=*/false);
  Do("that tab is gone", [] {}, [pr] { return Tabs(M()) == pr->tabs; }, 10000);
  EvalStep("a blocked pop-up before navigating", M, "pn5", "openFeatured('?stay=1&e=1')", /*gesture=*/false);
  Do("it is held", [] {}, [] { return SelectedPage(M()) && SelectedPage(M())->blocked_popup_count() == 1; }, 10000);
  LoadStep("navigate away", M, rp + "/popup-opener.html?cleared=1",
           [](const std::string& u) { return EndsWith(u, "?cleared=1"); });
  SidebarEvalStep("the button is quiet again", M, "btn2",
                  Wait("document.getElementById('site-button').dataset.state==='quiet'",
                       "document.getElementById('site-button').dataset.state+'|'+document.getElementById('site-panel').hidden"));
  Then("check the clear", [] {
    Expect("popup", "a navigation cleared the blocked list", "0", std::to_string(SelectedPage(M())->blocked_popup_count()));
    Expect("popup", "...the button is quiet and the panel closed", "quiet|true", Value("btn2"));
  });
  // The panel is refused for a tab it was not shown for: a forged open does nothing.
  Then("forged panel messages need an open panel", [] {
    ui::MainWindow* w = M();
    core::ui_channel::Message forged;
    forged.kind = core::ui_channel::Kind::kPopupOpenAll;
    forged.name = "popup.openall";
    const size_t before = Tabs(w);
    w->SitePanelAction(forged);
    Expect("popup", "a pop-up message with no panel showing does nothing", std::to_string(before), std::to_string(Tabs(w)));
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

  // ---- private: the switch is never saved --------------------------------------------------------------
  // The sign-in pop-up above still holds the name "x": close it so the next window.open is a new one
  // (it is opened again at the end: quitting with a pop-up open must end cleanly).
  EvalPageStep("close the private pop-up", PopupPage, "pclose2", "window.close();'asked'");
  Do("the private pop-up closes", [] {}, [] { return Popups() == 0; }, 20000);
  auto popener = std::make_shared<std::string>();
  LoadStep("a fresh private opener page", P, rp + "/popup-opener.html?priv=1",
           [](const std::string& u) { return EndsWith(u, "?priv=1"); });
  Sleep(6000);  // the click that opened the sign-in pop-up must not still count as a gesture (5 s)
  Then("note the private tabs", [st, P, popener] { st->first = Tabs(P()); *popener = P()->selected_id().value_or(""); });
  EvalStep("private: a pop-up without a gesture", P, "ppn1", "openFeatured('?stay=1&p=1')", /*gesture=*/false);
  Do("private: it is held and the panel opens", [] {}, [P] {
       return SelectedPage(P()) && SelectedPage(P())->blocked_popup_count() == 1 && P()->site_panel_open(); }, 10000);
  SidebarClickStep("private: Always Allow", P, "pal", "#sp-always");
  Do("private: the pop-up opens as a tab in the private window", [] {}, [st, P] { return Tabs(P()) == st->first + 1; }, 20000);
  Then("check private allow", [st, P, PopupsSaved, rp, popener] {
    Expect("popup", "the private window opened a tab, not a window", std::to_string(st->first + 1),
           std::to_string(Tabs(P())));
    Expect("popup", "the allowance was never saved", "0", std::to_string(PopupsSaved().size()));
    Expect("popup", "...and the normal window still blocks the site", "no", YesNo(M()->PopupsAllowedForTest(rp)));
    Expect("popup", "...while the private window allows it", "yes", YesNo(P()->PopupsAllowedForTest(rp)));
    P()->SelectTab(*popener);
  });
  Do("back on the private opener", [] {}, [P, popener] { return P()->selected_id().value_or("") == *popener; }, 10000);
  EvalStep("private: a click opens a sign-in pop-up again", P, "ppn2", "openFeatured('?stay=1')", /*gesture=*/true);
  Do("the private pop-up is open for the quit", [] {}, [] { return Popups() == 1 && Settled(PopupPage()); }, 30000);
  // Leave the pop-up open: quitting must close it and every browser cleanly.
}

}  // namespace birch::tests
