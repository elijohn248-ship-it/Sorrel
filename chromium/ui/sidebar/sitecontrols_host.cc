#include "ui/sidebar/sitecontrols_host.h"

namespace birch::ui {

void SiteControlsHost::Show(const std::string& tab_id, const std::string& json) {
  tab_ = tab_id;
  if (json == json_) {
    return;
  }
  json_ = json;
  page_->Send("sitecontrols.state", json_);
}

void SiteControlsHost::OpenClearCard() { page_->Send("clear.show", "{}"); }

void SiteControlsHost::SendResult(const std::string& json) {
  page_->Send("clear.result", json);
}

void SiteControlsHost::Resend() {
  if (!json_.empty()) {
    page_->Send("sitecontrols.state", json_);
  }
}

}  // namespace birch::ui
