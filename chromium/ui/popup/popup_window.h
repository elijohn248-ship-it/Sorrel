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

#include <memory>
#include <string>
#include <vector>

#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"

#include "engine/engine.h"
#include "engine/ui_page.h"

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

class PopupWindow : public CefWindowDelegate, public engine::UiPageObserver {
 public:
  PopupWindow(PopupHost* host, std::unique_ptr<engine::Page> page,
              std::vector<std::string> colors, int width, int height, int index);
  ~PopupWindow() override;

  void Open();
  void Close();
  bool destroyed() const { return destroyed_; }
  // The live page (nullptr while closing).
  engine::Page* page() const { return page_ ? page_->page.get() : nullptr; }
  engine::UiPage* strip() const { return strip_.get(); }

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message&) override;
  void OnUiClosed() override { RetryClose(); }

  // CefWindowDelegate (and its CefPanelDelegate base)
  void OnWindowCreated(CefRefPtr<CefWindow> window) override;
  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override;
  bool CanClose(CefRefPtr<CefWindow> window) override;
  CefRect GetInitialBounds(CefRefPtr<CefWindow> window) override;
  cef_show_state_t GetInitialShowState(CefRefPtr<CefWindow> window) override;
  cef_runtime_style_t GetWindowRuntimeStyle() override;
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
  std::unique_ptr<Slot> page_;
  bool destroyed_ = false;
  bool closing_ = false;
  IMPLEMENT_REFCOUNTING(PopupWindow);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_POPUP_POPUP_WINDOW_H_
