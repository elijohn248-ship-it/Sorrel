// One web page (an Alloy-style CEF browser in a BrowserView) and every
// per-page CEF callback: committed address, title, loading, errors, crashes,
// pop-ups, downloads, permissions and the navigation policy (engine.h ▸
// navigation policy: data: refused, HTTPS-first with Aureo's own warning,
// tracking parameters removed, hidden pages' dialogs cancelled). Permissions
// are always refused; certificate errors are never overridden; pop-ups
// without a user gesture are blocked; another app is never launched (CEF's
// default for external protocols is to refuse).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

#include "include/cef_client.h"
#include "include/cef_devtools_message_observer.h"
#include "include/cef_parser.h"
#include "include/cef_request_context_handler.h"
#include "include/cef_task.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_browser_view_delegate.h"
#include "include/views/cef_panel.h"
#include "include/wrapper/cef_stream_resource_handler.h"

#include "core/json.h"
#include "core/asks.h"
#include "core/client_certificate.h"
#include "core/codec.h"
#include "core/extension_id.h"
#include "core/file_name.h"
#include "core/https_first.h"
#include "core/site_origins.h"
#include "engine/cef/internal.h"
#include "engine/engine.h"
#include "engine/media/media.h"
#include "engine/extensions/bundled.h"
#include "engine/privacy/identity.h"
#include "engine/privacy/privacy.h"
#include "engine/site_tweaks.h"
#include "platform/platform.h"

namespace birch::engine {

namespace {

int g_live_browsers = 0;
EngineStats g_stats;
NavigationPolicy g_policy;
PageDisplay g_display;
core::ZoomStore* g_zoom_store = nullptr;
core::SiteOrigins* g_site_origins = nullptr;
// Empties Chromium's own per-host zoom list of a context (see ApplyZoom).
void ClearChromiumHostZooms(CefRefPtr<CefRequestContext> context) {
  if (!context) return;
  CefRefPtr<CefValue> current = context->GetPreference("partition.per_host_zoom_levels");
  if (current && current->GetType() == VTYPE_DICTIONARY && current->GetDictionary()->GetSize() == 0) return;
  CefRefPtr<CefValue> empty = CefValue::Create();
  empty->SetDictionary(CefDictionaryValue::Create());
  CefString error;
  if (!context->SetPreference("partition.per_host_zoom_levels", empty, error)) {
    platform::Log("display: Chromium's per-host zoom list not emptied: " + error.ToString());
  }
}

// Private profiles, so a display change reaches their contexts too.
std::vector<std::weak_ptr<Profile>>& PrivateProfiles() {
  static std::vector<std::weak_ptr<Profile>> list;
  return list;
}
PopupHandler g_popup_handler;

// What the person said yes to (other apps, page-started downloads) until
// Aureo quits; memory only, UI thread. Private pages never read or write it.
core::asks::Grants g_grants;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// Another app is launched only from CEF's OnProtocolExecution (IO thread), and
// only for a navigation the person approved: the UI thread arms this for one
// exact address in one browser, then re-issues that navigation. Consumed on
// first use and cleared again a few seconds later.
struct OpenPermit {
  int browser_id = 0;
  std::string url;
};
std::mutex g_permit_mutex;
OpenPermit g_permit;

// Hosts the person chose "Continue" for on Aureo's warning: allowed over
// http until Aureo quits. Memory only, never saved.
std::set<std::string>& AllowedHttpHosts() {
  static std::set<std::string> hosts;
  return hosts;
}
std::function<void()>& BrowserClosedListener() {
  static std::function<void()> listener;
  return listener;
}

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

// For logs: scheme://host[:port] only, never paths or queries.
std::string Origin(const std::string& url) {
  CefURLParts parts;
  if (url.empty() || !CefParseURL(url, parts)) {
    return "(none)";
  }
  std::string host = CefString(&parts.host).ToString();
  std::string port = CefString(&parts.port).ToString();
  std::string out = CefString(&parts.scheme).ToString() + "://" + host;
  return port.empty() ? out : out + ":" + port;
}

}  // namespace

std::string WebOrigin(const std::string& url) {
  CefURLParts parts;
  if (url.empty() || !CefParseURL(url, parts) ||
      CefString(&parts.host).empty() || !CefString(&parts.username).empty() ||
      !CefString(&parts.password).empty()) {
    return std::string();
  }
  std::string scheme = CefString(&parts.scheme).ToString();
  if (scheme != "http" && scheme != "https") return std::string();
  std::string out = scheme + "://" + CefString(&parts.host).ToString();
  std::string port = CefString(&parts.port).ToString();
  return port.empty() ? out : out + ":" + port;
}

namespace {

// Chromium stores what a prompt's Accept or Deny decided for a site, and a
// location answer must never be remembered (the Mac asks every time). So after
// every location answer, and when the page goes, the context's stored
// location rules are emptied. See Page::Client::ForgetLocation.
void ForgetStoredLocation(CefRefPtr<CefRequestContext> context, const char* why = "") {
  if (!context) return;
  CefRefPtr<CefValue> current =
      context->GetPreference("profile.content_settings.exceptions.geolocation");
  if (current && current->GetType() == VTYPE_DICTIONARY &&
      current->GetDictionary()->GetSize() == 0) {
    return;
  }
  platform::Log(std::string("perm: emptying stored location rules (") + why + ")");
  CefRefPtr<CefValue> empty = CefValue::Create();
  empty->SetDictionary(CefDictionaryValue::Create());
  CefString error;
  if (!context->SetPreference("profile.content_settings.exceptions.geolocation",
                              empty, error)) {
    platform::Log("perm: stored location rules not emptied: " + error.ToString());
  }
}

std::string PermissionNames(uint32_t bits) {
  std::string out;
  auto add = [&out](const std::string& n) { out += out.empty() ? n : "," + n; };
  if (bits & CEF_PERMISSION_TYPE_CAMERA_STREAM) add("camera");
  if (bits & CEF_PERMISSION_TYPE_MIC_STREAM) add("microphone");
  if (bits & CEF_PERMISSION_TYPE_GEOLOCATION) add("geolocation");
  if (bits & CEF_PERMISSION_TYPE_NOTIFICATIONS) add("notifications");
  if (bits & CEF_PERMISSION_TYPE_PROTECTED_MEDIA_IDENTIFIER) add("protected-media");
  uint32_t known = CEF_PERMISSION_TYPE_CAMERA_STREAM |
                   CEF_PERMISSION_TYPE_MIC_STREAM |
                   CEF_PERMISSION_TYPE_GEOLOCATION |
                   CEF_PERMISSION_TYPE_NOTIFICATIONS |
                   CEF_PERMISSION_TYPE_PROTECTED_MEDIA_IDENTIFIER;
  if (bits & ~known) add("other:" + std::to_string(bits & ~known));
  return out;
}

// Lowercased scheme and host of |url| as Chromium parses it ("" if none).
std::string SchemeOf(const std::string& url) {
  CefURLParts parts;
  if (url.empty() || !CefParseURL(url, parts)) {
    return std::string();
  }
  std::string s = CefString(&parts.scheme).ToString();
  for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  return s;
}
std::string HostOf(const std::string& url) {
  CefURLParts parts;
  if (url.empty() || !CefParseURL(url, parts)) {
    return std::string();
  }
  std::string h = CefString(&parts.host).ToString();
  for (char& c : h) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  return h;
}
std::string PathOf(const std::string& url) {
  CefURLParts parts;
  if (url.empty() || !CefParseURL(url, parts)) {
    return std::string();
  }
  return CefString(&parts.path).ToString();
}
std::string QueryParam(const std::string& url, const std::string& key) {
  CefURLParts parts;
  if (url.empty() || !CefParseURL(url, parts)) {
    return std::string();
  }
  std::string query = CefString(&parts.query).ToString();
  for (size_t pos = 0; pos <= query.size();) {
    size_t end = query.find('&', pos);
    if (end == std::string::npos) end = query.size();
    std::string pair = query.substr(pos, end - pos);
    if (pair.rfind(key + "=", 0) == 0) return pair.substr(key.size() + 1);
    pos = end + 1;
  }
  return std::string();
}

// The addresses of a page's back/forward list and which one is current.
class EntryList : public CefNavigationEntryVisitor {
 public:
  bool Visit(CefRefPtr<CefNavigationEntry> entry, bool current, int index,
             int) override {
    if (current) current_ = index;
    urls_.push_back(entry->GetURL().ToString());
    return true;
  }
  int current_ = -1;
  std::vector<std::string> urls_;

 private:
  IMPLEMENT_REFCOUNTING(EntryList);
};

bool OpensNewTab(cef_window_open_disposition_t d) {
  return d == CEF_WOD_NEW_FOREGROUND_TAB || d == CEF_WOD_NEW_BACKGROUND_TAB ||
         d == CEF_WOD_NEW_POPUP || d == CEF_WOD_NEW_WINDOW;
}

// A pop-up opens only to a real web address (or an empty one, which a script
// fills in later): never data:, javascript:, an extension or Aureo's pages.
bool PopupUrlAllowed(const std::string& url) {
  if (url.empty() || url == "about:blank") return true;
  const std::string scheme = SchemeOf(url);
  return scheme == "http" || scheme == "https";
}

class PrivateContextHandler : public CefRequestContextHandler {
 public:
  explicit PrivateContextHandler(std::function<void()> ready = {})
      : ready_(std::move(ready)) {}
  void OnRequestContextInitialized(
      CefRefPtr<CefRequestContext> context) override {
    RegisterBirchSchemeHandler(context);
    privacy::ApplyProfilePrefs(context, "private");
    ApplyDisplayPrefs(context, false);
    ApplyScriptRules(context);
    if (ready_) std::exchange(ready_, {})();
  }

 private:
  std::function<void()> ready_;
  IMPLEMENT_REFCOUNTING(PrivateContextHandler);
};

}  // namespace

void SetPopupHandler(PopupHandler handler) {
  g_popup_handler = std::move(handler);
}

void SetNavigationPolicy(const NavigationPolicy& policy) {
  g_policy = policy;
  platform::Log(std::string("nav: policy https-first=") +
                (policy.https_first ? "on" : "off") + " clean-urls=" +
                (policy.strip_tracking_parameters ? "on" : "off"));
}

// ---- page display: default zoom and minimum font size -------------------------------------

namespace {

// Every web context with its profile (normal, separate-login spaces, the
// private ones still alive).
std::vector<std::shared_ptr<Profile>> WebProfiles() {
  std::vector<std::shared_ptr<Profile>> all = Profile::AllStored();
  for (const auto& weak : PrivateProfiles()) {
    if (auto p = weak.lock()) all.push_back(p);
  }
  return all;
}

void SetPref(CefRefPtr<CefRequestContext> context, const char* name, CefRefPtr<CefValue> value,
             const char* label) {
  CefString error;
  if (!context->SetPreference(name, value, error)) {
    platform::Log(std::string("display: pref ") + name + " (" + label + ") not set: " + error.ToString());
  }
}

}  // namespace

void ApplyDisplayPrefs(CefRefPtr<CefRequestContext> context, bool ui) {
  if (!context) return;
  const char* label = ui ? "ui" : "web";
  CefRefPtr<CefValue> font = CefValue::Create();
  font->SetInt(ui ? 0 : g_display.minimum_font_size);
  SetPref(context, "webkit.webprefs.minimum_font_size", font, label);
  // Chromium's default zoom for the default storage partition (the key
  // Chromium 158 files it under is "x", as its own per-host list shows). It
  // takes effect from the next launch only; Aureo sets each page's zoom
  // itself meanwhile (Client::ApplyZoom).
  CefRefPtr<CefDictionaryValue> partitions = CefDictionaryValue::Create();
  partitions->SetDouble("x", ui ? 0.0 : core::ZoomStore::CefLevel(g_display.default_zoom));
  CefRefPtr<CefValue> zoom = CefValue::Create();
  zoom->SetDictionary(partitions);
  SetPref(context, "partition.default_zoom_level", zoom, label);
}

void ApplyScriptRulesEverywhere();
void ApplyScriptRulesEverywhere() {
  for (const auto& profile : WebProfiles()) ApplyScriptRules(profile->context());
}

void SetPageDisplay(const PageDisplay& display) {
  g_display.default_zoom = core::ZoomStore::Clamp(display.default_zoom);
  g_display.minimum_font_size = std::clamp(display.minimum_font_size, 0, 72);
  for (const auto& profile : WebProfiles()) {
    ApplyDisplayPrefs(profile->context(), false);
    for (Page* page : profile->live_pages()) {
      page->RefreshZoom();
    }
  }
  platform::Log("display: default zoom " + std::to_string(static_cast<int>(g_display.default_zoom * 100 + 0.5)) +
                "%, minimum font " + std::to_string(g_display.minimum_font_size));
}

const PageDisplay& CurrentPageDisplay() { return g_display; }

void SetZoomStore(core::ZoomStore* store) { g_zoom_store = store; }
void SetSiteOrigins(core::SiteOrigins* store) { g_site_origins = store; }

void ResetSiteZooms() {
  if (g_zoom_store) g_zoom_store->ResetAll();
  for (const auto& profile : Profile::AllStored()) {
    for (Page* page : profile->live_pages()) {
      page->RefreshZoom();
    }
    ClearChromiumHostZooms(profile->context());
  }
  platform::Log("display: every site zoom reset");
}

// Whether a location question is asked at all. It is not, in every shipped
// build: with stock CEF, a page that is allowed its location makes Chromium
// ask Google's location service (www.googleapis.com, measured in the NetLog
// by the permission test), a new outbound destination (spec S8). Location is
// therefore refused without a question until the owner approves a way that
// stays on this computer. The question's whole path is kept, and runs only in
// test runs with BIRCH_TEST_LOCATION=1 (which that test's NetLog shows).
bool LocationAsksEnabled() {
  return platform::IsTestRun() && platform::EnvOn("BIRCH_TEST_LOCATION");
}

std::string StoredLocationRulesForTest() {
  if (!platform::IsTestRun()) return "{}";
  CefRefPtr<CefValue> v = Profile::Normal()->context()->GetPreference(
      "profile.content_settings.exceptions.geolocation");
  if (!v || v->GetType() != VTYPE_DICTIONARY) return "missing";
  return CefWriteJSON(v, JSON_WRITER_DEFAULT).ToString();
}

std::string ChromiumHostZoomsForTest() {
  if (!platform::IsTestRun()) return "{}";
  CefRefPtr<CefValue> v =
      Profile::Normal()->context()->GetPreference("partition.per_host_zoom_levels");
  if (!v || v->GetType() != VTYPE_DICTIONARY) return "{}";
  CefRefPtr<CefDictionaryValue> partitions = v->GetDictionary();
  std::string out = "{";
  CefDictionaryValue::KeyList keys;
  partitions->GetKeys(keys);
  for (const CefString& key : keys) {
    CefRefPtr<CefDictionaryValue> hosts = partitions->GetDictionary(key);
    if (!hosts) continue;
    CefDictionaryValue::KeyList names;
    hosts->GetKeys(names);
    for (const CefString& name : names) {
      out += (out.size() > 1 ? "," : "") + std::string("\"") + name.ToString() + "\"";
    }
  }
  return out + "}";
}

void PostUI(std::function<void()> fn, int64_t delay_ms) {
  CefRefPtr<CefTask> task = new FnTask(std::move(fn));
  if (delay_ms > 0) {
    CefPostDelayedTask(TID_UI, task, delay_ms);
  } else {
    CefPostTask(TID_UI, task);
  }
}

void NoteBrowserCreated() {
  g_live_browsers++;
}

void NoteBrowserClosed() {
  g_live_browsers--;
  if (BrowserClosedListener()) {
    BrowserClosedListener()();
  }
}

const EngineStats& Stats() {
  return g_stats;
}

int LiveBrowserCount() {
  return g_live_browsers;
}

void SetBrowserClosedListener(std::function<void()> listener) {
  BrowserClosedListener() = std::move(listener);
}

// ---- profiles -------------------------------------------------------------------

std::shared_ptr<Profile> Profile::Normal() {
  static std::shared_ptr<Profile> normal = std::make_shared<Profile>(
      false, CefRequestContext::GetGlobalContext());
  return normal;
}

std::shared_ptr<Profile> Profile::NewPrivate() {
  extensions::PrepareBuiltInBlocking();  // uBOL doesn't run off the record
  // An empty cache_path makes Chromium's off-the-record storage.
  CefRequestContextSettings settings;
  auto profile = std::make_shared<Profile>(
      true, CefRequestContext::CreateContext(settings,
                                             new PrivateContextHandler()));
  auto& list = PrivateProfiles();
  list.erase(std::remove_if(list.begin(), list.end(), [](const auto& w) { return w.expired(); }),
             list.end());
  list.push_back(profile);
  return profile;
}

void Profile::NoteOrigin(const std::string& url) {
  if (private_) return;
  const std::string origin = WebOrigin(url);
  if (origin.empty()) return;
  origins_.insert(origin);
  if (g_site_origins) g_site_origins->Add(storage_id_, origin);
}

std::set<std::string> Profile::known_origins() const {
  std::set<std::string> all = origins_;
  if (!private_ && g_site_origins) all.merge(g_site_origins->Of(storage_id_));
  return all;
}

void Profile::ForgetSavedOrigins(const std::set<std::string>& origins) {
  if (!private_ && g_site_origins) g_site_origins->Remove(storage_id_, origins);
}

core::ZoomStore* Profile::zoom_store() {
  if (!private_) return g_zoom_store;
  if (!own_zoom_) own_zoom_ = std::make_unique<core::ZoomStore>();  // memory only
  return own_zoom_.get();
}

namespace {
std::map<std::string, std::shared_ptr<Profile>>& SpaceProfiles() {
  static std::map<std::string, std::shared_ptr<Profile>> profiles;
  return profiles;
}
}  // namespace

std::vector<std::shared_ptr<Profile>> Profile::AllStored() {
  std::vector<std::shared_ptr<Profile>> all{Normal()};
  for (const auto& pair : SpaceProfiles()) all.push_back(pair.second);
  return all;
}

std::shared_ptr<Profile> Profile::ForSpace(const std::string& profile_id) {
  std::string id;
  if (!core::ParseUuid(profile_id, &id)) return Normal();
  auto& profiles = SpaceProfiles();
  auto found = profiles.find(id);
  if (found != profiles.end()) return found->second;
  extensions::PrepareBuiltInBlocking();  // uBOL runs in the normal profile
  CefRequestContextSettings settings;
  const bool persist = !platform::IsTestRun() || platform::EnvOn("BIRCH_PERSIST");
  if (persist) {
    CefString(&settings.cache_path) = core::JoinPath(
      core::JoinPath(platform::ProfileDir(), "Chromium"), "Space-" + id);
  }
  auto profile = std::make_shared<Profile>(false, nullptr);
  profile->ready_ = !persist;
  profile->storage_id_ = id;
  profile->context_ = CefRequestContext::CreateContext(
      settings, new PrivateContextHandler([weak = std::weak_ptr<Profile>(profile)] {
        if (auto initialized = weak.lock()) {
          initialized->ready_ = true;
          auto callbacks = std::move(initialized->ready_callbacks_);
          for (auto& callback : callbacks) callback();
        }
      }));
  profiles[id] = profile;
  return profile;
}

bool Profile::DeferUntilReady(std::function<void()> callback) {
  if (ready_) return false;
  ready_callbacks_.push_back(std::move(callback));
  return true;
}

// ---- the per-page client ----------------------------------------------------------------

class Page::Client : public CefClient,
                     public CefDisplayHandler,
                     public CefLoadHandler,
                     public CefLifeSpanHandler,
                     public CefRequestHandler,
                     public CefDownloadHandler,
                     public CefPermissionHandler,
                     public CefJSDialogHandler,
                     public CefFindHandler,
                     public CefContextMenuHandler,
                     public CefDevToolsMessageObserver,
                     public CefBrowserViewDelegate {
 public:
  Client(PageObserver* observer, bool is_private, bool builtin_blocking)
      : observer_(observer), private_(is_private),
        builtin_blocking_(builtin_blocking) {}

  // Page is going away: no more observer calls.
  void Detach() { observer_ = nullptr; find_listener_ = nullptr; }
  void SetObserver(PageObserver* observer) { observer_ = observer; }
  PageObserver* observer() const { return observer_; }

  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefDownloadHandler> GetDownloadHandler() override { return this; }
  CefRefPtr<CefPermissionHandler> GetPermissionHandler() override {
    return this;
  }
  CefRefPtr<CefJSDialogHandler> GetJSDialogHandler() override { return this; }
  CefRefPtr<CefFindHandler> GetFindHandler() override { return this; }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override { return this; }

  // CefFindHandler: Chromium's own count and active match (Find on page).
  void OnFindResult(CefRefPtr<CefBrowser>, int identifier, int count,
                    const CefRect&, int active, bool final_update) override {
    if (!find_listener_) return;
    Page::FindResult result;
    result.identifier = identifier;
    result.count = count;
    result.active = active;
    result.final_update = final_update;
    // Copy: the listener may replace itself while it runs.
    auto listener = find_listener_;
    listener(result);
  }

  // Web content never reaches the app: the UI channel's messages are
  // accepted only from UI browsers (engine/cef/ui_page.cc), never here.
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                                CefProcessId,
                                CefRefPtr<CefProcessMessage> message) override {
    NoteWebProcessMessage(message->GetName().ToString());
    return true;
  }

  // The zoom this page's site should show (its own level in the profile's
  // store, or the default page zoom), set when it differs from what
  // Chromium shows. Called on every main-frame commit and load end, and
  // when the default or a site's level changes.
  void ApplyZoom() {
    if (!browser_ || !profile_) return;
    const std::string host = HostOf(committed_url_);
    const double factor = host.empty() || !profile_->zoom_store()
                              ? core::ZoomStore::Clamp(g_display.default_zoom)
                              : profile_->zoom_store()->Level(host, g_display.default_zoom);
    const double level = core::ZoomStore::CefLevel(factor);
    CefRefPtr<CefBrowserHost> host_ptr = browser_->GetHost();
    if (std::fabs(host_ptr->GetZoomLevel() - level) <= 1e-3) return;
    host_ptr->SetZoomLevel(level);
    // CEF's zoom is Chromium's per-host zoom, which Chromium also writes to
    // its own preferences, and a preference cannot move Chromium's live
    // default (checked: "partition.default_zoom_level" changes nothing until
    // a relaunch). So every site Aureo shows at a default other than 100 %
    // would land in that list, a record of visited sites Clear Browsing Data
    // would not reach. Aureo's store is the only record: Chromium's list is
    // emptied after each change (private contexts keep theirs in memory).
    if (!private_) ClearChromiumHostZooms(browser_->GetHost()->GetRequestContext());
  }

  // CefDisplayHandler
  void OnAddressChange(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                       const CefString& url) override {
    if (!frame->IsMain()) {
      return;
    }
    committed_url_ = url.ToString();
    display_url_ = committed_url_;
    // A new document (not a jump within one): its icons are its own.
    const std::string document = committed_url_.substr(0, committed_url_.find('#'));
    if (document != icon_document_) {
      icon_document_ = document;
      icon_urls_.clear();
      icon_ready_ = false;
      icon_tried_.clear();
      icon_done_ = false;
      ClearBlockedPopups();
      if (media_audible_ || !players_.empty()) {
        players_.clear();
        media_audible_ = false;
        if (observer_) observer_->OnPageMedia();
      }
    }
    if (profile_) profile_->NoteOrigin(committed_url_);
    ApplyZoom();
    if (IsShowingWarning()) {
      display_url_ = warning_http_url_;
      // Aureo's "not secure" page shows under the http address (spec S5):
      // that is the tab's address, and what a relaunch tries again.
      warning_committed_ = true;
      if (observer_) {
        observer_->OnPageAddress(warning_http_url_, false);
      }
      return;
    }
    if (warning_committed_) {
      ClearWarning();  // the warning is no longer the page showing
    }
    const bool error_page = IsErrorPageUrl(committed_url_);
    if (error_page) {
      // The address box keeps the address that failed.
      const std::string failed = FailedUrl();
      if (!failed.empty()) display_url_ = failed;
    }
    if (observer_) {
      observer_->OnPageAddress(display_url_, error_page);
    }
  }
  // The Fullscreen API. Chromium has only told the page it is fullscreen;
  // the window makes that true.
  void OnFullscreenModeChange(CefRefPtr<CefBrowser>, bool fullscreen) override {
    fullscreen_ = fullscreen;
    platform::Log(std::string("page: fullscreen ") + (fullscreen ? "on" : "off"));
    if (observer_) observer_->OnPageFullscreen(fullscreen);
  }
  // The icons the page declares (link rel=icon), or Chromium's guess of
  // /favicon.ico. Private pages never fetch an icon.
  void OnFaviconURLChange(CefRefPtr<CefBrowser>, const std::vector<CefString>& urls) override {
    if (private_) return;
    icon_urls_.clear();
    for (const CefString& u : urls) icon_urls_.push_back(u.ToString());
    if (icon_ready_) RequestIcon();
  }
  void OnTitleChange(CefRefPtr<CefBrowser>, const CefString& title) override {
    title_ = title.ToString();
    if (observer_) {
      observer_->OnPageTitle(title_);
    }
  }

  // The link under the pointer. (Chromium reports the canonical address:
  // punycode host, percent-encoded path.)
  void OnStatusMessage(CefRefPtr<CefBrowser>, const CefString& value) override {
    if (observer_) observer_->OnPageLinkHover(value.ToString());
  }

  // CefLoadHandler
  void OnLoadingStateChange(CefRefPtr<CefBrowser>, bool loading, bool back,
                            bool forward) override {
    loading_ = loading;
    can_back_ = back;
    can_forward_ = forward;
    if (!loading) ApplyZoom();
    if (observer_) {
      observer_->OnPageLoading(loading, back, forward);
    }
  }
  void OnLoadError(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                   ErrorCode error_code, const CefString&,
                   const CefString& failed_url) override {
    // ERR_ABORTED: a navigation replaced by another (or a download).
    // ERR_UNKNOWN_URL_SCHEME: another app's link, which Aureo doesn't open.
    if (!frame->IsMain() || error_code == ERR_ABORTED ||
        error_code == ERR_UNKNOWN_URL_SCHEME) {
      return;
    }
    int code = error_code;
    std::string failed = failed_url.ToString();
    platform::Log("load: main-frame error " + std::to_string(code) +
                  " origin=" + Origin(failed));
    if (!skip_failed_.empty() && failed == skip_failed_) {
      // Going back from the warning passed the failed https attempt: keep
      // going back to the page before it.
      skip_failed_.clear();
      if (browser_ && browser_->CanGoBack()) {
        CefRefPtr<Client> self(this);
        PostUI([self] {
          if (self->browser_) self->browser_->GoBack();
        });
        return;
      }
    }
    if (attempt_ && SchemeOf(failed) == "https" &&
        HostOf(failed) == attempt_host_) {
      ShowInsecureWarning(frame, failed);
      return;
    }
    // Certificate errors are -200 … -299. Aureo's own page.
    bool cert = code <= -200 && code > -300;
    const bool asked = !certificate_host_.empty() && certificate_host_ == HostOf(failed);
    certificate_host_.clear();
    const bool needs = core::NeedsClientCertificate(code, asked);
    ShowError(frame, needs ? "clientcert" : cert ? "cert" : "net", code, failed);
  }

  // Aureo's error page in place of |failed|. The address stays here (the page
  // gets only its host): the address box shows it, and Reload and the page's
  // Try Again load it again. A few are kept, for errors further back in the
  // history.
  void ShowError(CefRefPtr<CefFrame> frame, const std::string& reason, int code,
                 const std::string& failed) {
    const std::string nonce = Nonce();
    errors_.push_back({nonce, failed});
    if (errors_.size() > 32) errors_.pop_front();
    frame->LoadURL(ErrorPageUrl(reason, code, HostOf(failed), nonce));
  }
  // The address the error page now showing stands for ("" for any other page).
  std::string FailedUrl() const {
    if (!IsErrorPageUrl(committed_url_)) return std::string();
    const std::string nonce = QueryParam(committed_url_, "n");
    for (const auto& [n, url] : errors_) {
      if (!nonce.empty() && n == nonce) return url;
    }
    return std::string();
  }
  // Reload or Try Again on the error page. The failed attempt is normally the
  // entry just before it, so going back tries it again without the history
  // growing with every try.
  void RetryFailed() {
    const std::string failed = FailedUrl();
    if (failed.empty() || !browser_) return;
    g_stats.error_retries++;
    platform::Log("load: trying again origin=" + Origin(failed));
    CefRefPtr<EntryList> list = new EntryList();
    browser_->GetHost()->GetNavigationEntries(list, false);
    const int before = list->current_ - 1;
    const bool back = before >= 0 && before < static_cast<int>(list->urls_.size()) &&
                      list->urls_[static_cast<size_t>(before)] == failed;
    NotePersonNavigation(failed);
    CefRefPtr<Client> self(this);
    PostUI([self, failed, back] {
      if (!self->browser_) return;
      if (back) {
        self->retrying_ = true;
        self->browser_->GoBack();
      } else {
        self->browser_->GetMainFrame()->LoadURL(failed);
      }
    });
  }

  void OnLoadEnd(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                 int http_status_code) override {
    if (frame->IsMain() && hold_post_ && post_stood_in_) {
      stand_in_loaded_ = true;  // not the site's page: nothing to record
      ResendPost();
      return;
    }
    if (frame->IsMain() && http_status_code > 0) skip_failed_.clear();
    // An answer over https: the attempt worked; nothing more to watch.
    if (frame->IsMain() && attempt_ && http_status_code > 0 &&
        SchemeOf(committed_url_) == "https" &&
        HostOf(committed_url_) == attempt_host_) {
      attempt_ = false;
    }
    // History: a real page finished (not an error, warning or aborted load).
    if (frame->IsMain() && http_status_code > 0 && observer_ &&
        !IsShowingWarning() && !IsErrorPageUrl(committed_url_)) {
      observer_->OnPageLoadFinished(committed_url_, title_);
      icon_ready_ = true;
      RequestIcon();
    }
  }

  // The site's icon (the Mac's FaviconStore.fetch): after a normal page has
  // loaded, its declared icons and then /favicon.ico, over https only (any
  // scheme the fixture server uses in test runs), through Chromium's favicon
  // download: no cookies sent or accepted, decoded in the page's own
  // renderer, at most 32 px. A redirect to another origin fails
  // (FaviconGuard). Once per page address.
  void RequestIcon() {
    if (private_ || !browser_ || !observer_ || committed_url_.empty() || icon_done_) {
      return;
    }
    const std::string page_scheme = SchemeOf(committed_url_);
    if (page_scheme != "https" && page_scheme != "http") return;
    std::vector<std::string> candidates;
    const bool test = platform::IsTestRun();
    auto allowed = [test](const std::string& url) {
      const std::string s = SchemeOf(url);
      return s == "https" || (test && s == "http");
    };
    for (const std::string& u : icon_urls_) {
      if (allowed(u) && candidates.size() < 3) candidates.push_back(u);
    }
    const std::string fallback = Origin(committed_url_) + "/favicon.ico";
    if (allowed(fallback) &&
        std::find(candidates.begin(), candidates.end(), fallback) == candidates.end()) {
      candidates.push_back(fallback);
    }
    // Only addresses not tried yet for this document: Chromium reports the
    // declared icons after the load ends, so /favicon.ico may go first.
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                    [this](const std::string& u) { return icon_tried_.count(u) > 0; }),
                     candidates.end());
    if (candidates.empty()) return;
    for (const std::string& u : candidates) icon_tried_.insert(u);
    FetchIcon(HostOf(committed_url_), committed_url_, std::move(candidates), 0);
  }
  void FetchIcon(const std::string& host, const std::string& page, std::vector<std::string> urls,
                 size_t index);
  // A fetched icon, if the page still shows the address it was fetched for.
  void DeliverIcon(const std::string& host, const std::string& page, std::string png) {
    if (!observer_ || page != committed_url_ || icon_done_) return;
    icon_done_ = true;
    g_stats.icons_fetched++;
    observer_->OnPageIcon(host, png);
  }

  // CefLifeSpanHandler
  bool OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int,
                     const CefString& target_url, const CefString&,
                     cef_window_open_disposition_t disposition,
                     bool user_gesture, const CefPopupFeatures& features,
                     CefWindowInfo&, CefRefPtr<CefClient>& client,
                     CefBrowserSettings&, CefRefPtr<CefDictionaryValue>&,
                     bool*) override {
    std::string url = target_url.ToString();
    // A sign-in pop-up (spec/peek.md, the Mac's behaviour): a user-gesture
    // window.open WITH window features (and only that) is a real pop-up
    // browser that keeps its opener, so "Sign in with Google" can post its
    // result back and call window.close(). It lives in the opener's storage
    // context (CEF gives a popup its opener's), gets its own Client (the
    // same navigation policy, identity override and blocking) and is shown
    // by the app in a small window (SetPopupHandler).
    if (user_gesture && disposition == CEF_WOD_NEW_POPUP && observer_ &&
        g_popup_handler && PopupUrlAllowed(url)) {
      CefRefPtr<Client> popup = new Client(nullptr, private_, builtin_blocking_);
      popup->profile_ = profile_;
      popup->profile_owner_ = profile_owner_;
      popup->popup_info_.width = features.widthSet ? features.width : 0;
      popup->popup_info_.height = features.heightSet ? features.height : 0;
      pending_popups_.push_back(popup);
      client = popup;
      platform::Log("popup: sign-in window opening origin=" + Origin(url) +
                    (private_ ? " private" : " normal"));
      return false;
    }
    const bool background = disposition == CEF_WOD_NEW_BACKGROUND_TAB;
    const bool site_allowed = !user_gesture && !url.empty() && url != "about:blank" &&
                              SchemeIsWeb(url) && popup_allowed_ &&
                              popup_allowed_(committed_url_);
    // Every other new page the person (or a site they allow pop-ups on) asks
    // for becomes a tab or a preview. Chromium makes its browser, as for a
    // sign-in window: only that keeps what a form sent, and gives the script
    // that called window.open the window it opened.
    if (observer_ && PopupUrlAllowed(url) &&
        (site_allowed || (user_gesture && OpensNewTab(disposition)))) {
      const PageObserver::NewPage as = observer_->OnPageWantsPage(
          url, !background, user_gesture, disposition == CEF_WOD_NEW_WINDOW);
      if (as != PageObserver::NewPage::kNone) {
        if (site_allowed) g_stats.popups_site_allowed++;
        CefRefPtr<Client> page = new Client(nullptr, private_, builtin_blocking_);
        page->profile_ = profile_;
        page->profile_owner_ = profile_owner_;
        page->open_as_ = as;
        page->open_url_ = url;
        if (!url.empty()) page->NotePersonNavigation(url);
        pending_popups_.push_back(page);
        client = page;
        platform::Log(std::string("popup: new ") +
                      (as == PageObserver::NewPage::kPreview ? "preview" : "tab") +
                      " origin=" + Origin(url) + (background ? " background" : " foreground"));
        return false;
      }
    }
    // The window can't take a page of this one's storage (a sign-in window, or
    // a favorite in a space with other logins): the address alone opens.
    // A clicked target=_blank link (CEF 158 reports it here as a foreground
    // tab with no way to tell it from a featureless window.open made inside a
    // click handler) and Shift-click get the Peek decision. window.open with
    // window features and every popup without a user gesture never preview.
    if (user_gesture && !url.empty() &&
        (disposition == CEF_WOD_NEW_WINDOW || disposition == CEF_WOD_NEW_FOREGROUND_TAB) &&
        observer_ && observer_->OnPageLinkClicked(url, disposition == CEF_WOD_NEW_WINDOW)) {
      return true;
    }
    if (user_gesture && OpensNewTab(disposition) && !url.empty()) {
      OpenInNewTab(url, !background);
    } else if (site_allowed) {
      // The person allowed pop-ups on this site (Settings ▸ Websites, or the
      // site panel): a tab, never a window.
      g_stats.popups_site_allowed++;
      OpenInNewTab(url, true);
    } else {
      g_stats.popups_blocked++;
      NoteBlockedPopup(url);
      platform::Log("popup: blocked origin=" + Origin(url) +
                    " gesture=" + (user_gesture ? "yes" : "no"));
    }
    return true;  // every other pop-up: never a separate pop-up browser
  }
  static bool SchemeIsWeb(const std::string& url) {
    const std::string scheme = SchemeOf(url);
    return scheme == "http" || scheme == "https";
  }
  // A pop-up with a real address is kept (at most 10) for the site panel to
  // open; a blank or non-web one is only counted (nothing to open later).
  void NoteBlockedPopup(const std::string& url) {
    if (!url.empty() && url != "about:blank" && SchemeIsWeb(url)) {
      blocked_popups_.push_back({core::NewUuid(), url});
      if (blocked_popups_.size() > 10) blocked_popups_.erase(blocked_popups_.begin());
    } else {
      blocked_blank_ = std::min(blocked_blank_ + 1, 10);
    }
    if (observer_) observer_->OnPagePopupsChanged(true);
  }
  std::string TakeBlocked(const std::string& id) {
    for (auto it = blocked_popups_.begin(); it != blocked_popups_.end(); ++it) {
      if (it->id == id) {
        std::string url = it->url;
        blocked_popups_.erase(it);
        if (observer_) observer_->OnPagePopupsChanged(false);
        return url;
      }
    }
    return std::string();
  }
  std::vector<std::string> TakeAllBlocked() {
    std::vector<std::string> urls;
    for (const BlockedPopup& b : blocked_popups_) urls.push_back(b.url);
    blocked_popups_.clear();
    blocked_blank_ = 0;
    if (observer_) observer_->OnPagePopupsChanged(false);
    return urls;
  }
  void ClearBlockedPopups() {
    if (blocked_popups_.empty() && blocked_blank_ == 0 &&
        location_ == LocationStatus::kNone) {
      return;
    }
    blocked_popups_.clear();
    blocked_blank_ = 0;
    location_ = LocationStatus::kNone;
    if (observer_) observer_->OnPagePopupsChanged(false);
  }
  // The page left or reloaded: its location answer is gone with it.
  void EndLocation() {
    if (browser_) ForgetStoredLocation(browser_->GetHost()->GetRequestContext(), "page left");
    if (location_ != LocationStatus::kNone) {
      location_ = LocationStatus::kNone;
      if (observer_) observer_->OnPagePopupsChanged(false);
    }
  }
  void OnLoadStart(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                   TransitionType) override {
    // A reload or a new document: the location question starts over.
    if (frame->IsMain()) {
      EndLocation();
      MediaDocumentReplaced();
      // The new document's title comes later, if it has one: until then the
      // page before must not lend it its own. (Going back, Chromium still
      // knows the entry's title and does not report it again.)
      CefRefPtr<CefNavigationEntry> entry =
          browser->GetHost()->GetVisibleNavigationEntry();
      title_ = entry && entry->IsValid() ? entry->GetTitle().ToString() : std::string();
    }
    ApplyYouTubeTweaks(frame);
  }
  void OnBeforePopupAborted(CefRefPtr<CefBrowser>, int) override {
    pending_popups_.clear();
  }
  // CefBrowserViewDelegate: the pop-up's own Client is its delegate.
  CefRefPtr<CefBrowserViewDelegate> GetDelegateForPopupBrowserView(
      CefRefPtr<CefBrowserView>, const CefBrowserSettings&,
      CefRefPtr<CefClient> client, bool is_devtools) override {
    delegated_popup_ = nullptr;
    if (!is_devtools) {
      for (const CefRefPtr<Client>& p : pending_popups_) {
        if (static_cast<CefClient*>(p.get()) == client.get()) {
          delegated_popup_ = p;  // OnPopupBrowserViewCreated follows at once
          return p;
        }
      }
    }
    return this;
  }
  // The pop-up exists: hand it to the app as a Page (the app puts its view
  // in a small window). Returning true says Aureo hosts the view.
  bool OnPopupBrowserViewCreated(CefRefPtr<CefBrowserView>,
                                 CefRefPtr<CefBrowserView> popup_view,
                                 bool is_devtools) override {
    // (CEF calls this right after GetDelegateForPopupBrowserView and before
    // the pop-up's OnAfterCreated, so the pop-up is the one just delegated.)
    CefRefPtr<Client> popup = std::move(delegated_popup_);
    delegated_popup_ = nullptr;
    if (is_devtools || !popup_view || !popup) return false;
    pending_popups_.erase(
        std::remove(pending_popups_.begin(), pending_popups_.end(), popup),
        pending_popups_.end());
    popup->view_ = popup_view;
    std::unique_ptr<Page> page(new Page());
    page->profile_ = popup->profile_owner_;
    page->client_ = popup;
    if (page->profile_) page->profile_->live_pages().insert(page.get());
    if (popup->open_as_ != PageObserver::NewPage::kNone) {
      if (observer_) observer_->OnPageOpened(std::move(page), popup->open_url_, popup->open_as_);
      return true;  // a page nobody took is closed as |page| goes
    }
    g_stats.popups_opened++;
    if (!g_popup_handler || !g_popup_handler(page, popup->popup_info_) || page) {
      platform::Log("popup: no window took the sign-in window; closing it");
    }
    return true;  // |page|, if still held here, closes the pop-up as it goes
  }
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    browser_ = browser;
    NoteBrowserCreated();
    // Location answers are never kept: whatever an earlier run (or a crash,
    // or the old always-deny code) left in this profile is emptied.
    ForgetStoredLocation(browser->GetHost()->GetRequestContext(), "browser created");
    devtools_ = browser->GetHost()->AddDevToolsMessageObserver(this);
    // Native lifecycle observations only. No evaluation, page binding or
    // page-controlled command. Retain media pages conservatively until closed.
    browser->GetHost()->ExecuteDevToolsMethod(1, "Media.enable", nullptr);
    browser->GetHost()->ExecuteDevToolsMethod(2, "WebAudio.enable", nullptr);
    // The web identity (engine/privacy/identity.h): fixed values, every tab.
    identity_ready_ = !privacy::ApplyIdentity(browser->GetHost(), 3);
  }
  bool DoClose(CefRefPtr<CefBrowser>) override {
    if (leave_cb_) {
      // Only the question was asked (ConfirmLeave): the page said yes and
      // stays alive until its tab or window really closes.
      if (leave_calling_) {
        leave_passed_ = true;  // ConfirmLeave answers when CEF returns
      } else {
        CefRefPtr<Client> self(this);
        PostUI([self, generation = leave_generation_] {
          if (generation == self->leave_generation_) self->FinishLeave(true);
        });
      }
      return true;
    }
    // The window is closing: Views closes the browser with it, but only while
    // the page's view is still in it (a preview's has been taken out).
    const bool in_window = view_ && view_->GetParentView();
    if (window_closing_ && in_window) return false;
    if (!closing_single_ && !window_closing_) {
      // The page closed itself (window.close()). Its window closes the tab,
      // preview or mini window; a sign-in window goes with its page.
      return observer_ && observer_->OnPageClosesItself();
    }
    // One page closing on its own: take its view out of the window, which
    // destroys the browser (then OnBeforeClose).
    CefRefPtr<Client> self(this);
    PostUI([self] {
      if (self->view_) {
        CefRefPtr<CefView> parent = self->view_->GetParentView();
        if (parent && parent->AsPanel()) {
          parent->AsPanel()->RemoveChildView(self->view_);
        }
        self->view_ = nullptr;
      }
    });
    return true;
  }
  // ---- may the page go? (Page::ConfirmLeave) ------------------------------------
  // CEF's own close does the asking: CloseBrowser(false) runs the page's
  // beforeunload handler, then either OnBeforeUnloadDialog (something is
  // unsaved) or DoClose (it may go). DoClose keeps the browser alive while
  // only the question was asked.
  void ConfirmLeave(std::function<void(bool)> done, bool quiet) {
    if (!browser_ || closed_ || closing_single_ || window_closing_) {
      done(true);
      return;
    }
    if (leave_cb_) {
      if (quiet) {
        done(false);
        return;
      }
      // Asked again (Ctrl+W twice): the newest caller gets the answer.
      std::function<void(bool)> old = std::exchange(leave_cb_, std::move(done));
      leave_quiet_ = false;
      if (!leave_native_) {
        old(false);
        return;
      }
      // Chromium's own dialog doesn't say when it is cancelled, so the page
      // is asked again (nothing happens while the dialog is still open).
      ++leave_generation_;
      leave_passed_ = false;
      old(false);
      AskToLeave();
      return;
    }
    // After a Cancel, Chromium needs a moment to put its closing state back;
    // a new close before that would be ignored.
    const int64_t wait = leave_refused_ms_ + 400 - NowMs();
    if (leave_refused_ms_ > 0 && wait > 0) {
      CefRefPtr<Client> self(this);
      PostUI([self, done = std::move(done), quiet] { self->ConfirmLeave(done, quiet); }, wait);
      return;
    }
    leave_cb_ = std::move(done);
    leave_quiet_ = quiet;
    leave_passed_ = leave_asking_ = false;
    ++leave_generation_;
    AskToLeave();
  }
  void AskToLeave() {
    if (!browser_) return;
    leave_calling_ = true;
    browser_->GetHost()->CloseBrowser(false);
    leave_calling_ = false;
    if (leave_passed_) {
      FinishLeave(true);
    } else if (leave_cb_) {
      WatchLeave();
    }
  }
  // A page that never answers doesn't keep its tab open.
  void WatchLeave() {
    CefRefPtr<Client> self(this);
    PostUI(
        [self, generation = leave_generation_] {
          if (generation != self->leave_generation_ || self->leave_asking_) return;
          platform::Log("page: no answer about closing; going ahead");
          self->FinishLeave(true);
        },
        5000);
  }
  void FinishLeave(bool ok) {
    if (!leave_cb_) return;
    std::function<void(bool)> done = std::exchange(leave_cb_, nullptr);
    ++leave_generation_;
    leave_quiet_ = leave_passed_ = leave_asking_ = leave_native_ = false;
    if (!ok) leave_refused_ms_ = NowMs();
    done(ok);
  }
  // The person answered the page's "Leave site?" (or it went unanswered).
  void LeaveAnswered(bool leave) {
    if (!leave_cb_) return;  // the page's own navigation asked, not a close
    leave_asking_ = false;
    if (leave) WatchLeave();  // DoClose follows
    else FinishLeave(false);
  }

  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
    DropAsk("page closed");
    FinishLeave(true);
    ForgetStoredLocation(browser->GetHost()->GetRequestContext(), "page closed");
    browser_ = nullptr;
    devtools_ = nullptr;
    view_ = nullptr;
    closed_ = true;
    pending_.clear();
    NoteBrowserClosed();
    CefRefPtr<Client> self(this);
    PostUI([self] {
      if (self->observer_) {
        self->observer_->OnPageClosed();
      }
    });
  }

  // CefRequestHandler: the navigation policy (engine.h). Returning true
  // cancels the navigation; a replacement is loaded on the next UI turn.
  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request, bool user_gesture,
                      bool is_redirect) override {
    if (!frame->IsMain()) {
      return false;
    }
    const std::string url = request->GetURL().ToString();
    // The identity override (privacy::ApplyIdentity) is sent when the browser
    // is created, but a DevTools call is asynchronous: hold the first
    // navigation until it has been answered, so the page's first request and
    // its first document already carry the fixed identity (found by
    // BIRCH_TEST=identity: without this, a new tab's script sometimes saw the
    // real client-hint values). The held address is loaded again at once.
    if (!identity_ready_) {
      if (request->GetMethod().ToString() != "POST") {
        held_url_ = url;
        return true;
      }
      // A form sent to a new tab: loading its address again would lose what
      // was sent. Chromium answers no DevTools call while a navigation waits,
      // so an empty page stands in for this one (PostStandIn); once the
      // override is there, Chromium sends the form (ResendPost).
      hold_post_ = true;
    } else if (!unsendable_form_.empty() && url == unsendable_form_ &&
               request->GetMethod().ToString() == "POST" &&
               ((request->GetTransitionType() & TT_FORWARD_BACK_FLAG) != 0 ||
                (request->GetTransitionType() & TT_SOURCE_MASK) == TT_RELOAD)) {
      hold_post_ = true;  // Reload, or back to it: the same explanation
    } else {
      hold_post_ = false;  // another navigation took over
      post_unsendable_ = false;
    }
    const std::string scheme = SchemeOf(url);
    const int transition = request->GetTransitionType();
    const bool back_forward = (transition & TT_FORWARD_BACK_FLAG) != 0;
    const int source = transition & TT_SOURCE_MASK;
    const bool get = request->GetMethod().ToString() == "GET";
    NoteNavigation(url, user_gesture, source, is_redirect);
    MediaNavigationStarts();
    PrepareScriptRule(browser->GetHost()->GetRequestContext(), HostOf(url));

    // 0. Aureo's warning page's own two actions. Web pages can't navigate to
    //    aureo:// at all (display-isolated); these are honoured only while
    //    that exact warning is the page showing.
    if (scheme == "aureo" && HostOf(url) == "insecure" &&
        PathOf(url) != "/" && !PathOf(url).empty()) {
      InsecureAction(PathOf(url), QueryParam(url, "n"));
      return true;
    }
    // ... and the error page's Try Again, by the same rule.
    if (scheme == "aureo" && HostOf(url) == "error" && PathOf(url) != "/" &&
        !PathOf(url).empty()) {
      const std::string nonce = QueryParam(url, "n");
      if (PathOf(url) == "/retry" && !nonce.empty() && !FailedUrl().empty() &&
          nonce == QueryParam(committed_url_, "n")) {
        RetryFailed();
      } else {
        g_stats.error_actions_refused++;
        platform::Log("load: error page action refused");
      }
      return true;
    }
    // An extension's own page (uBOL's settings) is opened by Aureo only: a
    // web page's link, script or redirect to chrome-extension:// is refused.
    {
      const bool browser_initiated = back_forward || source == TT_EXPLICIT ||
                                     source == TT_RELOAD || source == TT_AUTO_BOOKMARK;
      if (!core::ExtensionNavigationAllowed(frame->GetURL().ToString(), url,
                                            browser_initiated && !is_redirect)) {
        platform::Log("nav: blocked page-started navigation to an extension address");
        return true;
      }
    }
    // 1. Main-frame data: is never loaded (S12).
    if (scheme == "data") {
      g_stats.data_navigations_blocked++;
      platform::Log("nav: blocked main-frame data: address");
      return true;
    }
    // Peek (spec/peek.md): a clicked link the window turns into a preview
    // is cancelled here, before HTTPS-first or cleaning; the preview page
    // runs the whole policy itself when it loads the address.
    if (user_gesture && !is_redirect && !back_forward && get &&
        source == TT_LINK && observer_ && observer_->OnPageLinkClicked(url, false)) {
      platform::Log("peek: link click taken by the window origin=" + Origin(url));
      return true;
    }
    // Back/forward from the warning onto the failed https attempt: carry on
    // past it instead of showing the warning (or an error) again.
    if (back_forward && warning_committed_ && IsShowingWarning() &&
        !warning_failed_url_.empty() && url == warning_failed_url_) {
      skip_failed_ = url;
    }
    // The same from Aureo's error page, unless this is Try Again.
    if (!std::exchange(retrying_, false) && back_forward && url == FailedUrl()) {
      skip_failed_ = url;
    }
    const std::string host = HostOf(url);
    // 2. HTTPS-first (S5).
    if (scheme == "http" && get) {
      if (attempt_ && is_redirect && host == attempt_host_) {
        // https sent us straight back to http on the same host.
        platform::Log("https-first: redirected back origin=" + Origin(url));
        ShowInsecureWarning(frame, std::string());
        return true;
      }
      const bool http_allowed =
          private_ ? (profile_ && profile_->IsPrivateHttpAllowed(host))
                   : (AllowedHttpHosts().count(host) > 0);
      if (g_policy.https_first && !http_allowed) {
        if (std::optional<std::string> up = core::HttpsUpgrade(url)) {
          std::string target = *up;
          if (g_policy.strip_tracking_parameters) {
            if (auto cleaned = core::CleanTrackingParameters(target)) {
              target = *cleaned;
              g_stats.tracking_urls_cleaned++;
            }
          }
          attempt_ = true;
          attempt_host_ = host;
          attempt_http_url_ = url;
          g_stats.https_upgrades++;
          platform::Log("https-first: upgrade origin=" + Origin(url));
          Replace(target);
          return true;
        }
      }
    }
    if (attempt_ && !(scheme == "https" && host == attempt_host_)) {
      attempt_ = false;  // a different navigation took over
    }
    // 3. Tracking parameters, for links, typed addresses and redirects.
    if (g_policy.strip_tracking_parameters && get && !back_forward &&
        source != TT_FORM_SUBMIT && source != TT_RELOAD) {
      if (std::optional<std::string> cleaned =
              core::CleanTrackingParameters(url)) {
        g_stats.tracking_urls_cleaned++;
        platform::Log("nav: removed tracking parameters origin=" + Origin(url));
        Replace(*cleaned);
        return true;
      }
    }
    return false;
  }
  // Private and separate-login pages: Aureo's built-in block list (uBOL
  // runs only in the normal profile).
  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>, bool,
      bool, const CefString&, bool&) override;
  bool OnOpenURLFromTab(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                        const CefString& target_url,
                        cef_window_open_disposition_t disposition,
                        bool user_gesture) override {
    if (!OpensNewTab(disposition)) {
      return false;  // normal navigation in this tab
    }
    // Shift-click (new window) and a plain target=_blank link click (a new
    // foreground tab; Chromium opens such links without an opener, so they
    // arrive here, while window.open goes through OnBeforePopup and never
    // previews) get the same Peek decision as any link.
    if (user_gesture && (disposition == CEF_WOD_NEW_WINDOW ||
                         disposition == CEF_WOD_NEW_FOREGROUND_TAB) &&
        observer_ &&
        observer_->OnPageLinkClicked(target_url.ToString(),
                                     disposition == CEF_WOD_NEW_WINDOW)) {
      return true;
    }
    if (user_gesture) {
      OpenInNewTab(target_url.ToString(),
                   disposition != CEF_WOD_NEW_BACKGROUND_TAB);
    }
    return true;
  }
  bool OnCertificateError(CefRefPtr<CefBrowser>, cef_errorcode_t cert_error,
                          const CefString& request_url, CefRefPtr<CefSSLInfo>,
                          CefRefPtr<CefCallback>) override {
    // Never continue past a bad certificate: returning false cancels the
    // request, and OnLoadError shows Aureo's error page.
    g_stats.certificate_errors++;
    platform::Log("tls: certificate error " + std::to_string(cert_error) +
                  " origin=" + Origin(request_url.ToString()) +
                  " decision=cancel");
    return false;
  }
  // The site asks who this is (often answered by a smartcard). Chromium still
  // answers as before; this only lets OnLoadError explain a refusal.
  bool OnSelectClientCertificate(CefRefPtr<CefBrowser>, bool is_proxy, const CefString& host, int,
                                 const X509CertificateList& certificates,
                                 CefRefPtr<CefSelectClientCertificateCallback>) override {
    if (!is_proxy) certificate_host_ = host.ToString();
    platform::Log("tls: a site asked for a client certificate; choices=" +
                  std::to_string(certificates.size()));
    return false;
  }
  void OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
                                 TerminationStatus status, int error_code,
                                 const CefString&) override {
    platform::Log("crash: renderer terminated status=" +
                  std::to_string(status) + " code=" +
                  std::to_string(error_code));
    players_.clear();
    audio_contexts_.clear();
    media_audible_ = false;
    if (!window_closing_ && !closing_single_) {
      // As the Mac: the first two crashes within a minute load the page
      // again; a page that keeps crashing gets the error page.
      const auto now = std::chrono::steady_clock::now();
      std::erase_if(crashes_, [now](auto at) { return now - at >= std::chrono::minutes(1); });
      crashes_.push_back(now);
      // A page a form was sent to is never sent again unasked.
      CefRefPtr<CefNavigationEntry> entry = browser->GetHost()->GetVisibleNavigationEntry();
      const bool posted = entry && entry->IsValid() && entry->HasPostData();
      if (crashes_.size() <= 2 && !committed_url_.empty() && !posted) {
        g_stats.crash_reloads++;
        platform::Log("crash: reloading the page");
        CefRefPtr<Client> self(this);
        PostUI([self] {
          if (self->browser_ && !self->closed_) self->browser_->Reload();
        });
      } else {
        crashes_.clear();
        ShowError(browser->GetMainFrame(), "crash", status, display_url_);
      }
    }
    fullscreen_ = false;
    LeaveAnswered(true);  // nothing left to lose
    if (observer_) {
      observer_->OnPageMedia();
      observer_->OnPageCrashed();
    }
  }

  // A website's own sign-in (HTTP Basic, Digest, NTLM). IO thread: the
  // question is raised on the UI thread. A proxy's is refused, as on the Mac.
  bool GetAuthCredentials(CefRefPtr<CefBrowser>, const CefString& origin_url,
                          bool is_proxy, const CefString& host, int,
                          const CefString& realm, const CefString& scheme,
                          CefRefPtr<CefAuthCallback> callback) override {
    if (is_proxy) return false;
    CefRefPtr<Client> self(this);
    const bool secure = SchemeOf(origin_url.ToString()) == "https";
    PostUI([self, secure, host = host.ToString(), realm = realm.ToString(),
            scheme = scheme.ToString(), callback] {
      self->SignInAsked(host, realm, scheme, secure, callback);
    });
    return true;
  }
  // The Mac's rules (Web.swift, didReceive challenge): only the site the page
  // is from may ask (a picture or frame from elsewhere could phish), three
  // tries, and a plain warning when the password would travel unencrypted.
  // Name and password go to Chromium's memory for this storage context and
  // nowhere else. Cancel shows the site's own "not signed in" page.
  void SignInAsked(std::string host, const std::string& realm, std::string scheme,
                   bool secure, CefRefPtr<CefAuthCallback> callback) {
    for (std::string* s : {&host, &scheme}) {
      for (char& c : *s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    auto bare = [](const std::string& h) {
      return h.size() > 2 && h.front() == '[' ? h.substr(1, h.size() - 2) : h;
    };
    const std::string going = nav_urls_.empty() ? std::string() : HostOf(nav_urls_.back());
    const bool own = !host.empty() && (bare(host) == bare(HostOf(committed_url_)) ||
                                       bare(host) == bare(going));
    const std::string key = host + "|" + realm;
    if (key != signin_key_) signin_tries_ = 0;
    signin_key_ = key;
    const char* why = scheme != "basic" && scheme != "digest" && scheme != "ntlm" ? "kind of sign-in"
                      : !own                ? "not the page's site"
                      : signin_tries_ >= 3  ? "three tries"
                      : !browser_ || Hidden() ? "hidden page"
                                              : nullptr;
    if (!why) {
      PendingAsk ask;
      ask.request.kind = core::asks::Kind::kSignIn;
      ask.request.site = host;
      ask.request.message = core::asks::Shorten(realm, 200);
      ask.request.what = secure ? "secure" : "plain";
      ask.request.dialog = signin_tries_ > 0 ? "again" : "";
      ask.auth_cb = callback;
      if (RaisePermission(std::move(ask))) {
        g_stats.signins_asked++;
        return;
      }
      why = "nowhere to ask";
    }
    g_stats.signins_refused++;
    platform::Log(std::string("signin: refused (") + why + ")");
    callback->Cancel();
  }

  // CefContextMenuHandler: rows for the link, picture or selected text under
  // the pointer, above CEF's own (Back, Forward, Copy, spelling, …), which all
  // stay. The Mac's wording. What a row acts on is kept here, from Chromium's
  // own parameters.
  enum MenuRow {
    kMenuOpenLink = MENU_ID_USER_FIRST,
    kMenuCopyLink,
    kMenuDownloadLink,
    kMenuOpenImage,
    kMenuDownloadImage,
    kMenuCopyImageLink,
    kMenuSearch,
  };
  void OnBeforeContextMenu(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                           CefRefPtr<CefContextMenuParams> params,
                           CefRefPtr<CefMenuModel> model) override {
    menu_link_ = params->GetLinkUrl().ToString();
    menu_image_ = params->GetMediaType() == CM_MEDIATYPE_IMAGE
                      ? params->GetSourceUrl().ToString()
                      : std::string();
    menu_text_ = core::asks::Shorten(params->GetSelectionText().ToString(), 1000);
    // The dictionary is a file: a private window adds no words to it.
    if (private_) model->Remove(MENU_ID_ADD_TO_DICTIONARY);
    const bool can_copy = observer_ && observer_->PageCanCopy();
    std::vector<std::pair<int, std::string>> rows;
    if (SchemeIsWeb(menu_link_)) {
      rows.push_back({kMenuOpenLink, "Open Link in New Tab"});
      if (can_copy) rows.push_back({kMenuCopyLink, "Copy Link"});
      rows.push_back({kMenuDownloadLink, "Download Linked File"});
    } else if (const std::string s = SchemeOf(menu_link_); can_copy && (s == "mailto" || s == "tel")) {
      rows.push_back({kMenuCopyLink, "Copy Link"});
    }
    if (SchemeIsWeb(menu_image_)) {
      if (!rows.empty()) rows.push_back({0, ""});
      rows.push_back({kMenuOpenImage, "Open Image in New Tab"});
      rows.push_back({kMenuDownloadImage, "Download Image"});
      if (can_copy) rows.push_back({kMenuCopyImageLink, "Copy Image Address"});
    }
    const std::string engine = observer_ ? observer_->PageSearchName() : std::string();
    if (std::string shown = OneLine(menu_text_); !shown.empty() && !engine.empty() && !params->IsEditable()) {
      const std::string cut = core::asks::Shorten(shown, 32);
      if (cut.size() < shown.size()) shown = cut + "\xE2\x80\xA6";
      if (!rows.empty()) rows.push_back({0, ""});
      rows.push_back({kMenuSearch, "Search " + engine + " for \xE2\x80\x9C" + shown + "\xE2\x80\x9D"});
    }
    size_t at = 0;
    for (const auto& [id, label] : rows) {
      // '&' marks a menu's shortcut letter; doubled, it is itself.
      std::string text;
      for (char c : label) text += c == '&' ? std::string("&&") : std::string(1, c);
      if (id == 0) model->InsertSeparatorAt(at++);
      else model->InsertItemAt(at++, id, text);
    }
    if (!rows.empty() && model->GetCount() > at) model->InsertSeparatorAt(at);
  }
  bool OnContextMenuCommand(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                            CefRefPtr<CefContextMenuParams>, int id, EventFlags) override {
    switch (id) {
      case kMenuOpenLink:
      case kMenuOpenImage:
        // In front, as the Mac's; in a private window its own new tab.
        OpenInNewTab(id == kMenuOpenLink ? menu_link_ : menu_image_, true);
        return true;
      case kMenuCopyLink:
      case kMenuCopyImageLink:
        if (observer_) observer_->OnPageCopyLink(id == kMenuCopyLink ? menu_link_ : menu_image_);
        return true;
      case kMenuDownloadLink:
      case kMenuDownloadImage:
        DownloadFromMenu(id == kMenuDownloadLink ? menu_link_ : menu_image_);
        return true;
      case kMenuSearch:
        if (observer_) observer_->OnPageSearch(OneLine(menu_text_));
        return true;
      default:
        return false;  // CEF's own rows
    }
  }
  // Test runs: the menu is recorded and never drawn (a native menu would hold
  // the UI thread), except with BIRCH_SHOW_MENU, for a screenshot.
  bool RunContextMenu(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                      CefRefPtr<CefContextMenuParams>, CefRefPtr<CefMenuModel> model,
                      CefRefPtr<CefRunContextMenuCallback> callback) override {
    if (!platform::IsTestRun()) return false;
    menu_rows_.clear();
    for (size_t i = 0; i < model->GetCount(); ++i) {
      if (model->GetTypeAt(i) == MENUITEMTYPE_SEPARATOR) continue;
      menu_rows_.push_back({model->GetCommandIdAt(i), model->GetLabelAt(i).ToString()});
    }
    if (platform::EnvOn("BIRCH_SHOW_MENU")) return false;
    menu_callback_ = callback;
    return true;
  }
  void OnContextMenuDismissed(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>) override {
    menu_callback_ = nullptr;
  }
  // |text| on one line, runs of spaces as one.
  static std::string OneLine(const std::string& text) {
    std::string out;
    for (char c : text) {
      const bool space = c == ' ' || c == '\n';
      if (!space) out += c;
      else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
  }
  // "Download Linked File" / "Download Image": the person asked, so there is
  // no question (DownloadStarting). HTTPS-first holds here too: an http
  // address is fetched over https unless its host was allowed over http.
  void DownloadFromMenu(const std::string& url) {
    if (!browser_ || !SchemeIsWeb(url)) return;
    std::string target = url;
    const std::string host = HostOf(url);
    const bool allowed = private_ ? (profile_ && profile_->IsPrivateHttpAllowed(host))
                                  : AllowedHttpHosts().count(host) > 0;
    if (SchemeOf(url) == "http" && g_policy.https_first && !allowed) {
      if (std::optional<std::string> up = core::HttpsUpgrade(url)) target = *up;
    }
    menu_downloads_.push_back(target);
    if (menu_downloads_.size() > 16) menu_downloads_.pop_front();
    platform::Log("download: chosen from the menu origin=" + Origin(target));
    browser_->GetHost()->StartDownload(target);
  }

  // CefDownloadHandler
  bool CanDownload(CefRefPtr<CefBrowser>, const CefString& url,
                   const CefString&) override {
    platform::Log("download: allowed origin=" + Origin(url.ToString()));
    return true;
  }
  bool OnBeforeDownload(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefDownloadItem> item,
                        const CefString& suggested_name,
                        CefRefPtr<CefBeforeDownloadCallback> callback) override {
    return DownloadStarting(browser, item, suggested_name, callback);
  }
  void OnDownloadUpdated(CefRefPtr<CefBrowser>, CefRefPtr<CefDownloadItem> item,
                         CefRefPtr<CefDownloadItemCallback> cancel) override {
    HandleDownloadUpdated(private_, item, cancel);
  }

  // CefPermissionHandler (spec S3). Camera, microphone and location are asked
  // in the sidebar's card (core/asks.h kPermission), with the Mac's wording;
  // nothing is granted without the person's yes. Notifications, screen
  // capture and every other type stay refused without a question. A tab that
  // isn't on screen, a page that isn't http(s) and a full queue refuse too.
  bool OnRequestMediaAccessPermission(
      CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
      const CefString& requesting_origin, uint32_t requested_permissions,
      CefRefPtr<CefMediaAccessCallback> callback) override {
    const bool camera = requested_permissions & CEF_MEDIA_PERMISSION_DEVICE_VIDEO_CAPTURE;
    const bool microphone = requested_permissions & CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE;
    if (camera) g_stats.camera_requests++;
    if (microphone) g_stats.microphone_requests++;
    constexpr uint32_t kCapture = CEF_MEDIA_PERMISSION_DEVICE_VIDEO_CAPTURE |
                                  CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE;
    const std::string asker = WebOrigin(requesting_origin.ToString());
    const std::string what = core::asks::MediaWhat(camera, microphone);
    const std::string top = AskSite();
    const std::string site = HostOf(requesting_origin.ToString());
    auto refuse = [&](const char* why) {
      platform::Log("perm: media request origin=" + Origin(requesting_origin.ToString()) +
                    " bits=" + std::to_string(requested_permissions) +
                    " decision=deny (" + why + ")");
      callback->Cancel();
      return true;
    };
    if (what.empty() || (requested_permissions & ~kCapture)) return refuse("not just camera/microphone");
    if (asker.empty() || top.empty() || site.empty()) return refuse("no web origin");
    const std::string key = core::asks::MediaKey(asker, top, what);
    if (!private_) {
      const int known = g_grants.Media(key);
      if (known >= 0) {
        platform::Log("perm: media request origin=" + asker + " what=" + what +
                      " decision=" + (known ? "allow" : "deny") + " (remembered until quit)");
        if (known) {
          g_stats.permissions_granted++;
          callback->Continue(requested_permissions);
        } else {
          callback->Cancel();
        }
        return true;
      }
    }
    if (Hidden()) return refuse("hidden page");
    PendingAsk ask;
    ask.request.kind = core::asks::Kind::kPermission;
    ask.request.what = what;
    ask.request.site = site;
    ask.request.top = top == site ? std::string() : top;
    ask.media_cb = callback;
    ask.media_bits = requested_permissions;
    ask.media_key = key;
    if (!RaisePermission(std::move(ask))) return refuse("nowhere to ask");
    return true;
  }
  bool OnShowPermissionPrompt(
      CefRefPtr<CefBrowser>, uint64_t prompt_id,
      const CefString& requesting_origin, uint32_t requested_permissions,
      CefRefPtr<CefPermissionPromptCallback> callback) override {
    uint32_t known = CEF_PERMISSION_TYPE_CAMERA_STREAM |
                     CEF_PERMISSION_TYPE_MIC_STREAM |
                     CEF_PERMISSION_TYPE_GEOLOCATION |
                     CEF_PERMISSION_TYPE_NOTIFICATIONS |
                     CEF_PERMISSION_TYPE_PROTECTED_MEDIA_IDENTIFIER;
    if (requested_permissions & CEF_PERMISSION_TYPE_CAMERA_STREAM) {
      g_stats.camera_requests++;
    }
    if (requested_permissions & CEF_PERMISSION_TYPE_MIC_STREAM) {
      g_stats.microphone_requests++;
    }
    if (requested_permissions & CEF_PERMISSION_TYPE_GEOLOCATION) {
      g_stats.location_requests++;
    }
    if (requested_permissions & CEF_PERMISSION_TYPE_NOTIFICATIONS) {
      g_stats.notification_requests++;
    }
    if (requested_permissions & ~known) {
      g_stats.other_permission_requests++;
    }
    const std::string names = PermissionNames(requested_permissions);
    if (requested_permissions == CEF_PERMISSION_TYPE_GEOLOCATION) {
      const std::string asker = WebOrigin(requesting_origin.ToString());
      const std::string site = HostOf(requesting_origin.ToString());
      const std::string top = AskSite();
      if (!LocationAsksEnabled() || asker.empty() || site.empty() || top.empty() || Hidden()) {
        platform::Log("perm: prompt id=" + std::to_string(prompt_id) + " origin=" +
                      Origin(requesting_origin.ToString()) + " types=" + names +
                      " decision=deny (" +
                      (!LocationAsksEnabled() ? "location is not available yet"
                       : Hidden() ? "hidden page" : "no web origin") + ")");
        DenyLocation(callback);
        return true;
      }
      PendingAsk ask;
      ask.request.kind = core::asks::Kind::kPermission;
      ask.request.what = "location";
      ask.request.site = site;
      ask.request.top = top == site ? std::string() : top;
      ask.location_cbs.push_back(callback);
      ask.location_origin = asker;
      platform::Log("perm: prompt id=" + std::to_string(prompt_id) + " origin=" +
                    asker + " types=" + names + " asking");
      if (!RaisePermission(std::move(ask))) {
        platform::Log("perm: location refused, nowhere to ask");
        DenyLocation(callback);
      }
      return true;
    }
    if (requested_permissions == CEF_PERMISSION_TYPE_PROTECTED_MEDIA_IDENTIFIER) {
      const bool allow =
          media::DrmEnabled() && !Hidden() &&
          !WebOrigin(requesting_origin.ToString()).empty();
      platform::Log("perm: prompt id=" + std::to_string(prompt_id) + " origin=" +
                    Origin(requesting_origin.ToString()) + " types=" + names +
                    " decision=" + (allow ? "allow" : "deny"));
      callback->Continue(allow ? CEF_PERMISSION_RESULT_ACCEPT
                               : CEF_PERMISSION_RESULT_DENY);
      return true;
    }
    // Notifications and everything else: refused, never asked, never stored
    // as a grant.
    platform::Log("perm: prompt id=" + std::to_string(prompt_id) +
                  " origin=" + Origin(requesting_origin.ToString()) +
                  " types=" + names + " decision=deny");
    callback->Continue(CEF_PERMISSION_RESULT_DENY);
    return true;
  }

  // CefJSDialogHandler: a page that isn't on screen gets Cancel at once
  // (alert returns, confirm false, prompt null), never a dialog (S14). On
  // screen, alert/confirm/prompt are Aureo's own card in the sidebar (CEF's
  // dialogs can't carry "Don't let this page show more dialogs", which the
  // card offers from a page's second dialog on, until it navigates, as on
  // the Mac). A silenced page's dialogs return Cancel at once too.
  bool OnJSDialog(CefRefPtr<CefBrowser>, const CefString& origin_url,
                  JSDialogType type, const CefString& message,
                  const CefString& default_prompt_text,
                  CefRefPtr<CefJSDialogCallback> callback,
                  bool& suppress_message) override {
    if (!view_ || !view_->IsDrawn()) {
      g_stats.hidden_dialogs_cancelled++;
      platform::Log("dialog: cancelled from a hidden page origin=" +
                    Origin(origin_url.ToString()));
      suppress_message = true;
      return false;
    }
    if (silenced_) {
      g_stats.dialogs_silenced++;
      platform::Log("dialog: cancelled, page silenced origin=" +
                    Origin(origin_url.ToString()));
      suppress_message = true;
      return false;
    }
    dialog_count_++;
    g_stats.dialogs_shown++;
    PendingAsk ask;
    ask.request.kind = core::asks::Kind::kDialog;
    ask.request.dialog = type == JSDIALOGTYPE_ALERT     ? "alert"
                         : type == JSDIALOGTYPE_CONFIRM ? "confirm"
                                                        : "prompt";
    ask.request.message = core::asks::Shorten(message.ToString(), 600);
    ask.request.default_text =
        core::asks::Shorten(default_prompt_text.ToString(), 200);
    ask.request.can_silence = dialog_count_ >= 2;
    ask.dialog_cb = callback;
    if (!RaiseAsk(std::move(ask))) {
      callback->Continue(false, CefString());  // nowhere to show it: Cancel
    }
    return true;
  }
  // "Leave site?": the page has something unsaved, and it is being closed,
  // reloaded or left. The card in the sidebar, like every page dialog; a
  // window without a sidebar (mini, sign-in, preview) gets Chromium's own.
  bool OnBeforeUnloadDialog(CefRefPtr<CefBrowser>, const CefString&, bool is_reload,
                            CefRefPtr<CefJSDialogCallback> callback) override {
    if (closing_single_) {
      callback->Continue(true, CefString());  // its tab is gone already
      return true;
    }
    if (leave_cb_ && leave_quiet_) {
      platform::Log("page: has unsaved changes; stays awake");
      callback->Continue(false, CefString());
      CefRefPtr<Client> self(this);
      PostUI([self, generation = leave_generation_] {
        if (generation == self->leave_generation_) self->FinishLeave(false);
      });
      return true;
    }
    if (!leave_cb_ && Hidden()) {
      g_stats.hidden_dialogs_cancelled++;  // S14: Cancel, so it stays
      callback->Continue(false, CefString());
      return true;
    }
    leave_asking_ = static_cast<bool>(leave_cb_);
    g_stats.leave_asked++;
    DropAsk("the page is being left");
    PendingAsk ask;
    ask.request.kind = core::asks::Kind::kDialog;
    ask.request.dialog = is_reload ? "reload" : "leave";
    ask.dialog_cb = callback;
    if (observer_ && TryRaise(ask)) return true;
    leave_native_ = leave_asking_;
    return false;
  }
  // Navigation cancels dialogs; the card goes with them.
  void OnResetDialogState(CefRefPtr<CefBrowser>) override {
    if (ask_ && ask_->request.kind == core::asks::Kind::kDialog) {
      ask_->dialog_cb = nullptr;  // CEF has already dropped it
      DropAsk("dialog reset");
    }
  }

  void OnMediaAccessChange(CefRefPtr<CefBrowser>, bool video, bool audio) override {
    capturing_ = video || audio;
  }
  void OnDevToolsEvent(CefRefPtr<CefBrowser>, const CefString& method,
                       const void* params, size_t params_size) override {
    auto name = method.ToString();
    if ((name == "Media.playerEventsAdded" || name == "Media.playerPropertiesChanged") && params &&
        params_size <= 256 * 1024) {
      NoteMediaEvent(name, std::string(static_cast<const char*>(params), params_size));
    }
    if ((name == "WebAudio.contextCreated" || name == "WebAudio.contextWillBeDestroyed") && params) {
      NoteAudioContext(name, std::string(static_cast<const char*>(params), params_size));
    }
  }
  // A page's live WebAudio contexts. Whether one is audible isn't known, so
  // any live context keeps the tab awake.
  void NoteAudioContext(const std::string& method, const std::string& text) {
    core::Json params;
    if (!core::ParseJson(text, &params) || !params.is_object()) return;
    if (method == "WebAudio.contextCreated") {
      if (!params.contains("context") || !params["context"].is_object()) return;
      params = core::Json(params["context"]);
    }
    if (!params.contains("contextId") || !params["contextId"].is_string()) return;
    const std::string id = params["contextId"].get<std::string>().substr(0, 64);
    if (method == "WebAudio.contextCreated") {
      audio_contexts_.insert(id);
    } else {
      audio_contexts_.erase(id);
    }
  }
  // Leaving a document can end its renderer before Chromium reports its media
  // gone. What was there when the navigation began is forgotten once the next
  // document commits; the new document's own reports may already be in.
  void MediaNavigationStarts() {
    leaving_media_ = audio_contexts_;
    for (const auto& [id, player] : players_) leaving_media_.insert(id);
  }
  void MediaDocumentReplaced() {
    const MediaFacts before = Facts();
    for (const std::string& id : leaving_media_) {
      audio_contexts_.erase(id);
      players_.erase(id);
    }
    leaving_media_.clear();
    const MediaFacts after = Facts();
    if (observer_ && (after.playing != before.playing || after.players != before.players)) {
      observer_->OnPageMedia();
    }
  }
  // Playing media (muted too, spec/tab-lifecycle.md) or a live audio context.
  bool HoldsMedia() const {
    for (const auto& [id, player] : players_) if (player.playing) return true;
    return !audio_contexts_.empty();
  }
  // The media player's facts from Chromium's media log (JSON from the
  // renderer, so read defensively: only event and property names). A player
  // with an audio track that plays makes this tab a media source.
  void NoteMediaEvent(const std::string& method, const std::string& text) {
    core::Json params;
    if (!core::ParseJson(text, &params) || !params.is_object() || !params.contains("playerId") ||
        !params["playerId"].is_string()) {
      return;
    }
    const std::string id = params["playerId"].get<std::string>().substr(0, 64);
    const MediaFacts before = Facts();
    if (method == "Media.playerPropertiesChanged" && params.contains("properties") &&
        params["properties"].is_array()) {
      for (const core::Json& p : params["properties"]) {
        if (p.is_object() && p.value("name", std::string()) == "kAudioTracks" && p.contains("value") &&
            p["value"].is_string()) {
          const std::string v = p["value"].get<std::string>();
          players_[id].audio = v != "[]" && !v.empty();
        }
      }
    } else if (method == "Media.playerEventsAdded" && params.contains("events") && params["events"].is_array()) {
      for (const core::Json& e : params["events"]) {
        if (!e.is_object() || !e.contains("value") || !e["value"].is_string()) continue;
        core::Json value;
        if (!core::ParseJson(e["value"].get<std::string>(), &value) || !value.is_object()) continue;
        const std::string event = value.value("event", std::string());
        if (event == "kPlay") players_[id].playing = true;
        else if (event == "kPause" || event == "kEnded") players_[id].playing = false;
        else if (event == "kWebMediaPlayerDestroyed") players_.erase(id);
      }
    }
    if (players_.size() > 64) players_.erase(players_.begin());
    for (const auto& [pid, p] : players_) if (p.audio && p.playing) media_audible_ = true;
    const MediaFacts after = Facts();
    if ((after.playing != before.playing || after.audible != before.audible || after.players != before.players) &&
        observer_) {
      observer_->OnPageMedia();
    }
  }
  struct MediaFacts { bool audible = false, playing = false; size_t players = 0; };
  MediaFacts Facts() const {
    MediaFacts f;
    f.audible = media_audible_;
    f.players = players_.size();
    for (const auto& [pid, p] : players_) if (p.audio && p.playing) f.playing = true;
    return f;
  }
  void NoteMediaMuted() { if (observer_) observer_->OnPageMedia(); }
  // Production calls: the fixed media subscriptions above, the identity
  // override (privacy::ApplyIdentity), sending a held form (ResendPost) and Page::ClearOriginStorage
  // (Aureo-chosen origin, clearing data).
  // Arbitrary protocol calls below remain restricted to scratch-profile tests.
  void OnDevToolsMethodResult(CefRefPtr<CefBrowser>, int message_id,
                              bool success, const void* result,
                              size_t result_size) override {
    if (message_id == 1) { media_monitor_ = success; return; }
    if (message_id == 2) { audio_monitor_ = success; return; }
    if (message_id == 4) {  // ResendPost
      if (!success) platform::Log("nav: the held form could not be sent");
      return;
    }
    if (message_id == 3) {  // privacy::ApplyIdentity
      if (!success) platform::Log("identity: override FAILED");
      identity_ready_ = true;
      if (!held_url_.empty()) {  // the navigation held back in OnBeforeBrowse
        std::string url = std::move(held_url_);
        held_url_.clear();
        hold_post_ = false;
        Replace(url);
      }
      ResendPost();
      return;
    }
    auto it = pending_.find(message_id);
    if (it == pending_.end()) {
      return;
    }
    DevToolsCallback cb = std::move(it->second);
    pending_.erase(it);
    std::string json(static_cast<const char*>(result), result_size);
    cb(success, json);
  }

  // CefBrowserViewDelegate
  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }
  ChromeToolbarType GetChromeToolbarType(CefRefPtr<CefBrowserView>) override {
    return CEF_CTT_NONE;
  }
  // The page's view took the keyboard focus (a click in one pane of a split).
  void OnFocus(CefRefPtr<CefView>) override {
    if (observer_) observer_->OnPageFocused();
  }
  void OnBrowserCreated(CefRefPtr<CefBrowserView> view,
                        CefRefPtr<CefBrowser>) override {
    // Aureo's shortcuts (Ctrl+T, Ctrl+W, Ctrl+L, …) win over the page's.
    view->SetPreferAccelerators(true);
  }

  // ---- questions for the person (core/asks.h) ----------------------------------------
  // At most one at a time per page. The engine keeps what the answer will
  // act on (CEF's callbacks, the address to open, the download's name); the
  // card only ever shows the site, the scheme or the file name.
  struct PendingAsk {
    core::asks::Request request;
    std::string url;  // kOpenApp: the address to open if allowed (internal)
    uint32_t download_id = 0;
    std::string download_name;
    CefRefPtr<CefBeforeDownloadCallback> download_cb;
    CefRefPtr<CefJSDialogCallback> dialog_cb;
    // kPermission: what each answer acts on (never leaves the engine).
    CefRefPtr<CefMediaAccessCallback> media_cb;
    uint32_t media_bits = 0;
    std::string media_key;
    std::vector<CefRefPtr<CefPermissionPromptCallback>> location_cbs;
    std::string location_origin;
    CefRefPtr<CefAuthCallback> auth_cb;  // kSignIn
  };

  // The real host of the page showing (http/https only), "" otherwise.
  std::string AskSite() const {
    std::string scheme = SchemeOf(committed_url_);
    return scheme == "http" || scheme == "https" ? HostOf(committed_url_)
                                                  : std::string();
  }
  bool Hidden() const { return !view_ || !view_->IsDrawn(); }

  bool RaiseAsk(PendingAsk ask) {
    if (ask_ || !observer_) {
      platform::Log("asks: refused, another question is open");
      return false;
    }
    return TryRaise(ask);
  }
  bool TryRaise(PendingAsk& ask) {
    ask.request.id = core::NewUuid();
    if (ask.request.site.empty()) ask.request.site = AskSite();
    ask.request.remembers = !private_;
    ask_ = ask;
    g_stats.asks_raised++;
    platform::Log("asks: raised kind=" + KindName(ask_->request.kind) +
                  " site=" + ask_->request.site +
                  (ask_->request.scheme.empty()
                       ? std::string()
                       : " scheme=" + ask_->request.scheme) +
                  (private_ ? " private" : " normal"));
    if (!observer_->OnPageAsk(ask_->request)) {
      ask_.reset();
      platform::Log("asks: refused, nowhere to show it");
      return false;
    }
    return true;
  }
  // The question goes away unanswered: what it held is refused.
  void DropAsk(const char* why) {
    // Questions waiting behind the open one go with it, refused.
    while (!queued_.empty()) {
      PendingAsk waiting = std::move(queued_.front());
      queued_.pop_front();
      platform::Log(std::string("asks: queued question refused (") + why + ")");
      ResolvePermission(waiting, false);
    }
    if (!ask_) {
      return;
    }
    PendingAsk a = std::move(*ask_);
    ask_.reset();
    g_stats.asks_expired++;
    if (a.request.kind == core::asks::Kind::kDownload) {
      g_stats.downloads_blocked++;
    }
    platform::Log(std::string("asks: expired (") + why +
                  ") kind=" + KindName(a.request.kind));
    if (a.dialog_cb) {
      a.dialog_cb->Continue(false, CefString());
    }
    if (a.request.kind == core::asks::Kind::kPermission ||
        a.request.kind == core::asks::Kind::kSignIn) {
      ResolvePermission(a, false);  // no answer is a no
    }
    // a download's callback is dropped unexecuted: CEF cancels the download.
    if (observer_) {
      observer_->OnPageAskEnded(a.request.id);
    }
    if (IsLeave(a.request)) LeaveAnswered(false);
  }
  static bool IsLeave(const core::asks::Request& r) {
    return r.kind == core::asks::Kind::kDialog && (r.dialog == "leave" || r.dialog == "reload");
  }
  bool Answer(const std::string& id, bool allow, bool silence,
              const std::string& text, const std::string& password) {
    if (!ask_ || ask_->request.id != id) {
      g_stats.asks_bad_id++;
      platform::Log("asks: answer for a question this page isn't showing refused");
      return false;
    }
    PendingAsk a = std::move(*ask_);
    ask_.reset();
    g_stats.asks_answered++;
    const std::string site = a.request.site;
    platform::Log("asks: answered kind=" + KindName(a.request.kind) +
                  " allow=" + (allow ? "yes" : "no") + " site=" + site);
    switch (a.request.kind) {
      case core::asks::Kind::kOpenApp:
        if (!allow) {
          g_stats.apps_refused++;
          break;
        }
        if (!private_) g_grants.AllowApp(site, a.request.scheme);
        OpenApproved(a.url);
        break;
      case core::asks::Kind::kDownload:
        if (!allow) {
          g_stats.downloads_blocked++;
          break;  // the unexecuted callback cancels it
        }
        if (!private_) g_grants.AllowDownload(site);
        ContinueDownload(private_, a.download_id, a.download_name,
                         a.download_cb);
        NoteDownload(a.download_id, a.download_name);
        break;
      case core::asks::Kind::kPermission:
        if (!private_ && !a.media_key.empty()) {
          g_grants.RememberMedia(a.media_key, allow);  // until Aureo quits
        }
        ResolvePermission(a, allow);
        break;
      case core::asks::Kind::kDialog:
        if (silence && a.request.can_silence) {
          silenced_ = true;
          platform::Log("dialog: page silenced until it navigates");
        }
        if (a.dialog_cb) {
          a.dialog_cb->Continue(allow, allow ? CefString(text) : CefString());
        }
        if (IsLeave(a.request)) LeaveAnswered(allow);
        break;
      case core::asks::Kind::kSignIn:
        if (allow && a.auth_cb) {
          signin_tries_++;
          a.auth_cb->Continue(text, password);
          a.auth_cb = nullptr;
        } else {
          signin_tries_ = 0;
          ResolvePermission(a, false);
        }
        break;
      case core::asks::Kind::kClose:
        break;  // the window's own question, never a page's
    }
    RaiseQueued();
    return true;
  }

  // ---- camera, microphone, location (spec S3) ------------------------------
  // A permission question goes to the card like any other; one that arrives
  // while another is open waits behind it (at most three), and a location
  // question from the origin already being asked about joins it, as the Mac's.
  bool RaisePermission(PendingAsk ask) {
    if (!observer_) return false;
    if (ask_) {
      if (ask_->request.kind == core::asks::Kind::kPermission &&
          ask_->request.what == "location" && ask.request.what == "location" &&
          ask_->location_origin == ask.location_origin) {
        for (auto& cb : ask.location_cbs) ask_->location_cbs.push_back(cb);
        return true;
      }
      if (queued_.size() >= 3) {
        platform::Log("asks: refused, too many questions waiting");
        return false;
      }
      queued_.push_back(std::move(ask));
      return true;
    }
    return TryRaise(ask);
  }
  void RaiseQueued() {
    while (!ask_ && !queued_.empty()) {
      PendingAsk next = std::move(queued_.front());
      queued_.pop_front();
      if (!TryRaise(next)) ResolvePermission(next, false);
    }
  }
  void DenyLocation(CefRefPtr<CefPermissionPromptCallback> callback) {
    // An explicit refusal, not a dismissal: repeated dismissals make Chromium
    // block a site on its own. What Chromium stores for it is emptied.
    callback->Continue(CEF_PERMISSION_RESULT_DENY);
    NoteLocation(false);
    ForgetLocationSoon();
  }
  // The answer reaches Chromium's callbacks; |allow| false is also what a
  // question that went away unanswered gets.
  void ResolvePermission(PendingAsk& a, bool allow) {
    if (a.auth_cb) {
      a.auth_cb->Cancel();  // a sign-in that got no name and password
      a.auth_cb = nullptr;
    }
    if (a.media_cb) {
      if (allow) {
        g_stats.permissions_granted++;
        a.media_cb->Continue(a.media_bits);
      } else {
        a.media_cb->Cancel();
      }
      a.media_cb = nullptr;
    }
    if (!a.location_cbs.empty()) {
      for (auto& cb : a.location_cbs) {
        cb->Continue(allow ? CEF_PERMISSION_RESULT_ACCEPT : CEF_PERMISSION_RESULT_DENY);
      }
      if (allow) g_stats.permissions_granted++;
      a.location_cbs.clear();
      NoteLocation(allow);
      // A no leaves nothing to keep, so what Chromium stored is emptied now.
      // A yes must stay stored while the page uses it (emptying it at once
      // revokes the grant and the page gets PERMISSION_DENIED); it is emptied
      // when the page reloads, leaves, is switched away from or closes
      // (EndLocation), and at the next start.
      if (!allow) {
        ForgetLocationSoon();
      } else {
        ++location_generation_;
      }
    }
  }
  void NoteLocation(bool allowed) {
    location_ = allowed ? LocationStatus::kAllowed : LocationStatus::kDenied;
    if (observer_) observer_->OnPagePopupsChanged(false);
  }
  // Chromium saves a prompt's Accept or Deny for the site; the Mac keeps
  // nothing, so the saved rules are emptied right after, again shortly (in
  // case the write came later) and when the page goes.
  void ForgetLocationSoon() {
    CefRefPtr<Client> self(this);
    const int generation = ++location_generation_;
    for (int delay : {0, 300, 1500}) {
      PostUI(
          [self, generation] {
            // A later answer (a yes, which must stay stored while the page
            // uses it) cancels the wipes an earlier no scheduled.
            if (self->browser_ && generation == self->location_generation_) {
              ForgetStoredLocation(self->browser_->GetHost()->GetRequestContext(), "after a no");
            }
          },
          delay);
    }
  }

  // A navigation the person made (a link click, a typed or loaded address,
  // Aureo's own Load): downloads it starts and quiet schemes rely on it.
  void NoteNavigation(const std::string& url, bool gesture, int source,
                      bool redirect) {
    if (!replay_url_.empty() && url == replay_url_) {
      replay_url_.clear();  // Aureo re-issuing an approved navigation
      return;
    }
    // A page that navigates may show dialogs again. An attempt to open
    // another app isn't a navigation: it must not undo "silenced".
    const std::string scheme = SchemeOf(url);
    if (scheme == "http" || scheme == "https" || scheme == "aureo") {
      dialog_count_ = 0;
      silenced_ = false;
      if (!redirect) signin_tries_ = 0;
    }
    if (redirect && !nav_urls_.empty()) {
      nav_urls_.push_back(url);  // same navigation, same person
    } else {
      nav_urls_.assign(1, url);
      nav_person_ = gesture || source == TT_EXPLICIT;
      nav_ms_ = NowMs();
    }
    if (scheme != "http" && scheme != "https") {
      platform::Log("asks: navigation to " + scheme +
                    ": gesture=" + (gesture ? "yes" : "no") +
                    " source=" + std::to_string(source));
    }
    if (ask_) {
      DropAsk("navigation");
    }
  }
  void NotePersonNavigation(const std::string& url) {
    nav_urls_.assign(1, url);
    nav_person_ = true;
    nav_ms_ = NowMs();
  }
  bool NavigationWasPersons(const std::vector<std::string>& urls) const {
    if (!nav_person_ || NowMs() - nav_ms_ > 15000) {
      return false;
    }
    for (const std::string& u : urls) {
      for (const std::string& n : nav_urls_) {
        if (!u.empty() && u == n) return true;
      }
    }
    return false;
  }

  // CEF has no "was this download clicked" flag. The signal Aureo has: the
  // download is the very navigation the person made (a link click with a
  // user gesture, or an address they typed or opened) within 15 s. A click
  // on <a download> or a blob: link starts no navigation, so it counts as
  // page-started and asks once per site (the safe side).
  // The window learns a download of this page is going ahead (its icon flies).
  void NoteDownload(uint32_t id, const std::string& name) {
    if (observer_) observer_->OnPageDownloadStarted(id, name);
  }

  bool DownloadStarting(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefDownloadItem> item,
                        const CefString& suggested_name,
                        CefRefPtr<CefBeforeDownloadCallback> callback) {
    const std::string site = AskSite();
    const std::vector<std::string> urls = {item->GetURL().ToString(),
                                           item->GetOriginalUrl().ToString()};
    bool from_menu = false;
    for (auto it = menu_downloads_.begin(); it != menu_downloads_.end() && !from_menu;) {
      from_menu = *it == urls[0] || *it == urls[1];
      it = from_menu ? menu_downloads_.erase(it) : it + 1;
    }
    if (from_menu || NavigationWasPersons(urls)) {
      g_stats.downloads_allowed_unasked++;
      const bool handled = HandleBeforeDownload(browser, private_, item,
                                                suggested_name, callback);
      NoteDownload(item->GetId(), suggested_name.ToString());
      return handled;
    }
    if (!site.empty() && !private_ && g_grants.HasDownload(site)) {
      g_stats.downloads_allowed_unasked++;
      platform::Log("asks: download allowed, site was allowed earlier");
      const bool handled = HandleBeforeDownload(browser, private_, item,
                                                suggested_name, callback);
      NoteDownload(item->GetId(), suggested_name.ToString());
      return handled;
    }
    if (Hidden() || site.empty()) {
      // A tab that isn't on screen never gets to ask.
      g_stats.downloads_blocked++;
      platform::Log(std::string("asks: download blocked (") +
                    (Hidden() ? "hidden page" : "no site") + ")");
      return true;  // callback dropped unexecuted: CEF cancels the download
    }
    PendingAsk ask;
    ask.request.kind = core::asks::Kind::kDownload;
    // The name the file will be saved under, so what is agreed to is what
    // arrives: its type shows, and nothing can disguise it.
    ask.request.file_name = core::ShortenFileName(
        core::SafeFileName(suggested_name.ToString()), 120);
    ask.download_id = item->GetId();
    ask.download_name = suggested_name.ToString();
    ask.download_cb = callback;
    if (RaiseAsk(std::move(ask))) {
      g_stats.downloads_asked++;
    } else {
      g_stats.downloads_blocked++;
    }
    return true;
  }

  // Another app (S11): CEF reports the unknown-scheme navigation on its IO
  // thread; the answer is always "no" there. This (UI thread) decides, and
  // if the person said yes it re-issues the navigation with a one-shot
  // permit, which CEF's callback then honours. Never in frames, hidden pages
  // or private windows' memory.
  void ExternalRequest(const std::string& url, bool main_frame) {
    const std::string scheme = SchemeOf(url);
    const std::string site = AskSite();
    if (!main_frame || !core::asks::ValidScheme(scheme) || site.empty() ||
        !browser_) {
      g_stats.apps_refused++;
      platform::Log("asks: other app refused (frame or no site) scheme=" +
                    scheme);
      return;
    }
    if (Hidden()) {
      g_stats.apps_refused++;
      platform::Log("asks: other app refused (hidden page) site=" + site +
                    " scheme=" + scheme);
      return;
    }
    const bool clicked =
        core::asks::QuietWhenClicked(scheme) && NavigationWasPersons({url});
    nav_urls_.clear();  // one use
    if (clicked) {
      platform::Log("asks: clicked " + scheme + " link opens without asking");
      OpenApproved(url);
      return;
    }
    if (!private_ && g_grants.HasApp(site, scheme)) {
      platform::Log("asks: other app allowed, site was allowed earlier");
      OpenApproved(url);
      return;
    }
    PendingAsk ask;
    ask.request.kind = core::asks::Kind::kOpenApp;
    ask.request.scheme = scheme;
    ask.url = url;
    if (!RaiseAsk(std::move(ask))) {
      g_stats.apps_refused++;
    }
  }
  void OpenApproved(const std::string& url) {
    if (!browser_) {
      return;
    }
    const int id = browser_->GetIdentifier();
    {
      std::lock_guard<std::mutex> lock(g_permit_mutex);
      g_permit.browser_id = id;
      g_permit.url = url;
    }
    replay_url_ = url;
    PostUI(
        [url, id] {
          std::lock_guard<std::mutex> lock(g_permit_mutex);
          if (g_permit.browser_id == id && g_permit.url == url) {
            g_permit = OpenPermit();
          }
        },
        3000);
    browser_->GetMainFrame()->LoadURL(url);
  }

  // State read by Page.
  std::function<void(const Page::FindResult&)> find_listener_;
  CefRefPtr<CefBrowserView> view_;
  CefRefPtr<CefBrowser> browser_;
  CefRefPtr<CefRegistration> devtools_;
  std::string committed_url_, display_url_, title_;
  bool capturing_ = false, media_monitor_ = false, audio_monitor_ = false;
  struct MediaPlayerFacts { bool audio = false, playing = false; };
  std::map<std::string, MediaPlayerFacts> players_;
  std::set<std::string> audio_contexts_, leaving_media_;
  std::vector<std::chrono::steady_clock::time_point> crashes_;  // within the last minute
  bool media_audible_ = false;  // a player with sound played in this document
  bool loading_ = false, can_back_ = false, can_forward_ = false;
  bool closing_single_ = false, window_closing_ = false, closed_ = false;
  std::map<int, DevToolsCallback> pending_;
  int next_message_id_ = 1000;
  // privacy::ApplyIdentity answered (or could not be sent); until then the
  // first navigation is held in |held_url_|.
  bool identity_ready_ = false;
  std::string held_url_;
  // ... except a form's POST: an empty page stands in for its answer (these
  // two are read and set on the IO thread as well). Nothing has reached the
  // site while |post_stood_in_| is true.
  std::atomic<bool> hold_post_{false};
  std::atomic<bool> post_stood_in_{false};
  bool stand_in_loaded_ = false;
  // A form with a file its page made is not sent at all (LosesFile), nor by
  // Reload or by going back to its address later.
  std::atomic<bool> post_unsendable_{false};
  std::string unsendable_form_;
  // Chromium's reload of the entry the stand-in left sends the form as the
  // page that opened it did: the same data, Origin and cookies. DevTools'
  // reload, because CEF's asks first whether to send a form again, and this
  // one was never sent.
  void ResendPost() {
    if (!hold_post_ || !identity_ready_ || !stand_in_loaded_ || closed_) return;
    if (post_unsendable_) {
      unsendable_form_ = committed_url_;
      platform::Log("nav: a form with a file its page made was not sent to a new tab");
      return;
    }
    hold_post_ = false;
    PostUI([self = CefRefPtr<Client>(this)] {
      if (self->closed_ || !self->browser_ || !self->post_stood_in_.exchange(false)) return;
      platform::Log("nav: sending the form held for the identity override");
      self->browser_->GetHost()->ExecuteDevToolsMethod(4, "Page.reload", nullptr);
    });
  }
  // Sign-in pop-ups this page opened that have not been handed over yet; the
  // size a pop-up asked for; the storage context the page lives in.
  std::vector<CefRefPtr<Client>> pending_popups_;
  CefRefPtr<Client> delegated_popup_;
  PopupInfo popup_info_;
  PageObserver::NewPage open_as_ = PageObserver::NewPage::kNone;  // kNone: a sign-in window
  std::string open_url_;
  std::shared_ptr<Profile> profile_owner_;
  bool fullscreen_ = false;
  // ConfirmLeave: who waits for the answer; set while CloseBrowser runs, when
  // DoClose came inside it, while a dialog is open, when the answer was given
  // up on (a late DoClose is then still only the question's).
  std::function<void(bool)> leave_cb_;
  bool leave_quiet_ = false, leave_calling_ = false, leave_passed_ = false;
  bool leave_asking_ = false;
  bool leave_native_ = false;  // asked by Chromium's dialog, not a card
  bool leave_forced_ = false;  // TryCloseForWindow has closed the page
  int leave_generation_ = 0;
  int64_t leave_refused_ms_ = 0;
  // The last right-click menu (test runs read and choose its rows).
  std::vector<std::pair<int, std::string>> menu_rows_;
  CefRefPtr<CefRunContextMenuCallback> menu_callback_;

 private:
  // HTTPS-first state for this page. An attempt: an http address was
  // replaced by its https form and is loading. A warning: Aureo's page for
  // |warning_host_| with a fresh |warning_nonce_|; its actions count only
  // while the committed address is that warning.
  bool attempt_ = false;
  std::string attempt_host_, attempt_http_url_;
  std::string warning_nonce_, warning_host_, warning_http_url_;
  std::string certificate_host_;  // asked who this is during this load
  std::string warning_url_, warning_failed_url_, skip_failed_;
  bool warning_committed_ = false;

  bool IsShowingWarning() const {
    return !warning_nonce_.empty() && SchemeOf(committed_url_) == "aureo" &&
           HostOf(committed_url_) == "insecure" &&
           QueryParam(committed_url_, "n") == warning_nonce_;
  }
  static std::string Nonce() {
    std::string nonce;
    for (char c : core::NewUuid()) {
      if (c != '-') nonce += static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return nonce;
  }
  void ClearWarning() {
    warning_nonce_.clear();
    warning_host_.clear();
    warning_http_url_.clear();
    warning_url_.clear();
    warning_failed_url_.clear();
    warning_committed_ = false;
  }
  // Loads |url| in place of a cancelled navigation.
  void Replace(const std::string& url) {
    CefRefPtr<Client> self(this);
    PostUI([self, url] {
      if (self->browser_) self->browser_->GetMainFrame()->LoadURL(url);
    });
  }
  // |failed_url|: the https attempt's address when its error page took a
  // place in the back/forward list ("" after a redirect back).
  void ShowInsecureWarning(CefRefPtr<CefFrame>, const std::string& failed_url) {
    warning_nonce_ = Nonce();
    warning_host_ = attempt_host_;
    warning_http_url_ = attempt_http_url_;
    warning_failed_url_ = failed_url;
    warning_committed_ = false;
    warning_url_ = InsecurePageUrl(warning_host_, warning_nonce_);
    attempt_ = false;
    g_stats.insecure_warnings++;
    platform::Log("https-first: warning origin=" + Origin(warning_http_url_));
    Replace(warning_url_);
  }
  void InsecureAction(const std::string& path, const std::string& nonce) {
    if (!IsShowingWarning() || nonce != warning_nonce_ ||
        (path != "/continue" && path != "/back")) {
      g_stats.insecure_actions_refused++;
      platform::Log("https-first: warning action refused");
      return;
    }
    if (path == "/continue") {
      if (private_) {
        if (profile_) profile_->AllowPrivateHttp(warning_host_);
      } else {
        AllowedHttpHosts().insert(warning_host_);
      }
      g_stats.insecure_continues++;
      platform::Log("https-first: continue allowed origin=" +
                    Origin(warning_http_url_));
      std::string url = warning_http_url_;
      ClearWarning();
      Replace(url);
      return;
    }
    // Go Back: to the page before the attempt. If the failed attempt is
    // the only entry behind the warning there is nowhere to go.
    if (!browser_ || !browser_->CanGoBack()) {
      return;
    }
    CefRefPtr<EntryList> list = new EntryList();
    browser_->GetHost()->GetNavigationEntries(list, false);
    int cur = list->current_;
    if (!warning_failed_url_.empty() && cur == 1 && !list->urls_.empty() &&
        list->urls_[0] == warning_failed_url_) {
      platform::Log("https-first: nothing to go back to");
      return;
    }
    CefRefPtr<Client> self(this);
    PostUI([self] {
      if (self->browser_) self->browser_->GoBack();
    });
  }

  void OpenInNewTab(const std::string& url, bool foreground) {
    if (!core::ExtensionNavigationAllowed(committed_url_, url, false)) {
      platform::Log("popup: blocked new tab for an extension address");
      return;
    }
    platform::Log("popup: new tab origin=" + Origin(url) +
                  (foreground ? " foreground" : " background"));
    CefRefPtr<Client> self(this);
    PostUI([self, url, foreground] {
      if (self->observer_) {
        self->observer_->OnPageWantsNewTab(url, foreground);
      }
    });
  }

  static std::string KindName(core::asks::Kind k) {
    return k == core::asks::Kind::kOpenApp       ? "app"
           : k == core::asks::Kind::kDownload    ? "download"
           : k == core::asks::Kind::kPermission  ? "permission"
           : k == core::asks::Kind::kSignIn      ? "signin"
           : k == core::asks::Kind::kClose       ? "close"
                                                 : "dialog";
  }
  std::optional<PendingAsk> ask_;
  std::deque<PendingAsk> queued_;  // permission questions waiting behind ask_
  // The latest main-frame navigation's addresses (a redirect chain), whether
  // a person made it, and when; the address Aureo is re-issuing after a yes.
  std::vector<std::string> nav_urls_;
  bool nav_person_ = false;
  int64_t nav_ms_ = 0;
  std::string replay_url_;
  // JavaScript dialogs this page has shown since it last navigated, and
  // whether the person silenced it.
  int dialog_count_ = 0;
  bool silenced_ = false;
  // Recent error pages: nonce and the address that failed; Try Again is
  // under way. Website sign-ins: host and realm last asked for, and how many
  // names and passwords were sent to it. What the right-click menu is about,
  // and the downloads chosen from it that have not started yet.
  std::deque<std::pair<std::string, std::string>> errors_;
  bool retrying_ = false;
  std::string signin_key_;
  int signin_tries_ = 0;
  std::string menu_link_, menu_image_, menu_text_;
  std::deque<std::string> menu_downloads_;

  // The site icon (RequestIcon): candidates from the page, whether a real
  // page has finished loading, and the address already asked for.
  std::vector<std::string> icon_urls_;
  bool icon_ready_ = false;
  bool icon_done_ = false;
  std::string icon_document_;
  std::set<std::string> icon_tried_;

  // Blocked pop-ups and the location line (the site panel).
 public:
  std::vector<BlockedPopup> blocked_popups_;
  int blocked_blank_ = 0;
  LocationStatus location_ = LocationStatus::kNone;
  int location_generation_ = 0;
  std::function<bool(const std::string&)> popup_allowed_;
 private:

  PageObserver* observer_;
  bool private_;
  bool builtin_blocking_;
 public:
  Profile* profile_ = nullptr;  // outlives the page (Page holds it)
  IMPLEMENT_REFCOUNTING(Client);
};

// ---- requests ------------------------------------------------------------------------------

namespace {

// One icon download: on failure, the next candidate.
class IconDownload : public CefDownloadImageCallback {
 public:
  IconDownload(CefRefPtr<Page::Client> client, std::string host, std::string page,
               std::vector<std::string> urls, size_t index)
      : client_(client), host_(std::move(host)), page_(std::move(page)),
        urls_(std::move(urls)), index_(index) {}
  void OnDownloadImageFinished(const CefString& image_url, int status, CefRefPtr<CefImage> image) override {
    std::string png;
    if (status == 200 && image && !image->IsEmpty()) {
      int w = 0, h = 0;
      CefRefPtr<CefBinaryValue> bytes = image->GetAsPNG(2.0f, true, w, h);
      if (bytes && bytes->GetSize() > 0 && bytes->GetSize() <= 64 * 1024 && w > 0 && h > 0) {
        png.resize(bytes->GetSize());
        bytes->GetData(png.data(), png.size(), 0);
      }
    }
    // Origins only (no paths) in the log, as everywhere else.
    platform::Log("favicons: download " + std::string(png.empty() ? "failed" : "ok") +
                  " status=" + std::to_string(status) + " from=" + Origin(image_url.ToString()));
    if (png.empty()) {
      client_->FetchIcon(host_, page_, urls_, index_ + 1);
      return;
    }
    client_->DeliverIcon(host_, page_, std::move(png));
  }
 private:
  CefRefPtr<Page::Client> client_;
  std::string host_, page_;
  std::vector<std::string> urls_;
  size_t index_;
  IMPLEMENT_REFCOUNTING(IconDownload);
};

// Favicon requests may follow redirects only within the origin they started
// on; a leg to any other origin is cancelled, so the icon download fails.
// CEF asks for a handler again on each leg, so the starting origin is kept by
// the request's identifier (the same on every leg). IO thread.
std::mutex g_icon_mutex;
std::map<uint64_t, std::string> g_icon_origins;

class FaviconGuard : public CefResourceRequestHandler {
 public:
  explicit FaviconGuard(CefRefPtr<CefResourceRequestHandler> inner) : inner_(inner) {}
  cef_return_value_t OnBeforeResourceLoad(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                                          CefRefPtr<CefRequest> request,
                                          CefRefPtr<CefCallback> callback) override {
    const std::string origin = Origin(request->GetURL().ToString());
    {
      std::lock_guard<std::mutex> lock(g_icon_mutex);
      auto [it, first] = g_icon_origins.emplace(request->GetIdentifier(), origin);
      if (!first && it->second != origin) {
        PostUI([] { g_stats.icon_redirects_refused++; });
        return RV_CANCEL;
      }
      if (g_icon_origins.size() > 256) g_icon_origins.erase(g_icon_origins.begin());
    }
    return inner_ ? inner_->OnBeforeResourceLoad(browser, frame, request, callback) : RV_CONTINUE;
  }
  void OnResourceLoadComplete(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request,
                              CefRefPtr<CefResponse>, URLRequestStatus, int64_t) override {
    std::lock_guard<std::mutex> lock(g_icon_mutex);
    g_icon_origins.erase(request->GetIdentifier());
  }

 private:
  CefRefPtr<CefResourceRequestHandler> inner_;
  IMPLEMENT_REFCOUNTING(FaviconGuard);
};

// Answers a form's POST to a new tab with an empty page, without asking the
// site, until the identity override is in place (Page::Client::ResendPost).
class PostStandIn : public CefResourceRequestHandler {
 public:
  PostStandIn(std::atomic<bool>* stood_in, std::atomic<bool>* unsendable,
              CefRefPtr<Page::Client> client)
      : stood_in_(stood_in), unsendable_(unsendable), client_(client) {}
  CefRefPtr<CefResourceHandler> GetResourceHandler(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                                                   CefRefPtr<CefRequest> request) override {
    *stood_in_ = true;
    static char kEmpty[] = "<!doctype html>";
    static char kNotSent[] =
        "<!doctype html><meta name=\"color-scheme\" content=\"light dark\">"
        "<title>Form not sent</title>"
        "<body style=\"font:15px system-ui;max-width:34em;margin:15vh auto;padding:0 1em\">"
        "<h1 style=\"font-size:20px\">This form was not sent</h1>"
        "<p>The page tried to send a file it made itself to a new tab, and Aureo can&rsquo;t "
        "do that without losing the file. Nothing reached the site.";
    const bool lost = *unsendable_ || LosesFile(request->GetPostData());
    *unsendable_ = lost;
    return new CefStreamResourceHandler(
        "text/html", lost ? CefStreamReader::CreateForData(kNotSent, sizeof(kNotSent) - 1)
                          : CefStreamReader::CreateForData(kEmpty, sizeof(kEmpty) - 1));
  }

 private:
  // A file the page made itself (not one from the disk) lives only in the
  // first request: sent again, it would arrive empty. CEF shows it as an
  // element without a type. So is a file box left blank, whose name is empty
  // and which has nothing to lose.
  static bool LosesFile(CefRefPtr<CefPostData> data) {
    if (!data) return false;
    if (data->HasExcludedElements()) return true;
    CefPostData::ElementVector elements;
    data->GetElements(elements);
    std::string before;
    for (const CefRefPtr<CefPostDataElement>& e : elements) {
      if (e->GetType() == PDE_TYPE_BYTES) {
        before.resize(e->GetBytesCount());
        e->GetBytes(before.size(), before.data());
        continue;
      }
      if (e->GetType() == PDE_TYPE_EMPTY) {
        const size_t name = before.rfind("filename=\"");
        if (name == std::string::npos || before.compare(name, 11, "filename=\"\"") != 0) return true;
      }
      before.clear();
    }
    return false;
  }

  std::atomic<bool>* stood_in_;  // these two are members of |client_|
  std::atomic<bool>* unsendable_;
  CefRefPtr<Page::Client> client_;
  IMPLEMENT_REFCOUNTING(PostStandIn);
};

// Per-request handler: Aureo's built-in blocking (private and separate-login
// pages) and the unknown-scheme hook (OnProtocolExecution, IO thread).
class PageRequestHandler : public CefResourceRequestHandler {
 public:
  PageRequestHandler(CefRefPtr<Page::Client> client,
                     CefRefPtr<CefResourceRequestHandler> inner)
      : client_(client), inner_(inner) {}

  cef_return_value_t OnBeforeResourceLoad(CefRefPtr<CefBrowser> browser,
                                          CefRefPtr<CefFrame> frame,
                                          CefRefPtr<CefRequest> request,
                                          CefRefPtr<CefCallback> callback) override {
    return inner_ ? inner_->OnBeforeResourceLoad(browser, frame, request,
                                                  callback)
                  : RV_CONTINUE;
  }

  void OnProtocolExecution(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefFrame> frame,
                           CefRefPtr<CefRequest> request,
                           bool& allow_os_execution) override {
    allow_os_execution = false;  // the default and the answer unless approved
    const std::string url = request->GetURL().ToString();
    const bool main_frame = frame && frame->IsMain();
    const int id = browser ? browser->GetIdentifier() : 0;
    bool approved = false;
    {
      std::lock_guard<std::mutex> lock(g_permit_mutex);
      if (main_frame && id != 0 && g_permit.browser_id == id &&
          g_permit.url == url) {
        g_permit = OpenPermit();  // one use
        approved = true;
      }
    }
    CefRefPtr<Page::Client> client = client_;
    if (!approved) {
      PostUI([client, url, main_frame] {
        client->ExternalRequest(url, main_frame);
      });
      return;
    }
    // Approved by the person. Test runs never launch anything: they record
    // that Aureo would have.
    const bool launch = !platform::IsTestRun();
    allow_os_execution = launch;
    const std::string scheme = SchemeOf(url);
    PostUI([scheme, launch] {
      g_stats.apps_opened++;
      platform::Log(std::string("asks: ") +
                    (launch ? "opening in another app" : "would open in another app (test run, not launched)") +
                    " scheme=" + scheme);
    });
  }

 private:
  CefRefPtr<Page::Client> client_;
  CefRefPtr<CefResourceRequestHandler> inner_;
  IMPLEMENT_REFCOUNTING(PageRequestHandler);
};

}  // namespace

CefRefPtr<CefResourceRequestHandler> Page::Client::GetResourceRequestHandler(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> request,
    bool is_navigation, bool, const CefString&, bool&) {
  CefRefPtr<CefResourceRequestHandler> inner =
      builtin_blocking_ ? extensions::BuiltInBlockingHandler(private_) : nullptr;
  if (!is_navigation) {
    if (request->GetResourceType() == RT_FAVICON) return new FaviconGuard(inner);
    return inner;
  }
  if (hold_post_ && request->GetMethod().ToString() == "POST") {
    return new PostStandIn(&post_stood_in_, &post_unsendable_, this);
  }
  // Only a navigation to a scheme Chromium doesn't load itself can reach
  // OnProtocolExecution, so only those get the wrapper (giving every page
  // load a handler of its own stalled a restored tab's first load).
  const std::string scheme = SchemeOf(request->GetURL().ToString());
  for (const char* known :
       {"http", "https", "ws", "wss", "ftp", "file", "data", "blob",
        "filesystem", "about", "javascript", "aureo", "birch-ui",
        "chrome-extension", "chrome", "view-source", "devtools"}) {
    if (scheme == known) {
      return inner;
    }
  }
  return new PageRequestHandler(this, inner);
}

void Page::Client::FetchIcon(const std::string& host, const std::string& page,
                             std::vector<std::string> urls, size_t index) {
  if (!browser_ || index >= urls.size() || page != committed_url_) return;
  const std::string url = urls[index];
  browser_->GetHost()->DownloadImage(url, /*is_favicon=*/true, /*max_image_size=*/32,
                                     /*bypass_cache=*/false,
                                     new IconDownload(this, host, page, std::move(urls), index));
}

// ---- Page ---------------------------------------------------------------------------------

void PageObserver::OnPageOpened(std::unique_ptr<Page>, const std::string&, NewPage) {}

std::unique_ptr<Page> Page::Create(std::shared_ptr<Profile> profile,
                                   const std::string& url,
                                   PageObserver* observer) {
  std::unique_ptr<Page> page(new Page());
  page->profile_ = profile;
  page->client_ = new Client(observer, profile->is_private(),
                             profile.get() != Profile::Normal().get());
  page->client_->profile_ = profile.get();
  page->client_->profile_owner_ = profile;
  page->client_->NotePersonNavigation(url);
  profile->live_pages().insert(page.get());
  CefBrowserSettings settings;
  page->client_->view_ = CefBrowserView::CreateBrowserView(
      page->client_, url, settings, nullptr, profile->context(),
      page->client_);
  return page;
}

Page::~Page() {
  if (profile_) {
    profile_->live_pages().erase(this);
  }
  if (!client_) {
    return;
  }
  client_->Detach();
  client_->leave_cb_ = nullptr;
  client_->DropAsk("page removed");
  if (client_->browser_ && !client_->closed_) {
    client_->closing_single_ = true;
    client_->browser_->GetHost()->CloseBrowser(true);
  }
}

CefRefPtr<CefView> Page::view() const {
  return client_->view_;
}
void Page::SetObserver(PageObserver* observer) {
  client_->SetObserver(observer);
}
bool Page::is_private() const {
  return profile_ && profile_->is_private();
}
void Page::Load(const std::string& url) {
  client_->NotePersonNavigation(url);
  if (client_->browser_) {
    client_->browser_->GetMainFrame()->LoadURL(url);
  }
}
void Page::Back() {
  if (client_->browser_) {
    client_->browser_->GoBack();
  }
}
void Page::Forward() {
  if (client_->browser_) {
    client_->browser_->GoForward();
  }
}
void Page::Reload(bool ignore_cache) {
  if (!client_->browser_) return;
  if (!client_->FailedUrl().empty()) {
    client_->RetryFailed();  // the error page itself is nothing to reload
    return;
  }
  if (ignore_cache) {
    client_->browser_->ReloadIgnoreCache();
  } else {
    client_->browser_->Reload();
  }
}
void Page::Stop() {
  if (client_->browser_) {
    client_->browser_->StopLoad();
  }
}
const std::vector<BlockedPopup>& Page::blocked_popups() const { return client_->blocked_popups_; }
int Page::blocked_popup_count() const {
  return static_cast<int>(client_->blocked_popups_.size()) + client_->blocked_blank_;
}
std::string Page::TakeBlockedPopup(const std::string& id) { return client_->TakeBlocked(id); }
std::vector<std::string> Page::TakeAllBlockedPopups() { return client_->TakeAllBlocked(); }
LocationStatus Page::location_status() const { return client_->location_; }
void Page::EndLocation() {
  if (client_) client_->EndLocation();
}
void Page::SetPopupAllowCheck(std::function<bool(const std::string&)> check) {
  client_->popup_allowed_ = std::move(check);
}
namespace {
int g_print_requests = 0;
}  // namespace
int PrintRequestsForTest() { return g_print_requests; }
bool Page::Print() {
  if (!client_ || !client_->browser_) return false;
  if (platform::IsTestRun()) {
    ++g_print_requests;  // never open a print dialog under test
    platform::Log("print: the print dialog would open");
    return true;
  }
  client_->browser_->GetHost()->Print();
  return true;
}
namespace {
// CEF opens developer tools as a Chrome-style window whatever style is asked
// for. When a profile's last Chrome window closes, Chromium deletes the
// profile's session cookies, unless it is set to continue where it left off,
// so closing the tools signed people out of sites. The setting is on only
// while the profile has tools open: it would also bring session cookies back
// after a quit. (privacy.cc turns it off at every start, should a crash leave
// it on.)
void DevToolsOpened(Profile* profile, int change) {
  if (!profile || !profile->context()) return;
  profile->devtools_open += change;
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetInt(profile->devtools_open > 0 ? 1 : 5);  // 1: the last session; 5: a new tab
  CefString error;
  if (!profile->context()->SetPreference("session.restore_on_startup", value, error)) {
    platform::Log("devtools: session cookie setting not changed: " + error.ToString());
  }
}

// The developer tools' own browser: counted like every browser (quitting waits
// for it) and never given the page's handlers. A link followed in the tools
// opens as a tab.
class DevToolsClient : public CefClient,
                       public CefLifeSpanHandler {
 public:
  DevToolsClient(std::shared_ptr<Profile> profile, std::function<void(const std::string&)> open)
      : profile_(std::move(profile)), open_(std::move(open)) {}
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  void OnAfterCreated(CefRefPtr<CefBrowser>) override {
    NoteBrowserCreated();
    DevToolsOpened(profile_.get(), 1);
  }
  void OnBeforeClose(CefRefPtr<CefBrowser>) override {
    open_ = nullptr;
    // Chromium looks at the setting once the window is gone, just after this.
    // The browser counts as closed only then, so a quit waits for it too.
    PostUI([profile = std::move(profile_)] {
      DevToolsOpened(profile.get(), -1);
      NoteBrowserClosed();
    }, 250);
  }
  bool OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int, const CefString& target_url,
                     const CefString&, cef_window_open_disposition_t, bool user_gesture,
                     const CefPopupFeatures&, CefWindowInfo&, CefRefPtr<CefClient>&,
                     CefBrowserSettings&, CefRefPtr<CefDictionaryValue>&, bool*) override {
    const std::string url = target_url.ToString();
    const std::string scheme = SchemeOf(url);
    if (user_gesture && open_ && (scheme == "http" || scheme == "https")) open_(url);
    return true;
  }

 private:
  std::shared_ptr<Profile> profile_;
  std::function<void(const std::string&)> open_;
  IMPLEMENT_REFCOUNTING(DevToolsClient);
};
}  // namespace

bool Page::HasDevTools() const {
  return client_ && client_->browser_ && client_->browser_->GetHost()->HasDevTools();
}

bool Page::ToggleDevTools() {
  if (!client_ || !client_->browser_) return false;
  CefRefPtr<CefBrowserHost> host = client_->browser_->GetHost();
  if (host->HasDevTools()) {
    host->CloseDevTools();
    return true;
  }
  CefRefPtr<Client> client = client_;
  CefWindowInfo info;
  CefString(&info.window_name) = "Developer Tools";
  host->ShowDevTools(info, new DevToolsClient(profile_, [client](const std::string& url) {
                       if (client->observer()) client->observer()->OnPageWantsNewTab(url, true);
                     }),
                     CefBrowserSettings(), CefPoint());
  return true;
}

bool Page::Zoom(int direction) {
  if (!client_ || !client_->browser_ || !profile_) return false;
  const double now = zoom_factor();
  const double next = direction > 0   ? core::ZoomStore::ZoomIn(now)
                      : direction < 0 ? core::ZoomStore::ZoomOut(now)
                                      : core::ZoomStore::Clamp(g_display.default_zoom);
  const std::string host = HostOf(client_->committed_url_);
  core::ZoomStore* store = profile_->zoom_store();
  if (host.empty() || !store || !store->Set(host, next, g_display.default_zoom)) {
    // No site to remember it for (about:blank): this page alone.
    client_->browser_->GetHost()->SetZoomLevel(core::ZoomStore::CefLevel(next));
    return true;
  }
  // Every open page sharing the store follows its site's new level.
  std::vector<std::shared_ptr<Profile>> profiles;
  if (profile_->is_private()) profiles.push_back(profile_);
  else profiles = Profile::AllStored();
  for (const auto& profile : profiles) {
    for (Page* page : profile->live_pages()) {
      page->RefreshZoom();
    }
  }
  platform::Log("zoom: " + std::string(direction > 0 ? "in" : direction < 0 ? "out" : "reset") + " to " +
                std::to_string(static_cast<int>(next * 100 + 0.5)) + "%");
  return true;
}

void Page::RefreshZoom() {
  if (client_) client_->ApplyZoom();
}

double Page::zoom_factor() const {
  if (!client_ || !client_->browser_) return 1;
  return core::ZoomStore::FromCefLevel(client_->browser_->GetHost()->GetZoomLevel());
}

void Page::Focus() {
  if (client_->view_) {
    client_->view_->RequestFocus();
  }
}
bool Page::HasFocus() const {
  return client_->view_ && client_->view_->HasFocus();
}
bool Page::CanGoBack() const {
  return client_->can_back_;
}
bool Page::CanGoForward() const {
  return client_->can_forward_;
}
bool Page::IsLoading() const {
  return client_->loading_;
}
bool Page::HasBrowser() const {
  return client_->browser_ != nullptr;
}
const std::string& Page::committed_url() const {
  return client_->committed_url_;
}
const std::string& Page::display_url() const {
  return client_->display_url_;
}
const std::string& Page::title() const {
  return client_->title_;
}
void Page::Find(const std::string& text, bool forward, bool next) {
  if (!client_->browser_ || text.empty()) return;
  // matchCase = false: case-insensitive; Chromium wraps around by itself.
  client_->browser_->GetHost()->Find(text, forward, /*matchCase=*/false, next);
}
void Page::StopFind(bool clear_selection) {
  if (client_->browser_) client_->browser_->GetHost()->StopFinding(clear_selection);
}
void Page::SetFindListener(std::function<void(const FindResult&)> listener) {
  client_->find_listener_ = std::move(listener);
}
bool Page::AnswerAsk(const std::string& id, bool allow, bool silence,
                     const std::string& text, const std::string& password) {
  return client_->Answer(id, allow, silence, core::asks::Shorten(text, 4096), password);
}
void Page::ExpireAsks() {
  client_->DropAsk("tab switch");
}
Page::MediaState Page::media() const {
  MediaState s;
  const auto facts = client_->Facts();
  s.audible = facts.audible && facts.players > 0;
  s.playing = facts.playing;
  s.muted = client_->browser_ && client_->browser_->GetHost()->IsAudioMuted();
  return s;
}

void Page::SetAudioMuted(bool muted) {
  if (!client_->browser_) return;
  client_->browser_->GetHost()->SetAudioMuted(muted);
  client_->NoteMediaMuted();
}

namespace {
// Fixed sources: no page value or app data is ever put into them, and they
// return nothing to the app.
const char kMediaPause[] =
    "(function(){for(const m of document.querySelectorAll('audio,video')){if(!m.paused)m.pause();}})();";
const char kMediaResume[] =
    "(function(){const l=[...document.querySelectorAll('audio,video')]"
    ".filter(m=>m.paused&&!m.ended&&m.played.length>0).sort((a,b)=>b.currentTime-a.currentTime);"
    "if(l[0])l[0].play().catch(()=>{});})();";
const char kMediaSeekBody[] =
    "(function(o){const l=[...document.querySelectorAll('audio,video')]"
    ".filter(m=>m.played.length>0&&m.seekable.length>0);const m=l.find(x=>!x.paused)||l[0];if(!m)return;"
    "const t=m.currentTime+o;let best=m.seekable.start(0);for(let i=0;i<m.seekable.length;i++){"
    "const c=Math.max(m.seekable.start(i),Math.min(m.seekable.end(i),t));"
    "if(Math.abs(c-t)<Math.abs(best-t))best=c;}m.currentTime=best;})";

void RunInFrames(CefRefPtr<CefBrowser> browser, const std::string& code) {
  if (!browser) return;
  std::vector<CefString> ids;
  browser->GetFrameIdentifiers(ids);
  for (const CefString& id : ids) {
    CefRefPtr<CefFrame> frame = browser->GetFrameByIdentifier(id);
    if (frame && frame->IsValid()) frame->ExecuteJavaScript(code, std::string(), 0);
  }
}
}  // namespace

void Page::ToggleMediaPlayback() {
  RunInFrames(client_->browser_, client_->Facts().playing ? kMediaPause : kMediaResume);
}

void Page::TogglePictureInPicture(std::function<void(bool)> done) {
  static const char kPictureInPicture[] =
      "(async function(){const docs=[];"
      "function walk(w){let d;try{d=w.document;}catch(e){return;}docs.push(d);"
      "for(const f of d.querySelectorAll('iframe,frame')){try{walk(f.contentWindow);}catch(e){}}}"
      "walk(window);"
      "for(const d of docs){if(d.pictureInPictureElement){await d.exitPictureInPicture();return 'closed';}}"
      "const v=[];for(const d of docs)for(const e of d.querySelectorAll('video'))"
      "if(e.readyState>=1&&e.videoWidth>0&&!e.disablePictureInPicture)v.push(e);"
      "v.sort((a,b)=>Number(a.paused)-Number(b.paused)||b.videoWidth*b.videoHeight-a.videoWidth*a.videoHeight);"
      "if(!v[0])return 'none';"
      "try{await v[0].requestPictureInPicture();return 'opened';}catch(e){return 'none';}})()";
  if (!client_->browser_ || !client_->devtools_) {
    if (done) done(false);
    return;
  }
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("expression", kPictureInPicture);
  params->SetBool("userGesture", true);
  params->SetBool("awaitPromise", true);
  params->SetBool("returnByValue", true);
  int id = client_->next_message_id_++;
  client_->pending_[id] = [done](bool ok, const std::string& json) {
    if (done) done(ok && json.find("\"value\":\"none\"") == std::string::npos);
  };
  if (client_->browser_->GetHost()->ExecuteDevToolsMethod(id, "Runtime.evaluate", params) == 0) {
    client_->pending_.erase(id);
    if (done) done(false);
  }
}

void Page::SeekMedia(bool forward) {
  RunInFrames(client_->browser_, std::string(kMediaSeekBody) + (forward ? "(15);" : "(-15);"));
}

bool Page::SafeToSleep() const {
  return client_->media_monitor_ && client_->audio_monitor_ && !client_->HoldsMedia() &&
    !client_->capturing_ && !client_->loading_;
}
bool Page::closed() const {
  return client_->closed_;
}

void Page::Close(bool force) {
  if (client_->closed_) {
    return;
  }
  // Someone still waits to hear whether it may go: it is going.
  client_->FinishLeave(true);
  client_->closing_single_ = true;
  if (client_->browser_) {
    client_->browser_->GetHost()->CloseBrowser(force);
  }
}

void Page::ConfirmLeave(std::function<void(bool ok)> done, bool quiet) {
  client_->ConfirmLeave(std::move(done), quiet);
}

bool Page::IsFullscreen() const { return client_->fullscreen_; }
void Page::ExitFullscreen() {
  if (client_->browser_ && client_->fullscreen_) {
    client_->browser_->GetHost()->ExitFullscreen(/*will_cause_resize=*/true);
  }
}

std::string Page::MenuForTest() const {
  std::string out;
  for (const auto& [id, label] : client_->menu_rows_) out += (out.empty() ? "" : "|") + label;
  return out;
}
void Page::ForgetMenuForTest() { client_->menu_rows_.clear(); }
bool Page::ChooseMenuForTest(const std::string& label) {
  CefRefPtr<CefRunContextMenuCallback> callback = std::move(client_->menu_callback_);
  client_->menu_callback_ = nullptr;
  if (!platform::IsTestRun() || !callback) return false;
  for (const auto& [id, text] : client_->menu_rows_) {
    if (text != label) continue;
    callback->Continue(id, EVENTFLAG_NONE);
    return true;
  }
  callback->Cancel();
  return false;
}

bool Page::TryCloseForWindow() {
  client_->window_closing_ = true;
  if (!client_->browser_ || client_->closed_) {
    return true;
  }
  if (!client_->leave_forced_) {
    // The window asked first (ConfirmLeave): close without asking again.
    client_->leave_forced_ = true;
    client_->browser_->GetHost()->CloseBrowser(true);
  }
  if (!client_->browser_ || client_->closed_) return true;
  return client_->browser_->GetHost()->TryCloseBrowser();
}

std::string Page::RendererKeyForTest() const {
  if (!platform::IsTestRun() || !client_->browser_) {
    return std::string();
  }
  return RendererKeyOf(client_->browser_->GetMainFrame());
}

namespace {

bool ValidHttpOrigin(const std::string& origin) {
  std::string rest;
  if (origin.rfind("https://", 0) == 0) rest = origin.substr(8);
  else if (origin.rfind("http://", 0) == 0) rest = origin.substr(7);
  if (rest.empty()) return false;
  for (char c : rest) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
          c == '.' || c == '-' || c == ':')) {
      return false;
    }
  }
  return true;
}

}  // namespace

// Production DevTools calls beyond the fixed media subscriptions and identity
// override (owner-approved: Storage.clearDataForOrigin 2026-11-27,
// Storage.getUsageAndQuota 2026-12-06; never widen to other methods or page
// input): fixed method names, Aureo-chosen parameters, never page-supplied text.
// There is no CEF API to inspect or clear an origin's site storage.
bool Page::ClearOriginStorage(const std::string& origin,
                              std::function<void(bool ok)> done) {
  if (!client_->browser_ || !client_->devtools_ || !ValidHttpOrigin(origin)) {
    return false;
  }
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("origin", origin);
  params->SetString("storageTypes",
                    "local_storage,indexeddb,file_systems,websql,"
                    "service_workers,cache_storage,appcache");
  int id = client_->next_message_id_++;
  client_->pending_[id] = [done](bool ok, const std::string&) { done(ok); };
  if (client_->browser_->GetHost()->ExecuteDevToolsMethod(
          id, "Storage.clearDataForOrigin", params) == 0) {
    client_->pending_.erase(id);
    return false;
  }
  return true;
}

bool Page::GetOriginStorageUsage(
    const std::string& origin,
    std::function<void(bool ok, const std::vector<std::string>& types)> done) {
  if (!client_->browser_ || !client_->devtools_ || !ValidHttpOrigin(origin)) {
    return false;
  }
  CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
  params->SetString("origin", origin);
  int id = client_->next_message_id_++;
  client_->pending_[id] = [done](bool ok, const std::string& json) {
    std::vector<std::string> types;
    core::Json doc;
    if (ok && core::ParseJson(json, &doc) && doc.is_object()) {
      bool saw_breakdown_positive = false;
      if (doc.contains("usageBreakdown") && doc["usageBreakdown"].is_array()) {
        for (const core::Json& entry : doc["usageBreakdown"]) {
          if (!entry.is_object()) continue;
          const std::string kind = entry.value("storageType", "");
          const double usage = entry.value("usage", 0.0);
          if (usage > 0.0 && !kind.empty()) {
            saw_breakdown_positive = true;
            if (kind != "cookies") types.push_back(kind);
          }
        }
      }
      if (!saw_breakdown_positive && doc.value("usage", 0.0) > 0.0) {
        types.push_back("other");
      }
    }
    done(ok, types);
  };
  if (client_->browser_->GetHost()->ExecuteDevToolsMethod(
          id, "Storage.getUsageAndQuota", params) == 0) {
    client_->pending_.erase(id);
    return false;
  }
  return true;
}

bool Page::DevToolsForTest(const std::string& method,
                           CefRefPtr<CefDictionaryValue> params,
                           DevToolsCallback callback) {
  if (!platform::IsTestRun() || !client_->browser_ || !client_->devtools_) {
    return false;
  }
  int id = client_->next_message_id_++;
  client_->pending_[id] = std::move(callback);
  if (client_->browser_->GetHost()->ExecuteDevToolsMethod(id, method, params) ==
      0) {
    client_->pending_.erase(id);
    return false;
  }
  return true;
}

}  // namespace birch::engine
