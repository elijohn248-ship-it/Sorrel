#include "ui/sidebar/sidebar_host.h"

#include <algorithm>

#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;

SidebarHost::SidebarHost(WindowActions* actions, int width, bool is_private)
    : actions_(actions),
      // See-through where CEF allows it, so the slide can run in the page's
      // compositor (see MainWindow::StartSidebarSlide).
      page_(engine::UiPage::Create("sidebar", this, width, is_private, true)),
      asks_(page_.get()),
      site_controls_(page_.get()) {
  state_.is_private = is_private;
}

SidebarHost::~SidebarHost() = default;

void SidebarHost::Update(uc::SidebarState state) {
  state_ = std::move(state);
  page_->Send("state", uc::SidebarStateJson(state_));
}

void SidebarHost::UpdateDownloads(const std::string& json) {
  if (json == downloads_json_) return;
  downloads_json_ = json;
  page_->Send("downloads.state", json);
}

void SidebarHost::UpdateRecent(const std::string& json) {
  if (json == recent_json_) return;
  recent_json_ = json;
  page_->Send("downloads.recent", json);
}

void SidebarHost::DownloadLanded() { page_->Send("downloads.land", "{}"); }

void SidebarHost::UpdateBackdrop(const std::string& json) {
  if (json == backdrop_json_) return;
  backdrop_json_ = json;
  page_->Send("sidebar.backdrop", json);
}

void SidebarHost::UpdateStatus(const std::string& json) {
  update_status_=json;page_->Send("update.state",json);
}
void SidebarHost::BeginNewTab() {
  new_tab_mode_ = true;
  SendFocus();
}

void SidebarHost::FocusAddress() {
  new_tab_mode_ = false;
  SendFocus();
}

void SidebarHost::EndAddressEditing() {
  new_tab_mode_=false;focus_pending_=false;
  page_->Send("address.dismiss", "{}");
}
void SidebarHost::CopyText(const std::string& text) {
  page_->Send("clipboard.copy", "{\"text\":" + uc::JsonQuote(text) + "}");
}
void SidebarHost::CustomizeSpace() {
  page_->Send("space.customize", "{}");
}

void SidebarHost::BeginRename(const std::string& id) {
  if (id.empty()) return;
  page_->Focus();
  page_->Send("row.rename", "{\"id\":" + uc::JsonQuote(id) + "}");
}
void SidebarHost::SendFocus() {
  page_->Focus();
  focus_pending_ = !page_->ready();
  page_->Send("address.focus",
              uc::FocusAddressJson(new_tab_mode_, state_.full_url));
}

std::string SidebarHost::address_text() const {
  return state_.address.text.value_or(std::string());
}

std::vector<std::string> SidebarHost::RowTitles() const {
  std::vector<std::string> out;
  for (const core::SidebarRow& r : state_.rows) {
    if (!r.target_id.empty()) {
      out.push_back(r.title);
    }
  }
  return out;
}

bool SidebarHost::IsShownTab(const std::string& id) const {
  for (const core::SidebarRow& r : state_.rows) {
    if (r.target_id.empty()) continue;
    if (r.target_id == id || r.item_id == id) return true;
    for (const std::string& pane : r.panes) {
      if (pane == id) return true;
    }
  }
  return false;
}

bool SidebarHost::IsShownFolder(const std::string& id) const {
  for (const core::SidebarRow& r : state_.rows) {
    if (r.kind == core::SidebarRow::Kind::kFolder && r.item_id == id) {
      return true;
    }
  }
  return false;
}

bool SidebarHost::IsShownItem(const std::string& id) const {
  for (const core::SidebarRow& r : state_.rows) {
    if (r.kind == core::SidebarRow::Kind::kSeparator) continue;
    if (r.item_id == id || (!r.target_id.empty() && r.target_id == id)) {
      return true;
    }
  }
  return false;
}

bool SidebarHost::IsShownPane(const std::string& split_id,
                              const std::string& pane_id) const {
  for (const core::SidebarRow& r : state_.rows) {
    if (r.kind == core::SidebarRow::Kind::kSplit && r.item_id == split_id) {
      for (const std::string& pane : r.panes) {
        if (pane == pane_id) return true;
      }
    }
  }
  return false;
}

void SidebarHost::OnUiMessage(const uc::Message& m) {
  switch (m.kind) {
    case uc::Kind::kUpdateAutomatic: actions_->SetAutomaticUpdateChecks(m.enabled); break;
    case uc::Kind::kUpdateCheck: actions_->CheckForUpdates(); break;
    case uc::Kind::kUpdateInstall: actions_->InstallUpdate(); break;
    case uc::Kind::kSidebarAction:
      if (m.action == "space.delete" || m.action == "space.logins" ||
          m.action == "space.sleep") {
        if ((state_.is_private && m.action != "space.sleep") ||
            std::none_of(state_.spaces.begin(), state_.spaces.end(),
                         [&](const core::Space& space) { return space.id == m.id; })) {
          platform::Log("sidebar: space action unavailable");
          break;
        }
      } else if (m.action.rfind("tab.", 0) == 0 || m.action.rfind("split.", 0) == 0) {
        if (!IsShownTab(m.id) ||
            (m.action == "split.removeTab" && !IsShownPane(m.id, m.target)) ||
            (m.action == "split.open" && !m.target.empty() && !IsShownTab(m.target))) {
          platform::Log("sidebar: row action on an item it doesn't show ignored");
          break;
        }
      } else if (m.action == "item.rename") {
        if (!IsShownItem(m.id)) {
          platform::Log("sidebar: rename on an item it doesn't show ignored");
          break;
        }
      } else if (m.action == "folder.ungroup" || m.action == "folder.createInside") {
        if (!IsShownFolder(m.id)) {
          platform::Log("sidebar: folder action on a folder it doesn't show ignored");
          break;
        }
      }
      actions_->SidebarAction(m);
      break;
    case uc::Kind::kUiReady:
      // Before the first state: the page lays out its hidden strip for it.
      if (page_->transparent()) page_->Send("sidebar.motion", "{\"compositor\":true}");
      page_->Send("update.state",update_status_);
      page_->Send("state", uc::SidebarStateJson(state_));
      asks_.Resend();
      site_controls_.Resend();
      if (!downloads_json_.empty()) page_->Send("downloads.state", downloads_json_);
      if (!recent_json_.empty()) page_->Send("downloads.recent", recent_json_);
      if (!backdrop_json_.empty()) page_->Send("sidebar.backdrop", backdrop_json_);
      if (focus_pending_ || new_tab_mode_) {
        SendFocus();
      }
      break;
    case uc::Kind::kTabSelect:
      if (IsShownTab(m.id)) {
        actions_->SelectTab(m.id);
      } else {
        platform::Log("sidebar: select of a tab it doesn't show ignored");
      }
      break;
    case uc::Kind::kTabClose:
      if (IsShownTab(m.id)) {
        actions_->CloseTab(m.id);
      } else {
        platform::Log("sidebar: close of a tab it doesn't show ignored");
      }
      break;
    case uc::Kind::kTabNew:
      actions_->StartNewTab();
      break;
    case uc::Kind::kNavBack:
      actions_->GoBack();
      break;
    case uc::Kind::kNavForward:
      actions_->GoForward();
      break;
    case uc::Kind::kNavReload:
      actions_->Reload();
      break;
    case uc::Kind::kAddressSubmit: {
      bool in_new_tab = new_tab_mode_;
      new_tab_mode_ = false;
      if (!m.text.empty()) {
        actions_->SubmitAddress(m.text, in_new_tab);
      }
      break;
    }
    case uc::Kind::kAddressCancel:
      new_tab_mode_ = false;
      actions_->CancelAddress();
      break;
    case uc::Kind::kAddressBlur:
      new_tab_mode_ = false;
      break;
    case uc::Kind::kAskAnswer:
    case uc::Kind::kAskSignIn:
      actions_->AskAnswer(m);
      break;
    case uc::Kind::kSiteBlockSet:
    case uc::Kind::kClearRun:
    case uc::Kind::kClearForget:
    case uc::Kind::kSiteForget:
    case uc::Kind::kUbolOpen:
      actions_->SiteControl(m);
      break;
    case uc::Kind::kSitePanelOpen:
    case uc::Kind::kPopupOpen:
    case uc::Kind::kPopupOpenAll:
    case uc::Kind::kPopupAllowSite:
    case uc::Kind::kPopupSetSite:
      actions_->SitePanelAction(m);
      break;
    case uc::Kind::kMediaToggle:
    case uc::Kind::kMediaMute:
    case uc::Kind::kMediaSeek:
    case uc::Kind::kMediaSelect:
      actions_->MediaAction(m);
      break;
    case uc::Kind::kMotionFrame:
      actions_->MotionFrame(static_cast<int>(m.index), m.value);
      break;
    case uc::Kind::kTabCopyUrl:
      actions_->CopyCurrentUrl();
      break;
    case uc::Kind::kClipboardReady:
      actions_->CopyClipboardReady();
      break;
    case uc::Kind::kLibraryShow:
    case uc::Kind::kHistorySearch:
    case uc::Kind::kHistoryRemove:
    case uc::Kind::kHistoryForget:
    case uc::Kind::kDownloadOpen:
    case uc::Kind::kDownloadShow:
    case uc::Kind::kDownloadRemove:
    case uc::Kind::kHistoryOpen:
      actions_->LibraryAction(m);
      break;
    case uc::Kind::kCommandBarQuery:
    case uc::Kind::kCommandBarSubmit:
    case uc::Kind::kCommandBarPick:
    case uc::Kind::kCommandBarCancel:
    case uc::Kind::kSwitcherRelease:
    case uc::Kind::kSwitcherPick:
    case uc::Kind::kSwitcherCancel:
    case uc::Kind::kPeekClose:
    case uc::Kind::kPeekExpand:
    case uc::Kind::kPeekSplit:
    case uc::Kind::kMiniExpand:
    case uc::Kind::kSplitDrag:
    case uc::Kind::kFindQuery:
    case uc::Kind::kFindNext:
    case uc::Kind::kFindPrevious:
    case uc::Kind::kFindClose:
    case uc::Kind::kImportSource:
    case uc::Kind::kImportToggle:
    case uc::Kind::kImportRun:
    case uc::Kind::kImportBack:
    case uc::Kind::kImportClose:
    case uc::Kind::kSettingsBool:
    case uc::Kind::kSettingsNumber:
    case uc::Kind::kSettingsSearch:
    case uc::Kind::kSettingsFallback:
    case uc::Kind::kSettingsUnblock:
    case uc::Kind::kSettingsClose:
    case uc::Kind::kSettingsClear:
    case uc::Kind::kSettingsImport:
    case uc::Kind::kSettingsUbol:
    case uc::Kind::kSettingsFreeMemory:
    case uc::Kind::kSettingsSection:
    case uc::Kind::kSettingsZoomReset:
    case uc::Kind::kSettingsListAdd:
    case uc::Kind::kSettingsListRemove:
    case uc::Kind::kSettingsHistory:
    case uc::Kind::kSettingsEmptyCache:
    case uc::Kind::kSettingsDefaultBrowser:
    case uc::Kind::kSettingsDrm:
    case uc::Kind::kWebsiteDataList:
    case uc::Kind::kWebsiteDataRemove:
    case uc::Kind::kShortcutSet:
    case uc::Kind::kShortcutReset:
    case uc::Kind::kShortcutResetAll:
    case uc::Kind::kShortcutRecord:
      break;  // not the sidebar's messages
  }
}

void SidebarHost::OnUiCrashed() {
  platform::Log("sidebar: page ended; reloading");
}

}  // namespace birch::ui
