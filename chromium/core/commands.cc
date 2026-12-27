// The command registry's ids and titles (spec/keybindings.md; copied from
// spec/fixtures/keybindings.json ▸ commands, the Mac's Commands.shared.all).
// Ids are shared by every edition; a command the Chromium edition does not
// have yet is still listed (running it does nothing, the command bar leaves
// it out via Supported() in the window).
#include "core/commands.h"

namespace birch::core {

const std::vector<CommandInfo>& AllCommands() {
  static const std::vector<CommandInfo> commands = {
    {"window.new", "New Window"},
    {"window.close", "Close Window"},
    {"tab.new", "New Tab"},
    {"tab.editURL", "Edit Address"},
    {"tab.close", "Close Tab"},
    {"tab.reopen", "Reopen Closed Tab"},
    {"tab.reload", "Reload Page"},
    {"tab.hardReload", "Reload Page Ignoring Cache"},
    {"tab.togglePin", "Pin or Unpin Tab"},
    {"tab.toggleFavorite", "Add to or Remove from Favorites"},
    {"tab.copyURL", "Copy Link"},
    {"tab.duplicate", "Duplicate Tab"},
    {"tab.openInFallback", "Open Page in Helium"},
    {"tab.cycleNext", "Switch to Next Tab in Control+Tab Order"},
    {"tab.cyclePrevious", "Switch to Previous Tab in Control+Tab Order"},
    {"tab.next", "Next Tab"},
    {"tab.previous", "Previous Tab"},
    {"tab.select.1", "Go to Favorite or Pinned Tab 1"},
    {"tab.select.2", "Go to Favorite or Pinned Tab 2"},
    {"tab.select.3", "Go to Favorite or Pinned Tab 3"},
    {"tab.select.4", "Go to Favorite or Pinned Tab 4"},
    {"tab.select.5", "Go to Favorite or Pinned Tab 5"},
    {"tab.select.6", "Go to Favorite or Pinned Tab 6"},
    {"tab.select.7", "Go to Favorite or Pinned Tab 7"},
    {"tab.select.8", "Go to Favorite or Pinned Tab 8"},
    {"tab.select.9", "Go to Favorite or Pinned Tab 9"},
    {"split.add", "New Split View…"},
    {"split.separate", "Separate Split View"},
    {"split.removeTab", "Remove Tab from Split View"},
    {"split.focusNext", "Focus Next Split Pane"},
    {"split.focusPrevious", "Focus Previous Split Pane"},
    {"split.rotate", "Switch Split View Between Side by Side and Stacked"},
    {"split.swap", "Swap Split View Panes"},
    {"split.peek", "Open Preview in Split View"},
    {"nav.back", "Back"},
    {"nav.forward", "Forward"},
    {"sidebar.toggle", "Hide or Show Sidebar"},
    {"video.pictureInPicture", "Picture in Picture"},
    {"find.show", "Find on Page"},
    {"find.next", "Find Next"},
    {"find.previous", "Find Previous"},
    {"view.zoomIn", "Zoom In"},
    {"view.zoomOut", "Zoom Out"},
    {"view.zoomReset", "Actual Size"},
    {"tab.print", "Print Page…"},
    {"space.next", "Next Space"},
    {"space.previous", "Previous Space"},
    {"space.1", "Go to Space 1"},
    {"space.2", "Go to Space 2"},
    {"space.3", "Go to Space 3"},
    {"space.4", "Go to Space 4"},
    {"space.5", "Go to Space 5"},
    {"space.6", "Go to Space 6"},
    {"space.7", "Go to Space 7"},
    {"space.8", "Go to Space 8"},
    {"space.9", "Go to Space 9"},
    {"space.new", "New Space"},
    {"folder.new", "New Folder"},
    {"theme.edit", "Edit Space Theme"},
    {"mini.new", "New Mini Window"},
    {"private.new", "New Private Window"},
    {"mini.expand", "Open Preview or Mini Window as a Full Tab"},
    {"window.show", "Show Main Window"},
    {"settings.open", "Settings…"},
    {"config.open", "Open Settings Folder"},
    {"downloads.show", "Show Downloads Folder"},
    {"library.open", "Open Library"},
    {"library.downloads", "Show Downloads"},
    {"import.browser", "Import from Another Browser…"},
    {"history.show", "Show History"},
    {"data.clearRecent", "Clear Browsing Data…"},
    {"data.manage", "Manage Website Data…"},
    {"site.forget", "Forget This Site…"},
    {"cache.empty", "Empty Cache"},
    {"tabs.sleepSpace", "Put Tabs in This Space to Sleep"},
    {"settings.storage", "Memory and Storage Settings…"},
    {"library.archive", "Show Archived Tabs"},
    {"blocking.toggleSite", "Turn Ad Blocking Off or On for This Site"},
    {"extensions.manage", "Manage Extensions…"},
    {"extensions.menu", "Show Extensions"},
    {"blocking.update", "Update Ad Blocking Lists"},
    {"tabs.sleepNow", "Free Up Memory (Put Background Tabs to Sleep)"},
    {"blocking.updateExtension", "Check for uBlock Origin Lite Update"},
    {"updates.check", "Check for Updates…"},
    {"extensions.update", "Check for Extension Updates"},
    {"archive.now", "Archive Unused Tabs Now"},
    {"data.clear", "Clear Cookies and Website Data…"},
    {"config.reload", "Reload Settings, Shortcuts and Bangs"},
    {"history.clear", "Clear Browsing History…"},
  };
  return commands;
}

const std::vector<CommandInfo>& ChromiumCommands() {
  static const std::vector<CommandInfo> commands = {
    {"window.fullscreen", "Enter or Leave Full Screen"},
    {"page.devTools", "Developer Tools"},
    {"page.translate", "Translate Page"},
    {"sidebar.resize", "Resize Sidebar with the Arrow Keys"},
    {"split.resize", "Resize Split View with the Arrow Keys"},
  };
  return commands;
}

const std::vector<CommandInfo>& EditionCommands() {
  static const std::vector<CommandInfo> commands = [] {
    std::vector<CommandInfo> all = AllCommands();
    all.insert(all.end(), ChromiumCommands().begin(), ChromiumCommands().end());
    return all;
  }();
  return commands;
}

}  // namespace birch::core
