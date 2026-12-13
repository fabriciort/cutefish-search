"""Cutefish compositor's Shortcuts1 API, using evdev KEY_SPACE."""
import json
import subprocess

COMMAND = "/usr/bin/cutefish-spotlight --toggle"


def call(method, *args):
    service = "org.cutefish.Shortcuts1"
    response = subprocess.check_output([
        "busctl", "--user", "--json=short", "call", service, "/org/cutefish/Shortcuts1",
        service, method, *args,
    ], timeout=3, text=True)
    return json.loads(json.loads(response)["data"][0])


def shortcut(remove=False):
    actions = call("accelerators")["actions"]
    own = next((a for a in actions if a.get("custom", {}).get("command") == COMMAND), None)
    if remove:
        return call("removeCustomCommand", "s", own["name"]) if own else {"result": "absent"}
    if own and own["accelerators"]:
        return {"result": "registered", "keys": own["accelerators"]}
    used = {key["modifiers"] for a in actions for key in a["accelerators"]
            if key["keysym"] == 32 or key.get("keycode") == 57}
    for modifier, label in ((8, "Super+Space"), (4, "Alt+Space")):
        if modifier in used:
            continue
        slot = own["name"] if own else call("setCustomCommand", "sss", "", "Spotlight", COMMAND)["action"]
        result = call("addAccelerator", "suuu", slot, "57", "32", str(modifier))
        if result["result"] == "success":
            return {"result": "success", "keys": label}
        if not own:
            call("removeCustomCommand", "s", slot)
    return {"result": "conflict"}
