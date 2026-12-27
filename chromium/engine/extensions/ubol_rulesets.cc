// Aureo's side of uBlock Origin Lite's own settings, without touching the
// network: its bundled "annoyances-cookies" ruleset follows
// settings.blockCookieNotices, and its list of sites with filtering off and
// Aureo's blockingDisabledSites are kept the same (the Mac's BlockerLink).
// When uBOL is active in the normal profile, a short-lived hidden extension
// browser opens uBOL's own matched-rules.html and calls uBOL's background
// applyRulesets handler via chrome.runtime.sendMessage so both declarativeNetRequest
// rules and cosmetic/scriptlet cookie-banner hiding update immediately. The
// site list goes the same way, with the messages uBOL's own pop-up sends. The
// scripts are fixed; site names travel only as call arguments, and only plain
// host names are sent (one bad name could stop all of uBOL's rules).
#include "engine/extensions/bundled.h"

#include <algorithm>
#include <deque>
#include <memory>
#include <optional>
#include <string>

#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_devtools_message_observer.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_values.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_browser_view_delegate.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"

#include "core/codec.h"
#include "core/json.h"
#include "engine/cef/internal.h"
#include "engine/engine.h"
#include "engine/extensions/ubol_page.h"
#include "platform/platform.h"

namespace birch::engine::extensions {

namespace {

const char kEnableCookieRulesetJs[] =
    "(async function(){"
    "const cfg=await chrome.runtime.sendMessage({what:'getCurrentConfig'});"
    "const s=new Set(Array.isArray(cfg&&cfg.enabledRulesets)?cfg.enabledRulesets:[]);"
    "s.add('annoyances-cookies');"
    "await chrome.runtime.sendMessage({what:'applyRulesets',enabledRulesets:Array.from(s)});"
    "const now=await chrome.runtime.sendMessage({what:'getCurrentConfig'});"
    "return Array.isArray(now&&now.enabledRulesets)&&now.enabledRulesets.includes('annoyances-cookies')?'on':'fail';"
    "})()";

const char kDisableCookieRulesetJs[] =
    "(async function(){"
    "const cfg=await chrome.runtime.sendMessage({what:'getCurrentConfig'});"
    "const s=new Set(Array.isArray(cfg&&cfg.enabledRulesets)?cfg.enabledRulesets:[]);"
    "s.delete('annoyances-cookies');"
    "await chrome.runtime.sendMessage({what:'applyRulesets',enabledRulesets:Array.from(s)});"
    "const now=await chrome.runtime.sendMessage({what:'getCurrentConfig'});"
    "return Array.isArray(now&&now.enabledRulesets)&&!now.enabledRulesets.includes('annoyances-cookies')?'off':'fail';"
    "})()";

// |off|: sites to switch filtering off on; |on|: back on; |exact|: |off| is the
// whole list. Answers with uBOL's list afterwards, or null while uBOL is off
// everywhere (it keeps no list of sites then).
const char kSitesJs[] =
    "async function(want){"
    "const send=(m)=>chrome.runtime.sendMessage(m);"
    "const read=()=>send({what:'getFilteringModeDetails'});"
    "let modes=await read();"
    "const level=['none','basic','optimal','complete'].findIndex("
    "(n)=>Array.isArray(modes[n])&&modes[n].includes('all-urls'));"
    "if(level<1)return JSON.stringify(level===0?{off:null}:{failed:true});"
    "const none=()=>modes.none.filter((s)=>s!=='all-urls');"
    "const back=want.exact?none().filter((s)=>!want.off.includes(s)):want.on;"
    "for(const s of back)await send({what:'setFilteringMode',hostname:s,level});"
    "for(const s of want.off)await send({what:'setFilteringMode',hostname:s,level:0});"
    "modes=await read();"
    "return JSON.stringify({off:none()});"
    "}";

std::string MarkerPath() {
  return core::JoinPath(core::JoinPath(platform::ProfileDir(), "extensions"),
                        ".ubol-cookies");
}

std::optional<bool> ReadMarker() {
  std::string text;
  if (!core::ReadFileUtf8Path(MarkerPath(), &text)) return std::nullopt;
  text = core::TrimSpaces(text);
  if (text == "1") return true;
  if (text == "0") return false;
  return std::nullopt;
}

void WriteMarker(bool enabled) {
  const std::string dir = core::JoinPath(platform::ProfileDir(), "extensions");
  core::MakeDirectories(dir);
  core::WriteFileAtomic(MarkerPath(), enabled ? "1\n" : "0\n");
}

bool UbolLoadedInNormalProfile() {
  return !UbolId().empty() &&
         (!platform::IsTestRun() || platform::EnvOn("BIRCH_PERSIST"));
}

// uBOL's rules take plain host names with a dot.
bool HostName(const std::string& s) {
  return s.size() <= 253 && s.find('.') != std::string::npos && s.front() != '.' && s.back() != '.' &&
         std::all_of(s.begin(), s.end(), [](char c) {
           return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
         });
}

class SyncSession;

struct SitesJob {
  UbolSiteChange change;
  std::function<void(const UbolSiteAnswer&)> done;
};

struct SyncState {
  std::deque<SitesJob> sites;  // one after another, each its own exchange
  bool want = false;
  bool cookies_asked = false;
  bool active = false;
  bool shutting_down = false;
  std::optional<bool> applied;
  CefRefPtr<SyncSession> session;
};

SyncState& State() {
  static SyncState s;
  return s;
}

void StartNextIfNeeded();

class SyncSession : public CefClient,
                    public CefLifeSpanHandler,
                    public CefLoadHandler,
                    public CefDevToolsMessageObserver,
                    public CefBrowserViewDelegate,
                    public CefWindowDelegate {
 public:
  explicit SyncSession(bool target) : target_(target) {}
  explicit SyncSession(SitesJob job) : target_(false), job_(std::move(job)) {}

  void Start(const std::string& page_url) {
    page_url_ = page_url;
    CefBrowserSettings settings;
    view_ = CefBrowserView::CreateBrowserView(
        this, page_url_, settings, nullptr, Profile::Normal()->context(), this);
    CefWindow::CreateTopLevelWindow(this);
    auto self = CefRefPtr<SyncSession>(this);
    // Rebuilding uBOL's rules for a site can take a while on a slow computer.
    PostUI([self] { self->OnTimeout(); }, job_ ? 45000 : 12000);
  }

  void Abort() {
    done_ = true;
    CloseNow();
  }

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }

  // CefWindowDelegate: hidden 1x1 window (never shown).
  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    window_ = window;
    if (view_ && !done_) {
      window_->AddChildView(view_);
    } else {
      window_->Close();
    }
  }
  // Alloy, as every other browser of Aureo's. In Chrome style this would be the
  // normal profile's only Chrome window, and Chromium deletes a profile's
  // session cookies when its last one closes (SessionDataService): people were
  // signed out of sites whenever a sync finished.
  cef_runtime_style_t GetBrowserRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  cef_runtime_style_t GetWindowRuntimeStyle() override { return CEF_RUNTIME_STYLE_ALLOY; }
  void OnWindowDestroyed(CefRefPtr<CefWindow>) override { window_ = nullptr; }
  bool IsFrameless(CefRefPtr<CefWindow>) override { return true; }
  bool CanResize(CefRefPtr<CefWindow>) override { return false; }
  CefRect GetInitialBounds(CefRefPtr<CefWindow>) override {
    return CefRect(0, 0, 1, 1);
  }

  // CefLifeSpanHandler:
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    NoteBrowserCreated();
    browser_ = browser;
    if (done_) {
      CloseNow();
      return;
    }
    devtools_ = browser->GetHost()->AddDevToolsMessageObserver(this);
  }

  void OnBeforeClose(CefRefPtr<CefBrowser>) override {
    devtools_ = nullptr;
    browser_ = nullptr;
    NoteBrowserClosed();
    SyncState& st = State();
    if (st.session.get() == this) {
      st.session = nullptr;
      st.active = false;
      StartNextIfNeeded();
    }
  }

  // CefLoadHandler:
  void OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                 int) override {
    if (done_ || sent_ || !frame || !frame->IsMain()) return;
    if (frame->GetURL().ToString() != page_url_) return;
    sent_ = true;
    CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
    if (job_) {  // first the page's global object, then a call on it
      params->SetString("expression", "globalThis");
      if (browser->GetHost()->ExecuteDevToolsMethod(1, "Runtime.evaluate", params) == 0) Finish(false);
      return;
    }
    params->SetString("expression",
                      target_ ? kEnableCookieRulesetJs : kDisableCookieRulesetJs);
    params->SetBool("awaitPromise", true);
    params->SetBool("returnByValue", true);
    if (browser->GetHost()->ExecuteDevToolsMethod(1, "Runtime.evaluate",
                                                  params) == 0) {
      Finish(false);
    }
  }

  void OnLoadError(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                   ErrorCode, const CefString&, const CefString&) override {
    if (frame && frame->IsMain() && !done_) {
      Finish(false);
    }
  }

  // CefDevToolsMessageObserver:
  void OnDevToolsMethodResult(CefRefPtr<CefBrowser>, int message_id,
                              bool success, const void* result,
                              size_t result_size) override {
    if (done_) return;
    if (job_) {
      SitesResult(message_id, success,
                  std::string(static_cast<const char*>(result), result ? result_size : 0));
      return;
    }
    if (message_id != 1) return;
    bool ok = false;
    if (success && result && result_size > 0) {
      core::Json doc;
      std::string json(static_cast<const char*>(result), result_size);
      if (core::ParseJson(json, &doc) && doc.is_object() &&
          doc.contains("result") && doc["result"].is_object() &&
          doc["result"].contains("value") && doc["result"]["value"].is_string()) {
        const std::string v = doc["result"]["value"].get<std::string>();
        ok = v == (target_ ? "on" : "off");
      }
    }
    Finish(ok);
  }

 private:
  void SitesResult(int message_id, bool success, const std::string& json) {
    core::Json doc;
    if (!success || !browser_ || !core::ParseJson(json, &doc) || !doc.is_object() ||
        !doc.contains("result") || !doc["result"].is_object()) {
      Finish(false);
      return;
    }
    const core::Json& result = doc["result"];
    if (message_id == 1) {
      if (!result.contains("objectId") || !result["objectId"].is_string()) {
        Finish(false);
        return;
      }
      auto list = [](const std::vector<std::string>& names) {
        CefRefPtr<CefListValue> out = CefListValue::Create();
        size_t n = 0;
        for (const std::string& s : names) {
          if (HostName(s)) out->SetString(n++, s);
        }
        return out;
      };
      CefRefPtr<CefDictionaryValue> want = CefDictionaryValue::Create();
      want->SetBool("exact", job_->change.exact);
      want->SetList("off", list(job_->change.off));
      want->SetList("on", list(job_->change.on));
      CefRefPtr<CefDictionaryValue> argument = CefDictionaryValue::Create();
      argument->SetDictionary("value", want);
      CefRefPtr<CefListValue> arguments = CefListValue::Create();
      arguments->SetDictionary(0, argument);
      CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
      params->SetString("objectId", result["objectId"].get<std::string>());
      params->SetString("functionDeclaration", kSitesJs);
      params->SetList("arguments", arguments);
      params->SetBool("awaitPromise", true);
      params->SetBool("returnByValue", true);
      if (browser_->GetHost()->ExecuteDevToolsMethod(2, "Runtime.callFunctionOn", params) == 0) {
        Finish(false);
      }
      return;
    }
    if (message_id != 2) return;
    core::Json answer;
    if (doc.contains("exceptionDetails") || !result.contains("value") || !result["value"].is_string() ||
        !core::ParseJson(result["value"].get<std::string>(), &answer) || !answer.is_object() ||
        !answer.contains("off")) {
      Finish(false);
      return;
    }
    if (answer["off"].is_array()) {
      answer_.has_list = true;
      for (const core::Json& s : answer["off"]) {
        if (s.is_string() && HostName(s.get<std::string>())) answer_.off.push_back(s.get<std::string>());
      }
      std::sort(answer_.off.begin(), answer_.off.end());
    }
    Finish(true);
  }

  void OnTimeout() {
    if (!done_) {
      platform::Log(job_ ? "blocking: uBOL site sync timed out"
                         : "blocking: uBOL cookie-notice sync timed out");
      Finish(false);
    }
  }

  void Finish(bool ok) {
    if (done_) return;
    done_ = true;
    if (job_) {
      platform::Log(std::string("blocking: uBOL site list ") + (ok ? "in step" : "sync failed"));
      Answer(ok);
      CloseNow();
      return;
    }
    if (ok) {
      State().applied = target_;
      WriteMarker(target_);
      platform::Log(std::string("blocking: uBOL cookie notices ") +
                    (target_ ? "on" : "off"));
    } else {
      platform::Log("blocking: uBOL cookie-notice sync failed");
    }
    CloseNow();
  }

  void CloseNow() {
    if (window_) {
      window_->Close();
    } else if (browser_) {
      browser_->GetHost()->CloseBrowser(true);
    }
  }

  // Once, on a turn of its own: the caller may ask for the next change.
  void Answer(bool ok) {
    answer_.ok = ok;
    if (job_ && job_->done) {
      PostUI([done = std::move(job_->done), answer = answer_] { done(answer); });
      job_->done = nullptr;
    }
  }

  bool target_;
  std::optional<SitesJob> job_;
  UbolSiteAnswer answer_;
  bool sent_ = false;
  bool done_ = false;
  std::string page_url_;
  CefRefPtr<CefBrowserView> view_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefBrowser> browser_;
  CefRefPtr<CefRegistration> devtools_;
  IMPLEMENT_REFCOUNTING(SyncSession);
};

void StartNextIfNeeded() {
  SyncState& st = State();
  if (st.shutting_down || st.active || !UbolLoadedInNormalProfile()) return;
  const bool cookies = st.cookies_asked && !(st.applied.has_value() && *st.applied == st.want);
  if (!cookies && st.sites.empty()) return;
  st.active = true;
  const std::string url = "chrome-extension://" + UbolId() + "/matched-rules.html";
  if (cookies) {
    st.cookies_asked = false;  // tried once per change, as before
    st.session = new SyncSession(st.want);
  } else {
    st.session = new SyncSession(std::move(st.sites.front()));
    st.sites.pop_front();
  }
  st.session->Start(url);
}

}  // namespace

void SyncUbolCookieNotices(bool enabled, bool startup) {
  SyncState& st = State();
  st.want = enabled;
  if (!UbolLoadedInNormalProfile()) {
    return;
  }
  if (startup) {
    std::optional<bool> marker = ReadMarker();
    if ((!enabled && !marker.has_value()) ||
        (marker.has_value() && *marker == enabled)) {
      st.applied = enabled;
      return;
    }
  }
  if (st.shutting_down) return;
  st.cookies_asked = true;
  if (!st.active) st.applied.reset();
  StartNextIfNeeded();
}

bool UbolSitesAvailable() { return UbolLoadedInNormalProfile() && !State().shutting_down; }

void ChangeUbolSites(UbolSiteChange change, std::function<void(const UbolSiteAnswer&)> done) {
  SyncState& st = State();
  if (!UbolSitesAvailable()) {
    if (done) PostUI([done] { done(UbolSiteAnswer()); });
    return;
  }
  st.sites.push_back({std::move(change), std::move(done)});
  StartNextIfNeeded();
}

bool IsUbolCookieSyncBusy() { return State().active; }

void ShutdownUbolCookieSync() {
  SyncState& st = State();
  st.shutting_down = true;
  st.sites.clear();  // settings.json still says "pending": sent at the next start
  if (st.session) {
    st.session->Abort();
  }
}

}  // namespace birch::engine::extensions
