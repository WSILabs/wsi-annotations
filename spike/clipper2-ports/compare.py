"""Compare the ports' results with the C++ Clipper2 versions'.

    python compare.py                      # everything in out/
    python compare.py go clipper2-rust     # these ports in detail (the matrix shows all)

Inputs: out/results_<name>.txt from run.py, where cpp-<version> are the C++ references and
the rest are ports, and out/bench_<name>.txt for benchmarks.

Each case gets the first of these that holds:
  identical      the same output, line for line
  reordered      the same paths and tree, in a different order or from another start vertex
  same-area      different paths, but the same total area and path count (within 1e-9)
  close          area within 1% of C++'s
  different      anything else
  unsupported    the port doesn't offer the operation (not counted as wrong)
  port-error     the port failed or panicked where C++ succeeded
  cpp-error      C++ failed where the port succeeded
  both-error     both failed

Each results file is first summarized once, in parallel: per case a hash of its output
lines, a hash of its order-free form (paths from their smallest vertex, sorted; tree nodes
with their parents), its area and path count, any error and its time. Comparisons then
use the summaries, so equal hashes mean "identical" or "reordered" exactly as if the paths
themselves were compared.

It prints a matrix of exact matches (every implementation against every C++ version, with
Clipper2's own polygon tests judged by their stored answers), then each port in detail
against the C++ version it matches best and against 2.0.1 (openscope-qt's), then the
benchmarks. Everything is also written to out/report.txt.
"""

import hashlib
import os
import re
import sys
from collections import Counter, defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"
ORDER = ["identical", "reordered", "same-area", "close", "different",
         "unsupported", "port-error", "cpp-error", "both-error"]


# ---- summarizing a results file ------------------------------------------------------------

def coords(text):
    v = list(map(int, text.split()))
    return list(zip(v[0::2], v[1::2]))


def canon(path):
    """A path from its smallest vertex, keeping its direction."""
    if not path:
        return ()
    i = path.index(min(path))
    return tuple(path[i:] + path[:i])


def area(path):
    s = 0
    n = len(path)
    for i in range(n):
        x1, y1 = path[i]
        x2, y2 = path[(i + 1) % n]
        s += x1 * y2 - x2 * y1
    return s / 2


def summarize_case(lines):
    """Hashes of the output and of its order-free form, total area (signed paths, or outers
    minus holes for trees) and path count."""
    closed, opened, nodes, stack = [], [], [], []
    total, count = 0, 0
    for tag, rest in lines:
        if tag == "P":
            p = coords(rest)
            closed.append(canon(p))
            total += area(p)
            count += 1
        elif tag == "L":
            opened.append(tuple(coords(rest)))
            count += 1
        elif tag == "N":
            depth, _, pts = rest.partition(" ")
            depth = int(depth)
            p = coords(pts)
            c = canon(p)
            del stack[depth - 1:]
            # The parent goes in as a digest: its full path, repeated for every child, made
            # the 100k-shape trees (one outer with thousands of holes) take tens of GB.
            nodes.append((depth, c, stack[-1] if stack else b""))
            stack.append(hashlib.sha1(repr(c).encode()).digest())
            a = abs(area(p))
            total += a if depth % 2 == 1 else -a
            count += 1
    form = repr((sorted(closed), sorted(opened), sorted(nodes))).encode()
    raw = "\n".join(f"{t} {r}" for t, r in lines).encode()
    return hashlib.sha1(raw).hexdigest(), hashlib.sha1(form).hexdigest(), abs(total), count


def summarize(path):
    """{case: {err, time, lines, shape, area, count}} for one results file."""
    results, cur, lines = {}, None, []
    with open(path, encoding="ascii") as f:
        for line in f:
            tag, _, rest = line.rstrip("\n").partition(" ")
            if tag == "CASE":
                cur, lines = {"err": None, "time": None}, []
                name = rest
            elif tag == "ERR":
                cur["err"] = rest
            elif tag == "TIME":
                cur["time"] = int(rest)
            elif tag == "END":
                cur["lines"], cur["shape"], cur["area"], cur["count"] = summarize_case(lines)
                results[name] = cur
            else:
                lines.append((tag, rest))
    return results


def load_all(paths):
    # Each worker holds one whole case as Python tuples; the 100k-shape benchmark cases
    # take hundreds of MB apiece, so many workers can exhaust memory. COMPARE_WORKERS overrides.
    workers = max(1, min(len(paths), int(os.environ.get("COMPARE_WORKERS", "2"))))
    with ProcessPoolExecutor(max_workers=workers) as pool:
        return dict(zip(paths, pool.map(summarize, paths)))


# ---- classifying ---------------------------------------------------------------------------

def classify(c, p, port):
    if p["err"] and p["err"].startswith("unsupported"):
        return "unsupported", p["err"]
    if c["err"] and p["err"]:
        return "both-error", f"C++: {c['err']}; {port}: {p['err']}"
    if p["err"]:
        return "port-error", p["err"]
    if c["err"]:
        return "cpp-error", c["err"]
    if c["lines"] == p["lines"]:
        return "identical", ""
    if c["shape"] == p["shape"]:
        return "reordered", ""
    (ca, cn), (pa, pn) = (c["area"], c["count"]), (p["area"], p["count"])
    rel = abs(ca - pa) / max(ca, 1e-300) if ca or pa else 0.0
    detail = f"area C++ {ca:.6g} {port} {pa:.6g} (rel {rel:.2e}), paths C++ {cn} {port} {pn}"
    if cn == pn and rel <= 1e-9:
        return "same-area", detail
    if rel <= 0.01:
        return "close", detail
    return "different", detail


# ---- Clipper2's own expected answers --------------------------------------------------

def area_tolerance(n):
    """TestPolygons.cpp's per-test area tolerances, relative to the measured area."""
    if n in (19, 22, 23, 24): return 0.5
    if n == 193: return 0.2
    if n == 63: return 0.1
    if n == 16: return 0.075
    if n == 26: return 0.05
    if n in (15, 52, 53, 54, 59, 60, 64, 117, 119, 184): return 0.02
    return 0.01


def count_tolerance(n):
    """TestPolygons.cpp's per-test path-count tolerances."""
    if n in (120, 121, 130, 138, 140, 148, 163, 165, 166, 167, 168, 172, 173, 175, 178, 180): return 5
    if n == 126: return 3
    if n in (16, 27, 181) or 120 <= n <= 184: return 2
    if n in (23, 45, 87, 102, 111, 113, 191): return 1
    return 0


def stored_answers():
    answers, cap = {}, None
    path = HERE / "data" / "tests" / "Polygons.txt"
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if s.startswith("CAPTION"):
            cap = int(re.match(r"\d+", s.split(":", 1)[1].strip()).group(0))
            answers[cap] = {}
        elif s.startswith("SOL_AREA"):
            answers[cap]["area"] = int(s.split(":")[1])
        elif s.startswith("SOL_COUNT"):
            answers[cap]["count"] = int(s.split(":")[1])
    return answers


def stored_failures(results, answers):
    """Polygons.txt's stored area and count, judged the way Clipper2's own C++ test does:
    an independent answer, so a difference from C++ can be called right or wrong."""
    fails = []
    for n, want in answers.items():
        r = results.get(f"polygons/{n}/flat")
        if r is None or r["err"]:
            fails.append(f"{n}: {r['err'] if r else 'no result'}")
            continue
        a, c = r["area"], r["count"]
        bad = []
        if want.get("area", 0) > 0 and abs(a - want["area"]) > area_tolerance(n) * a:
            bad.append(f"area {a:g}, want {want['area']}")
        if want.get("count", 0) > 0 and abs(c - want["count"]) > count_tolerance(n):
            bad.append(f"{c} paths, want {want['count']}")
        if bad:
            fails.append(f"{n}: " + ", ".join(bad))
    return fails


# ---- report --------------------------------------------------------------------------------

# The C++ version each port says it follows (go-clipper2 doesn't say).
STATED_BASE = {"clipper2-rust": "cpp-1.5.4", "clipper2-rs": "cpp-b496b45", "clipper2": "cpp-f97d65d"}
MAIN_REF = "cpp-2.0.1"  # openscope-qt's version


def exact_share(ref, res, port):
    """Cases matching exactly (identical or reordered), of those the port supports."""
    counts = Counter(classify(ref[n], res[n], port)[0] for n in ref if n in res)
    comparable = sum(v for k, v in counts.items() if k != "unsupported")
    return counts["identical"] + counts["reordered"], comparable, counts["unsupported"]


def report_port(port, ref_name, ref, res, out):
    per_suite = defaultdict(Counter)
    examples = defaultdict(list)
    for name, c in ref.items():
        if name not in res:
            continue
        suite = name.split("/", 1)[0]
        op = next((k for k in ("offset", "buffer", "simplify") if f"/{k}" in name), "boolean")
        kind, detail = classify(c, res[name], port)
        per_suite[f"{suite} {op}"][kind] += 1
        if kind not in ("identical", "reordered", "unsupported") and len(examples[kind]) < 8:
            examples[kind].append(f"{name}: {detail}")
    out(f"==== {port} against {ref_name} ====")
    out(f"{'suite and operation':<28}" + "".join(f"{k:>12}" for k in ORDER))
    total = Counter()
    for suite in sorted(per_suite):
        total.update(per_suite[suite])
        out(f"{suite:<28}" + "".join(f"{per_suite[suite][k]:>12}" for k in ORDER))
    out(f"{'all':<28}" + "".join(f"{total[k]:>12}" for k in ORDER))
    for kind in ORDER[2:]:
        if examples[kind]:
            out(f"{kind}:")
            for e in examples[kind]:
                out(f"  {e}")
    out("")


def main(argv):
    result_paths = sorted(OUT.glob("results_*.txt"))
    bench_paths = sorted(OUT.glob("bench_*.txt"))
    loaded = load_all(result_paths + bench_paths)
    results = {p.stem[len("results_"):]: loaded[p] for p in result_paths}
    benches = {p.stem[len("bench_"):]: loaded[p] for p in bench_paths}
    refs = [n for n in results if n.startswith("cpp-")]
    ports = [n for n in results if not n.startswith("cpp-") and (not argv or n in argv)]
    answers = stored_answers()
    lines = []
    out = lines.append

    # Every implementation against every C++ version: share of exact matches.
    out("==== exact matches (identical or reordered), % of the cases each supports ====")
    out(f"{'':<16}" + "".join(f"{r:>14}" for r in refs) + f"{'own tests':>11}{'unsupported':>13}")
    best = {}
    for name in refs + [n for n in results if not n.startswith("cpp-")]:
        row, top, unsupported = f"{name:<16}", (-1.0, None), 0
        for r in refs:
            exact, comparable, unsupported = exact_share(results[r], results[name], name)
            share = 100.0 * exact / comparable if comparable else 0.0
            row += f"{share:>13.1f}%"
            if r != name and share > top[0]:
                top = (share, r)
        out(row + f"{len(stored_failures(results[name], answers)):>11}{unsupported:>13}")
        best[name] = top[1]
    out("own tests: how many of Clipper2's 195 polygon tests fail, judged by their stored answers")
    out("with TestPolygons.cpp's tolerances. unsupported: cases the port doesn't offer.")
    out("")

    # Each port in detail, against the C++ version it matches best and against 2.0.1.
    for port in ports:
        ref_name = best[port] or MAIN_REF
        stated = STATED_BASE.get(port)
        out(f"{port}: matches {ref_name} best" + (f" (it says it follows {stated})" if stated else ""))
        fails = stored_failures(results[port], answers)
        if fails:
            out(f"  fails {len(fails)} of Clipper2's own polygon tests: " + "; ".join(fails[:8])
                + (" ..." if len(fails) > 8 else ""))
        report_port(port, ref_name, results[ref_name], results[port], out)
        if ref_name != MAIN_REF:
            report_port(port, MAIN_REF, results[MAIN_REF], results[port], out)

    # Benchmarks.
    if benches:
        cols = [n for n in refs if n in benches] + [n for n in benches if not n.startswith("cpp-")]
        names = sorted({c for b in benches.values() for c in b})
        out("==== benchmarks: median ms (unsupported or failed: -) ====")
        out(f"{'benchmark':<44}" + "".join(f"{n:>14}" for n in cols))
        for case in names:
            row = f"{case:<44}"
            for n in cols:
                r = benches[n].get(case)
                row += f"{'-':>14}" if r is None or r["err"] else f"{r['time'] / 1e6:>14.1f}"
            out(row)
        if MAIN_REF in benches:
            out("")
            out(f"benchmark results against {MAIN_REF}:")
            for n in cols:
                if n == MAIN_REF:
                    continue
                kinds = Counter(classify(benches[MAIN_REF][c], benches[n][c], n)[0]
                                for c in names if c in benches[n] and c in benches[MAIN_REF])
                out(f"  {n:<14} " + ", ".join(f"{k} {v}" for k, v in sorted(kinds.items())))

    text = "\n".join(lines)
    print(text)
    (OUT / "report.txt").write_text(text + "\n", encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1:])
