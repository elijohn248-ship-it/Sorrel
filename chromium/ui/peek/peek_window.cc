// MainWindow's side of Peek (prompt 8 part 2): deciding that a clicked link
// becomes a preview (core/peek, spec/peek.md), opening/closing/expanding it,
// and keeping it placed over the page card. The card itself is ui/peek/
// peek_host.*.
//
// Rules this file keeps:
//  * Only a link click the engine reports, in the selected tab, can open a
//    preview; script-opened windows never come here (sign-in pop-ups work).
//  * The preview belongs to the tab it opened over: switching tab or space,
//    closing that tab, opening the command bar or closing the window ends it.
//  * The preview page is created in the source tab's own storage context (the
//    window's private profile in a private window) and gets the same
//    navigation policy as a tab.
//  * No message from the strip carries an address: expand uses the live page.
#include "include/cef_task.h"

#include "core/peek.h"
#include "core/site.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

}  // namespace

void MainWindow::OpenLinkInNewTab(const std::string& url, bool foreground) {
  // From a private window: a tab of that same window, never a normal one.
  const std::string id = NewTab(url, foreground);
  // As the Mac's: the page is on its way before the tab is ever selected.
  if (!foreground && !id.empty()) LoadInBackground(id);
}

void MainWindow::PeekNewTab(const std::string& url, bool foreground) {
  OpenLinkInNewTab(url, foreground);
}

bool MainWindow::WouldPeek(const std::string& tab_id, const std::string& url, bool shift) const {
  if (destroyed_ || closing_window_ || !content_ || !window_) return false;
  // Only the page on screen previews; a background tab navigates normally.
  if (selected_id() != tab_id) return false;
  engine::Page* page = PageFor(tab_id);
  const core::Item* item = ctx_.store->FindItem(tab_id);
  if (!page || !item) return false;
  core::peek::Input in;
  in.link = url;
  in.navigation = core::peek::Navigation::kLinkClick;
  in.modifier = shift ? core::peek::Modifier::kShift : core::peek::Modifier::kNone;
  // A private window's tabs count (spec/peek.md rule 4); its previews stay in
  // its own storage. Mini windows and Peek pages never come here.
  in.page_is_a_tab = true;
  if (!page->display_url().empty() && !engine::IsErrorPageUrl(page->display_url())) {
    in.page_url = page->display_url();
  }
  in.pinned_url = item->pinned_url;
  in.pinned_or_favorite = ctx_.store->IsPinned(tab_id) || ctx_.store->IsFavorite(tab_id);
  in.peek_links_from_all_tabs = ctx_.settings->peekLinksFromAllTabs;
  in.peek_links_from_pinned_tabs = ctx_.settings->peekLinksFromPinnedTabs;
  in.excluded_sites = ctx_.settings->peekExcludedSites;
  in.search_engine_url = ctx_.settings->searchEngineURL;
  return core::peek::Decide(in) == core::peek::Outcome::kPeek;
}

bool MainWindow::PeekLinkClicked(const std::string& tab_id, const std::string& url,
                                 bool shift) {
  if (!WouldPeek(tab_id, url, shift)) return false;
  // Open on the next turn: this runs inside the engine's navigation callback.
  CefRefPtr<MainWindow> self(this);
  CefPostTask(TID_UI, new FnTask([self, url] { self->OpenPeek(url); }));
  return true;
}

engine::PageObserver::NewPage MainWindow::WantsPage(const std::string& tab_id,
                                                    const std::string& url, bool foreground,
                                                    bool gesture, bool shift) const {
  using NewPage = engine::PageObserver::NewPage;
  if (closing() || !area_) return NewPage::kNone;
  if (gesture && foreground && WouldPeek(tab_id, url, shift)) return NewPage::kPreview;
  // The new tab goes into the current space, so the page must have its logins
  // (a favorite's page has the shared ones).
  if (!CanAdoptPage(PageFor(tab_id))) return NewPage::kNone;
  return foreground ? NewPage::kTab : NewPage::kBackgroundTab;
}

engine::PageObserver::NewPage MainWindow::PeekWantsPage(const std::string&, bool foreground) {
  using NewPage = engine::PageObserver::NewPage;
  if (!CanAdoptPage(peek_page())) return NewPage::kNone;
  return foreground ? NewPage::kTab : NewPage::kBackgroundTab;
}

void MainWindow::PageOpened(std::unique_ptr<engine::Page> page, const std::string& url,
                            engine::PageObserver::NewPage as) {
  if (as == engine::PageObserver::NewPage::kPreview) {
    OpenPeek(url, std::move(page));
    return;
  }
  AdoptPage(std::move(page), url.empty() ? "about:blank" : url,
            as == engine::PageObserver::NewPage::kTab);
}

void MainWindow::PlacePeek() {
  if (!peek_ || !content_ || !window_) return;
  CefPoint origin(0, 0);
  const CefSize size = content_->GetSize();
  if (size.width <= 0 || size.height <= 0 || !content_->ConvertPointToWindow(origin)) return;
  peek_->Place(CefRect(origin.x, origin.y, size.width, size.height));
}

void MainWindow::SetPeekEscape(bool on) {
  if (!window_) return;
  if (on) {
    window_->SetAccelerator(kPeekEscapeId, 0x1B, false, false, false, true);
  } else {
    window_->RemoveAccelerator(kPeekEscapeId);
  }
}

void MainWindow::OpenPeek(const std::string& url, std::unique_ptr<engine::Page> page) {
  if (destroyed_ || closing_window_ || !window_ || !content_) return;
  std::optional<std::string> sel = selected_id();
  if (!sel) return;
  CloseCommandBar(false);
  if (!peek_) peek_ = std::make_unique<PeekHost>(this, ctx_.is_private);
  PeekLook look;
  if (!ctx_.is_private) look.colors = ctx_.store->CurrentSpace(ctx_.session).theme.colors;
  look.background = ThemeSurround();
  peek_source_ = *sel;
  peek_->SetSplitAvailable(ctx_.store->CanSplit(*sel));
  PlacePeek();
  platform::Log("peek: open origin=" + core::UrlHost(url).value_or(std::string()));
  peek_->Open(window_, ProfileForTab(*sel), url, look, std::move(page));
  PlacePeek();
  SetPeekEscape(true);
}

void MainWindow::ClosePeek() {
  if (!peek_open()) return;
  platform::Log("peek: closed");
  peek_->Close();
  peek_source_.clear();
  SyncEscape();
  if (!destroyed_ && !closing_window_) {
    if (std::optional<std::string> sel = selected_id()) {
      if (engine::Page* page = PageFor(*sel)) page->Focus();
    }
  }
}

// The person closes the preview (Esc, its x, a click beside it): what they
// typed into it is asked about first.
void MainWindow::DismissPeek() {
  engine::Page* page = peek_open() ? peek_->page() : nullptr;
  if (!page) return;
  page->ConfirmLeave([self = CefRefPtr<MainWindow>(this), page](bool ok) {
    if (ok && self->peek_open() && self->peek_->page() == page) self->ClosePeek();
  });
}

bool MainWindow::HandleEscape() {
  if (!fullscreen_tab_.empty()) {
    LeaveFullscreen();
    return true;
  }
  if (site_panel_open_) {
    CloseSitePanel();
    return true;
  }
  if (peek_open()) {
    DismissPeek();
    return true;
  }
  if (find_open()) {
    find_->Close(true);
    return true;
  }
  return false;
}

void MainWindow::ExpandPeek() {
  if (!peek_open() || destroyed_ || closing_window_) return;
  engine::Page* live = peek_->page();
  if (!CanAdoptPage(live)) {
    Toast("This preview uses a different login profile");
    return;
  }
  std::string url = live->display_url();
  if (url.empty() || engine::IsErrorPageUrl(url)) url = live->committed_url();
  if (url.empty() || engine::IsErrorPageUrl(url)) url = "about:blank";
  std::unique_ptr<engine::Page> page = peek_->ReleasePage();
  peek_source_.clear();
  SyncEscape();
  platform::Log("peek: expanded to a tab origin=" + core::UrlHost(url).value_or(std::string()));
  AdoptPage(std::move(page), url);
}

}  // namespace birch::ui
