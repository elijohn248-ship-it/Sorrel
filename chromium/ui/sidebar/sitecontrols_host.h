// The sidebar's site controls (chromium/ui/web/sidebar/sitecontrols.js and
// cleardata.js): the per-site blocking toggle and the Clear Browsing Data
// card. Sends the page what to show (core/site_controls.h JSON) and remembers
// which tab it last showed the controls for, so the window acts on a message
// only when it names that tab (an id Birch showed, never an address).
//
// Owner: prompt 7 (cx-privacy-extensions).
#ifndef BIRCH_UI_SIDEBAR_SITECONTROLS_HOST_H_
#define BIRCH_UI_SIDEBAR_SITECONTROLS_HOST_H_

#include <string>

#include "engine/ui_page.h"

namespace birch::ui {

class SiteControlsHost {
 public:
  explicit SiteControlsHost(engine::UiPage* page) : page_(page) {}

  // |json| is core::site_controls::StateJson for |tab_id|; sent only when it
  // changed.
  void Show(const std::string& tab_id, const std::string& json);
  // Open the Clear Browsing Data card (the keyboard shortcut).
  void OpenClearCard();
  // The result line of a clear (core::site_controls::ResultJson).
  void SendResult(const std::string& json);
  const std::string& shown_tab() const { return tab_; }
  // The page said ui.ready (first load or after a crash): draw it again.
  void Resend();
  // A clear is running: a second request is refused until it ends.
  bool busy() const { return busy_; }
  void set_busy(bool busy) { busy_ = busy; }

 private:
  engine::UiPage* page_;
  std::string tab_, json_;
  bool busy_ = false;
};

}  // namespace birch::ui

#endif  // BIRCH_UI_SIDEBAR_SITECONTROLS_HOST_H_
