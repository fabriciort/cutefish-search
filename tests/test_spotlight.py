"""Automated unit & integration tests for Cutefish Spotlight."""

from __future__ import annotations

import os
import plistlib
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))

from cutefish_spotlight.apps import _parse_desktop_file, _discover_reef_bundles
from cutefish_spotlight.calculator import evaluate_conversion, evaluate_math
from cutefish_spotlight.clipboard_store import ClipboardStore
from cutefish_spotlight.config import SpotlightConfig, UsageStateStore
from cutefish_spotlight.cutefish_wayland import (
    CutefishGlassPreset,
    CutefishWaylandBridge,
    WlArgument,
    to_wl_fixed,
)
from cutefish_spotlight.dictionary import is_direct_url, parse_define_query
from cutefish_spotlight.engine import SpotlightEngine, fuzzy_score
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

            clip_res = eng.search("cutefish-spotlight", mode="clipboard")
            self.assertEqual(len(clip_res), 1)

            act_res = eng.search("bloquear", mode="actions")
            self.assertTrue(any("Bloquear" in r.title for r in act_res))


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

    def test_cutefish_liquid_glass_protocol_helpers(self) -> None:
        import ctypes
        self.assertEqual(to_wl_fixed(1.0), 256)
        self.assertEqual(to_wl_fixed(6.0), 1536)
        self.assertEqual(to_wl_fixed(0.03), 8)
        self.assertEqual(ctypes.sizeof(WlArgument), ctypes.sizeof(ctypes.c_void_p))

        dark = CutefishGlassPreset.for_theme(True)
        light = CutefishGlassPreset.for_theme(False)
        self.assertEqual(dark.blur_sigma, 8.0)
        self.assertEqual(dark.displacement, 22.0)
        self.assertLess(dark.tint_red, 0.2)
        self.assertGreater(light.tint_red, 0.9)

        # Safe no-op when not connected to a Wayland display
        bridge = CutefishWaylandBridge()
        self.assertFalse(bridge.connect(0))
        self.assertFalse(bridge.apply_surface_effect(0, 0, 0, 760, 500, 18))


if __name__ == "__main__":
    unittest.main()
