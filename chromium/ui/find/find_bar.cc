#include "ui/find/find_bar.h"

#include <algorithm>
#include <cmath>

#include "platform/platform.h"

namespace birch::ui {

namespace uc = core::ui_channel;

namespace {

constexpr int kBarHeight = 36;
constexpr int kBarMaxWidth = 460;
constexpr int kBarLift = 12;  // distance above the pane's bottom edge

std::string WithoutFragment(const std::string& url) {
  return url.substr(0, url.find('#'));
}

}  // namespace

FindBar::FindBar(FindHost* host, bool is_private)
    : host_(host),
      is_private_(is_private),
      page_(engine::UiPage::Create("find", this, 0, is_private)) {}

FindBar::~FindBar() { *alive_ = false; }

void FindBar::Attach(CefRefPtr<CefWindow> window) {
  window_ = window;
  overlay_ = window->AddOverlayView(page_->view(), CEF_DOCKING_MODE_CUSTOM, true);
  overlay_->SetVisible(false);
}

void FindBar::SetOverlayVisible(bool visible) {
  overlay_visible_ = visible;
  if (overlay_ && overlay_->IsValid()) overlay_->SetVisible(visible);
}

void FindBar::RegisterAccelerators(CefRefPtr<CefWindow> window, int base) {
  constexpr int kF = 0x46, kG = 0x47, kF3 = 0x72;  // Windows virtual-key codes
  window->SetAccelerator(base + 0, kF, false, true, false, true);
  window->SetAccelerator(base + 1, kG, false, true, false, true);
  window->SetAccelerator(base + 2, kG, true, true, false, true);
  window->SetAccelerator(base + 3, kF3, false, false, false, true);
  window->SetAccelerator(base + 4, kF3, true, false, false, true);
}

void FindBar::SetEscape(CefRefPtr<CefWindow> window, int base, bool on) {
  if (!window) return;
  if (on) {
    window->SetAccelerator(base + 5, 0x1B, false, false, false, true);
  } else {
    window->RemoveAccelerator(base + 5);
  }
}

bool FindBar::HandleAccelerator(int command_id, int base) {
  switch (command_id - base) {
    case 0: return Show();
    case 1: case 3: return Step(true);
    case 2: case 4: return Step(false);
    case 5:
      if (!open_) return false;
      Close(true);
      return true;
    default: return false;
  }
}

// ---- opening, stepping, closing ----------------------------------------------------------

bool FindBar::Show() {
  if (closing_ || !overlay_) return false;
  if (open_) {
    if (engine::Page* p = host_->FindPage(); p && p != target_) Retarget();
    Send("find.focus", "{}");
    page_->Focus();
    return true;
  }
  engine::Page* page = host_->FindPage();
  if (!page) return false;
  open_ = true;
  target_ = page;
  latest_id_ = 0;  // every page counts its searches on its own
  base_url_ = WithoutFragment(page->committed_url());
  label_.clear();
  count_ = active_ = 0;
  leaving_.Cancel();  // opened again before the last one was gone
  // Told before it shows, so its first frame has the content already.
  SendShow();
  Place();
  SetOverlayVisible(true);
  page_->Focus();
  host_->FindOpenChanged(true);
  platform::Log("find: opened");
  if (!query_.empty()) StartSearch(true, false);
  return true;
}

bool FindBar::Step(bool forward) {
  if (!open_) {
    // The bar is closed: Ctrl+G brings it back on the last query.
    return Show();
  }
  if (host_->FindPage() != target_) Retarget();
  StartSearch(forward, true);
  return true;
}

void FindBar::StopTarget(bool clear_selection) {
  if (target_ && host_->FindHasPage(target_)) {
    target_->SetFindListener(nullptr);
    target_->StopFind(clear_selection);
  }
  target_ = nullptr;
}

void FindBar::Close(bool give_back) {
  if (!open_) return;
  open_ = false;
  StopTarget(/*clear_selection=*/false);  // the found text stays selected, as in Chrome
  label_.clear();
  count_ = active_ = 0;
  pending_.clear();
  Send("find.hide", "{}");
  host_->FindOpenChanged(false);
  platform::Log("find: closed");
  if (!closing_) Leave();
  if (give_back) host_->FindGiveBack();
}

// The page fades what it draws, but its own ground is opaque: the overlay
// folds down to the bar's bottom edge under the fade, so no empty box stays
// behind. Reduce Motion: gone at once.
void FindBar::Leave() {
  if (motion::ReducedMotion() || !overlay_ || !overlay_->IsValid()) {
    SetOverlayVisible(false);
    return;
  }
  const CefRect from = overlay_->GetBounds();
  leaving_.Start(motion::kMoveLeaveMs, motion::Curve::kLeave,
    [this, from](double t) {
      if (t <= 0 || !overlay_ || !overlay_->IsValid()) return;
      CefRect now = from;
      now.height = std::max(1, static_cast<int>(std::lround(from.height * (1 - t))));
      now.y = from.y + from.height - now.height;
      overlay_->SetBounds(now);
    },
    [this] { SetOverlayVisible(false); }, 8);
}

void FindBar::Retarget() {
  if (!open_) return;
  engine::Page* page = host_->FindPage();
  if (page == target_) {
    Place();
    return;
  }
  StopTarget(/*clear_selection=*/true);
  if (!page) {
    Close(false);
    return;
  }
  target_ = page;
  latest_id_ = 0;
  base_url_ = WithoutFragment(page->committed_url());
  count_ = active_ = 0;
  label_.clear();
  Place();
  SendResult();
  if (!query_.empty()) StartSearch(true, false);
}

void FindBar::Place() {
  if (!open_ || !overlay_ || !overlay_->IsValid()) return;
  engine::Page* page = host_->FindPage();
  CefRefPtr<CefView> view = page ? page->view() : nullptr;
  if (!view) return;
  CefPoint origin(0, 0);
  const CefSize size = view->GetSize();
  if (size.width <= 0 || size.height <= 0 || !view->ConvertPointToWindow(origin)) return;
  const int width = std::clamp(size.width - 24, 1, kBarMaxWidth);
  const int x = origin.x + (size.width - width) / 2;
  const int y = origin.y + size.height - kBarLift - kBarHeight;
  overlay_->SetBounds(CefRect(x, std::max(origin.y, y), width, kBarHeight));
}

void FindBar::PageAddress(engine::Page* page, const std::string& url) {
  if (!open_ || page != target_) return;
  if (WithoutFragment(url) != base_url_) {
    platform::Log("find: closed by navigation");
    Close(false);
  }
}

std::string FindBar::BoundsForTest() const {
  if (!overlay_visible_ || !overlay_ || !overlay_->IsValid()) return std::string();
  const CefRect r = overlay_->GetBounds();
  return std::to_string(r.x) + "," + std::to_string(r.y) + "," + std::to_string(r.width) + "," +
         std::to_string(r.height);
}

// ---- searching -------------------------------------------------------------------------------

void FindBar::StartSearch(bool forward, bool next) {
  if (!open_ || !target_ || query_.empty() || !host_->FindHasPage(target_)) return;
  target_->SetFindListener([this, alive = alive_](const engine::Page::FindResult& r) {
    if (*alive) OnResult(r);
  });
  target_->Find(query_, forward, next);
  if (!next) {
    // CEF's first request for a text only counts the matches; selecting one
    // is a follow-up (findNext). To stay on the current match when the new
    // text still matches there ("app" -> "apple"), step back once and forward
    // once: that lands on the first match at or after the selection (the
    // first match of the page when nothing is selected).
    target_->Find(query_, false, true);
    target_->Find(query_, true, true);
  }
}

void FindBar::OnResult(const engine::Page::FindResult& r) {
  if (!open_ || query_.empty()) return;
  if (r.identifier < latest_id_) return;  // an older search's report
  latest_id_ = r.identifier;
  ++results_seen_;
  if (r.count >= 0) count_ = r.count;
  if (r.active > 0) active_ = r.active;
  if (count_ == 0) {
    active_ = 0;
    if (!r.final_update) return;  // wait: "No matches" only once Chromium is done
  }
  label_ = uc::FindCountText(false, active_, count_);
  SendResult();
}

// ---- messages --------------------------------------------------------------------------------

void FindBar::OnUiMessage(const uc::Message& m) {
  switch (m.kind) {
    case uc::Kind::kUiReady:
      FlushPending();
      break;
    case uc::Kind::kFindQuery:
      if (!open_) break;
      query_ = m.text;
      active_ = count_ = 0;
      label_.clear();
      if (query_.empty()) {
        if (target_ && host_->FindHasPage(target_)) target_->StopFind(true);
        SendResult();
      } else {
        SendResult();
        StartSearch(true, false);
      }
      break;
    case uc::Kind::kFindNext:
    case uc::Kind::kFindPrevious:
      if (open_) {
        if (host_->FindPage() != target_) Retarget();
        StartSearch(m.kind == uc::Kind::kFindNext, true);
      }
      break;
    case uc::Kind::kFindClose:
      Close(true);
      break;
    default:
      break;  // other pages' messages
  }
}

void FindBar::OnUiCrashed() {
  platform::Log("find: page ended; closing the bar");
  Close(false);
}

void FindBar::Send(const std::string& name, const std::string& json) {
  if (page_->ready()) {
    page_->Send(name, json);
    return;
  }
  pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                [&](const auto& p) { return p.first == name; }),
                 pending_.end());
  pending_.emplace_back(name, json);  // sent in order once the page is up
}

void FindBar::FlushPending() {
  std::vector<std::pair<std::string, std::string>> list;
  list.swap(pending_);
  for (const auto& p : list) page_->Send(p.first, p.second);
}

void FindBar::SendShow() {
  std::vector<std::string> colors;
  std::string background;
  host_->FindLook(&colors, &background);
  pending_.clear();  // an older request that never got drawn
  Send("find.show", uc::FindShowJson(is_private_, colors, background, query_));
}

void FindBar::SendResult() {
  Send("find.result", uc::FindResultJson(active_, count_, label_));
}

// ---- window closing --------------------------------------------------------------------------

void FindBar::BeginWindowClose() {
  if (closing_) return;
  closing_ = true;
  open_ = false;
  leaving_.Cancel();
  StopTarget(false);
  if (overlay_) {
    overlay_->Destroy();
    overlay_ = nullptr;
  }
  page_->CloseDetached();
}

bool FindBar::closed() const { return page_->closed(); }

}  // namespace birch::ui
