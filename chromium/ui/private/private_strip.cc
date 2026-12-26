#include "ui/private/private_strip.h"

#include <algorithm>
#include <utility>

#include "core/codec.h"
#include "ui/main_window.h"

namespace birch::ui {

namespace uc = core::ui_channel;

PrivateStrip::PrivateStrip(MainWindow* window) : window_(window) {
  page_ = engine::UiPage::Create("peek", this, 0, /*dark=*/true);
  state_.mode = "private";
  state_.is_private = true;
#if defined(__linux__)
  state_.window_controls = true;
#endif
}

PrivateStrip::~PrivateStrip() {
  if (overlay_ && overlay_->IsValid()) overlay_->Destroy();
}

void PrivateStrip::Attach(CefRefPtr<CefWindow> window) {
  if (!window || !page_ || !page_->view()) return;
  overlay_ = window->AddOverlayView(page_->view(), CEF_DOCKING_MODE_CUSTOM, true);
  overlay_->SetVisible(false);
}

void PrivateStrip::Place(const CefRect& bounds) {
  if (!overlay_ || !overlay_->IsValid() || bounds.width <= 0) return;
  bounds_ = bounds;
  if (overlay_->GetBounds() != bounds) overlay_->SetBounds(bounds);
  if (!shown_) {
    overlay_->SetVisible(true);
    shown_ = true;
  }
}

void PrivateStrip::Hide() {
  if (shown_ && overlay_ && overlay_->IsValid()) overlay_->SetVisible(false);
  shown_ = false;
}

bool PrivateStrip::ready() const { return page_ && page_->ready(); }

void PrivateStrip::BeginWindowClose() {
  if (overlay_ && overlay_->IsValid()) overlay_->Destroy();
  overlay_ = nullptr;
  shown_ = false;
  if (page_) page_->CloseDetached();
}

bool PrivateStrip::closed() const { return !page_ || page_->closed(); }

void PrivateStrip::OnUiClosed() { window_->FindPieceClosed(); }

void PrivateStrip::Update(uc::PeekState state) {
  state.mode = "private";
  state.is_private = true;
  state.window_controls = state_.window_controls;
  const bool changed = state.host != state_.host || state.title != state_.title ||
                       state.secure != state_.secure || state.loading != state_.loading ||
                       state.background != state_.background;
  state_ = std::move(state);
  if (changed) Push(false);
}

void PrivateStrip::Push(bool opening) {
  if (!ready()) return;
  page_->Send(opening ? "peek.show" : "peek.state", uc::PeekStateJson(state_));
}

void PrivateStrip::FocusAddress(const std::string& full_url) {
  if (!ready()) return;
  page_->Focus();
  page_->Send("address.focus", uc::FocusAddressJson(full_url.empty(), full_url));
}

std::vector<CefDraggableRegion> PrivateStrip::DragRegions() const {
  std::vector<CefDraggableRegion> out;
  if (!shown_) return out;
  for (const CefDraggableRegion& r : regions_) {
    CefDraggableRegion moved = r;
    moved.bounds.x += bounds_.x;
    moved.bounds.y += bounds_.y;
    const int right = std::min(moved.bounds.x + moved.bounds.width, bounds_.x + bounds_.width);
    const int bottom = std::min(moved.bounds.y + moved.bounds.height, bounds_.y + bounds_.height);
    moved.bounds.width = right - moved.bounds.x;
    moved.bounds.height = bottom - moved.bounds.y;
    if (moved.bounds.width > 0 && moved.bounds.height > 0) out.push_back(moved);
  }
  return out;
}

void PrivateStrip::OnUiDragRegions(const std::vector<CefDraggableRegion>& regions) {
  regions_ = regions;
  window_->ApplyDragRegions();
}

void PrivateStrip::OnUiMessage(const uc::Message& m) {
  switch (m.kind) {
    case uc::Kind::kUiReady:
      Push(true);
      break;
    case uc::Kind::kAddressSubmit:
      if (!core::TrimSpaces(m.text).empty()) window_->SubmitAddress(m.text, !window_->HasSelectedTab());
      break;
    case uc::Kind::kAddressCancel:
      window_->CancelAddress();
      break;
    case uc::Kind::kSidebarAction:
      // Only the caption buttons; SidebarAction ignores window.* outside Linux.
      if (m.action == "window.close" || m.action == "window.minimize" || m.action == "window.maximize") {
        window_->SidebarAction(m);
      }
      break;
    default:
      break;  // other pages' messages
  }
}

}  // namespace birch::ui
