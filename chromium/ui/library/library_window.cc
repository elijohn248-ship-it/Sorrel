// MainWindow's side of the Library's Downloads and History sections (the
// Archive section is ui/library/archive.cc), the sidebar's downloads ring
// and strip, and history recording. Data comes from app/library_data.h.
//
// Rules this file keeps (CLAUDE.md ▸ History, downloads and Library):
//  * Private windows record no history, list only their own (in-memory)
//    downloads and have no History or Archive section.
//  * Messages carry row ids only. The window made them for the snapshot it
//    last sent (a fresh UUID per row each time); an id it did not send, or
//    one from an older snapshot, is refused. Addresses and file paths are
//    taken from Aureo's own records, never from a message.
//  * Forget This Site goes through app::ForgetSite with the address from the
//    window's own record of that row.
#include "ui/main_window.h"

#include "include/cef_task.h"

#include "app/clear_data.h"
#include "app/library_data.h"
#include "app/site_controls.h"
#include "core/clear_data.h"
#include "core/codec.h"
#include "platform/platform.h"
#include "ui/sidebar/pointer.h"

namespace birch::ui {

namespace uc = core::ui_channel;

namespace {

class FnTask : public CefTask {
 public:
  explicit FnTask(std::function<void()> fn) : fn_(std::move(fn)) {}
  void Execute() override { fn_(); }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(FnTask);
};

void PostDelayed(std::function<void()> fn, int64_t delay_ms) {
  CefPostDelayedTask(TID_UI, new FnTask(std::move(fn)), delay_ms);
}

constexpr size_t kHistoryRows = 300;       // as the Mac
constexpr size_t kHistorySearchRows = 200;
constexpr int64_t kStripLingerSeconds = 3;  // just-finished rows stay in the strip
constexpr size_t kPreviewRows = 5;          // the Library button's hover preview (Mac: 5)
// The Library button's centre from the sidebar overlay's left / bottom edge
// (sidebar.css: footer padding + half a 28 px button).
constexpr int kLibraryButtonX = 22;
constexpr int kLibraryButtonUp = 22;

uc::LibraryDownloadRow RowFor(const core::DownloadRecord& r, int64_t now, int64_t offset) {
  using State = core::DownloadRecord::State;
  uc::LibraryDownloadRow row;
  row.id = r.id;
  row.name = r.name;
  row.received = r.received;
  row.total = r.total;
  row.finished = r.finished;
  switch (r.state) {
    case State::kRunning:
      row.state = "running";
      row.fraction = r.total > 0 ? r.Fraction() : -1;
      row.group = core::LibraryGroup(r.started, now, offset);
      break;
    case State::kFailed:
      row.state = "failed";
      row.group = core::LibraryGroup(r.finished, now, offset);
      break;
    case State::kDone:
      row.state = core::FileExists(r.path) ? "done" : "missing";
      row.fraction = 1;
      row.can_open = row.state == "done";
      row.group = core::LibraryGroup(r.finished, now, offset);
      break;
  }
  return row;
}

bool IsSection(const std::string& s) {
  return s == "downloads" || s == "history" || s == "archive";
}

}  // namespace

void MainWindow::PageLoadFinished(const std::string& url, const std::string& title) {
  // Private windows never record; every other check is in core::History.
  if (ctx_.is_private || destroyed_ || closing_window_) return;
  app::library::RecordVisit(url, title);
}

void MainWindow::RevealSidebarForLibrary() {
  if (sidebar_mode_ == "hidden") {
    uc::Message reveal;
    reveal.action = "sidebar.mode";
    reveal.text = "peeking";
    SidebarAction(reveal);
  }
}

void MainWindow::ShowLibrary(const std::string& section) {
  if (destroyed_ || closing_window_ || !sidebar_ || !IsSection(section)) return;
  if (ctx_.is_private && section != "downloads") return;
  RevealSidebarForLibrary();
  library_section_ = section;
  if (section == "archive") {
    ShowArchive("");
  } else if (section == "history") {
    history_query_.clear();
    library_message_.clear();
    SendHistory(true);
  } else {
    library_message_.clear();
    SendDownloads(true);
  }
  sidebar_->page()->Focus();
}

void MainWindow::SendHistory(bool open) {
  if (!sidebar_ || ctx_.is_private) return;
  const int64_t now = core::NowSeconds();
  const int64_t offset = platform::LocalUtcOffsetSeconds();
  const auto& history = app::library::History();
  const auto entries = history.List(history_query_, history_query_.empty()
                                                         ? kHistoryRows : kHistorySearchRows);
  history_ids_.clear();
  std::vector<uc::LibraryHistoryRow> rows;
  for (const auto& e : entries) {
    uc::LibraryHistoryRow row;
    row.id = core::NewUuid();
    row.title = e.title;
    row.url = e.url;
    row.site = core::SiteKeyOf(e.url);
    row.group = core::LibraryGroup(e.last, now, offset);
    row.last = e.last;
    row.visits = e.visits;
    history_ids_[row.id] = e.url;
    rows.push_back(std::move(row));
  }
  std::string json = uc::LibraryHistoryJson(rows, history_query_, history.Count(), library_message_);
  sidebar_->page()->Send(open ? "library.history.open" : "library.history", json);
}

void MainWindow::SendDownloads(bool open) {
  if (!sidebar_) return;
  const int64_t now = core::NowSeconds();
  const int64_t offset = platform::LocalUtcOffsetSeconds();
  std::vector<uc::LibraryDownloadRow> rows;
  download_ids_.clear();
  for (const auto& r : app::library::Downloads().Visible(ctx_.is_private)) {
    rows.push_back(RowFor(r, now, offset));
    download_ids_.insert(r.id);
  }
  sidebar_->page()->Send(open ? "library.downloads.open" : "library.downloads",
                         uc::LibraryDownloadsJson(rows, library_message_));
}

void MainWindow::RefreshDownloads() {
  if (!sidebar_ || destroyed_) return;
  const auto& list = app::library::Downloads();
  const int64_t now = core::NowSeconds();
  // A download whose icon is still in the air is left out of the ring, the
  // strip, the capsule and the preview until it lands.
  auto flying = [&](const core::DownloadRecord& r) {
    return r.engine_id != 0 && fx_inflight_.count(r.engine_id) > 0;
  };
  std::vector<uc::LibraryDownloadRow> strip, recent;
  for (const auto& r : list.Visible(ctx_.is_private)) {
    if (flying(r)) continue;
    // Private downloads are listed only by private windows (Visible).
    if (recent.size() < kPreviewRows) recent.push_back(RowFor(r, now, 0));
    const bool running = r.state == core::DownloadRecord::State::kRunning;
    if (running || (r.finished && now - r.finished <= kStripLingerSeconds)) {
      strip.push_back(RowFor(r, now, 0));
    }
  }
  fx_state_json_ = uc::DownloadsStateJson(
      list.RunningCount(ctx_.is_private, &fx_inflight_),
      list.RunningFraction(ctx_.is_private, &fx_inflight_), strip);
  fx_strip_rows_ = static_cast<int>(std::min<size_t>(strip.size(), 3));
  sidebar_->UpdateDownloads(fx_state_json_);
  sidebar_->UpdateRecent(uc::LibraryDownloadsJson(recent, ""));
  UpdateDownloadsFx();
  if (library_section_ == "downloads") SendDownloads(false);
  // A finished row leaves the strip on the page's own timer; this ends the
  // linger on the app side too.
  if (!strip.empty() && !strip_refresh_pending_) {
    bool lingering = false;
    for (const auto& row : strip) lingering = lingering || row.state != "running";
    if (lingering) {
      strip_refresh_pending_ = true;
      CefRefPtr<MainWindow> self(this);
      PostDelayed([self] {
        self->strip_refresh_pending_ = false;
        if (!self->destroyed_) self->RefreshDownloads();
      }, (kStripLingerSeconds + 1) * 1000);
    }
  }
}

// ---- download flight and capsule ------------------------------------------------------------

void MainWindow::FxLook(std::vector<std::string>* colors, std::string* background) {
  *colors = SpaceColors();
  *background = ThemeSurround();
}

bool MainWindow::CardRect(CefRect* out) const {
  if (!content_ || !content_->IsValid() || !fullscreen_tab_.empty()) return false;
  CefPoint origin(0, 0);
  const CefSize size = content_->GetSize();
  if (size.width <= 0 || size.height <= 0 || !content_->ConvertPointToWindow(origin)) return false;
  *out = CefRect(origin.x, origin.y, size.width, size.height);
  return true;
}

// Where the Library button's centre is: the sidebar page's footer is a fixed
// row (8 px padding, 28 px buttons), so it is a fixed distance from the
// overlay's left and bottom edges.
CefPoint MainWindow::LibraryButtonPoint() const {
  const CefRect sb = sidebar_overlay_ ? sidebar_overlay_->GetBounds() : CefRect();
  return CefPoint(sb.x + kLibraryButtonX, sb.y + sb.height - kLibraryButtonUp);
}

void MainWindow::PageDownloadStarted(const std::string& tab_id, uint32_t engine_id,
                                     const std::string& /*name*/) {
  if (destroyed_ || closing_window_ || !fx_ || !sidebar_ || !window_) return;
  const std::optional<std::string> sel = selected_id();
  engine::Page* page = PageFor(tab_id);
  CefRect card;
  if (!page || !sel || *sel != tab_id || !CardRect(&card)) return;  // a hidden tab: nothing to fly from
  // Where the person clicked. CEF gives the app no page mouse-down, so this is
  // the pointer where the download began (the Mac keeps the last mouse-down
  // for 4 s); outside the page, or without a pointer (native Wayland), the
  // page's centre.
  CefPoint start(card.x + card.width / 2, card.y + card.height / 2);
  if (fx_click_test_set_) {
    start = fx_click_test_;
  } else if (const std::optional<CefPoint> cursor = SidebarCursor()) {
    const CefRect w = window_->GetBounds();
    const CefPoint p(cursor->x - w.x, cursor->y - w.y);
    if (p.x >= card.x && p.x < card.x + card.width && p.y >= card.y && p.y < card.y + card.height) start = p;
  }
  CefPoint end = LibraryButtonPoint();
  const bool to_sidebar = sidebar_mode_ != "hidden";
  if (!to_sidebar) {
    const CefRect c = DownloadFx::CapsuleBounds(card, 1);
    end = CefPoint(c.x + 6 + 4 + 8 + 15, c.y + 6 + 4 + DownloadFx::kRowHeight / 2);
  }
  fx_inflight_.insert(engine_id);
  platform::Log("download: flight started");
  CefRefPtr<MainWindow> self(this);
  fx_->Fly(start, end, [self, engine_id, to_sidebar] {
    if (self->destroyed_) return;
    self->fx_inflight_.erase(engine_id);
    platform::Log("download: flight landed");
    self->RefreshDownloads();
    if (to_sidebar && self->sidebar_) self->sidebar_->DownloadLanded();
  });
}

void MainWindow::UpdateDownloadsFx() {
  if (!fx_ || destroyed_ || closing_window_) return;
  CefRect card;
  const bool have_card = CardRect(&card);
  const bool want = have_card && sidebar_mode_ == "hidden" && !sidebar_sliding_ && fx_strip_rows_ > 0;
  fx_->UpdateCapsule(want, card, fx_strip_rows_, fx_state_json_);
}

void MainWindow::RefreshHistory() {
  if (ctx_.is_private || destroyed_) return;
  if (library_section_ == "history") SendHistory(false);
}

void MainWindow::LibraryAction(const uc::Message& m) {
  if (destroyed_ || closing_window_ || !sidebar_) return;
  switch (m.kind) {
    case uc::Kind::kLibraryShow:
      if (m.text == "archive") {
        library_section_ = "archive";
        if (!ctx_.is_private) ShowArchive("");
      } else {
        ShowLibrary(m.text);
      }
      return;
    case uc::Kind::kHistorySearch:
      if (ctx_.is_private) return;
      history_query_ = core::TrimSpaces(m.text);
      library_message_.clear();
      library_section_ = "history";
      SendHistory(false);
      return;
    case uc::Kind::kHistoryOpen: {
      // A click on a History row: that page in a new tab. The address is the
      // one the window recorded for the row id it sent, never from the message.
      auto it = history_ids_.find(m.id);
      if (ctx_.is_private || it == history_ids_.end()) {
        platform::Log("library: history open for a row it didn't send refused");
        return;
      }
      platform::Log("library: history row opened in a new tab");
      NewTab(it->second, true);
      return;
    }
    case uc::Kind::kHistoryRemove:
    case uc::Kind::kHistoryForget: {
      auto it = history_ids_.find(m.id);
      if (ctx_.is_private || it == history_ids_.end()) {
        platform::Log("library: history request for a row it didn't send refused");
        return;
      }
      const std::string url = it->second;
      if (m.kind == uc::Kind::kHistoryRemove) {
        library_message_.clear();
        if (!app::library::ForgetHistoryUrl(url)) SendHistory(false);
        return;  // the library listener refreshes every window
      }
      if (forget_busy_) return;
      const std::string key = core::SiteKeyOf(url);
      forget_busy_ = true;
      const bool started = app::ForgetSite(
          url, [self = CefRefPtr<MainWindow>(this), key](const app::ClearReport& report) {
            self->forget_busy_ = false;
            if (self->destroyed_) return;
            self->library_message_ = app::site_controls::ForgetResultText(key, report);
            self->SendHistory(false);
          });
      if (!started) forget_busy_ = false;
      return;
    }
    case uc::Kind::kDownloadOpen:
    case uc::Kind::kDownloadShow:
    case uc::Kind::kDownloadRemove: {
      const core::DownloadRecord* r = app::library::Downloads().Find(m.id);
      if (!r || r->is_private != ctx_.is_private || !download_ids_.count(m.id)) {
        platform::Log("library: download request for a row it didn't send refused");
        return;
      }
      if (m.kind == uc::Kind::kDownloadRemove) {
        library_message_.clear();
        app::library::RemoveDownload(m.id);
        return;  // the library listener refreshes every window
      }
      const auto result = m.kind == uc::Kind::kDownloadOpen ? app::library::OpenDownload(m.id)
                                                            : app::library::ShowDownload(m.id);
      using R = app::library::OpenResult;
      switch (result) {
        case R::kOpened: library_message_.clear(); break;
        case R::kShownInFolder:
          library_message_ = m.kind == uc::Kind::kDownloadOpen
              ? "Programs and scripts aren't opened from Aureo. Shown in its folder." : "";
          break;
        case R::kMissing: library_message_ = "That file isn't there any more."; break;
        case R::kRefused: library_message_ = "Aureo can't open that file."; break;
      }
      SendDownloads(false);
      return;
    }
    default:
      return;
  }
}

}  // namespace birch::ui
