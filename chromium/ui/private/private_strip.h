// The strip along the top of a private window, as the Mac's private window
// draws it (MiniWindowController with isPrivate): the address in the middle,
// a "Private" badge at the end, and on Linux the window's caption buttons at
// the start. It is the bundled "peek" page in its "private" mode, in an
// overlay over the window's top inset; the page card sits below it.
//
// Rules: it adds no channel message. The page sends only messages the channel
// already has (address.submit / address.cancel for the address it edits, and
// the Linux sidebar.action window.* buttons), and this host acts on nothing
// else. It shows the real address-box text (core::AddressBoxFor), never page
// content, and is never shown in a normal window.
#ifndef BIRCH_UI_PRIVATE_PRIVATE_STRIP_H_
#define BIRCH_UI_PRIVATE_PRIVATE_STRIP_H_

#include <memory>
#include <string>
#include <vector>

#include "core/ui_channel.h"
#include "engine/ui_page.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_window.h"

namespace birch::ui {

class MainWindow;

// The strip's height: the Mac private window's title area.
inline constexpr int kPrivateStripHeight = 44;

class PrivateStrip : public engine::UiPageObserver {
 public:
  explicit PrivateStrip(MainWindow* window);
  ~PrivateStrip() override;

  void Attach(CefRefPtr<CefWindow> window);
  // |bounds| in window coordinates.
  void Place(const CefRect& bounds);
  void Hide();  // a page fills the screen; Place shows it again
  // What the strip shows: the address box text for the selected tab.
  void Update(core::ui_channel::PeekState state);
  // Ctrl+L: the strip's own address field takes the full address.
  void FocusAddress(const std::string& full_url);
  // The strip's move area in window coordinates (Linux frameless window).
  std::vector<CefDraggableRegion> DragRegions() const;
  bool ready() const;
  // The window is closing: the overlay goes first, then the page closes.
  void BeginWindowClose();
  bool closed() const;

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message& message) override;
  void OnUiDragRegions(const std::vector<CefDraggableRegion>& regions) override;
  // Closed while the window closes: the window tries again.
  void OnUiClosed() override;

 private:
  void Push(bool opening);

  MainWindow* window_;
  std::unique_ptr<engine::UiPage> page_;
  CefRefPtr<CefOverlayController> overlay_;
  core::ui_channel::PeekState state_;
  std::vector<CefDraggableRegion> regions_;
  CefRect bounds_;
  bool shown_ = false;
};

}  // namespace birch::ui

#endif  // BIRCH_UI_PRIVATE_PRIVATE_STRIP_H_
