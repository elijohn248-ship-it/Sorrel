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

// This edition's own commands: full screen, developer tools and Translate Page
// (WebKit's own menus cover them on the Mac), and resizing from the keyboard
// (AppKit does it by itself). Kept apart so the list above stays the shared
// fixture's.
const std::vector<CommandInfo>& ChromiumCommands();
// Both lists, in that order: what this edition's command bar, shortcuts and
// Settings know.
const std::vector<CommandInfo>& EditionCommands();

}  // namespace birch::core

#endif  // BIRCH_CORE_COMMANDS_H_
