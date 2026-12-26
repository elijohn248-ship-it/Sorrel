// MainWindow's side of split view (spec/split-view.md): placing the panes and
// dividers, keeping focus with the clicked pane, making and leaving splits
// (command bar pick, sidebar menu, Peek's split button, the commands) and
// closing panes. The rules live in core::Store (MakeSplit, ClosePane, ...);
// this file turns their answers into pages and selections. The store works on
// a scratch copy of the window's session, then SelectTab applies the result,
// so every selection goes through the one place that shows pages.
//
// Rules this file keeps:
//  * Every pane of the selected split is on screen and has a page; the
//    selected tab is the focused pane (address box, Ctrl+L, Ctrl+W act on it).
//  * A refused split says why in a toast; nothing changes.
//  * Dividers only resize: their message carries a distance, nothing else.
#include <algorithm>
#include <chrono>
#include <vector>

#include "include/cef_task.h"

#include "core/json.h"
#include "core/typed_url.h"
#include "platform/platform.h"
#include "ui/main_window.h"

namespace birch::ui {

namespace {

// The sidebar page's light/dark rule: private, or the mean luminance of the
// theme's stops below 0.55 (none: judge the surround colour).
bool ThemeIsDark(bool is_private, std::vector<std::string> stops, const std::string& surround) {
  if (is_private) return true;
  if (stops.empty()) stops.push_back(surround);
  double sum = 0;
  int n = 0;
  for (const std::string& hex : stops) {
    if (hex.size() != 7 || hex[0] != '#') continue;
    unsigned v = 0;
    bool ok = true;
    for (size_t i = 1; i < 7; ++i) {
      const char c = hex[i];
      const int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                  : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
      if (d < 0) ok = false;
      v = v * 16 + static_cast<unsigned>(d < 0 ? 0 : d);
    }
    if (!ok) continue;
    sum += (0.2126 * ((v >> 16) & 0xFF) + 0.7152 * ((v >> 8) & 0xFF) + 0.0722 * (v & 0xFF)) / 255.0;
    ++n;
  }
  return n > 0 && sum / n < 0.55;
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

class PrepareTask : public CefTask {
 public:
  explicit PrepareTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(PrepareTask);
};

double NowDouble() {
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

cef_color_t ColorFromHex(const std::string& hex) {
  unsigned v = 0;
  for (size_t i = 1; i < hex.size() && i < 7; ++i) {
    char c = hex[i];
    v = v * 16 + static_cast<unsigned>((c >= '0' && c <= '9')   ? c - '0'
                                       : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                                       : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                                                                : 0);
  }
  return CefColorSetARGB(255, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

}  // namespace

std::string MainWindow::selected_split() const {
  std::optional<std::string> sel = selected_id();
  if (!sel) return std::string();
  const core::Item* split = ctx_.store->SplitOf(*sel);
  return split ? split->id : std::string();
}

void MainWindow::Toast(const std::string& text) {
  last_toast_ = text;
  platform::Log("split: toast shown");
  if (sidebar_ && !destroyed_) {
    sidebar_->page()->Send("toast", core::Json{{"text", text}}.dump());
  }
}

// ---- placing the panes ---------------------------------------------------------------------

void MainWindow::LayoutPanes() {
  if (!area_ || !split_ || destroyed_ || closing_window_) return;
  FindCheckContext();  // a split coming apart (or forming) closes the find bar
  const std::optional<std::string> sel = selected_id();
  std::vector<std::string> panes;
  if (sel && pages_.count(*sel)) panes = ctx_.store->PanesOf(*sel);
  const core::Item* split = sel ? ctx_.store->SplitOf(*sel) : nullptr;
  std::vector<CefRefPtr<CefView>> views;
  bool all = split != nullptr && panes.size() >= 2;
  for (const std::string& pane : panes) {
    auto it = pages_.find(pane);
    if (it == pages_.end() || !it->second.page->view()) {
      all = false;
      break;
    }
    views.push_back(it->second.page->view());
  }
  const bool filling = !fullscreen_tab_.empty() && sel && *sel == fullscreen_tab_;
  if (filling) {  // one page fills the screen, a pane of a split too
    panes = {*sel};
    all = false;
  }
  const std::set<std::string> shown(panes.begin(), panes.end());
  const CefSize area_size = area_->GetSize();
  for (auto& kv : pages_) {
    if (!shown.count(kv.first)) {
      if (CefRefPtr<CefView> view = kv.second.page->view()) {
        view->SetVisible(false);
        // A background page keeps the page area's size too: one that loads
        // (or is adopted from a pop-up) while hidden would otherwise lay its
        // site out at a stale width and show it squashed to the left.
        if (area_size.width > 0 && area_size.height > 0 &&
            view->GetBounds().width != area_size.width) {
          view->SetBounds(CefRect(0, 0, area_size.width, area_size.height));
        }
      }
    }
  }
  const std::string surround = surround_.empty() ? ThemeSurround() : surround_;
  if (all) {
    if (!split_->Ready(panes.size())) {
      // The cards and dividers are made on the next turn: not inside a layout
      // callback, and never before the window is shown.
      if (!prepare_pending_) {
        prepare_pending_ = true;
        const size_t count = panes.size();
        CefPostTask(TID_UI, new PrepareTask([self = CefRefPtr<MainWindow>(this), count] {
          self->prepare_pending_ = false;
          if (self->destroyed_ || self->closing_window_ || !self->split_) return;
          self->split_->Prepare(count);
          self->LayoutPanes();
        }));
      }
      return;
    }
    size_t focused = panes.size();
    for (size_t i = 0; i < panes.size(); ++i) {
      if (sel && panes[i] == *sel) focused = i;
    }
    split_->Show(views, split->split->stacked, split->split->Normalized(panes.size()),
                 ColorFromHex(surround), surround, focused, ThemeIsDark(ctx_.is_private, ctx_.store->CurrentSpace(ctx_.session).theme.colors, surround));
    return;
  }
  split_->Hide();
  if (rounded_card_) rounded_card_->SetEnabled(!filling);
  if (sel) {
    auto it = pages_.find(*sel);
    if (it != pages_.end()) {
      if (CefRefPtr<CefView> view = it->second.page->view()) {
        const CefSize size = area_->GetSize();
        view->SetBounds(CefRect(0, 0, size.width, size.height));
        view->SetVisible(true);
      }
    }
  }
}

double MainWindow::SplitMinFraction() const {
  const double usable = split_ ? std::max(1, split_->UsableLength()) : 1;
  return std::min(0.3, std::max(0.05, kSplitMinPane / usable));
}

void MainWindow::SplitDragged(size_t divider, const std::string& phase, double delta) {
  const std::string split_id = selected_split();
  if (split_id.empty()) return;
  const core::Item* split = ctx_.store->FindItem(split_id);
  const size_t n = split ? split->children.size() : 0;
  if (n < 2 || divider + 1 >= n) return;
  if (phase == "start") {
    drag_base_ = split->split->Normalized(n);
    return;
  }
  if (drag_base_.size() != n) return;  // a drag from before the split changed
  const double shift = delta / std::max(1, split_->UsableLength());
  const double sum = drag_base_[divider] + drag_base_[divider + 1];
  const double least = SplitMinFraction();
  if (sum < 2 * least) return;
  std::vector<double> fractions = drag_base_;
  fractions[divider] = std::clamp(drag_base_[divider] + shift, least, sum - least);
  fractions[divider + 1] = sum - fractions[divider];
  ctx_.store->SetSplitFractions(split_id, fractions);
  LayoutPanes();
  if (phase == "end") {
    drag_base_.clear();
    ctx_.host->StoreChanged(this);
  }
}

bool MainWindow::FocusSplitDivider() {
  const std::optional<std::string> sel = selected_id();
  if (!sel || selected_split().empty() || !split_ || !split_->shown()) return false;
  const std::vector<std::string> panes = ctx_.store->PanesOf(*sel);
  const auto at = std::find(panes.begin(), panes.end(), *sel);
  if (panes.size() < 2 || at == panes.end()) return false;
  // The divider after the focused pane; the last pane has only the one before.
  const size_t index = static_cast<size_t>(at - panes.begin());
  return split_->FocusDivider(std::min(index, panes.size() - 2));
}

void MainWindow::SplitResizeDone() {
  if (destroyed_ || closing_window_) return;
  if (const std::optional<std::string> sel = selected_id()) NoteFocusRequest(*sel);
  CancelAddress();
}

// ---- focus ---------------------------------------------------------------------------------

void MainWindow::NoteFocusRequest(const std::string& item_id) {
  focus_target_ = item_id;
  focus_asked_ms_ = NowMs();
}

void MainWindow::PaneFocused(const std::string& tab_id) {
  if (destroyed_ || closing_window_ || peek_open()) return;
  // A click in the page is a click outside the site panel (a focus that
  // Aureo itself gave just after opening it is not).
  if (site_panel_open_ && NowMs() - site_panel_ms_ > 700) CloseSitePanel();
  const std::optional<std::string> sel = selected_id();
  if (!sel || *sel == tab_id) return;
  // A page that took the keyboard by itself just after Aureo put it in
  // another pane (a pane finishing its creation) is not the person clicking.
  if (tab_id != focus_target_ && NowMs() - focus_asked_ms_ < 700) {
    auto target = pages_.find(focus_target_);
    if (target != pages_.end()) target->second.page->Focus();
    return;
  }
  const core::Item* clicked = ctx_.store->SplitOf(tab_id);
  const core::Item* current = ctx_.store->SplitOf(*sel);
  if (!clicked || !current || clicked->id != current->id) return;
  if (!pages_.count(tab_id)) return;
  platform::Log("split: focus follows the clicked pane");
  SelectTab(tab_id);
}

void MainWindow::StepPane(int offset) {
  if (std::optional<std::string> pane = ctx_.store->PaneAt(ctx_.session, offset)) {
    SelectTab(*pane);
  }
}

// ---- making and leaving splits ---------------------------------------------------------------

void MainWindow::AfterSplitChange(const std::optional<std::string>& select) {
  if (destroyed_) return;
  if (select) {
    SelectTab(*select);
  } else {
    LayoutPanes();
  }
  ctx_.host->StoreChanged(this);
  Refresh();
}

bool MainWindow::MakeSplitOf(const std::string& base, const std::string& other,
                             bool other_first, std::optional<bool> stacked) {
  if (destroyed_ || closing_window_) return false;
  core::Store& store = *ctx_.store;
  const core::Item* split = store.SplitOf(base);
  const core::Item* other_split = store.SplitOf(other);
  const bool same_split = split && other_split && split->id == other_split->id;
  if (store.IsFavorite(base) || store.IsFavorite(other)) {
    Toast("Favorites can\xE2\x80\x99t go in a split view");
    return false;
  }
  if (split && !same_split && split->children.size() >= core::SplitLayout::kMaxPanes) {
    Toast("A split view holds up to 4 tabs");
    return false;
  }
  const core::Space* base_space = store.SpaceOf(base);
  const core::Space* other_space = store.SpaceOf(other);
  // Tabs of a space with separate logins keep their storage context, so a
  // split never mixes two contexts.
  const bool same_storage = base_space && other_space &&
                            base_space->profile_id == other_space->profile_id;
  if (!store.CanSplit(base) || !store.CanSplit(other) || !same_storage) {
    Toast("Those tabs can\xE2\x80\x99t be split");
    return false;
  }
  core::WindowSession scratch = ctx_.session;
  const std::string made = store.MakeSplit(
      scratch, base, other, other_first, stacked, other, NowDouble(),
      [this](const std::string& id) { return ctx_.host->TabShownElsewhere(this, id); });
  if (made.empty()) {
    Toast("Those tabs can\xE2\x80\x99t be split");
    return false;
  }
  platform::Log("split: made panes=" + std::to_string(store.FindItem(made)->children.size()));
  AfterSplitChange(scratch.SelectedIn(store.CurrentSpace(scratch).id));
  return true;
}

void MainWindow::OpenSplitPick() {
  const std::optional<std::string> sel = selected_id();
  if (destroyed_ || closing_window_ || !sel) return;
  if (ctx_.store->IsFavorite(*sel)) {
    Toast("Favorites can\xE2\x80\x99t go in a split view");
    return;
  }
  OpenCommandBar(false);
  bar_split_ = true;
}

void MainWindow::SeparateSplit(const std::string& split_id) {
  const core::Item* split = ctx_.store->FindItem(split_id);
  if (!split || !split->IsSplit()) return;
  const std::optional<std::string> sel = selected_id();
  ctx_.store->Unsplit(split_id);
  platform::Log("split: separated");
  AfterSplitChange(sel);
}

void MainWindow::RemoveSelectedFromSplit() {
  const std::optional<std::string> sel = selected_id();
  if (!sel || !ctx_.store->SplitOf(*sel)) return;
  core::WindowSession scratch = ctx_.session;
  if (!ctx_.store->RemoveFromSplit(scratch, *sel, NowDouble())) return;
  AfterSplitChange(scratch.SelectedIn(ctx_.store->CurrentSpace(scratch).id));
}

void MainWindow::SwitchSplitLayout() {
  const core::Item* split = ctx_.store->SplitOf(selected_id().value_or(""));
  if (!split) return;
  ctx_.store->SetSplitStacked(split->id, !split->split->stacked);
  AfterSplitChange(selected_id());
}

void MainWindow::SwapPanes() {
  const std::string split = selected_split();
  if (split.empty()) return;
  ctx_.store->RotatePanes(split);
  AfterSplitChange(selected_id());
}

void MainWindow::PeekSplit() {
  if (!peek_open() || destroyed_ || closing_window_) return;
  const std::string base = peek_source_;
  if (!ctx_.store->CanSplit(base)) {
    Toast(ctx_.store->IsFavorite(base) ? "Favorites can\xE2\x80\x99t go in a split view"
                                       : "Those tabs can\xE2\x80\x99t be split");
    return;
  }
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
  platform::Log("peek: opened beside the tab in a split");
  const std::string id = AdoptPage(std::move(page), url, /*select=*/false);
  if (id.empty() || !MakeSplitOf(base, id)) {
    if (!id.empty()) SelectTab(id);  // refused: it is a tab of its own, as with Expand
  }
}

// ---- closing --------------------------------------------------------------------------------

void MainWindow::ClosePaneTab(const std::string& item_id) {
  if (ask_tab_ == item_id) ClearAsk();
  recency_.Forget(item_id);
  if (peek_source_ == item_id) ClosePeek();
  const auto has_page = [this](const std::string& id) { return pages_.count(id) > 0; };
  const core::Store::SplitOutcome outcome = ctx_.store->ClosePane(ctx_.session, item_id, has_page);
  if (!outcome.done) return;
  platform::Log(std::string("split: pane closed ") + (outcome.removed ? "(tab closed)" : "(pinned: slept)"));
  RetirePage(item_id);
  if (outcome.select) {
    SelectTab(*outcome.select);  // a pinned pane's neighbour reloads the slept pane at once
  } else {
    SynchronizeSidebar();
  }
  LayoutPanes();
  ctx_.host->StoreChanged(this);
  Refresh();
}

void MainWindow::CloseSplitItem(const std::string& split_id) {
  if (ctx_.store->IsPinned(split_id)) {
    CloseAndUnpinItem(split_id);
    return;
  }
  const core::Item* split = ctx_.store->FindItem(split_id);
  if (!split) return;
  std::vector<std::string> panes;
  for (const core::Item& pane : split->children) panes.push_back(pane.id);
  ConfirmTabs(panes, [this, panes] {
    for (const std::string& id : panes) CloseTabNow(id);
  });
}

// x on a pinned tab or split: it leaves the sidebar (spec: closeAndUnpin).
void MainWindow::CloseAndUnpinItem(const std::string& item_id) {
  ConfirmTabs(ctx_.store->PanesOf(item_id), [this, item_id] { CloseAndUnpinNow(item_id); });
}

void MainWindow::CloseAndUnpinNow(const std::string& item_id) {
  const std::vector<std::string> gone = ctx_.store->PanesOf(item_id);
  const auto has_page = [this](const std::string& id) { return pages_.count(id) > 0; };
  const core::Store::SplitOutcome outcome =
      ctx_.store->CloseAndUnpin(ctx_.session, item_id, has_page);
  if (!outcome.done) return;
  platform::Log("split: pinned tab or split removed from the sidebar");
  for (const std::string& id : gone) {
    if (ask_tab_ == id) ClearAsk();
    recency_.Forget(id);
    if (peek_source_ == id) ClosePeek();
    RetirePage(id);
  }
  if (outcome.select) {
    SelectTab(*outcome.select);
  } else {
    SynchronizeSidebar();
  }
  LayoutPanes();
  ctx_.host->StoreChanged(this);
  Refresh();
}

}  // namespace birch::ui
