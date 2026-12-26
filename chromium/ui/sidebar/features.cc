#include "ui/main_window.h"
#include <algorithm>
#include <functional>
#include <cmath>
#include <chrono>
#include "include/cef_task.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_label_button.h"
#include "ui/sidebar/pointer.h"
#include "include/views/cef_display.h"
#include "platform/platform.h"
#include "core/codec.h"
#include "core/json.h"
#include "core/lifecycle.h"
#include "core/site.h"

namespace birch::ui {
namespace {
// Hidden: the sidebar view is exactly the card inset wide and the spacer
// reserves the same strip, so the view never covers the page card or its
// rounded corners and the border is even on every side. The native cursor
// poll (X11, Windows) reveals from the screen edge; without it (Wayland) the
// HTML hover strip inside this thin view does.
constexpr int HoverInset() { return kCardBorder; }
// Floating (revealed from hidden, or sliding), the sidebar sits inset from
// the window's edges by the card's inset, as the Mac's (spec/visual,
// window.sidebar-peeking: 8 pt from the left, top and bottom).
constexpr int FloatInset() { return kCardBorder; }
// The shadow's band beside the floating sidebar: where a 24 pt blur fades out.
constexpr int kShadowBand = 28;
// The shadow view acts on nothing; CEF's image views need a delegate, and it
// puts an opaque default background back on theme changes.
class InertDelegate : public CefButtonDelegate {
 public:
  void OnButtonPressed(CefRefPtr<CefButton>) override {}
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }
 private:
  IMPLEMENT_REFCOUNTING(InertDelegate);
};
}  // namespace
CefSize MainWindow::GetPreferredSize(CefRefPtr<CefView> view) {
  if(sidebar_spacer_ && view->IsSame(sidebar_spacer_))
    return CefSize(ReservedSidebarWidth(),1);
  return CefWindowDelegate::GetPreferredSize(view);
}
#if defined(__linux__)
namespace {
class CornerTask : public CefTask {
 public:
  explicit CornerTask(CefRefPtr<MainWindow> window) : window_(window) {}
  void Execute() override { window_->ApplyCorners(true); }
 private:
  CefRefPtr<MainWindow> window_;
  IMPLEMENT_REFCOUNTING(CornerTask);
};
}  // namespace
// The frameless window's outer corners (Mac: 16 pt, around the 8 px
// card and the 4 px border). X11 only; see platform::SetWindowCornerRadius.
// The window may be closing or gone when the delayed pass runs, so it reads
// the handle afresh and does nothing then.
void MainWindow::ApplyCorners(bool delayed_pass) {
  if (delayed_pass) corner_pending_ = false;
  if (!window_ || destroyed_ || closing_window_ || window_->IsClosed()) return;
  const unsigned long handle = static_cast<unsigned long>(window_->GetWindowHandle());
  int radius = 0;
  if (!window_->IsMaximized() && !window_->IsFullscreen()) {
    CefRefPtr<CefDisplay> display = window_->GetDisplay();
    const double scale = display ? display->GetDeviceScaleFactor() : 1.0;
    radius = static_cast<int>(std::lround(16 * scale));
  }
  platform::SetWindowCornerRadius(handle, radius);
}
void MainWindow::OnWindowBoundsChanged(CefRefPtr<CefWindow>, const CefRect&) {
  if (destroyed_ || closing_window_) return;
  ApplyCorners(false);
  // Chromium resets the window's shape as it applies new bounds, so apply it
  // again once that has settled (one pending pass, however many resizes).
  if (!corner_pending_) {
    corner_pending_ = true;
    CefPostDelayedTask(TID_UI, new CornerTask(this), 120);
  }
}
#endif
void MainWindow::OnLayoutChanged(CefRefPtr<CefView> view, const CefRect&) {
  if (area_ && view->IsSame(area_)) LayoutPanes();
  if (window_ && view->IsSame(window_)) {
    LayoutSidebar();
    PlaceBar();
    // The gradient spans the window: a new size restyles every piece of it,
    // the card's corners included, even those that kept their place.
    if (backdrop_) backdrop_->Refresh();
    if (rounded_card_) rounded_card_->BackdropChanged();
  }
  if (peek_open() && window_ && (view->IsSame(window_) || (frame_ && view->IsSame(frame_)))) PlacePeek();
  if (find_) find_->Place();
  UpdateDownloadsFx();
  if (import_) import_->Place();
  if (settings_) settings_->Place();
}
// How much of the window's left side the page leaves free: the pinned
// sidebar's width or the hidden one's strip, and what is between the two
// while Ctrl+S glides from one to the other.
int MainWindow::ReservedSidebarWidth() const {
  if (sidebar_docking_) return sidebar_dock_width_;
  return sidebar_mode_ == "pinned" ? SidebarWidth() : HoverInset();
}
CefSize MainWindow::ClientSize() const {
  const CefRect client = window_->GetClientAreaBoundsInScreen();
  if (!client.IsEmpty()) return CefSize(client.width, client.height);
  const CefRect window = window_->GetBounds();  // minimized: no client area
  return CefSize(window.width, window.height);
}
void MainWindow::LayoutSidebar() {
  if (!window_ || !sidebar_spacer_ || !sidebar_overlay_) return;
  if (!fullscreen_tab_.empty()) {
    // A page fills the screen: no sidebar, not even its edge strip.
    sidebar_spacer_->SetVisible(false);
    sidebar_overlay_->SetVisible(false);
    PlaceSidebarResizeHandle(CefRect());
    PlaceFloatShadow(CefRect(), false);
    ApplyDragRegions();
    PlaceHoverSensor();
    return;
  }
  if (!sidebar_overlay_->IsVisible()) sidebar_overlay_->SetVisible(true);
  int width = SidebarWidth();
  int reserved = ReservedSidebarWidth();
  if (sidebar_spacer_->GetSize().width != reserved) sidebar_spacer_->InvalidateLayout();
  sidebar_spacer_->SetVisible(reserved > 0);
#if defined(__linux__)
  constexpr int top = kLinuxTopStrip;  // the same thin border as the other sides
#else
  constexpr int top = 0;
#endif
  int visible = sidebar_mode_ == "hidden" ? HoverInset() : width;
  // Compositor slide: the view is full width (see-through) while it moves.
  // Pinning or hiding moves the page card too, which only native code can:
  // both go natively then, so they never part.
  const bool page_slides = sidebar_compositor_ && !sidebar_docking_;
  if (sidebar_sliding_) visible = page_slides ? width : sidebar_slide_width_;
  visible = std::clamp(visible, 1, width);
  // Floating: the Mac's inset from the window's left, top and bottom edges;
  // its own gradient, line and shadow. At rest hidden or pinned: flush.
  const bool floating = !sidebar_docking_ && (sidebar_sliding_ || sidebar_mode_ == "peeking");
  const int window_height = ClientSize().height;
  const int y = floating ? std::max(top, FloatInset()) : top;
  const int height = std::max(1, window_height - y - (floating ? FloatInset() : 0));
  const CefRect bounds(floating ? FloatInset() : 0, y, visible, height);
  if (sidebar_overlay_->GetBounds() != bounds) { sidebar_overlay_->SetBounds(bounds); ++sidebar_bounds_sets_; }
  // The browser keeps its full width and only moves, so sliding never
  // resizes (relays out) the sidebar page; the holder clips the rest. A
  // panel always has a layout, so the layout itself does the shift: a
  // negative left inset puts the full-width page's right edge at the
  // holder's right edge. A see-through page (compositor slide) never moves:
  // only the overlay's width changes, and the page draws what shows.
  CefRefPtr<CefView> view = sidebar_->view();
  const int page_x = sidebar_compositor_ && !sidebar_docking_ ? 0 : visible - width;
  if (sidebar_holder_ && view && (view->GetBounds().width != width || view->GetBounds().x != page_x)) {
    CefBoxLayoutSettings settings;
    settings.horizontal = true;
    settings.inside_border_insets = {0, page_x, 0, 0};
    sidebar_holder_->SetToBoxLayout(settings)->SetFlexForView(view, 1);
    sidebar_holder_->Layout();
  }
  // Pinned, and hidden to its edge strip, the page paints its part of the
  // window's backdrop; floating (peeking) or sliding, its own box, as the
  // Mac's floating sidebar has its own background.
  const CefRect window_bounds = window_->GetBounds();
  CefPoint card_origin(0, 0);
  // A split view's panes are cards of their own: no whole-card line then.
  const bool card_known = content_ && !(split_ && split_->shown()) &&
                          content_->ConvertPointToWindow(card_origin);
  const int card_height = content_ ? content_->GetSize().height : 0;
  sidebar_->UpdateBackdrop(core::ui_channel::SidebarBackdropJson(
      !floating, window_bounds.width,
      // Pinning or hiding: the pinned look moves as it is, never redrawn.
      window_bounds.height, sidebar_docking_ ? 0 : page_x, top, card_known ? card_origin.y : 0,
      card_known ? card_origin.y + card_height : 0, RoundedCard::radius()));
  PlaceSidebarResizeHandle(bounds);
  PlaceFloatShadow(bounds, sidebar_mode_ == "peeking" && !sidebar_sliding_);
  // Mid-slide only the sidebar moves (one view per step): the move area and
  // the sensors are placed where it lands.
  if (sidebar_sliding_) return;
  ApplyDragRegions();
  PlaceHoverSensor();
}
// The window moves by the sidebar's header and padding (CSS app-region from
// the sidebar page itself, see engine/ui_page.h). Hidden, there is no header
// on screen: reveal the sidebar first to move the window. The 4 px border is
// Chromium's resize zone, which always wins over a move area.
void MainWindow::ApplyDragRegions() {
#if defined(__linux__)
  if (!window_ || !sidebar_overlay_) return;
  std::vector<CefDraggableRegion> out;
  if (!fullscreen_tab_.empty()) {
    window_->SetDraggableRegions(out);
    return;
  }
  if (sidebar_mode_ != "hidden" && !sidebar_sliding_) {
    const CefRect view = sidebar_overlay_->GetBounds();
    const CefRect page = sidebar_->view() ? sidebar_->view()->GetBounds() : CefRect();
    for (const CefDraggableRegion& r : drag_regions_) {
      CefDraggableRegion moved = r;
      moved.bounds.x += view.x + page.x;
      moved.bounds.y += view.y + page.y;
      const int left = std::max(moved.bounds.x, view.x);
      const int right = std::min(moved.bounds.x + moved.bounds.width, view.x + view.width);
      moved.bounds.x = left;
      moved.bounds.width = right - left;
      if (moved.bounds.width > 0) out.push_back(moved);
    }
  }
  if (sidebar_resize_handle_) {
    const CefRect handle = sidebar_resize_handle_->bounds();
    if (!handle.IsEmpty()) out.push_back({handle, false});
  }
  window_->SetDraggableRegions(out);
#endif
}
int MainWindow::SidebarSlideMs() const {
  if (motion::ReducedMotion()) return 0;
  return static_cast<int>(std::clamp(ctx_.settings->sidebarAnimationDuration, 0.0, 1.0) * 1000);
}
// Hide or reveal by sliding the full-width sidebar under its clipping holder:
// what shows is always the sidebar's own right edge, never an opaque block
// over the page, and the page is never resized. A hide keeps the mode
// "peeking" until it has landed.
void MainWindow::StartSidebarSlide(bool hide) {
  if (!sidebar_overlay_ || !window_) return;
  const int width = SidebarWidth();
  const int from = sidebar_sliding_ ? sidebar_slide_width_ : sidebar_overlay_->GetBounds().width;
  const int to = hide ? HoverInset() : width;
  sidebar_hiding_ = hide;
  sidebar_sliding_ = true;
  sidebar_slide_width_ = from;
  ApplyDragRegions();  // none while it moves
  PlaceHoverSensor();  // a hide takes the exit sensors away; a reveal puts them where it lands
  if (sidebar_compositor_) {
    // Patched CEF: the page moves its surface with a CSS transform on its
    // own compositor, in step with the display. Natively the view is made
    // full width (see-through) for the slide, told first so it never shows
    // a frame of its resting look at that width, and narrowed once landed.
    sidebar_tween_.Cancel();
    const int ms = hide ? SidebarSlideMs() : SidebarSlideMs() * 13 / 10;
    std::string json = std::string("{\"hide\":") + (hide ? "true" : "false") +
                       ",\"ms\":" + std::to_string(ms);
    if (motion::HeldForTest()) json += ",\"hold\":" + std::to_string(motion::HeldAtForTest());
    sidebar_->page()->Send("sidebar.slide", json + "}");
    LayoutSidebar();
    LandCompositorSlideLater(++sidebar_slide_generation_, hide, ms);
    return;
  }
  // The Mac's motion: leaving glides (eases in and out, so the last frames
  // are small, not the biggest jumps before a hard stop), arriving settles
  // over 1.3x the duration. One step per display refresh (FollowDisplay);
  // 8 ms steps from the clock only when the page gives no frames.
  const int ms = hide ? SidebarSlideMs() : SidebarSlideMs() * 13 / 10;
  sidebar_tween_.Start(ms, hide ? motion::Curve::kGlide : motion::Curve::kSettle,
    [this, from, to](double t) {
      sidebar_slide_width_ = static_cast<int>(std::lround(from + (to - from) * t));
      LayoutSidebar();
    },
    [this, hide] { LandSidebarSlide(hide); }, 8);
  FollowDisplay();
}
// Ctrl+S: the sidebar and the page card glide together, as the Mac's
// (MainWindow.swift applyMode: both leading edges in one animation). The
// mode is the new one from the start; the sidebar page keeps its pinned look
// until a hide has landed (PushSidebar).
void MainWindow::StartSidebarDock(bool hide) {
  const int width = SidebarWidth();
  // A compositor slide under way is dropped by the caller: its surface is
  // back in place at full width.
  const int from = sidebar_sliding_ && (sidebar_docking_ || !sidebar_compositor_)
                       ? sidebar_slide_width_ : sidebar_overlay_->GetBounds().width;
  const int reserved_from = sidebar_docking_ ? sidebar_dock_width_ : sidebar_spacer_->GetSize().width;
  const int to = hide ? HoverInset() : width;
  sidebar_docking_ = sidebar_sliding_ = true;
  sidebar_dock_hide_ = hide;
  sidebar_hiding_ = false;
  sidebar_slide_width_ = from;
  sidebar_dock_width_ = reserved_from;
  if (backdrop_) backdrop_->SetMoving(true);
  ApplyDragRegions();
  PlaceHoverSensor();
  const int ms = hide ? SidebarSlideMs() : SidebarSlideMs() * 13 / 10;
  sidebar_tween_.Start(ms, hide ? motion::Curve::kGlide : motion::Curve::kSettle,
    [this, from, reserved_from, to](double t) {
      const int slide = static_cast<int>(std::lround(from + (to - from) * t));
      const int reserved = static_cast<int>(std::lround(reserved_from + (to - reserved_from) * t));
      if (t > 0 && slide == sidebar_slide_width_ && reserved == sidebar_dock_width_) return;
      sidebar_slide_width_ = slide;
      sidebar_dock_width_ = reserved;
      LayoutSidebar();
      sidebar_spacer_->InvalidateLayout();
      window_->Layout();
    },
    [this] { LandSidebarDock(); });
  FollowDisplay();
}
void MainWindow::EndSidebarDock() {
  if (!sidebar_docking_) return;
  sidebar_docking_ = sidebar_sliding_ = false;
  if (backdrop_) backdrop_->SetMoving(false);
}
void MainWindow::LandSidebarDock() {
  if (destroyed_ || closing_window_ || !window_) return;
  EndSidebarDock();
  LayoutSidebar();
  sidebar_spacer_->InvalidateLayout();
  window_->Layout();
  LayoutPanes();  // pages out of sight kept their size meanwhile
  UpdateDownloadsFx();
  Refresh();
  WatchSidebar();
  UpdateSensorHide();
  if (sidebar_peek_after_dock_) {
    sidebar_peek_after_dock_ = false;
    core::ui_channel::Message message;
    message.action = "sidebar.mode";
    message.text = "peeking";
    SidebarAction(message);
  }
}
// The sidebar page counts the display's own frames for a native slide (the
// Views API has no such callback): one step per refresh instead of a timer
// that drifts against it. Without an answer the tween's timer steps alone.
void MainWindow::FollowDisplay() {
  sidebar_->page()->Send("motion.frames", "{\"run\":" + std::to_string(++sidebar_frames_run_) + "}");
}
void MainWindow::MotionFrame(int run, double at_ms) {
  if (destroyed_ || closing_window_ || run != sidebar_frames_run_) return;
  sidebar_tween_.Frame(at_ms);
  if (!sidebar_tween_.running()) sidebar_->page()->Send("motion.frames", "{\"run\":0}");
}
void MainWindow::LandSidebarSlide(bool hide) {
  sidebar_sliding_ = false;
  sidebar_hiding_ = false;
  if (hide) {
    core::ui_channel::Message message;
    message.action = "sidebar.mode";
    message.text = "hidden";
    sidebar_slide_done_ = true;
    SidebarAction(message);
    sidebar_slide_done_ = false;
  } else {
    LayoutSidebar();
    UpdateSensorHide();
  }
}

namespace {
int64_t SteadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}
// The sensor is an empty, transparent, unfocusable button: the only native
// view CEF tells about the pointer (its hovered state). It paints nothing.
class HoverSensorDelegate : public CefButtonDelegate {
 public:
  HoverSensorDelegate(MainWindow* window, std::shared_ptr<bool> alive, bool page)
      : window_(window), alive_(std::move(alive)), page_(page) {}
  void OnButtonPressed(CefRefPtr<CefButton>) override {
    if (*alive_) window_->HoverSensorPressed();
  }
  void OnButtonStateChanged(CefRefPtr<CefButton> button) override {
    if (!*alive_) return;
    const bool hovered = button->GetState() == CEF_BUTTON_STATE_HOVERED ||
                         button->GetState() == CEF_BUTTON_STATE_PRESSED;
    if (page_) window_->PageSensorChanged(hovered);
    else window_->HoverSensorChanged(hovered);
  }
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }
 private:
  MainWindow* window_;
  std::shared_ptr<bool> alive_;
  bool page_;
  IMPLEMENT_REFCOUNTING(HoverSensorDelegate);
};
class HideTask : public CefTask {
 public:
  explicit HideTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }
 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(HideTask);
};
}  // namespace

// One landing per compositor slide, a little after the page's animation ends
// (its renderer starts a frame or two after this), so narrowing the view
// never clips a surface still moving. Held slides (tests) wait for release.
void MainWindow::LandCompositorSlideLater(int generation, bool hide, int ms) {
  constexpr int kRendererLagMs = 50;
  CefPostDelayedTask(TID_UI, new HideTask([self = CefRefPtr<MainWindow>(this), generation, hide] {
    if (self->destroyed_ || self->closing_window_ || generation != self->sidebar_slide_generation_ ||
        !self->sidebar_sliding_) return;
    if (motion::HeldForTest()) {
      self->LandCompositorSlideLater(generation, hide, 0);
      return;
    }
    self->sidebar_->page()->Send("sidebar.slide", "{\"end\":true}");
    self->LandSidebarSlide(hide);
  }), ms + kRendererLagMs);
}

// Only where there is no global cursor (native Wayland): X11 and Windows
// keep their pointer poll, which also reaches past the window edge.
void MainWindow::CreateFloatShadow() {
  if (!window_) return;
  // CEF's image-bearing view is a LabelButton; disabled, unfocusable, inert.
  float_shadow_ = CefLabelButton::CreateLabelButton(new InertDelegate(), "");
  float_shadow_->SetEnabled(false);
  float_shadow_->SetFocusable(false);
  float_shadow_->SetInkDropEnabled(false);
  float_shadow_->SetInsets(CefInsets(0, 0, 0, 0));
  float_shadow_->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  float_shadow_overlay_ = window_->AddOverlayView(float_shadow_, CEF_DOCKING_MODE_CUSTOM, false);
  float_shadow_overlay_->SetVisible(false);
}
// The shadow's part beside the sidebar's right edge (the rest is under the
// sidebar or off the window), redrawn only when the sidebar's place changes.
void MainWindow::PlaceFloatShadow(const CefRect& sidebar, bool show) {
  if (!float_shadow_overlay_ || !float_shadow_overlay_->IsValid() || !window_) return;
  const int window_height = ClientSize().height;
  const CefRect band(sidebar.x + sidebar.width, sidebar.y, kShadowBand,
                     std::max(1, std::min(window_height - sidebar.y, sidebar.height + kShadowBand / 2)));
  show = show && sidebar.width > 0 && sidebar.height > 0;
  if (show) {
    CefRefPtr<CefDisplay> display = window_->GetDisplay();
    const float scale = display && display->GetDeviceScaleFactor() > 0 ? display->GetDeviceScaleFactor() : 1.0f;
    if (band != float_shadow_painted_ || scale != float_shadow_scale_) {
      float_shadow_painted_ = band;
      float_shadow_scale_ = scale;
      const int x0 = static_cast<int>(std::lround(band.x * scale));
      const int y0 = static_cast<int>(std::lround(band.y * scale));
      const int w = std::max(1, static_cast<int>(std::lround((band.x + band.width) * scale)) - x0);
      const int h = std::max(1, static_cast<int>(std::lround((band.y + band.height) * scale)) - y0);
      std::vector<unsigned char> rgba;
      core::PaintFloatShadow(sidebar.x, sidebar.y, sidebar.width, sidebar.height, scale, x0, y0, w, h, &rgba);
      CefRefPtr<CefImage> image = CefImage::CreateImage();
      image->AddBitmap(scale, w, h, CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_POSTMULTIPLIED,
                       rgba.data(), rgba.size());
      float_shadow_->SetImage(CEF_BUTTON_STATE_DISABLED, image);
    }
    if (float_shadow_overlay_->GetBounds() != band) float_shadow_overlay_->SetBounds(band);
  }
  if (float_shadow_overlay_->IsVisible() != show) float_shadow_overlay_->SetVisible(show);
}
void MainWindow::CreateHoverSensor() {
  if (!window_ || SidebarCursor().has_value()) return;
  sensor_alive_ = std::make_shared<bool>(true);
  auto make = [this](bool page, CefRefPtr<CefButton>* button, CefRefPtr<CefOverlayController>* overlay) {
    CefRefPtr<CefLabelButton> b =
        CefLabelButton::CreateLabelButton(new HoverSensorDelegate(this, sensor_alive_, page), "");
    b->SetFocusable(false);
    b->SetInkDropEnabled(false);
    b->SetInsets(CefInsets(0, 0, 0, 0));
    b->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
    b->SetAccessibleName("");
    *button = b;
    *overlay = window_->AddOverlayView(b, CEF_DOCKING_MODE_CUSTOM, false);
    (*overlay)->SetVisible(false);
  };
  make(false, &hover_sensor_, &hover_sensor_overlay_);
  make(true, &page_sensor_, &page_sensor_overlay_);
}
// Hidden: from the inside of the resize zone to the hover edge width (the
// HTML strip under the resize zone never gets the pointer). Revealed: the
// exit tolerance beside the sidebar. Pinned or sliding away: nowhere.
void MainWindow::PlaceHoverSensor() {
  if (!hover_sensor_overlay_ || !window_) return;
  const auto& settings = *ctx_.settings;
  const int width = SidebarWidth();
  const int edge = std::clamp(static_cast<int>(settings.sidebarHoverEdgeWidth), 2, 80);
  const int tolerance = std::clamp(static_cast<int>(settings.sidebarExitTolerance), 0, 120);
  const bool maximized = window_->IsMaximized() || window_->IsFullscreen();
  // Maximized and fullscreen windows have no resize zone: the sidebar's own
  // strip gets the pointer there, but the sensor still widens the edge.
  const int start = maximized ? 0 : kLinuxBorder;
#if defined(__linux__)
  constexpr int top = kLinuxTopStrip;
#else
  constexpr int top = 0;
#endif
  const int height = std::max(1, window_->GetBounds().height - top);
  bool show = false, at_edge = false;
  CefRect bounds;
  if (!fullscreen_tab_.empty()) {
    // nowhere: the page has the whole screen
  } else if (sidebar_mode_ == "hidden" && !sidebar_sliding_) {
    bounds = CefRect(start, top, std::max(2, edge - start), height);
    show = at_edge = true;
  } else if (sidebar_mode_ == "peeking" && !sidebar_hiding_ && tolerance > 0) {
    bounds = CefRect(FloatInset() + width, top, tolerance, height);
    show = true;
  }
  bool replaced = false;
  if (at_edge != sensor_at_edge_) {
    // A newly placed strip may land under a resting pointer: that is not a
    // reveal (no open/close loop), only a fresh entry is. Its hovered state
    // from the old place no longer means anything either.
    sensor_at_edge_ = at_edge;
    sensor_placed_ms_ = SteadyMs();
    sensor_hovered_ = false;
    replaced = true;
  }
  if (show && hover_sensor_overlay_->GetBounds() != bounds) hover_sensor_overlay_->SetBounds(bounds);
  if (hover_sensor_overlay_->IsVisible() != show || (show && replaced)) {
    // The button's own visibility too, so Views recomputes its hovered state
    // where it lands instead of keeping a stale one.
    if (replaced) hover_sensor_->SetVisible(false);
    hover_sensor_->SetVisible(show);
    hover_sensor_overlay_->SetVisible(show);
    if (!show) sensor_hovered_ = false;
  }
  if (!page_sensor_overlay_) return;
  const int page_x = FloatInset() + width + tolerance;
  const int page_width = window_->GetBounds().width - page_x;
  const bool page_show = fullscreen_tab_.empty() && sidebar_mode_ == "peeking" && !sidebar_hiding_ && !sidebar_hold_ &&
                         !ask_open_ && !site_panel_open_ && page_width > 0;
  if (page_show) {
    const CefRect page(page_x, top, page_width, height);
    if (page_sensor_overlay_->GetBounds() != page) page_sensor_overlay_->SetBounds(page);
  }
  if (page_sensor_overlay_->IsVisible() != page_show) {
    page_sensor_->SetVisible(page_show);
    page_sensor_overlay_->SetVisible(page_show);
  }
}
// On the page beyond the exit tolerance: out of the sidebar, whatever the
// sidebar page last said.
void MainWindow::PageSensorChanged(bool hovered) {
  if (destroyed_ || closing_window_ || !hovered) return;
  sidebar_pointer_in_ = false;
  UpdateSensorHide();
}
void MainWindow::HoverSensorChanged(bool hovered) {
  if (destroyed_ || closing_window_ || hovered == sensor_hovered_) return;
  // The button just moved from the edge to the exit strip keeps the hover it
  // had at the edge (Views recomputes it from the old pointer position): a
  // stale "hovered" with the pointer still at the edge, under the sidebar.
  // Ignore it; real pointer motion corrects Views, and a real entry later is
  // a fresh change. The native slide hid this, because moving the view made
  // Chromium re-send the pointer position; the compositor slide moves
  // nothing natively, so the stale hover held the sidebar out (or let it
  // hide under the pointer).
  if (hovered && !sensor_at_edge_ && SteadyMs() - sensor_placed_ms_ < 300) return;
  sensor_hovered_ = hovered;
  if (hovered && sidebar_mode_ == "hidden" && sensor_at_edge_) {
    const bool allowed = ctx_.settings->sidebarHoverWhenInactive || (window_ && window_->IsActive());
    if (allowed && SteadyMs() - sensor_placed_ms_ >= 300) {
      // The pointer is at the edge, so under the sidebar that slides out
      // over it; Wayland tells the page only once the pointer moves again.
      sidebar_pointer_in_ = true;
      core::ui_channel::Message message;
      message.action = "sidebar.mode";
      message.text = "peeking";
      SidebarAction(message);
    }
    return;
  }
  // On the exit strip beside the sidebar: the pointer is not over the
  // sidebar, whatever the page last said (it may have gone there from the
  // move area, which the page cannot see).
  if (hovered && !sensor_at_edge_) sidebar_pointer_in_ = false;
  UpdateSensorHide();
}
// A click beside the revealed sidebar is meant for the page: get out of the way.
void MainWindow::HoverSensorPressed() {
  if (sidebar_mode_ != "peeking" || sidebar_hold_ || ask_open_ || site_panel_open_) return;
  core::ui_channel::Message message;
  message.action = "sidebar.mode";
  message.text = "hidden";
  SidebarAction(message);
}
// Wayland's hide: the pointer is in when the sidebar page says so (its
// pointer bit) or it is on the tolerance strip. Out for sidebarHideDelay ->
// slide away. One delayed task at most, none while idle.
void MainWindow::UpdateSensorHide() {
  if (!UsesHoverSensor()) return;
  ++hide_generation_;
  if (sidebar_mode_ != "peeking" || sidebar_hiding_) return;
  if (sidebar_pointer_in_ || sensor_hovered_ || sidebar_hold_ || ask_open_ || site_panel_open_) return;
  const int generation = hide_generation_;
  const int64_t delay = static_cast<int64_t>(std::clamp(ctx_.settings->sidebarHideDelay, 0.0, 3.0) * 1000);
  CefPostDelayedTask(TID_UI, new HideTask([self = CefRefPtr<MainWindow>(this), generation] {
    if (self->destroyed_ || self->closing_window_ || generation != self->hide_generation_) return;
    if (self->sidebar_mode_ != "peeking") return;
    core::ui_channel::Message message;
    message.action = "sidebar.mode";
    message.text = "hidden";
    self->SidebarAction(message);
  }), delay);
}
void MainWindow::SelectSpace(const std::string& id) {
  if (!ctx_.store->FindSpace(id) || destroyed_) return;
  ClosePeek();
  sidebar_->EndAddressEditing();
  ctx_.session.current_space_id = id;
  for (auto& kv : pages_) if (auto view = kv.second.page->view()) view->SetVisible(false);
  if (auto sel = selected_id()) {
    const auto* owner=ctx_.store->SpaceOf(*sel);
    // A tab on screen in another window stays there: this one shows nothing,
    // as on the Mac, rather than bring that window forward.
    if ((ctx_.store->IsFavorite(*sel) || (owner && owner->id==id)) &&
        !ctx_.host->TabShownElsewhere(this, *sel)) SelectTab(*sel);
    else ctx_.session.SetSelected(id,std::nullopt);
  }
  if (!selected_id()) LayoutPanes();
  ctx_.host->StoreChanged(this); Refresh();
}
void MainWindow::SpaceDeleted(const std::string& id, const std::string& replacement,
                              const std::vector<std::string>& tabs) {
  const bool was_current = ctx_.session.current_space_id == id;
  ctx_.session.SetSelected(id, std::nullopt);
  if (was_current) ctx_.session.current_space_id = replacement;
  if (destroyed_ || closing_window_) return;

  for (const auto& tab : tabs) {
    recency_.Forget(tab);
    SleepPage(tab);
  }
  if (was_current) {
    ClosePeek();
    sidebar_->EndAddressEditing();
    if (const auto selected = selected_id()) {
      const auto* owner = ctx_.store->SpaceOf(*selected);
      const bool valid = owner ? owner->id == replacement : ctx_.store->IsFavorite(*selected);
      if (valid && !ctx_.host->TabShownElsewhere(this, *selected)) {
        ShowPage(*selected);
      } else {
        ctx_.session.SetSelected(replacement, std::nullopt);
      }
    }
    LayoutPanes();
  }
  SynchronizeSidebar();
}

void MainWindow::ReloadSpacePages(const std::string& id, const std::vector<std::string>& tabs) {
  if (destroyed_ || closing_window_) return;
  const auto selected = selected_id();
  if (std::find(tabs.begin(), tabs.end(), peek_source_) != tabs.end()) ClosePeek();
  for (const auto& tab : tabs) SleepPage(tab);
  if (ctx_.session.current_space_id == id && selected &&
      std::find(tabs.begin(), tabs.end(), *selected) != tabs.end()) {
    ShowPage(*selected);
  }
  Refresh();
}

void MainWindow::SidebarAction(const core::ui_channel::Message& m) {
  if (destroyed_ || closing_window_) return;
#if defined(__linux__)
  if (m.action == "window.minimize") { window_->Minimize(); return; }
  if (m.action == "window.maximize") {
    if (window_->IsFullscreen()) window_->SetFullscreen(false);
    else if (window_->IsMaximized()) window_->Restore();
    else window_->Maximize();
    return;
  }
  if (m.action == "window.close") { Close(); return; }
#endif
  const auto current = ctx_.store->CurrentSpace(ctx_.session).id;
  if (m.action == "space.select") { SelectSpace(m.id); return; }
  if (m.action == "space.sleep") {
    if (!ctx_.store->FindSpace(m.id)) return;
    const size_t slept = ctx_.host->SleepSpace(this, m.id);
    Toast(slept == 0 ? "No tabs here to put to sleep" :
          std::to_string(slept) + (slept == 1 ? " tab asleep" : " tabs asleep"));
    return;
  }
  if (ctx_.is_private && (m.action.rfind("space.", 0) == 0 ||
      m.action.rfind("folder.", 0) == 0 || m.action == "item.move")) return;

  if (m.action == "space.create") {
    SelectSpace(ctx_.store->AddSpace(m.text.empty() ? "New Space" : m.text));
    if (m.text.empty()) sidebar_->CustomizeSpace();
    return;
  } else if (m.action == "space.delete") {
    ctx_.host->DeleteSpace(this, m.id);
    return;
  } else if (m.action == "space.logins") {
    ctx_.host->SetSpaceLogins(this, m.id, m.value == 1);
    return;
  } else if (m.action == "space.move") {
    ctx_.store->MoveSpace(m.id,m.index);
  } else if (m.action == "space.edit") {
    const auto* space = ctx_.store->FindSpace(m.id);
    core::Json params;
    if (!space || !core::ParseJson(m.extra,&params) || !params.is_object()) return;
    core::Theme theme = space->theme;
    auto number = [&](const char* key, double fallback, double lo, double hi) {
      return params.contains(key) && params[key].is_number() ?
        std::clamp(params[key].get<double>(),lo,hi) : fallback;
    };
    if (params.contains("colors")) {
      if (!params["colors"].is_array() || params["colors"].empty() || params["colors"].size()>3) return;
      std::vector<std::string> colors;
      for (const auto& color: params["colors"]) {
        if (!color.is_string()) return;
        auto c = color.get<std::string>();
        if (c.size()!=7 || c[0]!='#' || c.find_first_not_of("0123456789abcdefABCDEF",1)!=std::string::npos) return;
        colors.push_back(c);
      }
      theme.colors=colors;
    }
    theme.angle=number("angle",theme.angle,0,360);
    theme.intensity=number("intensity",theme.intensity,0,1);
    theme.grain=number("grain",theme.grain.value_or(.35),0,1);
    theme.brightness=number("brightness",theme.brightness.value_or(0),0,1);
    std::string icon=space->icon;
    if (params.contains("icon") && params["icon"].is_string()) icon=params["icon"].get<std::string>();
    if (icon.size()>64 || m.text.size()>256) return;
    if (params.contains("separateLogins") && params["separateLogins"].is_boolean()) {
      ctx_.host->SetSpaceLogins(this, m.id, params["separateLogins"].get<bool>());
    }
    ctx_.store->EditSpace(m.id,m.text,icon,theme);
  } else if (m.action == "folder.create") {
    const auto created = ctx_.store->AddFolder(current, m.text.empty() ? "New Folder" : m.text,
                                               m.target);
    if (m.text.empty() && !created.empty()) {
      SynchronizeSidebar();
      ctx_.host->StoreChanged(this);
      sidebar_->BeginRename(created);
      return;
    }
  } else if (m.action == "folder.createInside") {
    if (ctx_.is_private || (sidebar_ && !sidebar_->IsShownFolder(m.id))) return;
    const std::string created = ctx_.store->AddFolder(current, "New Folder", m.id);
    if (!created.empty()) {
      SynchronizeSidebar();
      ctx_.host->StoreChanged(this);
      Refresh();
      if (sidebar_) sidebar_->BeginRename(created);
    }
    return;
  } else if (m.action == "folder.ungroup") {
    if (ctx_.is_private || (sidebar_ && !sidebar_->IsShownFolder(m.id))) return;
    if (ctx_.store->Ungroup(m.id)) {
      SynchronizeSidebar();
      ctx_.host->StoreChanged(this);
      Refresh();
    }
    return;
  } else if (m.action == "folder.toggle") {
    const auto* item=ctx_.store->FindItem(m.id);
    if (item && item->is_folder) ctx_.store->SetFolderExpanded(m.id,!item->expanded);
  } else if (m.action == "item.rename") {
    if (sidebar_ && !sidebar_->IsShownItem(m.id)) return;
    if (ctx_.store->RenameItem(m.id, m.text)) {
      ctx_.host->StoreChanged(this);
      Refresh();
    }
    return;
  } else if (m.action == "item.move") {
    // Moving an open page between storage identities must close it first.
    // Reject while any normal window owns it; the user can sleep it then move.
    // Preserve live pages for reorder within one storage identity. Cross-store
    // moves require all descendant pages asleep, including other windows.
    const auto* target=ctx_.store->FindSpace(m.extra.empty()?current:m.extra);
    auto target_profile=m.target=="favorites"?std::nullopt:(target?target->profile_id:std::nullopt);
    if (!CanMoveAcrossProfiles(m.id, target_profile)) return;
    core::SidebarDestination dest;
    dest.space_id=m.extra.empty()?current:m.extra;
    if (m.target=="favorites") dest.section=core::SidebarSection::kFavorites;
    else if (m.target=="pinned") dest.section=core::SidebarSection::kPinned;
    else if (m.target=="today") dest.section=core::SidebarSection::kToday;
    else { dest.section=core::SidebarSection::kFolder; dest.folder_id=m.target; }
    ctx_.store->MoveItem(m.id,dest,m.index);
  } else if (m.action.rfind("tab.", 0) == 0 || m.action.rfind("split.", 0) == 0) {
    if (sidebar_ && (!sidebar_->IsShownTab(m.id) ||
        (m.action == "split.removeTab" && !sidebar_->IsShownPane(m.id, m.target)) ||
        (m.action == "split.open" && !m.target.empty() && !sidebar_->IsShownTab(m.target)))) {
      return;
    }
    if (m.action == "split.open") {
      const std::optional<std::string> base =
          m.target.empty() ? selected_id() : std::optional<std::string>(m.target);
      const std::optional<bool> stacked =
          m.value == 1.0 ? std::optional<bool>(true) : std::nullopt;
      if (base && m.id != *base) MakeSplitOf(*base, m.id, false, stacked);
      else Toast("Those tabs can\xE2\x80\x99t be split");
      return;
    } else if (m.action == "split.separate") {
      SeparateSplit(m.id);
      return;
    } else if (m.action == "split.stacked") {
      const core::Item* split = ctx_.store->FindItem(m.id);
      if (!split || !split->IsSplit()) return;
      ctx_.store->SetSplitStacked(split->id, !split->split->stacked);
      AfterSplitChange(selected_id());
      return;
    } else if (m.action == "split.swap" || m.action == "split.rotate") {
      const core::Item* split = ctx_.store->FindItem(m.id);
      if (!split || !split->IsSplit()) return;
      ctx_.store->RotatePanes(split->id);
      AfterSplitChange(selected_id());
      return;
    } else if (m.action == "split.removeTab") {
      const core::Item* split = ctx_.store->SplitOf(m.target);
      if (!split || split->id != m.id) return;
      core::WindowSession scratch = ctx_.session;
      const double now = std::chrono::duration<double>(
          std::chrono::system_clock::now().time_since_epoch()).count();
      if (!ctx_.store->RemoveFromSplit(scratch, m.target, now)) return;
      AfterSplitChange(scratch.SelectedIn(ctx_.store->CurrentSpace(scratch).id));
      return;
    } else if (m.action == "split.pin" || m.action == "tab.pin") {
      TogglePinItem(m.id);
      return;
    } else if (m.action == "split.moveToSpace" || m.action == "tab.moveToSpace") {
      MoveItemToSpace(m.id, m.target);
      return;
    } else if (m.action == "tab.favorite") {
      ToggleFavoriteItem(m.id);
      return;
    } else if (m.action == "tab.duplicate") {
      DuplicateTab(m.id);
      return;
    } else if (m.action == "tab.copyURL") {
      CopyTabUrl(m.id);
      return;
    } else if (m.action == "tab.sleep") {
      SleepItem(m.id);
      return;
    } else if (m.action == "tab.sleepOthers") {
      SleepOtherTabs(m.id);
      return;
    } else if (m.action == "tab.closeUnpin") {
      CloseAndUnpinItem(m.id);
      return;
    } else if (m.action == "tab.backToPinned") {
      if (ctx_.store->ResetToPinnedUrl(m.id)) {
        const core::Item* it = ctx_.store->FindItem(m.id);
        if (it && it->url) {
          MainWindow* other = OnlyElsewhere({m.id});
          if (engine::Page* p = (other ? other : this)->PageFor(m.id)) {
            p->Load(core::bundled_page::Current(*it->url));
          }
        }
        ctx_.host->StoreChanged(this);
        Refresh();
      }
      return;
    } else if (m.action == "tab.pinHere") {
      if (std::optional<std::string> url = UrlOf(m.id); url && !url->empty()) {
        if (ctx_.store->SetPinnedUrl(m.id, *url)) {
          ctx_.host->StoreChanged(this);
          Refresh();
        }
      }
      return;
    }
    return;
  } else if (m.action == "import.open") {
    RunCommand("import.browser");
    return;
  } else if (m.action == "settings.open") {
    RunCommand("settings.open");
    return;
  } else if (m.action == "archive.show") {
    ShowArchive("");
    return;
  } else if (m.action == "archive.restore" || m.action == "archive.remove") {
    ChangeArchivedTab(m);
    return;
  } else if (m.action == "archive.now") {
    MaintainTabs(true,false);
  } else if (m.action == "tabs.sleepNow") {
    MaintainTabs(false,true);
  } else if (m.action == "tabs.clearToday") {
    ClearToday();
  } else if (m.action == "motion.reduced") {
    motion::SetReducedMotion(m.value != 0);
    return;
  } else if (m.action == "sidebar.hold") {
    // Bit 1: a dialog or drag holds the sidebar out. Bit 2: the pointer is
    // over the sidebar page (Wayland's only report of it; X11 and Windows
    // use the global cursor instead).
    const int bits = static_cast<int>(m.value);
    sidebar_hold_ = (bits & 1) != 0;
    const bool pointer_in = (bits & 2) != 0;
    if (UsesHoverSensor() && pointer_in && !sidebar_pointer_in_ && sidebar_hiding_) {
      // Back over the sidebar while it slides away: bring it back.
      sidebar_pointer_in_ = true;
      core::ui_channel::Message reveal;
      reveal.action = "sidebar.mode";
      reveal.text = "peeking";
      SidebarAction(reveal);
    }
    sidebar_pointer_in_ = pointer_in;
    sidebar_outside_since_=0;
    PlaceHoverSensor();
    UpdateSensorHide();
    return;
  } else if (m.action == "sidebar.settings") {
    if(ctx_.is_private) return;
    core::Json values;
    if(!core::ParseJson(m.extra,&values) || !values.is_object() || values.size()!=4) return;
    for(const char* key:{"sidebarHoverEdgeWidth","sidebarOvershootReach","sidebarHideDelay","sidebarAnimationDuration"})
      if(!values.contains(key) || !values[key].is_number() || !std::isfinite(values[key].get<double>())) return;
    double edge=values["sidebarHoverEdgeWidth"], reach=values["sidebarOvershootReach"],
      delay=values["sidebarHideDelay"], speed=values["sidebarAnimationDuration"];
    if(edge<2 || edge>80 || reach<0 || reach>300 || delay<0 || delay>2 || speed<0 || speed>1) return;
    ctx_.host->UpdateSidebarSettings(edge,reach,delay,speed);
  } else if (m.action == "sidebar.mode") {
    if (m.text!="pinned" && m.text!="hidden" && m.text!="peeking") return;
    if (sidebar_docking_) {
      // Still gliding there; a reveal asked for meanwhile (a question, the
      // pointer at the edge) waits for a hide to land.
      if (m.text == sidebar_mode_) return;
      if (m.text == "peeking") { sidebar_peek_after_dock_ = sidebar_dock_hide_; return; }
    }
    sidebar_peek_after_dock_ = false;
    // Between hidden and peeking the view's width animates (see StartSidebarSlide).
    if (m.text!="pinned" && (sidebar_mode_=="hidden" || sidebar_mode_=="peeking") &&
        !sidebar_slide_done_ && SidebarSlideMs() > 0) {
      if (m.text=="hidden") {
        if (sidebar_mode_=="peeking" && !sidebar_hiding_) StartSidebarSlide(true);
      } else if (sidebar_mode_=="hidden" || sidebar_hiding_) {
        sidebar_mode_="peeking";
        StartSidebarSlide(false);
        WatchSidebar(); Refresh();
      }
      return;
    }
    if (sidebar_compositor_ && sidebar_sliding_) sidebar_->page()->Send("sidebar.slide", "{\"end\":true,\"cancel\":true}");
    ++sidebar_slide_generation_;
    const bool was_collapsed=ctx_.store->state().sidebar_collapsed;
    const bool pinned_changed = (sidebar_mode_ == "pinned") != (m.text == "pinned");
    const bool glide = pinned_changed && m.text != "peeking" && SidebarSlideMs() > 0 &&
                       window_ && sidebar_overlay_ && sidebar_spacer_;
    sidebar_tween_.Cancel();
    if (!glide) { EndSidebarDock(); sidebar_sliding_=false; sidebar_hiding_=false; }
    if (pinned_changed) {
      sidebar_resize_start_.reset();
      sidebar_resize_width_.reset();
    }
    sidebar_mode_=m.text;
    if(m.text!="peeking") ctx_.store->SetSidebarCollapsed(m.text=="hidden");
    if (glide) {
      StartSidebarDock(m.text == "hidden");
    } else {
      LayoutSidebar();
      if (pinned_changed) window_->Layout();
    }
    WatchSidebar();Refresh();
    UpdateSensorHide();
    if(was_collapsed!=ctx_.store->state().sidebar_collapsed) ctx_.host->StoreChanged(this);
    return;
  }
  SynchronizeSidebar();ctx_.host->StoreChanged(this); Refresh();
}
}  // namespace birch::ui

namespace birch::ui {
void MainWindow::SynchronizeSidebar() {
  if(destroyed_ || closing_window_) return;
  const auto selections=ctx_.session.selections;
  for(const auto& pair:selections) {
    const auto* owner=ctx_.store->SpaceOf(pair.second);
    if(!ctx_.store->FindSpace(pair.first) ||
       (!ctx_.store->IsFavorite(pair.second) && (!owner || owner->id!=pair.first)))
      ctx_.session.SetSelected(pair.first,std::nullopt);
  }
  if(!selected_id()) for(auto& pair:pages_) if(auto view=pair.second.page->view()) view->SetVisible(false);
  LayoutSidebar();if(window_) window_->Layout();Refresh();
}
}

namespace birch::ui {
namespace {
class HoverTask : public CefTask {
 public:
  explicit HoverTask(std::function<void()> fn):fn_(std::move(fn)) {}
  void Execute() override { fn_(); }
 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(HoverTask);
};
}
void MainWindow::WatchSidebar() {
  if(sidebar_watch_ || !window_ || closing_window_ || destroyed_ || sidebar_mode_=="pinned") return;
  static const bool has_cursor = SidebarCursor().has_value();
  if(!has_cursor) return;  // Wayland: the hover sensor and the page's pointer bit instead
  sidebar_watch_=true;
  CefPostDelayedTask(TID_UI,new HoverTask([self=CefRefPtr<MainWindow>(this)] {
    self->sidebar_watch_=false;
    if(!self->window_ || self->closing_window_ || self->destroyed_ || self->sidebar_mode_=="pinned") return;
    auto cursor=SidebarCursor();
    const auto bounds=self->window_->GetBoundsInScreen();
    const auto& settings=*self->ctx_.settings;
    bool allowed=settings.sidebarHoverWhenInactive || self->window_->IsActive();
    if(cursor && allowed && self->fullscreen_tab_.empty() && !self->window_->IsMinimized()) {
      int x=cursor->x-bounds.x,y=cursor->y-bounds.y;
      double reach=std::clamp(settings.sidebarOvershootReach,0.0,300.0);
      bool beside=y>=-1 && y<=bounds.height+1;
      bool reveal=beside && x>=-reach && x<=settings.sidebarHoverEdgeWidth;
      bool inside=beside && x>=-std::max(1.0,reach) &&
        x<=FloatInset()+self->ctx_.store->state().sidebar_width+settings.sidebarExitTolerance;
      core::ui_channel::Message message;message.action="sidebar.mode";
      if(self->sidebar_mode_=="hidden" && reveal) {
        message.text="peeking";self->SidebarAction(message);
      } else if(self->sidebar_mode_=="peeking") {
        int64_t now=std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count();
        if(inside || self->sidebar_hold_ || self->ask_open_ || self->site_panel_open_) self->sidebar_outside_since_=0;
        else if(self->sidebar_outside_since_==0) self->sidebar_outside_since_=now;
        else if(now-self->sidebar_outside_since_>=settings.sidebarHideDelay*1000) {
          message.text="hidden";self->sidebar_outside_since_=0;self->SidebarAction(message);
        }
      }
    }
    self->WatchSidebar();
  }),40);
}

bool MainWindow::CanMoveAcrossProfiles(
    const std::string& item_id,
    const std::optional<std::string>& target_profile) const {
  const core::Space* source = ctx_.store->SpaceOf(item_id);
  const auto source_profile = source ? source->profile_id : std::nullopt;
  if (source_profile == target_profile) return true;
  std::function<bool(const core::Item&)> live = [&](const core::Item& item) {
    if (ctx_.host->HasLiveTab(item.id)) return true;
    for (const core::Item& child : item.children) {
      if (live(child)) return true;
    }
    return false;
  };
  const core::Item* item = ctx_.store->FindItem(item_id);
  return !(item && live(*item));
}

bool MainWindow::TabCanSleepNow(const std::string& id) const {
  engine::Page* page = PageFor(id);
  if (!page) return false;
  const core::Item* item = ctx_.store->FindItem(id);
  core::SleepPageState st;
  st.has_page = true;
  st.on_screen = VisibleTabs().count(id) > 0;
  st.loading = page->IsLoading();
  st.playing_media = !page->SafeToSleep();
  st.url = page->committed_url();
  return core::ShouldSleep(st, item ? item->last_active : 0, core::NowSeconds(),
                           ctx_.settings->sleepTabsAfterMinutes,
                           core::SleepTrigger::kManual);
}

bool MainWindow::TogglePinItem(const std::string& item_id) {
  if (ctx_.is_private) return false;
  if (!ctx_.store->TogglePin(item_id)) return false;
  ctx_.host->StoreChanged(this);
  Refresh();
  return true;
}

bool MainWindow::ToggleFavoriteItem(const std::string& item_id) {
  if (ctx_.is_private) return false;
  const core::Item* item = ctx_.store->FindItem(item_id);
  if (!item || item->is_folder || item->IsSplit()) return false;
  const std::optional<std::string> target_profile =
      ctx_.store->IsFavorite(item_id)
          ? ctx_.store->CurrentSpace(ctx_.session).profile_id
          : std::nullopt;
  if (!CanMoveAcrossProfiles(item_id, target_profile)) return false;
  const bool was_in_split = ctx_.store->SplitOf(item_id) != nullptr;
  const double now = std::chrono::duration<double>(
      std::chrono::system_clock::now().time_since_epoch()).count();
  if (!ctx_.store->ToggleFavorite(ctx_.session, item_id, now)) return false;
  if (was_in_split) {
    AfterSplitChange(selected_id());
  } else {
    ctx_.host->StoreChanged(this);
    Refresh();
  }
  return true;
}

bool MainWindow::DuplicateTab(const std::string& item_id) {
  const core::Item* item = ctx_.store->FindItem(item_id);
  if (!item || !item->IsTab()) return false;
  std::optional<std::string> url = UrlOf(item_id);
  if (!url || url->empty()) return false;
  const core::Space* sp = ctx_.store->SpaceOf(item_id);
  const std::string space_id =
      sp ? sp->id : ctx_.store->CurrentSpace(ctx_.session).id;
  const std::string new_id =
      ctx_.store->AddTabAfter(space_id, *url, item->title, item_id);
  if (new_id.empty()) return false;
  ctx_.host->StoreChanged(this);
  SelectTab(new_id);
  return true;
}

bool MainWindow::CopyTabUrl(const std::string& item_id) {
  std::optional<std::string> url;
  if (engine::Page* page = PageFor(item_id);
      page && !page->committed_url().empty()) {
    url = page->committed_url();
  } else {
    url = UrlOf(item_id);
  }
  if (!url || url->empty() || !core::AddressBoxFor(*url).can_copy) return false;
  return CopyLinkText(*url);
}

bool MainWindow::CopyLinkText(const std::string& url) {
  if (destroyed_ || closing_window_ || !sidebar_ || !sidebar_->page()->ready()) return false;
  pending_copy_ = true;
  sidebar_->CopyText(url);
  Toast("Link copied");
  return true;
}

bool MainWindow::MoveItemToSpace(const std::string& item_id,
                                 const std::string& space_id) {
  if (ctx_.is_private) return false;
  const core::Item* item = ctx_.store->FindItem(item_id);
  const core::Space* source = ctx_.store->SpaceOf(item_id);
  const core::Space* target = ctx_.store->FindSpace(space_id);
  if (!item || item->is_folder || !source || !target ||
      source->id == target->id) {
    return false;
  }
  if (!CanMoveAcrossProfiles(item_id, target->profile_id)) return false;
  const bool was_pinned = ctx_.store->IsPinned(item_id);
  const std::vector<std::string> panes = ctx_.store->PanesOf(item_id);
  const std::optional<std::string> sel = selected_id();
  const bool was_selected =
      sel && std::find(panes.begin(), panes.end(), *sel) != panes.end();
  std::optional<std::string> next;
  if (was_selected) {
    const auto has_page = [this](const std::string& id) {
      return pages_.count(id) > 0;
    };
    next = ctx_.store->MostRecentLoaded(
        ctx_.session, std::set<std::string>(panes.begin(), panes.end()),
        has_page);
  }
  core::SidebarDestination dest;
  dest.space_id = target->id;
  dest.section = was_pinned ? core::SidebarSection::kPinned
                            : core::SidebarSection::kToday;
  const std::optional<size_t> slot =
      was_pinned ? std::nullopt : std::optional<size_t>(0);
  if (!ctx_.store->MoveItem(item_id, dest, slot)) return false;
  if (was_selected) {
    ctx_.session.SetSelected(source->id, std::nullopt);
    if (next) SelectTab(*next);
    else LayoutPanes();
  }
  ctx_.host->StoreChanged(this);
  Refresh();
  return true;
}

void MainWindow::SleepItem(const std::string& item_id) {
  const core::Item* item = ctx_.store->FindItem(item_id);
  if (!item || item->is_folder) return;
  std::vector<std::string> tabs = {item_id};
  if (item->IsSplit()) {
    tabs.clear();
    for (const core::Item& pane : item->children) tabs.push_back(pane.id);
  }
  ConfirmTabs(tabs, [this, item_id] { SleepItemNow(item_id); });
}

void MainWindow::SleepItemNow(const std::string& item_id) {
  const core::Item* item = ctx_.store->FindItem(item_id);
  if (!item || item->is_folder) return;
  if (MainWindow* other = OnlyElsewhere(ctx_.store->PanesOf(item_id))) {
    other->SleepItemNow(item_id);
    return;
  }
  if (item->IsSplit()) {
    if (!ctx_.store->IsPinned(item_id)) return;
    std::set<std::string> gone;
    std::vector<std::string> panes;
    for (const core::Item& pane : item->children) {
      gone.insert(pane.id);
      panes.push_back(pane.id);
    }
    const std::optional<std::string> sel = selected_id();
    const bool was_selected = sel && gone.count(*sel) > 0;
    for (const std::string& pid : panes) {
      ctx_.store->ResetToPinnedUrl(pid);
      SleepPage(pid);
      if (MainWindow* other = OnlyElsewhere({pid})) other->SleepPage(pid);
    }
    if (was_selected) {
      const auto has_page = [this](const std::string& id) {
        return pages_.count(id) > 0;
      };
      if (auto next = ctx_.store->MostRecentLoaded(ctx_.session, gone, has_page)) {
        SelectTab(*next);
        return;
      }
      ctx_.session.SetSelected(ctx_.store->CurrentSpace(ctx_.session).id,
                               std::nullopt);
      LayoutPanes();
    }
    ctx_.host->StoreChanged(this);
    Refresh();
    return;
  }
  if (ctx_.store->IsFavorite(item_id) || ctx_.store->IsPinned(item_id)) {
    const std::optional<std::string> sel = selected_id();
    const bool was_selected = (sel == std::optional<std::string>(item_id));
    const std::string space_id = ctx_.store->CurrentSpace(ctx_.session).id;
    ctx_.store->CloseTab(item_id);
    SleepPage(item_id);
    if (was_selected) {
      const auto has_page = [this](const std::string& id) {
        return pages_.count(id) > 0;
      };
      if (auto next = ctx_.store->MostRecentLoaded(ctx_.session, {item_id}, has_page)) {
        SelectTab(*next);
        return;
      }
      ctx_.session.SetSelected(space_id, std::nullopt);
      LayoutPanes();
    }
    ctx_.host->StoreChanged(this);
    Refresh();
    return;
  }
  if (VisibleTabs().count(item_id) == 0 && TabCanSleepNow(item_id)) {
    SleepPage(item_id);
    Refresh();
  }
}

void MainWindow::SleepOtherTabs(const std::string& item_id) {
  const core::Space* owner = ctx_.store->SpaceOf(item_id);
  const core::Space& space =
      owner ? *owner : ctx_.store->CurrentSpace(ctx_.session);
  std::vector<std::string> candidates;
  std::function<void(const std::vector<core::Item>&)> collect =
      [&](const std::vector<core::Item>& items) {
        for (const core::Item& it : items) {
          if (it.IsTab()) {
            if (it.id != item_id) candidates.push_back(it.id);
          } else {
            collect(it.children);
          }
        }
      };
  collect(space.pinned);
  collect(space.today);
  const std::set<std::string> protected_ids = ctx_.host->ProtectedTabs(false);
  size_t slept = 0;
  for (const std::string& cid : candidates) {
    if (protected_ids.count(cid) == 0 && TabCanSleepNow(cid)) {
      SleepPageIfSaved(cid);
      ++slept;
    }
  }
  Refresh();
  Toast(slept == 0
            ? "The other tabs are already asleep"
            : (slept == 1 ? "1 tab asleep"
                          : std::to_string(slept) + " tabs asleep"));
}
}
