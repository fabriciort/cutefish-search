// System actions and user Quick Keys, matching cutefish_spotlight/actions.py.
#pragma once

#include "json_util.h"

#include <string>
#include <utility>
#include <vector>

namespace spotlight {

struct ActionItem {
    std::string action_id;
    std::string name;
    std::string description;
    std::vector<std::string> keywords;
    std::string icon = "system-run";
    // The command is either an argument vector or, for custom shell actions,
    // a single command string (Python's list[str] | str).
    std::vector<std::string> command;
    std::string command_text;
    bool shell = false;
    std::string internal; // "reindex", "clear_clipboard", "open_settings", ...

    Json to_json() const;
    static ActionItem from_json(const Json& value);
    bool has_command() const { return !command.empty() || !command_text.empty(); }
};

std::vector<ActionItem> get_actions();

void notify_desktop(const std::string& title, const std::string& body);
std::pair<bool, std::string> execute_action(const ActionItem& action);

} // namespace spotlight
