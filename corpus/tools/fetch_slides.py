"""Download the corpus's slides (slides.json) into slides/, check them, and link
them into the formats/<format>/ folders that use them.

    python tools/fetch_slides.py            # all of them
    python tools/fetch_slides.py CMU-1.ndpi # just these

Slides already present with the right checksum are left alone. The copies in the
format folders are hard links (no extra disk space), or plain copies where the
file system can't link.
"""

import hashlib
import json
import os
import shutil
import sys
import urllib.request
from pathlib import Path

CORPUS = Path(__file__).resolve().parent.parent


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def place(src: Path, dst: Path) -> None:
    """Put src at dst: a hard link if possible, a copy otherwise."""
    if dst.exists():
        if os.path.samefile(src, dst):
            return
        if dst.stat().st_size == src.stat().st_size and sha256(dst) == sha256(src):
            return
        dst.unlink()
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


def main(names: list[str]) -> int:
    manifest = json.loads((CORPUS / "slides.json").read_text(encoding="utf-8"))
    slides = manifest["slides"]
    unknown = set(names) - {s["name"] for s in slides}
    if unknown:
        print("not in slides.json:", ", ".join(sorted(unknown)), file=sys.stderr)
        return 2
    out = CORPUS / "slides"
    out.mkdir(exist_ok=True)
    failed = 0
    for s in slides:
        if names and s["name"] not in names:
            continue
        path = out / s["name"]
        if not (path.exists() and path.stat().st_size == s["size"] and sha256(path) == s["sha256"]):
            print(f"fetching {s['name']} ({s['size'] / 1e6:.1f} MB)")
            part = path.with_name(path.name + ".part")
            urllib.request.urlretrieve(s["url"], part)
            if sha256(part) != s["sha256"]:
                print(f"BAD      {s['name']}: checksum differs", file=sys.stderr)
                part.unlink()
                failed += 1
                continue
            part.replace(path)
        for fmt in s.get("for", []):
            folder = CORPUS / "formats" / fmt
            folder.mkdir(parents=True, exist_ok=True)
            place(path, folder / s["name"])
        print(f"ok       {s['name']} -> {', '.join(s.get('for', [])) or 'slides/ only'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
