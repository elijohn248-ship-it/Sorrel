// Toggles uBlock Origin Lite's bundled "annoyances-cookies" ruleset on/off
// from settings.blockCookieNotices without touching the network.
// When uBOL is active in the normal profile, a short-lived hidden extension
// browser opens uBOL's own matched-rules.html and calls uBOL's background
// applyRulesets handler via chrome.runtime.sendMessage so both declarativeNetRequest
// rules and cosmetic/scriptlet cookie-banner hiding update immediately.
#include "engine/extensions/bundled.h"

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

class SyncSession;

struct SyncState {
  bool want = false;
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

  void Start(const std::string& page_url) {
    page_url_ = page_url;
    CefBrowserSettings settings;
    view_ = CefBrowserView::CreateBrowserView(
        this, page_url_, settings, nullptr, Profile::Normal()->context(), this);
    CefWindow::CreateTopLevelWindow(this);
    auto self = CefRefPtr<SyncSession>(this);
    PostUI([self] { self->OnTimeout(); }, 12000);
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
    if (message_id != 1 || done_) return;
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
  void OnTimeout() {
    if (!done_) {
      platform::Log("blocking: uBOL cookie-notice sync timed out");
      Finish(false);
    }
  }

  void Finish(bool ok) {
    if (done_) return;
    done_ = true;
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

  bool target_;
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
  if (st.applied.has_value() && *st.applied == st.want) return;
  st.active = true;
  const std::string url = "chrome-extension://" + UbolId() + "/matched-rules.html";
  st.session = new SyncSession(st.want);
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
  if (st.active || st.shutting_down) {
    return;
  }
  st.applied.reset();
  StartNextIfNeeded();
}

bool IsUbolCookieSyncBusy() { return State().active; }

void ShutdownUbolCookieSync() {
  SyncState& st = State();
  st.shutting_down = true;
  if (st.session) {
    st.session->Abort();
  }
}

}  // namespace birch::engine::extensions
