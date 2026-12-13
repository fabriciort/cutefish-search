"""Automated unit & integration tests for Cutefish Spotlight."""

from __future__ import annotations

import os
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))

from cutefish_spotlight.apps import AppEntry, browse_sections, _parse_desktop_file, _discover_reef_bundles
from cutefish_spotlight.calculator import evaluate_conversion, evaluate_math
from cutefish_spotlight.clipboard_store import ClipboardStore
from cutefish_spotlight.config import SpotlightConfig, UsageStateStore
from cutefish_spotlight.controller import mail_uri, preview, row
from cutefish_spotlight.dictionary import is_direct_url, parse_define_query
from cutefish_spotlight.engine import SpotlightEngine, contextual_filters, fuzzy_score
from cutefish_spotlight.indexer import FileIndexStore
from cutefish_spotlight.ipc import UnixIpcServer, parse_spotlight_uri, send_ipc_message


class TestCalculatorAndConversions(unittest.TestCase):
    def test_math_eval(self) -> None:
        r = evaluate_math("(250 * 2) + sqrt(144)")
        self.assertIsNotNone(r)
        assert r is not None
        self.assertEqual(r.raw_value, "512")

    def test_percentage_pt(self) -> None:
        r = evaluate_math("15% de 200")
        self.assertIsNotNone(r)
        assert r is not None
        self.assertEqual(r.raw_value, "30")

    def test_rejects_unsafe_code(self) -> None:
        self.assertIsNone(evaluate_math("__import__('os').system('id')"))

    def test_unit_conversions(self) -> None:
        c = evaluate_conversion("100 km to miles")
        self.assertIsNotNone(c)
        assert c is not None
        self.assertIn("62.137", c.formatted_value)

        t = evaluate_conversion("30 c em f")
        self.assertIsNotNone(t)
        assert t is not None
        self.assertIn("86", t.formatted_value)

        d = evaluate_conversion("2 gb para mb")
        self.assertIsNotNone(d)
        assert d is not None
        self.assertIn("2 048", d.formatted_value)


class TestIndexerAndSearch(unittest.TestCase):
    def test_fts5_filename_and_content_search(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "docs"
            root.mkdir()
            (root / "relatorio_cutefish.md").write_text(
                "Arquitetura do CutefishOS 1.0 sobre Debian 13 Trixie com Wayland e Reef.",
                encoding="utf-8",
            )
            (root / "orcamento_2026.txt").write_text("Total mensal: 4500 reais", encoding="utf-8")
            ignored = root / "node_modules"
            ignored.mkdir()
            (ignored / "secret.js").write_text("should be ignored", encoding="utf-8")

            cfg = SpotlightConfig(
                indexed_dirs=[str(root)],
                enable_plocate_fallback=False,
                enable_web_search=False,
            )
            store = FileIndexStore(cfg, db_path=Path(tmp) / "index.db")
            count = store.rebuild_index()
            self.assertEqual(count, 2)

            hits_name = store.search("relatorio")
            self.assertEqual(len(hits_name), 1)
            self.assertEqual(hits_name[0].name, "relatorio_cutefish.md")

            hits_content = store.search("Trixie")
            self.assertEqual(len(hits_content), 1)
            self.assertEqual(hits_content[0].name, "relatorio_cutefish.md")

            hits_ignored = store.search("secret")
            self.assertEqual(len(hits_ignored), 0)

    def test_desktop_parsing_and_engine(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            desktop = Path(tmp) / "firefox.desktop"
            desktop.write_text(
                "[Desktop Entry]\n"
                "Type=Application\n"
                "Name=Firefox Web Browser\n"
                "Comment=Navegador Web\n"
                "Exec=firefox %u\n"
                "Icon=firefox\n"
                "Categories=Network;WebBrowser;\n"
                "Keywords=browser;internet;web;\n",
                encoding="utf-8",
            )
            app = _parse_desktop_file(desktop, "xdg")
            self.assertIsNotNone(app)
            assert app is not None
            self.assertEqual(app.name, "Firefox Web Browser")
            self.assertEqual(app.source, "xdg")

            cfg = SpotlightConfig(indexed_dirs=[tmp], enable_plocate_fallback=False)
            idx = FileIndexStore(cfg, db_path=Path(tmp) / "idx.db")
            clip = ClipboardStore(cfg, db_path=Path(tmp) / "clip.db")
            usage = UsageStateStore(db_path=Path(tmp) / "state.db")
            clip.add_text("sudo apt install ./cutefish-spotlight_1.0.0_all.deb")

            eng = SpotlightEngine(cfg, idx, clip, usage)
            eng._apps = [app]

            calc_res = eng.search("12 * 12", mode="all")
            self.assertEqual(calc_res[0].kind, "calc")
            self.assertEqual(calc_res[0].category, "Melhor Resultado")

            app_res = eng.search("fire", mode="apps")
            self.assertEqual(app_res[0].title, "Firefox Web Browser")
            self.assertEqual(row(app_res[0], "fire")["suffix"], "fox Web Browser")

            clip_res = eng.search("cutefish-spotlight", mode="clipboard")
            self.assertEqual(len(clip_res), 1)

            act_res = eng.search("bloquear", mode="actions")
            self.assertTrue(any("Bloquear" in r.title for r in act_res))


class SpotlightFlows(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        cfg = SpotlightConfig(indexed_dirs=[tmp.name], enable_plocate_fallback=False)
        self.store = UsageStateStore(self.root / "usage.db")
        self.engine = SpotlightEngine(cfg, FileIndexStore(cfg, self.root / "index.db"),
                                      ClipboardStore(cfg, self.root / "clips.db"), self.store)

    def test_filter_before_limit_and_preview(self):
        for name in ["reunião.pdf", "reunião.md", "reunião.png", "notas.txt"]:
            path = self.root / name
            path.write_text("reunião sobre o Cutefish")
            self.engine.index_store.upsert_path(path)
        result = self.engine.search("/PDF")[0]
        self.assertEqual(row(result, "")["prefix"], "kind:pdf ")
        self.assertEqual([r.title for r in self.engine.search("kind:pdf reunião")], ["reunião.pdf"])
        self.assertEqual([r.title for r in self.engine.search("tipo:imagens")], ["reunião.png"])
        self.assertEqual(len(self.engine.search("name:reunião")), 3)
        text = self.engine.search("kind:text Cutefish")[0]
        self.assertIn("reunião", preview(text)["body"])
        Path(text.payload["path"]).unlink()
        self.assertIn("indisponível", preview(text)["body"])

    def test_quick_key_and_draft(self):
        self.store.assign_key("action:mail", "EM")
        with self.assertRaises(ValueError):
            self.store.assign_key("action:lock", "em")
        self.engine.quick_keys = self.store.quick_keys()
        hit = row(self.engine.search("em ana@example.org")[0], "")
        self.assertTrue(hit["compose"])
        self.assertEqual(hit["argument"], "ana@example.org")
        self.assertEqual(mail_uri(hit["argument"], "Oi & olá", "#1"),
                         "mailto:ana@example.org?subject=Oi%20%26%20ol%C3%A1&body=%231")
        with self.assertRaises(ValueError):
            mail_uri("ana@example.org\nBcc:x", "", "")
        self.store.assign_key("action:mail", "")
        self.assertEqual(self.store.quick_keys(), {})

    def test_grouping_ranking_and_settings(self):
        self.engine._apps = [
            AppEntry(str(i), f"Editor {i}", "", "", "", "", f"/{i}.desktop",
                     categories=["Office"] if i<6 else ["Settings"], is_settings=i==6)
            for i in range(7)
        ]
        self.store.record_use("app:4", "Aplicativos")
        catalog = self.engine.search("", "apps")
        groups = browse_sections(catalog)
        self.assertEqual(catalog[groups[0]["items"][0]].title, "Editor 4")
        self.assertEqual(groups[1]["title"], "Produtividade")
        self.assertEqual(sorted(i for g in groups[1:] for i in g["items"]),list(range(7)))
        settings = self.engine.search("editor","settings")
        self.assertEqual([r.title for r in settings], ["Editor 6"])
        self.engine.remember_choice("editor",settings[0])
        self.assertEqual(self.engine.search("EDITOR","apps")[0].title,"Editor 6")
        self.assertEqual([f["key"] for f in contextual_filters(settings)],["all","settings","apps"])

    def test_file_context(self):
        for name in ("relatorio.pdf", "relatorio.png"):
            path = self.root / name
            path.write_bytes(b"")
            self.engine.index_store.upsert_path(path)
        hits = self.engine.search("relatorio", "files")
        self.assertEqual({c["key"] for c in contextual_filters(hits)}, {"all","files","images","pdf"})
        self.assertEqual([r.title for r in self.engine.search("relatorio","images")], ["relatorio.png"])
        self.engine._apps = [AppEntry("a", "Agenda", "", "", "", "", ""),
                             AppEntry("p", "Prévia", "", "", "", "", "", mime_types=["application/pdf"])]
        self.assertEqual(self.engine.search("", "apps")[0].title,"Agenda")
        self.engine.remember_choice("relatorio",next(r for r in hits if r.title.endswith(".pdf")))
        self.assertEqual(self.engine.search("", "apps")[0].title,"Prévia")

    def test_suggestions_follow_usage_period(self):
        with patch("cutefish_spotlight.config.time.localtime") as clock:
            clock.return_value.tm_hour=8
            self.store.record_use("app:morning", "Aplicativos")
            clock.return_value.tm_hour=19
            self.store.record_use("app:evening", "Aplicativos")
            night=self.store.get_frecency_scores(contextual=True)
            self.assertGreater(night["app:evening"], night["app:morning"])
            clock.return_value.tm_hour=8
            day=self.store.get_frecency_scores(contextual=True)
            self.assertGreater(day["app:morning"], day["app:evening"])


class TestIpcAndParsing(unittest.TestCase):
    def test_uri_and_helpers(self) -> None:
        self.assertEqual(parse_spotlight_uri("spotlight://search?q=notas&mode=files"), ("notas", "files"))
        self.assertEqual(parse_define_query("define kernel"), "kernel")
        self.assertEqual(is_direct_url("debian.org"), "https://debian.org")
        self.assertGreater(fuzzy_score("spot", "Spotlight"), 80.0)

    def test_unix_ipc_roundtrip(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            sock = Path(tmp) / "test.sock"
            srv = UnixIpcServer(sock, lambda req: {"ok": True, "echo": req.get("cmd")})
            srv.start()
            try:
                resp = send_ipc_message(sock, {"cmd": "toggle"}, timeout=2.0)
                self.assertEqual(resp, {"ok": True, "echo": "toggle"})
            finally:
                srv.stop()


if __name__ == "__main__":
    unittest.main()
