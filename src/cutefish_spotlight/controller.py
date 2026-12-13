"""Session controller. Only the native toolkit process handles Wayland and drawing."""
import argparse
import fcntl
import json
import subprocess
import sys
import threading
import time

from .ipc import UnixIpcServer, daemon_socket_path, parse_spotlight_uri, send_ipc_message, ui_socket_path
from .shortcuts import shortcut

MODES = ("all", "apps", "files", "actions", "clipboard")
OVERLAY = "/usr/lib/cutefish-spotlight/overlay"


def row(result, text):
    title = result.title
    suffix = ""
    if text and title.casefold().startswith(text.casefold()) and result.kind in ("app", "action", "file", "folder"):
        suffix = title[len(text):]
    fallback = {"clipboard": "text-x-generic", "web": "text-html", "action": "preferences-system",
                "file": "text-x-generic", "folder": "folder"}.get(result.kind, "application-x-executable")
    data = dict(title=title, detail=result.subtitle, icon=result.icon, suffix=suffix, fallback=fallback,
                confirm=result.item_id in {"action:shutdown", "action:reboot", "action:empty_trash", "action:clear_clipboard"})
    if result.kind in ("conversion", "calc"):
        data["copy"] = str(result.payload["raw_value"])
    elif result.kind == "clipboard":
        data["copy"] = result.payload["content"]
    elif result.kind == "dictionary":
        data["copy"] = result.payload["definition"]
    return data


def run_overlay():
    from .engine import SpotlightEngine
    from .config import CONFIG_FILE

    engine = SpotlightEngine()
    lock = threading.Lock()
    proc = subprocess.Popen([OVERLAY],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf8")

    def deliver(msg):
        with lock:
            proc.stdin.write(json.dumps(msg, ensure_ascii=False) + "\n")
            proc.stdin.flush()
        return {"ok": True}

    server = UnixIpcServer(ui_socket_path(), deliver)
    server.start()
    last_id, results = None, []
    refreshed = time.monotonic()
    try:
        for line in proc.stdout:
            msg = json.loads(line)
            op = msg["op"]
            if op == "query":
                last_id = msg["id"]
                text = msg["text"]
                try:
                    if time.monotonic() - refreshed > 30:
                        engine.refresh_catalogs()
                        refreshed = time.monotonic()
                    results = engine.search(text, MODES[msg["mode"]])
                except Exception as exc:
                    print(f"Pesquisa: {exc}", file=sys.stderr)
                    results = []
                deliver(dict(op="results", id=last_id, rows=[row(r, text) for r in results]))
            elif op == "activate" and last_id == msg["id"] and 0 <= msg["index"] < len(results):
                ok, message = engine.activate(results[msg["index"]], msg["secondary"])
                if message == "INTERNAL:open_settings":
                    if not CONFIG_FILE.exists():
                        engine.config.save()
                    engine._open_path(str(CONFIG_FILE))
                elif message in ("INTERNAL:clear_clipboard", "INTERNAL:reindex"):
                    send_ipc_message(daemon_socket_path(), {"cmd": message.split(":")[1]})
                elif not ok:
                    print(message, file=sys.stderr)
            elif op == "history":
                subprocess.run(["busctl", "--user", "call", "org.cutefish.ClipboardHistory",
                                "/ClipboardHistory", "org.cutefish.ClipboardHistory", "toggle"], timeout=3)
    finally:
        server.stop()
        proc.stdin.close()
    return proc.wait()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("uri", nargs="?")
    for flag in ("background", "toggle", "close", "reset-position", "status", "reindex", "bind", "unbind"):
        parser.add_argument("--" + flag, action="store_true")
    args = parser.parse_args()
    if args.bind or args.unbind:
        reply = shortcut(args.unbind)
        print(reply)
        return int(reply["result"] not in ("success", "registered", "absent"))
    if args.status or args.reindex:
        reply = send_ipc_message(daemon_socket_path(), {"cmd": "status" if args.status else "reindex"})
        print(json.dumps(reply, ensure_ascii=False))
        return int(not reply or not reply.get("ok"))
    msg = {"op": "close" if args.close else "toggle"}
    if args.reset_position:
        msg = {"op": "reset"}
    elif args.uri:
        text, mode = parse_spotlight_uri(args.uri)
        msg = {"op": "show", "text": text[:1024], "mode": MODES.index(mode) if mode in MODES else 0}
    path = ui_socket_path()
    if not args.background:
        response = send_ipc_message(path, msg)
        if response is not None:
            return int(not response.get("ok"))
        if args.close:
            return 0
        # Cold starts use the same resident process as XDG autostart. Never
        # inherit the terminal or a shortcut runner's standard streams.
        log_path = path.with_suffix(".log")
        with log_path.open("w") as log:
            resident = subprocess.Popen(
                [sys.executable, "/usr/bin/cutefish-spotlight", "--background"],
                stdin=subprocess.DEVNULL, stdout=log, stderr=log, start_new_session=True)
        for _ in range(120):
            response = send_ipc_message(path, msg)
            if response is not None:
                return int(not response.get("ok"))
            if resident.poll() not in (None, 0):
                break
            time.sleep(.05)
        print(f"Não foi possível iniciar o Spotlight. Consulte {log_path}", file=sys.stderr)
        return 1
    with path.with_suffix(".lock").open("w") as guard:
        try:
            fcntl.flock(guard, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return 0
        try:
            print(shortcut())
        except (OSError, KeyError, ValueError, subprocess.SubprocessError) as exc:
            print(f"Atalho: {exc}", file=sys.stderr)
        subprocess.run(["systemctl", "--user", "start", "--no-block", "cutefish-spotlightd.service"])
        return run_overlay()
