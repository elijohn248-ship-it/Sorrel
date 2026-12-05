// The sidebar media player (the Mac's SidebarMediaPlayer): which tab is the
// source, what the player shows, and its four actions. Normal windows only;
// a private window's media never shows a player. Nothing is saved.
#include <optional>

#include "core/site.h"
#include "core/ui_channel.h"
#include "engine/engine.h"
#include "ui/main_window.h"

namespace birch::ui {

namespace uc = core::ui_channel;

// A tab's media changed. New audible playback becomes the source (the Mac
// follows new playback); a source keeps its place through pauses, mutes and
// space switches, until its page has no audible player left.
void MainWindow::PageMedia(const std::string& item_id) {
  if (ctx_.is_private || destroyed_) return;
  engine::Page* page = PageFor(item_id);
  const bool playing = page && page->media().playing;
  const bool was = media_playing_.count(item_id) > 0;
  if (playing) media_playing_.insert(item_id);
  else media_playing_.erase(item_id);
  if (playing && !was) media_source_ = item_id;
  PushMedia();
}

void MainWindow::PushMedia() {
  if (ctx_.is_private || !sidebar_ || destroyed_) return;
  engine::Page* page = media_source_.empty() ? nullptr : PageFor(media_source_);
  if (!page || !page->media().audible) {
    // The source is gone (closed, slept or navigated): another tab that has
    // played audibly, preferring one that plays now.
    media_source_.clear();
    for (const auto& [id, live] : pages_) {
      const auto m = live.page->media();
      if (!m.audible) continue;
      if (media_source_.empty() || m.playing) media_source_ = id;
      if (m.playing) break;
    }
    page = media_source_.empty() ? nullptr : PageFor(media_source_);
  }
  uc::MediaPlayerState s;
  if (page) {
    const auto m = page->media();
    const core::Item* item = ctx_.store->FindItem(media_source_);
    s.shown = true;
    s.playing = m.playing;
    s.muted = m.muted;
    s.title = item ? item->DisplayTitle() : page->title();
    const core::AddressBox box = core::AddressBoxFor(UrlOf(media_source_));
    s.site = box.text.value_or(std::string());
    s.host = item ? item->Host().value_or(std::string()) : std::string();
  }
  const std::string json = uc::MediaStateJson(s);
  engine::UiPage* ui = sidebar_->page();
  if (!ui || !ui->ready()) {
    media_sent_.clear();
    return;
  }
  if (json == media_sent_) return;
  media_sent_ = json;
  ui->Send("media.state", json);
}

void MainWindow::MediaAction(const uc::Message& m) {
  if (ctx_.is_private || destroyed_ || media_source_.empty()) return;
  engine::Page* page = PageFor(media_source_);
  if (!page) return;
  switch (m.kind) {
    case uc::Kind::kMediaToggle:
      page->ToggleMediaPlayback();
      break;
    case uc::Kind::kMediaMute:
      page->SetAudioMuted(!page->media().muted);
      break;
    case uc::Kind::kMediaSeek:
      page->SeekMedia(m.enabled);
      break;
    case uc::Kind::kMediaSelect:
      SelectTab(media_source_);
      break;
    default:
      return;
  }
  PushMedia();
}

}  // namespace birch::ui
