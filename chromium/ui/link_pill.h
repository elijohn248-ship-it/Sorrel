// The address of the link under the pointer, in a small pill at the bottom
// left of the page card. Native views, not a page: it only ever draws one
// line of text, takes no focus and acts on nothing.
#ifndef BIRCH_UI_LINK_PILL_H_
#define BIRCH_UI_LINK_PILL_H_

#include <functional>
#include <memory>
#include <string>

#include "include/views/cef_label_button.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"

namespace birch::ui {

class LinkPill {
 public:
  explicit LinkPill(CefRefPtr<CefWindow> window);
  ~LinkPill();
  // Shows |url| over |card| (window coordinates); "" hides it.
  void Show(const std::string& url, const CefRect& card, bool dark);
  void Hide();
  // The window is closing: its overlay goes first.
  void Close();
  bool visible() const;
  // Tests: what it says and where.
  const std::string& text() const { return text_; }
  CefRect bounds() const;

 private:
  void Build();
  void Paint(bool dark, float scale);
  // The pointer reached the pill: it moves to the other corner, and stays
  // there for this link, so it never covers what the person is aiming at.
  void Hovered();

  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefPanel> panel_, middle_;
  CefRefPtr<CefLabelButton> left_, label_, right_;
  CefRefPtr<CefOverlayController> overlay_;
  std::string url_, text_, avoid_url_;
  CefRect card_;
  bool dark_ = false, painted_ = false;
  float scale_ = 0;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_LINK_PILL_H_
