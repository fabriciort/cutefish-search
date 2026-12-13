#!/usr/bin/env python3
"""Deterministic Debian 2.0 `.deb` package builder (works natively on macOS and Linux)."""

from __future__ import annotations

import hashlib
import io
import lzma
import os
import tarfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SRC_PKG = ROOT / "src" / "cutefish_spotlight"
PACKAGING = ROOT / "packaging"
DIST_DIR = ROOT / "dist"
PACKAGE_NAME = "cutefish-spotlight"
VERSION = "3.1.0"
ARCH = "amd64"


def _add_bytes_to_tar(tf: tarfile.TarFile, arcname: str, data: bytes, mode: int, mtime: int) -> None:
    info = tarfile.TarInfo(name=arcname)
    info.size = len(data)
    info.mode = mode
    info.uid = 0
    info.gid = 0
    info.uname = "root"
    info.gname = "root"
    info.mtime = mtime
    tf.addfile(info, io.BytesIO(data))


def _ensure_tar_dirs(tf: tarfile.TarFile, seen_dirs: set[str], rel_path: str, mtime: int) -> None:
    parts = rel_path.strip("./").split("/")[:-1]
    cur = "."
    for part in parts:
        cur = f"{cur}/{part}"
        if cur not in seen_dirs:
            info = tarfile.TarInfo(name=cur + "/")
            info.type = tarfile.DIRTYPE
            info.mode = 0o755
            info.uid = 0
            info.gid = 0
            info.uname = "root"
            info.gname = "root"
            info.mtime = mtime
            tf.addfile(info)
            seen_dirs.add(cur)


def _ar_entry(name: str, data: bytes, mtime: int) -> bytes:
    header = (
        f"{name:<16}"
        f"{mtime:<12}"
        f"{'0':<6}"
        f"{'0':<6}"
        f"{'100644':<8}"
        f"{len(data):<10}"
        "`\n"
    ).encode("ascii")
    assert len(header) == 60, f"Invalid ar header length: {len(header)}"
    pad = b"\n" if (len(data) % 2 == 1) else b""
    return header + data + pad


def build_deb() -> Path:
    DIST_DIR.mkdir(parents=True, exist_ok=True)
    mtime = int(time.time())

    # Collect payload files: (install_rel_path, bytes, mode)
    payload: list[tuple[str, bytes, int]] = []
    overlay = (ROOT / "build/overlay").read_bytes()
    if overlay[:6] != b"\x7fELF\x02\x01" or overlay[18:20] != b"\x3e\x00":
        raise ValueError("Compile build/overlay para Linux amd64 antes de empacotar")
    payload.append(("usr/lib/cutefish-spotlight/overlay", overlay, 0o755))

    # 1. Python package -> usr/lib/python3/dist-packages/cutefish_spotlight/
    for py_file in sorted(SRC_PKG.rglob("*.py")):
        rel = py_file.relative_to(ROOT / "src")
        dest = f"usr/lib/python3/dist-packages/{rel.as_posix()}"
        payload.append((dest, py_file.read_bytes(), 0o644))

    # 2. Packaging files (usr/ and etc/)
    for top in ("usr", "etc"):
        base = PACKAGING / top
        if not base.is_dir():
            continue
        for fpath in sorted(base.rglob("*")):
            if not fpath.is_file():
                continue
            dest = fpath.relative_to(PACKAGING).as_posix()
            mode = 0o755 if dest.startswith("usr/bin/") else 0o644
            payload.append((dest, fpath.read_bytes(), mode))

    # Build data.tar.xz + compute Installed-Size & md5sums
    data_buf = io.BytesIO()
    md5_lines: list[str] = []
    total_bytes = 0
    seen_dirs: set[str] = {"."}

    with tarfile.open(fileobj=data_buf, mode="w:xz", format=tarfile.GNU_FORMAT) as tf:
        root_dir = tarfile.TarInfo(name="./")
        root_dir.type = tarfile.DIRTYPE
        root_dir.mode = 0o755
        root_dir.uid = 0
        root_dir.gid = 0
        root_dir.uname = "root"
        root_dir.gname = "root"
        root_dir.mtime = mtime
        tf.addfile(root_dir)

        for dest, content, mode in sorted(payload, key=lambda x: x[0]):
            arcname = f"./{dest}"
            _ensure_tar_dirs(tf, seen_dirs, arcname, mtime)
            _add_bytes_to_tar(tf, arcname, content, mode, mtime)
            total_bytes += len(content)
            md5_hex = hashlib.md5(content).hexdigest()
            md5_lines.append(f"{md5_hex}  {dest}")

    data_tar_xz = data_buf.getvalue()
    installed_size_kb = max(1, (total_bytes + 1023) // 1024)

    # Prepare control file with accurate Installed-Size
    control_raw = (PACKAGING / "debian" / "control").read_text(encoding="utf-8").strip()
    control_lines = control_raw.splitlines()
    # Insert Installed-Size right after Architecture
    out_control: list[str] = []
    inserted = False
    for line in control_lines:
        out_control.append(line)
        if line.startswith("Architecture:") and not inserted:
            out_control.append(f"Installed-Size: {installed_size_kb}")
            inserted = True
    if not inserted:
        out_control.append(f"Installed-Size: {installed_size_kb}")
    control_bytes = ("\n".join(out_control) + "\n").encode("utf-8")
    md5sums_bytes = ("\n".join(md5_lines) + "\n").encode("utf-8")

    # Build control.tar.xz
    ctrl_buf = io.BytesIO()
    with tarfile.open(fileobj=ctrl_buf, mode="w:xz", format=tarfile.GNU_FORMAT) as tf:
        root_dir = tarfile.TarInfo(name="./")
        root_dir.type = tarfile.DIRTYPE
        root_dir.mode = 0o755
        root_dir.uid = 0
        root_dir.gid = 0
        root_dir.uname = "root"
        root_dir.gname = "root"
        root_dir.mtime = mtime
        tf.addfile(root_dir)

        _add_bytes_to_tar(tf, "./control", control_bytes, 0o644, mtime)
        _add_bytes_to_tar(tf, "./md5sums", md5sums_bytes, 0o644, mtime)

        for name, mode in (
            ("conffiles", 0o644),
            ("postinst", 0o755),
            ("prerm", 0o755),
            ("postrm", 0o755),
        ):
            src = PACKAGING / "debian" / name
            if src.is_file():
                _add_bytes_to_tar(tf, f"./{name}", src.read_bytes(), mode, mtime)

    control_tar_xz = ctrl_buf.getvalue()
    debian_binary = b"2.0\n"

    deb_path = DIST_DIR / f"{PACKAGE_NAME}_{VERSION}_{ARCH}.deb"
    with deb_path.open("wb") as out:
        out.write(b"!<arch>\n")
        out.write(_ar_entry("debian-binary", debian_binary, mtime))
        out.write(_ar_entry("control.tar.xz", control_tar_xz, mtime))
        out.write(_ar_entry("data.tar.xz", data_tar_xz, mtime))

    print(f"Built {deb_path} ({deb_path.stat().st_size} bytes, Installed-Size: {installed_size_kb} KiB)")
    return deb_path


if __name__ == "__main__":
    build_deb()
