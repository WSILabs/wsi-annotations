"""Judge results against the mathematical answer, not against another implementation.

    python oracle.py                      # every out/results_cpp-*.txt
    python oracle.py cpp-2.0.1 cpp-3.0.0  # these (any results_<name>.txt)

For sample points, whether a point belongs to the true result is worked out from the
*inputs* alone, and compared with whether the implementation's output contains it:

  booleans      the point's winding number in the subjects and in the clips (exact integer
                arithmetic), the fill rule, then the clip type. Any input, crossing or not.
  round offsets of closed paths: in, if the point is in a path and (growing) or at least
                |delta| from its outline (shrinking); or within delta of an outline (growing).
  round buffers of open paths with round ends: in, if within delta of the line.
  other joins   only far from the outline, where every join type agrees.

A result on integers can't equal the true one exactly, so points within a tolerance of the
true boundary aren't judged: 2 units from an input edge for booleans (crossings are rounded
to integers), and 2 units plus 0.3% of delta (the default arc tolerance is 0.2%) around the
offset distance; 3 units when several closed paths are offset, as they are united first.

Not judged, because there is no single true answer:
  - offsets of paths that cross or touch themselves, or of paths wound both ways;
  - shrinking overlapping paths, at points where "shrink each, then unite" and "unite, then
    shrink" disagree (the harnesses unite first, so an error there would still show at the
    points where the two agree);
  - simplify, butt and square ends, open paths through booleans;
  - how a region is split into paths, and where vertices sit inside the tolerance.

Points: 600 uniform over the inputs' bounds (grown by the offset), and up to 1,500 beside
the vertices of the inputs and of every judged output, just outside the tolerance, where an
error is most likely. The same points for every implementation, seeded by the case name.

Writes out/oracle.tsv (one line per case and implementation) and prints a summary.
"""

import hashlib
import math
import os
import sys
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"
UNIFORM, TARGETED = 600, 1500
BOOL_TOL = 2.0
JOIN_REACH = {"round": 1.0, "bevel": 1.0, "square": math.sqrt(2.0), "miter": None}  # miter: its limit


# ---- reading -------------------------------------------------------------------------------

def read_cases(path):
    """Yields (name, op, subjects, opens, clips), paths as lists of (x, y)."""
    name = op = None
    paths = {"S": [], "O": [], "C": []}
    with open(path, encoding="ascii") as f:
        for line in f:
            tag, _, rest = line.rstrip("\n").partition(" ")
            if tag == "CASE":
                name, paths = rest.split()[0], {"S": [], "O": [], "C": []}
            elif tag == "OP":
                op = rest.split()
            elif tag in paths:
                v = rest.split()
                paths[tag].append((v[0::2], v[1::2]))
            elif tag == "END":
                yield name, op, paths["S"], paths["O"], paths["C"]


def read_results(path):
    """Yields (name, error, closed paths) in file order; tree nodes count as closed paths."""
    name, err, closed = None, None, []
    with open(path, encoding="ascii") as f:
        for line in f:
            tag, _, rest = line.rstrip("\n").partition(" ")
            if tag == "CASE":
                name, err, closed = rest, None, []
            elif tag == "ERR":
                err = rest
            elif tag == "P":
                v = rest.split()
                closed.append((v[0::2], v[1::2]))
            elif tag == "N":
                v = rest.split()[1:]
                closed.append((v[0::2], v[1::2]))
            elif tag == "END":
                yield name, err, closed


def to_ints(paths):
    return [np.array([[int(x), int(y)] for x, y in zip(xs, ys)], dtype=object).reshape(-1, 2) for xs, ys in paths]


# ---- geometry ------------------------------------------------------------------------------

def winding(q, path):
    """Winding number of each point in a closed path. Exact: int64 or Python integers."""
    if len(path) < 3:
        return np.zeros(len(q), dtype=np.int64)
    w = np.zeros(len(q), dtype=np.int64)
    a, b = path, np.roll(path, -1, axis=0)
    step = max(1, 4_000_000 // max(1, len(q)))
    qx, qy = q[:, 0][:, None], q[:, 1][:, None]
    for i in range(0, len(a), step):
        ax, ay, bx, by = a[i:i + step, 0], a[i:i + step, 1], b[i:i + step, 0], b[i:i + step, 1]
        cross = (bx - ax) * (qy - ay) - (by - ay) * (qx - ax)
        up = (ay <= qy) & (by > qy) & (cross > 0)
        down = (by <= qy) & (ay > qy) & (cross < 0)
        w += up.sum(axis=1).astype(np.int64) - down.sum(axis=1).astype(np.int64)
    return w


def winding_all(q, paths):
    w = np.zeros(len(q), dtype=np.int64)
    for p in paths:
        w += winding(q, p)
    return w


def nearest(q, path, closed):
    """Distance from each point to a path, and the nearest point on it (floats). With Python
    integers the cross and dot products are exact, so the distance is good to a rounding."""
    exact = path.dtype == object and q.dtype == object
    a = path if exact else path.astype(np.float64)
    q = q if exact else q.astype(np.float64)
    b = np.roll(a, -1, axis=0)
    if not closed:
        a, b = a[:-1], b[:-1]
    if len(a) == 0:
        a = b = (path if exact else path.astype(np.float64))[:1]
    best = np.full(len(q), np.inf)
    where = np.zeros((len(q), 2))
    step = max(1, 2_000_000 // max(1, len(q)))
    rows = np.arange(len(q))
    for i in range(0, len(a), step):
        a0, b0 = a[i:i + step], b[i:i + step]
        d = b0 - a0
        len2 = (d * d).sum(axis=1)
        rel = q[:, None, :] - a0[None, :, :]
        dot = (rel * d[None]).sum(axis=2)
        if exact:
            cross = (rel[..., 0] * d[None, :, 1] - rel[..., 1] * d[None, :, 0]).astype(np.float64)
            lf = len2.astype(np.float64)
            relb = (q[:, None, :] - b0[None, :, :]).astype(np.float64)
            relf, dotf = rel.astype(np.float64), dot.astype(np.float64)
            along = np.abs(cross) / np.sqrt(np.where(lf > 0, lf, 1.0))
            dist = np.where(dotf <= 0, np.hypot(relf[..., 0], relf[..., 1]),
                            np.where(dotf >= lf, np.hypot(relb[..., 0], relb[..., 1]), along))
            t = np.clip(dotf / np.where(lf > 0, lf, 1.0), 0.0, 1.0)
            near = a0.astype(np.float64)[None] + t[..., None] * d.astype(np.float64)[None]
        else:
            t = np.clip(dot / np.where(len2 > 0, len2, 1.0), 0.0, 1.0)
            near = a0[None] + t[..., None] * d[None]
            dist = np.hypot(q[:, None, 0] - near[..., 0], q[:, None, 1] - near[..., 1])
        k = dist.argmin(axis=1)
        dk = dist[rows, k]
        better = dk < best
        best[better] = dk[better]
        where[better] = near[rows, k][better]
    return best, where


def signed_area2(p):
    x, y = p[:, 0], p[:, 1]
    return int((x * np.roll(y, -1) - np.roll(x, -1) * y).sum())


def is_simple(p):
    """No two edges cross or touch, other than neighbours at their shared vertex."""
    n = len(p)
    if n < 3:
        return False
    if n > 3000:
        return False  # not worth the n² test: left unjudged
    a, b = p, np.roll(p, -1, axis=0)
    if ((a == b).all(axis=1)).any():
        return False

    def orient(o, d, pts):  # sign of (d) x (pts - o), all against all
        return np.sign(d[:, None, 0] * (pts[None, :, 1] - o[:, None, 1]) - d[:, None, 1] * (pts[None, :, 0] - o[:, None, 0]))

    d = b - a
    s1, s2 = orient(a, d, a), orient(a, d, b)   # edge i against edge j's ends
    i, j = np.triu_indices(n, k=1)
    apart = (j - i > 1) & ~((i == 0) & (j == n - 1))
    i, j = i[apart], j[apart]
    o1, o2, o3, o4 = s1[i, j], s2[i, j], s1[j, i], s2[j, i]
    proper = (o1 * o2 < 0) & (o3 * o4 < 0)
    lo, hi = np.minimum(a, b), np.maximum(a, b)
    boxes = (lo[i] <= hi[j]).all(axis=1) & (lo[j] <= hi[i]).all(axis=1)
    touching = boxes & ((o1 == 0) | (o2 == 0) | (o3 == 0) | (o4 == 0)) & (o1 * o2 <= 0) & (o3 * o4 <= 0)
    # neighbours folding back on each other
    k = np.arange(n)
    back = (orient(a, d, b)[k, (k + 1) % n] == 0) & ((d * np.roll(d, -1, axis=0)).sum(axis=1) < 0)
    return not (proper.any() or touching.any() or back.any())


# ---- the true answer -----------------------------------------------------------------------

def filled(w, rule):
    return {"evenodd": w % 2 != 0, "nonzero": w != 0, "positive": w > 0, "negative": w < 0}[rule]


def truth_bool(op, q, subj, clip):
    s, c = filled(winding_all(q, subj), op[2]), filled(winding_all(q, clip), op[2])
    inside = {"intersection": s & c, "union": s | c, "difference": s & ~c, "xor": s ^ c}[op[1]]
    margin = np.full(len(q), np.inf)
    for p in subj + clip:
        margin = np.minimum(margin, nearest(q, p, True)[0])
    return inside, margin > BOOL_TOL, margin, None


def truth_offset(op, q, subj, opens):
    delta, join, end = float(op[1]), op[2], op[3]
    size = abs(delta)
    tol = 2.0 + 0.003 * size
    reach = float(op[4]) if join == "miter" else JOIN_REACH[join]
    n = len(q)
    if opens and not subj:
        if end != "round" or join != "round":
            return None, None, None, "butt or square ends, or another join"
        d = np.full(n, np.inf)
        for p in opens:
            d = np.minimum(d, nearest(q, p, False)[0])
        return d <= size, np.abs(d - size) > tol, np.abs(d - size), None
    if opens or end != "polygon":
        return None, None, None, "open and closed paths together"
    if len(subj) > 1:
        tol += 1.0  # the harness unites the paths first, which rounds their crossings to integers
    areas = [signed_area2(p) for p in subj]
    if any(a == 0 for a in areas) or len({a > 0 for a in areas}) != 1:
        return None, None, None, "paths wound both ways, or empty"
    if not all(is_simple(p) for p in subj):
        return None, None, None, "a path crosses or touches itself"
    ins = [winding(q, p) != 0 for p in subj]
    near = [nearest(q, p, True) for p in subj]
    dist = [d for d, _ in near]
    margin = np.minimum.reduce([np.abs(d - size) for d in dist])
    if delta > 0:
        # In: inside a path, or (round joins) within delta of one. Out: beyond every join's reach.
        inside = np.zeros(n, dtype=bool)
        out = np.ones(n, dtype=bool)
        for i in range(len(subj)):
            inside |= ins[i] & (dist[i] > 2.0)
            if join == "round":
                inside |= dist[i] <= size - tol
            out &= ~ins[i] & (dist[i] >= reach * size + tol)
        return inside, inside | out, margin, None
    # Shrinking. In: inside a path and beyond every join's reach from its outline. Out: outside
    # every path; or (round joins) inside only paths whose outline is nearer than delta, at a
    # place where that outline is also the outline of the union.
    inside = np.zeros(n, dtype=bool)
    in_any = np.zeros(n, dtype=bool)
    undecided = np.zeros(n, dtype=bool)
    for i in range(len(subj)):
        in_any |= ins[i]
        inside |= ins[i] & (dist[i] >= reach * size + tol)
    out = ~in_any & (np.minimum.reduce(dist) > 2.0)
    if join == "round":
        confirmed = np.zeros(n, dtype=bool)
        for i in range(len(subj)):
            close = ins[i] & (dist[i] <= size - tol)
            undecided |= ins[i] & ~close & (dist[i] < reach * size + tol)
            if not close.any():
                continue
            pts = near[i][1][close]
            covered = np.zeros(len(pts), dtype=bool)
            for j in range(len(subj)):
                if j != i:
                    pj = subj[j].astype(np.float64)
                    covered |= (winding(pts, pj) != 0) | (nearest(pts, subj[j], True)[0] <= 2.0)
            c = np.zeros(n, dtype=bool)
            c[np.flatnonzero(close)[~covered]] = True
            confirmed |= c
        out |= in_any & ~inside & ~undecided & confirmed
    return inside, inside | out, margin, None


# ---- one case ------------------------------------------------------------------------------

def sample(name, bounds, grow, vertex_sets, ring):
    """Uniform points over the bounds and points on a ring beside vertices, as integers."""
    seed = int.from_bytes(hashlib.sha1(name.encode()).digest()[:8], "little")
    rng = np.random.default_rng(seed)
    (x0, y0), (x1, y1) = bounds
    g = int(grow)
    pts = [[int(rng.integers(0, max(1, x1 - x0 + 2 * g + 1))) + x0 - g,
            int(rng.integers(0, max(1, y1 - y0 + 2 * g + 1))) + y0 - g] for _ in range(UNIFORM)]
    verts = [v for vs in vertex_sets for v in vs]
    if verts:
        for k in rng.integers(0, len(verts), size=TARGETED):
            r, a = rng.uniform(ring[0], ring[1]), rng.uniform(0, 2 * math.pi)
            pts.append([int(verts[k][0]) + round(r * math.cos(a)), int(verts[k][1]) + round(r * math.sin(a))])
    box_area = (x1 - x0 + 2 * g + 1) * (y1 - y0 + 2 * g + 1)
    return np.array(pts, dtype=object).reshape(-1, 2), float(box_area)


def judge(name, op, subj_s, open_s, clip_s, outputs):
    """outputs: {implementation: (error, closed paths)}. Returns {implementation: row} or a reason."""
    kind = op[0]
    if kind == "simplify":
        return "simplify"
    subj, opens, clip = to_ints(subj_s), to_ints(open_s), to_ints(clip_s)
    if kind == "bool" and not subj and not clip:
        return "open paths only"
    inputs = [p for p in subj + opens + clip if len(p)]
    if not inputs:
        return "no input"
    outs = {impl: to_ints(paths) for impl, (err, paths) in outputs.items() if not err}
    allpts = np.concatenate(inputs)
    lo = (int(allpts[:, 0].min()), int(allpts[:, 1].min()))
    hi = (int(allpts[:, 0].max()), int(allpts[:, 1].max()))
    if kind == "offset":
        size = abs(float(op[1]))
        tol = 2.0 + 0.003 * size
        grow, ring = size * 2.5 + tol, (tol + 1.0, 4 * tol + 4.0)
    else:
        grow, ring = max(8.0, 0.05 * max(hi[0] - lo[0], hi[1] - lo[1])), (BOOL_TOL + 1.0, 4 * BOOL_TOL + 4.0)
    vertex_sets = inputs + [p for paths in outs.values() for p in paths if len(p)]
    q, box_area = sample(name, (lo, hi), grow, vertex_sets, ring)
    # Work from a local origin: int64 is exact while products fit, else Python integers.
    origin = np.array([lo[0] - int(grow), lo[1] - int(grow)], dtype=object)
    extent = max(hi[0] - lo[0], hi[1] - lo[1]) + 2 * int(grow) + 64
    exact = np.int64 if extent < 2 ** 30 else object

    def local(p):
        return (p - origin).astype(exact)

    q = local(q)
    subj, opens, clip = [local(p) for p in subj], [local(p) for p in opens], [local(p) for p in clip]
    if kind == "bool":
        inside, judged, margin, why = truth_bool(op, q, subj, clip)
    else:
        inside, judged, margin, why = truth_offset(op, q, subj, opens)
    if why:
        return why
    uniform = np.arange(len(q)) < UNIFORM
    rows = {}
    for impl, (err, _) in outputs.items():
        if err:
            rows[impl] = {"error": err}
            continue
        got = winding_all(q, [local(p) for p in outs[impl] if len(p) >= 3]) % 2 != 0
        wrong = judged & (got != inside)
        rows[impl] = {
            "judged": int(judged.sum()), "wrong": int(wrong.sum()),
            "missing": int((wrong & inside).sum()), "extra": int((wrong & ~inside).sum()),
            "wrong_uniform": int((wrong & uniform).sum()),
            "true_area": float((inside & uniform).sum()) / UNIFORM * box_area,
            "wrong_area": float((wrong & uniform).sum()) / UNIFORM * box_area,
            "depth": float(margin[wrong].max()) if wrong.any() else 0.0,
        }
    return rows


def work(args):
    part, parts, impls = args
    readers = {i: read_results(OUT / f"results_{i}.txt") for i in impls}
    done = []
    for index, (name, op, s, o, c) in enumerate(read_cases(OUT / "cases.txt")):
        outputs = {}
        for i in impls:
            rname, err, closed = next(readers[i])
            if rname != name:
                raise SystemExit(f"results_{i}.txt is out of step with cases.txt at {name}")
            outputs[i] = (err, closed)
        if index % parts == part:
            done.append((index, name, " ".join(op), judge(name, op, s, o, c, outputs)))
    return done


# ---- report --------------------------------------------------------------------------------

def group(name, op):
    suite = name.split("/", 1)[0]
    w = op.split()
    if w[0] == "bool":
        return f"{suite} boolean"
    if w[0] == "simplify":
        return f"{suite} simplify"
    what = "buffer" if w[3] != "polygon" else ("shrink" if float(w[1]) < 0 else "grow")
    return f"{suite} {what} {w[2]}"


def main(argv):
    impls = argv or sorted(p.stem[len("results_"):] for p in OUT.glob("results_cpp-*.txt"))
    if not impls:
        sys.exit("no results in out/: run run.py first")
    parts = max(1, int(os.environ.get("ORACLE_WORKERS", os.cpu_count() or 1)))
    with ProcessPoolExecutor(max_workers=parts) as pool:
        rows = sorted(r for chunk in pool.map(work, [(k, parts, impls) for k in range(parts)]) for r in chunk)

    lines = []
    out = lines.append
    skipped = defaultdict(int)
    table = defaultdict(lambda: defaultdict(lambda: defaultdict(float)))
    worst = defaultdict(list)
    with (OUT / "oracle.tsv").open("w", encoding="ascii", newline="\n") as f:
        f.write("case\top\timplementation\tjudged\twrong\tmissing\textra\ttrue_area\twrong_area\tdepth\tnote\n")
        for _, name, op, res in rows:
            if isinstance(res, str):
                skipped[f"{group(name, op)}: {res}"] += 1
                f.write(f"{name}\t{op}\t-\t\t\t\t\t\t\t\t{res}\n")
                continue
            g = group(name, op)
            for impl, r in res.items():
                t = table[g][impl]
                t["cases"] += 1
                if "error" in r:
                    t["errors"] += 1
                    f.write(f"{name}\t{op}\t{impl}\t\t\t\t\t\t\t\t{r['error']}\n")
                    continue
                f.write(f"{name}\t{op}\t{impl}\t{r['judged']}\t{r['wrong']}\t{r['missing']}\t{r['extra']}\t"
                        f"{r['true_area']:.6g}\t{r['wrong_area']:.6g}\t{r['depth']:.4g}\t\n")
                t["judged"] += r["judged"]
                t["wrong"] += r["wrong"]
                t["bad_cases"] += r["wrong"] > 0
                if r["wrong"]:
                    worst[impl].append((r["wrong"] / max(1, r["judged"]), name, r))
            if len(res) > 1 and all("error" not in r for r in res.values()):
                bad = tuple(i for i in impls if res[i]["wrong"] > 0)
                if bad:
                    table[g]["only " + bad[0] if len(bad) == 1 else "several wrong"]["bad_cases"] += 1

    out("==== against the true answer: cases with a wrong point / cases judged (wrong points per million judged) ====")
    out(f"{'suite and operation':<28}" + "".join(f"{i:>30}" for i in impls))
    total = defaultdict(lambda: defaultdict(float))
    for g in sorted(table):
        row = f"{g:<28}"
        for i in impls:
            t = table[g][i]
            for k, v in t.items():
                total[i][k] += v
            rate = 1e6 * t["wrong"] / t["judged"] if t["judged"] else 0.0
            row += f"{int(t['bad_cases']):>12} / {int(t['cases']):<6}({rate:>8.1f})"
        out(row)
    row = f"{'all':<28}"
    for i in impls:
        t = total[i]
        rate = 1e6 * t["wrong"] / t["judged"] if t["judged"] else 0.0
        row += f"{int(t['bad_cases']):>12} / {int(t['cases']):<6}({rate:>8.1f})"
    out(row)
    out("")
    if len(impls) > 1:
        out("==== cases where only one implementation has a wrong point ====")
        for g in sorted(table):
            only = {k: int(v["bad_cases"]) for k, v in table[g].items() if k.startswith("only ") or k == "several wrong"}
            if only:
                out(f"{g:<28}" + ", ".join(f"{k}: {v}" for k, v in sorted(only.items())))
        out("")
    for i in impls:
        if worst[i]:
            out(f"{i}: worst cases")
            for share, name, r in sorted(worst[i], reverse=True)[:10]:
                out(f"  {name}: {r['wrong']} of {r['judged']} points wrong ({r['missing']} missing, {r['extra']} extra), "
                    f"up to {r['depth']:.3g} units from the true boundary")
    out("")
    out("==== not judged (no single true answer) ====")
    for k in sorted(skipped):
        out(f"{skipped[k]:>7}  {k}")
    text = "\n".join(lines)
    print(text)
    (OUT / "oracle.txt").write_text(text + "\n", encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1:])
