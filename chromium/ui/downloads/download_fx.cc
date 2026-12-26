#include "ui/downloads/download_fx.h"

#include <algorithm>
#include <cmath>

#include "include/cef_image.h"
#include "include/cef_task.h"
#include "include/views/cef_button_delegate.h"
#include "include/views/cef_display.h"

#include "core/flight_art.h"
#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

// The native icon: decorative, as the card's corner masks are.
class PictureDelegate : public CefButtonDelegate {
 public:
  void OnButtonPressed(CefRefPtr<CefButton>) override {}
  // CEF puts an opaque default back on theme changes.
  void OnThemeChanged(CefRefPtr<CefView> view) override {
    view->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  }

 private:
  IMPLEMENT_REFCOUNTING(PictureDelegate);
};

// y of cubic-bezier(x1, y1, x2, y2) at progress |x| (CSS timing function).
double Bezier(double x1, double y1, double x2, double y2, double x) {
  if (x <= 0) return 0;
  if (x >= 1) return 1;
  auto at = [](double a, double b, double t) {
    const double u = 1 - t;
    return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
  };
  double lo = 0, hi = 1, t = x;
  for (int i = 0; i < 24; ++i) {
    t = (lo + hi) / 2;
    if (at(x1, x2, t) < x) lo = t; else hi = t;
  }
  return at(y1, y2, t);
}

}  // namespace

DownloadFx::DownloadFx(DownloadFxHost* host, bool is_private)
    : host_(host), is_private_(is_private) {
  flight_.owner = capsule_.owner = this;
}

DownloadFx::~DownloadFx() { *alive_ = false; }

void DownloadFx::Attach(CefRefPtr<CefWindow> window) { window_ = window; }

void DownloadFx::Ensure(Piece* piece, const char* role) {
  if (piece->page || closing_ || !window_) return;
  piece->role = role;
  piece->page = engine::UiPage::Create("downloadfx", piece, 0, is_private_, /*transparent=*/true);
  piece->overlay = window_->AddOverlayView(piece->page->view(), CEF_DOCKING_MODE_CUSTOM, true);
  piece->overlay->SetVisible(false);
}

void DownloadFx::EnsureFlight() {
  if (engine::UiPage::CanBeTransparent()) {
    Ensure(&flight_, "flight");
    return;
  }
  if (flight_picture_ || closing_ || !window_) return;
  flight_picture_ = CefLabelButton::CreateLabelButton(new PictureDelegate(), "");
  flight_picture_->SetEnabled(false);
  flight_picture_->SetFocusable(false);
  flight_picture_->SetInkDropEnabled(false);
  flight_picture_->SetInsets(CefInsets(0, 0, 0, 0));
  flight_picture_->SetBackgroundColor(CefColorSetARGB(0, 0, 0, 0));
  flight_.overlay = window_->AddOverlayView(flight_picture_, CEF_DOCKING_MODE_CUSTOM, false);
  flight_.overlay->SetVisible(false);
}

// One frame of the native icon, in the colours the page would have used
// (shared/base.css --text and --accent, shared/theme.js for light or dark).
void DownloadFx::PaintFlight(double t) {
  if (!flight_picture_ || !flight_picture_->IsValid() || !window_) return;
  std::vector<std::string> colors;
  std::string background;
  host_->FxLook(&colors, &background);
  const bool dark = core::ThemeIsDark(is_private_, colors, background);
  const core::RGB ink = dark ? core::RGB{1, 1, 1} : core::RGB{0, 0, 0};
  core::RGB glow = dark ? core::RGB{10 / 255.0, 132 / 255.0, 1} : core::RGB{0, 122 / 255.0, 1};
  if (!colors.empty()) glow = core::ParseHex(colors.front()).value_or(glow);
  CefRefPtr<CefDisplay> display = window_->GetDisplay();
  const float scale = display && display->GetDeviceScaleFactor() > 0 ? display->GetDeviceScaleFactor() : 1.0f;
  const int side = static_cast<int>(std::lround(kSpriteSize * scale));
  std::vector<unsigned char> rgba;
  core::PaintFlight(core::FlightPoseAt(t), ink, 0.847, glow, side, scale, &rgba);
  CefRefPtr<CefImage> image = CefImage::CreateImage();
  image->AddBitmap(scale, side, side, CEF_COLOR_TYPE_RGBA_8888, CEF_ALPHA_TYPE_POSTMULTIPLIED,
                   rgba.data(), rgba.size());
  flight_picture_->SetImage(CEF_BUTTON_STATE_DISABLED, image);
}

void DownloadFx::SetVisible(Piece* piece, bool visible) {
  piece->shown = visible;
  if (piece->overlay && piece->overlay->IsValid()) piece->overlay->SetVisible(visible);
}

void DownloadFx::Piece::Send(const std::string& name, const std::string& json) {
  if (!page) return;
  if (!page->ready()) {
    pending.emplace_back(name, json);
    return;
  }
  page->Send(name, json);
}

// The page said ui.ready (first load or after a crash): its role, its colours,
// then whatever was waiting.
void DownloadFx::Piece::Greet() {
  std::vector<std::string> colors;
  std::string background;
  owner->host_->FxLook(&colors, &background);
  page->Send("fx.role", "{\"role\":\"" + role + "\"}");
  page->Send("fx.look", uc::FindShowJson(owner->is_private_, colors, background, ""));
  if (role == "capsule" && !last_state.empty()) {
    page->Send("downloads.state", last_state);
    page->Send("fx.capsule", std::string("{\"show\":") + (shown ? "true" : "false") + "}");
  }
  auto waiting = std::move(pending);
  pending.clear();
  for (const auto& m : waiting) page->Send(m.first, m.second);
}

void DownloadFx::Piece::OnUiMessage(const uc::Message& m) {
  if (owner->closing_) return;
  if (m.kind == uc::Kind::kUiReady) {
    Greet();
  } else if (m.kind == uc::Kind::kLibraryShow && role == "capsule") {
    owner->host_->FxOpenLibrary();
  }
}

void DownloadFx::Piece::OnUiClosed() { owner->host_->FxPieceClosed(); }

// ---- the flight -------------------------------------------------------------------------

void DownloadFx::Fly(CefPoint start, CefPoint end, std::function<void()> landed) {
  last_end_ = end;
  last_start_ = start;
  ++flights_started_;
  auto alive = alive_;
  auto land = std::make_shared<std::function<void()>>(std::move(landed));
  auto once = std::make_shared<bool>(false);
  auto finish = [this, alive, land, once] {
    if (*once) return;
    *once = true;
    if (!*alive) return;
    ++flights_landed_;
    (*land)();
  };
  if (motion::ReducedMotion() || closing_ || !window_) {
    finish();
    return;
  }
  EnsureFlight();
  if (!flight_.overlay) {
    finish();
    return;
  }
  flying_ = true;
  const double dx = end.x - start.x, dy = end.y - start.y;
  const double dist = std::hypot(dx, dy);
  // Up and over: the arc rises above the higher end, then swoops into the target.
  const double cx = start.x + dx * 0.3;
  const double cy = std::min(start.y, end.y) - std::min(170.0, dist * 0.32);
  auto place = [this, start, end, cx, cy](double t) {
    if (!flight_.overlay || !flight_.overlay->IsValid()) return;
    const double elapsed = t * kFlightMs;
    double p = (elapsed - kLiftMs) / (kFlightMs - kLiftMs);
    p = Bezier(0.5, 0, 0.2, 1, std::clamp(p, 0.0, 1.0));
    const double u = 1 - p;
    const double x = u * u * start.x + 2 * u * p * cx + p * p * end.x;
    const double y = u * u * start.y + 2 * u * p * cy + p * p * end.y;
    flight_.overlay->SetBounds(CefRect(static_cast<int>(std::lround(x)) - kSpriteSize / 2,
                                       static_cast<int>(std::lround(y)) - kSpriteSize / 2,
                                       kSpriteSize, kSpriteSize));
    PaintFlight(t);  // nothing where the page draws it
  };
  place(0);
  SetVisible(&flight_, true);
  // A test run holding every tween (a screenshot mid-flight) holds the icon too.
  flight_.Send("fx.fly", motion::HeldForTest()
                             ? "{\"at\":" + std::to_string(motion::HeldAtForTest()) + "}"
                             : std::string("{}"));
  tween_.Start(kFlightMs, motion::Curve::kLinear, place, [this, alive] {
    if (!*alive) return;
    flying_ = false;
    flight_.Send("fx.end", "{}");
    SetVisible(&flight_, false);
  });
  // The catch plays as the icon arrives, not after its trail (Mac: -60 ms).
  CefPostDelayedTask(TID_UI, new FnTask([finish] { finish(); }), kFlightMs - 60);
}

std::string DownloadFx::FlightBoundsForTest() const {
  if (!flying_ || !flight_.overlay || !flight_.overlay->IsValid()) return std::string();
  const CefRect r = flight_.overlay->GetBounds();
  return std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.width) + "," +
         std::to_string(r.height);
}

// ---- the capsule --------------------------------------------------------------------------

CefRect DownloadFx::CapsuleBounds(CefRect page, int rows) {
  const int height = kCapsulePad + std::max(1, rows) * kRowHeight;
  // The card sits inset 12 px from the page's bottom left; the overlay adds
  // the card's shadow room (6 left, 6 top, 8 right, 10 bottom, see the css).
  return CefRect(page.x + kCapsuleInset - 6, page.y + page.height - kCapsuleInset - height + 10,
                 kCapsuleWidth + 14, height);
}

void DownloadFx::UpdateCapsule(bool want, CefRect page, int rows, const std::string& state_json) {
  if (closing_) return;
  capsule_page_ = page;
  if (!want && !capsule_.page) return;
  if (want) Ensure(&capsule_, "capsule");
  if (!capsule_.page) return;
  capsule_.last_state = state_json;
  if (want) {
    capsule_rows_ = std::max(rows, 1);
    if (capsule_.overlay && capsule_.overlay->IsValid()) {
      capsule_.overlay->SetBounds(CapsuleBounds(page, capsule_rows_));
    }
    capsule_.Send("downloads.state", state_json);
  }
  if (want == capsule_.shown) return;
  capsule_.shown = want;
  if (want) {
    if (capsule_.overlay && capsule_.overlay->IsValid()) capsule_.overlay->SetVisible(true);
  } else {
    // The page plays 0.2 s of leave; the overlay goes after it.
    auto alive = alive_;
    CefPostDelayedTask(TID_UI, new FnTask([this, alive] {
      if (*alive && !capsule_.shown && capsule_.overlay && capsule_.overlay->IsValid()) {
        capsule_.overlay->SetVisible(false);
      }
    }), 240);
  }
  capsule_.Send("fx.capsule", std::string("{\"show\":") + (want ? "true" : "false") + "}");
}

std::string DownloadFx::CapsuleBoundsForTest() const {
  if (!capsule_.shown || !capsule_.overlay || !capsule_.overlay->IsValid()) return std::string();
  const CefRect r = capsule_.overlay->GetBounds();
  return std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.width) + "," +
         std::to_string(r.height);
}

// ---- window closing -------------------------------------------------------------------------

void DownloadFx::BeginWindowClose() {
  if (closing_) return;
  closing_ = true;
  tween_.Cancel();
  for (Piece* p : {&flight_, &capsule_}) {
    if (p->overlay) {
      p->overlay->Destroy();
      p->overlay = nullptr;
    }
    if (p->page) p->page->CloseDetached();
  }
  flight_picture_ = nullptr;
}

bool DownloadFx::closed() const {
  return (!flight_.page || flight_.page->closed()) && (!capsule_.page || capsule_.page->closed());
}

}  // namespace birch::ui
