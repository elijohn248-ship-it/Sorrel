// MainWindow's side of the site button and the site panel (the Mac's
// SitePanel.swift): blocked pop-ups with Open / Open All / Always Allow, the
// per-site pop-ups switch and the page's location line. The sidebar page
// draws it under the address box (ui/web/sidebar/sitepanel.js); this file
// decides what it says and acts on its few messages. A message counts only
// when the panel was shown for the tab that is still selected; the site and
// every address come from Birch's own record of that tab, never from the
// message. Pop-ups always open as tabs in the current space, never windows.
// A private window's allowances live in memory and go with the window.
#include <chrono>

#include "core/settings_edit.h"
#include "core/site.h"
#include "core/site_panel.h"
#include "engine/engine.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

namespace {

bool IsWebAddress(const std::string& url) {
  return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
}

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

}  // namespace

bool MainWindow::PopupsAllowedFor(const std::string& page_url) const {
  const std::optional<std::string> host = core::UrlHost(page_url);
  if (!host) return false;
  if (ctx_.is_private) {
    return core::SiteHostIsIn(host, std::vector<std::string>(private_popup_sites_.begin(),
                                                             private_popup_sites_.end()));
  }
  return core::SiteHostIsIn(host, ctx_.settings->popupAllowedSites);
}

void MainWindow::AttachPopupCheck(engine::Page* page) {
  if (!page) return;
  page->SetPopupAllowCheck([this](const std::string& url) {
    return !destroyed_ && PopupsAllowedFor(url);
  });
}

void MainWindow::PushSiteButton() {
  if (!sidebar_ || destroyed_) return;
  std::optional<std::string> sel = selected_id();
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  engine::Page* page = sel ? PageFor(*sel) : nullptr;
  const bool web = sel && url && IsWebAddress(*url);
  const int blocked = web && page ? page->blocked_popup_count() : 0;
  const bool location = web && page && page->location_status() == engine::LocationStatus::kAllowed;
  const std::string site =
      web ? core::SiteDisplay(core::UrlHost(*url)).value_or(std::string()) : std::string();
  sidebar_->site_controls().ShowButton(core::site_panel::ButtonJson(
      web ? *sel : std::string(), core::site_panel::ButtonState(web, blocked, location), blocked,
      site));
  // The panel belongs to the tab and site it was shown for.
  if (site_panel_open_) {
    if (!web || *sel != sidebar_->site_controls().panel_tab()) {
      CloseSitePanel();
    }
  }
}

void MainWindow::PagePopupsChanged(const std::string& tab_id, bool blocked_now) {
  if (destroyed_ || closing_window_ || !sidebar_ || selected_id() != tab_id) return;
  PushSiteButton();
  if (blocked_now && !site_panel_open_) {
    OpenSitePanel(true);
  } else if (site_panel_open_) {
    PushSitePanel(false);
  }
}

void MainWindow::PushSitePanel(bool by_itself) {
  std::optional<std::string> sel = selected_id();
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  engine::Page* page = sel ? PageFor(*sel) : nullptr;
  if (!sel || !url || !IsWebAddress(*url) || !page) return;
  core::site_panel::State state;
  state.tab_id = *sel;
  const std::optional<std::string> host = core::UrlHost(*url);
  state.site = core::SiteSettingsKey(host).value_or(std::string());
  state.shown = core::SiteDisplay(host).value_or(std::string());
  state.secure = url->rfind("https://", 0) == 0;
  state.allowed = PopupsAllowedFor(*url);
  state.can_save = !ctx_.is_private;
  state.location = !engine::LocationAsksEnabled() ? "unavailable"
                   : page->location_status() == engine::LocationStatus::kAllowed ? "allowed"
                   : page->location_status() == engine::LocationStatus::kDenied ? "denied" : "none";
  state.by_itself = by_itself;
  state.blocked = page->blocked_popup_count();
  const std::vector<engine::BlockedPopup>& list = page->blocked_popups();
  for (auto it = list.rbegin(); it != list.rend() && state.popups.size() < 3; ++it) {
    state.popups.push_back({it->id, core::site_panel::PopupLabel(it->url)});
  }
  if (state.site.empty()) return;
  sidebar_->site_controls().ShowPanel(*sel, core::site_panel::PanelJson(state));
}

void MainWindow::OpenSitePanel(bool by_itself) {
  if (destroyed_ || closing_window_ || !sidebar_) return;
  std::optional<std::string> sel = selected_id();
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  if (!sel || !url || !IsWebAddress(*url)) return;
  // The panel belongs to this tab before anything refreshes the window.
  site_panel_open_ = true;  // also holds a peeking sidebar out while the panel shows
  site_panel_ms_ = Now();
  PushSitePanel(by_itself);
  if (sidebar_->site_controls().panel_tab() != *sel) {
    site_panel_open_ = false;
    return;
  }
  if (sidebar_mode_ == "hidden") {
    // The panel hangs from the address box, which a hidden sidebar doesn't
    // show: bring the sidebar out (it hides as usual once the panel closes).
    core::ui_channel::Message message;
    message.action = "sidebar.mode";
    message.text = "peeking";
    SidebarAction(message);
  }
  platform::Log(std::string("site panel: open") + (by_itself ? " by itself" : "") +
                (ctx_.is_private ? " private" : " normal"));
  SyncEscape();
}

void MainWindow::CloseSitePanel() {
  if (!site_panel_open_) return;
  site_panel_open_ = false;
  if (sidebar_ && !destroyed_) sidebar_->site_controls().ClosePanel();
  platform::Log(std::string("site panel: closed private=") + (ctx_.is_private ? "yes" : "no"));
  SyncEscape();
}

void MainWindow::SitePanelAction(const core::ui_channel::Message& m) {
  namespace uc = core::ui_channel;
  if (destroyed_ || closing_window_ || !sidebar_) return;
  std::optional<std::string> sel = selected_id();
  std::optional<std::string> url = sel ? UrlOf(*sel) : std::nullopt;
  engine::Page* page = sel ? PageFor(*sel) : nullptr;
  const bool tab_ok = sel && url && page && IsWebAddress(*url);
  if (m.kind == uc::Kind::kSitePanelOpen) {
    if (!tab_ok) return;
    if (site_panel_open_) {
      CloseSitePanel();  // the site button toggles
    } else {
      OpenSitePanel(false);
    }
    return;
  }
  // Every other message names the panel that is showing, for this tab.
  if (!tab_ok || !site_panel_open_ || sidebar_->site_controls().panel_tab() != *sel) {
    platform::Log("site panel: a message for a panel that isn't showing ignored");
    return;
  }
  const std::string key = core::SiteSettingsKey(core::UrlHost(*url)).value_or(std::string());
  auto allow = [&](bool on) {
    if (ctx_.is_private) {
      if (on) {
        private_popup_sites_.insert(key);
      } else {
        for (auto it = private_popup_sites_.begin(); it != private_popup_sites_.end();) {
          it = core::SiteHostIsIn(core::UrlHost(*url), {*it}) ? private_popup_sites_.erase(it)
                                                             : std::next(it);
        }
      }
      return;
    }
    if (on) {
      ctx_.host->ChangeSettingList("popupAllowedSites", key, true);
    } else {
      // Every entry that covers this site (the site, a parent or a bare brand).
      const std::vector<std::string> entries = ctx_.settings->popupAllowedSites;
      for (const std::string& e : entries) {
        if (core::SiteHostIsIn(core::UrlHost(*url), {e})) {
          ctx_.host->ChangeSettingList("popupAllowedSites", e, false);
        }
      }
    }
  };
  auto open_urls = [&](const std::vector<std::string>& urls) {
    bool first = true;
    for (const std::string& u : urls) {
      if (u.empty() || !IsWebAddress(u)) continue;
      NewTab(u, first);
      first = false;
    }
  };
  switch (m.kind) {
    case uc::Kind::kPopupOpen: {
      const std::string target = page->TakeBlockedPopup(m.id);
      if (target.empty()) {
        platform::Log("site panel: open of a pop-up it doesn't hold ignored");
        return;
      }
      open_urls({target});
      return;
    }
    case uc::Kind::kPopupOpenAll:
      open_urls(page->TakeAllBlockedPopups());
      return;
    case uc::Kind::kPopupAllowSite:
      if (key.empty() || m.text != key) {
        platform::Log("site panel: allow for a site other than the page's ignored");
        return;
      }
      allow(true);
      open_urls(page->TakeAllBlockedPopups());
      PushSiteButton();
      PushSitePanel(false);
      return;
    case uc::Kind::kPopupSetSite:
      if (key.empty() || m.text != key) {
        platform::Log("site panel: switch for a site other than the page's ignored");
        return;
      }
      allow(m.enabled);
      PushSitePanel(false);
      return;
    default:
      return;
  }
}

}  // namespace birch::ui
