"""Clipboard history store and Wayland/X11 clipboard reader & writer."""

from __future__ import annotations

import hashlib
import os
import shutil
import sqlite3
import subprocess
import time
from dataclasses import dataclass
from pathlib import Path

from .config import CLIPBOARD_DB_FILE, SpotlightConfig


@dataclass
class ClipboardEntry:
    id: int
    content: str
    preview: str
    content_hash: str
    created_at: float
    char_count: int


def read_system_clipboard() -> str | None:
    """Reads current clipboard text via wl-paste (Wayland), xclip, or xsel."""
    is_wayland = bool(os.environ.get("WAYLAND_DISPLAY"))
    cmds: list[list[str]] = []
    if is_wayland and shutil.which("wl-paste"):
        cmds.append(["wl-paste", "--no-newline", "--type", "text"])
    if shutil.which("xclip"):
        cmds.append(["xclip", "-selection", "clipboard", "-o"])
    if shutil.which("xsel"):
        cmds.append(["xsel", "--clipboard", "--output"])
    if shutil.which("pbpaste"):
        cmds.append(["pbpaste"])

    for cmd in cmds:
        try:
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=0.6)
            if proc.returncode == 0 and proc.stdout:
                return proc.stdout
        except Exception:
            continue
    return None


def write_system_clipboard(text: str) -> bool:
    """Writes text to clipboard via wl-copy (Wayland), xclip, xsel, or pbcopy."""
    is_wayland = bool(os.environ.get("WAYLAND_DISPLAY"))
    cmds: list[list[str]] = []
    if is_wayland and shutil.which("wl-copy"):
        cmds.append(["wl-copy"])
    if shutil.which("xclip"):
        cmds.append(["xclip", "-selection", "clipboard"])
    if shutil.which("xsel"):
        cmds.append(["xsel", "--clipboard", "--input"])
    if shutil.which("pbcopy"):
        cmds.append(["pbcopy"])

    for cmd in cmds:
        try:
            proc = subprocess.run(cmd, input=text, text=True, capture_output=True, timeout=1.0)
            if proc.returncode == 0:
                return True
        except Exception:
            continue
    return False


class ClipboardStore:
    def __init__(self, config: SpotlightConfig | None = None, db_path: Path | None = None) -> None:
        self.config = config or SpotlightConfig.load()
        self.db_path = db_path or CLIPBOARD_DB_FILE
        self.db_path.parent.mkdir(parents=True, exist_ok=True)
        self._init_db()

    def _connect(self) -> sqlite3.Connection:
        conn = sqlite3.connect(str(self.db_path), timeout=5.0)
        conn.execute("PRAGMA journal_mode=WAL;")
        return conn

    def _init_db(self) -> None:
        with self._connect() as conn:
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS clipboard_history (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    content TEXT NOT NULL,
                    preview TEXT NOT NULL,
                    content_hash TEXT UNIQUE NOT NULL,
                    created_at REAL NOT NULL,
                    char_count INTEGER NOT NULL
                )
                """
            )
            conn.execute("CREATE INDEX IF NOT EXISTS idx_clip_time ON clipboard_history(created_at DESC);")

    def add_text(self, text: str) -> bool:
        if not self.config.enable_clipboard_history:
            return False
        cleaned = text.strip()
        if not cleaned or len(text) > 100_000:
            return False
        digest = hashlib.sha256(text.encode("utf-8", errors="replace")).hexdigest()
        preview = " ".join(cleaned.splitlines())[:140]
        now = time.time()
        with self._connect() as conn:
            conn.execute(
                """
                INSERT INTO clipboard_history(content, preview, content_hash, created_at, char_count)
                VALUES (?, ?, ?, ?, ?)
                ON CONFLICT(content_hash) DO UPDATE SET created_at = excluded.created_at
                """,
                (text, preview, digest, now, len(text)),
            )
            conn.execute(
                """
                DELETE FROM clipboard_history
                WHERE id NOT IN (
                    SELECT id FROM clipboard_history ORDER BY created_at DESC LIMIT ?
                )
                """,
                (self.config.max_clipboard_items,),
            )
        return True

    def search(self, query: str = "", limit: int = 20) -> list[ClipboardEntry]:
        if not self.config.enable_clipboard_history:
            return []
        q = query.strip()
        try:
            with self._connect() as conn:
                if q:
                    rows = conn.execute(
                        """
                        SELECT id, content, preview, content_hash, created_at, char_count
                        FROM clipboard_history
                        WHERE content LIKE ? COLLATE NOCASE
                        ORDER BY created_at DESC
                        LIMIT ?
                        """,
                        (f"%{q}%", limit),
                    ).fetchall()
                else:
                    rows = conn.execute(
                        """
                        SELECT id, content, preview, content_hash, created_at, char_count
                        FROM clipboard_history
                        ORDER BY created_at DESC
                        LIMIT ?
                        """,
                        (limit,),
                    ).fetchall()
                return [ClipboardEntry(*r) for r in rows]
        except sqlite3.Error:
            return []

    def clear(self) -> None:
        with self._connect() as conn:
            conn.execute("DELETE FROM clipboard_history")
