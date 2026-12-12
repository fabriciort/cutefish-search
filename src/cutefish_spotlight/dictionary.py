"""Dictionary lookup (`define <word>`) and web/URL helpers."""

from __future__ import annotations

import json
import re
import shutil
import subprocess
import urllib.parse
import urllib.request
from dataclasses import dataclass


@dataclass
class DictionaryResult:
    word: str
    phonetic: str
    part_of_speech: str
    definition: str
    example: str = ""
    source: str = "local"


_DEFINE_RE = re.compile(r"^\s*(?:define|definition|definir|significado)\s+([a-zA-ZÀ-ÿ'-]{2,40})\s*$", re.IGNORECASE)


def parse_define_query(query: str) -> str | None:
    m = _DEFINE_RE.match(query)
    return m.group(1).strip() if m else None


def lookup_word(word: str, allow_online: bool = True) -> DictionaryResult | None:
    # 1. Try local `dict` client (if dictd / wordnet is installed on Debian)
    if shutil.which("dict"):
        try:
            proc = subprocess.run(
                ["dict", "-d", "wn", word],
                capture_output=True,
                text=True,
                timeout=1.5,
            )
            if proc.returncode == 0 and proc.stdout.strip():
                lines = [ln.strip() for ln in proc.stdout.splitlines() if ln.strip() and not ln.startswith("1 definition")]
                snippet = " ".join(lines[1:6])[:320]
                if snippet:
                    return DictionaryResult(
                        word=word,
                        phonetic="",
                        part_of_speech="WordNet",
                        definition=snippet,
                        source="dictd",
                    )
        except Exception:
            pass

    # 2. Optional online dictionary fallback
    if not allow_online:
        return None
    url = f"https://api.dictionaryapi.dev/api/v2/entries/en/{urllib.parse.quote(word.lower())}"
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "CutefishSpotlight/1.0"})
        with urllib.request.urlopen(req, timeout=2.0) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        if isinstance(data, list) and data:
            entry = data[0]
            phonetic = entry.get("phonetic") or ""
            meanings = entry.get("meanings") or []
            if meanings:
                m0 = meanings[0]
                pos = m0.get("partOfSpeech") or ""
                defs = m0.get("definitions") or []
                if defs:
                    d0 = defs[0]
                    return DictionaryResult(
                        word=entry.get("word") or word,
                        phonetic=phonetic,
                        part_of_speech=pos,
                        definition=d0.get("definition") or "",
                        example=d0.get("example") or "",
                        source="dictionaryapi.dev",
                    )
    except Exception:
        return None
    return None


def is_direct_url(query: str) -> str | None:
    q = query.strip()
    if re.match(r"^https?://\S+$", q, re.IGNORECASE):
        return q
    if re.match(r"^[a-z0-9-]+(?:\.[a-z0-9-]+)+(?:/\S*)?$", q, re.IGNORECASE):
        tld = q.split("/")[0].rsplit(".", 1)[-1].lower()
        if tld in {"com", "org", "net", "io", "dev", "br", "gov", "edu", "ai", "app", "co", "me", "gg", "tv"}:
            return f"https://{q}"
    return None
