#include "ui/main_window.h"

#include "app/library_data.h"

#include <algorithm>
#include <chrono>

#include "include/cef_image.h"
#include "include/cef_color_ids.h"
#include "core/theme.h"
#include "ui/sidebar/pointer.h"
#include "include/cef_task.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_fill_layout.h"
#include "include/views/cef_panel_delegate.h"

#include "core/codec.h"
#include "core/json.h"
#include "core/typed_url.h"
#include "core/ui_channel.h"
#include "platform/platform.h"

namespace birch::ui {

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

void PostUi(std::function<void()> fn) {
  CefPostTask(TID_UI, new FnTask(std::move(fn)));
}

// "#RRGGBB" (from core::ui_channel::SurroundColor) -> an opaque CEF colour.
cef_color_t ColorFromHex(const std::string& hex) {
  unsigned v = 0;
  for (size_t i = 1; i < hex.size() && i < 7; ++i) {
    char c = hex[i];
    v = v * 16 + static_cast<unsigned>((c >= '0' && c <= '9')   ? c - '0'
                                       : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                                       : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                                                                : 0);
  }
  return CefColorSetARGB(255, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

// Seconds since 1970 with sub-second precision (split view's "used" stamps).
double NowDouble() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// The page card's inset from the window edge (Arc's look), see kCardBorder.
constexpr int kCardInset = kCardBorder;

// The holder of a see-through sidebar must be see-through too; CEF puts an
// opaque default back on theme changes.
class ClearPanelDelegate : public CefPanelDelegate {
 public:
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }
 private:
  IMPLEMENT_REFCOUNTING(ClearPanelDelegate);
};

}  // namespace

class MainWindow::TabObserver : public engine::PageObserver {
 public:
  TabObserver(MainWindow* window, std::string id)
      : window_(window), id_(std::move(id)) {}
  const std::string& id() const { return id_; }

  void OnPageAddress(const std::string& url, bool is_error_page) override {
    window_->PageAddress(id_, url, is_error_page);
  }
  void OnPageTitle(const std::string& title) override {
    window_->PageTitle(id_, title);
  }
  void OnPageLoading(bool, bool, bool) override { window_->PageLoading(id_); }
  void OnPageLoadFinished(const std::string& url, const std::string& title) override {
    window_->PageLoadFinished(url, title);
  }
  void OnPageCrashed() override {
    window_->PageFullscreen(id_, false);
    window_->PageLoading(id_);
  }
  void OnPageFullscreen(bool on) override { window_->PageFullscreen(id_, on); }
  std::string PageSearchName() override { return window_->ctx_.settings->searchEngineName; }
  void OnPageSearch(const std::string& text) override {
    window_->LeaveFullscreen();
    window_->NewTab(core::SearchUrl(window_->ctx_.settings->searchEngineURL, text), true);
  }
  bool PageCanCopy() override {
    return window_->sidebar_ && window_->sidebar_->page()->ready();
  }
  void OnPageCopyLink(const std::string& url) override { window_->CopyLinkText(url); }
  void OnPageClosed() override { window_->PageClosed(this); }
  void OnPageWantsNewTab(const std::string& url, bool foreground) override {
    window_->OpenLinkInNewTab(url, foreground);
  }
  NewPage OnPageWantsPage(const std::string& url, bool foreground, bool gesture,
                          bool shift) override {
    return window_->WantsPage(id_, url, foreground, gesture, shift);
  }
  void OnPageOpened(std::unique_ptr<engine::Page> page, const std::string& url,
                    NewPage as) override {
    window_->PageOpened(std::move(page), url, as);
  }
  bool OnPageClosesItself() override {
    window_->PageClosesItself(this);
    return true;
  }
  bool OnPageLinkClicked(const std::string& url, bool shift) override {
    return window_->PeekLinkClicked(id_, url, shift);
  }
  bool OnPageAsk(const core::asks::Request& request) override {
    return window_->PageAsk(id_, request);
  }
  void OnPageAskEnded(const std::string& ask_id) override {
    window_->PageAskEnded(id_, ask_id);
  }
  void OnPageFocused() override { window_->PaneFocused(id_); }
  void OnPagePopupsChanged(bool blocked_now) override {
    window_->PagePopupsChanged(id_, blocked_now);
  }
  void OnPageIcon(const std::string& host, const std::string& png) override {
    window_->PageIcon(host, png);
  }
  void OnPageMedia() override { window_->PageMedia(id_); }
  void OnPageDownloadStarted(uint32_t id, const std::string& name) override {
    window_->PageDownloadStarted(id_, id, name);
  }
  void OnPageLinkHover(const std::string& url) override { window_->PageLinkHover(id_, url); }

 private:
  MainWindow* window_;
  std::string id_;
};

MainWindow::MainWindow(WindowContext context) : ctx_(std::move(context)) {}

MainWindow::~MainWindow() = default;

void MainWindow::Open() {
  CefWindow::CreateTopLevelWindow(this);
}

void MainWindow::Close() {
  if (window_ && !window_->IsClosed()) {
    window_->Close();
  }
}

void MainWindow::Activate() {
  if (window_) {
    if (window_->IsMinimized()) {
      window_->Restore();
    }
    window_->Activate();
  }
}

std::optional<std::string> MainWindow::selected_id() const {
  return ctx_.session.SelectedIn(ctx_.store->CurrentSpace(ctx_.session).id);
}

void MainWindow::OnWindowCreated(CefRefPtr<CefWindow> window) {
  window_ = window;
  window_->SetTitle(ctx_.is_private ? "Aureo Private" : "Aureo");
  SetIcon();
  CefBoxLayoutSettings row;
  row.horizontal = true;
  CefRefPtr<CefBoxLayout> layout = window_->SetToBoxLayout(row);

  sidebar_mode_ = ctx_.store->state().sidebar_collapsed ? "hidden" : "pinned";
  sidebar_ = std::make_unique<SidebarHost>(this, SidebarWidth(), ctx_.is_private);
  // One backdrop (the space's gradient and grain) behind the whole window, as
  // the Mac's: the page card sits inset on it, and the sidebar on it too.
  backdrop_ = std::make_unique<Backdrop>();
  backdrop_->SetWindow(window_);
  // Each step of a crossfade: the card's corners with it. The resize handle's
  // page paints its own strip of the backdrop, so it steps aside meanwhile
  // (the sidebar page under it fades there) and comes back in the new look.
  backdrop_->SetFadeListener([this] {
    if (destroyed_ || closing_window_) return;
    if (rounded_card_) rounded_card_->BackdropChanged();
    if (!sidebar_resize_handle_ || !sidebar_overlay_) return;
    PlaceSidebarResizeHandle(sidebar_overlay_->GetBounds());
    if (!backdrop_->fading()) sidebar_resize_handle_->UpdateBackdrop(surround_, true);
  });
  frame_ = CefPanel::CreatePanel(this);
  CefBoxLayoutSettings column;
  column.horizontal = false;
  CefRefPtr<CefBoxLayout> frame_layout = frame_->SetToBoxLayout(column);
  const auto strip = [this](const CefRefPtr<CefPanel>& parent, CefSize size) {
    strips_.push_back(backdrop_->NewPiece(size));
    parent->AddChildView(strips_.back());
  };
  strip(frame_, CefSize(1, kCardInset));
  card_row_ = CefPanel::CreatePanel(nullptr);
  CefBoxLayoutSettings row_settings;
  row_settings.horizontal = true;
  CefRefPtr<CefBoxLayout> row_layout = card_row_->SetToBoxLayout(row_settings);
  rounded_card_ = std::make_unique<RoundedCard>();
  content_ = rounded_card_->view();
  // Every page view sits in |area_| (no layout manager: LayoutPanes places
  // them), which fills the card.
  area_ = CefPanel::CreatePanel(this);
  content_->AddChildView(area_);
  split_ = std::make_unique<SplitView>(this, ctx_.is_private);
  card_row_->AddChildView(content_);
  row_layout->SetFlexForView(content_, 1);
  strip(card_row_, CefSize(kCardInset, 1));
  frame_->AddChildView(card_row_);
  frame_layout->SetFlexForView(card_row_, 1);
  strip(frame_, CefSize(1, kCardInset));
  // Under the sidebar: the strip a hidden sidebar leaves, and what shows
  // around a sidebar sliding over it.
  sidebar_spacer_ = CefPanel::CreatePanel(this);
  sidebar_spacer_->SetToFillLayout();
  sidebar_spacer_->AddChildView(backdrop_->NewPiece(CefSize(1, 1)));
  window_->AddChildView(sidebar_spacer_);
  window_->AddChildView(frame_);
  layout->SetFlexForView(frame_, 1);
  // The sidebar browser keeps its full width inside a holder that shows only
  // its visible part while it slides; see LayoutSidebar.
  sidebar_compositor_ = sidebar_->page()->transparent();
  sidebar_holder_ = CefPanel::CreatePanel(sidebar_compositor_ ? new ClearPanelDelegate() : nullptr);
  if (sidebar_compositor_) sidebar_holder_->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  sidebar_holder_->AddChildView(sidebar_->view());
  sidebar_overlay_ = window_->AddOverlayView(sidebar_holder_, CEF_DOCKING_MODE_CUSTOM, true);
  sidebar_overlay_->SetVisible(true);
  CreateFloatShadow();
  CreateHoverSensor();
  CreateSidebarResizeHandle();
  bar_ = std::make_unique<CommandBarHost>(this, ctx_.is_private);
  bar_overlay_ = window_->AddOverlayView(bar_->view(), CEF_DOCKING_MODE_CUSTOM, true);
  bar_overlay_->SetVisible(false);
  find_ = std::make_unique<FindBar>(this, ctx_.is_private);
  find_->Attach(window_);
  fx_ = std::make_unique<DownloadFx>(this, ctx_.is_private);
  fx_->Attach(window_);
  if (!ctx_.is_private) {
    import_ = std::make_unique<ImportCard>(this);
    import_->Attach(window_);
    settings_ = std::make_unique<SettingsCard>(this);
    settings_->Attach(window_);
  }
  LayoutSidebar();
  rounded_card_->Attach(window_);
  rounded_card_->SetBackdrop(backdrop_.get());
  split_->Attach(window_, area_, rounded_card_.get());
  ApplySurroundColor();

  RegisterShortcuts();
  if (std::optional<std::string> sel = selected_id()) {
    SelectTab(*sel);
  } else if (ctx_.is_private) {
    PostUi([self = CefRefPtr<MainWindow>(this)] {
      if(!self->selected_id() && !self->destroyed_) self->StartNewTab();
    });
  }
  Refresh();
  RefreshUpdate();
  ScheduleMaintenance(20000);
  WatchSidebar();
  window_->Show();
}

void MainWindow::SetIcon() {
  std::string png;
  if (!core::ReadFileUtf8Path(
          core::JoinPath(platform::ExecutableDir(), "birch.png"), &png) ||
      png.empty()) {
    return;
  }
  CefRefPtr<CefImage> image = CefImage::CreateImage();
  if (image->AddPNG(1.0f, png.data(), png.size())) {
    window_->SetWindowIcon(image);
    window_->SetWindowAppIcon(image);
  }
}

CefRect MainWindow::GetInitialBounds(CefRefPtr<CefWindow>) {
  // A private window is a full window, a step away from the one behind it.
  if (ctx_.is_private) return CefRect(112, 92, 1280, 840);
  return CefRect(80, 60, 1280, 840);
}

void MainWindow::PageIcon(const std::string& host, const std::string& png) {
  core::FaviconStore* store = ctx_.is_private ? nullptr : ctx_.host->Favicons();
  if (!store || destroyed_) return;
  const uint64_t before = store->generation();
  store->Put(host, png, core::NowSeconds());
  if (store->generation() != before) ctx_.host->IconsChanged();
}

// The icons of the hosts the sidebar shows, each sent once (all again after
// any icon was removed, or after the page reloaded). Never in a private window.
void MainWindow::PushIcons(const std::vector<core::SidebarRow>& rows) {
  core::FaviconStore* store = ctx_.is_private ? nullptr : ctx_.host->Favicons();
  engine::UiPage* page = sidebar_ ? sidebar_->page() : nullptr;
  if (!store || !page) return;
  if (!page->ready()) {
    icons_sent_.clear();
    return;
  }
  bool reset = false;
  if (icons_generation_ != store->generation()) {
    // Any change to the store: the page drops what it has and gets the
    // current rows' icons again (so a cleared icon disappears too).
    reset = icons_generation_ != ~0ULL;
    icons_generation_ = store->generation();
    icons_sent_.clear();
  }
  std::map<std::string, std::string> fresh;
  for (const core::SidebarRow& r : rows) {
    if (r.host.empty() || icons_sent_.count(r.host)) continue;
    icons_sent_.insert(r.host);
    if (std::optional<std::string> png = store->Get(r.host)) fresh[r.host] = *png;
  }
  if (fresh.empty() && !reset) return;
  page->Send("icons", core::ui_channel::IconsJson(reset, fresh));
}

void MainWindow::SendIcons(engine::UiPage* page, const std::vector<std::string>& hosts) {
  core::FaviconStore* store = ctx_.is_private ? nullptr : ctx_.host->Favicons();
  if (!store || !page || !page->ready()) return;
  std::map<std::string, std::string> icons;
  for (const std::string& host : hosts) {
    if (icons.count(host)) continue;
    if (std::optional<std::string> png = store->Get(host)) icons[host] = *png;
  }
  page->Send("icons", core::ui_channel::IconsJson(true, icons));
}

void MainWindow::OnWindowActivationChanged(CefRefPtr<CefWindow>, bool active) {
  static uint64_t activations = 0;
  if (active) last_activated_ = ++activations;
}

cef_show_state_t MainWindow::GetInitialShowState(CefRefPtr<CefWindow>) {
  if (platform::IsTestRun() && !platform::EnvOn("BIRCH_SHOW")) {
    return CEF_SHOW_STATE_MINIMIZED;  // never take focus on someone's desktop
  }
  return CEF_SHOW_STATE_NORMAL;
}

cef_runtime_style_t MainWindow::GetWindowRuntimeStyle() {
  return CEF_RUNTIME_STYLE_ALLOY;
}

void MainWindow::OnThemeChanged(CefRefPtr<CefView> view) {
  // CEF clears custom backgrounds when attaching views and changing themes.
  // This delegate serves both the window and the page's surround panel.
  if (!surround_.empty()) view->SetBackgroundColor(ColorFromHex(surround_));
  if(window_ && view->IsSame(window_) && sidebar_) ScheduleSidebarRebuild();
}

bool MainWindow::OnAccelerator(CefRefPtr<CefWindow>, int command_id) {
  if (command_id == kPeekEscapeId) return HandleEscape();
  const int index = command_id - kAcceleratorBase;
  if (index < 0 || static_cast<size_t>(index) >= accel_strokes_.size()) {
    return false;
  }
  return HandleStroke(accel_strokes_[static_cast<size_t>(index)]);
}

bool MainWindow::RunCommand(const std::string& id, bool physical) {
  platform::Log("command: " + id);
  last_command_ = id;
  // A page filling the screen has no sidebar or cards: a command that needs
  // the window brings it back first.
  const bool page_filled = !fullscreen_tab_.empty();
  if (id != "tab.reload" && id != "tab.hardReload" && id != "tab.copyURL" &&
      id.rfind("view.zoom", 0) != 0) {
    LeaveFullscreen();
  }
  if (id == "window.fullscreen" && page_filled) return true;  // leaving was the point
  if (id != "tab.new" && id != "tab.editURL" && id != "tab.cycleNext" &&
      id != "tab.cyclePrevious") {
    CloseCommandBar(false);  // any other command puts the bar away
  }
  if (id == "window.new") {
    // From a private window too: a normal window, which shares nothing with it.
    ctx_.host->OpenNormalWindow();
  } else if (id == "mini.new") {
    if (ctx_.is_private) return false;
    ctx_.host->OpenBlankMiniWindow(this);
  } else if (id == "space.new") {
    if (ctx_.is_private) return false;
    core::ui_channel::Message new_space;
    new_space.action = "space.create";
    SidebarAction(new_space);
  } else if (id == "folder.new" || id == "theme.edit" || id == "window.fullscreen" ||
             id == "page.devTools" || id == "page.translate") {
    return RunPageTool(id);
  } else if (id == "space.next" || id == "space.previous") {
    const auto& spaces=ctx_.store->state().spaces;
    for(size_t i=0;i<spaces.size();++i) if(spaces[i].id==ctx_.session.current_space_id) {
      auto next=id=="space.next"?(i+1)%spaces.size():(i+spaces.size()-1)%spaces.size();
      SelectSpace(spaces[next].id);break;
    }
  } else if (id.size()==7 && id.rfind("space.",0)==0 && id[6]>='1' && id[6]<='9') {
    size_t index=static_cast<size_t>(id[6]-'1');
    if(index<ctx_.store->state().spaces.size()) SelectSpace(ctx_.store->state().spaces[index].id);
  } else if (id.size()==12 && id.rfind("tab.select.",0)==0 && id[11]>='1' && id[11]<='9') {
    SelectNumbered(static_cast<size_t>(id[11]-'0'));
  } else if (id == "sidebar.toggle") {
    core::ui_channel::Message message;message.action="sidebar.mode";
    message.text=sidebar_mode_=="pinned"?"hidden":"pinned";SidebarAction(message);
  } else if (id == "sidebar.resize") {
    if (!sidebar_resize_handle_ || !sidebar_resize_handle_->Focus()) {
      Toast("Show the sidebar first to resize it");
    }
  } else if (id == "data.clear" || id == "data.clearRecent" || id == "history.clear") {
    if (ctx_.is_private) return false;
    ShowClearData();
  } else if (id == "data.manage") {
    if (ctx_.is_private || !settings_ || destroyed_ || closing_window_) return false;
    ClosePeek();
    if (find_open()) find_->Close(false);
    if (import_ && import_->is_open()) import_->Close(false);
    settings_->ShowWebsiteData();
  } else if (id == "site.forget") {
    if (ctx_.is_private || !sidebar_ || destroyed_ || closing_window_) return false;
    std::optional<std::string> sel = selected_id();
    std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
    const std::string site = (url && (url->rfind("http://", 0) == 0 || url->rfind("https://", 0) == 0))
                                 ? core::SiteKeyOf(*url) : std::string();
    if (site.empty()) {
      Toast("Open a website first");
      return true;
    }
    pending_forget_site_ = site;
    sidebar_->site_controls().OpenForgetDialog(site);
    if (sidebar_mode_ == "hidden") {
      core::ui_channel::Message message;
      message.action = "sidebar.mode";
      message.text = "peeking";
      SidebarAction(message);
    }
  } else if (id == "tab.print" || id == "window.show" || id == "config.open" || id == "cache.empty" ||
             id == "blocking.toggleSite" || id == "updates.check" || id == "tab.openInFallback") {
    return RunBrowserCommand(id);
  } else if (id == "tabs.sleepSpace") {
    const size_t slept = ctx_.host->SleepSpace(this, ctx_.session.current_space_id);
    Toast(slept == 0 ? "No other tabs in this space to put to sleep" :
          std::to_string(slept) + (slept == 1 ? " tab asleep" : " tabs asleep"));
  } else if (id == "archive.now" || id == "tabs.sleepNow") {
    MaintainTabs(id=="archive.now",id=="tabs.sleepNow");
  } else if (id == "find.show" || id == "find.next" || id == "find.previous") {
    // Find on page searches the focused page or pane (not a preview).
    if (!find_ || destroyed_ || closing_window_ || peek_open() || !selected_id()) return false;
    if (!(id == "find.show" ? find_->Show() : find_->Step(id == "find.next"))) return false;
  } else if (id == "import.browser") {
    // Import from Another Browser: a card in normal windows only.
    if (!import_ || destroyed_ || closing_window_) return false;
    ClosePeek();
    if (find_open()) find_->Close(false);
    if (settings_open()) settings_->Close(false);
    import_->Show();
  } else if (id == "settings.open" || id == "settings.storage" || id == "extensions.manage") {
    // Settings: a card in normal windows only. Ctrl+, again closes it.
    if (!settings_ || destroyed_ || closing_window_) return false;
    if (settings_->is_open() && id == "settings.open") {
      settings_->Close(true);
    } else {
      ClosePeek();
      if (find_open()) find_->Close(false);
      if (import_ && import_->is_open()) import_->Close(false);
      settings_->Show(id == "settings.storage" ? "memory" : id == "extensions.manage" ? "extensions" : "");
    }
  } else if (id == "view.zoomIn" || id == "view.zoomOut" || id == "view.zoomReset") {
    // Page zoom: the selected page (or focused pane); its site keeps the
    // level, Ctrl+0 returns to Settings ▸ Websites ▸ Default page zoom.
    engine::Page* page = FindPage();
    if (!page || !page->Zoom(id == "view.zoomIn" ? 1 : id == "view.zoomOut" ? -1 : 0)) return false;
    if (settings_) settings_->Refresh();
  } else if (id == "tab.new") {
    StartNewTab();
  } else if (id == "tab.cycleNext" || id == "tab.cyclePrevious") {
    CycleTabs(id == "tab.cycleNext", physical);
  } else if (id == "tab.next" || id == "tab.previous") {
    StepTab(id == "tab.next");
  } else if (id == "config.reload") {
    ReloadConfig();
  } else if (id == "library.archive" && !ctx_.is_private) {
    ShowLibrary("archive");
  } else if (id == "history.show" && !ctx_.is_private) {
    ShowLibrary("history");
  } else if (id == "library.downloads" || id == "library.open") {
    ShowLibrary("downloads");
  } else if (id == "downloads.show") {
    // The Downloads folder in the file manager (the same action the Library's
    // folder button uses for a file).
    if (!app::library::ShowDownloadsFolder()) {
      Toast("Aureo can't open the Downloads folder.");
      return false;
    }
  } else if (id == "tab.reopen") {
    if (auto reopened = ctx_.store->ReopenClosedTab(ctx_.session.current_space_id)) {
      SelectTab(*reopened);
    }
  } else if (id == "split.add") {
    OpenSplitPick();
  } else if (id == "split.separate") {
    const std::string split = selected_split();
    if (split.empty()) return false;
    SeparateSplit(split);
  } else if (id == "split.removeTab") {
    if (selected_split().empty()) return false;
    RemoveSelectedFromSplit();
  } else if (id == "split.focusNext" || id == "split.focusPrevious") {
    if (selected_split().empty()) return false;
    StepPane(id == "split.focusNext" ? 1 : -1);
  } else if (id == "split.rotate") {
    if (selected_split().empty()) return false;
    SwitchSplitLayout();
  } else if (id == "split.resize") {
    if (!FocusSplitDivider()) return false;
  } else if (id == "split.swap") {
    if (selected_split().empty()) return false;
    SwapPanes();
  } else if (id == "split.peek") {
    if (!peek_open()) return false;
    PeekSplit();
  } else if (id == "mini.expand") {
    if (!peek_open()) return false;
    ExpandPeek();
  } else if (id == "video.pictureInPicture") {
    std::optional<std::string> sel = selected_id();
    engine::Page* page = sel ? PageFor(*sel) : nullptr;
    if (!page) return false;
    std::shared_ptr<bool> alive = pip_alive_;
    page->TogglePictureInPicture([this, alive](bool ok) {
      if (!*alive || ok) return;
      Toast("No accessible video on this page. For embedded players, use their own Picture in Picture control.");
    });
  } else if (id == "tab.close") {
    if (std::optional<std::string> sel = selected_id()) {
      CloseTab(*sel);
    }
  } else if (id == "tab.copyURL") {
    std::optional<std::string> sel = selected_id();
    return sel && CopyTabUrl(*sel);
  } else if (id == "tab.togglePin") {
    std::optional<std::string> sel = selected_id();
    return sel && TogglePinItem(*sel);
  } else if (id == "tab.toggleFavorite") {
    std::optional<std::string> sel = selected_id();
    return sel && ToggleFavoriteItem(*sel);
  } else if (id == "tab.duplicate") {
    std::optional<std::string> sel = selected_id();
    return sel && DuplicateTab(*sel);
  } else if (id == "tab.editURL") {
    OpenCommandBar(true);
  } else if (id == "tab.reload" || id == "tab.hardReload") {
    Reload(id == "tab.hardReload");
  } else if (id == "nav.back") {
    GoBack();
  } else if (id == "nav.forward") {
    GoForward();
  } else if (id == "private.new") {
    ctx_.host->OpenPrivateWindow();
  } else if (id == "window.close") {
    Close();
  } else {
    return false;
  }
  return true;
}

bool MainWindow::CanClose(CefRefPtr<CefWindow>) {
  if(!ctx_.is_private && ctx_.host->UpdateInstalling()) {
    Toast("Aureo is installing an update. Answer the system prompt, or wait for it to finish, then close.");
    return false;
  }
  if (!closing_window_ && !close_ok_) {
    // Ask first; the window is taken apart only once the answer is yes.
    if (confirming_close_) return false;  // the question is on screen
    auto now = std::make_shared<bool>(true);
    ConfirmClose([self = CefRefPtr<MainWindow>(this), now](bool ok) {
      if (!ok) return;
      self->close_ok_ = true;
      if (!*now && self->window_) self->window_->Close();
    }, /*ask_downloads=*/true);
    *now = false;
    if (!close_ok_) return false;
  }
  if (!closing_window_) {
    closing_window_ = true;
    confirming_close_ = false;
    close_waiters_.clear();
    close_asked_.clear();
    window_ask_ = nullptr;
    // An overlay hosting a browser view must be gone before the window
    // closes, or its browser never finishes closing.
    if (sidebar_overlay_) {
      sidebar_overlay_->Destroy();
      sidebar_overlay_ = nullptr;
    }
    // ...and so must the holder that kept the browser view inside it.
    if (sidebar_holder_) {
      sidebar_holder_->RemoveAllChildViews();
      sidebar_holder_ = nullptr;
    }
    for (auto* overlay : {&hover_sensor_overlay_, &page_sensor_overlay_}) {
      if (*overlay) {
        (*overlay)->Destroy();
        *overlay = nullptr;
      }
    }
    if (sensor_alive_) *sensor_alive_ = false;
    CloseLinkPill();
    sidebar_->page()->CloseDetached();
    sidebar_resize_handle_->BeginClose();
    if (bar_overlay_) {
      bar_overlay_->Destroy();
      bar_overlay_ = nullptr;
    }
    if (bar_) bar_->page()->CloseDetached();
    if (find_) find_->BeginWindowClose();
    if (fx_) fx_->BeginWindowClose();
    if (import_) import_->BeginWindowClose();
    if (settings_) settings_->BeginWindowClose();
    if (peek_) peek_->DestroyOverlays();
    if (split_) split_->BeginClose();
    ctx_.host->WindowClosing(this);
  }
  bool ready = true;
  for (auto& kv : pages_) {
    bool r = kv.second.page->TryCloseForWindow();
    ready = r && ready;
  }
  for (Live& live : closing_) {
    bool r = live.page->TryCloseForWindow();
    ready = r && ready;
  }
  if (sidebar_) {
    bool r = sidebar_->page()->closed();
    ready = r && ready;
  }
  if (bar_) {
    bool r = bar_->page()->closed();
    ready = r && ready;
  }
  if (find_) {
    bool r = find_->closed();
    ready = r && ready;
  }
  if (fx_) {
    bool r = fx_->closed();
    ready = r && ready;
  }
  if (import_) {
    bool r = import_->closed();
    ready = r && ready;
  }
  if (settings_) {
    bool r = settings_->closed();
    ready = r && ready;
  }
  if (peek_) {
    bool r = peek_->TryCloseForWindow();
    ready = r && ready;
  }
  if (split_) {
    bool r = split_->closed();
    ready = r && ready;
  }
  return ready && sidebar_resize_handle_->closed();
}

void MainWindow::OnWindowDestroyed(CefRefPtr<CefWindow>) {
  destroyed_ = true;
  sidebar_overlay_ = nullptr; sidebar_spacer_ = nullptr; bar_overlay_ = nullptr;
  sidebar_holder_ = nullptr; hover_sensor_overlay_ = nullptr; hover_sensor_ = nullptr;
  page_sensor_overlay_ = nullptr; page_sensor_ = nullptr;
  if (sensor_alive_) *sensor_alive_ = false;
  *pip_alive_ = false;
  CloseLinkPill();
  sidebar_resize_handle_.reset();
  split_.reset();
  rounded_card_.reset();
  find_.reset();
  fx_.reset();
  import_.reset();
  settings_.reset();
  peek_.reset();
  pages_.clear();
  closing_.clear();
  window_ = nullptr;
  area_ = nullptr;
  content_ = nullptr;
  frame_ = nullptr;
  strips_.clear();
  CefRefPtr<MainWindow> self(this);
  PostUi([self] { self->ctx_.host->WindowDestroyed(self.get()); });
}

// ---- tabs ----------------------------------------------------------------------

std::optional<std::string> MainWindow::UrlOf(const std::string& item_id) const {
  auto live = pages_.find(item_id);
  if (live != pages_.end() && !live->second.page->display_url().empty()) {
    return live->second.page->display_url();
  }
  const core::Item* item = ctx_.store->FindItem(item_id);
  return item ? item->url : std::nullopt;
}

std::string MainWindow::NewTab(const std::string& url, bool foreground) {
  if (destroyed_) {
    return std::string();
  }
  std::string space = ctx_.store->CurrentSpace(ctx_.session).id;
  std::string id = ctx_.store->AddTab(space, url, "");
  ctx_.host->StoreChanged(this);
  if (foreground) {
    SelectTab(id);
  } else {
    ScheduleSidebarRebuild();
  }
  return id;
}

void MainWindow::SelectTab(const std::string& requested_id) {
  const core::Item* requested = destroyed_ ? nullptr : ctx_.store->FindItem(requested_id);
  if (!requested) {
    return;
  }
  // A split (its row in the sidebar) selects the pane used most recently.
  std::string item_id = requested_id;
  if (requested->IsSplit()) {
    std::optional<std::string> pane = ctx_.store->MostRecentPane(requested_id);
    if (!pane) return;
    item_id = *pane;
  }
  if (ctx_.host->FocusExistingTab(this,item_id)) return;
  FindSelectionChanging(item_id);  // another tab closes the find bar; a pane of its split keeps it
  ClosePeek();  // a preview belongs to the tab it was opened over
  OnTabSelected(selected_id(), item_id);
  sidebar_->EndAddressEditing();
  if (const core::Space* sp = ctx_.store->SpaceOf(item_id)) {
    ctx_.session.current_space_id = sp->id;
  }
  ctx_.session.SetSelected(ctx_.store->CurrentSpace(ctx_.session).id, item_id);
  ctx_.store->NoteSelected(item_id, NowDouble());
  ctx_.host->StoreChanged(this);
  ShowPage(item_id);
  Refresh();
  if (find_ && find_->is_open()) find_->Retarget();  // the focused pane changed: search it
}

std::shared_ptr<engine::Profile> MainWindow::ProfileForTab(const std::string& item_id) const {
  if (ctx_.is_private) return ctx_.profile;
  const core::Space* owner = ctx_.store->SpaceOf(item_id);
  // Favorites deliberately use the shared normal login store.
  return owner && owner->profile_id ? engine::Profile::ForSpace(*owner->profile_id)
                                    : engine::Profile::Normal();
}

std::shared_ptr<engine::Profile> MainWindow::CurrentProfile() const {
  if (ctx_.is_private) return ctx_.profile;
  const core::Space& space = ctx_.store->CurrentSpace(ctx_.session);
  return space.profile_id ? engine::Profile::ForSpace(*space.profile_id)
                          : engine::Profile::Normal();
}

void MainWindow::EnsurePage(const std::string& item_id) {
  if (!area_ || pages_.count(item_id)) {
    return;
  }
  if (MainWindow* other = ctx_.host->OtherWindowWithPage(this, item_id)) {
    // Never a second copy. On screen there, the page stays there.
    if (other->VisibleTabs().count(item_id)) return;
    platform::Log("window: a tab's page moves here from another window");
    AttachPage(item_id, other->GiveUpPage(item_id));
    return;
  }
  const core::Item* item = ctx_.store->FindItem(item_id);
  std::string url = item && item->url ? core::bundled_page::Current(*item->url)
                                      : std::string("about:blank");
  Live live;
  live.observer = std::make_unique<TabObserver>(this, item_id);
  live.page = engine::Page::Create(ProfileForTab(item_id), url, live.observer.get());
  if (!live.page->view()) return;
  AttachPopupCheck(live.page.get());
  area_->AddChildView(live.page->view());
  const CefSize size = area_->GetSize();  // load at the page area's width
  if (size.width > 0 && size.height > 0) {
    live.page->view()->SetBounds(CefRect(0, 0, size.width, size.height));
  }
  pages_[item_id] = std::move(live);
}

void MainWindow::LoadInBackground(const std::string& item_id) {
  if (destroyed_ || closing_window_ || !ctx_.store->FindItem(item_id)) return;
  if (ProfileForTab(item_id)->DeferUntilReady(
          [self = CefRefPtr<MainWindow>(this), item_id] {
            self->LoadInBackground(item_id);
          })) {
    return;
  }
  EnsurePage(item_id);
  LayoutPanes();  // hides it: only the selected tab's panes are on screen
  ScheduleSidebarRebuild();
}

void MainWindow::ShowPage(const std::string& item_id) {
  if (!content_) {
    return;
  }
  if (fullscreen_tab_ != item_id) LeaveFullscreen();
  if (!ask_id_.empty() && ask_tab_ != item_id) {
    // A question is for the page on screen: switching tabs refuses it.
    if (engine::Page* asking = PageFor(ask_tab_)) asking->ExpireAsks();
    ClearAsk();
  }
  HideLinkPill();
  // Chromium keeps a location yes per site, so a page that is no longer on
  // screen loses it: no other tab of the same site can pick it up unasked.
  for (auto& [id, live] : pages_) {
    if (id != item_id && live.page) live.page->EndLocation();
  }
  if (!PageFor(item_id) && ProfileForTab(item_id)->DeferUntilReady(
          [self = CefRefPtr<MainWindow>(this), item_id] {
            if (self->destroyed_ || self->closing_window_ ||
                self->selected_id() != item_id || self->PageFor(item_id)) return;
            if (self->ctx_.host->TabShownElsewhere(self.get(), item_id)) {
              // Another window took the tab while this one was starting.
              self->ctx_.session.SetSelected(
                  self->ctx_.store->CurrentSpace(self->ctx_.session).id, std::nullopt);
              self->Refresh();
              return;
            }
            self->ShowPage(item_id);
            self->Refresh();
          })) {
    LayoutPanes();
    return;
  }
  // Every pane of a split is on screen, so every pane has a page.
  for (const std::string& pane : ctx_.store->PanesOf(item_id)) EnsurePage(pane);
  LayoutPanes();
  content_->Layout();
  // The switcher receives modifier key-up. Keep focus there while the
  // selection changes underneath it during a held cycle.
  if (!cycling_select_ || recency_.switcher().size() < 2) {
    if (engine::Page* page = PageFor(item_id)) {
      NoteFocusRequest(item_id);
      page->Focus();
    }
  }
}

void MainWindow::CloseTab(const std::string& item_id) {
  if (destroyed_ || closing_window_) {
    return;
  }
  if (const core::Item* item = ctx_.store->FindItem(item_id); item && item->IsSplit()) {
    CloseSplitItem(item_id);
    return;
  }
  // The page is asked while its tab is still there, so Cancel keeps both.
  ConfirmTabs({item_id}, [this, item_id] { CloseTabNow(item_id); });
}

void MainWindow::CloseTabNow(const std::string& item_id) {
  // The window with the page closes it, and picks what it shows next.
  if (MainWindow* other = OnlyElsewhere({item_id})) {
    other->CloseTabNow(item_id);
    return;
  }
  // A pane of a split closes alone (spec/split-view.md).
  if (ctx_.store->SplitOf(item_id)) {
    ClosePaneTab(item_id);
    return;
  }
  if (fullscreen_tab_ == item_id) LeaveFullscreen();
  FindTabLeaving(item_id);
  if (ask_tab_ == item_id) {
    ClearAsk();
  }
  recency_.Forget(item_id);
  if (peek_source_ == item_id) ClosePeek();
  std::string space = ctx_.store->CurrentSpace(ctx_.session).id;
  bool was_selected = selected_id() == item_id;
  std::optional<std::string> next =
      ctx_.store->NeighbourAfterClose(space, item_id, [this](const std::string& id) {
        return ctx_.host->TabShownElsewhere(this, id);  // selecting it would go to that window
      });
  core::Store::CloseResult result = ctx_.store->CloseTab(item_id);
  auto live = pages_.find(item_id);
  if (live != pages_.end()) {
    // The page leaves the window; pinned tabs stay in the sidebar, asleep.
    if (CefRefPtr<CefView> v = live->second.page->view()) {
      v->SetVisible(false);
    }
    live->second.page->Close(/*force=*/true);
    closing_.push_back(std::move(live->second));
    pages_.erase(live);
  }
  if (was_selected && result != core::Store::CloseResult::kNotFound) {
    // A pinned tab stays in the sidebar asleep, so the window goes to the
    // open tab used last; the same when a closed tab had no neighbour. With
    // no open tab left nothing is selected (spec/sidebar-store.md, the Mac).
    if (result == core::Store::CloseResult::kKeptPinned) next.reset();
    if (!next) {
      next = ctx_.store->MostRecentLoaded(ctx_.session, {item_id}, [this](const std::string& id) {
        return pages_.count(id) > 0;
      });
    }
    ctx_.session.SetSelected(space, std::nullopt);
    if (next) {
      SelectTab(*next);
    } else {
      LayoutPanes();
    }
  }
  ctx_.host->StoreChanged(this);
  Refresh();
}

engine::Page* MainWindow::PageFor(const std::string& item_id) const {
  auto it = pages_.find(item_id);
  return it == pages_.end() ? nullptr : it->second.page.get();
}

// ---- page reports -------------------------------------------------------------------

void MainWindow::PageAddress(const std::string& id, const std::string& url,
                             bool is_error_page) {
  if (find_ && find_->is_open()) find_->PageAddress(PageFor(id), url);
  if (!is_error_page) {
    // Aureo's error page never replaces the tab's saved address.
    ctx_.store->UpdatePage(id, url, std::nullopt);
    ctx_.host->StoreChanged(this);
  }
  if (selected_id() == id) {
    Refresh();
  }
}

void MainWindow::PageTitle(const std::string& id, const std::string& title) {
  ctx_.store->UpdatePage(id, std::nullopt, title);
  ctx_.host->StoreChanged(this);
  ScheduleSidebarRebuild();
  if (selected_id() == id) {
    UpdateTitle();
  }
}

void MainWindow::UpdateTitle() {
  if (!window_) {
    return;
  }
  std::optional<std::string> sel = selected_id();
  const core::Item* item = sel ? ctx_.store->FindItem(*sel) : nullptr;
  std::string title = item ? item->DisplayTitle() : std::string();
  window_->SetTitle((title.empty() ? std::string() : title + " - ") +
                    (ctx_.is_private ? "Aureo Private" : "Aureo"));
}

void MainWindow::PageLoading(const std::string& id) {
  if (auto* page = PageFor(id); page && !page->IsLoading()) ctx_.store->Touch(id,core::NowSeconds());
  if (selected_id() == id) {
    Refresh();
  } else {
    ScheduleSidebarRebuild();  // a background tab's spinner; coalesced, no timer
  }
}

void MainWindow::PageClosed(TabObserver* observer) {
  // A retired page can close after a replacement for the same tab is live.
  const auto live = pages_.find(observer->id());
  if (live != pages_.end() && live->second.observer.get() == observer) {
    FindTabLeaving(observer->id());
    if (observer->id() == ask_tab_) ClearAsk();
    if (observer->id() == fullscreen_tab_) LeaveFullscreen();
  }
  CefRefPtr<MainWindow> self(this);
  PostUi([self, observer] {
    auto& c = self->closing_;
    c.erase(std::remove_if(c.begin(), c.end(),
                           [observer](const Live& l) {
                             return l.observer.get() == observer;
                           }),
            c.end());
    // A page that closed by itself (not through CloseTab).
    for (auto it = self->pages_.begin(); it != self->pages_.end(); ++it) {
      if (it->second.observer.get() == observer) {
        self->pages_.erase(it);
        self->Refresh();
        break;
      }
    }
  });
}

// ---- the sidebar ----------------------------------------------------------------------

void MainWindow::Refresh() {
  if (!sidebar_ || destroyed_) {
    return;
  }
  PushSidebar();
  UpdateTitle();
}

void MainWindow::FillRowLiveState(std::vector<core::SidebarRow>* rows) const {
  std::optional<std::string> sel = selected_id();
  const std::set<std::string> visible = VisibleTabs();
  const core::Space& current = ctx_.store->CurrentSpace(ctx_.session);
  auto has_other_live = [&](const core::Space* sp, const std::string& exclude) {
    if (!sp) return false;
    std::function<bool(const std::vector<core::Item>&)> scan =
        [&](const std::vector<core::Item>& items) {
          for (const core::Item& it : items) {
            if (it.IsTab()) {
              if (it.id != exclude && PageFor(it.id) != nullptr) return true;
            } else if (scan(it.children)) {
              return true;
            }
          }
          return false;
        };
    return scan(sp->pinned) || scan(sp->today);
  };
  for (core::SidebarRow& row : *rows) {
    if (row.target_id.empty()) continue;
    if (row.kind == core::SidebarRow::Kind::kSplit) {
      std::string tab = row.target_id;
      if (sel && std::find(row.panes.begin(), row.panes.end(), *sel) != row.panes.end()) {
        tab = *sel;
      }
      bool any_loaded = false;
      bool any_on_screen = false;
      for (const std::string& pane : row.panes) {
        if (PageFor(pane) != nullptr) any_loaded = true;
        if (visible.count(pane) > 0) any_on_screen = true;
      }
      row.loaded = any_loaded;
      row.asleep = !any_loaded;
      row.on_screen = any_on_screen;
      engine::Page* live = PageFor(tab);
      row.loading = live && live->IsLoading();
      core::AddressBox box = core::AddressBoxFor(UrlOf(tab));
      if (!box.is_bundled) {
        if (std::optional<std::string> h = core::SiteDisplay(box.host)) row.host = *h;
      }
      continue;
    }
    const std::string& tab = row.target_id;
    engine::Page* live = PageFor(tab);
    row.loaded = live != nullptr;
    row.asleep = !row.loaded;
    row.loading = live && live->IsLoading();
    row.on_screen = visible.count(tab) > 0;
    std::optional<std::string> url = UrlOf(tab);
    core::AddressBox box = core::AddressBoxFor(url);
    if (!box.is_bundled) {
      if (std::optional<std::string> h = core::SiteDisplay(box.host)) row.host = *h;
    }
    row.can_copy = box.can_copy;
    row.can_duplicate = url && !url->empty();
    row.can_split = ctx_.store->CanSplit(tab);
    const core::Item* item = ctx_.store->FindItem(tab);
    if ((row.favorite || row.pinned) && item && item->pinned_url && url) {
      row.pinned_url_differs =
          (core::bundled_page::Saved(*url) != *item->pinned_url);
    }
    if (live && !row.favorite && !row.pinned && !row.on_screen) {
      row.can_sleep = TabCanSleepNow(tab);
    }
    const core::Space* owner = ctx_.store->SpaceOf(tab);
    row.other_loaded = has_other_live(owner ? owner : &current, tab);
  }
}

void MainWindow::PushSidebar() {
  if (!sidebar_ || destroyed_) {
    return;
  }
  const core::Space& space = ctx_.store->CurrentSpace(ctx_.session);
  std::optional<std::string> sel = selected_id();
  engine::Page* page = sel ? PageFor(*sel) : nullptr;
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  core::ui_channel::SidebarState st;
  st.space_title = space_title();
  st.spaces = ctx_.store->state().spaces; st.current_space = space.id;
  for (const auto& candidate : st.spaces) {
    const auto tabs = ctx_.store->SpaceTabIds(candidate.id);
    auto& info = st.space_info[candidate.id];
    info.has_live_tabs = std::any_of(tabs.begin(), tabs.end(), [this](const std::string& id) {
      return ctx_.is_private ? PageFor(id) != nullptr : ctx_.host->HasLiveTab(id);
    });
    info.tab_count = ctx_.store->SpaceConfirmTabCount(candidate.id);
  }
  st.theme = space.theme; st.sidebar_mode = sidebar_docking_ && sidebar_dock_hide_ ? "pinned" : sidebar_mode_;
  // The app decides reveal and hide itself: from the global cursor (X11,
  // Windows) or from its hover sensor and the page's pointer bit (Wayland).
  st.native_hover = SidebarCursor().has_value() || UsesHoverSensor();
  st.width = SidebarWidth();
  st.reveal_width = ctx_.settings->sidebarHoverEdgeWidth;
  st.overshoot = ctx_.settings->sidebarOvershootReach;
  st.hide_delay = ctx_.settings->sidebarHideDelay;
  st.slide_speed = ctx_.settings->sidebarAnimationDuration;
  st.is_private = ctx_.is_private;
  st.colors = space.theme.colors;
  st.background = ThemeSurround();
  st.rows = ctx_.store->SidebarRows(space.id);
  FillRowLiveState(&st.rows);
  st.selected_id = sel.value_or(std::string());
  st.address = core::AddressBoxFor(url);
  st.full_url = url.value_or(std::string());
  {
    std::string hint = SharedKeys().DisplayAll("tab.copyURL", core::StrokeStyle::kPc);
    size_t gap = hint.find("   ");
    st.copy_shortcut = gap == std::string::npos ? hint : hint.substr(0, gap);
  }
  st.can_go_back = page && page->CanGoBack();
  st.can_go_forward = page && page->CanGoForward();
  st.can_reload = url.has_value();
  st.loading = page && page->IsLoading();
  if (sel && ctx_.store->CanSplit(*sel)) {
    const core::Item* sp = ctx_.store->SplitOf(*sel);
    st.selected_can_split =
        !sp || sp->children.size() < core::SplitLayout::kMaxPanes;
  }
  const std::vector<core::SidebarRow> rows = st.rows;
  sidebar_->Update(std::move(st));
  PushIcons(rows);
  PushMedia();
  PushSiteControls();
  PushSiteButton();
  ApplySurroundColor();
}

void MainWindow::ApplySurroundColor() {
  if (!frame_ || !window_) {
    return;
  }
  bool theme_changed = false;
  // Another space's colours crossfade, as the sidebar page's do; an edit of
  // this space's follows the hand.
  const std::string space = ctx_.is_private ? std::string() : ctx_.store->CurrentSpace(ctx_.session).id;
  const bool another_space = !surround_space_.empty() && surround_space_ != space;
  surround_space_ = space;
  if (backdrop_) {
    std::array<core::RGB, 16> stops;
    double angle = 0, grain = 0;
    if (ctx_.is_private) {
      stops.fill(*core::ParseHex(ThemeSurround()));
    } else {
      const core::Theme& theme = ctx_.store->CurrentSpace(ctx_.session).theme;
      stops = core::GradientStops(theme, SystemIsDark());
      angle = theme.angle;
      grain = core::GrainAmount(theme);
    }
    theme_changed = backdrop_->SetTheme(stops, angle, grain, another_space);
    if (theme_changed && rounded_card_) rounded_card_->BackdropChanged();
  }
  std::string color = ThemeSurround();
  if (sidebar_resize_handle_ && !(backdrop_ && backdrop_->fading())) {
    sidebar_resize_handle_->UpdateBackdrop(color, theme_changed);
  }
  if (color == surround_) {
    return;
  }
  surround_ = color;
  // Behind the backdrop's pieces; shows only for a moment while they redraw.
  frame_->SetBackgroundColor(ColorFromHex(color));
  window_->SetBackgroundColor(ColorFromHex(color));
}

void MainWindow::ScheduleSidebarRebuild() {
  if (rebuild_pending_) {
    return;
  }
  rebuild_pending_ = true;
  // Coalesces bursts of page reports (titles, loading) into one push.
  PostUi([self = CefRefPtr<MainWindow>(this)] {
    self->rebuild_pending_ = false;
    self->PushSidebar();
  });
}

std::string MainWindow::LayoutForTest() const {
  if (!sidebar_ || !content_ || !window_) {
    return "none";
  }
  window_->Layout();
  std::optional<std::string> sel = selected_id();
  engine::Page* page = sel ? PageFor(*sel) : nullptr;
  int page_width = page && page->view() ? page->view()->GetBounds().width : 0;
  return "sidebar=" + std::to_string(sidebar_->view()->GetBounds().width) +
         " content=" + std::to_string(content_->GetBounds().width) +
         " page=" + std::to_string(page_width) +
         " window=" + std::to_string(window_->GetBounds().width);
}

std::string MainWindow::space_title() const {
  if (ctx_.is_private) {
    return "Private";
  }
  const core::Space& space = ctx_.store->CurrentSpace(ctx_.session);
  return space.icon + "  " + space.name;
}

// ---- WindowActions ---------------------------------------------------------------------

void MainWindow::StartNewTab() {
  OpenCommandBar(false);
}

void MainWindow::GoBack() {
  if (std::optional<std::string> sel = selected_id()) {
    if (engine::Page* p = PageFor(*sel)) {
      p->Back();
    }
  }
}

void MainWindow::GoForward() {
  if (std::optional<std::string> sel = selected_id()) {
    if (engine::Page* p = PageFor(*sel)) {
      p->Forward();
    }
  }
}

void MainWindow::Reload(bool ignore_cache) {
  if (std::optional<std::string> sel = selected_id()) {
    if (engine::Page* p = PageFor(*sel)) {
      p->Reload(ignore_cache);
    } else {
      ShowPage(*sel);
    }
  }
}

void MainWindow::SubmitAddress(const std::string& text, bool in_new_tab) {
  LoadAddress(ResolveAddress(text, ctx_.settings->searchEngineURL), in_new_tab);
}

void MainWindow::LoadAddress(const std::string& url, bool in_new_tab) {
  last_load_ = url;
  std::optional<std::string> sel = selected_id();
  if (in_new_tab || !sel) {
    NewTab(url, true);
    return;
  }
  ShowPage(*sel);
  if (engine::Page* p = PageFor(*sel)) {
    p->Load(url);
    p->Focus();
  } else {
    // The Space's request context can still be starting. ShowPage will load
    // the latest saved address when the context is ready.
    ctx_.store->UpdatePage(*sel, url, std::nullopt);
    ctx_.host->StoreChanged(this);
    Refresh();
  }
}

void MainWindow::CancelAddress() {
  if (std::optional<std::string> sel = selected_id()) {
    if (engine::Page* p = PageFor(*sel)) {
      p->Focus();
    }
  }
}

std::string MainWindow::AddressForEditing() const {
  std::optional<std::string> sel = selected_id();
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  return url ? *url : std::string();
}

void MainWindow::CopyCurrentUrl() {
  RunCommand("tab.copyURL");
}

void MainWindow::CopyClipboardReady() {
  if (!pending_copy_ || destroyed_ || !sidebar_) return;
  pending_copy_ = false;
  sidebar_->page()->Focus();
  sidebar_->page()->Copy();
  CefRefPtr<MainWindow> self(this);
  CefPostDelayedTask(TID_UI, new FnTask([self] {
    if (self->destroyed_ || self->closing_window_) return;
    if (self->command_bar_mode() == "new" || self->command_bar_mode() == "edit" ||
        self->peek_open() || self->find_open() || self->settings_open() ||
        (self->import_ && self->import_->is_open())) {
      return;
    }
    if (std::optional<std::string> sel = self->selected_id()) {
      if (engine::Page* p = self->PageFor(*sel)) {
        self->NoteFocusRequest(*sel);
        p->Focus();
      }
    }
  }), 150);
}

}  // namespace birch::ui

namespace birch::ui {
void MainWindow::SleepPage(const std::string& id) {
  auto it=pages_.find(id);
  if(it==pages_.end()) return;
  if(fullscreen_tab_==id) LeaveFullscreen();
  FindTabLeaving(id);
  if(ask_tab_==id) ClearAsk();
  if(auto view=it->second.page->view()) view->SetVisible(false);
  it->second.page->Close(/*force=*/true);
  closing_.push_back(std::move(it->second));pages_.erase(it);
}
}

namespace birch::ui {
void MainWindow::SidebarClosed() {
  if (closing_window_ && window_ && !destroyed_) window_->Close();
}
}

namespace birch::ui {
bool MainWindow::SystemIsDark() const {
  auto color=window_?window_->GetThemeColor(CEF_ColorPrimaryBackground):CefColorSetARGB(255,255,255,255);
  return (CefColorGetR(color)+CefColorGetG(color)+CefColorGetB(color))<384;
}
std::string MainWindow::ThemeSurround() const {
  if(ctx_.is_private) return "#26232E";
  return core::Hex(core::GradientStops(ctx_.store->CurrentSpace(ctx_.session).theme,SystemIsDark()).back());
}
}

namespace birch::ui {
void MainWindow::RefreshUpdate() {
  if(sidebar_ && !destroyed_) sidebar_->UpdateStatus(ctx_.is_private ? "{\"supported\":false}" : ctx_.host->UpdateStatus());
  // Settings ▸ Updates shows the same state.
  if(settings_ && settings_->is_open() && !destroyed_) settings_->Refresh();
}
}

namespace birch::ui {
bool MainWindow::CanAdoptPage(engine::Page* page) const {
  return !destroyed_ && !closing_window_ && area_ && page &&
         CurrentProfile()->live_pages().count(page);
}

// A live page becomes a tab (a preview expanding, a mini window's "Open in Aureo").
std::string MainWindow::AdoptPage(std::unique_ptr<engine::Page> page,
                                  const std::string& url, bool select) {
  if (!CanAdoptPage(page.get())) return std::string();
  const std::string space = ctx_.store->CurrentSpace(ctx_.session).id;
  const std::string id = ctx_.store->AddTab(space, url, page->title());
  AttachPage(id, std::move(page));
  ctx_.host->StoreChanged(this);
  if (select) SelectTab(id);
  else ScheduleSidebarRebuild();
  return id;
}

void MainWindow::AttachPage(const std::string& id, std::unique_ptr<engine::Page> page) {
  if (!page || !area_) return;
  Live live;
  live.observer = std::make_unique<TabObserver>(this, id);
  page->SetObserver(live.observer.get());
  AttachPopupCheck(page.get());
  if (CefRefPtr<CefView> view = page->view()) {
    view->SetVisible(false);
    area_->AddChildView(view);
    const CefSize size = area_->GetSize();  // load at the page area's width
    if (size.width > 0 && size.height > 0) view->SetBounds(CefRect(0, 0, size.width, size.height));
  }
  live.page = std::move(page);
  pages_[id] = std::move(live);
}

// The page goes on living in another window (or a new tab's owner drops it).
std::unique_ptr<engine::Page> MainWindow::GiveUpPage(const std::string& item_id) {
  auto live = pages_.find(item_id);
  if (live == pages_.end()) return nullptr;
  FindTabLeaving(item_id);
  if (ask_tab_ == item_id) {
    live->second.page->ExpireAsks();
    ClearAsk();
  }
  if (peek_source_ == item_id) ClosePeek();
  std::unique_ptr<engine::Page> page = std::move(live->second.page);
  if (CefRefPtr<CefView> view = page->view()) {
    view->SetVisible(false);
    if (CefRefPtr<CefView> parent = view->GetParentView(); parent && parent->AsPanel()) {
      parent->AsPanel()->RemoveChildView(view);
    }
  }
  page->SetObserver(nullptr);
  pages_.erase(live);
  ScheduleSidebarRebuild();
  return page;
}

MainWindow* MainWindow::OnlyElsewhere(const std::vector<std::string>& ids) const {
  for (const std::string& id : ids) {
    if (pages_.count(id)) return nullptr;
  }
  for (const std::string& id : ids) {
    if (MainWindow* other = ctx_.host->OtherWindowWithPage(const_cast<MainWindow*>(this), id)) {
      return other;
    }
  }
  return nullptr;
}

// window.close() by the page itself, as on the Mac. It is not asked about
// unsaved changes: it chose to go, and answers nothing after this.
void MainWindow::PageClosesItself(TabObserver* observer) {
  PostUi([self = CefRefPtr<MainWindow>(this), observer, id = observer->id()] {
    if (self->closing()) return;
    const auto live = self->pages_.find(id);
    if (live == self->pages_.end() || live->second.observer.get() != observer) return;
    platform::Log("window: the page closed its own tab");
    self->CloseTabNow(id);
  });
}

}

namespace birch::ui {
// A page leaves the window (its tab stays in the sidebar or is gone).
void MainWindow::RetirePage(const std::string& item_id) {
  auto live = pages_.find(item_id);
  if (live == pages_.end()) return;
  if (fullscreen_tab_ == item_id) LeaveFullscreen();
  FindTabLeaving(item_id);
  if (CefRefPtr<CefView> view = live->second.page->view()) view->SetVisible(false);
  live->second.page->Close(/*force=*/true);
  closing_.push_back(std::move(live->second));
  pages_.erase(live);
}

}  // namespace birch::ui
