// A sign-in pop-up: a page a site opened with window.open(url, name,
// "width=...,height=...") from a click, shown in a small separate window
// like a mini window, with the page's real address in a strip above it (the
// same HTML page as Peek's, ui/web/peek/, in "popup" mode: where it is, no
// buttons). Unlike every other window the page keeps its opener, so
// "Sign in with Google" can post its result back (postMessage) and close the
// window itself (window.close()). Closing the window closes the page.
//
// Rules: the page is a normal engine::Page in the opener's storage context
// (private stays private) with the whole navigation policy of a tab; no
// sidebar, never saved or restored; the strip's channel carries nothing a
// pop-up could use (it has no buttons).
//
// Owner: wave-3 agent 8 (cx-peek-split-library).
#ifndef BIRCH_UI_POPUP_POPUP_WINDOW_H_
#define BIRCH_UI_POPUP_POPUP_WINDOW_H_

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"

#include "engine/engine.h"
#include "engine/ui_page.h"
#include "ui/find/find_bar.h"
#include "ui/window_identity.h"

namespace birch::ui {

class PopupWindow;

// Implemented by app/.
class PopupHost {
 public:
  virtual ~PopupHost() = default;
  virtual void PopupDestroyed(PopupWindow* window) = 0;
  // The pop-up finished loading something real (history).
  virtual void PopupLoaded(const std::string& url, const std::string& title) = 0;
};

class PopupWindow : public CefWindowDelegate, public engine::UiPageObserver, public FindHost {
 public:
  PopupWindow(PopupHost* host, std::unique_ptr<engine::Page> page,
              std::vector<std::string> colors, int width, int height, int index);
  ~PopupWindow() override;

  void Open();
  void Close();
  // Whether the page may go (unsaved changes are asked about); nothing is
  // taken apart before the answer. CloseNow doesn't ask.
  void ConfirmClose(std::function<void(bool ok)> done);
  void CloseNow();
  // The page fills the screen (its own fullscreen) or gives it back.
  void PageFullscreen(bool on);
  bool destroyed() const { return destroyed_; }
  // The live page (nullptr while closing).
  engine::Page* page() const { return page_ ? page_->page.get() : nullptr; }
  engine::UiPage* strip() const { return strip_.get(); }

  // Find on page: this window's own bar (Ctrl+F, Ctrl+G, F3).
  FindBar* find_bar() const { return find_.get(); }

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message&) override;
  void OnUiClosed() override { RetryClose(); }

  // FindHost
  engine::Page* FindPage() override { return closing_ ? nullptr : page(); }
  bool FindHasPage(engine::Page* page) override { return page && this->page() == page; }
  void FindLook(std::vector<std::string>* colors, std::string* background) override;
  void FindOpenChanged(bool open) override;
  void FindGiveBack() override { if (page_ && !closing_) page_->page->Focus(); }
  void FindPieceClosed() override { RetryClose(); }

  // CefWindowDelegate (and its CefPanelDelegate base)
  void OnWindowCreated(CefRefPtr<CefWindow> window) override;
  void OnWindowFullscreenTransition(CefRefPtr<CefWindow> window, bool is_completed) override;
  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override;
  bool CanClose(CefRefPtr<CefWindow> window) override;
#if defined(__linux__)
  bool GetLinuxWindowProperties(CefRefPtr<CefWindow>,
                                CefLinuxWindowProperties& properties) override {
    return FillLinuxWindowIdentity(properties);
  }
#endif
  CefRect GetInitialBounds(CefRefPtr<CefWindow> window) override;
  cef_show_state_t GetInitialShowState(CefRefPtr<CefWindow> window) override;
  cef_runtime_style_t GetWindowRuntimeStyle() override;
  bool OnAccelerator(CefRefPtr<CefWindow> window, int command_id) override;
  void OnLayoutChanged(CefRefPtr<CefView> view, const CefRect& bounds) override;
  CefSize GetPreferredSize(CefRefPtr<CefView> view) override;

 private:
  class PageWatcher;
  struct Slot {
    std::unique_ptr<PageWatcher> watcher;
    std::unique_ptr<engine::Page> page;
  };

  void PushState();
  void Lay();
  // A piece finished closing while the window is closing: try again.
  void RetryClose();

  PopupHost* host_;
  std::vector<std::string> colors_;
  int width_, height_, index_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefPanel> root_;
  std::unique_ptr<engine::UiPage> strip_;
  std::unique_ptr<FindBar> find_;
  std::unique_ptr<Slot> page_;
  bool destroyed_ = false;
  bool close_ok_ = false;  // the page agreed to close
  bool fullscreen_ = false, fullscreen_before_ = false, fullscreen_changing_ = false;
  bool closing_ = false;
  IMPLEMENT_REFCOUNTING(PopupWindow);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_POPUP_POPUP_WINDOW_H_
