"""Session controller. Only the native toolkit process handles Wayland and drawing."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import threading
import time
from urllib.parse import quote, urlencode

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
    if result.kind == "app":
        data["path"] = result.payload["app"]["desktop_path"]
    elif result.kind == "action":
        data["action"] = True
        data["alias"] = result.payload["alias"]
        data["compose"] = result.item_id == "action:mail"
        data["argument"] = result.payload.get("argument", "")
    elif result.kind == "filter":
        data["prefix"] = result.payload["prefix"]
    elif result.kind in ("file", "folder"):
        path = Path(result.payload["path"]).absolute()
        data.update(path=str(path), uri=path.as_uri())
    elif result.kind in ("url", "web"):
        data["url"] = result.payload["url"]
    elif result.kind in ("conversion", "calc"):
        data["copy"] = str(result.payload["raw_value"])
    elif result.kind == "clipboard":
        data["copy"] = result.payload["content"]
    elif result.kind == "dictionary":
        data["copy"] = result.payload["definition"]
    return data


def preview(result):
    """Read a bounded excerpt only when the user requests a preview."""
    if result.kind != "file":
        return {"body": row(result, "").get("copy", result.subtitle)[:2000]}
    path = Path(result.payload["path"])
    try:
        info = path.lstat()
        if not stat.S_ISREG(info.st_mode):
            return {"body": str(path)}
        mime = result.payload.get("mime") or "application/octet-stream"
        details = f"{mime}  ·  {info.st_size:,} bytes\n{path}"
        if mime in ("image/png", "image/jpeg", "image/webp", "image/gif", "image/bmp"):
            return {"image": str(path), "body": details}
        if mime.startswith("text/") or path.suffix.lower() in {".json", ".md", ".yaml", ".toml"}:
            fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW)
            with os.fdopen(fd, "rb") as stream:
                if stat.S_ISREG(os.fstat(fd).st_mode):
                    text = stream.read(4096).decode("utf-8", errors="replace")
                    if text and "\x00" not in text:
                        return {"body": text[:2000]}
        return {"body": details}
    except OSError:
        return {"body": "Arquivo indisponível"}


def mail_uri(address, subject, body):
    address = address.strip()
    if address.count("@") != 1 or not all(address.split("@")) or any(c.isspace() for c in address):
        raise ValueError("Informe um endereço de e-mail")
    params = urlencode({"subject": " ".join(subject.splitlines()), "body": body}, quote_via=quote)
    return "mailto:" + quote(address, safe="@") + "?" + params


def run_overlay():
    from .apps import browse_sections
    from .engine import SpotlightEngine, contextual_filters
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
                    source = msg.get("filter") or MODES[msg["mode"]]
                    results = engine.search(text, source)
                except Exception as exc:
                    print(f"Pesquisa: {exc}", file=sys.stderr)
                    results = []
                response = dict(op="results", id=last_id, rows=[row(r, text) for r in results])
                if not text and msg["mode"] == 1:
                    response["sections"] = browse_sections(results)
                elif text and not msg.get("filter"):
                    has_scope = text.lower().startswith(("kind:", "tipo:", "nome:", "name:", "title:", "título:"))
                    response["filters"] = [] if has_scope or msg["mode"] else contextual_filters(results)
                    response["answer"] = bool(results and results[0].kind in ("calc", "conversion"))
                deliver(response)
            elif op in ("assign", "compose") and last_id == msg["id"] and 0 <= msg["index"] < len(results):
                item = results[msg["index"]]
                error = ""
                try:
                    if op == "assign" and item.kind == "action":
                        engine.usage_store.assign_key(item.item_id, msg["alias"])
                        engine.quick_keys = engine.usage_store.quick_keys()
                    elif op == "compose" and item.item_id == "action:mail":
                        ok, detail = engine._open_path(mail_uri(msg["address"], msg["subject"], msg["body"]))
                        if not ok:
                            error = detail
                    else:
                        error = "Ação indisponível"
                except Exception as exc:
                    error = str(exc)
                deliver(dict(op="form", id=last_id, error=error))
            elif op == "preview" and last_id == msg["id"] and 0 <= msg["index"] < len(results):
                deliver({**msg, **preview(results[msg["index"]])})
            elif op == "activate" and last_id == msg["id"] and 0 <= msg["index"] < len(results):
                ok, message = engine.activate(results[msg["index"]], msg["secondary"])
                if ok and not msg["secondary"]:
                    engine.remember_choice(text, results[msg["index"]])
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
