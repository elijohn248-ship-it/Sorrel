// A mini window: a link opened from another app (Aureo started with an
// address, or started again with one) shown in a small separate window, the
// Mac's mini window. The strip above the page (the same HTML page as Peek's,
// ui/web/peek/, in "mini" mode) shows where it is and has "Open in Aureo",
// which moves the live page into the sidebar as a tab of the current space.
//
// Rules: the page is a normal engine::Page in the current space's storage
// context with the whole navigation policy of a tab; no sidebar, never saved
// or restored. Typed addresses go through the shared browser address resolver.
//
// Owner: wave-3 agent 8 (cx-peek-split-library).
#ifndef BIRCH_UI_MINI_MINI_WINDOW_H_
#define BIRCH_UI_MINI_MINI_WINDOW_H_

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

class MiniWindow;

// Implemented by app/.
class MiniHost {
 public:
  virtual ~MiniHost() = default;
  // "Open in Aureo": the host takes the live page into a normal window.
  virtual void MiniOpenInBirch(MiniWindow* window) = 0;
  virtual void MiniDestroyed(MiniWindow* window) = 0;
  virtual std::string MiniDestination(const std::string& text) const = 0;
  // The page finished loading something real (history).
  virtual void MiniLoaded(const std::string& url, const std::string& title) = 0;
};

class MiniWindow : public CefWindowDelegate, public engine::UiPageObserver, public FindHost {
 public:
  MiniWindow(MiniHost* host, std::shared_ptr<engine::Profile> profile,
             const std::string& url, std::vector<std::string> colors, int index);
  ~MiniWindow() override;

  void Open();
  void Close();
  // Whether the page may go (unsaved changes are asked about); nothing is
  // taken apart before the answer. CloseNow doesn't ask.
  void ConfirmClose(std::function<void(bool ok)> done);
  void CloseNow();
  // The page fills the screen (its own fullscreen) or gives it back.
  void PageFullscreen(bool on);
  void Activate();
  bool destroyed() const { return destroyed_; }

  // The live page (nullptr after it was taken or while closing).
  engine::Page* page() const { return page_ ? page_->page.get() : nullptr; }
  engine::UiPage* strip() const { return strip_.get(); }
  // Takes the live page out of the window (Open in Aureo); the caller owns it.
  std::unique_ptr<engine::Page> ReleasePage();
  // The address to save for it as a tab.
  std::string CurrentUrl() const;
  // Expand (Ctrl+O or the strip's button).
  void Expand();
  void ShowExpansionBlocked();

  // Find on page: this window's own bar (Ctrl+F, Ctrl+G, F3).
  FindBar* find_bar() const { return find_.get(); }

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message& message) override;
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

  void PushState(bool opening = false);
  void FocusAddress();
  void Lay();
  // A piece finished closing while the window is closing: try again.
  void RetryClose();

  MiniHost* host_;
  std::vector<std::string> colors_;
  int index_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefPanel> root_;
  std::unique_ptr<engine::UiPage> strip_;
  std::unique_ptr<FindBar> find_;
  std::unique_ptr<Slot> page_;
  std::string url_;
  bool destroyed_ = false;
  bool close_ok_ = false;  // the page agreed to close
  bool fullscreen_ = false, fullscreen_before_ = false, fullscreen_changing_ = false;
  bool closing_ = false;
  bool expansion_blocked_ = false;
  IMPLEMENT_REFCOUNTING(MiniWindow);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_MINI_MINI_WINDOW_H_
