#include "ui/main_window.h"

#include <algorithm>
#include <cmath>
#include <functional>

#include "include/cef_image.h"
#include "include/cef_parser.h"
#include "include/cef_task.h"

namespace birch::ui {
namespace {

constexpr int kHandleWidth = 7;
constexpr int kMacMinWidth = 190;
constexpr int kMacMaxWidth = 420;
// Coalesce incoming pointer events into one layout per 60 Hz frame.
constexpr int kFrameMs = 17;

class ResizeFrameTask : public CefTask {
 public:
  explicit ResizeFrameTask(std::function<void()> frame) : frame_(std::move(frame)) {}
  void Execute() override { frame_(); }

 private:
  std::function<void()> frame_;
  IMPLEMENT_REFCOUNTING(ResizeFrameTask);
};

}  // namespace

MainWindow::SidebarResizeHandle::SidebarResizeHandle(MainWindow* window, bool is_private)
    : window_(window), page_(engine::UiPage::Create("split", this, 0, is_private, true)) {}

void MainWindow::SidebarResizeHandle::Attach(CefRefPtr<CefWindow> window) {
  // CEF's native Views API exposes button states but no pointer drag events.
  // Reuse the bundled split separator, with its existing drag messages and
  // pointer capture. The receiving native instance determines what moves.
  overlay_ = window->AddOverlayView(page_->view(), CEF_DOCKING_MODE_CUSTOM, true);
  overlay_->SetVisible(false);
}

void MainWindow::SidebarResizeHandle::Place(const CefRect& bounds) {
  if (!overlay_) return;
  if (!bounds.IsEmpty() && overlay_->GetBounds() != bounds) overlay_->SetBounds(bounds);
  const bool show = !bounds.IsEmpty();
  if (overlay_->IsVisible() != show) overlay_->SetVisible(show);
  if (show && !page_->transparent()) PushStyle();
}

CefRect MainWindow::SidebarResizeHandle::bounds() const {
  return overlay_ && overlay_->IsVisible() ? overlay_->GetBounds() : CefRect();
}

void MainWindow::SidebarResizeHandle::UpdateBackdrop(const std::string& color, bool theme_changed) {
  if (color_ == color && !theme_changed) return;
  color_ = color;
  PushStyle(true);
}

void MainWindow::SidebarResizeHandle::PushStyle(bool force) {
  if (!page_->ready()) return;
  const CefRect strip = bounds();
  const CefSize window_size = window_->window_->GetSize();
  const float scale = window_->backdrop_->scale();
  if (!force && strip == painted_bounds_ && window_size == painted_window_ && scale == painted_scale_) return;
  painted_bounds_ = strip;
  painted_window_ = window_size;
  painted_scale_ = scale;
  std::string json = std::string("{\"sidebar\":true,\"glass\":") +
      (page_->transparent() ? "true" : "false") + ",\"background\":" +
      core::ui_channel::JsonQuote(color_) + ",\"value\":" + std::to_string(window_->SidebarWidth()) +
      ",\"min\":" + std::to_string(kMacMinWidth) + ",\"max\":" + std::to_string(kMacMaxWidth);
  // Stock CEF's overlay is opaque. Fill its narrow surface with the same
  // window-relative backdrop as the surrounding native pieces.
  if (!page_->transparent() && !strip.IsEmpty()) {
    int width, height;
    std::vector<unsigned char> rgba;
    window_->backdrop_->Paint(strip, scale, &width, &height, &rgba);
    auto image = CefImage::CreateImage();
    image->AddBitmap(scale, width, height, CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_OPAQUE,
                     rgba.data(), rgba.size());
    auto png = image->GetAsPNG(scale, false, width, height);
    if (png) {
      std::vector<unsigned char> bytes(png->GetSize());
      png->GetData(bytes.data(), bytes.size(), 0);
      json += ",\"backdrop\":" +
          core::ui_channel::JsonQuote(CefBase64Encode(bytes.data(), bytes.size()).ToString());
    }
  }
  page_->Send("split.show", json + "}");
}

void MainWindow::SidebarResizeHandle::OnUiMessage(const core::ui_channel::Message& message) {
  if (message.kind == core::ui_channel::Kind::kUiReady) {
    PushStyle(true);
  } else if (message.kind == core::ui_channel::Kind::kSplitDrag &&
             (message.text != "start" || !bounds().IsEmpty())) {
    window_->ResizeSidebar(message.text, message.value);
  } else if (message.kind == core::ui_channel::Kind::kAddressCancel) {
    window_->SplitResizeDone();
  }
}

bool MainWindow::SidebarResizeHandle::Focus() {
  if (bounds().IsEmpty() || !page_->ready()) return false;
  page_->Focus();
  page_->Send("split.focus", "{}");
  return true;
}

void MainWindow::SidebarResizeHandle::OnUiCrashed() {
  if (!window_->sidebar_resize_start_ || window_->closing_window_) return;
  window_->sidebar_resize_start_.reset();
  window_->sidebar_resize_width_.reset();
  window_->sidebar_spacer_->InvalidateLayout();
  window_->window_->Layout();
}

void MainWindow::SidebarResizeHandle::BeginClose() {
  if (overlay_) {
    overlay_->Destroy();
    overlay_ = nullptr;
  }
  page_->CloseDetached();
}

void MainWindow::SidebarResizeHandle::OnUiClosed() {
  window_->SidebarClosed();
}

// A state file from elsewhere may hold any width; what shows is what the
// handle can reach (sidebar.js applyMode has the same limits).
static int StoredSidebarWidth(double width) {
  return static_cast<int>(std::clamp(width, double{kMacMinWidth}, double{kMacMaxWidth}));
}

int MainWindow::SidebarWidth() const {
  return sidebar_resize_width_.value_or(
      StoredSidebarWidth(ctx_.store->state().sidebar_width));
}

void MainWindow::CreateSidebarResizeHandle() {
  sidebar_resize_handle_ = std::make_unique<SidebarResizeHandle>(this, ctx_.is_private);
  sidebar_resize_handle_->Attach(window_);
}

void MainWindow::PlaceSidebarResizeHandle(const CefRect& sidebar) {
  if (!sidebar_resize_handle_) return;
  const CefRect client = window_->GetBounds();
  // Keep the handle reachable if a narrow window clips a wide sidebar.
  // Leave the non-client resize zone available at each window edge.
  const int right = std::min(sidebar.x + sidebar.width, client.width - kLinuxBorder);
  const int x = right - kHandleWidth;
  const int y = std::max(sidebar.y, kLinuxBorder);
  const int height = std::max(0, client.height - y - kLinuxBorder);
  const bool show = fullscreen_tab_.empty() && sidebar_mode_ == "pinned" && !sidebar_sliding_ && x >= kLinuxBorder &&
                    !(backdrop_ && backdrop_->fading());
  sidebar_resize_handle_->Place(show ? CefRect(x, y, kHandleWidth, height) : CefRect());
}

void MainWindow::ResizeSidebar(const std::string& phase, double delta) {
  if (closing_window_ || sidebar_mode_ != "pinned") return;
  if (phase == "start") {
    sidebar_resize_start_ = SidebarWidth();
    sidebar_resize_target_ = *sidebar_resize_start_;
    return;
  }
  if (!sidebar_resize_start_) return;
  if (delta != 0) {
    sidebar_resize_target_ = static_cast<int>(std::lround(
        std::clamp(*sidebar_resize_start_ + delta, double{kMacMinWidth}, double{kMacMaxWidth})));
  } else {
    sidebar_resize_target_ = *sidebar_resize_start_;
  }
  if (phase == "end") {
    const bool moved = sidebar_resize_target_ != *sidebar_resize_start_;
    if (!moved) {
      // A click or a cancelled drag should also respect a width that another
      // window sharing this Store saved in the meantime.
      sidebar_resize_target_ = StoredSidebarWidth(ctx_.store->state().sidebar_width);
    }
    ApplySidebarResizeFrame();
    const bool changed = moved && ctx_.store->SetSidebarWidth(sidebar_resize_target_);
    sidebar_resize_start_.reset();
    sidebar_resize_width_.reset();
    if (changed) {
      sidebar_resize_handle_->PushStyle(true);  // the width it reports
      ScheduleSidebarRebuild();
      ctx_.host->StoreChanged(this);
    }
    return;
  }
  if (sidebar_resize_frame_pending_) return;
  sidebar_resize_frame_pending_ = true;
  CefPostDelayedTask(TID_UI, new ResizeFrameTask([self = CefRefPtr<MainWindow>(this)] {
    self->sidebar_resize_frame_pending_ = false;
    self->ApplySidebarResizeFrame();
  }), kFrameMs);
}

void MainWindow::ApplySidebarResizeFrame() {
  if (!sidebar_resize_start_ || closing_window_ || destroyed_ || SidebarWidth() == sidebar_resize_target_) return;
  // Keep the preview local until release so unrelated saves and other
  // windows sharing this Store never see a partly completed drag.
  sidebar_resize_width_ = sidebar_resize_target_;
  sidebar_spacer_->InvalidateLayout();
  window_->Layout();
}

}  // namespace birch::ui
