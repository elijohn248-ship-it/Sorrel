#include "ui/sidebar/asks_host.h"

namespace birch::ui {

bool AsksHost::Show(const core::asks::Request& request) {
  if (!id_.empty()) {
    return false;
  }
  id_ = request.id;
  json_ = core::asks::RequestJson(request);
  page_->Send("asks.show", json_);
  return true;
}

void AsksHost::Focus() {
  if (id_.empty()) {
    return;
  }
  page_->Focus();
  page_->Send("asks.focus", "{}");
}

void AsksHost::Clear(const std::string& id) {
  if (id_.empty() || id != id_) {
    return;
  }
  id_.clear();
  json_.clear();
  page_->Send("asks.clear", "{}");
}

void AsksHost::Resend() {
  if (!id_.empty()) {
    page_->Send("asks.show", json_);
  }
}

}  // namespace birch::ui
