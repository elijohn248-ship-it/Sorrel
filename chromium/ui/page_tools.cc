// The window's page tools: New Folder and Edit Space Theme from the keyboard
// or command bar, full screen (F11), developer tools (F12), Translate Page,
// and the pill that shows a link's address.
#include "core/link_label.h"
#include "platform/platform.h"
#include "ui/link_pill.h"
#include "ui/main_window.h"

namespace birch::ui {

bool MainWindow::RunPageTool(const std::string& id) {
  if (destroyed_ || closing_window_ || !window_) return false;
  if (id == "window.fullscreen") {
    window_->SetFullscreen(!window_->IsFullscreen());
    return true;
  }
  if (id == "folder.new" || id == "theme.edit") {
    if (ctx_.is_private) {
      Toast(id == "folder.new" ? "Folders can\u2019t be added in a private window"
                               : "The theme can\u2019t be changed in a private window");
      return false;
    }
    if (!sidebar_) return false;
    // Both are edited in the sidebar: a hidden one comes out for it.
    if (sidebar_mode_ == "hidden") {
      core::ui_channel::Message reveal;
      reveal.action = "sidebar.mode";
      reveal.text = "peeking";
      SidebarAction(reveal);
    }
    if (id == "theme.edit") {
      sidebar_->CustomizeSpace();
    } else {
      core::ui_channel::Message create;
      create.action = "folder.create";
      SidebarAction(create);
    }
    return true;
  }
  // The two that act on the page: the selected one or the focused pane, never
  // a preview.
  engine::Page* page = peek_open() ? nullptr : FindPage();
  if (!page) return false;
  const std::string url = page->committed_url();
  if (id == "page.devTools") {
    if (url.rfind("aureo:", 0) == 0) return false;
    return page->ToggleDevTools();
  }
  if (id == "page.translate") {
    // Google Translate opens the public address itself, in a new tab. The
    // address leaves only here, when the person asks; never a private one.
    if (ctx_.is_private) return false;
    const std::string translated = core::TranslateUrl(url, "en");
    if (translated.empty()) {
      Toast("Only public web pages can be translated");
      return false;
    }
    platform::Log("translate: opening Google Translate");
    NewTab(translated, true);
    return true;
  }
  return false;
}

void MainWindow::PageLinkHover(const std::string& item_id, const std::string& url) {
  if (destroyed_ || closing_window_ || !window_ || !content_) return;
  // Only a page on screen: the selected tab or a pane of its split.
  std::optional<std::string> sel = selected_id();
  engine::Page* page = PageFor(item_id);
  const bool shown = sel && page && page->view() && page->view()->IsDrawn();
  if (url.empty() || !shown || peek_open()) {
    if (link_pill_) link_pill_->Hide();
    return;
  }
  CefPoint origin(0, 0);
  CefRefPtr<CefView> view = page->view();
  if (!view->ConvertPointToWindow(origin)) return;
  const CefSize size = view->GetSize();
  if (!link_pill_) link_pill_ = std::make_shared<LinkPill>(window_);
  link_pill_->Show(url, CefRect(origin.x, origin.y, size.width, size.height),
                   ctx_.is_private || SystemIsDark());
}

std::string MainWindow::link_pill_for_test() const {
  if (!link_pill_ || !link_pill_->visible()) return std::string();
  const CefRect b = link_pill_->bounds();
  return link_pill_->text() + "|" + std::to_string(b.x) + "," + std::to_string(b.y);
}

void MainWindow::HideLinkPill() {
  if (link_pill_) link_pill_->Hide();
}

void MainWindow::CloseLinkPill() {
  if (link_pill_) link_pill_->Close();
  link_pill_.reset();
}

}  // namespace birch::ui
