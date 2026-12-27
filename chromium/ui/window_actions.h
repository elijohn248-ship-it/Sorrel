// What sidebar, toolbar and (later) command bar views ask their window to do.
// Views never touch pages or the store directly; MainWindow implements this.
#ifndef BIRCH_UI_WINDOW_ACTIONS_H_
#define BIRCH_UI_WINDOW_ACTIONS_H_

#include <vector>
#include <string>
#include "core/ui_channel.h"

namespace birch::ui {

class WindowActions {
 public:
  virtual ~WindowActions() = default;
  virtual void SetAutomaticUpdateChecks(bool) {}
  virtual void CheckForUpdates() {}
  virtual void InstallUpdate() {}
  virtual void SidebarClosed() {}
  // The sidebar page's `-webkit-app-region` move area (page coordinates).
  virtual void SidebarDragRegions(const std::vector<CefDraggableRegion>&) {}
  virtual void SidebarAction(const core::ui_channel::Message&) {}
  // The person answered the question the sidebar card is showing.
  virtual void AskAnswer(const core::ui_channel::Message&) {}
  // siteblock.set, clear.run, clear.forget from the sidebar's site controls.
  virtual void SiteControl(const core::ui_channel::Message&) {}
  // sitepanel.open, popup.open / openAll / allowSite / setSite from the site panel.
  virtual void SitePanelAction(const core::ui_channel::Message&) {}
  // library.show, history.search/remove/forget and download.open/show/remove
  // from the Library (the sidebar's dialog); ids are rows the window sent.
  virtual void LibraryAction(const core::ui_channel::Message&) {}
  // media.toggle / media.mute / media.seek / media.select from the sidebar's
  // media player: on the source tab the window chose.
  virtual void MediaAction(const core::ui_channel::Message&) {}
  // motion.frame: the sidebar page drew a frame of the slide |run|.
  virtual void MotionFrame(int /*run*/, double /*at_ms*/) {}
  virtual void SelectTab(const std::string& item_id) = 0;
  virtual void CloseTab(const std::string& item_id) = 0;
  // Ctrl+T / "+ New Tab": the address field takes typing for a new tab.
  virtual void StartNewTab() = 0;
  virtual void GoBack() = 0;
  virtual void GoForward() = 0;
  virtual void Reload(bool ignore_cache = false) = 0;
  // Enter in the address field; |in_new_tab| after StartNewTab().
  virtual void SubmitAddress(const std::string& text, bool in_new_tab) = 0;
  // Escape in the address field.
  virtual void CancelAddress() = 0;
  // The full address of the selected tab, for editing.
  virtual std::string AddressForEditing() const = 0;
  // Copy Link button in the sidebar pill, and browser-side Copy() readiness.
  virtual void CopyCurrentUrl() {}
  virtual void CopyClipboardReady() {}
};

}  // namespace birch::ui

#endif  // BIRCH_UI_WINDOW_ACTIONS_H_
