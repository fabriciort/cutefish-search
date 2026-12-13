#include "shortcuts.h"

#include "platform.h"

#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

namespace spotlight {
namespace {

constexpr const char* kService = "org.cutefish.Shortcuts1";
constexpr const char* kObject = "/org/cutefish/Shortcuts1";

const Json& member(const Json& object, std::string_view key)
{
    static const Json null;
    if (!object.isObject() || !object.contains(key))
        return null;
    return object[key];
}

bool truthy_member(const Json& object, std::string_view key)
{
    const Json& value = member(object, key);
    return json_truthy(value);
}

// a.get("custom", {}).get("command") == COMMAND
bool owns_command(const Json& action)
{
    const Json& custom = member(action, "custom");
    if (!custom.isObject())
        return false;
    return json_string(custom, "command") == kShortcutCommand;
}

} // namespace

const char* const kShortcutCommand = "/usr/bin/cutefish-spotlight --toggle";

Json shortcut_call(std::string_view method, const std::vector<std::string>& arguments)
{
    Argv argv = {"busctl", "--user", "--json=short", "call", kService, kObject, kService,
                 std::string(method)};
    for (const std::string& argument : arguments)
        argv.push_back(argument);
    const auto output = run_capture(argv, std::chrono::milliseconds(3000));
    if (!output)
        throw std::runtime_error("busctl: " + std::string(method) + ": no reply");
    if (output->status != 0)
        throw std::runtime_error("busctl: " + std::string(method) + ": exit " +
                                 std::to_string(output->status));
    const auto reply = Json::parse(output->out);
    if (!reply)
        throw std::runtime_error("busctl: invalid JSON");
    // --json=short encodes each out-argument as a JSON document inside a string.
    const Json& data = member(*reply, "data");
    if (!data.isArray() || data.toArray().empty())
        throw std::runtime_error("busctl: no data");
    const std::string& encoded = data[0].toString();
    if (encoded.empty())
        throw std::runtime_error("busctl: empty data");
    const auto decoded = Json::parse(encoded);
    if (!decoded)
        throw std::runtime_error("busctl: invalid JSON payload");
    return *decoded;
}

Json shortcut(bool remove)
{
    const Json accelerators = shortcut_call("accelerators");
    const Json& actions = member(accelerators, "actions");
    const Json* own = nullptr;
    if (actions.isArray()) {
        for (const Json& action : actions.toArray()) {
            if (owns_command(action)) {
                own = &action;
                break;
            }
        }
    }

    if (remove) {
        if (!own)
            return Json::object({{"result", "absent"}});
        return shortcut_call("removeCustomCommand", {"s", json_string(*own, "name")});
    }
    if (own && truthy_member(*own, "accelerators")) {
        Json reply = Json::object();
        reply.insert("result", "registered");
        reply.insert("keys", member(*own, "accelerators"));
        return reply;
    }

    std::vector<int> used;
    if (actions.isArray()) {
        for (const Json& action : actions.toArray()) {
            const Json& keys = member(action, "accelerators");
            if (!keys.isArray())
                continue;
            for (const Json& key : keys.toArray()) {
                const int keysym = static_cast<int>(member(key, "keysym").toInt());
                const bool space = keysym == 32
                    || (key.isObject() && key.contains("keycode") && key["keycode"].toInt() == 57);
                if (!space)
                    continue;
                const int modifier = static_cast<int>(member(key, "modifiers").toInt());
                bool seen = false;
                for (const int candidate : used)
                    seen = seen || candidate == modifier;
                if (!seen)
                    used.push_back(modifier);
            }
        }
    }

    const std::pair<int, const char*> candidates[] = {
        {8, "Super+Space"},
        {4, "Alt+Space"},
    };
    for (const auto& [modifier, label] : candidates) {
        bool taken = false;
        for (const int candidate : used)
            taken = taken || candidate == modifier;
        if (taken)
            continue;
        std::string slot;
        if (own) {
            slot = json_string(*own, "name");
        } else {
            const Json created = shortcut_call("setCustomCommand", {"sss", "", "Spotlight", kShortcutCommand});
            slot = json_string(created, "action");
        }
        const Json result =
            shortcut_call("addAccelerator", {"suuu", slot, "57", "32", std::to_string(modifier)});
        if (json_string(result, "result") == "success") {
            Json reply = Json::object();
            reply.insert("result", "success");
            reply.insert("keys", label);
            return reply;
        }
        if (!own)
            shortcut_call("removeCustomCommand", {"s", slot});
    }
    return Json::object({{"result", "conflict"}});
}

} // namespace spotlight
