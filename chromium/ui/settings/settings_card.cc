#include "ui/settings/settings_card.h"

#include <algorithm>

#include "include/cef_task.h"

#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;
namespace se = core::settings_edit;

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

constexpr int kLeaveMs = 160;  // how long the card's "leave" runs before the overlay hides
// The Mac's Settings window: 820 x 600 pt, never smaller than 720 x 480
// (spec/visual look-settings.*); a smaller Aureo window gets a smaller card.
constexpr int kCardWidth = 820;
constexpr int kCardMaxHeight = 600;

}  // namespace

SettingsCard::SettingsCard(SettingsHost* host)
    : host_(host), page_(engine::UiPage::Create("settings", this, 0, false)) {}

SettingsCard::~SettingsCard() { *alive_ = false; }

void SettingsCard::Attach(CefRefPtr<CefWindow> window) {
  window_ = window;
  overlay_ = window->AddOverlayView(page_->view(), CEF_DOCKING_MODE_CUSTOM, true);
  overlay_->SetVisible(false);
}

void SettingsCard::SetOverlayVisible(bool visible) {
  overlay_visible_ = visible;
  if (overlay_ && overlay_->IsValid()) overlay_->SetVisible(visible);
}

void SettingsCard::Place() {
  if (!open_ || !window_ || !overlay_ || !overlay_->IsValid()) return;
  const CefSize size = window_->GetSize();
  if (size.width <= 0 || size.height <= 0) return;
  const int width = std::clamp(size.width - 32, 360, kCardWidth);
  const int height = std::clamp(size.height - 32, 280, kCardMaxHeight);
  const int top = std::clamp((size.height - height) / 3, 16, 90);
  overlay_->SetBounds(CefRect((size.width - width) / 2, top, width, std::min(height, size.height - top - 16)));
}

void SettingsCard::Show(const std::string& section) {
  if (closing_ || !overlay_) return;
  if (!section.empty()) section_ = section;
  if (open_) {
    Refresh();
    if (section_ == "memory") LoadWebsiteData(false);
    if (section_ == "blocking") host_->SettingsBlockingShown();
    return;
  }
  open_ = true;
  ++generation_;
  message_.clear();
  message_for_.clear();
  SetOverlayVisible(true);
  Place();
  Send();
  if (section_ == "memory") LoadWebsiteData(false);
  if (section_ == "blocking") host_->SettingsBlockingShown();
  page_->Focus();
  platform::Log("settings: opened");
}

void SettingsCard::ShowWebsiteData() {
  if (closing_ || !overlay_) return;
  Show("memory");
  Deliver("websitedata.show", "{}");
  LoadWebsiteData(true);
}

void SettingsCard::Close(bool give_back) {
  if (!open_) return;
  StopRecording();
  open_ = false;
  const int generation = ++generation_;
  pending_.clear();
  if (page_->ready()) page_->Send("settings.hide", "{}");
  platform::Log("settings: closed");
  if (!closing_) {
    CefPostDelayedTask(TID_UI,
                       new FnTask([this, generation, alive = alive_] {
                         if (!*alive || generation != generation_ || open_) return;
                         SetOverlayVisible(false);
                       }),
                       kLeaveMs);
  }
  if (give_back) host_->SettingsGiveBack();
}

void SettingsCard::BeginWindowClose() {
  if (closing_) return;
  closing_ = true;
  open_ = false;
  recording_ = false;
  ++generation_;
  if (overlay_) {
    overlay_->Destroy();
    overlay_ = nullptr;
  }
  page_->CloseDetached();
}

bool SettingsCard::closed() const { return page_->closed(); }

void SettingsCard::OnUiCrashed() {
  platform::Log("settings: page ended; closing the card");
  Close(false);
}

void SettingsCard::StopRecording() {
  if (!recording_) return;
  recording_ = false;
  host_->SettingsRecording(false);
}

// ---- state to the page -------------------------------------------------------------------------

void SettingsCard::Say(const std::string& scope, const std::string& text, bool ok) {
  message_for_ = scope;
  message_ = text;
  message_ok_ = ok;
}

void SettingsCard::Refresh() {
  if (open_) Send();
}

void SettingsCard::Freed(const std::string& text) {
  freed_ = text;
  Refresh();
}

void SettingsCard::Deliver(const std::string& name, const std::string& json) {
  if (page_->ready()) {
    page_->Send(name, json);
    return;
  }
  pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                [&](const auto& p) { return p.first == name; }),
                 pending_.end());
  pending_.emplace_back(name, json);
}

void SettingsCard::Send() {
  se::SettingsView view;
  view.settings = host_->SettingsNow();
  host_->SettingsLook(&view.colors, &view.background);
  view.section = section_;
  view.update_json = host_->SettingsUpdateJson();
  view.ubol = host_->SettingsUbolAvailable();
  view.freed = freed_;
  view.message = message_;
  view.message_for = message_for_;
  view.message_ok = message_ok_;
  view.recording = recording_;
  view.shortcuts = host_->SettingsShortcuts();
  view.zoom_sites = host_->SettingsZoomSites();
  view.history_pages = host_->SettingsHistoryPages();
  view.site_count = site_count_;
  view.cache = cache_;
  const platform::DefaultBrowserInfo def = host_->SettingsDefaultBrowser();
  view.default_browser_supported = def.supported;
  view.is_default_browser = def.is_default;
  view.default_browser_name = def.current;
  host_->SettingsDrmStatus(&view.drm_enabled, &view.drm_restart_required, &view.drm_status);
  Deliver("settings.state", se::SettingsStateJson(view));
}

void SettingsCard::SendWebsiteData() {
  Deliver("websitedata.state",
          se::WebsiteDataStateJson(website_loading_, website_removing_, website_sites_));
}

void SettingsCard::LoadWebsiteData(bool notify_loading) {
  if (website_loading_) return;
  website_loading_ = true;
  if (notify_loading) SendWebsiteData();
  host_->SettingsWebsiteDataList([this, alive = alive_](std::vector<core::WebsiteDataRow> sites) {
    if (!*alive) return;
    website_loading_ = false;
    website_sites_ = std::move(sites);
    site_count_ = website_sites_.size();
    if (open_) {
      SendWebsiteData();
      Send();
    }
  });
}

void SettingsCard::DrainWebsiteRemoveQueue() {
  if (remove_queue_.empty()) {
    website_removing_ = false;
    if (open_) {
      LoadWebsiteData(true);
    } else {
      website_loading_ = false;
    }
    return;
  }
  std::vector<std::string> batch;
  batch.swap(remove_queue_);
  host_->SettingsWebsiteDataRemove(batch, [this, alive = alive_] {
    if (!*alive) return;
    DrainWebsiteRemoveQueue();
  });
}

// ---- messages ------------------------------------------------------------------------------------

void SettingsCard::OnUiMessage(const uc::Message& m) {
  if (m.kind == uc::Kind::kUiReady) {
    std::vector<std::pair<std::string, std::string>> list;
    list.swap(pending_);
    for (const auto& p : list) page_->Send(p.first, p.second);
    return;
  }
  if (!open_) return;  // a late message from a card that has closed
  switch (m.kind) {
    case uc::Kind::kSettingsBool: {
      const std::string error = host_->SettingsSetBool(m.text, m.enabled);
      Say(m.text, error, false);
      Send();
      break;
    }
    case uc::Kind::kSettingsNumber: {
      const std::string error = host_->SettingsSetNumber(m.text, m.value);
      Say(m.text, error, false);
      Send();
      break;
    }
    case uc::Kind::kSettingsSearch: {
      std::string why;
      if (!se::ValidSearchName(m.target) || !se::ValidSearchTemplate(m.text, &why)) {
        Say("search", why.empty() ? "That is not a valid search engine." : why, false);
      } else {
        const std::string error = host_->SettingsSetSearch(m.target, m.text);
        Say("search", error.empty() ? "Saved." : error, error.empty());
      }
      Send();
      break;
    }
    case uc::Kind::kSettingsFallback: {
      const std::string error = host_->SettingsSetFallback(m.text);
      Say("fallback", error.empty() ? "Saved." : error, error.empty());
      Send();
      break;
    }
    case uc::Kind::kSettingsUnblock:
      host_->SettingsUnblock(m.text);
      Send();
      break;
    case uc::Kind::kSettingsSection:
      section_ = m.text;
      StopRecording();
      if (section_ == "memory") LoadWebsiteData(false);
      if (section_ == "blocking") host_->SettingsBlockingShown();
      break;
    case uc::Kind::kSettingsClose:
      Close(true);
      break;
    case uc::Kind::kSettingsClear:
      host_->SettingsOpenClear();
      break;
    case uc::Kind::kSettingsImport:
      host_->SettingsOpenImport();
      break;
    case uc::Kind::kSettingsUbol:
      host_->SettingsOpenUbol();
      break;
    case uc::Kind::kSettingsFreeMemory:
      freed_ = "Working…";
      Send();
      host_->SettingsFreeMemory();
      break;
    case uc::Kind::kSettingsZoomReset:
      host_->SettingsZoomReset();
      Send();
      break;
    case uc::Kind::kSettingsListAdd:
    case uc::Kind::kSettingsListRemove: {
      const std::string error = host_->SettingsListChange(m.target, m.text, m.kind == uc::Kind::kSettingsListAdd);
      Say(m.target, error, false);
      Send();
      break;
    }
    case uc::Kind::kSettingsHistory:
      host_->SettingsOpenHistory();
      break;
    case uc::Kind::kSettingsEmptyCache:
      cache_ = "Emptying…";
      Send();
      host_->SettingsEmptyCache([this, alive = alive_] {
        if (!*alive) return;
        cache_ = "Emptied";
        Refresh();
      });
      break;
    case uc::Kind::kSettingsDefaultBrowser: {
      const std::string error = host_->SettingsMakeDefaultBrowser();
      Say("defaultBrowser", error, false);
      Send();
      break;
    }
    case uc::Kind::kWebsiteDataList:
      LoadWebsiteData(true);
      break;
    case uc::Kind::kWebsiteDataRemove:
      if (std::find(remove_queue_.begin(), remove_queue_.end(), m.text) == remove_queue_.end()) {
        remove_queue_.push_back(m.text);
      }
      if (!website_removing_) {
        website_removing_ = true;
        SendWebsiteData();
        DrainWebsiteRemoveQueue();
      }
      break;
    case uc::Kind::kUpdateCheck:
      host_->SettingsUpdateCheck();
      break;
    case uc::Kind::kUpdateInstall:
      host_->SettingsUpdateInstall();
      break;
    case uc::Kind::kUpdateAutomatic:
      host_->SettingsUpdateAutomatic(m.enabled);
      Send();
      break;
    case uc::Kind::kSettingsDrm: {
      const std::string error = host_->SettingsSetDrm(m.enabled);
      Say("drm", error, false);
      Send();
      break;
    }
    case uc::Kind::kShortcutRecord:
      if (m.enabled != recording_) {
        recording_ = m.enabled;
        host_->SettingsRecording(m.enabled);
      }
      break;
    case uc::Kind::kShortcutSet:
    case uc::Kind::kShortcutReset:
    case uc::Kind::kShortcutResetAll: {
      StopRecording();
      const SettingsHost::ShortcutOp op = m.kind == uc::Kind::kShortcutSet ? SettingsHost::ShortcutOp::kSet
                                          : m.kind == uc::Kind::kShortcutReset ? SettingsHost::ShortcutOp::kReset
                                                                               : SettingsHost::ShortcutOp::kResetAll;
      const se::ShortcutCheck check = host_->SettingsShortcutChange(op, m.target, m.text);
      if (check.verdict == se::ShortcutVerdict::kOk) {
        Say("shortcuts", op == SettingsHost::ShortcutOp::kResetAll ? "Every shortcut is back to its default." : "", true);
      } else {
        Say("shortcuts", check.message, false);
      }
      Send();
      break;
    }
    default:
      break;  // other pages' messages
  }
}

}  // namespace birch::ui
