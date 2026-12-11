"""Download the C++ Clipper2 versions the ports are compared with, and Clipper2's test data,
into data/ (git-ignored).

    python fetch_data.py

Each port follows a different C++ version, so each is built as its own reference:

  1.5.4       clipper2-rust's base
  2.0.1       the last release from AngusJohnson/Clipper2, which openscope-qt vendors
  f97d65d     the C++ inside clipper2c-sys 0.2.1 (the `clipper2` crate's wrapper)
  b496b45     clipper2-rs's base
  main        PolyClipping/Clipper2, where development moved after the original
              repository was archived (pinned below)

Files come from pinned commits through GitHub's API, and each is checked against its git
blob hash from the commit's tree. Files already downloaded and matching are kept.
"""

import hashlib
import json
import sys
import urllib.request
from pathlib import Path

DATA = Path(__file__).resolve().parent / "data"
REFS = {  # name -> (repository, commit)
    "1.5.4": ("AngusJohnson/Clipper2", "Clipper2_1.5.4"),
    "2.0.1": ("AngusJohnson/Clipper2", "21ebba05db8894f0c7217ad35ea518080f324946"),
    "f97d65d": ("PolyClipping/Clipper2", "f97d65d"),
    "b496b45": ("PolyClipping/Clipper2", "b496b45"),
    "main": ("PolyClipping/Clipper2", "884ba821abc002d895ce72dcc21fe139c207229f"),
    "3.0.0": ("PolyClipping/Clipper2", "Clipper2_3.0.0"),
}
LIB = "CPP/Clipper2Lib/"
TESTS = ("Tests/Polygons.txt", "Tests/Lines.txt", "Tests/PolytreeHoleOwner.txt", "Tests/PolytreeHoleOwner2.txt")
TEST_REF = "2.0.1"


def get(url):
    req = urllib.request.Request(url, headers={"User-Agent": "clipper2-ports-spike"})
    with urllib.request.urlopen(req) as r:
        return r.read()


def blob_sha(data):
    return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


def tree(repo, commit):
    t = json.loads(get(f"https://api.github.com/repos/{repo}/git/trees/{commit}?recursive=1"))
    return {e["path"]: e["sha"] for e in t["tree"] if e["type"] == "blob"}


def fetch(repo, commit, path, want, out):
    if out.exists() and blob_sha(out.read_bytes()) == want:
        return "have"
    data = get(f"https://raw.githubusercontent.com/{repo}/{commit}/{path}")
    if blob_sha(data) != want:
        raise SystemExit(f"MISMATCH {repo}@{commit} {path}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    return "fetched"


def main():
    for name, (repo, commit) in REFS.items():
        files = tree(repo, commit)
        wanted = {p: s for p, s in files.items() if p.startswith(LIB) and
                  (p.startswith(LIB + "include/clipper2/") or p.startswith(LIB + "src/")) and
                  p.endswith((".h", ".cpp"))}
        counts = {"have": 0, "fetched": 0}
        for path, sha in sorted(wanted.items()):
            counts[fetch(repo, commit, path, sha, DATA / f"clipper2-{name}" / path[len(LIB):])] += 1
        print(f"{name:<8} {repo}@{commit[:12]}: {len(wanted)} files ({counts['fetched']} fetched)")
        if name == TEST_REF:
            for path in TESTS:
                fetch(repo, commit, path, files[path], DATA / "tests" / Path(path).name)
            print(f"         tests: {', '.join(Path(p).name for p in TESTS)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
