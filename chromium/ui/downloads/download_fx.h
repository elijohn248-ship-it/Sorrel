// Download feedback drawn over the page, as the Mac's DownloadFlight.swift:
//  * the flight: a started download's file icon lifts off where the person
//    clicked and arcs to the Library button (or, with the sidebar hidden, to
//    the capsule). The app moves a small see-through overlay along the Mac's
//    curve (quadratic arc, cubic-bezier(.5,0,.2,1) over the last 690 ms of
//    860) while its page (ui/web/downloadfx/) animates the icon (scale,
//    tilt, fade). The overlay is 80 px square, so only that spot ever takes
//    input, for under a second. Reduce Motion: no flight, it lands at once.
//    Where UI pages cannot be see-through (stock CEF) the page would fly as
//    a pale square, so the app draws the same icon and keyframes itself
//    (core/flight_art) into an image view, which has real transparency.
//  * the capsule: while the sidebar is hidden, a card at the bottom left of
//    the page lists downloads in progress (the same rows as the sidebar's
//    strip) in the space's colours.
// Both are the same UI page twice (roles "flight" and "capsule"), made the
// first time they are needed, so a window that never downloads pays nothing.
// The pages send only ui.ready and, from a capsule row, library.show.
//
// Owner: cx-download-extras.
#ifndef BIRCH_UI_DOWNLOADS_DOWNLOAD_FX_H_
#define BIRCH_UI_DOWNLOADS_DOWNLOAD_FX_H_

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "include/views/cef_label_button.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_window.h"

#include "core/ui_channel.h"
#include "engine/ui_page.h"
#include "ui/motion.h"

namespace birch::ui {

class DownloadFxHost {
 public:
  virtual ~DownloadFxHost() = default;
  // The colours the pages are drawn in ("#RRGGBB" list, surround colour).
  virtual void FxLook(std::vector<std::string>* colors, std::string* background) = 0;
  // A capsule row was clicked: open the Library's Downloads.
  virtual void FxOpenLibrary() = 0;
  // One of the pages finished closing while the window closes.
  virtual void FxPieceClosed() = 0;
};

class DownloadFx {
 public:
  static constexpr int kFlightMs = 860;   // the whole flight (Mac: duration)
  static constexpr int kLiftMs = 170;     // before the icon moves (Mac: lift)
  static constexpr int kSpriteSize = 80;  // the flight overlay's square
  static constexpr int kCapsuleWidth = 272;
  static constexpr int kCapsuleInset = 12;
  static constexpr int kRowHeight = 44;   // one progress row in the capsule
  static constexpr int kCapsulePad = 24;  // card padding (8) + shadow room (6 top, 10 bottom)

  DownloadFx(DownloadFxHost* host, bool is_private);
  ~DownloadFx();

  void Attach(CefRefPtr<CefWindow> window);

  // Flies the icon from |start| to |end| (window coordinates, DIP) and calls
  // |landed| as it arrives (60 ms before the end, as the Mac). With Reduce
  // Motion, |landed| runs at once and nothing is shown.
  void Fly(CefPoint start, CefPoint end, std::function<void()> landed);
  bool flying() const { return flying_; }
  CefPoint LandingPointForTest() const { return last_end_; }
  CefPoint StartPointForTest() const { return last_start_; }
  // Tests: the capsule's own page (nullptr until the first capsule).
  engine::UiPage* CapsulePageForTest() const { return capsule_.page.get(); }

  // The capsule: |page| is the page card's rectangle in window coordinates.
  // |rows| is how many rows the state holds (0 hides it). |state_json| is the
  // sidebar's downloads.state message.
  void UpdateCapsule(bool want, CefRect page, int rows, const std::string& state_json);
  // The capsule's bounds for |rows| rows over |page|.
  static CefRect CapsuleBounds(CefRect page, int rows);
  bool capsule_visible() const { return capsule_.shown; }
  std::string CapsuleBoundsForTest() const;
  // The flight overlay's bounds right now ("" when it is not in the air).
  std::string FlightBoundsForTest() const;
  // Tests: the native icon flies (stock CEF) rather than the page.
  bool flight_native() const { return flight_picture_ != nullptr; }
  int flights_started() const { return flights_started_; }
  int flights_landed() const { return flights_landed_; }

  void BeginWindowClose();
  bool closed() const;

 private:
  struct Piece : engine::UiPageObserver {
    DownloadFx* owner = nullptr;
    std::string role;
    std::unique_ptr<engine::UiPage> page;
    CefRefPtr<CefOverlayController> overlay;
    std::vector<std::pair<std::string, std::string>> pending;
    bool shown = false;
    std::string last_state;  // capsule: resent after a crash
    void OnUiMessage(const core::ui_channel::Message& m) override;
    void OnUiCrashed() override {}
    void OnUiClosed() override;
    void Send(const std::string& name, const std::string& json);
    void Greet();
  };
  void Ensure(Piece* piece, const char* role);
  void SetVisible(Piece* piece, bool visible);
  void EnsureFlight();
  void PaintFlight(double t);

  DownloadFxHost* host_;
  bool is_private_;
  CefRefPtr<CefWindow> window_;
  Piece flight_, capsule_;
  CefRefPtr<CefLabelButton> flight_picture_;  // stock CEF: in flight_.overlay instead of a page
  motion::Tween tween_;
  bool flying_ = false, closing_ = false;
  int flights_started_ = 0, flights_landed_ = 0;
  CefPoint last_end_{0, 0}, last_start_{0, 0};
  int capsule_rows_ = 0;
  CefRect capsule_page_;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_DOWNLOADS_DOWNLOAD_FX_H_
