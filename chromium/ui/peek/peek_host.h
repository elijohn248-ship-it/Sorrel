// Peek (link preview): a second web page in the same storage context, shown
// in a card over the current page with Aureo's strip around it (the HTML page
// chromium/ui/web/peek/). Layout, from the bottom of the stack up: a dimming
// button that closes the preview when clicked (a click outside), then the
// card: the strip (a UI page, 44 px) above the preview's web page. All of it
// lives in two overlays on the window, hidden when no preview is open.
//
// Rules: the preview page gets the whole navigation policy of a tab (it is an
// engine::Page); in a private window it is a page of the window's private
// profile. The strip's messages carry no address, id or path: the window acts
// on the one preview it shows. The web page never gets a channel.
//
// Owner: wave-3 agent 8 (cx-peek-split-library), with ui/web/peek/.
#ifndef BIRCH_UI_PEEK_PEEK_HOST_H_
#define BIRCH_UI_PEEK_PEEK_HOST_H_

#include <memory>
#include <string>
#include <vector>

#include "include/views/cef_label_button.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"

#include "core/ui_channel.h"
#include "engine/engine.h"
#include "engine/ui_page.h"
#include "ui/motion.h"
#include "ui/rounded_card.h"

namespace birch::ui {

constexpr int kPeekRailWidth = 44;

// What the preview asks its window to do.
class PeekActions {
 public:
  virtual ~PeekActions() = default;
  virtual void PeekClose() = 0;   // x button, Esc, a click outside
  virtual void PeekExpand() = 0;  // open it as a tab
  // The split button (shown only when split view exists; none yet).
  virtual void PeekSplit() {}
  // A link in the preview that opens a new tab (Ctrl/middle-click).
  virtual void PeekNewTab(const std::string& url, bool foreground) = 0;
  // The same, as a page Chromium makes (engine::PageObserver::OnPageWantsPage).
  virtual engine::PageObserver::NewPage PeekWantsPage(const std::string& url, bool foreground) = 0;
  virtual void PeekPageOpened(std::unique_ptr<engine::Page> page, const std::string& url,
                              engine::PageObserver::NewPage as) = 0;
  // The preview's page closed itself: the preview ends, without a question.
  virtual void PeekEnded() = 0;
  // A piece of the preview finished closing (the window retries closing).
  virtual void PeekPieceClosed() {}
  // The preview finished loading a real page (history).
  virtual void PeekLoaded(const std::string& url, const std::string& title) = 0;
};

// How the strip is drawn.
struct PeekLook {
  std::vector<std::string> colors;
  std::string background;
};

class PeekHost : public engine::UiPageObserver {
 public:
  PeekHost(PeekActions* actions, bool is_private);
  ~PeekHost() override;

  // Opens a preview of |url| (|page|: already made and loading it), replacing
  // an open one. Creates the card's pieces on first use.
  void Open(CefRefPtr<CefWindow> window, std::shared_ptr<engine::Profile> profile,
            const std::string& url, const PeekLook& look,
            std::unique_ptr<engine::Page> page = nullptr);
  // Where the page the preview sits over is, in window coordinates.
  void Place(const CefRect& area);
  // The preview goes away now (the page finishes closing in the background).
  void Close();
  // The live page leaves the card (expand to a tab); the caller owns it.
  std::unique_ptr<engine::Page> ReleasePage();

  bool is_open() const { return page_ != nullptr; }
  engine::Page* page() const { return page_ ? page_->page.get() : nullptr; }
  engine::UiPage* strip() const { return strip_.get(); }
  // The split hook: when split view exists the window turns this on and the
  // strip shows its button.
  void SetSplitAvailable(bool available);
  // Test runs only: the press of the dimmed area around the card (a click
  // outside), without a mouse.
  void PressOutsideForTest();
  // Test runs: where the card is, "x,y,w,h" in window coordinates ("" = hidden).
  std::string CardBoundsForTest() const;
  // Test runs: the four rounded-corner masks showing (4 while a preview is
  // up), their radius, and the card's current scale (1 once settled).
  int CornerMasksForTest() const { return corners_ ? corners_->VisibleMasksForTest() : 0; }
  // The Mac's Peek panel (spec/visual, `peek.panel`): 10 pt corners.
  static constexpr int CornerRadius() { return 10; }
  double ScaleForTest() const { return scale_; }
  bool AnimatingForTest() const { return tween_.running(); }

  // Window closing protocol (as the command bar's).
  void DestroyOverlays();
  bool TryCloseForWindow();

  // engine::UiPageObserver
  void OnUiMessage(const core::ui_channel::Message& message) override;
  void OnUiClosed() override { actions_->PeekPieceClosed(); }

 private:
  class PageWatcher;
  class DimDelegate;
  class CardDelegate;
  struct Slot {
    std::unique_ptr<PageWatcher> watcher;
    std::unique_ptr<engine::Page> page;
  };

  void Build(CefRefPtr<CefWindow> window);
  void PushState(bool show);
  void SendStrip(const std::string& name, const std::string& json);
  void FlushPending();
  void PageEnds(PageWatcher* watcher);
  void SlotClosed(PageWatcher* watcher);
  void PageChanged(PageWatcher* watcher);
  void SetShown(bool shown, bool immediately);
  // Motion: the card settles in (scale 0.94 -> 1 and the dim fades in;
  // Reduce Motion keeps only the fade) and leaves the other way.
  void AnimateIn();
  void AnimateOut();
  void FadeDimOnly();
  void CloseLeaving();
  void ApplyMotion();
  CefRect DrawnRect() const;
  unsigned SurroundRgb() const;
  cef_color_t DimColor() const;
  cef_color_t CornerColor() const;
  // The strip and the page inside the card (card coordinates).
  void LayChildren();
  CefRect CardRect() const;

  PeekActions* actions_;
  bool is_private_;
  CefRefPtr<CefWindow> window_;
  std::unique_ptr<engine::UiPage> strip_;
  CefRefPtr<CefPanel> card_;
  CefRefPtr<CefOverlayController> card_overlay_;
  CefRefPtr<DimDelegate> dim_delegate_;
  CefRefPtr<CardDelegate> card_delegate_;
  CefRefPtr<CefLabelButton> dim_;
  CefRefPtr<CefOverlayController> dim_overlay_;
  std::unique_ptr<RoundedCard> corners_;  // the card's four rounded corners
  motion::Tween tween_;
  double scale_ = 1;  // the card's scale while it settles in or leaves
  double dim_alpha_ = 1;  // 0..1 of the dim's full strength
  std::unique_ptr<Slot> page_;
  std::unique_ptr<Slot> leaving_;  // closed for the app, on screen until the card is gone
  std::vector<std::unique_ptr<Slot>> closing_;
  std::vector<std::pair<std::string, std::string>> pending_;  // until ui.ready
  PeekLook look_;
  CefRect area_;
  bool split_available_ = false;
  bool shown_ = false;
  int generation_ = 0;
  // Delayed tasks hold this and do nothing once the host is gone.
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace birch::ui

#endif  // BIRCH_UI_PEEK_PEEK_HOST_H_
