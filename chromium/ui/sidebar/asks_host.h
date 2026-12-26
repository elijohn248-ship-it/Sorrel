// The sidebar's question card (chromium/ui/web/sidebar/asks.js): another app,
// a download nobody clicked for, a JavaScript dialog (core/asks.h). One card
// at a time. The engine keeps what an answer acts on; this host sends the
// card's content (the site's real host, a scheme, a file name, a dialog's
// text) to the page as JSON, and remembers which question it showed so the
// window can accept an answer only for that id.
//
// Owner: prompt 7 (cx-privacy-extensions).
#ifndef BIRCH_UI_SIDEBAR_ASKS_HOST_H_
#define BIRCH_UI_SIDEBAR_ASKS_HOST_H_

#include <string>

#include "core/asks.h"
#include "engine/ui_page.h"

namespace birch::ui {

class AsksHost {
 public:
  explicit AsksHost(engine::UiPage* page) : page_(page) {}

  // Shows |request|; false when another question is showing.
  bool Show(const core::asks::Request& request);
  // Gives the card the keyboard: a page's own dialog its OK or its field, any
  // other question only the card itself.
  void Focus();
  // Removes the card if |id| is the question showing.
  void Clear(const std::string& id);
  const std::string& shown_id() const { return id_; }
  // The page said ui.ready (first load or after a crash): draw it again.
  void Resend();

 private:
  engine::UiPage* page_;
  std::string id_, json_;
};

}  // namespace birch::ui

#endif  // BIRCH_UI_SIDEBAR_ASKS_HOST_H_
