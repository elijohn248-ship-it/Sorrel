// The engine boundary. engine/ is the only code that touches CEF's browser
// API (CefBrowser, CefClient handlers, request contexts, schemes, switches,
// preferences). ui/ hosts a page through Page::view(), a CEF Views object
// (CEF Views is ui/'s widget toolkit), and hears about the page only through
// PageObserver. Nothing here gives a web page a channel into the app
// (AGENTS.md rule 4): there is no message router, no JS binding and no
// script message handler. The one approved exception, for Aureo's own UI
// pages only, is engine/ui_page.h.
//
// Owners (CLAUDE.md ▸ Chromium edition ▸ module map): engine/cef/ shared
// (wave-2 shell; coordinate changes), engine/privacy/ and engine/extensions/
// wave-3 agent 7, engine/cef/downloads.* agent 8.
#ifndef BIRCH_ENGINE_ENGINE_H_
#define BIRCH_ENGINE_ENGINE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "include/cef_app.h"
#include "include/cef_values.h"
#include "include/views/cef_view.h"

#include "core/asks.h"
#include "core/site_origins.h"
#include "core/zoom_store.h"

namespace birch::engine {

class Page;

// ---- startup -----------------------------------------------------------------

struct AppCallbacks {
  // CEF is ready (UI thread): create windows.
  std::function<void()> on_ready;
  // Someone started Aureo again with the same profile: show a window.
  std::function<void()> on_relaunch;
};
// The CefApp for every process (browser, renderer, GPU, …). Strips any
// sandbox-disabling switch, applies Aureo's privacy switches and registers
// the aureo:// scheme.
CefRefPtr<CefApp> CreateApp(AppCallbacks callbacks);
// CEF settings for the browser process: Chromium's data under
// <profile_dir>/Chromium (in memory for test runs), sandbox on, logging off.
void FillSettings(const std::string& profile_dir, CefSettings* settings);

// Links other apps hand Aureo: the http(s) addresses among this process's own
// command-line arguments (a launch with a URL), and the handler for those of
// later launches, which CEF forwards to the running Aureo (UI thread). Other
// arguments are ignored (core::peek::LaunchTarget).
std::vector<std::string> LaunchLinks();
void SetLinkHandler(std::function<void(const std::vector<std::string>&)> handler);

// Browsers still alive (pages not yet torn down), for shutdown.
int LiveBrowserCount();
// Test runs: how many Page::Print requests were made (none opens a dialog).
int PrintRequestsForTest();
// Called (UI thread) each time a browser finishes closing.
void SetBrowserClosedListener(std::function<void()> listener);

// ---- storage profiles ------------------------------------------------------------

class Profile {
 public:
  // The normal profile: Chromium's global request context. On disk under the
  // profile folder; in memory in test runs (BIRCH_HOME) unless BIRCH_PERSIST.
  static std::shared_ptr<Profile> Normal();
  // A private profile: Chromium's off-the-record storage (empty cache path).
  // Cookies, cache, storage and history live in memory and go when the last
  // page using it closes.
  static std::shared_ptr<Profile> NewPrivate();
  // Stable, isolated normal-space storage; UUIDs only, never paths from UI.
  static std::shared_ptr<Profile> ForSpace(const std::string& profile_id);
  // BrowserViews need an initialized context. Returns true when the callback
  // was queued for an on-disk Space profile that is still starting.
  bool DeferUntilReady(std::function<void()> callback);

  bool is_private() const { return private_; }
  CefRefPtr<CefRequestContext> context() const { return context_; }
  // Every non-private context created so far (engine/clear_data.h).
  static std::vector<std::shared_ptr<Profile>> AllStored();
  // The web origin of a page loaded in this context is remembered, in the
  // app's core::SiteOrigins too, so that its site storage can be cleared in a
  // later run (engine/clear_data.h). Never for private contexts.
  void NoteOrigin(const std::string& url);
  // Those of this run and the saved ones.
  std::set<std::string> known_origins() const;
  // Their storage was cleared: they leave the saved list.
  void ForgetSavedOrigins(const std::set<std::string>& origins);
  std::set<Page*>& live_pages() { return pages_; }
  // Per-site zoom for this profile's pages: the app's zoom.json store
  // (SetZoomStore) for normal and separate-login profiles; a store of its
  // own, in memory only, for a private one (gone with the profile).
  core::ZoomStore* zoom_store();
  // Hosts allowed over plain HTTP after clicking Continue on the HTTPS-first
  // warning in this private profile (memory only, gone when the profile closes).
  bool IsPrivateHttpAllowed(const std::string& host) const {
    return private_http_hosts_.count(host) > 0;
  }
  void AllowPrivateHttp(const std::string& host) {
    if (private_) private_http_hosts_.insert(host);
  }

  int devtools_open = 0;  // developer tools windows (page.cc DevToolsOpened)

  Profile(bool is_private, CefRefPtr<CefRequestContext> context)
      : private_(is_private), context_(context) {}

 private:
  bool private_;
  CefRefPtr<CefRequestContext> context_;
  std::unique_ptr<core::ZoomStore> own_zoom_;
  std::set<std::string> private_http_hosts_;
  std::set<std::string> origins_;
  std::string storage_id_ = core::SiteOrigins::kNormal;
  std::set<Page*> pages_;
  bool ready_ = true;
  std::vector<std::function<void()>> ready_callbacks_;
};

// ---- pages --------------------------------------------------------------------------

// Everything a page reports, on the UI thread. |url| values are committed
// main-frame URLs as Chromium canonicalised them (lowercase host, IDN as
// punycode): the real origin, never page-supplied text.
class PageObserver {
 public:
  virtual ~PageObserver() = default;
  // |is_error_page|: Aureo's own aureo://error page replaced a failed load.
  virtual void OnPageAddress(const std::string& url, bool is_error_page) = 0;
  virtual void OnPageTitle(const std::string& title) = 0;
  // The main frame finished loading a real page (HTTP status > 0, not
  // Aureo's own error or warning page): |url| is the committed address,
  // |title| the page's title then. This is what history records.
  virtual void OnPageLoadFinished(const std::string& /*url*/,
                                  const std::string& /*title*/) {}
  virtual void OnPageLoading(bool loading, bool can_go_back,
                             bool can_go_forward) = 0;
  virtual void OnPageCrashed() = 0;
  // The browser is torn down; the Page may be deleted now.
  virtual void OnPageClosed() = 0;
  // A link the person opened in a new tab (Ctrl/middle-click, target=_blank
  // or a user-gesture window.open without window features). Pop-ups without
  // a user gesture are blocked and never reach this; a user-gesture
  // window.open WITH window features is a real pop-up (SetPopupHandler).
  virtual void OnPageWantsNewTab(const std::string& url, bool foreground) = 0;
  // Chromium is about to make a page for the same kind of request (so that a
  // form's data, or the opener's hold on it, is kept). How it would show here;
  // kNone when this window can't take a page of that storage, and then only
  // the address goes to OnPageWantsNewTab. |gesture|: the person clicked;
  // |shift|: Shift-click. The page follows in OnPageOpened at once, or never.
  enum class NewPage { kNone, kTab, kBackgroundTab, kPreview };
  virtual NewPage OnPageWantsPage(const std::string& /*url*/, bool /*foreground*/,
                                  bool /*gesture*/, bool /*shift*/) {
    return NewPage::kNone;
  }
  virtual void OnPageOpened(std::unique_ptr<Page> page, const std::string& /*url*/, NewPage);
  // The page called window.close(). True: this window closes it, soon.
  virtual bool OnPageClosesItself() { return false; }
  // The page needs the person's answer (another app, a download nobody
  // clicked for, a JavaScript dialog; core/asks.h). Return true when the
  // window now shows the question; false (another question is showing, or
  // there is no sidebar) refuses it. The window answers through
  // Page::AnswerAsk with |request.id|.
  virtual bool OnPageAsk(const core::asks::Request&) { return false; }
  // A link the person clicked in the main frame: a user-gesture link
  // navigation that is not a redirect, reload, form post or back/forward,
  // reported before any navigation policy runs (and, for Shift-click, which
  // CEF reports as a request for a new window). Return true when the window
  // took it (it opened a preview): the navigation is cancelled. Script-opened
  // windows never come here (spec/peek.md).
  virtual bool OnPageLinkClicked(const std::string& /*url*/, bool /*shift*/) {
    return false;
  }
  // The person put the keyboard focus in this page (a click in one pane of
  // a split view): the window makes it the focused pane. Also reported when
  // Aureo itself focuses the page; the window ignores what it already knows.
  virtual void OnPageFocused() {}
  // The question |id| is gone without an answer: the page navigated, closed
  // or was switched away from (the engine already refused it).
  virtual void OnPageAskEnded(const std::string&) {}
  // The address of the link under the pointer (or focused with the keyboard),
  // as Chromium wrote it, "" when there is none: shown to the person, never
  // kept, logged or acted on.
  virtual void OnPageLinkHover(const std::string& /*url*/) {}
  // The site's icon for |host|, as PNG bytes (at most 32 x 32): fetched after
  // a normal page finishes loading, never for a private page (Page::Client
  // RequestIcon has the rules).
  virtual void OnPageIcon(const std::string& /*host*/, const std::string& /*png*/) {}
  // The page's media changed (Page::media()): playback started or stopped,
  // a player came or went, the tab was muted.
  virtual void OnPageMedia() {}
  // A download this page started is going ahead (a click's download, or one
  // the person just allowed): |id| is the engine id the app's download
  // observer also sees, |name| the file name Chromium suggested. The window
  // uses it for the icon's flight to the Library button. Never carries an
  // address.
  virtual void OnPageDownloadStarted(uint32_t /*id*/, const std::string& /*name*/) {}
  // The page's blocked pop-up list or location line changed (Page::
  // blocked_popups()): |blocked_now| a pop-up was blocked just now (the site
  // panel opens by itself); false when the list was cleared or emptied.
  virtual void OnPagePopupsChanged(bool /*blocked_now*/) {}
  // The page entered or left fullscreen (the Fullscreen API: a video's
  // button). The window makes it fill the screen; it ends it with
  // Page::ExitFullscreen.
  virtual void OnPageFullscreen(bool /*on*/) {}
  // The page's right-click menu. |PageSearchName|: the search engine's name
  // for "Search … for", "" for no such row. The other two are the person's
  // choice of a row: |text| is what they selected, |url| an http(s), mailto
  // or tel address Chromium reported for the link or image under the pointer.
  virtual std::string PageSearchName() { return std::string(); }
  virtual void OnPageSearch(const std::string& /*text*/) {}
  virtual bool PageCanCopy() { return false; }
  virtual void OnPageCopyLink(const std::string& /*url*/) {}
};

// A pop-up Aureo blocked (no user gesture): |url| is the target as Chromium
// canonicalised it (real origin, IDN as punycode), only http(s); |id| is an
// id the app made, which the site panel's Open button names.
struct BlockedPopup {
  std::string id;
  std::string url;
};

// A sign-in style pop-up: a user-gesture window.open with window features
// opens a real pop-up browser that keeps its opener (window.opener,
// postMessage, window.close()), in the opener's storage context, with the
// same navigation policy, identity and blocking as every page. The handler
// (the app) takes it into a small window; it takes the page by moving from
// |popup| and returns true, or leaves it (then the pop-up is closed). With
// no handler set, such pop-ups are blocked. UI thread.
struct PopupInfo {
  int width = 0, height = 0;  // the features' size, 0 = not given
};
using PopupHandler = std::function<bool(std::unique_ptr<Page>& popup,
                                        const PopupInfo& info)>;
void SetPopupHandler(PopupHandler handler);

// The answer to a page's location question (core/asks.h kPermission).
enum class LocationStatus { kNone, kDenied, kAllowed };

class Page {
 public:
  // Starts loading |url| in |profile|. |observer| must outlive the Page or be
  // detached by destroying the Page.
  static std::unique_ptr<Page> Create(std::shared_ptr<Profile> profile,
                                      const std::string& url,
                                      PageObserver* observer);
  ~Page();  // forces the browser closed if it is still open

  // The view to place in a ui/ panel.
  CefRefPtr<CefView> view() const;
  // A live page changes hands (a preview or mini window becoming a tab):
  // later reports go to |observer| (nullptr = nobody).
  void SetObserver(PageObserver* observer);
  bool is_private() const;

  void Load(const std::string& url);
  void Back();
  void Forward();
  void Reload(bool ignore_cache = false);
  void Stop();
  // tab.print: Chromium's own print dialog for this page (CefBrowserHost::Print).
  // Test runs record the request instead of opening a dialog. False when the
  // page has no browser yet.
  bool Print();
  void Focus();
  // The page's view has the keyboard (tests; the window decides focus).
  bool HasFocus() const;
  bool CanGoBack() const;
  bool CanGoForward() const;
  bool IsLoading() const;
  // Native media/capture facts only; unknown monitoring state refuses sleep.
  bool SafeToSleep() const;

  // The sidebar media player (the Mac's SidebarMediaPlayer). From Chromium's
  // own media log for this tab (DevTools Media events, native facts), never
  // from page script: |audible| a player with sound has played in this
  // document; |playing| one with sound is playing now; |muted| the tab is.
  struct MediaState {
    bool audible = false, playing = false, muted = false;
  };
  MediaState media() const;
  void SetAudioMuted(bool muted);
  // Pause what plays, or resume the media this tab already played; move the
  // playing (or last played) media 15 s back or forward within its seekable
  // range. Fixed scripts in the tab's frames (no page values put into them,
  // nothing returned to the app), as the Mac's TabMedia.
  void ToggleMediaPlayback();
  void SeekMedia(bool forward);
  // Picture in Picture (the Mac's video.pictureInPicture): close the PiP
  // window if this tab's video is in one; else open one for its best video
  // (playing first, then the largest; same-origin frames too). Needs user
  // activation, so one fixed, argument-free script runs in the main frame
  // as if the person had clicked (Runtime.evaluate, userGesture); no page value
  // is put into it. |done(false)| when the page has no video it can use.
  void TogglePictureInPicture(std::function<void(bool opened_or_closed)> done);
  // F12: Chromium's own developer tools for this page, in their own window;
  // again closes them. Only ever a tab's web page: Aureo's UI pages are not a
  // Page. False when the page has no browser yet.
  bool ToggleDevTools();
  bool HasDevTools() const;
  bool HasBrowser() const;
  const std::string& committed_url() const;
  // What the address box shows: committed_url(), except while Aureo's "not
  // secure" warning is up, when it is the http address the warning is for.
  const std::string& display_url() const;
  const std::string& title() const;

  // Find on page: Chromium's own search (CefBrowserHost::Find / StopFinding),
  // case-insensitive and wrapping. |text| is typed text and is only ever
  // passed to Chromium as the search string (never to script). |next|: step to
  // the next/previous match of the same text instead of starting a search.
  // Results arrive on the UI thread through the listener (CefFindHandler).
  struct FindResult {
    int identifier = 0;
    int count = 0;    // matches found so far
    int active = 0;   // 1-based current match, 0 = none known yet
    bool final_update = false;
  };
  void Find(const std::string& text, bool forward, bool next);
  // Ends the search; |clear_selection| removes the current match's selection.
  void StopFind(bool clear_selection);
  // One listener (nullptr = none). Kept by the page, not by its observer, so
  // it survives SetObserver.
  void SetFindListener(std::function<void(const FindResult&)> listener);

  // Asks the page whether it may go, without closing it: |done(true)| when it
  // has nothing unsaved, or the person chose Leave; |done(false)| when they
  // chose Cancel (the page stays as it was). Called back at once for a page
  // that has no say, else on a later turn. |quiet|: never ask the person; a
  // page that would need the question answers false (automatic sleep). A
  // second call replaces the first, which is told false.
  void ConfirmLeave(std::function<void(bool ok)> done, bool quiet = false);
  // Close this page alone: its view leaves the window, then OnPageClosed.
  // Callers ask first (ConfirmLeave) and then close with |force|.
  void Close(bool force = false);
  // While its window closes: true when the browser may go (Views closes it
  // with the window).
  bool TryCloseForWindow();
  bool closed() const;

  // The page is in fullscreen (its own request); leave it (Esc, a tab switch).
  bool IsFullscreen() const;
  void ExitFullscreen();

  // The person's answer to a question OnPageAsk showed. Acts only when |id|
  // is the question this page is waiting on (else refused and counted); the
  // action itself (which app, which file) was kept by the engine, never
  // taken from the answer. |silence|: "Don't let this page show more
  // dialogs"; |text|: a prompt()'s answer, or the name of a sign-in, whose
  // |password| goes straight to Chromium and is never kept or logged.
  bool AnswerAsk(const std::string& id, bool allow, bool silence,
                 const std::string& text, const std::string& password = "");
  // Refuses and forgets the question this page is waiting on (tab switch).
  void ExpireAsks();
  // Test runs only (BIRCH_HOME set; refused otherwise): one DevTools
  // protocol call (e.g. Runtime.evaluate with a fixed expression, or
  // Page.crash). The JSON result arrives on the UI thread. This is the
  // test harness reading the page from outside; it is not a page bridge.
  using DevToolsCallback = std::function<void(bool ok, const std::string& json)>;
  // Test runs only: the labels of the last right-click menu, "|" between
  // them, and choosing one of its rows by label (false = not there).
  std::string MenuForTest() const;
  void ForgetMenuForTest();
  bool ChooseMenuForTest(const std::string& label);
  bool DevToolsForTest(const std::string& method,
                       CefRefPtr<CefDictionaryValue> params,
                       DevToolsCallback callback);
  // Clear Browsing Data / Forget This Site (engine/clear_data.h): sends the
  // fixed DevTools call Storage.clearDataForOrigin with Aureo-chosen
  // parameters (|origin| from Aureo's own record of visited origins, never
  // page-supplied; fixed storage types, cookies and cache excluded).
  // False when the origin is malformed or the page has no browser yet.
  bool ClearOriginStorage(const std::string& origin,
                          std::function<void(bool ok)> done);
  // Manage Website Data (engine/clear_data.h): sends the fixed DevTools call
  // Storage.getUsageAndQuota for |origin| (from Aureo's own visited_origins,
  // never page-supplied) and returns non-zero storageType names.
  bool GetOriginStorageUsage(
      const std::string& origin,
      std::function<void(bool ok, const std::vector<std::string>& types)> done);
  // Test runs only: Chromium's id for the renderer process hosting the main
  // frame ("" if unknown); UI pages must never share one with a web page.
  std::string RendererKeyForTest() const;

  // Page zoom (Settings ▸ Websites; the Mac's view.zoomIn / zoomOut /
  // zoomReset): +1 in, -1 out (x1.1 steps between 30 and 300 %), 0 back to
  // the default page zoom. The level is remembered for the page's site in
  // its profile's store and every open page on that site follows. False
  // when the page has no browser yet.
  bool Zoom(int direction);

  // Blocked pop-ups (the Mac's blockedPopups / blockedBlankHosts). Newest
  // last, at most 10 openable targets; |blocked_popup_count| also counts blank
  // windows the page meant to fill in itself (nothing to open later). Cleared
  // when the page loads another document. UI thread.
  const std::vector<BlockedPopup>& blocked_popups() const;
  int blocked_popup_count() const;
  // Takes target |id| off the list and returns its address ("" if unknown).
  std::string TakeBlockedPopup(const std::string& id);
  // Takes every openable target (oldest first) and forgets the blank ones.
  std::vector<std::string> TakeAllBlockedPopups();
  // How the person answered this document's location question (never
  // remembered, cleared when the page navigates or reloads): the site panel's
  // location line and the site button's location icon.
  LocationStatus location_status() const;
  // The person switched away from this page: its location access (a stored
  // allow is held only while it is on screen) ends. UI thread.
  void EndLocation();
  // Whether pop-ups from this page's site are allowed right now (the app
  // answers with popupAllowedSites; private windows keep a session list that
  // is never saved). Takes the page's committed address. Per page.
  void SetPopupAllowCheck(std::function<bool(const std::string& page_url)> check);
  // The zoom Chromium is showing, as a factor (UI thread; 1 if unknown).
  double zoom_factor() const;
  // Sets the zoom its site should show now (after a store or default change).
  void RefreshZoom();

  class Client;  // engine/cef/page.cc

 private:
  Page() = default;
  CefRefPtr<Client> client_;
  std::shared_ptr<Profile> profile_;
};

// ---- downloads --------------------------------------------------------------------------

struct DownloadEvent {
  uint32_t id = 0;
  std::string path;  // where the file was saved
  bool complete = false;
  bool failed = false;
  bool is_private = false;
  int64_t bytes = 0;
  // Only for the app's observer (below): the download just began (|path| is
  // where it will be saved), or is running with |bytes| received of |total|
  // (0 = unknown). The test listener never sees these.
  bool started = false, running = false;
  int64_t total = 0;
  // Windows: the Zone.Identifier text after Aureo's handling; Linux: the
  // origin attributes. "" when there is none.
  std::string mark;
  bool mark_written_by_chromium = false;
};
// One listener (the app); finished and failed downloads only.
void SetDownloadListener(std::function<void(const DownloadEvent&)> listener);
// The app's observer (app/library_data.cc): every download's start, progress
// and end, for the Library's list. Separate from the listener above, which
// tests replace.
void SetDownloadObserver(std::function<void(const DownloadEvent&)> observer);
// Cancels a running download by the engine id the observer was given (false
// when it is not running). The partial file is removed by Chromium.
bool CancelDownload(uint32_t id);

// Counters for test hooks (what reached Aureo's handlers). Read on the UI
// thread; no addresses are kept.
// Whether the location question is asked at all (false in shipped builds:
// allowing it would contact Google's location service, spec S8).
bool LocationAsksEnabled();

// Test runs only ("{}" otherwise): what Chromium has stored as location rules
// for the normal profile (a location answer is never kept; spec S3).
std::string StoredLocationRulesForTest();

struct EngineStats {
  int camera_requests = 0;
  int microphone_requests = 0;
  int location_requests = 0;
  int notification_requests = 0;
  int other_permission_requests = 0;
  int permissions_granted = 0;  // explicit yes answers only (camera/microphone/location card, or a remembered yes)
  int certificate_errors = 0;
  int crash_reloads = 0;  // crashed pages loaded again
  int popups_blocked = 0;
  int popups_site_allowed = 0;  // gesture-less pop-ups opened as tabs for an allowed site
  int popups_opened = 0;  // real pop-up browsers (sign-in windows) handed to the app
  // Site icons (Page::Client::RequestIcon): delivered to the app, and
  // favicon redirects to another origin that were refused.
  int icons_fetched = 0;
  int icon_redirects_refused = 0;
  // Navigation policy (page.cc): HTTPS-first, URL cleaning, data:, dialogs.
  int https_upgrades = 0;
  int insecure_warnings = 0;
  int insecure_continues = 0;
  int insecure_actions_refused = 0;
  int tracking_urls_cleaned = 0;
  int data_navigations_blocked = 0;
  int hidden_dialogs_cancelled = 0;
  // Asking (core/asks.h): questions raised, answered, expired; another app
  // opened (test runs: "would open", nothing launched); refused without a
  // question (hidden tab, frame, no site); downloads started/blocked;
  // dialogs silenced.
  int asks_raised = 0;
  int asks_answered = 0;
  int asks_expired = 0;
  int asks_bad_id = 0;
  int apps_opened = 0;
  int apps_refused = 0;
  int downloads_asked = 0;
  int downloads_allowed_unasked = 0;
  int downloads_blocked = 0;
  int dialogs_shown = 0;
  int dialogs_silenced = 0;
  // "Leave site?" questions raised; website sign-ins asked and refused
  // without a question; the error page's Try Again (honoured, refused).
  int leave_asked = 0;
  int signins_asked = 0;
  int signins_refused = 0;
  int error_retries = 0;
  int error_actions_refused = 0;
};
const EngineStats& Stats();

// ---- navigation policy -------------------------------------------------------------------
// Applied by every web page's client to main-frame navigations, in this
// order (spec/address-and-search.md):
//  1. main-frame data: addresses are refused (S12);
//  2. HTTPS-first: an http:// GET to an upgradable host not allowed this
//     session is cancelled and tried as https://; if that fails or redirects
//     straight back to http:// on the same host, Aureo's own "not secure"
//     page shows under the http address. Its Continue allows that host over
//     http until Aureo quits; it works only from that warning, while it is
//     the page showing (S4, S5);
//  3. tracking parameters are removed from link/typed/redirect GETs.
// JavaScript dialogs from pages that aren't on screen are cancelled at once
// (S14). Set from settings.json at launch (httpsFirst,
// stripTrackingParameters); UI thread.
struct NavigationPolicy {
  bool https_first = true;
  bool strip_tracking_parameters = true;
};
void SetNavigationPolicy(const NavigationPolicy& policy);

// Settings ▸ Websites ▸ Page Display, for every web context and open page
// (never Aureo's own UI pages): Chromium's default zoom level and minimum
// font size preferences of each context ("partition.default_zoom_level",
// "webkit.webprefs.minimum_font_size"), then each open page's zoom (its
// site's own level, or the new default). Set from settings.json at launch
// and on every change; UI thread.
struct PageDisplay {
  double default_zoom = 1;    // a factor; 1 = 100 %
  int minimum_font_size = 0;  // CSS px; 0 = none
};
void SetPageDisplay(const PageDisplay& display);
const PageDisplay& CurrentPageDisplay();
// The store normal and separate-login profiles share (the app's zoom.json).
// Set once, before the first page.
void SetZoomStore(core::ZoomStore* store);
// Which sites may have stored something, per normal storage context (the
// app's site-origins.json). Set once, before the first page.
void SetSiteOrigins(core::SiteOrigins* store);
// Settings ▸ Websites ▸ Reset All: every remembered site zoom of normal
// profiles is forgotten (Aureo's store and Chromium's own per-host copy);
// open pages go back to the default.
void ResetSiteZooms();
// Test runs only: Chromium's own per-host zoom list of the normal profile,
// as JSON ("{}" when empty).
std::string ChromiumHostZoomsForTest();

// The address of Aureo's own error page for a failed load ("cert", "net",
// "crash"). Of the failed address only its host goes into it ([a-z0-9.-]);
// |nonce| ties its Try Again link to the one error a page is showing.
std::string ErrorPageUrl(const std::string& reason, int code,
                         const std::string& host, const std::string& nonce);
bool IsErrorPageUrl(const std::string& url);
// HTTPS-first's warning for |host| ([a-z0-9.-] only); |nonce| ties its
// Continue and Go Back links to the one warning a page is showing.
std::string InsecurePageUrl(const std::string& host, const std::string& nonce);

// Search suggestions fetched via the normal profile's network context,
// sending and saving no cookies and never caching. Destroying or calling
// Cancel() stops any in-flight request and suppresses |done|. UI thread.
class SuggestionRequest {
 public:
  virtual ~SuggestionRequest() = default;
  virtual void Cancel() = 0;
};
std::unique_ptr<SuggestionRequest> FetchSuggestions(
    const std::string& url,
    std::function<void(const std::string& body)> done);

}  // namespace birch::engine

#endif  // BIRCH_ENGINE_ENGINE_H_
