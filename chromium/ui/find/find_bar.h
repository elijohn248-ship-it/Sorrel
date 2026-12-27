// Find on page: the floating bar along the bottom of the focused page or
// split pane (the UI page chromium/ui/web/find/ in a window overlay), and the
// search itself, which is Chromium's own (engine::Page::Find / StopFind; count
// and active match come back through CefFindHandler). One FindBar per window:
// main and private windows, mini windows and sign-in pop-ups each own one.
//
// Rules this file keeps:
//  * The query is typed text from the bar's page (core/ui_channel
//    `find.query`: short, no control characters). It is only ever handed to
//    Chromium as a search string: no script is built from it, nothing is
//    saved (it is remembered in memory for Ctrl+G after closing, per window).
//  * The bar searches the one page the window says is focused
//    (FindHost::FindPage). It never keeps a page it cannot prove is alive.
//  * Case-insensitive, wrapping (Chromium does both); the page starts the
//    search shortly after typing.
//
// Owner: wave-3 agent 8 (cx-peek-split-library), with ui/web/find/.
#ifndef BIRCH_UI_FIND_FIND_BAR_H_
#define BIRCH_UI_FIND_FIND_BAR_H_

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_window.h"

#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/ui_page.h"
#include "ui/motion.h"

namespace birch::ui {

// What the bar asks its window.
class FindHost {
 public:
  virtual ~FindHost() = default;
  // The page that has the keyboard (the selected tab / focused pane); nullptr
  // when there is none to search.
  virtual engine::Page* FindPage() = 0;
  // True while |page| is still one of this window's live pages.
  virtual bool FindHasPage(engine::Page* page) = 0;
  // The colours the bar is drawn in ("#RRGGBB" list, surround colour).
  virtual void FindLook(std::vector<std::string>* colors, std::string* background) = 0;
  // The bar opened or closed (the window keeps Esc for it while it is open).
  virtual void FindOpenChanged(bool /*open*/) {}
  // The bar closed from the keyboard: give the keyboard back to the page.
  virtual void FindGiveBack() = 0;
  // The bar's UI page finished closing while its window closes.
  virtual void FindPieceClosed() {}
};

class FindBar : public engine::UiPageObserver {
 public:
  FindBar(FindHost* host, bool is_private);
  ~FindBar() override;

  // Adds the (hidden) overlay to |window|. Call once, in OnWindowCreated.
  void Attach(CefRefPtr<CefWindow> window);

  // Mini windows and pop-ups, which have no shortcut table: accelerators
  // base+0..4 (Ctrl+F, Ctrl+G, Ctrl+Shift+G, F3, Shift+F3) and, only while
  // the bar is open, base+5 (Esc). HandleAccelerator runs one of them.
  static constexpr int kAcceleratorCount = 6;
  static void RegisterAccelerators(CefRefPtr<CefWindow> window, int base);
  static void SetEscape(CefRefPtr<CefWindow> window, int base, bool on);
  bool HandleAccelerator(int command_id, int base);

  // Ctrl+F: opens the bar (slides up) on the last query, or, when it is open,
  // selects the field text. False when there is no page to search.
  bool Show();
  // Ctrl+G / F3 (forward) and Ctrl+Shift+G / Shift+F3: next or previous match;
  // with the bar closed this reopens it on the last query.
  bool Step(bool forward);
  // Esc, Done, a tab switch, a split coming apart, a navigation. |give_back|:
  // the keyboard goes back to the page.
  void Close(bool give_back);
  // The focused pane changed inside the same split: follow it and search again.
  void Retarget();
  // Puts the overlay along the bottom of the focused page (after a layout).
  void Place();
  // The target page reported a committed address: another address (not just
  // the #fragment) closes the bar.
  void PageAddress(engine::Page* page, const std::string& url);

  bool is_open() const { return open_; }
  engine::Page* target() const { return target_; }
  const std::string& query() const { return query_; }

  // The window is closing: remove the overlay and close the bar's page.
  void BeginWindowClose();
  bool closed() const;

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message& message) override;
  void OnUiCrashed() override;
  void OnUiClosed() override { host_->FindPieceClosed(); }

  // Tests (BIRCH_HOME runs): the bar's own page, what it last showed, where
  // it is, and how many results reached it.
  engine::UiPage* page() const { return page_.get(); }
  const std::string& label() const { return label_; }
  int count() const { return count_; }
  int active() const { return active_; }
  int results_seen() const { return results_seen_; }
  bool overlay_visible() const { return overlay_visible_; }
  std::string BoundsForTest() const;

 private:
  void Leave();  // the overlay goes (Close)
  void StartSearch(bool forward, bool next);
  void OnResult(const engine::Page::FindResult& result);
  void StopTarget(bool clear_selection);
  void Send(const std::string& name, const std::string& json);
  void FlushPending();
  void SendShow();
  void SendResult();
  void SetOverlayVisible(bool visible);

  FindHost* host_;
  bool is_private_;
  std::unique_ptr<engine::UiPage> page_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefOverlayController> overlay_;
  std::vector<std::pair<std::string, std::string>> pending_;  // until ui.ready
  bool open_ = false, overlay_visible_ = false, closing_ = false;
  engine::Page* target_ = nullptr;
  std::string base_url_;  // the target's address without #fragment, when opened
  std::string query_, label_;
  int count_ = 0, active_ = 0, latest_id_ = 0, results_seen_ = 0;
  motion::Tween leaving_;  // the overlay folding away
  // Callbacks and delayed tasks hold this and do nothing once the bar is gone.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_FIND_FIND_BAR_H_
