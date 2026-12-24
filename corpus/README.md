# Annotation conformance corpus (layout draft)

Test files that every implementation of the [canonical model](../model.md) runs in CI:
the shared library and each of its bindings, and any app that keeps its own reader or
writer. Its job is to catch drift between implementations, so it comes before the
library ([plan](../plan.md), step 2).

So far: two NDP.view sets on CMU-1.ndpi, an ImageScope set on CMU-1-Small-Region.svs, an
old BioImagene file, DICOM bulk annotations from highdicom and IDC, and a 3DHISTECH
SlideViewer set on CMU-3.mrxs (see each format folder's README). The NDP.view and ImageScope sets
have expected JSON, made by `tools/reference_reader.py` and checked three ways: drawn
over the slide, against the viewers' snapshots, and against the measurements the viewers
show or store.

## Layout

```
corpus/
  slides.json             the slides annotations are made on: URL, checksum, license
  slides/                 the slides themselves, fetched, never committed (README inside)
  canonical/              documents in the canonical model
    <case>.json
  formats/                files in other formats, with what they should read as
    <format>/
      <slide>.<case>.<ext>             the file (e.g. .geojson, .xml, .ndpa)
      <slide>.<case>.expected.json     the canonical document it reads as
      <slide>.<case>.drops.json        what writing expected.json back to this format drops
      <slide>.<case>.<viewer>.png      the viewer's own rendering of the file, for checking
  geometry/               operation fixtures
    <operation>/
      <case>.json              input, parameters and expected results
  tools/
    fetch_slides.py       downloads slides.json into slides/ and checks them
    reference_reader.py   writes (or, with --check, checks) the expected JSON
                          (../schema/validate.py checks it's a valid document)
    check_dicom.py        checks every sample written as DICOM with dciodvfy (dicom3tools)
  SOURCES.md              where each file came from and under what license
```

`<slide>` is the slide's file name without its extension (`CMU-1-Small-Region`), so a
reader that needs slide geometry (NDPA) finds it as the slide's `geometry` in
`slides.json`, and tests run without the slide itself.

`<format>` is one of `geojson`, `qupath`, `wsi-viewer`, `aperio`, `ndpa`, `ventana`, and
later `asap`, `halo`, `histomicstk`, `sedeen`, `dicom`, `coco`.

A sample is usually one file. A SlideViewer sample is a folder,
`<slide>.<case>.slideviewer/`: SlideViewer saves annotations into the slide's own files,
so the sample is those files.

## Tests

**Canonical documents.** Each `canonical/<case>.json` is read and written back, and must
come out equal (see [Comparing documents](#comparing-documents)). The cases cover:

- every geometry type, including holes and multi-part shapes;
- classes (listed, hidden, and named by features but not listed);
- several layers, with every layer key, including `locked`;
- every property in the model, plus unknown properties of every JSON type, which must
  survive;
- shape hints that hold, and ones that don't (which readers must ignore);
- edge cases: empty layers, a class list with no features, fractional and negative
  coordinates, open and closed rings, numeric ids.

**Format reading.** Each format file reads as its `expected.json`, and every
`expected.json` is a valid document ([schema/](../schema/README.md)).

A sample of a slide that isn't public (its name's first part isn't in `slides.json`) is
read without slide geometry, and its `expected.json` has no slide block.

**Format writing.** Writing `expected.json` to the format, then reading it back, gives
`expected.json` minus what the format can't hold. The writer's report of what it dropped
must match `drops.json` (for a vendor's own sample, `[]`: nothing). Values a writer
recomputes, such as Aperio's stored `Length` and `Area`, are compared within 1%. Real-world
files aren't required to come back byte for byte.

**Bad input.** Files under `formats/<format>/bad/` must load what's valid and report the
rest, without crashing: features with no or broken geometry, unsupported types such as
`GeometryCollection`, truncated XML.

**Geometry.** Each fixture gives an input, an operation with parameters, and expected
results, as measurements rather than exact coordinates (implementations may differ in
vertex placement):

```json
{
  "operation": "union",
  "input": [ { "type": "Polygon", "coordinates": [ ... ] }, ... ],
  "params": {},
  "expect": { "area": 12345.0, "polygons": 1, "holes": 1, "tolerance": 1e-6 }
}
```

`tolerance` is relative to the expected area. Offsets and simplification may need looser
tolerances, set per fixture.

| `operation` | `input` | `params` |
|-------------|---------|----------|
| `union` | polygons and multipolygons | |
| `difference`, `intersection`, `symmetric-difference` | two areas, a then b | |
| `offset` | one area | `distance` (negative shrinks), `join` |
| `buffer` | one LineString or MultiLineString | `distance` (each side), `join`, `end` |
| `simplify` | one area or line | `tolerance` |
| `split` | one area, then the lines that cut it | |
| `predicates` | two geometries, a then b | |
| `distance` | two geometries | `units` |
| `select` | the region, then the items | `predicate`, `distance` (for `dwithin`), `units` |
| `bounds`, `centroid`, `point-on-surface`, `maximum-inscribed-circle` | one geometry | |
| `clip-by-rect` | one geometry | `rect`: `[x0, y0, x1, y1]` |
| `convex-hull`, `feret-diameter`, `minimum-rotated-rectangle`, `minimum-width`, `minimum-bounding-circle` | one geometry | `units` |
| `overlap` | two areas | `units`; expects `iou`, `dice`, `intersection` |
| `hausdorff-distance` | two geometries | `densify`, `units`; expects `distance` |
| `concave-hull` | one geometry | `ratio`; expects `area` |
| `is-valid`, `make-valid` | one geometry | expects `valid`, and for `make-valid` the `area` |
| `affine-transform` | one geometry | `matrix`: `[a, b, d, e, xoff, yoff]`; expects `bounds` and `area` |

- `join` is `round` (the default), `miter`, `square` or `bevel`; `miterLimit` defaults to 2.
- `end` is `round` (the default), `flat` or `square` (flat, extended past the ends by the
  distance).
- `units: {"mppX", "mppY"}` makes distances µm, with that many µm per pixel; without it
  they're pixels.
- `expect` measures the result in pixels: `area` (px²), `polygons`, `holes`, and
  `vertices` (every ring's distinct vertices, or a line's positions). Each is optional.
- `predicates` expects whether "a <predicate> b" holds for each of `intersects`,
  `disjoint`, `touches`, `within`, `coveredBy`, `contains`, `covers` and `equals`, with
  shapely's (OGC) meanings: shapely made these answers. `distance` expects `distance`;
  `select` expects the `indices` of the items for which "item <predicate> region" holds.
  The rest expect `bounds` (`[x0, y0, x1, y1]`), a `point` (`[x, y]`), `within` (the point is
  inside the shape: implementations may pick different points), `radius`, `length` (a
  clipped line's, the Feret diameter, the minimum width), or `area` (the hull's, the
  minimum rotated rectangle's). openscope-qt's operation tests (`tests/test_annotations.cpp`)
are the first source of cases: holes, multipolygons, touching edges, self-intersecting
input.

## Comparing documents

- JSON object key order doesn't matter.
- Coordinates match within 1e-6 px for formats stored in pixels, and within 1e-3 px for
  ones converted from physical units (NDPA).
- Rings are compared closed: readers close open rings ([model.md](../model.md#geometry)),
  so a ring matches whether or not the file repeated its first position.
- Numbers compare as numbers (`2` equals `2.0`).

## Runner contract

Each implementation ships a test, run in its CI, that walks the corpus at a pinned
commit of this repo and reports one line per case:

```
PASS formats/ndpa/one-of-each read
FAIL formats/aperio/holes write: drops differ (expected holes, got none)
SKIP formats/halo/basic read: format not supported
```

An implementation may skip whole formats it doesn't support, but not single cases
within a format it does.

## Files we can commit

- Files we make ourselves (in openscope-qt, ImageScope, NDP.view, QuPath, …), on our own
  or synthetic slides, with any personal paths and user names removed.
- Public files only when their license allows redistribution, recorded in `SOURCES.md`.
- **Never** files that carry patient information. Slides are never committed: they're
  public test slides listed in `slides.json` (GitHub refuses files over 100 MB anyway).
- Small files only. Large inputs for speed tests come from generators in `tools/`, run
  with a fixed seed.
