// MainWindow's side of the question card (core/asks.h): which tab is asking,
// which question the sidebar shows, and the rule that an answer counts only
// for that question (an id Aureo itself made and showed), never for anything
// a page or the card names.
#include <utility>

#include "core/codec.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

bool MainWindow::PageAsk(const std::string& tab_id,
                         const core::asks::Request& request) {
  if (destroyed_ || closing_window_ || !sidebar_) return false;
  if (request.dialog == "leave" && !raise_for_ask_.empty() && tab_id == raise_for_ask_) Activate();
  if (request.kind == core::asks::Kind::kDialog && selected_id() != tab_id &&
      (request.dialog == "leave" || request.dialog == "reload")) {
    // A tab in the background is being closed: show what is being asked about.
    SelectTab(tab_id);
  }
  if (!ask_id_.empty() || !sidebar_->asks().Show(request)) return false;
  ask_tab_ = tab_id;
  ShowAskCard(request);
  // The card takes the keyboard from the page that asks, and only from it
  // (someone typing in the address box or the command bar keeps theirs).
  // asks.js decides what is focused, and gives the keyboard back. A sign-in
  // is for typing into, as the Mac's sheet is: it always takes it.
  engine::Page* page = PageFor(tab_id);
  if (request.kind == core::asks::Kind::kSignIn) {
    sidebar_->page()->Focus();
  } else if (page && page->HasFocus()) {
    sidebar_->asks().Focus();
  }
  return true;
}

// The window's own question, on the same card. It replaces a page's.
bool MainWindow::AskInWindow(core::asks::Request request, std::function<void(bool)> done) {
  if (destroyed_ || closing_window_ || !sidebar_) return false;
  if (engine::Page* asking = PageFor(ask_tab_)) asking->ExpireAsks();
  if (!ask_id_.empty()) ClearAsk();
  request.id = core::NewUuid();
  if (!sidebar_->asks().Show(request)) return false;
  window_ask_ = std::move(done);
  ShowAskCard(request);
  return true;
}

void MainWindow::ShowAskCard(const core::asks::Request& request) {
  LeaveFullscreen();  // the card is in the sidebar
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
  // A question of the window's own that goes unanswered is a no.
  if (std::function<void(bool)> done = std::exchange(window_ask_, nullptr)) done(false);
}

void MainWindow::AskAnswer(const core::ui_channel::Message& m) {
  if (destroyed_ || ask_id_.empty() || m.id != ask_id_) {
    platform::Log("asks: answer for a question the sidebar isn't showing ignored");
    return;
  }
  engine::Page* page = PageFor(ask_tab_);
  const std::string id = ask_id_;
  const bool sign_in = m.kind == core::ui_channel::Kind::kAskSignIn;
  const std::function<void(bool)> own = std::exchange(window_ask_, nullptr);
  ClearAsk();
  if (own) {
    own(m.enabled);
  } else if (page) {
    page->AnswerAsk(id, sign_in || m.enabled, m.silence, m.text, sign_in ? m.extra : std::string());
  }
}

}  // namespace birch::ui
