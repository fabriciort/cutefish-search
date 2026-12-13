// Cutefish compositor Shortcuts1 helpers, matching cutefish_spotlight/shortcuts.py.
#pragma once

#include "json_util.h"

#include <string>
#include <string_view>

namespace spotlight {

// The command the compositor binds to the global shortcut.
extern const char* const kShortcutCommand;

// Calls a method of org.cutefish.Shortcuts1 and returns the JSON document the
// compositor encoded in the reply. Throws std::runtime_error on failure.
Json shortcut_call(std::string_view method, const std::vector<std::string>& arguments = {});

// Registers Super+Space (or Alt+Space) for kShortcutCommand, or removes it.
Json shortcut(bool remove = false);

} // namespace spotlight
