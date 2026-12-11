# Spike: is go-clipper2 good enough?

Step 3 of the [plan](../../plan.md): can the library's core be **Go**, using
[bolom009/go-clipper2](https://github.com/bolom009/go-clipper2), a pure-Go port of
Clipper2? The decision rule: if it matches C++ Clipper2 on the corpus, with no crashes and
acceptable speed, the core is Go; otherwise Rust.

**Findings so far (2026-11-29):** as it stands, it doesn't match C++ Clipper2; see
[Results](#results). The decision isn't made.

**Update (2026-11-30):** the Rust options went through the same harness, against five C++
versions (1.5.4, 2.0.1, b496b45, f97d65d, main); see [Rust results](#rust-results). The
two pure-Rust ports are faithful; the options for the core (Go, Rust, C++) are compared in
the [plan](../../plan.md#options-for-the-core).

## Method

Differential testing: the same inputs go through C++ Clipper2 **2.0.1**, the version
openscope-qt vendors (the source here is identical to its copy), and through go-clipper2,
and the outputs are compared case by case.

go-clipper2 is tested at **master (1df08bf, 2025-10-31)**, two commits past its latest
tag, v1.3.0. In v1.3.0 a PolyTree's nodes don't keep their polygons at all (`AddChild`
discards the path), so every tree result is empty geometry; master fixes that, but the
fix was never tagged.

Each side runs the calls openscope-qt makes (`src/Geometry.cpp`): `Clipper64` booleans to
flat paths and to a `PolyTree64`, `ClipperOffset` with each join and end type (miter limit
2, arc tolerance 0), and `SimplifyPaths`, on integer coordinates. Library defaults match
on both sides (preserve collinear on for booleans and off for offsets, no reversal).

Closed paths are united (NonZero) before they are offset, as wsi-annotations and
openscope-qt do: Clipper2 offsets each path on its own, so shrinking paths that overlap
leaves pieces of the overlap out. The offset rows in the tables below were measured before
the harnesses did that, on the paths as given.

| Inputs | What |
|--------|------|
| `polygons` | Clipper2's own `Polygons.txt` (195 tests), each as flat paths and as a tree, plus offsets at −7, 3 and 15 with every join, and simplify. |
| `lines` | Clipper2's `Lines.txt` (16 tests): open paths clipped, buffered with each end type, simplified. |
| `PolytreeHoleOwner`, `PolytreeHoleOwner2` | Clipper2's hole-ownership tests, as a tree. |
| `random` | Seeded random self-intersecting paths: every clip type × every fill rule, flat and tree, offsets with every join, an open path clipped. |
| `openscope` | Shapes like openscope-qt's, at its scale of 256 per pixel: 128-segment circles and freehand outlines; booleans to a tree with NonZero, offsets in and out, line buffers, simplify. |
| `large` | Coordinates from 10¹² to 10¹⁷, within Clipper64's range. |
| `bench` | Timing: two 10k-vertex outlines (all four booleans to a tree, offsets, simplify), a self-intersecting path, and 100k overlapping 32-gons (union, offset). Median of several runs, the operation only. |

Each case is classed `identical` (line for line), `reordered` (same paths from another
start vertex or in another order), `same-area` (other paths, same area and count),
`close` (area within 1%), `different`, or an error on one or both sides. Clipper2's
**stored answers** for `Polygons.txt` are also checked, with the per-test tolerances of
Clipper2's own `TestPolygons.cpp`: they're independent of both sides, so they say which
side is wrong when the two differ.

## Running it

```
python fetch_data.py     # Clipper2 sources and tests into data/, checked by git blob hash
build.cmd                # bin/harness_cpp-<version>.exe (MSVC /O2), harness_go.exe, harness_rust.exe
python make_cases.py     # out/cases.txt and out/bench.txt (--quick: fewer, smaller)
python run.py            # every harness: cases in parallel, then benchmarks one at a time
python compare.py        # prints the tables and writes out/report.txt
```

`compare.py` keeps memory per case small (tree parents are hashed, not copied); an
earlier version needed tens of GB on the 100k-shape trees. `COMPARE_WORKERS` (default 2)
sets how many results files are summarized at once.

The full run takes about 35 minutes (both sides), most of it the 100k-shape benchmarks; `--quick` takes about a minute.

## Results

Full run, 2026-11-29: 16,217 cases on Windows (MSVC 2026 `/O2`, Go 1.26.1). Neither side
crashed or reported an error.

| | Cases | Share |
|---|---:|---:|
| Identical to C++ | 856 | 5.3% |
| Same paths reordered, or same area and count | 383 | 2.4% |
| Within 1% of C++'s area | 13,709 | 84.6% |
| Different | 1,259 | 7.8% |

By operation:

| Operation | What go-clipper2 does |
|-----------|-----------------------|
| **Booleans** | **Fails 32 of Clipper2's own 195 polygon tests** (C++ passes all 195), judged by the stored answers and C++'s own tolerances. Some are far off: test 42 keeps 33,762 of 74,670 area units, test 16 238.5 of 376. On random input most results are within 1% but not the same: a faithful port of an integer algorithm should match exactly, so its intersection points or edge handling differ from C++'s. |
| **Large coordinates** | 394 of 400 cases differ (10¹²–10¹⁷, all within Clipper64's range); some intersections come back empty. Likely an overflow in 64-bit products that C++ guards against; not traced. |
| **Offsets** | Mostly within 1%; **bevel joins** are often off by more than 1% (up to 8% in the examples). |
| **Open-path buffers** | **All 396 differ.** A 2-point line buffered by 5 gives nothing (C++: the 10 × 2 rectangle); round caps on openscope-style lines are about 4% too small. |
| **PolyTree** | Works on master; in the tagged v1.3.0 nodes carry no polygons. Open paths given to a tree execute are never returned (the API even types them as `PathsD`). Offsets can't produce a tree at all (`Execute64` only), unlike C++. |
| **Simplify** | Identical in 360 of 361 cases. |

**Speed.** Medians, operation only:

| Benchmark | C++ | Go | Go / C++ |
|-----------|----:|---:|---:|
| two 10k-vertex outlines, intersection | 5.80 s | 5.78 s | 1.00 |
| … union | 9.86 s | 9.24 s | 0.94 |
| … difference | 1.23 s | 4.26 s | 3.46 |
| … xor | 1.65 s | 8.01 s | 4.85 |
| 10k-vertex self-intersecting path, union | 0.46 s | 0.52 s | 1.13 |
| 10k-vertex outline, round offset | 3.75 s | 3.81 s | 1.02 |
| … miter offset | 0.54 s | 0.55 s | 1.01 |
| 100k overlapping 32-gons, union to a tree | 169 s | 151 s | 0.90 |
| … round offset | 99.6 s | 84.8 s | 0.85 |

Go's speed would be acceptable: level with C++ except difference and xor. The absolute
times are **not** representative of annotations: the generated 10k-vertex "outlines" are
spiky, so the two cross thousands of times, and the 100k shapes overlap into one
region with many holes. Real outlines are smoother. Why the 100k-shape union is that
slow in C++ too wasn't investigated; it matters for openscope-qt's "unite all" and is
worth a separate look.

**Maintenance.**

- One maintainer (33 of 36 commits); last commit 2025-10-31; no issues ever filed.
- The PolyTree fix is on master but untagged, so pinning a release gets a broken tree.
- Its 23 tests don't use Clipper2's test data, which is why the failures above went unseen.
- It exports the engine's internals (`Active`, `OutPt`, `LocalMinima`, …) as public API,
  and depends on a decimal-arithmetic package.
- Upstream Clipper2 was archived in October 2026 (2.0.1 is final), so a port has a fixed
  target; that would make fixing this one feasible, but it's a port to re-verify, not one
  to adopt.

**epit3d/goclipper2** isn't a port: it's cgo bindings over `clipper2c`, shipping prebuilt
DLLs that need MinGW's runtime. That's the C dependency the Go option was meant to avoid.

## Rust results

Full run, 2026-11-30: the same 16,217 cases, plus C++ at 1.5.4, b496b45, f97d65d and
upstream's unreleased `main`. 1.5.4 and 2.0.1 give identical output; `main` is a different
engine (7% exact with 2.0.1, fails 15 of Clipper2's own tests). Exact means identical or
reordered.

| | Follows | Exact with its base | Exact with 2.0.1 | Own tests | Large coordinates | openscope-style |
|---|---|---:|---:|---|---|---|
| `clipper2-rust` 1.3.0 | 1.5.4 | 91.9% | 91.9% | fails 1 (168) | 324 exact, 76 same area | all 1,650 exact |
| `clipper2-rs` 0.3.0 | b496b45 | 92.5% | 89.8% | fails 1 (168) | all 400 exact | all 1,650 exact |
| `clipper2` 0.6.1 (C++ bindings) | f97d65d | 98.7% of supported | 95.5% | fails 0 | 324 exact, 76 same area | booleans unsupported (5,913 cases in all) |
| `i_overlay` 9.2.1 | (own algorithm) | — | 1.9% | fails 77 | — | no offsets or buffers |
| go-clipper2 | — | — | 5.3% | fails 32 | 394 wrong | 300 buffers wrong |

- Against their stated bases, the pure-Rust ports have no case differing by more than
  1% in area; everything not exact is within 1% (usually 0.01%), mostly random
  self-intersecting booleans, and in the same places in both ports. That suggests one
  shared numeric detail rather than porting bugs; not traced yet.
- `clipper2` lacks booleans to a tree and open-path clipping, and some simplify results
  differ. `i_overlay` can't match exactly and has no Clipper-style offsets.

**Speed**, medians:

| Benchmark | C++ 2.0.1 | `clipper2-rs` | `clipper2-rust` | Go | `i_overlay` |
|---|---:|---:|---:|---:|---:|
| 10k-vertex smooth outlines, booleans | 1.8–3.5 ms | 3.3–5.4 ms | 5.2–7.9 ms | 7.6–10.8 ms | 8.2–9.5 ms |
| … round offset | 9.8 ms | 16.3 ms | 21.0 ms | 30.0 ms | — |
| 10k-vertex spiky outlines, union | 11.7 s | 7.5 s | 10.2 s | 10.0 s | 1.0 s |
| 100k shapes, union | 193 s | 77 s | 113 s | 161 s | 6.9 s |
| 100k shapes, round offset | 109 s | 40 s | 61 s | 84 s | — |

On the 13 benchmark outputs, `clipper2-rust` is identical to 2.0.1 in all 13 and
`clipper2-rs` in 12. The full tables are in `out/report.txt` after a run.

## Next

No decision yet (the user's call; options in the [plan](../../plan.md#options-for-the-core)). Open:

- Trace one of the Rust ports' "close" cases: a shared numeric choice or a bug?
- Revisit go-clipper2's deficiencies: where each comes from, and what fixing them would take.
