#include "ui/sidebar/sitecontrols_host.h"

#include "core/json.h"

namespace birch::ui {

void SiteControlsHost::Show(const std::string& tab_id, const std::string& json) {
  tab_ = tab_id;
  if (json == json_) {
    return;
  }
  json_ = json;
  page_->Send("sitecontrols.state", json_);
}

void SiteControlsHost::ShowButton(const std::string& json) {
  if (json == button_json_) return;
  button_json_ = json;
  page_->Send("sitebutton.state", json);
}

void SiteControlsHost::ShowPanel(const std::string& tab_id, const std::string& json) {
  panel_tab_ = tab_id;
  page_->Send("sitepanel.show", json);
}

void SiteControlsHost::ClosePanel() {
  panel_tab_.clear();
  page_->Send("sitepanel.close", "{}");
}

void SiteControlsHost::OpenClearCard() { page_->Send("clear.show", "{}"); }

void SiteControlsHost::OpenForgetDialog(const std::string& site) {
  page_->Send("forget.show", core::Json({{"site", site}}).dump());
}

void SiteControlsHost::SendResult(const std::string& json) {
  page_->Send("clear.result", json);
}

void SiteControlsHost::Resend() {
  if (!json_.empty()) {
    page_->Send("sitecontrols.state", json_);
  }
  if (!button_json_.empty()) {
    page_->Send("sitebutton.state", button_json_);
  }
}

}  // namespace birch::ui
