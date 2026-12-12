"""Low-latency Unix domain socket IPC for instant UI toggling and daemon commands."""

from __future__ import annotations

import json
import os
import socket
import threading
import urllib.parse
from pathlib import Path
from typing import Any, Callable

from .config import xdg_runtime_dir


def ui_socket_path() -> Path:
    return xdg_runtime_dir() / "cutefish-spotlight-ui.sock"


def daemon_socket_path() -> Path:
    return xdg_runtime_dir() / "cutefish-spotlight-daemon.sock"


def send_ipc_message(sock_path: Path, payload: dict[str, Any], timeout: float = 0.8) -> dict[str, Any] | None:
    if not sock_path.exists():
        return None
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as client:
            client.settimeout(timeout)
            client.connect(str(sock_path))
            client.sendall((json.dumps(payload) + "\n").encode("utf-8"))
            client.shutdown(socket.SHUT_WR)
            chunks: list[bytes] = []
            while True:
                data = client.recv(8192)
                if not data:
                    break
                chunks.append(data)
        raw = b"".join(chunks).decode("utf-8", errors="replace").strip()
        if raw:
            return json.loads(raw)
        return {"ok": True}
    except Exception:
        return None


class UnixIpcServer:
    """Threaded newline-delimited JSON server over AF_UNIX."""

    def __init__(self, sock_path: Path, handler: Callable[[dict[str, Any]], dict[str, Any]]) -> None:
        self.sock_path = sock_path
        self.handler = handler
        self._stop = threading.Event()
        self._sock: socket.socket | None = None
        self._thread: threading.Thread | None = None

    def start(self) -> None:
        if self.sock_path.exists():
            try:
                self.sock_path.unlink()
            except OSError:
                pass
        self.sock_path.parent.mkdir(parents=True, exist_ok=True)
        self._sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self._sock.bind(str(self.sock_path))
        os.chmod(self.sock_path, 0o600)
        self._sock.listen(16)
        self._sock.settimeout(0.5)
        self._thread = threading.Thread(target=self._serve, name=f"ipc-{self.sock_path.name}", daemon=True)
        self._thread.start()

    def _serve(self) -> None:
        assert self._sock is not None
        while not self._stop.is_set():
            try:
                conn, _ = self._sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            with conn:
                try:
                    conn.settimeout(1.5)
                    data = b""
                    while not data.endswith(b"\n"):
                        chunk = conn.recv(4096)
                        if not chunk:
                            break
                        data += chunk
                    req = json.loads(data.decode("utf-8", errors="replace").strip() or "{}")
                    resp = self.handler(req)
                except Exception as exc:
                    resp = {"ok": False, "error": str(exc)}
                try:
                    conn.sendall((json.dumps(resp) + "\n").encode("utf-8"))
                except OSError:
                    pass

    def stop(self) -> None:
        self._stop.set()
        if self._sock:
            try:
                self._sock.close()
            except OSError:
                pass
            self._sock = None
        if self.sock_path.exists():
            try:
                self.sock_path.unlink()
            except OSError:
                pass


def parse_spotlight_uri(uri: str) -> tuple[str, str]:
    """Parses `spotlight://search?q=foo&mode=files` into (query, mode)."""
    parsed = urllib.parse.urlparse(uri)
    params = urllib.parse.parse_qs(parsed.query)
    q = (params.get("q") or params.get("query") or [""])[0]
    mode = (params.get("mode") or [parsed.netloc if parsed.netloc in {"apps", "files", "actions", "clipboard"} else "all"])[0]
    if not q and parsed.path and parsed.path != "/":
        q = urllib.parse.unquote(parsed.path.lstrip("/"))
    return q, mode
