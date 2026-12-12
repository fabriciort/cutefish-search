"""Background indexing & clipboard daemon (`cutefish-spotlightd`), Linux equivalent of macOS mds/mdworker."""

from __future__ import annotations

import argparse
import signal
import sys
import threading
import time
from typing import Any

from .clipboard_store import ClipboardStore, read_system_clipboard
from .config import SpotlightConfig
from .indexer import FileIndexStore, LinuxInotifyWatcher
from .ipc import UnixIpcServer, daemon_socket_path


class SpotlightDaemon:
    def __init__(self, config: SpotlightConfig | None = None) -> None:
        self.config = config or SpotlightConfig.load()
        self.index_store = FileIndexStore(self.config)
        self.clipboard_store = ClipboardStore(self.config)
        self.watcher = LinuxInotifyWatcher(self.index_store)
        self._stop = threading.Event()
        self._reindex_lock = threading.Lock()
        self._last_clip: str | None = None
        self._ipc = UnixIpcServer(daemon_socket_path(), self._handle_ipc)

    def _handle_ipc(self, req: dict[str, Any]) -> dict[str, Any]:
        cmd = req.get("cmd", "status")
        if cmd == "ping":
            return {"ok": True, "service": "cutefish-spotlightd"}
        if cmd == "status":
            return {"ok": True, "stats": self.index_store.get_stats()}
        if cmd == "reindex":
            threading.Thread(target=self._run_reindex, daemon=True).start()
            return {"ok": True, "started": True}
        if cmd == "clear_clipboard":
            self.clipboard_store.clear()
            self._last_clip = None
            return {"ok": True}
        return {"ok": False, "error": f"Unknown command: {cmd}"}

    def _run_reindex(self) -> None:
        if not self._reindex_lock.acquire(blocking=False):
            return
        try:
            self.config = SpotlightConfig.load()
            self.index_store.config = self.config
            self.index_store.rebuild_index(stop_event=self._stop)
        finally:
            self._reindex_lock.release()

    def _clipboard_loop(self) -> None:
        while not self._stop.is_set():
            if self.config.enable_clipboard_history:
                text = read_system_clipboard()
                if text and text != self._last_clip:
                    self._last_clip = text
                    self.clipboard_store.add_text(text)
            self._stop.wait(1.2)

    def _periodic_reindex_loop(self) -> None:
        # Initial index right after startup
        self._run_reindex()
        # Refresh every 30 minutes to catch anything missed outside inotify watch limits
        while not self._stop.wait(1800.0):
            self._run_reindex()

    def run(self) -> None:
        self._ipc.start()
        self.watcher.start()
        threading.Thread(target=self._periodic_reindex_loop, name="spotlight-indexer", daemon=True).start()
        threading.Thread(target=self._clipboard_loop, name="spotlight-clipboard", daemon=True).start()

        def _on_signal(_signum: int, _frame: Any) -> None:
            self._stop.set()

        signal.signal(signal.SIGINT, _on_signal)
        signal.signal(signal.SIGTERM, _on_signal)

        while not self._stop.is_set():
            time.sleep(0.5)

        self.watcher.stop()
        self._ipc.stop()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="cutefish-spotlightd", description="Cutefish Spotlight indexing & clipboard daemon")
    parser.add_argument("--once", action="store_true", help="Run one full index rebuild and exit")
    args = parser.parse_args(argv)

    if args.once:
        cfg = SpotlightConfig.load()
        store = FileIndexStore(cfg)
        count = store.rebuild_index()
        print(f"Indexed {count} entries into {store.db_path}")
        return 0

    daemon = SpotlightDaemon()
    daemon.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
