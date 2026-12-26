// MainWindow's side of the question card (core/asks.h): which tab is asking,
// which question the sidebar shows, and the rule that an answer counts only
// for that question (an id Aureo itself made and showed), never for anything
// a page or the card names.
#include "ui/main_window.h"

#include "platform/platform.h"

namespace birch::ui {

bool MainWindow::PageAsk(const std::string& tab_id,
                         const core::asks::Request& request) {
  if (destroyed_ || closing_window_ || !sidebar_ || !ask_id_.empty() ||
      !sidebar_->asks().Show(request)) {
    return false;
  }
  ask_tab_ = tab_id;
  ask_id_ = request.id;
  ask_open_ = true;
  PlaceHoverSensor();  // the page is the ask's to click while it shows
  if (sidebar_mode_ == "hidden") {
    // The card is in the sidebar: bring it out (it stays while the card is
    // showing, then hides as usual).
    core::ui_channel::Message message;
    message.action = "sidebar.mode";
    message.text = "peeking";
    SidebarAction(message);
  }
  // Return and Esc answer a page's own dialog: the page waits for it anyway.
  // Only the page's keyboard moves (someone typing in the address box or the
  // command bar keeps theirs), and never for the other questions, which a
  // page could time to catch a Return meant for its text.
  engine::Page* page = PageFor(tab_id);
  if (request.kind == core::asks::Kind::kDialog && page && page->HasFocus()) {
    ask_has_keyboard_ = true;
    sidebar_->asks().Focus();
  }
  return true;
}

void MainWindow::PageAskEnded(const std::string& tab_id,
                              const std::string& ask_id) {
  if (ask_id == ask_id_ && tab_id == ask_tab_) {
    ClearAsk();
  }
}

void MainWindow::ClearAsk() {
  if (sidebar_) {
    sidebar_->asks().Clear(ask_id_);
  }
  ask_id_.clear();
  ask_tab_.clear();
  ask_open_ = false;
  PlaceHoverSensor();
  UpdateSensorHide();
  if (!ask_has_keyboard_) return;
  ask_has_keyboard_ = false;
  // Back to the page, unless the person has moved on to something else.
  if (destroyed_ || closing_window_ || !sidebar_ || !sidebar_->page()->HasFocus()) return;
  if (std::optional<std::string> sel = selected_id()) {
    if (engine::Page* page = PageFor(*sel)) {
      NoteFocusRequest(*sel);
      page->Focus();
    }
  }
}

void MainWindow::AskAnswer(const core::ui_channel::Message& m) {
  if (destroyed_ || ask_id_.empty() || m.id != ask_id_) {
    platform::Log("asks: answer for a question the sidebar isn't showing ignored");
    return;
  }
  engine::Page* page = PageFor(ask_tab_);
  const std::string id = ask_id_;
  ClearAsk();
  if (page) {
    page->AnswerAsk(id, m.enabled, m.silence, m.text);
  }
}

}  // namespace birch::ui
