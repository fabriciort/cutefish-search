"""Integration checks for the packaged ELF and the Linux indexer."""
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
from cutefish_spotlight.clipboard_store import cutefish_history
from cutefish_spotlight.config import SpotlightConfig
from cutefish_spotlight.indexer import FileIndexStore, LinuxInotifyWatcher

OVERLAY = Path(os.environ.get("SPOTLIGHT_OVERLAY", "build/overlay"))


class NativeTests(unittest.TestCase):
    def test_clipboard_uses_original_mime_body(self):
        with tempfile.TemporaryDirectory() as root, patch.dict(os.environ, XDG_DATA_HOME=root):
            folder = Path(root) / "cutefish/clipboard-history"
            folder.mkdir(parents=True)
            key = "a" * 64
            text = "Café\n" + "x" * 9000
            body = text.encode()
            (folder / key).write_bytes(b"text/html\n4\n<br>text/plain\n%d\n" % len(body) + body)
            (folder / "index.json").write_text(json.dumps([{"kind": 0, "text": text[:8192], "key": key}]))
            self.assertEqual(cutefish_history("café", 1)[0].content, text)
            self.assertEqual(cutefish_history("outro", 1), [])

    @unittest.skipUnless(sys.platform == "linux", "inotify requer Linux")
    def test_index_events(self):
        with tempfile.TemporaryDirectory() as root:
            docs = Path(root) / "docs"
            docs.mkdir()
            config = SpotlightConfig(indexed_dirs=[str(docs)], enable_plocate_fallback=False)
            store = FileIndexStore(config, Path(root) / "index.db")
            watcher = LinuxInotifyWatcher(store)
            self.assertTrue(watcher.start())
            self.addCleanup(watcher.stop)
            sample = docs / "letevent.txt"
            for expected in (True, False):
                if expected:
                    sample.write_text("index")
                else:
                    sample.unlink()
                until = time.monotonic() + 2
                while bool(store.search("letevent")) != expected and time.monotonic() < until:
                    time.sleep(.02)
                self.assertEqual(bool(store.search("letevent")), expected)

    @unittest.skipUnless(sys.platform == "linux" and OVERLAY.exists(), "compile o overlay no Linux")
    def test_toolkit_frames_and_input(self):
        with tempfile.TemporaryDirectory() as root, subprocess.Popen(
            [OVERLAY, "--headless"], text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE
        ) as process:
            def send(**msg):
                print(json.dumps(msg), file=process.stdin, flush=True)

            def read():
                self.assertTrue(select.select([process.stdout], [], [], 4)[0])
                return json.loads(process.stdout.readline())

            try:
                send(op="show", text="fire")
                request = read()
                self.assertEqual(request["text"], "fire")
                send(op="results", id=request["id"], rows=[dict(title="Firefox"), dict(title="Firebird")])
                send(op="key", key=32, text=" ")
                self.assertEqual(read()["text"], "fire ")
                send(op="show", text="fire")
                request = read()
                send(op="results", id=request["id"], rows=[dict(title="Firefox"), dict(title="Firebird")],
                     filters=[dict(key="all", title="Tudo"),dict(key="files", title="Arquivos")])
                send(op="key", key=0xff54)
                send(op="key", key=32, text=" ")
                peek = read()
                self.assertEqual((peek["op"], peek["index"]), ("preview", 1))
                send(**peek, body="Firebird")
                send(op="key", key=0xff1b)
                send(op="state")
                self.assertTrue(read()["open"])
                for stamp in (100000000, 400000000, 450000000):
                    send(op="frame", time=stamp, path=str(Path(root) / "list.png"))
                    frame = read()
                self.assertGreater(frame["height"], 100)
                send(op="click", x=380, y=74)
                narrowed = read()
                self.assertEqual((narrowed["filter"],narrowed["text"]), ("files","fire"))
                send(op="key", key=0xff1b)
                self.assertEqual(read()["filter"], "")
                send(op="key", key=0xff1b)
                send(op="toggle")
                send(op="key", key=0xff52)
                request = read()
                self.assertEqual(request["text"], "fire")
                send(op="results", id=request["id"], rows=[dict(title="Enviar", action=True, compose=True)])
                send(op="key", key=ord("k"), mods=2)
                send(op="key", key=ord("e"), text="e")
                send(op="key", key=0xff0d)
                assign = read()
                self.assertEqual((assign["op"], assign["alias"]), ("assign", "e"))
                send(op="form", id=request["id"], error="")
                request = read()
                send(op="results", id=request["id"], rows=[dict(title="Enviar", action=True, compose=True)])
                send(op="key", key=0xff0d)
                for text in ("ana@example.org", "Olá", "Tudo bem?"):
                    send(op="key", key=ord(text[0]), text=text)
                    send(op="key", key=0xff0d)
                draft = read()
                self.assertEqual((draft["op"], draft["address"], draft["subject"], draft["body"]),
                                 ("compose", "ana@example.org", "Olá", "Tudo bem?"))
                send(op="show", text="fire")
                request = read()
                send(op="results", id=request["id"], rows=[dict(title="Firefox", suffix="fox")])
                for t in (1000000000, 1250000000, 1450000000):
                    send(op="frame", time=t, path=str(Path(root) / "frame.png"))
                    frame = read()
                    self.assertTrue(frame["saved"])
                self.assertGreater(frame["height"], 64)
                send(op="key", key=0xff09)
                self.assertEqual(read()["text"], "firefox")
                send(op="key", key=ord("2"), mods=2)
                self.assertEqual(read()["mode"], 2)
                send(op="key", key=0xff1b)
                send(op="state")
                self.assertFalse(read()["open"])
                for t in (2000000000, 3000000000):
                    send(op="toggle")
                    send(op="frame", time=t, path=str(Path(root) / "pill.png"))
                    frame = read()
                    self.assertEqual((frame["width"], frame["height"]), (640, 56))
                    send(op="move", x=100)
                    send(op="move", x=130)
                    for dt in (10000000, 120000000, 300000000, 400000000):
                        send(op="frame", time=t+dt, path=str(Path(root) / "buttons.png"))
                        frame = read()
                        self.assertEqual((frame["width"], frame["height"]), (640, 56))
                    send(op="move", x=414)
                    send(op="click", x=414, y=28)
                    request = read()
                    self.assertEqual(request["mode"], 1)
                    send(op="results", id=request["id"], rows=[dict(title=f"App {i}") for i in range(25)])
                    for dt in (410000000, 510000000, 600000000, 650000000, 900000000, 950000000):
                        send(op="frame", time=t+dt, path=str(Path(root) / "grid.png"))
                        frame = read()
                        if dt==510000000:
                            # Vertical growth overlaps the 167 ms filter merge.
                            self.assertTrue(250 < frame["height"] < 380, frame)
                    self.assertEqual((frame["width"], frame["height"]), (640, 452))
                    send(op="click", x=590, y=26)
                    send(op="key", key=0xff54)
                    send(op="key", key=ord("l"), mods=2)
                    send(op="key", key=0xff54)
                    send(op="key", key=0xff53)
                    send(op="key", key=0xff0d)
                    self.assertEqual(read()["index"], 7)
                    send(op="state")
                    self.assertFalse(read()["open"])
                    send(op="toggle")
                    send(op="toggle")
                    send(op="state")
                    self.assertFalse(read()["open"])
                send(op="show", mode=1)
                request=read()
                send(op="results", id=request["id"], rows=[dict(title=f"App {i}") for i in range(13)],
                     sections=[dict(title="Sugestões",items=[0,1,2,3,4,5]),
                               dict(title="Produtividade",items=[6,3,10,8,2,5,12]),
                               dict(title="Outros",items=[1,4,7,9,11,0])])
                for dt in (0,300000000,400000000,450000000):
                    send(op="frame", time=4000000000+dt, path=str(Path(root) / "sections.png"))
                    frame=read()
                self.assertEqual(frame["height"],530)
                send(op="click", x=570, y=226)
                send(op="key", key=0xff54)
                send(op="key", key=0xff53)
                send(op="key", key=32)
                self.assertEqual(read()["index"],12)
                send(op="key", key=0xff1b)
                send(op="key", key=0xff1b)
                send(op="key", key=0xff54)
                send(op="key", key=0xff0d)
                self.assertEqual(read()["index"],4)
            finally:
                process.stdin.close()
                self.assertEqual(process.wait(timeout=3), 0)
