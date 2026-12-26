#ifndef BIRCH_CORE_COMMANDS_H_
#define BIRCH_CORE_COMMANDS_H_

#include <vector>

namespace birch::core {

struct CommandInfo {
  const char* id;
  const char* title;
};

// All 87 command ids and titles of spec/keybindings.md, in the Mac's order.
const std::vector<CommandInfo>& AllCommands();

// Commands only the Chromium edition has (WebKit's own menus cover them on the
// Mac): full screen, developer tools, Translate Page. Kept apart so the list
// above stays the shared fixture's.
const std::vector<CommandInfo>& ChromiumCommands();
// Both lists, in that order: what this edition's command bar, shortcuts and
// Settings know.
const std::vector<CommandInfo>& EditionCommands();

}  // namespace birch::core

#endif  // BIRCH_CORE_COMMANDS_H_
