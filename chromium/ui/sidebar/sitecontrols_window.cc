// MainWindow's side of the sidebar's site controls: the per-site blocking
// toggle, Clear Browsing Data and Forget This Site (app/site_controls.h,
// app/clear_data.h). A message counts only when it names the tab the sidebar
// was last shown the controls for and that is still the selected one; the
// address and the site come from Birch's own record of that tab, never from
// the message. Clearing is not available in private windows (their storage
// is in memory and leaves with the window).
#include "ui/main_window.h"

#include "app/clear_data.h"
#include "app/site_controls.h"
#include "core/clear_data.h"
#include "core/site.h"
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
    state.site = core::SiteSettingsKey(core::UrlHost(*url)).value_or(std::string());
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
      if (app::site_controls::SetOff(*url, !m.enabled, ctx_.is_private, &site)) {
        Reload();  // as the Mac: the page loads again under the new rule
        PushSiteControls();
      }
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
            self->Toast("Birch forgot " + key);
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
