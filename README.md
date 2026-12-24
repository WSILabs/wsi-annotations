# wsi-annotations

One annotation model for whole-slide images, readers and writers for the vendor formats,
and the conformance corpus they're tested against: the shared annotation library for
WSILabs apps (openscope-qt, wsi-viewer and others).

Status: a C++ core over Clipper2 3.0.0, with three targets, the C library
`libwsiannotations`, the Python package `wsiannotations` and a browser build of the
geometry (see [plan.md](plan.md), step 4), and Go bindings that compile the library with
cgo. It reads canonical JSON, plain and QuPath GeoJSON, Aperio XML,
NDPA, HALO XML, ASAP XML, HistomicsTK JSON, BioImagene XML, DICOM bulk annotations, and 3DHISTECH
SlideViewer's annotations from an MRXS slide (and SlideMaster's XML export);
writes canonical JSON, plain and QuPath GeoJSON, Aperio XML, NDPA, ASAP XML, HistomicsTK JSON and DICOM bulk
annotations; exports COCO JSON and label masks for machine learning; exchanges geometry as GeoJSON, WKB, WKT
and ragged arrays; and has the geometry operations in
[operations.md](operations.md). [formats.md](formats.md) has each format's rules. This work began in wsi-knowledge as
[WSILabs/wsi-knowledge#1](https://github.com/WSILabs/wsi-knowledge/issues/1), and its
history came with it.

## Building

```
cmake -S . -B build && cmake --build build && ctest --test-dir build   # C library, C++ tests, corpus
pip install ".[test]" && pytest                                         # Python wheel and its tests
emcmake cmake -S . -B build-js && cmake --build build-js                # browser build (Emscripten)
cd js && npm test
go test ./go/                                                           # Go package (cgo) and its tests
```

| Directory | What |
|-----------|------|
| `core/geometry/` | Clipper2 and the operations; no I/O, so it also builds for the browser |
| `core/` | The model and canonical JSON |
| `capi/` | `wsiannotations.h`, the C API: `libwsiannotations` |
| `python/` | The `wsiannotations` package: ctypes over the C library |
| `js/` | `@wsilabs/wsiannotations-geometry`: the geometry as WebAssembly |
| `go/` | The Go package `wsiannotations`: cgo bindings that compile the C library from these sources |
| `tests/` | C++ tests and the corpus runner |
| `fuzz/` | The readers' fuzz target (libFuzzer), run in CI |
| `third_party/` | Clipper2 3.0.0 ([PolyClipping](https://github.com/PolyClipping/Clipper2)), yyjson 0.13.0, pugixml 1.16, doctest 2.5.3, vendored unchanged |

## Contents

- [docs/python.md](docs/python.md): using the library from Python, by example. The
  examples run as tests. The [Python reference](https://wsilabs.github.io/wsi-annotations/)
  is generated from the docstrings.
- [docs/go.md](docs/go.md): using the library from Go.
- [CHANGELOG.md](CHANGELOG.md): what each release has.
- [plan.md](plan.md): goals, decisions so far, and the steps (spec, corpus, the
  Clipper2 spike that chose C++, library v1, vendor formats, adoption).
- [operations.md](operations.md): the geometry operations: every shapely/GEOS function,
  what the library does with it (has it, adds it, in what order, or leaves it out), and why.
- [model.md](model.md): the canonical model. Features with GeoJSON geometry in level-0
  pixels, an open property bag, layers and a class list.
- [schema/](schema/README.md): the model as a JSON Schema, and `validate.py`, which checks
  documents against it and against the rules a schema can't express.
- [formats.md](formats.md): what each format can and can't represent, how it reads into
  the model, and what writers drop.
- [corpus/](corpus/README.md): the conformance corpus. Samples made in each vendor's
  viewer, the expected JSON they read as, and the reference reader that produces it.
- Vendor format docs:
  - [aperio-annotation-format.md](aperio-annotation-format.md): Aperio ImageScope
    annotation XML, the COM object model and element/attribute schema.
  - [ndpa-annotation-format.md](ndpa-annotation-format.md): NDP.view `<slide>.ndpi.ndpa`
    XML, the `ndpviewstate` wrapper and per-type geometry (freehand, circle, pointer,
    linear measure, pin), with coordinates in nm from the slide center.

## Coordinates

The two vendors differ. **Aperio** stores level-0 image pixels, top-left origin, the
same as the canonical model. **Hamamatsu NDPA** stores nanometers from the slide center,
the origin shared with NDPI tags 65422/65423 (X/Y offset from slide center). Converting
NDPA to pixels needs the slide's MPP, size and center offset (see
[ndpa-annotation-format.md](ndpa-annotation-format.md) and [model.md](model.md#slide-geometry)).

## License

Copyright 2026 Toby C. Cornish. Source-available under the
[PolyForm Noncommercial License 1.0.0](LICENSE): free for any noncommercial use, including
by universities, charities, public research and health organizations, and government,
however they are funded. Commercial use needs a separate license. See
[WSILabs licensing](https://github.com/WSILabs/.github/blob/main/LICENSING.md) for what
counts as commercial and how to get a license.

The license covers the library, the C API, the Python package, the browser build, the
schema and the docs. Up to commit `d230e60` the repository was public under
GPL-3.0-or-later, and copies taken then keep that license. Bundled libraries keep their own licenses
(`third_party/`: Clipper2 BSL-1.0, pugixml and yyjson MIT, doctest MIT), and so do the
corpus's public samples ([corpus/SOURCES.md](corpus/SOURCES.md): MIT and CC BY 4.0).

## Related

In [wsi-knowledge](https://github.com/WSILabs/wsi-knowledge):

- The earlier annotation code (2011–2023), the problems it ran into and what's worth
  carrying over: [annotations/prior-art/](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/README.md).
- The NDPA origin is shared with Hamamatsu image metadata:
  [hamamatsu-formats.md](https://github.com/WSILabs/wsi-knowledge/blob/master/file-formats/hamamatsu-formats.md) and
  [ndpi-tag-reference.md](https://github.com/WSILabs/wsi-knowledge/blob/master/file-formats/ndpi-tag-reference.md).
- The Aperio annotation schema pairs with
  [aperio-formats.md](https://github.com/WSILabs/wsi-knowledge/blob/master/file-formats/aperio-formats.md).
