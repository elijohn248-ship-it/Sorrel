// BIRCH_TEST=identity: what the browser tells a site about itself
// (docs/chromium-identity-proposal.md ▸ The test that proves it; owner
// decision 2026-11-28). tests/fixtures/pages/identity.html records, in the
// page, navigator.userAgent, navigator.userAgentData and every
// getHighEntropyValues() answer, then makes two fetches (same origin, and a
// third-party origin on localhost) whose request headers the fixture server
// echoes back. The same page is checked in a normal window, a private window
// and a separate-login space on a secure origin (127.0.0.1), and once over
// plain HTTP (no hints at all). The first navigation's own request headers
// are checked from the server's log by tests/harness/run_tests.py ▸
// test_identity. No BIRCH_PERSIST (space contexts are in memory).
#include <memory>

#include "app/shell.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/privacy/identity.h"
#include "include/cef_version.h"
#include "tests/hooks/hooks.h"
#include "ui/main_window.h"

namespace birch::tests {

namespace {

namespace id = ::birch::engine::privacy;

ui::MainWindow* M() { return Main(); }

std::string Q(const std::string& s) { return "\"" + s + "\""; }

std::string Brands() {
  return std::string(id::kGreaseBrand) + "/" + id::kGreaseMajor + ",Chromium/" +
         std::to_string(id::kChromeMajor);
}

std::string FullList() {
  return std::string(id::kGreaseBrand) + "/" + id::kGreaseFullVersion + ",Chromium/" +
         id::kChromeFullVersion;
}

// The JS value of the page's recorded field, after everything finished.
std::string Field(const std::string& js) {
  return "window.__identityDone.then(function(){var r=window.__identity;return " + js + "})";
}

// "<header>=<value or (absent)>" for each of |names|, from the echoed JSON
// of fetch |which| ("same" or "third").
std::string Headers(const std::string& which, const std::vector<std::string>& names) {
  std::string list;
  for (const auto& n : names) list += (list.empty() ? "" : ",") + Q(n);
  return Field("(function(){var h=JSON.parse(r." + which + "||'{}');return [" + list +
               "].map(function(k){return k+'='+(h[k]===undefined?'(absent)':h[k])})"
               ".join(' | ')})()");
}

const std::vector<std::string> kLowHeaders = {"sec-ch-ua", "sec-ch-ua-mobile",
                                               "sec-ch-ua-platform"};
const std::vector<std::string> kHighHeaders = {
    "sec-ch-ua-platform-version", "sec-ch-ua-arch", "sec-ch-ua-bitness", "sec-ch-ua-model",
    "sec-ch-ua-full-version", "sec-ch-ua-full-version-list", "sec-ch-ua-wow64",
    "sec-ch-ua-form-factors"};

std::string Join(const std::vector<std::pair<std::string, std::string>>& kv) {
  std::string out;
  for (const auto& p : kv) out += (out.empty() ? "" : " | ") + p.first + "=" + p.second;
  return out;
}

std::string ExpectedLow() {
  return Join({{"sec-ch-ua", Q(id::kGreaseBrand) + ";v=" + Q(id::kGreaseMajor) + ", " +
                                 Q("Chromium") + ";v=" + Q(std::to_string(id::kChromeMajor))},
               {"sec-ch-ua-mobile", "?0"},
               {"sec-ch-ua-platform", Q(id::PlatformName())}});
}

std::string ExpectedHigh() {
  return Join({{"sec-ch-ua-platform-version", Q("")},
               {"sec-ch-ua-arch", Q("")},
               {"sec-ch-ua-bitness", Q("")},
               {"sec-ch-ua-model", Q("")},
               {"sec-ch-ua-full-version", Q(id::kChromeFullVersion)},
               {"sec-ch-ua-full-version-list",
                Q(id::kGreaseBrand) + ";v=" + Q(id::kGreaseFullVersion) + ", " + Q("Chromium") +
                    ";v=" + Q(id::kChromeFullVersion)},
               {"sec-ch-ua-wow64", "?0"},
               {"sec-ch-ua-form-factors", Q("Desktop")}});
}

std::string Absent(const std::vector<std::string>& names) {
  std::vector<std::pair<std::string, std::string>> kv;
  for (const auto& n : names) kv.push_back({n, "(absent)"});
  return Join(kv);
}

std::string SecureUrl(const std::string& role) {
  return "http://127.0.0.1:" + HttpPort() + "/identity.html?role=" + role;
}

// Loads the fixture in |w|'s selected tab and checks every recorded value.
void Probe(const std::string& label, std::function<ui::MainWindow*()> w,
           const std::string& role) {
  const std::string url = SecureUrl(role);
  LoadStep(label + ": fixture page", w, url, [url](const std::string& u) { return u == url; });
  const std::string k = role + "_";
  EvalStep(label + ": user agent", w, k + "ua", Field("r.ua"));
  EvalStep(label + ": brands, mobile, platform", w, k + "low",
           Field("r.brands+' | '+r.mobile+' | '+r.platform"));
  EvalStep(label + ": high-entropy values", w, k + "high", Field("r.high"));
  EvalStep(label + ": second request (same origin)", w, k + "same",
           Headers("same", kLowHeaders));
  EvalStep(label + ": second request, high-entropy hints", w, k + "samehigh",
           Headers("same", kHighHeaders));
  EvalStep(label + ": third-party request, low hints", w, k + "third",
           Headers("third", kLowHeaders));
  EvalStep(label + ": third-party request, high hints", w, k + "thirdhigh",
           Headers("third", kHighHeaders));
  EvalStep(label + ": user agent header", w, k + "uah",
           Field("JSON.parse(r.same||'{}')['user-agent']"));
  Then(label + " results", [label, k] {
    const std::string a = "identity";
    Expect(a, label + ": navigator.userAgent", id::UserAgent(), Value(k + "ua"));
    Expect(a, label + ": brands | mobile | platform",
           Brands() + " | false | " + id::PlatformName(), Value(k + "low"));
    Expect(a, label + ": getHighEntropyValues",
           "platformVersion=;architecture=;bitness=;model=;uaFullVersion=" +
               std::string(id::kChromeFullVersion) + ";wow64=false;formFactors=Desktop;"
               "fullVersionList=" + FullList(),
           Value(k + "high"));
    Expect(a, label + ": second request's User-Agent header", id::UserAgent(), Value(k + "uah"));
    Expect(a, label + ": second request's low-entropy hints", ExpectedLow(), Value(k + "same"));
    Expect(a, label + ": second request's high-entropy hints (Accept-CH asked)", ExpectedHigh(),
           Value(k + "samehigh"));
    Expect(a, label + ": third-party request's low-entropy hints", ExpectedLow(),
           Value(k + "third"));
    Expect(a, label + ": third-party request's high-entropy hints", Absent(kHighHeaders),
           Value(k + "thirdhigh"));
  });
  // The site's Accept-CH is remembered now, so the very first request of a
  // brand-new tab would carry the real high-entropy values if the override
  // were not in place before it. The server's log shows that request
  // (run_tests.py ▸ test_identity); here the tab just has to load.
  const std::string again = SecureUrl(role + "-again");
  Do(label + ": new tab, first navigation", [w, again] { w()->NewTab(again, true); },
     [w, again] {
       engine::Page* p = SelectedPage(w());
       return Settled(p) && p->committed_url() == again;
     }, 20000);
  EvalStep(label + ": new tab, high-entropy values", w, k + "again",
           Field("r.high"));
  Then(label + " new tab results", [label, k] {
    Expect("identity", label + ": new tab's getHighEntropyValues",
           "platformVersion=;architecture=;bitness=;model=;uaFullVersion=" +
               std::string(id::kChromeFullVersion) + ";wow64=false;formFactors=Desktop;"
               "fullVersionList=" + FullList(),
           Value(k + "again"));
  });
}

}  // namespace

BIRCH_TEST_SCENARIO(identity) {
  Sleep(1500);
  Then("the constant matches the linked Chromium", [] {
    Expect("identity", "kChromeMajor equals the Chromium this app is built on",
           std::to_string(CHROME_VERSION_MAJOR), std::to_string(id::kChromeMajor));
  });

  // ---- plain HTTP: no hints at all ----
  const std::string plain = Site("a") + "/identity.html?role=plain";
  LoadStep("plain http: fixture page", M, plain, [plain](const std::string& u) { return u == plain; });
  EvalStep("plain http: user agent", M, "plain_ua", Field("r.ua"));
  EvalStep("plain http: userAgentData", M, "plain_data", Field("String(r.hasData)"));
  EvalStep("plain http: second request's hints", M, "plain_same",
           Headers("same", {"sec-ch-ua", "sec-ch-ua-mobile", "sec-ch-ua-platform",
                            "sec-ch-ua-platform-version", "sec-ch-ua-arch", "sec-ch-ua-model",
                            "sec-ch-ua-full-version-list"}));
  Then("plain http results", [] {
    Expect("identity", "plain http: navigator.userAgent", id::UserAgent(), Value("plain_ua"));
    Expect("identity", "plain http: navigator.userAgentData exists (insecure context)", "false",
           Value("plain_data"));
    Expect("identity", "plain http: no client hint is sent",
           Absent({"sec-ch-ua", "sec-ch-ua-mobile", "sec-ch-ua-platform",
                   "sec-ch-ua-platform-version", "sec-ch-ua-arch", "sec-ch-ua-model",
                   "sec-ch-ua-full-version-list"}),
           Value("plain_same"));
  });

  // ---- normal window ----
  Probe("normal window", M, "normal");

  // ---- private window ----
  auto priv = std::make_shared<CefRefPtr<ui::MainWindow>>();
  auto P = [priv]() -> ui::MainWindow* { return priv->get(); };
  Do("private window",
     [priv] { *priv = CefRefPtr<ui::MainWindow>(app::Shell::Get().OpenPrivate()); },
     [priv] { return priv->get() && priv->get()->cef_window(); }, 10000);
  Do("private tab", [P] { P()->NewTab("about:blank", true); },
     [P] { return Settled(SelectedPage(P())); });
  Probe("private window", P, "private");
  Then("close the private window", [P] { P()->Close(); });

  // ---- separate-login space ----
  Then("create a separate-login space", [] {
    core::ui_channel::Message create, edit;
    create.kind = edit.kind = core::ui_channel::Kind::kSidebarAction;
    create.name = edit.name = "sidebar.action";
    create.action = "space.create";
    create.text = "Lab";
    M()->SidebarAction(create);
    edit.action = "space.edit";
    edit.id = M()->session().current_space_id;
    edit.text = "Lab";
    edit.extra = R"({"icon":"🧪","colors":["#4265AD","#8CB5E4"],"angle":220,"grain":0.35,"brightness":0.4,"separateLogins":true})";
    M()->SidebarAction(edit);
  });
  Do("Lab tab", [] { M()->NewTab("about:blank", true); },
     [] { return Settled(SelectedPage(M())); });
  Probe("separate-login space", M, "space");
}

}  // namespace birch::tests
