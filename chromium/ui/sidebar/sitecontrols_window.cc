// MainWindow's side of the sidebar's site controls: the per-site blocking
// toggle, Clear Browsing Data and Forget This Site (app/site_controls.h,
// app/clear_data.h). A message counts only when it names the tab the sidebar
// was last shown the controls for and that is still the selected one; the
// address and the site come from Aureo's own record of that tab, never from
// the message. Clearing is not available in private windows (their storage
// is in memory and leaves with the window).
#include "ui/main_window.h"

#include "app/clear_data.h"
#include "app/site_controls.h"
#include "core/codec.h"
#include "core/clear_data.h"
#include "core/site_controls.h"
#include "engine/extensions/ubol_page.h"
#include "platform/platform.h"

namespace birch::ui {

namespace {
bool IsWebAddress(const std::string& url) {
  return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
}
}  // namespace

void MainWindow::PushSiteControls() {
  if (!sidebar_ || destroyed_) {
    return;
  }
  core::site_controls::State state;
  std::optional<std::string> sel = selected_id();
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  if (sel && url && IsWebAddress(*url)) {
    state.tab_id = *sel;
    state.can_toggle = true;
    state.off = app::site_controls::IsOff(*url, ctx_.is_private);
    state.site = core::SiteKeyOf(*url);
    state.built_in =
        ctx_.is_private || ctx_.store->CurrentSpace(ctx_.session).profile_id.has_value();
    state.is_private = ctx_.is_private;
    state.can_toggle = !state.site.empty();
    state.can_open_ubol = !state.built_in && !engine::extensions::UbolSettingsUrl().empty();
  }
  state.can_clear = !ctx_.is_private;
  sidebar_->site_controls().Show(state.tab_id, core::site_controls::StateJson(state));
}

void MainWindow::ShowClearData() {
  if (destroyed_ || closing_window_ || !sidebar_ || ctx_.is_private) {
    return;  // private windows have nothing stored to clear
  }
  sidebar_->site_controls().OpenClearCard();
  if (sidebar_mode_ == "hidden") {
    core::ui_channel::Message message;
    message.action = "sidebar.mode";
    message.text = "peeking";
    SidebarAction(message);
  }
}

// The Mac's commands that act on the active page or on the app: print, the
// settings folder, Empty Cache, ad blocking for this site, Check for Updates,
// Show Main Window. False when the command cannot run here.
bool MainWindow::RunBrowserCommand(const std::string& id) {
  if (destroyed_ || closing_window_) return false;
  if (id == "window.show") {
    ctx_.host->ShowMainWindow();
    return true;
  }
  if (id == "tab.print") {
    // The selected page (or focused split pane); never one of Aureo's own
    // pages and never a preview.
    engine::Page* page = peek_open() ? nullptr : FindPage();
    const std::string& url = page ? page->committed_url() : std::string();
    if (!page || url.empty() || url.rfind("aureo:", 0) == 0) return false;
    return page->Print();
  }
  if (id == "tab.openInFallback") {
    // The Backup browser (Settings ▸ General) gets the page's address as its
    // one argument; never from a private window (its pages stay in Aureo).
    if (ctx_.is_private || peek_open()) return false;
    engine::Page* page = FindPage();
    const std::string url = page ? page->committed_url() : std::string();
    if (!IsWebAddress(url)) return false;
    const std::string name = ctx_.settings->fallbackBrowser;
    last_action_ = "fallback";
    switch (platform::OpenInBrowser(name, url)) {
      case platform::BrowserLaunch::kLaunched:
        return true;
      case platform::BrowserLaunch::kNotInstalled:
        Toast(name + " isn\u2019t installed");
        return false;
      case platform::BrowserLaunch::kFailed:
        Toast("Aureo can't open " + name + ".");
        return false;
    }
    return false;
  }
  if (id == "config.open") {
    if (ctx_.is_private) return false;
    last_action_ = "folder";
    if (platform::IsTestRun()) {
      platform::Log("config: would show the settings folder");
      return true;
    }
    // The file manager action opens the folder of the path it is given.
    if (!platform::ShowInFileManager(core::JoinPath(platform::ProfileDir(), "settings.json"))) {
      Toast("Aureo can't open the settings folder.");
      return false;
    }
    return true;
  }
  if (id == "cache.empty") {
    if (ctx_.is_private) return false;
    SettingsEmptyCache([this] {
      if (!destroyed_) Toast("Cache emptied");
    });
    return true;
  }
  if (id == "updates.check") {
    // The Linux test updater (Windows has none: the command is not listed).
#if defined(__linux__)
    if (ctx_.is_private) return false;
    CheckForUpdates();
    if (settings_ && !destroyed_) {
      ClosePeek();
      if (find_open()) find_->Close(false);
      settings_->Show("updates");
    }
    return true;
#else
    return false;
#endif
  }
  if (id == "blocking.toggleSite") {
    // The site shield's change (siteblock.set) for the selected page's site.
    std::optional<std::string> sel = selected_id();
    std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
    if (!url || !IsWebAddress(*url)) {
      Toast("Open a website first");
      return false;
    }
    const bool was_off = app::site_controls::IsOff(*url, ctx_.is_private);
    std::string site;
    if (!SetSiteBlocking(*sel, *url, !was_off, &site)) return false;
    Toast(std::string("Ad blocking is ") + (was_off ? "on" : "off") + " for " + site);
    return true;
  }
  return false;
}

// As the Mac: the page loads again under the new rule, once the blocker that
// runs in its profile follows (uBlock Origin Lite takes a moment).
bool MainWindow::SetSiteBlocking(const std::string& tab_id, const std::string& url, bool off,
                                 std::string* site) {
  const bool ubol_here = !ctx_.is_private && ProfileForTab(tab_id) == engine::Profile::Normal();
  CefRefPtr<MainWindow> self(this);
  auto reload = [self, tab_id] {
    if (self->destroyed_ || self->closing_window_) return;
    if (engine::Page* page = self->PageFor(tab_id)) page->Reload();
  };
  const bool changed = app::site_controls::SetOff(
      url, off, ctx_.is_private, site, [self, reload, ubol_here](bool ok) {
        if (self->destroyed_ || self->closing_window_) return;
        if (!ok) self->Toast("Blocking couldn\u2019t be changed. Try again.");
        else if (ubol_here) reload();
        self->PushSiteControls();
      });
  if (!changed) return false;
  if (!ubol_here) reload();
  PushSiteControls();
  return true;
}

void MainWindow::SiteControl(const core::ui_channel::Message& m) {
  namespace uc = core::ui_channel;
  if (destroyed_ || closing_window_ || !sidebar_) {
    return;
  }
  SiteControlsHost& controls = sidebar_->site_controls();
  std::optional<std::string> sel = selected_id();
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  const bool tab_ok = sel && url && IsWebAddress(*url) && m.id == *sel &&
                      m.id == controls.shown_tab();

  switch (m.kind) {
    case uc::Kind::kSiteBlockSet: {
      if (!tab_ok) {
        platform::Log("site controls: blocking toggle for a tab the sidebar isn't showing ignored");
        return;
      }
      std::string site;
      SetSiteBlocking(*sel, *url, !m.enabled, &site);
      return;
    }
    case uc::Kind::kUbolOpen: {
      // uBOL's own settings page, opened from this side only: the address is
      // built by the app; the message carries just the tab shown.
      const std::string page = engine::extensions::UbolSettingsUrl();
      const bool normal = !ctx_.is_private &&
          !ctx_.store->CurrentSpace(ctx_.session).profile_id.has_value();
      if (!tab_ok || !normal || page.empty()) {
        platform::Log("site controls: uBlock Origin Lite settings request refused");
        return;
      }
      NewTab(page, true);
      return;
    }
    case uc::Kind::kClearRun: {
      core::ClearRange range;
      if (ctx_.is_private || controls.busy() ||
          !core::ParseClearRange(m.text, &range) ||
          !(m.history || m.site_data || m.cache)) {
        platform::Log("site controls: clear request refused");
        return;
      }
      app::ClearRequest request;
      request.range = range;
      request.history = m.history;
      request.site_data = m.site_data;
      request.cache = m.cache;
      controls.set_busy(true);
      app::ClearBrowsingData(request, [self = CefRefPtr<MainWindow>(this),
                                       request](const app::ClearReport& report) {
        if (self->destroyed_ || !self->sidebar_) {
          return;
        }
        self->sidebar_->site_controls().set_busy(false);
        self->sidebar_->site_controls().SendResult(core::site_controls::ResultJson(
            app::site_controls::ClearResultText(request, report), true));
      });
      return;
    }
    case uc::Kind::kClearForget: {
      if (ctx_.is_private || controls.busy() || !tab_ok) {
        platform::Log("site controls: forget request refused");
        return;
      }
      const std::string key = core::SiteKeyOf(*url);
      controls.set_busy(true);
      const bool started = app::ForgetSite(
          *url, [self = CefRefPtr<MainWindow>(this), key](const app::ClearReport& report) {
            if (self->destroyed_ || !self->sidebar_) {
              return;
            }
            self->sidebar_->site_controls().set_busy(false);
            self->sidebar_->site_controls().SendResult(core::site_controls::ResultJson(
                app::site_controls::ForgetResultText(key, report), true));
          });
      if (!started) {
        controls.set_busy(false);
      }
      return;
    }
    case uc::Kind::kSiteForget: {
      if (ctx_.is_private || controls.busy() || pending_forget_site_.empty() ||
          m.text != pending_forget_site_) {
        platform::Log("site controls: site.forget request refused");
        return;
      }
      const std::string key = pending_forget_site_;
      pending_forget_site_.clear();
      controls.set_busy(true);
      const bool started = app::ForgetSite(
          key, [self = CefRefPtr<MainWindow>(this), key](const app::ClearReport&) {
            if (self->destroyed_ || !self->sidebar_) {
              return;
            }
            self->sidebar_->site_controls().set_busy(false);
            self->Toast("Aureo forgot " + key);
            self->RefreshHistory();
            if (self->settings_) {
              self->settings_->Refresh();
            }
          });
      if (!started) {
        controls.set_busy(false);
      }
      return;
    }
    default:
      return;
  }
}

}  // namespace birch::ui
