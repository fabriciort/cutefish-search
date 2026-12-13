"""SQLite FTS5 filesystem indexer + Linux kernel inotify watcher + XDG recent files + plocate fallback."""

from __future__ import annotations

import ctypes
import ctypes.util
import mimetypes
import os
import select
import shutil
import sqlite3
import struct
import subprocess
import sys
import threading
import time
import urllib.parse
import xml.etree.ElementTree as ET
from dataclasses import dataclass
from pathlib import Path

from .config import INDEX_DB_FILE, SpotlightConfig

TEXT_INDEXABLE_EXTS = {
    ".txt", ".md", ".markdown", ".rst", ".org", ".json", ".yaml", ".yml",
    ".toml", ".ini", ".cfg", ".conf", ".csv", ".tsv", ".xml", ".html",
    ".css", ".js", ".ts", ".tsx", ".jsx", ".py", ".sh", ".bash", ".zsh",
    ".c", ".h", ".cpp", ".hpp", ".rs", ".go", ".java", ".kt", ".swift",
    ".sql", ".desktop", ".service", ".log",
}


@dataclass
class FileEntry:
    path: str
    name: str
    parent_dir: str
    is_dir: bool
    ext: str
    size: int
    mtime: float
    mime: str
    snippet: str = ""
    from_recent: bool = False


class FileIndexStore:
    """High-speed SQLite FTS5 file & content index (Linux replacement for macOS mds/mdworker)."""

    def __init__(self, config: SpotlightConfig | None = None, db_path: Path | None = None) -> None:
        self.config = config or SpotlightConfig.load()
        self.db_path = db_path or INDEX_DB_FILE
        self.db_path.parent.mkdir(parents=True, exist_ok=True)
        self._lock = threading.Lock()
        self._indexing = False
        self._indexed_count = 0
        self._init_db()

    def _connect(self) -> sqlite3.Connection:
        conn = sqlite3.connect(str(self.db_path), timeout=10.0)
        conn.execute("PRAGMA journal_mode=WAL;")
        conn.execute("PRAGMA synchronous=NORMAL;")
        return conn

    def _init_db(self) -> None:
        with self._connect() as conn:
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS files (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    path TEXT UNIQUE NOT NULL,
                    name TEXT NOT NULL,
                    parent_dir TEXT NOT NULL,
                    is_dir INTEGER NOT NULL DEFAULT 0,
                    ext TEXT NOT NULL DEFAULT '',
                    size INTEGER NOT NULL DEFAULT 0,
                    mtime REAL NOT NULL DEFAULT 0,
                    mime TEXT NOT NULL DEFAULT '',
                    content TEXT NOT NULL DEFAULT ''
                )
                """
            )
            conn.execute("CREATE INDEX IF NOT EXISTS idx_files_name ON files(name COLLATE NOCASE);")
            conn.execute("CREATE INDEX IF NOT EXISTS idx_files_mtime ON files(mtime DESC);")
            conn.execute(
                """
                CREATE VIRTUAL TABLE IF NOT EXISTS files_fts USING fts5(
                    name,
                    parent_dir,
                    content,
                    content='files',
                    content_rowid='id',
                    tokenize='unicode61 remove_diacritics 2'
                )
                """
            )
            conn.execute(
                """
                CREATE TRIGGER IF NOT EXISTS files_ai AFTER INSERT ON files BEGIN
                    INSERT INTO files_fts(rowid, name, parent_dir, content)
                    VALUES (new.id, new.name, new.parent_dir, new.content);
                END;
                """
            )
            conn.execute(
                """
                CREATE TRIGGER IF NOT EXISTS files_ad AFTER DELETE ON files BEGIN
                    INSERT INTO files_fts(files_fts, rowid, name, parent_dir, content)
                    VALUES ('delete', old.id, old.name, old.parent_dir, old.content);
                END;
                """
            )
            conn.execute(
                """
                CREATE TRIGGER IF NOT EXISTS files_au AFTER UPDATE ON files BEGIN
                    INSERT INTO files_fts(files_fts, rowid, name, parent_dir, content)
                    VALUES ('delete', old.id, old.name, old.parent_dir, old.content);
                    INSERT INTO files_fts(rowid, name, parent_dir, content)
                    VALUES (new.id, new.name, new.parent_dir, new.content);
                END;
                """
            )
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS index_meta (
                    key TEXT PRIMARY KEY,
                    value TEXT NOT NULL
                )
                """
            )

    @property
    def is_indexing(self) -> bool:
        return self._indexing

    def get_stats(self) -> dict[str, object]:
        try:
            with self._connect() as conn:
                total = conn.execute("SELECT COUNT(*) FROM files").fetchone()[0]
                meta = dict(conn.execute("SELECT key, value FROM index_meta").fetchall())
            return {
                "total_files": int(total),
                "indexing": self._indexing or meta.get("status") == "indexing",
                "last_indexed": float(meta.get("last_indexed", "0")),
            }
        except sqlite3.Error:
            return {"total_files": 0, "indexing": self._indexing, "last_indexed": 0.0}

    def _set_meta(self, conn: sqlite3.Connection, key: str, value: str) -> None:
        conn.execute(
            "INSERT INTO index_meta(key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value=excluded.value",
            (key, value),
        )

    def _read_text_snippet(self, path: Path, size: int) -> str:
        if not self.config.index_file_contents:
            return ""
        if path.suffix.lower() not in TEXT_INDEXABLE_EXTS:
            return ""
        if size <= 0 or size > self.config.max_content_file_kb * 1024:
            return ""
        try:
            data = path.read_bytes()[:16384]
            if b"\x00" in data:
                return ""
            return data.decode("utf-8", errors="ignore")
        except OSError:
            return ""

    def upsert_path(self, path: Path) -> bool:
        if self.config.is_path_excluded(path):
            return False
        try:
            st = path.lstat()
        except OSError:
            self.remove_path(str(path))
            return False

        is_dir = int(path.is_dir())
        ext = "" if is_dir else path.suffix.lower()
        mime = "inode/directory" if is_dir else (mimetypes.guess_type(path.name)[0] or "application/octet-stream")
        content = "" if is_dir else self._read_text_snippet(path, st.st_size)

        with self._lock:
            with self._connect() as conn:
                conn.execute(
                    """
                    INSERT INTO files(path, name, parent_dir, is_dir, ext, size, mtime, mime, content)
                    VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
                    ON CONFLICT(path) DO UPDATE SET
                        name=excluded.name,
                        parent_dir=excluded.parent_dir,
                        is_dir=excluded.is_dir,
                        ext=excluded.ext,
                        size=excluded.size,
                        mtime=excluded.mtime,
                        mime=excluded.mime,
                        content=excluded.content
                    """,
                    (str(path), path.name, str(path.parent), is_dir, ext, st.st_size, st.st_mtime, mime, content),
                )
        return True

    def remove_path(self, path_str: str) -> None:
        with self._lock:
            with self._connect() as conn:
                conn.execute("DELETE FROM files WHERE path = ? OR path LIKE ?", (path_str, path_str.rstrip("/") + "/%"))

    def rebuild_index(self, stop_event: threading.Event | None = None) -> int:
        """Full incremental walk of configured directories, updating SQLite FTS5 in batches."""
        self._indexing = True
        count = 0
        seen_paths: set[str] = set()
        batch: list[tuple[object, ...]] = []

        try:
            with self._connect() as conn:
                self._set_meta(conn, "status", "indexing")
                existing: dict[str, float] = dict(conn.execute("SELECT path, mtime FROM files").fetchall())

            def flush_batch() -> None:
                if not batch:
                    return
                with self._lock:
                    with self._connect() as c:
                        c.executemany(
                            """
                            INSERT INTO files(path, name, parent_dir, is_dir, ext, size, mtime, mime, content)
                            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
                            ON CONFLICT(path) DO UPDATE SET
                                name=excluded.name,
                                parent_dir=excluded.parent_dir,
                                is_dir=excluded.is_dir,
                                ext=excluded.ext,
                                size=excluded.size,
                                mtime=excluded.mtime,
                                mime=excluded.mime,
                                content=excluded.content
                            """,
                            batch,
                        )
                batch.clear()

            for root_raw in self.config.indexed_dirs:
                root = Path(os.path.expanduser(root_raw))
                if not root.is_dir():
                    continue
                for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
                    if stop_event and stop_event.is_set():
                        return count
                    # Prune excluded subdirectories in-place
                    dirnames[:] = [
                        d for d in dirnames
                        if not self.config.is_path_excluded(Path(dirpath) / d)
                    ]
                    current_dir = Path(dirpath)
                    if current_dir != root:
                        seen_paths.add(dirpath)
                        try:
                            st = current_dir.lstat()
                            if existing.get(dirpath) != st.st_mtime:
                                batch.append((
                                    dirpath, current_dir.name, str(current_dir.parent),
                                    1, "", 0, st.st_mtime, "inode/directory", "",
                                ))
                            count += 1
                        except OSError:
                            pass

                    for fname in filenames:
                        if count >= self.config.max_indexed_files:
                            break
                        fpath = current_dir / fname
                        if self.config.is_path_excluded(fpath):
                            continue
                        fstr = str(fpath)
                        seen_paths.add(fstr)
                        count += 1
                        try:
                            st = fpath.lstat()
                        except OSError:
                            continue
                        if existing.get(fstr) == st.st_mtime:
                            continue
                        ext = fpath.suffix.lower()
                        mime = mimetypes.guess_type(fname)[0] or "application/octet-stream"
                        content = self._read_text_snippet(fpath, st.st_size)
                        batch.append((fstr, fname, dirpath, 0, ext, st.st_size, st.st_mtime, mime, content))
                        if len(batch) >= 300:
                            flush_batch()
                    if count >= self.config.max_indexed_files:
                        break

            flush_batch()

            # Prune stale deleted entries
            stale = [p for p in existing if p not in seen_paths]
            if stale:
                with self._lock:
                    with self._connect() as conn:
                        for i in range(0, len(stale), 500):
                            chunk = stale[i : i + 500]
                            placeholders = ",".join("?" for _ in chunk)
                            conn.execute(f"DELETE FROM files WHERE path IN ({placeholders})", chunk)

            with self._connect() as conn:
                self._set_meta(conn, "status", "ready")
                self._set_meta(conn, "last_indexed", str(time.time()))
            self._indexed_count = count
            return count
        finally:
            self._indexing = False

    def search(self, query: str, limit: int = 20, dirs_only: bool = False,
               mime_pattern: str = "", names_only: bool = False) -> list[FileEntry]:
        q = query.strip()
        if not q and not (dirs_only or mime_pattern):
            return self.recent_files(limit=limit)

        tokens = [t for t in q.replace('"', " ").replace("'", " ").split() if t]
        if q and not tokens:
            return []

        fts_terms = " AND ".join(f'"{t}"*' for t in tokens[:6])
        like_pat = f"%{q}%"
        results: dict[str, FileEntry] = {}

        try:
            with self._connect() as conn:
                # 1. Exact/substring filename matches first (highest precision)
                dir_filter = "AND is_dir = 1" if dirs_only else ""
                params = ()
                if mime_pattern:
                    dir_filter += " AND mime LIKE ?"
                    params = (mime_pattern,)
                for row in conn.execute(
                    f"""
                    SELECT path, name, parent_dir, is_dir, ext, size, mtime, mime
                    FROM files
                    WHERE name LIKE ? COLLATE NOCASE {dir_filter}
                    ORDER BY
                        CASE WHEN lower(name) = lower(?) THEN 0
                             WHEN lower(name) LIKE lower(?) THEN 1
                             ELSE 2 END,
                        mtime DESC
                    LIMIT ?
                    """,
                    (like_pat, *params, q, f"{q}%", limit),
                ):
                    results[row[0]] = FileEntry(
                        path=row[0], name=row[1], parent_dir=row[2],
                        is_dir=bool(row[3]), ext=row[4], size=row[5],
                        mtime=row[6], mime=row[7],
                    )

                # 2. FTS5 full-text + path search
                if tokens and not names_only and len(results) < limit:
                    try:
                        for row in conn.execute(
                            f"""
                            SELECT f.path, f.name, f.parent_dir, f.is_dir, f.ext, f.size, f.mtime, f.mime,
                                   snippet(files_fts, 2, '[', ']', '…', 12)
                            FROM files_fts
                            JOIN files f ON f.id = files_fts.rowid
                            WHERE files_fts MATCH ? {dir_filter}
                            ORDER BY bm25(files_fts, 10.0, 2.0, 1.0), f.mtime DESC
                            LIMIT ?
                            """,
                            (fts_terms, *params, limit),
                        ):
                            if row[0] not in results:
                                results[row[0]] = FileEntry(
                                    path=row[0], name=row[1], parent_dir=row[2],
                                    is_dir=bool(row[3]), ext=row[4], size=row[5],
                                    mtime=row[6], mime=row[7], snippet=row[8] or "",
                                )
                    except sqlite3.OperationalError:
                        pass
        except sqlite3.Error:
            pass

        # 3. Optional plocate fallback (Debian 13 fast system-wide search)
        if not (mime_pattern or names_only) and self.config.enable_plocate_fallback and len(results) < limit and len(q) >= 3:
            plocate_bin = shutil.which("plocate") or shutil.which("locate")
            if plocate_bin:
                try:
                    proc = subprocess.run(
                        [plocate_bin, "-i", "-l", str(limit), q],
                        capture_output=True,
                        text=True,
                        timeout=0.6,
                    )
                    home_str = str(Path.home())
                    for line in proc.stdout.splitlines():
                        if len(results) >= limit:
                            break
                        if not line.startswith(home_str) or line in results:
                            continue
                        p = Path(line)
                        if self.config.is_path_excluded(p) or not p.exists():
                            continue
                        is_dir = p.is_dir()
                        if dirs_only and not is_dir:
                            continue
                        try:
                            st = p.stat()
                        except OSError:
                            continue
                        results[line] = FileEntry(
                            path=line,
                            name=p.name,
                            parent_dir=str(p.parent),
                            is_dir=is_dir,
                            ext="" if is_dir else p.suffix.lower(),
                            size=0 if is_dir else st.st_size,
                            mtime=st.st_mtime,
                            mime="inode/directory" if is_dir else (mimetypes.guess_type(p.name)[0] or "application/octet-stream"),
                        )
                except Exception:
                    pass

        return list(results.values())[:limit]

    def recent_files(self, limit: int = 12) -> list[FileEntry]:
        """Returns XDG recently-used files first, supplemented by most recently modified indexed files."""
        entries: dict[str, FileEntry] = {}
        xbel = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local" / "share") / "recently-used.xbel"
        if xbel.is_file():
            try:
                tree = ET.parse(xbel)
                bookmarks = tree.getroot().findall("bookmark")
                bookmarks.sort(key=lambda b: b.attrib.get("modified", ""), reverse=True)
                for bm in bookmarks:
                    if len(entries) >= limit:
                        break
                    href = bm.attrib.get("href", "")
                    if not href.startswith("file://"):
                        continue
                    fpath = Path(urllib.parse.unquote(urllib.parse.urlparse(href).path))
                    if not fpath.exists() or self.config.is_path_excluded(fpath):
                        continue
                    try:
                        st = fpath.stat()
                    except OSError:
                        continue
                    is_dir = fpath.is_dir()
                    entries[str(fpath)] = FileEntry(
                        path=str(fpath),
                        name=fpath.name,
                        parent_dir=str(fpath.parent),
                        is_dir=is_dir,
                        ext="" if is_dir else fpath.suffix.lower(),
                        size=0 if is_dir else st.st_size,
                        mtime=st.st_mtime,
                        mime="inode/directory" if is_dir else (mimetypes.guess_type(fpath.name)[0] or "application/octet-stream"),
                        from_recent=True,
                    )
            except Exception:
                pass

        if len(entries) < limit:
            try:
                with self._connect() as conn:
                    for row in conn.execute(
                        """
                        SELECT path, name, parent_dir, is_dir, ext, size, mtime, mime
                        FROM files
                        WHERE is_dir = 0
                        ORDER BY mtime DESC
                        LIMIT ?
                        """,
                        (limit,),
                    ):
                        if row[0] not in entries and Path(row[0]).exists():
                            entries[row[0]] = FileEntry(
                                path=row[0], name=row[1], parent_dir=row[2],
                                is_dir=bool(row[3]), ext=row[4], size=row[5],
                                mtime=row[6], mime=row[7],
                            )
            except sqlite3.Error:
                pass

        return list(entries.values())[:limit]


class LinuxInotifyWatcher:
    """Zero-dependency Linux kernel inotify watcher via ctypes libc for real-time index updates."""

    IN_MODIFY = 0x00000002
    IN_CLOSE_WRITE = 0x00000008
    IN_MOVED_FROM = 0x00000040
    IN_MOVED_TO = 0x00000080
    IN_CREATE = 0x00000100
    IN_DELETE = 0x00000200
    IN_ISDIR = 0x40000000
    IN_NONBLOCK = 0x00000800
    IN_CLOEXEC = 0x00080000

    WATCH_MASK = IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO | IN_CREATE | IN_DELETE

    def __init__(self, store: FileIndexStore, max_watches: int = 2048) -> None:
        self.store = store
        self.max_watches = max_watches
        self._fd = -1
        self._libc = None
        self._wd_to_path: dict[int, Path] = {}
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None

    def start(self) -> bool:
        if not sys.platform.startswith("linux"):
            return False
        libc_name = ctypes.util.find_library("c") or "libc.so.6"
        try:
            self._libc = ctypes.CDLL(libc_name, use_errno=True)
            self._fd = self._libc.inotify_init1(self.IN_NONBLOCK | self.IN_CLOEXEC)
        except Exception:
            return False
        if self._fd < 0:
            return False

        self._register_roots()
        self._thread = threading.Thread(target=self._loop, name="spotlight-inotify", daemon=True)
        self._thread.start()
        return True

    def stop(self) -> None:
        self._stop.set()
        if self._fd >= 0:
            try:
                os.close(self._fd)
            except OSError:
                pass
            self._fd = -1

    def _add_watch(self, directory: Path) -> None:
        if self._fd < 0 or self._libc is None or len(self._wd_to_path) >= self.max_watches:
            return
        if self.store.config.is_path_excluded(directory):
            return
        wd = self._libc.inotify_add_watch(self._fd, os.fsencode(str(directory)), self.WATCH_MASK)
        if wd >= 0:
            self._wd_to_path[wd] = directory

    def _register_roots(self) -> None:
        for root_raw in self.store.config.indexed_dirs:
            root = Path(os.path.expanduser(root_raw))
            if not root.is_dir():
                continue
            self._add_watch(root)
            for dirpath, dirnames, _ in os.walk(root, followlinks=False):
                dirnames[:] = [
                    d for d in dirnames
                    if not self.store.config.is_path_excluded(Path(dirpath) / d)
                ]
                for d in dirnames:
                    self._add_watch(Path(dirpath) / d)
                    if len(self._wd_to_path) >= self.max_watches:
                        return

    def _loop(self) -> None:
        header_fmt = "iIII"
        header_size = struct.calcsize(header_fmt)
        while not self._stop.is_set() and self._fd >= 0:
            try:
                rlist, _, _ = select.select([self._fd], [], [], 1.0)
            except (OSError, ValueError):
                break
            if not rlist:
                continue
            try:
                buf = os.read(self._fd, 16384)
            except OSError:
                continue
            offset = 0
            while offset + header_size <= len(buf):
                wd, mask, _cookie, name_len = struct.unpack_from(header_fmt, buf, offset)
                offset += header_size
                raw_name = buf[offset : offset + name_len].rstrip(b"\x00")
                offset += name_len
                parent = self._wd_to_path.get(wd)
                if not parent or not raw_name:
                    continue
                target = parent / os.fsdecode(raw_name)
                if mask & (self.IN_DELETE | self.IN_MOVED_FROM):
                    self.store.remove_path(str(target))
                elif mask & (self.IN_CREATE | self.IN_CLOSE_WRITE | self.IN_MOVED_TO):
                    if mask & self.IN_ISDIR:
                        self._add_watch(target)
                    self.store.upsert_path(target)
