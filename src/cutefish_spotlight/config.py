"""Configuration, XDG paths, privacy exclusions, search history, and frecency store."""

from __future__ import annotations

import json
import os
import sqlite3
import time
from dataclasses import dataclass, field, asdict
from pathlib import Path
from typing import Any


def xdg_config_home() -> Path:
    return Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")


def xdg_data_home() -> Path:
    return Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local" / "share")


def xdg_cache_home() -> Path:
    return Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache")


def xdg_runtime_dir() -> Path:
    env_dir = os.environ.get("XDG_RUNTIME_DIR")
    if env_dir and Path(env_dir).is_dir():
        return Path(env_dir)
    fallback = Path(f"/tmp/cutefish-spotlight-{os.getuid()}")
    fallback.mkdir(parents=True, exist_ok=True, mode=0o700)
    return fallback


CONFIG_DIR = xdg_config_home() / "cutefish-spotlight"
DATA_DIR = xdg_data_home() / "cutefish-spotlight"
CACHE_DIR = xdg_cache_home() / "cutefish-spotlight"
CONFIG_FILE = CONFIG_DIR / "config.json"
ACTIONS_FILE = CONFIG_DIR / "actions.json"
INDEX_DB_FILE = DATA_DIR / "index.db"
CLIPBOARD_DB_FILE = DATA_DIR / "clipboard.db"
STATE_DB_FILE = DATA_DIR / "state.db"


DEFAULT_EXCLUDED_DIRS = [
    ".git",
    ".hg",
    ".svn",
    "node_modules",
    "__pycache__",
    ".venv",
    "venv",
    ".cache",
    ".local",
    ".config",
    ".npm",
    ".cargo",
    ".gradle",
    ".mozilla",
    ".minecraft",
    "plugins",
    "logs",
    "crash-reports",
    "target/debug",
    "target/release",
    ".snapshots",
]

DEFAULT_EXCLUDED_EXTENSIONS = [
    ".o",
    ".pyc",
    ".pyo",
    ".so",
    ".a",
    ".class",
    ".tmp",
    ".swp",
    ".lock",
    ".db",
    ".db-wal",
    ".db-shm",
    ".sqlite",
    ".sqlite-wal",
    ".sqlite-shm",
    ".wal",
    ".shm",
    ".journal",
    ".jar",
    ".dat",
    ".mca",
    ".pak",
    ".log",
]


@dataclass
class SpotlightConfig:
    theme: str = "auto"  # "auto" | "dark" | "light"
    surface_effect: str = "glass"  # "glass" (Cutefish Liquid Glass) | "blur" | "solid"
    language: str = "auto"  # "auto" | "pt" | "en"
    indexed_dirs: list[str] = field(default_factory=lambda: [str(Path.home())])
    excluded_dirs: list[str] = field(default_factory=lambda: list(DEFAULT_EXCLUDED_DIRS))
    excluded_paths: list[str] = field(default_factory=list)
    excluded_extensions: list[str] = field(default_factory=lambda: list(DEFAULT_EXCLUDED_EXTENSIONS))
    index_hidden_files: bool = False
    index_file_contents: bool = True
    max_content_file_kb: int = 256
    max_indexed_files: int = 120000
    enable_plocate_fallback: bool = True
    enable_clipboard_history: bool = True
    max_clipboard_items: int = 200
    enable_web_search: bool = True
    web_search_url: str = "https://duckduckgo.com/?q={query}"
    enable_dictionary_online: bool = True
    enable_reef_apps: bool = True
    apps_view_mode: str = "grid"  # "grid" | "list"
    show_preview_pane: bool = False
    window_width: int = 680
    window_height: int = 62
    max_results_per_category: int = 6

    @classmethod
    def load(cls, path: Path | None = None) -> "SpotlightConfig":
        cfg_path = path or CONFIG_FILE
        cfg = cls()
        if cfg_path.exists():
            try:
                raw = json.loads(cfg_path.read_text(encoding="utf-8"))
                if isinstance(raw, dict):
                    valid_fields = {f.name for f in cls.__dataclass_fields__.values()}
                    for key, value in raw.items():
                        if key in valid_fields:
                            setattr(cfg, key, value)
            except Exception:
                pass
        return cfg

    def save(self, path: Path | None = None) -> None:
        cfg_path = path or CONFIG_FILE
        cfg_path.parent.mkdir(parents=True, exist_ok=True)
        cfg_path.write_text(json.dumps(asdict(self), indent=2, ensure_ascii=False) + "\n", encoding="utf-8")

    def is_path_excluded(self, path: str | Path) -> bool:
        p = Path(path)
        parts = p.parts
        for part in parts:
            if not self.index_hidden_files and part.startswith(".") and part not in (".", ".."):
                return True
            if part in self.excluded_dirs:
                return True
        path_str = str(p)
        for ex in self.excluded_dirs:
            if "/" in ex and (f"/{ex}/" in path_str or path_str.endswith(f"/{ex}")):
                return True
        for ex_path in self.excluded_paths:
            expanded = os.path.expanduser(ex_path)
            if path_str == expanded or path_str.startswith(expanded.rstrip("/") + "/"):
                return True
        if p.suffix.lower() in self.excluded_extensions:
            return True
        return False


class UsageStateStore:
    """Persists search history and frecency (frequency + recency) boosts."""

    def __init__(self, db_path: Path | None = None) -> None:
        self.db_path = db_path or STATE_DB_FILE
        self.db_path.parent.mkdir(parents=True, exist_ok=True)
        self._init_db()

    def _connect(self) -> sqlite3.Connection:
        conn = sqlite3.connect(str(self.db_path), timeout=5.0)
        conn.execute("PRAGMA journal_mode=WAL;")
        return conn

    def _init_db(self) -> None:
        with self._connect() as conn:
            conn.execute("CREATE TABLE IF NOT EXISTS quick_keys (action TEXT PRIMARY KEY, alias TEXT UNIQUE)")
            conn.execute("""
                CREATE TABLE IF NOT EXISTS app_periods (
                    item_id TEXT NOT NULL, period INTEGER NOT NULL,
                    uses INTEGER NOT NULL, last_used REAL NOT NULL,
                    PRIMARY KEY (item_id, period)
                )
            """)
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS frecency (
                    item_id TEXT PRIMARY KEY,
                    category TEXT NOT NULL,
                    use_count INTEGER NOT NULL DEFAULT 0,
                    last_used REAL NOT NULL DEFAULT 0
                )
                """
            )
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS search_history (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    query TEXT UNIQUE NOT NULL,
                    last_used REAL NOT NULL
                )
                """
            )

    def quick_keys(self) -> dict[str, str]:
        with self._connect() as conn:
            return dict(conn.execute("SELECT action, alias FROM quick_keys"))

    def assign_key(self, action: str, alias: str) -> None:
        alias = alias.strip().lower()
        if alias and not (alias.isalpha() and alias.isascii() and len(alias) <= 8):
            raise ValueError("Use de 1 a 8 letras (a–z)")
        with self._connect() as conn:
            if not alias:
                conn.execute("DELETE FROM quick_keys WHERE action=?", (action,))
            else:
                try:
                    conn.execute("INSERT INTO quick_keys VALUES (?,?) ON CONFLICT(action) "
                                 "DO UPDATE SET alias=excluded.alias", (action, alias))
                except sqlite3.IntegrityError:
                    raise ValueError("Atalho já atribuído a outra ação") from None

    def record_use(self, item_id: str, category: str) -> None:
        now = time.time()
        with self._connect() as conn:
            if item_id.startswith("app:"):
                conn.execute("""
                    INSERT INTO app_periods VALUES (?, ?, 1, ?)
                    ON CONFLICT(item_id, period) DO UPDATE SET
                        uses = min(uses + 1, 20), last_used = excluded.last_used
                """, (item_id, time.localtime(now).tm_hour // 6, now))
            conn.execute(
                """
                INSERT INTO frecency(item_id, category, use_count, last_used)
                VALUES (?, ?, 1, ?)
                ON CONFLICT(item_id) DO UPDATE SET
                    use_count = use_count + 1,
                    last_used = excluded.last_used
                """,
                (item_id, category, now),
            )

    def get_frecency_scores(self, contextual: bool = False) -> dict[str, float]:
        now = time.time()
        scores: dict[str, float] = {}
        try:
            with self._connect() as conn:
                for item_id, use_count, last_used in conn.execute(
                    "SELECT item_id, use_count, last_used FROM frecency"
                ):
                    age_hours = max(0.1, (now - float(last_used)) / 3600.0)
                    recency_weight = 1.0 / (1.0 + age_hours / 48.0)
                    scores[item_id] = min(40.0, (use_count * 4.0) * (0.5 + recency_weight))
                if contextual:
                    period = time.localtime(now).tm_hour // 6
                    for item_id, uses, last_used in conn.execute(
                        "SELECT item_id, uses, last_used FROM app_periods WHERE period=?", (period,)
                    ):
                        age_days = max(0, now-last_used) / 86400
                        scores[item_id] = scores.get(item_id, 0) + min(12, uses*2) / (1+age_days/14)
        except sqlite3.Error:
            pass
        return scores

    def record_query(self, query: str) -> None:
        q = query.strip()
        if len(q) < 2:
            return
        now = time.time()
        with self._connect() as conn:
            conn.execute(
                """
                INSERT INTO search_history(query, last_used)
                VALUES (?, ?)
                ON CONFLICT(query) DO UPDATE SET last_used = excluded.last_used
                """,
                (q, now),
            )
            conn.execute(
                """
                DELETE FROM search_history
                WHERE id NOT IN (
                    SELECT id FROM search_history ORDER BY last_used DESC LIMIT 50
                )
                """
            )

    def get_recent_queries(self, limit: int = 20) -> list[str]:
        try:
            with self._connect() as conn:
                rows = conn.execute(
                    "SELECT query FROM search_history ORDER BY last_used DESC LIMIT ?",
                    (limit,),
                ).fetchall()
                return [r[0] for r in rows]
        except sqlite3.Error:
            return []


def load_custom_actions(path: Path | None = None) -> list[dict[str, Any]]:
    actions_path = path or ACTIONS_FILE
    if not actions_path.exists():
        return []
    try:
        data = json.loads(actions_path.read_text(encoding="utf-8"))
        if isinstance(data, list):
            return [a for a in data if isinstance(a, dict) and a.get("name") and a.get("command")]
    except Exception:
        pass
    return []
