"""Unified Spotlight search engine: fuzzy scoring, frecency ranking, and category grouping."""

from __future__ import annotations

import os
import shutil
import subprocess
import urllib.parse
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from .actions import ActionItem, execute_action, get_actions
from .apps import AppEntry, discover_applications, launch_application
from .calculator import evaluate_conversion, evaluate_math
from .clipboard_store import ClipboardStore, write_system_clipboard
from .config import SpotlightConfig, UsageStateStore
from .dictionary import is_direct_url, lookup_word, parse_define_query
from .indexer import FileIndexStore

FILTERS = {
    "pdf": ("PDF", "application/pdf", ("pdfs",)),
    "images": ("Imagens", "image/%", ("image", "imagem", "imagens", "fotos")),
    "folders": ("Pastas", "inode/directory", ("folder", "pasta", "pastas")),
    "movies": ("Vídeos", "video/%", ("movie", "video", "videos", "vídeos")),
    "audio": ("Áudio", "audio/%", ("music", "áudio", "música")),
    "text": ("Texto", "text/%", ("texto",)),
    "apps": ("Aplicativos", "", ("app", "application", "applications", "aplicativos")),
}

SOURCES = {"all": "Tudo", "apps": "Aplicativos", "files": "Arquivos", "actions": "Ações",
           "clipboard": "Histórico", "settings": "Ajustes"}


def contextual_filters(results):
    """Order filters by the best matching result, keeping the first occurrence."""
    keys = ["all"]
    for r in results:
        if r.kind == "app":
            if r.payload["app"]["is_settings"]:
                keys.append("settings")
            keys.append("apps")
        elif r.kind in ("file", "folder"):
            mime = r.payload.get("mime", "")
            for key, (_, pattern, _) in FILTERS.items():
                if pattern and (mime.startswith(pattern[:-1]) if pattern.endswith("%") else mime == pattern):
                    keys.append(key)
                    break
            keys.append("files")
        elif r.kind in ("action", "clipboard"):
            keys.append("actions" if r.kind == "action" else "clipboard")
    return [dict(key=k, title=SOURCES[k] if k in SOURCES else FILTERS[k][0])
            for k in dict.fromkeys(keys)][:6]


@dataclass
class SearchResult:
    item_id: str
    category: str  # "Top Hit", "Calculadora", "Conversão", "Dicionário", "Aplicativos", "Ajustes", "Arquivos", "Pastas", "Ações", "Clipboard", "Web"
    title: str
    subtitle: str
    icon: str
    score: float
    kind: str  # "app" | "file" | "folder" | "action" | "clipboard" | "calc" | "conversion" | "dictionary" | "url" | "web"
    payload: dict[str, Any] = field(default_factory=dict)


def fuzzy_score(query: str, target: str) -> float:
    """Fast macOS Spotlight-style prefix, word-boundary, and subsequence scoring."""
    q = query.lower().strip()
    t = target.lower()
    if not q or not t:
        return 0.0
    if t == q:
        return 100.0
    if t.startswith(q):
        return 90.0 - min(15.0, (len(t) - len(q)) * 0.3)
    idx = t.find(q)
    if idx != -1:
        # Word boundary match gets a big bonus
        if idx == 0 or t[idx - 1] in (" ", "-", "_", ".", "/"):
            return 80.0 - min(15.0, idx * 0.4)
        return 65.0 - min(15.0, idx * 0.3)

    # Subsequence fuzzy match
    qi = 0
    consecutive = 0
    best_consecutive = 0
    for ch in t:
        if qi < len(q) and ch == q[qi]:
            qi += 1
            consecutive += 1
            if consecutive > best_consecutive:
                best_consecutive = consecutive
        else:
            consecutive = 0
    if qi == len(q):
        ratio = len(q) / max(1, len(t))
        return 35.0 + (best_consecutive * 3.0) + (ratio * 15.0)
    return 0.0


class SpotlightEngine:
    def __init__(
        self,
        config: SpotlightConfig | None = None,
        index_store: FileIndexStore | None = None,
        clipboard_store: ClipboardStore | None = None,
        usage_store: UsageStateStore | None = None,
    ) -> None:
        self.config = config or SpotlightConfig.load()
        self.index_store = index_store or FileIndexStore(self.config)
        self.clipboard_store = clipboard_store or ClipboardStore(self.config)
        self.usage_store = usage_store or UsageStateStore()
        self._apps: list[AppEntry] = []
        self.quick_keys = self.usage_store.quick_keys()
        self._choices: dict[str, str] = {}
        self._recent_types: list[str] = []
        self._actions: list[ActionItem] = []
        self.refresh_catalogs()

    def refresh_catalogs(self) -> None:
        self._apps = discover_applications(include_reef=self.config.enable_reef_apps)
        self._actions = get_actions()

    def get_all_apps(self) -> list[AppEntry]:
        return list(self._apps)

    def remember_choice(self, query: str, result: SearchResult) -> None:
        if result.kind == "file" and result.payload.get("mime"):
            mime = result.payload["mime"]
            self._recent_types = [mime] + [m for m in self._recent_types if m != mime][:2]
        # Session-only, exact query matches. Never learn clipboard content or actions.
        key = query.strip().casefold()
        if key and result.kind in ("app", "file", "folder"):
            self._choices.pop(key, None)
            self._choices[key] = result.item_id
            if len(self._choices) > 100:
                del self._choices[next(iter(self._choices))]

    def search(self, query: str, mode: str = "all") -> list[SearchResult]:
        q = query.strip()
        mode = (mode or "all").lower()
        frecency = self.usage_store.get_frecency_scores(contextual=mode in ("all", "apps", "settings"))
        if self._recent_types and mode in ("all", "apps"):
            for app in self._apps:
                for rank, mime in enumerate(self._recent_types):
                    if mime in app.mime_types:
                        key = f"app:{app.app_id}"
                        frecency[key] = frecency.get(key, 0) + (3-rank)*2
                        break
        results: list[SearchResult] = []
        if mode in FILTERS and mode != "apps":
            return [self._file_to_result(f, 90) for f in
                    self.index_store.search(q, limit=35, mime_pattern=FILTERS[mode][1])]
        preferred = self._choices.get(q.casefold())
        if mode in ("all", "actions"):
            alias, _, argument = q.partition(" ")
            for act in self._actions:
                if alias and self.quick_keys.get(act.action_id) == alias.lower() and (
                        not argument or act.internal == "compose_mail"):
                    hit = self._action_to_result(act, 200)
                    hit.payload["argument"] = argument
                    return [hit]
        if mode in ("all", "files"):
            token, _, rest = q.partition(" ")
            prefix, _, value = token.casefold().partition(":")
            slash = token.startswith("/") and "/" not in token[1:] and not Path(token).is_file()
            if slash:
                value = token[1:].casefold()
            if slash or (":" in token and prefix in ("kind", "tipo")):
                for key, (label, mime, aliases) in FILTERS.items():
                    if slash and not rest and any(a.startswith(value) for a in (key, *aliases)):
                        results.append(SearchResult("filter:"+key, "Filtros", label, "Enter para filtrar",
                                                    "system-search", 100, "filter", {"prefix": f"kind:{key} "}))
                    elif value in (key, *aliases):
                        if key == "apps":
                            return self.search(rest, "apps")
                        return [self._file_to_result(f, 90) for f in
                                self.index_store.search(rest, limit=35, mime_pattern=mime)]
                if results and (token == "/" or not Path(token).is_dir()):
                    return results
            if prefix in ("name", "nome", "title", "título") and ":" in q:
                term = q.split(":", 1)[1].strip()
                return [self._file_to_result(f, 90) for f in
                        self.index_store.search(term, limit=35, names_only=True)] if term else []

        # Dedicated browse modes when query is empty (matching macOS 26 Spotlight!)
        if not q:
            if mode == "apps":
                for app in sorted(
                    self._apps,
                    key=lambda a: (-frecency.get(f"app:{a.app_id}", 0.0), a.name.lower()),
                ):
                    results.append(self._app_to_result(app, 60.0 + frecency.get(f"app:{app.app_id}", 0.0)))
                return results
            if mode == "files":
                for f in self.index_store.recent_files(limit=25):
                    results.append(self._file_to_result(f, 70.0 if f.from_recent else 50.0))
                return results
            if mode == "actions":
                for act in self._actions:
                    results.append(self._action_to_result(act, 60.0 + frecency.get(act.action_id, 0.0)))
                return results
            if mode == "clipboard":
                for entry in self.clipboard_store.search("", limit=30):
                    results.append(self._clip_to_result(entry, 60.0))
                return results
            # "all" mode empty state: frequent apps + recent files + quick actions
            top_apps = sorted(
                self._apps,
                key=lambda a: (-frecency.get(f"app:{a.app_id}", 0.0), a.name.lower()),
            )[:5]
            for app in top_apps:
                results.append(self._app_to_result(app, 70.0 + frecency.get(f"app:{app.app_id}", 0.0)))
            for f in self.index_store.recent_files(limit=5):
                results.append(self._file_to_result(f, 55.0))
            for act in self._actions[:4]:
                results.append(self._action_to_result(act, 45.0))
            return results

        # 1. Calculator & Unit Conversions (highest priority in "all")
        if mode == "all":
            conv = evaluate_conversion(q)
            if conv:
                results.append(
                    SearchResult(
                        item_id=f"conv:{q}",
                        category="Conversão",
                        title=conv.formatted_value,
                        subtitle=conv.subtitle,
                        icon="accessories-calculator",
                        score=130.0,
                        kind="conversion",
                        payload={
                            "expression": conv.expression,
                            "formatted": conv.formatted_value,
                            "raw_value": conv.raw_value,
                            "extra_lines": conv.extra_lines,
                        },
                    )
                )
            else:
                calc = evaluate_math(q)
                if calc:
                    results.append(
                        SearchResult(
                            item_id=f"calc:{q}",
                            category="Calculadora",
                            title=calc.formatted_value,
                            subtitle=calc.subtitle,
                            icon="accessories-calculator",
                            score=130.0,
                            kind="calc",
                            payload={
                                "expression": calc.expression,
                                "formatted": calc.formatted_value,
                                "raw_value": calc.raw_value,
                                "extra_lines": calc.extra_lines,
                            },
                        )
                    )

            # Dictionary `define <word>`
            word = parse_define_query(q)
            if word:
                dres = lookup_word(word, allow_online=self.config.enable_dictionary_online)
                if dres:
                    results.append(
                        SearchResult(
                            item_id=f"dict:{dres.word}",
                            category="Dicionário",
                            title=f"{dres.word}  {dres.phonetic}".strip(),
                            subtitle=f"({dres.part_of_speech}) {dres.definition}" if dres.part_of_speech else dres.definition,
                            icon="accessories-dictionary",
                            score=125.0,
                            kind="dictionary",
                            payload={
                                "word": dres.word,
                                "phonetic": dres.phonetic,
                                "part_of_speech": dres.part_of_speech,
                                "definition": dres.definition,
                                "example": dres.example,
                                "source": dres.source,
                            },
                        )
                    )

            # Direct filesystem path (e.g. `~/Documents` or `/etc/os-release`)
            if q.startswith("/") or q.startswith("~/"):
                expanded = Path(os.path.expanduser(q))
                if expanded.exists():
                    is_dir = expanded.is_dir()
                    results.append(
                        SearchResult(
                            item_id=f"path:{expanded}",
                            category="Pastas" if is_dir else "Arquivos",
                            title=expanded.name or str(expanded),
                            subtitle=str(expanded),
                            icon="folder" if is_dir else "text-x-generic",
                            score=120.0,
                            kind="folder" if is_dir else "file",
                            payload={"path": str(expanded), "is_dir": is_dir},
                        )
                    )

            # Direct URL
            direct_url = is_direct_url(q)
            if direct_url:
                results.append(
                    SearchResult(
                        item_id=f"url:{direct_url}",
                        category="Web",
                        title=f"Abrir {direct_url}",
                        subtitle="Abrir URL no navegador padrão",
                        icon="web-browser",
                        score=110.0,
                        kind="url",
                        payload={"url": direct_url},
                    )
                )

        # 2. Applications (XDG, Flatpak, Snap, Reef)
        if mode in ("all", "apps", "settings"):
            app_hits: list[SearchResult] = []
            for app in self._apps:
                if mode == "settings" and not app.is_settings:
                    continue
                s = max(
                    fuzzy_score(q, app.name) * 1.15,
                    fuzzy_score(q, app.generic_name) * 0.85,
                    fuzzy_score(q, app.comment) * 0.6,
                    max((fuzzy_score(q, kw) * 0.9 for kw in app.keywords), default=0.0),
                )
                if s >= 35.0:
                    boost = frecency.get(f"app:{app.app_id}", 0.0)
                    app_hits.append(self._app_to_result(app, s + boost + (25 if preferred == f"app:{app.app_id}" else 0)))
            app_hits.sort(key=lambda r: -r.score)
            limit = 40 if mode in ("apps", "settings") else self.config.max_results_per_category
            results.extend(app_hits[:limit])

        # 3. Actions & Quick Keys
        if mode in ("all", "actions"):
            act_hits: list[SearchResult] = []
            for act in self._actions:
                s = max(
                    fuzzy_score(q, act.name) * 1.05,
                    fuzzy_score(q, act.description) * 0.65,
                    max((fuzzy_score(q, kw) * 0.95 for kw in act.keywords), default=0.0),
                )
                if s >= 40.0:
                    boost = frecency.get(act.action_id, 0.0)
                    act_hits.append(self._action_to_result(act, s + boost))
            act_hits.sort(key=lambda r: -r.score)
            limit = 30 if mode == "actions" else 4
            results.extend(act_hits[:limit])

        # 4. Files & Folders (SQLite FTS5 + plocate)
        if mode in ("all", "files"):
            file_limit = 35 if mode == "files" else self.config.max_results_per_category + 2
            for f in self.index_store.search(q, limit=file_limit):
                base_score = max(fuzzy_score(q, f.name), 48.0 if f.snippet else 42.0)
                boost = frecency.get(f"file:{f.path}", 0.0)
                results.append(self._file_to_result(f, base_score + boost + (25 if preferred == f"file:{f.path}" else 0)))

        # 5. Clipboard History
        if mode in ("all", "clipboard"):
            clip_limit = 30 if mode == "clipboard" else 3
            for entry in self.clipboard_store.search(q, limit=clip_limit):
                score = 62.0 if mode == "clipboard" else 44.0
                results.append(self._clip_to_result(entry, score))

        # 6. Web Search fallback
        if mode == "all" and self.config.enable_web_search and len(q) >= 2:
            url = self.config.web_search_url.format(query=urllib.parse.quote_plus(q))
            results.append(
                SearchResult(
                    item_id=f"web:{q}",
                    category="Web",
                    title=f'Pesquisar "{q}" na Web',
                    subtitle="Abrir busca no navegador padrão",
                    icon="internet-web-browser",
                    score=10.0,
                    kind="web",
                    payload={"url": url, "query": q},
                )
            )

        # Promote Top Hit in "all" mode
        if mode == "all" and results:
            results.sort(key=lambda r: (r.kind not in ("calc", "conversion"), -r.score))
            if results[0].kind not in ("web",):
                results[0].category = "Melhor Resultado"

        return results

    def activate(self, result: SearchResult, secondary: bool = False) -> tuple[bool, str]:
        """Executes the selected search result (open app/file, run action, copy calc/clipboard)."""
        if result.kind == "app":
            app = AppEntry(**result.payload["app"])
            if secondary:
                return self._open_path(str(Path(app.desktop_path).parent))
            ok = launch_application(app)
            if ok:
                self.usage_store.record_use(result.item_id, result.category)
            return ok, f"Abrindo {app.name}…" if ok else f"Não foi possível abrir {app.name}"

        self.usage_store.record_use(result.item_id, result.category)
        if result.kind in ("file", "folder"):
            path = result.payload["path"]
            if secondary:
                return self._open_path(str(Path(path).parent))
            return self._open_path(path)

        if result.kind in ("calc", "conversion"):
            val = result.payload["raw_value"]
            write_system_clipboard(val)
            return True, f"Copiado: {val}"

        if result.kind == "clipboard":
            content = result.payload["content"]
            write_system_clipboard(content)
            return True, "Copiado para a área de transferência"

        if result.kind == "dictionary":
            text = f"{result.payload['word']}: {result.payload['definition']}"
            write_system_clipboard(text)
            return True, "Definição copiada"

        if result.kind in ("url", "web"):
            return self._open_path(result.payload["url"])

        if result.kind == "action":
            act = ActionItem(**result.payload["action"])
            if act.internal:
                return True, f"INTERNAL:{act.internal}"
            return execute_action(act)

        return False, "Ação não suportada"

    def _open_path(self, target: str) -> tuple[bool, str]:
        opener = shutil.which("xdg-open") or shutil.which("gio") or shutil.which("open")
        if not opener:
            return False, "xdg-open não encontrado"
        argv = [opener, "open", target] if os.path.basename(opener) == "gio" else [opener, target]
        try:
            subprocess.Popen(argv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
            return True, f"Abrindo {target}"
        except Exception as exc:
            return False, str(exc)

    def _app_to_result(self, app: AppEntry, score: float) -> SearchResult:
        badge = ""
        if app.source == "reef":
            badge = " [Reef macOS]"
        elif app.source == "flatpak":
            badge = " [Flatpak]"
        elif app.source == "snap":
            badge = " [Snap]"
        subtitle = (app.comment or app.generic_name or app.desktop_path) + badge
        return SearchResult(
            item_id=f"app:{app.app_id}",
            category="Ajustes do Sistema" if app.is_settings else "Aplicativos",
            title=app.name,
            subtitle=subtitle.strip(),
            icon=app.icon or "application-x-executable",
            score=score,
            kind="app",
            payload={"app": app.__dict__},
        )

    def _file_to_result(self, f, score: float) -> SearchResult:
        home = str(Path.home())
        pretty_parent = f.parent_dir.replace(home, "~", 1) if f.parent_dir.startswith(home) else f.parent_dir
        family = (f.mime or "").partition("/")[0]
        icon = "text-x-generic"
        if family in ("audio", "video", "image"):
            icon = f"{family}-x-generic"
        elif f.mime == "application/pdf":
            icon = "application-pdf"
        location = "Pasta pessoal" if pretty_parent == "~" else pretty_parent
        subtitle = location + (f"  •  {f.snippet}" if f.snippet else "")
        return SearchResult(
            item_id=f"file:{f.path}",
            category="Pastas" if f.is_dir else "Arquivos",
            title=f.name,
            subtitle=subtitle,
            icon="folder" if f.is_dir else icon,
            score=score,
            kind="folder" if f.is_dir else "file",
            payload={
                "path": f.path,
                "is_dir": f.is_dir,
                "size": f.size,
                "mtime": f.mtime,
                "mime": f.mime,
                "snippet": f.snippet,
            },
        )

    def _action_to_result(self, act: ActionItem, score: float) -> SearchResult:
        return SearchResult(
            item_id=act.action_id,
            category="Ações",
            title=act.name,
            subtitle=act.description,
            icon=act.icon,
            score=score,
            kind="action",
            payload={"action": act.__dict__, "alias": self.quick_keys.get(act.action_id, "")},
        )

    def _clip_to_result(self, entry, score: float) -> SearchResult:
        return SearchResult(
            item_id=f"clip:{entry.content_hash[:12]}",
            category="Clipboard",
            title=entry.preview,
            subtitle=f"{entry.char_count} caracteres • Enter para copiar",
            icon="edit-paste",
            score=score,
            kind="clipboard",
            payload={
                "content": entry.content,
                "created_at": entry.created_at,
                "char_count": entry.char_count,
            },
        )
