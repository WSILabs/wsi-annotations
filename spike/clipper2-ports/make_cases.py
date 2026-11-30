"""Write the spike's inputs, the same for every harness: correctness cases to out/cases.txt
and benchmarks (cases run more than once, timed) to out/bench.txt.

    python make_cases.py            # everything
    python make_cases.py --quick    # fewer random cases, smaller benchmarks

Case file format (one item per line, integers only, so both sides read the same input):

    CASE <name> <reps>
    OP bool <intersection|union|difference|xor> <evenodd|nonzero|positive|negative> <flat|tree>
    OP offset <delta> <miter|square|bevel|round> <polygon|joined|butt|square|round> <miterLimit> <arcTolerance>
    OP simplify <epsilon> <closed|open>
    S x y x y ...      a closed subject path
    O x y x y ...      an open subject path
    C x y x y ...      a clip path
    END

Sources: Clipper2's own test files (data/tests, from fetch_data.py), seeded random paths,
shapes like openscope-qt's (128-segment circles and freehand outlines, at its scale of
256 per pixel), very large coordinates; benchmarks on smooth outlines (like real
annotations), spiky worst cases and 100k shapes.
"""

import math
import random
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TESTS = HERE / "data" / "tests"
OUT = HERE / "out" / "cases.txt"
BENCH = HERE / "out" / "bench.txt"

CLIP_TYPES = ["intersection", "union", "difference", "xor"]
FILL_RULES = ["evenodd", "nonzero", "positive", "negative"]
JOINS = ["miter", "square", "bevel", "round"]
SCALE = 256  # openscope-qt's kScale


class Writer:
    def __init__(self, f):
        self.f, self.count = f, 0

    def case(self, name, op, subjects=(), opens=(), clips=(), reps=1):
        f = self.f
        f.write(f"CASE {name} {reps}\nOP {op}\n")
        for tag, paths in (("S", subjects), ("O", opens), ("C", clips)):
            for p in paths:
                f.write(tag + " " + " ".join(f"{x} {y}" for x, y in p) + "\n")
        f.write("END\n")
        self.count += 1


# ---- Clipper2's own test files ---------------------------------------------------

def load_clipper_tests(path):
    """Clipper2's format: CAPTION/CLIPTYPE/FILLRULE headers, then SUBJECTS, SUBJECTS_OPEN
    and CLIPS sections of one path per line."""
    tests, cur, section = [], None, None
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if s.startswith("CAPTION"):
            caption = s.split(":", 1)[1].strip()
            m = re.match(r"\d+", caption)  # names can't have spaces: keep the test number
            cur = {"caption": m.group(0) if m else str(len(tests) + 1), "S": [], "O": [], "C": []}
            tests.append(cur)
            section = None
        elif cur is None:
            continue
        elif s.startswith("CLIPTYPE"):
            v = s.split(":", 1)[1].strip().lower()
            cur["ct"] = v if v in CLIP_TYPES else None
        elif s.startswith("FILLRULE"):
            cur["fr"] = s.split(":", 1)[1].strip().lower()
        elif s.startswith("SOL_"):
            continue
        elif s.startswith("SUBJECTS_OPEN"):
            section = "O"
        elif s.startswith("SUBJECTS"):
            section = "S"
        elif s.startswith("CLIPS"):
            section = "C"
        elif s and section:
            nums = [int(n) for n in re.findall(r"-?\d+", s)]
            if len(nums) >= 2:
                cur[section].append(list(zip(nums[0::2], nums[1::2])))
    return tests


def clipper_suite(w):
    polys = load_clipper_tests(TESTS / "Polygons.txt")
    for t in polys:
        n = f"polygons/{t['caption']}"
        for out in ("flat", "tree"):
            w.case(f"{n}/{out}", f"bool {t['ct']} {t['fr']} {out}", t["S"], t["O"], t["C"])
        if t["S"]:
            for delta in (-7, 3, 15):
                for join in JOINS:
                    w.case(f"{n}/offset{delta}/{join}", f"offset {delta} {join} polygon 2 0", t["S"])
            w.case(f"{n}/simplify", "simplify 2.5 closed", t["S"])
    for t in load_clipper_tests(TESTS / "Lines.txt"):
        n = f"lines/{t['caption']}"
        w.case(f"{n}/flat", f"bool {t['ct']} {t['fr']} flat", t["S"], t["O"], t["C"])
        for end in ("butt", "square", "round"):
            for join in ("round", "miter"):
                w.case(f"{n}/buffer/{end}/{join}", f"offset 5 {join} {end} 2 0", (), t["O"])
        w.case(f"{n}/simplify", "simplify 2.5 open", (), t["O"])
    for name in ("PolytreeHoleOwner", "PolytreeHoleOwner2"):
        for t in load_clipper_tests(TESTS / f"{name}.txt"):
            w.case(f"{name}/tree", f"bool {t['ct']} {t['fr']} tree", t["S"], t["O"], t["C"])
            w.case(f"{name}/flat", f"bool {t['ct']} {t['fr']} flat", t["S"], t["O"], t["C"])


# ---- generated inputs ----------------------------------------------------------------

def random_path(rng, n, size, offset=(0, 0)):
    ox, oy = offset
    return [(rng.randint(0, size) + ox, rng.randint(0, size) + oy) for _ in range(n)]


def random_suite(w, seeds):
    for seed in range(seeds):
        rng = random.Random(seed)
        subj = [random_path(rng, rng.randint(3, 40), 800) for _ in range(rng.randint(1, 3))]
        clip = [random_path(rng, rng.randint(3, 40), 800) for _ in range(rng.randint(1, 3))]
        for ct in CLIP_TYPES:
            for fr in FILL_RULES:
                for out in ("flat", "tree"):
                    w.case(f"random/{seed}/{ct}/{fr}/{out}", f"bool {ct} {fr} {out}", subj, (), clip)
        for join in JOINS:
            w.case(f"random/{seed}/offset/{join}", f"offset 12 {join} polygon 2 0", subj)
        w.case(f"random/{seed}/open", f"bool intersection nonzero flat",
               (), [random_path(rng, rng.randint(2, 20), 800)], clip)


def ellipse(cx, cy, rx, ry, n=128):
    """openscope-qt's ring (Geometry.cpp ellipseRing), scaled to Clipper units, unclosed."""
    k = math.sqrt(2 * math.pi / (n * math.sin(2 * math.pi / n)))
    return [(round((cx + math.cos(2 * math.pi * i / n) * rx * k) * SCALE),
             round((cy + math.sin(2 * math.pi * i / n) * ry * k) * SCALE)) for i in range(n)]


def freehand(rng, cx, cy, r, n):
    """A wobbly hand-drawn loop that may cross itself, in Clipper units."""
    pts, a = [], 0.0
    for i in range(n):
        a = 2 * math.pi * i / n
        rr = r * (1 + 0.35 * math.sin(3 * a + rng.random()) + 0.15 * rng.uniform(-1, 1))
        pts.append((round((cx + math.cos(a) * rr) * SCALE), round((cy + math.sin(a) * rr) * SCALE)))
    return pts


def openscope_suite(w, count):
    for seed in range(count):
        rng = random.Random(10_000 + seed)
        cx, cy = rng.uniform(1000, 50000), rng.uniform(1000, 40000)
        a = [freehand(rng, cx, cy, rng.uniform(50, 400), rng.randint(50, 400))]
        b = [ellipse(cx + rng.uniform(-200, 200), cy + rng.uniform(-200, 200), rng.uniform(40, 300), rng.uniform(40, 300))]
        for ct in CLIP_TYPES:
            w.case(f"openscope/{seed}/{ct}", f"bool {ct} nonzero tree", a, (), b)
        for delta, join in ((25 * SCALE, "round"), (-10 * SCALE, "round"), (25 * SCALE, "miter"), (8 * SCALE, "square")):
            w.case(f"openscope/{seed}/offset{delta // SCALE}/{join}", f"offset {delta} {join} polygon 2 0", a + b)
        line = [p for p in freehand(rng, cx, cy, 300, 60)][:40]
        w.case(f"openscope/{seed}/buffer/round", f"offset {6 * SCALE} round round 2 0", (), [line])
        w.case(f"openscope/{seed}/buffer/butt", f"offset {6 * SCALE} miter butt 2 0", (), [line])
        w.case(f"openscope/{seed}/simplify", f"simplify {1.5 * SCALE} closed", a)


def large_suite(w, count):
    """Coordinates near the top of Clipper64's range (it allows about ±4.6e18 / 2)."""
    for seed in range(count):
        rng = random.Random(20_000 + seed)
        big = 10 ** rng.choice((12, 14, 15, 17))
        subj = [random_path(rng, rng.randint(3, 25), big, (-big // 2, -big // 2))]
        clip = [random_path(rng, rng.randint(3, 25), big, (-big // 2, -big // 2))]
        for ct in CLIP_TYPES:
            w.case(f"large/{seed}/{ct}", f"bool {ct} nonzero flat", subj, (), clip)


def smooth(rng, cx, cy, r, n):
    """A smooth outline, like a traced region: low-frequency wobble, no per-vertex noise."""
    waves = [(k, rng.uniform(0.02, 0.12) / k, rng.uniform(0, 2 * math.pi)) for k in range(2, 9)]
    pts = []
    for i in range(n):
        a = 2 * math.pi * i / n
        rr = r * (1 + sum(amp * math.sin(k * a + ph) for k, amp, ph in waves))
        pts.append((round((cx + math.cos(a) * rr) * SCALE), round((cy + math.sin(a) * rr) * SCALE)))
    return pts


def bench_suite(w, quick):
    n = 2_000 if quick else 10_000
    rng = random.Random(99)
    reps = 3 if quick else 5
    tag = f"{n // 1000}k"
    # Smooth outlines, like real annotations.
    a, b = [smooth(rng, 20000, 20000, 2000, n)], [smooth(rng, 21200, 20500, 1800, n)]
    for ct in CLIP_TYPES:
        w.case(f"bench/{tag}-smooth/{ct}", f"bool {ct} nonzero tree", a, (), b, reps=reps)
    w.case(f"bench/{tag}-smooth/offset-round", f"offset {20 * SCALE} round polygon 2 0", a, reps=reps)
    w.case(f"bench/{tag}-smooth/offset-miter", f"offset {20 * SCALE} miter polygon 2 0", a, reps=reps)
    w.case(f"bench/{tag}-smooth/simplify", f"simplify {2 * SCALE} closed", a, reps=reps)
    # Worst cases: spiky outlines that cross thousands of times, and a random path.
    sa, sb = [freehand(rng, 20000, 20000, 2000, n)], [freehand(rng, 20600, 20300, 1800, n)]
    for ct in ("intersection", "union"):
        w.case(f"bench/{tag}-spiky/{ct}", f"bool {ct} nonzero tree", sa, (), sb, reps=max(1, reps // 2))
    w.case(f"bench/{tag}-spiky/offset-round", f"offset {20 * SCALE} round polygon 2 0", sa, reps=max(1, reps // 2))
    w.case(f"bench/{n // 10}-vertex-random-selfintersecting/union",
           "bool union nonzero tree", [random_path(rng, n // 10, 10_000_000)], reps=reps)
    # Many shapes: a grid of overlapping 32-gons, like a slide full of detections.
    shapes = 10_000 if quick else 100_000
    side = int(math.sqrt(shapes)) + 1
    cells = [ellipse((i % side) * 20 + rng.uniform(-4, 4), (i // side) * 20 + rng.uniform(-4, 4), 12, 12, n=32)
             for i in range(shapes)]
    w.case(f"bench/{shapes // 1000}k-shapes/union", "bool union nonzero tree", cells, reps=1)
    w.case(f"bench/{shapes // 1000}k-shapes/offset-round", f"offset {3 * SCALE} round polygon 2 0", cells, reps=1)


def main(argv):
    quick = "--quick" in argv
    if not (TESTS / "Polygons.txt").exists():
        sys.exit("data/tests is missing: run fetch_data.py first")
    OUT.parent.mkdir(exist_ok=True)
    with OUT.open("w", encoding="ascii", newline="\n") as f:
        w = Writer(f)
        clipper_suite(w)
        random_suite(w, 50 if quick else 300)
        openscope_suite(w, 20 if quick else 150)
        large_suite(w, 20 if quick else 100)
    print(f"wrote {OUT.relative_to(HERE).as_posix()}: {w.count} cases")
    with BENCH.open("w", encoding="ascii", newline="\n") as f:
        w = Writer(f)
        bench_suite(w, quick)
    print(f"wrote {BENCH.relative_to(HERE).as_posix()}: {w.count} benchmarks")


if __name__ == "__main__":
    main(sys.argv[1:])
