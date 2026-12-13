"""FreeDesktop (.desktop), Flatpak, Snap, and Cutefish Reef (.app) application discovery & launcher."""

from __future__ import annotations

import configparser
import os
import plistlib
import re
import shlex
import shutil
import subprocess
from dataclasses import dataclass, field
from pathlib import Path


APP_SECTIONS = (
    ("Produtividade", {"Office", "Calendar", "Database", "TextEditor", "ProjectManagement"}),
    ("Criatividade", {"Graphics", "Photography", "AudioVideoEditing", "Publishing"}),
    ("Informação e leitura", {"News", "Viewer", "Literature", "Dictionary"}),
    ("Comunicação", {"Email", "InstantMessaging", "Chat", "Telephony", "VideoConference"}),
    ("Internet", {"Network", "WebBrowser", "FileTransfer"}),
    ("Música e vídeo", {"AudioVideo", "Audio", "Video", "Player"}),
    ("Desenvolvimento", {"Development", "IDE", "Debugger"}),
    ("Educação", {"Education", "Science"}),
    ("Jogos", {"Game"}),
    ("Sistema", {"System", "Settings", "Monitor"}),
    ("Utilitários", {"Utility", "Accessories"}),
)


def browse_sections(results):
    """Return indices into the original, usage-ranked catalog, not duplicate apps."""
    buckets = {}
    for index, result in enumerate(results):
        categories = result.payload["app"]["categories"]
        section = next((name for name, tags in APP_SECTIONS if not tags.isdisjoint(categories)), "Outros")
        buckets.setdefault(section, []).append(index)
    sections = []
    if len(results) > 5:
        sections.append(dict(title="Sugestões", items=list(range(min(15, len(results))))))
    for title in [name for name, _ in APP_SECTIONS] + ["Outros"]:
        if title in buckets:
            sections.append(dict(title=title, items=buckets[title]))
    return sections


@dataclass
class AppEntry:
    app_id: str
    name: str
    generic_name: str
    comment: str
    exec_cmd: str
    icon: str
    desktop_path: str
    categories: list[str] = field(default_factory=list)
    keywords: list[str] = field(default_factory=list)
    terminal: bool = False
    is_settings: bool = False
    source: str = "xdg"  # "xdg" | "flatpak" | "snap" | "reef"
    mime_types: list[str] = field(default_factory=list)

    @property
    def searchable_text(self) -> str:
        return " ".join(
            [self.name, self.generic_name, self.comment, *self.keywords, *self.categories]
        ).lower()


_FIELD_CODE_RE = re.compile(r"%[fFuUdDnNickvm]")


def _app_dirs() -> list[tuple[Path, str]]:
    dirs: list[tuple[Path, str]] = []
    xdg_data_dirs = os.environ.get("XDG_DATA_DIRS", "/usr/local/share:/usr/share").split(":")
    for d in xdg_data_dirs:
        if d:
            dirs.append((Path(d) / "applications", "xdg"))
    xdg_data_home = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local" / "share")
    dirs.append((xdg_data_home / "applications", "xdg"))
    dirs.append((Path("/var/lib/flatpak/exports/share/applications"), "flatpak"))
    dirs.append((xdg_data_home / "flatpak/exports/share/applications", "flatpak"))
    dirs.append((Path("/var/lib/snapd/desktop/applications"), "snap"))
    return dirs


def _reef_bundle_dirs() -> list[Path]:
    return [
        Path.home() / "Applications",
        Path("/Applications"),
        Path("/opt/reef/Applications"),
    ]


def _parse_desktop_file(path: Path, source: str) -> AppEntry | None:
    parser = configparser.RawConfigParser(interpolation=None, strict=False)
    try:
        parser.read(path, encoding="utf-8")
    except Exception:
        return None
    if not parser.has_section("Desktop Entry"):
        return None
    sec = parser["Desktop Entry"]
    if sec.get("Type", "").strip() != "Application":
        return None
    if sec.get("NoDisplay", "false").strip().lower() == "true":
        return None
    if sec.get("Hidden", "false").strip().lower() == "true":
        return None

    # Prefer localized Portuguese or system locale name when present
    lang = (os.environ.get("LANG") or "en").split(".")[0]
    short_lang = lang.split("_")[0]
    name = (
        sec.get(f"Name[{lang}]")
        or sec.get(f"Name[{short_lang}]")
        or sec.get("Name")
        or path.stem
    ).strip()
    generic_name = (
        sec.get(f"GenericName[{lang}]")
        or sec.get(f"GenericName[{short_lang}]")
        or sec.get("GenericName", "")
    ).strip()
    comment = (
        sec.get(f"Comment[{lang}]")
        or sec.get(f"Comment[{short_lang}]")
        or sec.get("Comment", "")
    ).strip()
    exec_cmd = sec.get("Exec", "").strip()
    if not exec_cmd:
        return None
    icon = sec.get("Icon", "").strip()
    categories = [c.strip() for c in sec.get("Categories", "").split(";") if c.strip()]
    keywords_raw = (
        sec.get(f"Keywords[{lang}]")
        or sec.get(f"Keywords[{short_lang}]")
        or sec.get("Keywords", "")
    )
    keywords = [k.strip() for k in keywords_raw.split(";") if k.strip()]
    terminal = sec.get("Terminal", "false").strip().lower() == "true"
    is_settings = "Settings" in categories or "System" in categories and "settings" in name.lower()

    # Detect Reef-wrapped macOS apps registered as .desktop
    detected_source = source
    if "reef" in exec_cmd.lower() or path.name.lower().startswith("reef-"):
        detected_source = "reef"

    return AppEntry(
        app_id=path.name,
        name=name,
        generic_name=generic_name,
        comment=comment,
        exec_cmd=exec_cmd,
        icon=icon,
        desktop_path=str(path),
        categories=categories,
        keywords=keywords,
        terminal=terminal,
        is_settings=is_settings,
        source=detected_source,
        mime_types=[mime for mime in sec.get("MimeType", "").split(";") if mime],
    )


def _discover_reef_bundles() -> list[AppEntry]:
    entries: list[AppEntry] = []
    reef_bin = shutil.which("reef") or shutil.which("reef-run")
    for base in _reef_bundle_dirs():
        if not base.is_dir():
            continue
        try:
            for bundle in base.iterdir():
                if not bundle.name.endswith(".app") or not bundle.is_dir():
                    continue
                plist_path = bundle / "Contents" / "Info.plist"
                if not plist_path.is_file():
                    continue
                try:
                    with plist_path.open("rb") as fh:
                        info = plistlib.load(fh)
                except Exception:
                    continue
                name = str(info.get("CFBundleDisplayName") or info.get("CFBundleName") or bundle.stem)
                bundle_id = str(info.get("CFBundleIdentifier") or bundle.name)
                version = str(info.get("CFBundleShortVersionString") or "")
                exec_cmd = f"{reef_bin} {shlex.quote(str(bundle))}" if reef_bin else f"xdg-open {shlex.quote(str(bundle))}"
                entries.append(
                    AppEntry(
                        app_id=f"reef:{bundle_id}",
                        name=name,
                        generic_name="macOS App (Reef)",
                        comment=f"Versão {version} • {bundle}" if version else str(bundle),
                        exec_cmd=exec_cmd,
                        icon="application-x-executable",
                        desktop_path=str(bundle),
                        categories=["Reef", "macOS"],
                        keywords=["mac", "macos", "reef", bundle.stem],
                        source="reef",
                    )
                )
        except OSError:
            continue
    return entries


def discover_applications(include_reef: bool = True) -> list[AppEntry]:
    by_id: dict[str, AppEntry] = {}
    for directory, source in _app_dirs():
        if not directory.is_dir():
            continue
        try:
            for entry in directory.rglob("*.desktop"):
                app = _parse_desktop_file(entry, source)
                if app:
                    # User-local .desktop overrides system one with the same filename
                    by_id[app.app_id] = app
        except OSError:
            continue

    if include_reef:
        for reef_app in _discover_reef_bundles():
            if reef_app.app_id not in by_id:
                by_id[reef_app.app_id] = reef_app

    return sorted(by_id.values(), key=lambda a: a.name.lower())


def launch_application(app: AppEntry) -> bool:
    """Launch a discovered application cleanly detached from Spotlight."""
    # Prefer gio launch for standard .desktop files on Debian 13
    if app.desktop_path.endswith(".desktop") and shutil.which("gio"):
        try:
            subprocess.Popen(
                ["gio", "launch", app.desktop_path],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
            return True
        except Exception:
            pass

    cleaned = _FIELD_CODE_RE.sub("", app.exec_cmd).strip()
    if not cleaned:
        return False
    try:
        argv = shlex.split(cleaned)
    except ValueError:
        argv = cleaned.split()

    if app.terminal:
        for term in ("cutefish-terminal", "x-terminal-emulator", "kgx", "gnome-terminal", "konsole", "kitty", "alacritty", "xterm"):
            term_path = shutil.which(term)
            if term_path:
                argv = [term_path, "-e", *argv]
                break

    try:
        subprocess.Popen(
            argv,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            start_new_session=True,
        )
        return True
    except Exception:
        return False
