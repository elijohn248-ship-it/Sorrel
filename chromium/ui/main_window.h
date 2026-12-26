// An Aureo window (CEF Views, Alloy style): the HTML sidebar (UI host page
// "sidebar": nav buttons, address box, the current space's tabs) beside the
// page card, inset in the space's colour. It keeps the live pages of
// its tabs by item id, creates them when a tab is first selected, and turns
// page reports into store updates. Normal windows share the profile's Store;
// a private window has its own Store and private engine Profile, never saved.
//
// Owner: shared (wave 2). Collision hotspot like the Mac's App.swift: keep
// additions small and local; new panels go in their own ui/<area>/ folder.
#ifndef BIRCH_UI_MAIN_WINDOW_H_
#define BIRCH_UI_MAIN_WINDOW_H_

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "include/views/cef_panel.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"

#include "core/favicon_store.h"
#include "core/clear_data.h"
#include "core/settings.h"
#include "core/lifecycle.h"
#include <set>
#include "core/store.h"
#include "engine/engine.h"
#include "core/archive_history.h"
#include "core/bangs.h"
#include "core/tab_recency.h"
#include "ui/commandbar/commandbar_host.h"
#include "ui/downloads/download_fx.h"
#include "ui/find/find_bar.h"
#include "ui/import/import_card.h"
#include "ui/motion.h"
#include "ui/peek/peek_host.h"
#include "ui/sidebar/sidebar_host.h"
#include "ui/split/split_view.h"
#include "ui/backdrop.h"
#include "ui/rounded_card.h"
#include "ui/settings/settings_card.h"
#include "ui/window_actions.h"
#include "ui/window_identity.h"

namespace birch::ui {

// The page card's inset from the window edge, everywhere: the one visible
// border. A hidden sidebar view is exactly this wide, so it never covers the card.
#if defined(__linux__)
inline constexpr int kCardBorder = 4;
#else
inline constexpr int kCardBorder = 8;
#endif

// Linux's frameless window: the visible border around the page card (also the
// width of Chromium's own edge-resize zone, so the zone and the border are
// the same strip) and the move strip above it (resize edge + a drag region).
inline constexpr int kLinuxBorder = 4;
inline constexpr int kLinuxTopStrip = kLinuxBorder;  // one even border; the window is moved from the sidebar's header row

class MainWindow;

// Implemented by app/: what a window needs from the application.
class WindowHost {
 public:
  virtual ~WindowHost() = default;
  // The window's store changed (debounced save for normal windows).
  virtual bool SaveNow() = 0;
  virtual void StoreChanged(MainWindow* window) = 0;
  virtual void OpenPrivateWindow() = 0;
  virtual void SetAutomaticUpdateChecks(bool enabled) = 0;
  virtual void CheckForUpdates() = 0;
  virtual void InstallUpdate() = 0;
  virtual bool UpdateInstalling() const = 0;
  virtual std::string UpdateStatus() const = 0;
  virtual void OpenNormalWindow() = 0;
  // window.show: the first normal window comes forward, or one opens when
  // only private windows remain.
  virtual void ShowMainWindow() = 0;
  virtual void OpenBlankMiniWindow(MainWindow* source) = 0;
  // Site icons (core::FaviconStore) for normal windows; nullptr = none.
  virtual core::FaviconStore* Favicons() { return nullptr; }
  // An icon was added or removed: normal windows show the change.
  virtual void IconsChanged() {}
  // The Settings window (ui/settings/): each returns "" once the change is
  // saved (settings.json) and applied everywhere, else a sentence saying why not.
  virtual std::string ChangeSettingBool(const std::string& name, bool value) = 0;
  virtual std::string ChangeSettingDrm(bool enabled) = 0;
  virtual std::string ChangeSettingNumber(const std::string& name, double value) = 0;
  virtual std::string ChangeSearchEngine(const std::string& name, const std::string& tmpl) = 0;
  virtual std::string ChangeFallbackBrowser(const std::string& name) = 0;
  virtual void UnblockSite(const std::string& site) = 0;
  // A site list (core::settings_edit::IsListSetting) gains or loses |site|.
  virtual std::string ChangeSettingList(const std::string& list, const std::string& site, bool add) = 0;
  // Settings ▸ Websites: sites keeping a zoom of their own, and Reset All.
  virtual size_t SiteZoomCount() const = 0;
  virtual void ResetSiteZooms() = 0;
  // Memory & Storage ▸ Cache ▸ Empty: every normal context's HTTP cache;
  // |done| runs on the UI thread afterwards.
  virtual void EmptyCache(std::function<void()> done) = 0;
  // Settings ▸ General ▸ Default browser.
  virtual platform::DefaultBrowserInfo DefaultBrowserStatus() const = 0;
  virtual std::string MakeDefaultBrowser() = 0;
  // Memory & Storage ▸ Cookies and site data ▸ Manage…: lists and removes
  // stored cookies/site storage across normal contexts.
  virtual void ListWebsiteData(std::function<void(std::vector<core::WebsiteDataRow>)> done) = 0;
  virtual void RemoveWebsiteData(const std::vector<std::string>& sites,
                                 std::function<void()> done) = 0;
  // keybindings.json changed: every window rereads it and registers its keys.
  virtual void KeybindingsChanged() = 0;
  virtual void UpdateSidebarSettings(double edge,double overshoot,double delay,double speed) = 0;
  virtual std::set<std::string> ProtectedTabs(bool archive = true) const = 0;
  virtual bool FocusExistingTab(MainWindow* source, const std::string& id) = 0;
  // The other normal window holding |id|'s live page (nullptr: none). A tab
  // has one live page at most, whichever windows list it.
  virtual MainWindow* OtherWindowWithPage(MainWindow* window, const std::string& id) const = 0;
  virtual void EvictTab(const std::string& id) = 0;
  virtual void DeleteSpace(MainWindow* origin, const std::string& id) = 0;
  virtual void SetSpaceLogins(MainWindow* origin, const std::string& id,
                              bool separate) = 0;
  virtual size_t SleepSpace(MainWindow* origin, const std::string& id) = 0;
  virtual bool HasLiveTab(const std::string& id) const = 0;
  // Free Up Memory (tabs.sleepNow): every window's tabs that are not on
  // screen go to sleep; |origin| shows how many (a line in its sidebar).
  virtual void FreeUpMemory(MainWindow* origin) = 0;
  // |id| is on screen in another normal window (a split refuses such tabs).
  virtual bool TabShownElsewhere(MainWindow* window, const std::string& id) const = 0;
  // How many running downloads closing |window| would end: all of them when
  // it is the last normal window (Aureo quits), the private ones when it is
  // the last private window, else none.
  virtual int DownloadsLostByClosing(MainWindow* window) const = 0;
  // Which of these tabs' pages (in any window) have unsaved changes; nobody
  // is asked (automatic archiving keeps those tabs).
  virtual void FindUnsavedTabs(const std::vector<std::string>& ids,
                               std::function<void(std::set<std::string>)> done) = 0;
  // The window starts closing (its session is still readable).
  virtual void WindowClosing(MainWindow* window) = 0;
  // The window is gone; the host releases it.
  virtual void WindowDestroyed(MainWindow* window) = 0;
};

struct WindowContext {
  core::Store* store = nullptr;
  core::WindowSession session;
  std::shared_ptr<engine::Profile> profile;
  const core::Settings* settings = nullptr;
  bool is_private = false;
  WindowHost* host = nullptr;
};

class MainWindow : public CefWindowDelegate,
                   public WindowActions,
                   public CommandBarActions,
                   public PeekActions,
                   public SplitActions,
                   public FindHost,
                   public DownloadFxHost,
                   public ImportHost,
                   public SettingsHost {
 public:
  explicit MainWindow(WindowContext context);
  ~MainWindow() override;

  // Creates and shows the native window. Test runs show it minimized (so it
  // never takes focus) unless BIRCH_SHOW=1.
  void Open();
  void Close();
  void Activate();

  bool is_private() const { return ctx_.is_private; }
  bool destroyed() const { return destroyed_; }
  bool closing() const { return destroyed_ || closing_window_; }
  // Bigger = had the keyboard focus more recently (0 = never).
  uint64_t last_activated() const { return last_activated_; }
  const core::WindowSession& session() const { return ctx_.session; }
  core::Store& store() { return *ctx_.store; }
  std::optional<std::string> selected_id() const;
  bool HasSelectedTab() const { return selected_id().has_value(); }

  // Runs a command by its Mac command id (spec/keybindings.md); false when
  // this window has no such command yet. |physical| = a real shortcut with
  // its modifier held (Control+Tab then shows the switcher).
  bool RunCommand(const std::string& id, bool physical = false);
  // The command bar (ui/commandbar/): Ctrl+T is a centred bar, Ctrl+L the
  // same bar anchored near the address pill.
  void OpenCommandBar(bool edit);
  void CloseCommandBar(bool focus_page);
  // "none" before the page exists, "hidden", "new", "edit" or "switcher".
  std::string command_bar_mode() const;
  engine::UiPage* command_bar_page() const;
  CefRect BarBounds() const;
  // Where the bar's panel itself is (BarBounds less a see-through page's
  // shadow room).
  CefRect BarPanelBounds() const;
  // Tests: the overlay's height right now (BarBounds() is where it is heading).
  CefRect BarOverlayBoundsForTest() const { return bar_overlay_ ? bar_overlay_->GetBounds() : CefRect(); }
  bool BarHeightAnimatingForTest() const { return bar_height_.running(); }
  std::set<std::string> accelerator_strokes() const;
  // For tests: what a keyboard stroke ("ctrl+t") does, without a keyboard.
  bool HandleStroke(const std::string& stroke);
  const std::string& last_command() const { return last_command_; }
  const std::vector<std::string>& switcher_order() const { return recency_.switcher(); }
  void ReloadConfig();

  // A new tab with |url| at the top of the current space. Returns its id.
  std::string NewTab(const std::string& url, bool foreground);
  // A live page (a preview expanding, a mini window's "Open in Aureo")
  // becomes a new selected tab at the top of the current space; the page
  // keeps running. Returns the tab's id ("" when the window is closing).
  std::string AdoptPage(std::unique_ptr<engine::Page> page, const std::string& url,
                        bool select = true);
  bool CanAdoptPage(engine::Page* page) const;
  // The storage context of the current space (what a mini window opened
  // from another app uses).
  std::shared_ptr<engine::Profile> CurrentProfile() const;
  static std::string ResolveAddress(const std::string& text, const std::string& search_url);
  // The current space's colours (a mini window's strip uses them).
  std::vector<std::string> SpaceColors() const {
    return ctx_.is_private ? std::vector<std::string>()
                           : ctx_.store->CurrentSpace(ctx_.session).theme.colors;
  }

  // A link opened in a new tab by the person (Ctrl/middle-click, target=_blank,
  // a user-gesture window.open). From a private window it is a tab of that
  // same window, never a normal one (spec S2).
  void OpenLinkInNewTab(const std::string& url, bool foreground);

  // Peek (ui/peek/peek_window.cc). A clicked link the engine reports: true
  // when it becomes a preview (the navigation is cancelled).
  bool PeekLinkClicked(const std::string& tab_id, const std::string& url, bool shift);
  // |page|: the preview's page, when Chromium has already made it.
  void OpenPeek(const std::string& url, std::unique_ptr<engine::Page> page = nullptr);
  // A new page the page of |tab_id| asks for (engine::PageObserver::NewPage).
  engine::PageObserver::NewPage WantsPage(const std::string& tab_id, const std::string& url,
                                          bool foreground, bool gesture, bool shift) const;
  void PageOpened(std::unique_ptr<engine::Page> page, const std::string& url,
                  engine::PageObserver::NewPage as);
  void ClosePeek();
  void DismissPeek();  // the person closes it: unsaved changes are asked about
  void ExpandPeek();
  bool peek_open() const { return peek_ && peek_->is_open(); }
  engine::Page* peek_page() const { return peek_ ? peek_->page() : nullptr; }
  engine::UiPage* peek_strip() const { return peek_ ? peek_->strip() : nullptr; }
  // "<text>|<x>,<y>", or "" while no link address shows.
  std::string link_pill_for_test() const;
  std::string peek_card_for_test() const { return peek_ ? peek_->CardBoundsForTest() : std::string(); }
  // The tab the open preview belongs to ("" = none).
  const std::string& peek_source() const { return peek_source_; }
  double peek_scale_for_test() const { return peek_ ? peek_->ScaleForTest() : 1; }
  bool peek_animating_for_test() const { return peek_ && peek_->AnimatingForTest(); }
  engine::UiPage* sidebar_resize_page_for_test() const {
    return sidebar_resize_handle_ ? sidebar_resize_handle_->page() : nullptr;
  }
  int peek_corner_masks_for_test() const { return peek_ ? peek_->CornerMasksForTest() : 0; }
  static int peek_corner_radius_for_test() { return PeekHost::CornerRadius(); }
  void PeekClickOutsideForTest() { if (peek_) peek_->PressOutsideForTest(); }
  // Esc with a preview open closes it; false when none was open.
  bool HandleEscape();
  bool site_panel_open() const { return site_panel_open_; }
  bool PopupsAllowedForTest(const std::string& url) const { return PopupsAllowedFor(url); }
  // Sets asleep/loading/host on the selectable rows (the sidebar's row JSON).
  void FillRowLiveState(std::vector<core::SidebarRow>* rows) const;
  // Split view (ui/split/split_window.cc, spec/split-view.md). The selected
  // tab is the focused pane; every pane of its split is on screen.
  // A split row (or a pane) selects its most recently used pane.
  bool split_shown() const { return split_ && split_->shown(); }
  SplitView* split_view() const { return split_.get(); }
  // The split holding the selected tab ("" = none).
  std::string selected_split() const;
  // Makes |other| a pane beside |base| (see core::Store::MakeSplit); false
  // (with a toast saying why) when refused.
  bool MakeSplitOf(const std::string& base, const std::string& other,
                   bool other_first = false, std::optional<bool> stacked = std::nullopt);
  // Alt+=: the command bar picks a tab (or an address) to open beside
  // the selected tab.
  void OpenSplitPick();
  void SplitBesideNewTab(const std::string& url);
  bool split_pick() const { return bar_split_; }
  // The person put the keyboard in |tab_id| (a click in a pane).
  void PaneFocused(const std::string& tab_id);
  // A short message in the sidebar ("Favorites can’t go in a split view").
  void Toast(const std::string& text);
  const std::string& last_toast() const { return last_toast_; }
  // Test runs: the last system action a command took ("folder" for config.open).
  const std::string& last_action() const { return last_action_; }
  // Find on page (ui/find/find_window.cc): Ctrl+F, Ctrl+G, F3 ...
  FindBar* find_bar() const { return find_.get(); }
  bool find_open() const { return find_ && find_->is_open(); }
  // Import from Another Browser (ui/import/): the card, normal windows only.
  ImportCard* import_card() const { return import_.get(); }
  // Settings (ui/settings/): Ctrl+, the card, normal windows only.
  SettingsCard* settings_card() const { return settings_.get(); }
  bool settings_open() const { return settings_ && settings_->is_open(); }
  // A setting changed (here or in another window): redraws what shows it.
  void SettingsChanged();
  // keybindings.json changed: reread it (|read_disk|) and register this
  // window's accelerators again.
  void ReloadKeys(bool read_disk);
  static core::Keybindings& SharedKeys();
  // Tests: the address the last typed text or bar choice made this window load.
  const std::string& last_load_for_test() const { return last_load_; }
  // The live page of a tab (nullptr when not loaded).
  engine::Page* PageFor(const std::string& item_id) const;
  size_t LivePageCount() const { return pages_.size(); }

  CefRefPtr<CefWindow> cef_window() const { return window_; }
  bool new_tab_mode() const { return command_bar_mode() == "new"; }
  // "Private", or the current space's icon and name.
  std::string space_title() const;
  // For tests: where the Wayland hover sensor is (empty when not shown or not
  // used) and the sidebar overlay's visible bounds.
  CefRect hover_sensor_bounds() const {
    return hover_sensor_overlay_ && hover_sensor_overlay_->IsVisible() ? hover_sensor_overlay_->GetBounds() : CefRect();
  }
  CefRect page_sensor_bounds() const {
    return page_sensor_overlay_ && page_sensor_overlay_->IsVisible() ? page_sensor_overlay_->GetBounds() : CefRect();
  }
  CefRect sidebar_overlay_bounds() const {
    return sidebar_overlay_ ? sidebar_overlay_->GetBounds() : CefRect();
  }
  // The HTML sidebar's page (tests drive and read it through DevTools).
  engine::UiPage* sidebar_page() const {
    return sidebar_ ? sidebar_->page() : nullptr;
  }

  // For tests: what the app last gave the sidebar (the address box text and
  // the tab rows' titles); channel/shell tests compare the page's DOM to it.
  std::string address_text() const { return sidebar_->address_text(); }
  bool not_secure_shown() const { return sidebar_->not_secure_shown(); }
  // For tests: "sidebar=<w> content=<w>" from the laid-out views.
  std::string LayoutForTest() const;
  // Test runs: native SetBounds calls on the sidebar overlay so far.
  int SidebarBoundsSetsForTest() const { return sidebar_bounds_sets_; }
  // The sidebar's right edge and the page card's left one (they glide together).
  CefPoint SidebarGlideForTest() const {
    CefRect card;
    CardRect(&card);
    return CefPoint(sidebar_overlay_ ? sidebar_overlay_->GetBounds().width : -1, card.x);
  }
  bool SidebarGlidingForTest() const { return sidebar_docking_; }
  double BackdropMixForTest() const { return backdrop_ ? backdrop_->mix_for_test() : 1; }
  bool BarOverlayVisibleForTest() const { return bar_overlay_ && bar_overlay_->IsVisible(); }
  CefSize PeekPageSizeForTest() const {
    engine::Page* page = peek_ ? peek_->page() : nullptr;
    return page && page->view() ? page->view()->GetSize() : CefSize();
  }
  // Tests: the floating sidebar's shadow overlay (empty while hidden).
  CefRect float_shadow_bounds_for_test() const {
    return float_shadow_overlay_ && float_shadow_overlay_->IsValid() && float_shadow_overlay_->IsVisible()
               ? float_shadow_overlay_->GetBounds() : CefRect();
  }
  std::vector<std::string> sidebar_titles() const {
    return sidebar_->RowTitles();
  }

  // WindowActions
  void SelectTab(const std::string& item_id) override;
  void RefreshUpdate();
  void SetAutomaticUpdateChecks(bool enabled) override {if(!ctx_.is_private) ctx_.host->SetAutomaticUpdateChecks(enabled);}
  void CheckForUpdates() override {if(!ctx_.is_private) ctx_.host->CheckForUpdates();}
  void InstallUpdate() override {if(!ctx_.is_private) ctx_.host->InstallUpdate();}
  void SidebarDragRegions(const std::vector<CefDraggableRegion>& regions) override { drag_regions_ = regions; ApplyDragRegions(); }
  void ApplyDragRegions();
  void SidebarClosed() override;
  void SidebarAction(const core::ui_channel::Message& message) override;
  void MediaAction(const core::ui_channel::Message& message) override;
  void MotionFrame(int run, double at_ms) override;
  void AskAnswer(const core::ui_channel::Message& message) override;
  void LibraryAction(const core::ui_channel::Message& message) override;
  void SiteControl(const core::ui_channel::Message& message) override;
  void SitePanelAction(const core::ui_channel::Message& message) override;
  void SelectSpace(const std::string& id);
  void SpaceDeleted(const std::string& id, const std::string& replacement,
                    const std::vector<std::string>& tabs);
  void ReloadSpacePages(const std::string& id, const std::vector<std::string>& tabs);
  void SynchronizeSidebar();
  // The Library (ui/library/): "downloads", "history" or "archive".
  void ShowLibrary(const std::string& section);
  // The downloads list or history changed (app/library_data.h).
  void RefreshDownloads();
  void RefreshHistory();
  // A download of tab |tab_id| is going ahead (engine id |engine_id|): its
  // icon flies from the last click to the Library button or the capsule, and
  // the strip, ring and capsule leave it out until it lands.
  void PageDownloadStarted(const std::string& tab_id, uint32_t engine_id, const std::string& name);
  // The capsule follows the sidebar mode, the rows and the page card.
  void UpdateDownloadsFx();
  DownloadFx* download_fx() const { return fx_.get(); }
  const std::string& sidebar_mode() const { return sidebar_mode_; }
  // Tests: where a flight starts (window coordinates); unset = the pointer.
  void SetFlightStartForTest(CefPoint p) { fx_click_test_ = p; fx_click_test_set_ = true; }
  // Tests: the Library button's centre as the app estimates it.
  CefPoint LibraryButtonPointForTest() const { return LibraryButtonPoint(); }
  int fx_inflight_count() const { return static_cast<int>(fx_inflight_.size()); }
  // Puts every eligible background tab of this window to sleep (the same
  // protections as idle sleep); returns how many went.
  size_t SleepTabs(core::SleepTrigger trigger, const std::string& space_id = {});
  // Free Up Memory (tabs.sleepNow): this window's share; the app sums every
  // window's and shows the line (WindowHost::FreeUpMemory).
  // Memory pressure (app/shell): warning/critical sleep policy, no toast.
  size_t RelieveMemoryPressure(core::SleepTrigger trigger);
  // Shows "Put N tabs to sleep" in the sidebar (revealing a hidden one).
  void FreeUpMemoryDone(size_t slept);
  void MaintainTabs(bool manual_archive = false, bool manual_sleep = false, bool include_sleep = true);
  std::set<std::string> VisibleTabs() const;
  // The page closes, its tab stays (asleep). Whether it may is asked before.
  void SleepPage(const std::string& id);
  // The same for tabs nobody chose one by one: a page with unsaved changes
  // stays awake, without a question.
  void SleepPageIfSaved(const std::string& id);
  // Asks every page of these tabs (and a preview over one of them) whether it
  // may go; |then| runs once all said yes, at once when none has a say. One
  // Cancel and nothing happens to any of them.
  // A tab whose page is in another window is asked about there. |otherwise|
  // runs after a Cancel.
  void ConfirmTabs(const std::vector<std::string>& ids, std::function<void()> then,
                   std::function<void()> otherwise = nullptr);
  // Clear: every unpinned tab of the current space closes, one after the
  // other; one with unsaved changes is asked about, and stays after a Cancel.
  void ClearToday();
  // May the whole window close? Running downloads it would end are asked
  // about first (|ask_downloads|), then every page. Nothing is taken apart
  // before the answer is yes, so Cancel leaves the window as it was.
  void ConfirmClose(std::function<void(bool ok)> done, bool ask_downloads);
  // Closes without asking anything (Aureo is quitting and has asked).
  void CloseNow();
  bool confirming_close() const { return confirming_close_; }
  // A page filling the screen (the Fullscreen API); "" when none.
  const std::string& fullscreen_tab() const { return fullscreen_tab_; }
  bool sidebar_on_screen() const { return sidebar_overlay_ && sidebar_overlay_->IsVisible(); }
  bool TabCanSleepNow(const std::string& id) const;
  bool CanMoveAcrossProfiles(const std::string& item_id,
                             const std::optional<std::string>& target_profile) const;
  bool TogglePinItem(const std::string& item_id);
  bool ToggleFavoriteItem(const std::string& item_id);
  bool DuplicateTab(const std::string& item_id);
  bool CopyTabUrl(const std::string& item_id);
  bool CopyLinkText(const std::string& url);
  bool MoveItemToSpace(const std::string& item_id, const std::string& space_id);
  void SleepItem(const std::string& item_id);
  void SleepOtherTabs(const std::string& item_id);
  void CloseTab(const std::string& item_id) override;
  void StartNewTab() override;
  void GoBack() override;
  void GoForward() override;
  void Reload(bool ignore_cache = false) override;
  void SubmitAddress(const std::string& text, bool in_new_tab) override;
  void CancelAddress() override;
  std::string AddressForEditing() const override;
  void CopyCurrentUrl() override;
  void CopyClipboardReady() override;

  // PeekActions
  void PeekClose() override { DismissPeek(); }
  void PeekEnded() override { ClosePeek(); }
  engine::PageObserver::NewPage PeekWantsPage(const std::string& url, bool foreground) override;
  void PeekPageOpened(std::unique_ptr<engine::Page> page, const std::string& url,
                      engine::PageObserver::NewPage as) override {
    PageOpened(std::move(page), url, as);
  }
  void PeekExpand() override { ExpandPeek(); }
  void PeekNewTab(const std::string& url, bool foreground) override;
  void PeekPieceClosed() override { if (closing_window_ && window_ && !destroyed_) window_->Close(); }
  void PeekSplit() override;
  void PeekLoaded(const std::string& url, const std::string& title) override { PageLoadFinished(url, title); }

  // SplitActions
  void SplitDragged(size_t divider, const std::string& phase, double delta) override;
  void SplitResizeDone() override;
  bool FocusSplitDivider();
  void SplitPieceClosed() override { if (closing_window_ && window_ && !destroyed_) window_->Close(); }

  // FindHost
  engine::Page* FindPage() override;
  bool FindHasPage(engine::Page* page) override;
  void FindLook(std::vector<std::string>* colors, std::string* background) override;
  void FindOpenChanged(bool open) override;
  void FindGiveBack() override { CancelAddress(); }
  void FindPieceClosed() override { if (closing_window_ && window_ && !destroyed_) window_->Close(); }

  // DownloadFxHost (ui/library/library_window.cc, ui/downloads/download_fx.*)
  void FxLook(std::vector<std::string>* colors, std::string* background) override;
  void FxOpenLibrary() override { ShowLibrary("downloads"); }
  void FxPieceClosed() override { if (closing_window_ && window_ && !destroyed_) window_->Close(); }

  // ImportHost (ui/import/import_window.cc)
  void ImportLook(std::vector<std::string>* colors, std::string* background) override;
  core::importer::Counts ImportApply(const core::importer::Plan& plan) override;
  void ImportGiveBack() override { CancelAddress(); }
  void ImportPieceClosed() override { if (closing_window_ && window_ && !destroyed_) window_->Close(); }

  // SettingsHost (ui/settings/settings_window.cc)
  void SettingsLook(std::vector<std::string>* colors, std::string* background) override;
  const core::Settings& SettingsNow() const override { return *ctx_.settings; }
  std::string SettingsUpdateJson() override;
  bool SettingsUbolAvailable() override;
  std::string SettingsSetBool(const std::string& name, bool value) override;
  std::string SettingsSetNumber(const std::string& name, double value) override;
  std::string SettingsSetSearch(const std::string& name, const std::string& tmpl) override;
  std::string SettingsSetFallback(const std::string& name) override;
  void SettingsUnblock(const std::string& site) override;
  void SettingsUpdateCheck() override { CheckForUpdates(); }
  void SettingsUpdateInstall() override { InstallUpdate(); }
  void SettingsUpdateAutomatic(bool enabled) override { SetAutomaticUpdateChecks(enabled); }
  void SettingsBlockingShown() override;
  void SettingsOpenClear() override;
  void SettingsOpenImport() override;
  void SettingsOpenUbol() override;
  void SettingsFreeMemory() override;
  std::string SettingsListChange(const std::string& list, const std::string& site, bool add) override;
  size_t SettingsZoomSites() override;
  void SettingsZoomReset() override;
  size_t SettingsHistoryPages() override;
  void SettingsOpenHistory() override;
  void SettingsEmptyCache(std::function<void()> done) override;
  void SettingsWebsiteDataList(std::function<void(std::vector<core::WebsiteDataRow>)> done) override;
  void SettingsWebsiteDataRemove(const std::vector<std::string>& sites,
                                 std::function<void()> done) override;
  std::vector<core::settings_edit::ShortcutRow> SettingsShortcuts() override;
  core::settings_edit::ShortcutCheck SettingsShortcutChange(ShortcutOp op, const std::string& command,
                                                            const std::string& stroke) override;
  platform::DefaultBrowserInfo SettingsDefaultBrowser() override;
  std::string SettingsMakeDefaultBrowser() override;
  void SettingsDrmStatus(bool* enabled, bool* restart_required, std::string* status) override;
  std::string SettingsSetDrm(bool enabled) override;
  void SettingsRecording(bool on) override;
  void SettingsGiveBack() override { CancelAddress(); }
  void SettingsPieceClosed() override { if (closing_window_ && window_ && !destroyed_) window_->Close(); }

  // CommandBarActions
  core::SuggestInput BarSuggestInput(const std::string& text) override;
  bool BarSearchSuggestionsEnabled() const override {
    return !ctx_.is_private && ctx_.settings->searchSuggestions;
  }
  std::string BarSearchTemplate() const override {
    return ctx_.settings->searchEngineURL;
  }
  void BarGo(const std::string& url) override;
  void BarSelectTab(const std::string& id) override;
  void BarRunCommand(const std::string& id) override;
  void BarSubmit(const std::string& text) override;
  void BarCancelled() override;
  void BarRowsChanged(size_t rows) override;
  void SwitcherReleased() override;
  void SwitcherPicked(const std::string& id) override;
  void SwitcherCancelled() override;

  // CefWindowDelegate
  void OnWindowCreated(CefRefPtr<CefWindow> window) override;
  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override;
  void OnWindowFullscreenTransition(CefRefPtr<CefWindow> window, bool is_completed) override;
  bool CanClose(CefRefPtr<CefWindow> window) override;
#if defined(__linux__)
  bool GetLinuxWindowProperties(CefRefPtr<CefWindow>,
                                CefLinuxWindowProperties& properties) override {
    return FillLinuxWindowIdentity(properties);
  }
#endif
#if defined(__linux__)
  bool IsFrameless(CefRefPtr<CefWindow>) override { return true; }
#endif
  CefRect GetInitialBounds(CefRefPtr<CefWindow> window) override;
  void OnWindowActivationChanged(CefRefPtr<CefWindow> window, bool active) override;
  cef_show_state_t GetInitialShowState(CefRefPtr<CefWindow> window) override;
  cef_runtime_style_t GetWindowRuntimeStyle() override;
  bool OnAccelerator(CefRefPtr<CefWindow> window, int command_id) override;
  void OnThemeChanged(CefRefPtr<CefView> view) override;
  CefSize GetPreferredSize(CefRefPtr<CefView> view) override;
#if defined(__linux__)
  void OnWindowBoundsChanged(CefRefPtr<CefWindow> window, const CefRect& new_bounds) override;
  // Rounds the window's corners; |delayed_pass| is the posted re-application.
  void ApplyCorners(bool delayed_pass);
#endif
  void OnLayoutChanged(CefRefPtr<CefView> view, const CefRect& bounds) override;

 private:
  class TabObserver;
  struct Live {
    std::unique_ptr<TabObserver> observer;
    std::unique_ptr<engine::Page> page;
  };

  // Page reports (through TabObserver).
  void PageAddress(const std::string& id, const std::string& url,
                   bool is_error_page);
  void PageTitle(const std::string& id, const std::string& title);
  void PageLoading(const std::string& id);
  void PageClosed(TabObserver* observer);
  void PageLoadFinished(const std::string& url, const std::string& title);
  // ui/library/library_window.cc
  void RevealSidebarForLibrary();
  void SendHistory(bool open);
  void SendDownloads(bool open);
  // Questions from pages (core/asks.h): one card in the sidebar at a time.
  bool PageAsk(const std::string& tab_id, const core::asks::Request& request);
  void PageAskEnded(const std::string& tab_id, const std::string& ask_id);
  void ClearAsk();
  // Site controls (ui/sidebar/sitecontrols_window.cc): blocking toggle for the
  // selected tab's site, Clear Browsing Data, Forget This Site.
  void PushSiteControls();
  void ShowClearData();
  // Site button and panel (ui/sidebar/sitepanel_window.cc).
  void PushSiteButton();
  void PagePopupsChanged(const std::string& tab_id, bool blocked_now);
  void OpenSitePanel(bool by_itself);
  void CloseSitePanel();
  void PushSitePanel(bool by_itself);
  bool PopupsAllowedFor(const std::string& page_url) const;
  void AttachPopupCheck(engine::Page* page);
  bool RunBrowserCommand(const std::string& id);
  bool SetSiteBlocking(const std::string& tab_id, const std::string& url, bool off, std::string* site);
  // ui/page_tools.cc: New Folder, Edit Space Theme, full screen, developer
  // tools, Translate Page, and the link address pill.
  bool RunPageTool(const std::string& id);
  void PageLinkHover(const std::string& item_id, const std::string& url);
  void HideLinkPill();
  void CloseLinkPill();
  std::shared_ptr<class LinkPill> link_pill_;

  void ShowPage(const std::string& item_id);
  // Split view (ui/split/split_window.cc).
  void EnsurePage(const std::string& item_id);
  // Starts a tab's page without showing it (a link opened in the background).
  void LoadInBackground(const std::string& item_id);
  void LayoutPanes();
  void NoteFocusRequest(const std::string& item_id);
  void RetirePage(const std::string& item_id);
  // One live page per tab: |page| becomes |item_id|'s here; this window hands
  // over a page that is not on screen; the window holding a page of |ids|
  // when this one holds none (nullptr otherwise).
  void AttachPage(const std::string& item_id, std::unique_ptr<engine::Page> page);
  std::unique_ptr<engine::Page> GiveUpPage(const std::string& item_id);
  MainWindow* OnlyElsewhere(const std::vector<std::string>& ids) const;
  bool WouldPeek(const std::string& tab_id, const std::string& url, bool shift) const;
  void PageClosesItself(TabObserver* observer);
  void ClearNext(std::vector<std::string> items);
  std::string raise_for_ask_;  // another window closes this tab: its question brings us forward
  // ui/leave_window.cc
  void CloseTabNow(const std::string& item_id);
  void CloseAndUnpinNow(const std::string& item_id);
  void SleepItemNow(const std::string& item_id);
  void ArchiveDueTabs(double hours, const std::set<std::string>& unsaved);
  void StepClose();
  void FinishConfirmClose(bool ok);
  bool AskInWindow(core::asks::Request request, std::function<void(bool)> done);
  void ShowAskCard(const core::asks::Request& request);
  // ui/fullscreen_window.cc
  void PageFullscreen(const std::string& tab_id, bool on);
  void LeaveFullscreen();
  void ApplyFullscreen();
  void ClosePaneTab(const std::string& item_id);
  void CloseSplitItem(const std::string& split_id);
  void CloseAndUnpinItem(const std::string& item_id);
  void SeparateSplit(const std::string& split_id);
  void StepPane(int offset);
  void SwitchSplitLayout();
  void SwapPanes();
  void RemoveSelectedFromSplit();
  void AfterSplitChange(const std::optional<std::string>& select);
  double SplitMinFraction() const;
  void PlacePeek();
  void SetPeekEscape(bool on);
  // Esc is held while a preview or the find bar is open.
  void SyncEscape();
  // Find on page: tab/split changes close or retarget the bar.
  void FindSelectionChanging(const std::string& next);
  void FindTabLeaving(const std::string& item_id);
  void FindCheckContext();
  std::shared_ptr<engine::Profile> ProfileForTab(const std::string& item_id) const;
  void Refresh();
  void PushSidebar();
  void ApplySurroundColor();
  void LayoutSidebar();
  // The area overlays are placed in. On Windows the window's own bounds also
  // hold the title bar and borders.
  CefSize ClientSize() const;
  int SidebarWidth() const;
  class SidebarResizeHandle : public engine::UiPageObserver {
   public:
    SidebarResizeHandle(MainWindow* window, bool is_private);
    void Attach(CefRefPtr<CefWindow> window);
    void Place(const CefRect& bounds);
    void UpdateBackdrop(const std::string& color, bool theme_changed);
    void BeginClose();
    bool closed() const { return page_->closed(); }
    CefRect bounds() const;
    void PushStyle(bool force = false);
    // Puts the keyboard on the edge (its arrow keys resize).
    bool Focus();
    engine::UiPage* page() const { return page_.get(); }

   private:
    void OnUiMessage(const core::ui_channel::Message& message) override;
    void OnUiCrashed() override;
    void OnUiClosed() override;

    MainWindow* window_;
    std::unique_ptr<engine::UiPage> page_;
    CefRefPtr<CefOverlayController> overlay_;
    std::string color_;
    CefRect painted_bounds_;
    CefSize painted_window_;
    float painted_scale_ = 0;
  };
  void CreateSidebarResizeHandle();
  void PlaceSidebarResizeHandle(const CefRect& sidebar);
  void ResizeSidebar(const std::string& phase, double delta);
  void ApplySidebarResizeFrame();
  void WatchSidebar();
  std::string ThemeSurround() const;
  bool SystemIsDark() const;
  void ScheduleMaintenance(int64_t delay_ms);
  void UpdateTitle();
  void ScheduleSidebarRebuild();
  std::optional<std::string> UrlOf(const std::string& item_id) const;
  void SetIcon();
  void LoadAddress(const std::string& url, bool in_new_tab);
  // ui/commandbar/commandbar_window.cc
  static constexpr int kAcceleratorBase = 1000;
  static constexpr int kPeekEscapeId = 900;  // Esc, only while a preview is open
  void RegisterShortcuts();
  void PlaceBar();
  void LeaveBar();
  core::Bangs& BangsTable();
  std::vector<std::string> CycleOrder() const;
  void CycleTabs(bool forward, bool physical);
  void ShowSwitcher();
  void HideSwitcher();
  void OnTabSelected(const std::optional<std::string>& previous, const std::string& id);
  void StepTab(bool forward);
  void SelectNumbered(size_t n);

  WindowContext ctx_;
  CefRefPtr<CefWindow> window_;
  std::unique_ptr<SidebarHost> sidebar_;
  CefRefPtr<CefPanel> sidebar_spacer_;
  CefRefPtr<CefOverlayController> sidebar_overlay_;
  CefRefPtr<CefPanel> sidebar_holder_;  // the overlay's view; clips the full-width sidebar while it slides
  std::unique_ptr<PeekHost> peek_;
  std::string peek_source_;
  std::unique_ptr<FindBar> find_;
  // Download flight and capsule (created with the window, pages on first use).
  std::unique_ptr<DownloadFx> fx_;
  std::set<uint32_t> fx_inflight_;  // downloads whose icon is still in the air
  std::string fx_state_json_;       // the last downloads.state sent
  int fx_strip_rows_ = 0;
  CefPoint fx_click_test_{0, 0};
  bool fx_click_test_set_ = false;
  CefPoint LibraryButtonPoint() const;
  bool CardRect(CefRect* out) const;
  // Site icons: a page reported one; the hosts already sent to the sidebar
  // page and the store generation they came from.
  void PageIcon(const std::string& host, const std::string& png);
  void PushIcons(const std::vector<core::SidebarRow>& rows);
  // The icons of |hosts| to an overlay page (command bar, switcher), all at
  // once and replacing what it had. Never in a private window.
  void SendIcons(engine::UiPage* page, const std::vector<std::string>& hosts);
  std::set<std::string> icons_sent_;
  uint64_t icons_generation_ = ~0ULL;
  // The sidebar media player (ui/sidebar/media_host.cc): the source tab, the
  // tabs playing now, and the last state sent.
  void PageMedia(const std::string& item_id);
  void PushMedia();
  std::string media_source_;
  std::set<std::string> media_playing_;
  std::string media_sent_;
  std::string find_split_;  // the split (or "") the bar opened in
  std::unique_ptr<ImportCard> import_;  // normal windows only
  bool site_panel_open_ = false;        // the site panel is showing
  int64_t site_panel_ms_ = 0;           // when it opened
  std::set<std::string> private_popup_sites_;  // pop-up allowances of this private window; never saved
  std::unique_ptr<SettingsCard> settings_;  // normal windows only
  std::string last_load_;
  std::unique_ptr<CommandBarHost> bar_;
  CefRefPtr<CefOverlayController> bar_overlay_;
  core::TabRecency recency_;
  uint64_t last_activated_ = 0;
  bool cycling_select_ = false;
  std::string cycle_modifier_ = "Control", last_command_;
  size_t bar_switcher_count_ = 0;
  // The command bar's list height follows a critically damped spring (the
  // Mac's setListHeight); its top edge never moves. BarBounds() is the target.
  motion::Spring bar_height_;
  motion::Tween bar_leaving_;  // the closed bar's picture going
  bool bar_placed_ = false;
  CommandBarHost::Mode bar_placed_mode_ = CommandBarHost::Mode::kHidden;
  std::vector<std::string> accel_strokes_;
  std::vector<core::HistoryEntry> bar_history_;
  // The space's gradient behind everything (the Mac's ThemeBackgroundView):
  // the strips around the card and the hidden sidebar's edge show it. It
  // outlives the card, whose corners are cut from it.
  std::unique_ptr<Backdrop> backdrop_;
  CefRefPtr<CefPanel> frame_;    // the page card and the backdrop around it
  CefRefPtr<CefPanel> card_row_; // inside it: the card and the right strip
  CefRefPtr<CefPanel> content_;  // the page card
  CefRefPtr<CefPanel> area_;     // inside it: every page view, placed by LayoutPanes
  std::unique_ptr<SplitView> split_;
  std::vector<double> drag_base_;
  std::string last_toast_, last_action_;
  bool bar_split_ = false, prepare_pending_ = false;
  bool pending_copy_ = false;
  // The pane the app last asked to take the keyboard, and when: a pane that
  // takes it by itself right after (a page finishing creation) is not a click.
  std::string focus_target_;
  int64_t focus_asked_ms_ = 0;
  std::unique_ptr<RoundedCard> rounded_card_;
  std::string surround_;
  void ShowArchive(const std::string& message);
  void ChangeArchivedTab(const core::ui_channel::Message& request);
  std::string archive_snapshot_, archive_generation_;
  // Library: the section the dialog last showed, the History search text,
  // the row ids sent (row id -> address; download ids) and a status line.
  std::string library_section_, history_query_, library_message_;
  std::map<std::string, std::string> history_ids_;
  std::set<std::string> download_ids_;
  bool forget_busy_ = false, strip_refresh_pending_ = false;
  std::string sidebar_mode_ = "pinned";
  bool sidebar_watch_ = false, sidebar_hold_ = false;
  // The sidebar view slides natively: it keeps its full width and moves, so
  // only the visible part is on screen and the UI browser is never resized
  // mid-slide. Visible width while sliding, and whether a hide is under way
  // (the mode stays "peeking" until it lands).
  std::unique_ptr<SidebarResizeHandle> sidebar_resize_handle_;
  std::optional<int> sidebar_resize_start_;
  std::optional<int> sidebar_resize_width_;
  int sidebar_resize_target_ = 0;
  bool sidebar_resize_frame_pending_ = false;
  motion::Tween sidebar_tween_;
  std::vector<CefDraggableRegion> drag_regions_;
  bool sidebar_sliding_ = false, sidebar_hiding_ = false, sidebar_slide_done_ = false;
  int sidebar_slide_width_ = 0;
  // Patched CEF (a see-through sidebar page, engine::UiPage::transparent()):
  // the page moves its own surface on its compositor instead; natively the
  // view is only widened for the slide and narrowed once hidden. The
  // generation drops a landing that a newer slide or mode change replaced.
  bool sidebar_compositor_ = false;
  int sidebar_slide_generation_ = 0;
  // Pinning or hiding (Ctrl+S): the sidebar and the page card glide together,
  // both natively. The width the page leaves free meanwhile, and a reveal
  // asked for while hiding (it follows the landing).
  std::string surround_space_;  // the space the backdrop shows
  bool sidebar_docking_ = false, sidebar_dock_hide_ = false, sidebar_peek_after_dock_ = false;
  int sidebar_dock_width_ = 0;
  int sidebar_frames_run_ = 0;  // names the slide the sidebar page counts frames for
  int ReservedSidebarWidth() const;
  void StartSidebarDock(bool hide);
  void EndSidebarDock();
  void LandSidebarDock();
  void FollowDisplay();
  void StartSidebarSlide(bool hide);
  void LandSidebarSlide(bool hide);
  void LandCompositorSlideLater(int generation, bool hide, int ms);
  int SidebarSlideMs() const;
  int sidebar_bounds_sets_ = 0;  // test runs read it: native resizes of the overlay
  // Without a global cursor (native Wayland) a transparent native strip senses
  // the pointer: just inside the window's 4 px resize zone while hidden (that
  // zone never passes events to an overlay), and as the exit tolerance beside
  // the revealed sidebar. The app then decides reveal and hide itself.
  CefRefPtr<CefButton> hover_sensor_;
  CefRefPtr<CefOverlayController> hover_sensor_overlay_;
  CefRefPtr<CefLabelButton> float_shadow_;
  CefRefPtr<CefOverlayController> float_shadow_overlay_;
  CefRect float_shadow_painted_;
  float float_shadow_scale_ = 0;
  // Revealed (Wayland): the page beyond the exit tolerance. The pointer on it
  // is outside the sidebar for certain, however fast it got there (a flick
  // can skip the narrow tolerance strip, and the page cannot see the pointer
  // on its move area). Gone once the sidebar hides, or while it is held.
  CefRefPtr<CefButton> page_sensor_;
  CefRefPtr<CefOverlayController> page_sensor_overlay_;
  std::shared_ptr<bool> sensor_alive_;
  // False once the window is destroyed: a Picture in Picture result may arrive later.
  std::shared_ptr<bool> pip_alive_ = std::make_shared<bool>(true);
  bool sensor_hovered_ = false, sensor_at_edge_ = false, sidebar_pointer_in_ = false;
  int64_t sensor_placed_ms_ = 0;
  int hide_generation_ = 0;
  void CreateHoverSensor();
  // The floating sidebar's shadow (the Mac's, beside its right edge): an
  // inert image overlay, shown while it rests revealed.
  void CreateFloatShadow();
  void PlaceFloatShadow(const CefRect& sidebar, bool show);
  bool UsesHoverSensor() const { return static_cast<bool>(hover_sensor_overlay_); }
  void PlaceHoverSensor();
  void UpdateSensorHide();
 public:
  void HoverSensorChanged(bool hovered);
  void HoverSensorPressed();
  void PageSensorChanged(bool hovered);
 private:
  std::string ask_tab_, ask_id_;  // the tab asking, the question showing
  bool ask_open_ = false;         // keeps a hidden sidebar out while it shows
  std::string pending_forget_site_;  // site offered in the Forget This Site dialog
  int64_t sidebar_outside_since_ = 0;
  std::map<std::string, Live> pages_;
  std::vector<Live> closing_;
  bool rebuild_pending_ = false;
  bool closing_window_ = false;
  // ConfirmClose: who waits, the pages that said yes, whether the downloads
  // were asked about; and the answer CanClose acts on.
  bool confirming_close_ = false, close_ok_ = false, close_ask_downloads_ = false;
  std::vector<std::function<void(bool)>> close_waiters_;
  std::set<engine::Page*> close_asked_;
  std::function<void(bool)> window_ask_;  // the card's question is the window's own
  // The tab whose page fills the screen; the backdrop strips it hides; the
  // window was fullscreen already.
  std::string fullscreen_tab_;
  std::vector<CefRefPtr<CefView>> strips_;
  bool fullscreen_before_ = false, fullscreen_changing_ = false;
  bool corner_pending_ = false;
  bool destroyed_ = false;
  IMPLEMENT_REFCOUNTING(MainWindow);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_MAIN_WINDOW_H_
