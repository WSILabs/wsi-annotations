# Unified annotations: plan

One annotation model, one format library and one conformance corpus for all WSILabs
apps, so annotation handling doesn't drift apart the way the two C wrappers around
opentile-go did (WSILabs/opentile-go#120). Tracked in
[WSILabs/wsi-knowledge#1](https://github.com/WSILabs/wsi-knowledge/issues/1).

**Status (2026-11-30):** spec and corpus; the core language is decided (C++). The model is at draft 1, with its open questions
settled ([model.md](model.md)). The corpus has ImageScope and NDP.view samples with their
expected JSON and a reference reader ([corpus/](corpus/README.md)). The earlier attempts are
summarized in [prior-art](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/README.md).
This repo was split out of wsi-knowledge on 2026-11-29, before the spike, so the schema,
writers and spike land where the library will live. The spike (step 3) is done.

## Decisions so far

| Question | Decision |
|----------|----------|
| What the library is for | Reading and writing every annotation format through one model. Shape operations are an optional extra. |
| Partial use | An app may use only the model and I/O and keep its own geometry. openscope used to keep its own Clipper2 code for its interactive tools; since 2026-12-26 it uses the library's geometry, and calls Clipper2 directly only to clip shapes for display (`RectClip`, much faster than a general intersection). |
| Operations nobody has thought of | Interop rather than plugins: hand geometry to the libraries people already use and take the result back without losing properties, classes or layers. That means `__geo_interface__`/shapely in Python, and WKB and GeoJSON in the C API and Go. |
| Coordinates | Level-0 pixels, top-left origin, y down. Physical units only where a format demands them, converted with the slide's geometry. |
| Where formats are implemented | Only in the library. Apps don't grow their own vendor readers (WSILabs/openscope-qt#2 points here). |
| Slidebox (web) | Import, export and batch operations run server side through the library; the browser speaks canonical GeoJSON. Interactive editing (brush and eraser, cutting along a line, live buffers) is probably coming (2026-11-30) and needs geometry in the browser, since a server round trip per mouse move is too slow: the library's geometry module, built with Emscripten, so browser and server run the same Clipper2. Never a separate JavaScript geometry library, and no file readers in the browser. |
| Geometry engine | **Clipper2**, not GEOS (2026-11-30). GEOS is GIS software (a port of JTS, LGPL 2.1); Clipper2 is built for clipping and offsetting drawn shapes, works on integers (no rounding failures, which the prior art hit in GEOS: `poly.buffer(-0.1)` to keep polygonize working), is Boost-licensed (static linking and WASM are free of conditions) and is what openscope uses. What GEOS has and Clipper2 doesn't is added on top, starting with what the prior-art Python code used (step 4, operations); more as needed. Python users reach the rest of GEOS through shapely. |
| Core language | **C++**, over Clipper2 vendored (2.0.1 when decided; 3.0.0 from PolyClipping since #54, after the original repository was archived), behind the C API `libwsiannotations` (decided 2026-11-30, step 3). Geometry is then openscope's by construction, and the languages keep their roles: Go for slide formats and tools, C++ for the desktop app and geometry. Rust was the alternative and would have been the only Rust in WSILabs. |
| Layers and classes | **Separate concepts, both kept** (2026-12-02). A class is what a feature *is* (tumor, stroma: meaning, ML labels, codes); a layer is how the work is organized and where it came from (who or what drew it, which pass or model run), and is also a display group (visibility, lock, order). The same class appears in many layers and a layer holds many classes. Apps may hide either or both for a simpler experience (openscope, by a setting: one layer, no classes, or neither, turned back on at any time or case by case); hiding is presentation only, so the file keeps both and nothing is lost. |
| Library repo | This one, `wsiannotations` (`wsi-annotations` until 2026-12-24, like `wsireader` and `wsitools` since), created early (2026-11-29) so the spec, corpus and code share one history. The C library is released as `libwsiannotations`, the way opentile-go releases libopentile. |
| Versions | **The spec is versioned on its own** (CHANGELOG.md): the library, C API, Python package and browser build share one version, and several library versions read the same spec version (`wsiAnnotations.version`, 1.0). An additive change is a minor spec version (1.1), with its own schema file, and 1.0 files stay valid. |

## Consumers

Expected in the next few months:

| Consumer | Language | Uses |
|----------|----------|------|
| openscope | C++ (`wsiannotations_core`) | I/O, model and geometry (`wsiannotations::geometry`) |
| Slidebox | server side | I/O and occasional operations |
| Slidebox editing (probable) | browser (WASM) | Geometry only, for interactive editing |
| Python tooling (e.g. wsi-annotation-tools) | Python | I/O, model, operations, shapely interop |
| Go services | Go | I/O and model |

## Steps

### 1. Canonical model spec: [model.md](model.md)

- [x] First draft from what openscope reads and writes today.
- [x] Settle the open questions in model.md (draft 1, 2026-11-29).
- [x] A JSON Schema for the document ([schema/](schema/README.md)), checked against the corpus
      by `schema/validate.py`, with the rules the schema can't express (2026-11-29).
- [x] Per-format gap tables: [formats.md](formats.md), "Summary" (2026-12-01: every format
      read so far), and each format's Reading and Writing sections.
- [x] **Settle 1.0's scope** (2026-12-04, item by item with the maintainer). In 1.0: class
      and layer defined (model.md, "Classes and layers"); provenance on layers; codes on
      classes (`category`, `code`, `modifiers`, each with `schemeVersion` and one level of
      `equivalents`; no category required, DICOM's writer fills one in); color follows
      meaning (the class's color is the usual one, the layer's a fallback, the class list
      the only place for a class color), and every color `#rrggbb`, feature colors
      included (QuPath's `[r, g, b]` only in the QuPath writer). Deferred: the rest of
      step 7. Dropped: "hidden is not dropped" (an app's simplified view is for authoring
      only, so it's the app's concern, not the format's).
- [x] Tag v1 of the spec: `spec-1.0` (2026-12-04), on the maintainer's approval.

### 2. Conformance corpus: [corpus/](corpus/README.md)

The corpus comes before the library: it catches drift even if some app ends up with its
own implementation.

- [x] Canonical documents covering every geometry type, holes, multi-part shapes, classes,
      layers and unknown properties: `schema/tests/valid/` (`every-key.json`), with the
      invalid cases in `schema/tests/invalid/`.
- [x] Format samples with their expected canonical JSON. **Done** for Aperio, NDPA, HALO,
      ASAP, HistomicsTK, BioImagene, DICOM, QuPath GeoJSON and wsi-viewer (#44,
      2026-12-06), 3DHISTECH SlideViewer (2026-12-12; the library reads it from
      2026-12-13), and plain GeoJSON (hand-written, 2026-12-24; its writer is tested in
      `tests/test_json.cpp`).
- [x] Geometry fixtures with expected results for each operation (`corpus/geometry/`, one
      folder per operation).
- [x] A small runner contract (what a binding must report): corpus/README.md, "Runner
      contract".

### 3. Spike: is pure-Go Clipper2 good enough?

[bolom009/go-clipper2](https://pkg.go.dev/github.com/bolom009/go-clipper2) claims to be a
pure-Go port of Clipper2, the engine openscope uses. Go's other options buffer only
through GEOS via cgo.

- [x] Correctness: Clipper2's own test cases and generated cases (random, openscope-style,
      large coordinates), compared with C++ Clipper2 2.0.1 on the same input. Booleans,
      offsets with every join and end type, simplify, PolyTree output.
- [x] Speed: 10k-vertex polygons and 100k shapes, against C++ Clipper2.
- [x] Maintenance: activity, open issues, test coverage, license.
- [x] Find out what epit3d/goclipper2 is: cgo bindings with prebuilt DLLs, not a port.

**Decision rule:** if go-clipper2 matches C++ Clipper2 on the corpus, with no crashes and
acceptable speed, the core is **Go** (one toolchain and C API build, shared with
opentile-go). Otherwise it's **Rust** (PyO3 wheels, a cbindgen header, clean WASM). Added 2026-11-30: a
third option, a **C++** core over Clipper2 2.0.1 itself, compared below with the other two.

**Findings so far (2026-11-29), no decision yet:** go-clipper2 fails 32 of Clipper2's own
195 polygon tests (C++ passes all), gets every open-path buffer and nearly every
large-coordinate case wrong, and its PolyTree fix is untagged. It doesn't crash, and its
speed is close to C++'s. Details and the harness: [spike/clipper2-ports/](spike/clipper2-ports/README.md).

- [x] The Rust options through the same harness: `clipper2-rust`, `clipper2-rs`,
      `clipper2` (over the C++), `i_overlay`.
- [x] Decide: **C++** (2026-11-30). The Rust ports were close to C++ but not exact, and
      Rust would have been an island: WSILabs has no other Rust project (and no
      coherent cross-platform Rust GUI toolkit). C++ shares openscope's
      language and Clipper2, and the vcpkg/MinGW pipeline opentile-go already uses for
      C++ codecs. The cost is memory safety on untrusted files, covered by fuzzing every
      reader and running tests under sanitizers. Dropped as moot: tracing the Rust ports'
      "close" cases and fixing go-clipper2.

**Rust results (2026-11-30, full run of 16,217 cases):** the two pure-Rust ports are
faithful. Against the C++ version each says it follows, neither has a single result that
differs by more than 1% in area; most are identical. Every openscope-style case (1,650) matches 2.0.1
exactly in both. The rest are "close" (usually within 0.01%), mostly random
self-intersecting booleans, in the same places in both ports, which points to one shared
numeric detail rather than porting bugs (not traced yet).

| | Follows | Exact with 2.0.1 | Clipper2's own tests | Large coordinates (400) |
|---|---|---:|---|---|
| `clipper2-rust` 1.3.0 | 1.5.4 (same output as 2.0.1) | 91.9% | fails 1 (168) | 324 exact, 76 same area |
| `clipper2-rs` 0.3.0 | b496b45 | 89.8% (92.5% with b496b45) | fails 1 (168) | all exact |
| go-clipper2 | — | 5.3% | fails 32 | 394 wrong |

`clipper2` (bindings over an older C++) lacks booleans to a tree and open-path clipping;
`i_overlay` is a different algorithm, with no Clipper-style offsets, and fails 77 of
Clipper2's tests by their tolerances, though it's very fast at big unions. Both are out.
Speed: on 10k-vertex smooth outlines everything takes milliseconds (`clipper2-rs` about
1.5× C++ 2.0.1, Go about 3×); on 100k shapes the Rust ports beat C++ (union 77 s and
113 s against 193 s). Upstream's unreleased `main` is a different engine (7% exact with
2.0.1). Details: [spike/clipper2-ports/](spike/clipper2-ports/README.md).

#### Options for the core

| | Go | Rust | C++ |
|---|---|---|---|
| Geometry | go-clipper2, fixed in a fork of ours | `clipper2-rs` or `clipper2-rust` | Clipper2 2.0.1, vendored |
| Parity with openscope | Only after the fork's fixes | Every openscope-style case exact; ~10% of random self-intersecting cases close, not exact | Always |
| Safety on untrusted files | Memory safe | Memory safe | Fuzzing and sanitizers in CI |
| C API | cgo `c-shared`, like libopentile | cbindgen header | Hand-written header |
| Python | Over the C API | PyO3, maturin wheels | nanobind, cibuildwheel |
| Go consumers | Native | cgo, statically linked, like opentile-go's codecs (below) | The same; could be a vcpkg port |
| Beside libopentile in one process (openscope, Python) | Two Go runtimes in one process | No conflict | No conflict |
| openscope | C API | C API | C++ or C API |
| WASM | Possible, large | Native target | Emscripten |
| Build and release | Go plus cgo and vcpkg, as opentile-go already is | cargo, plus the existing cgo/vcpkg setup for Go consumers | CMake and vcpkg, the same setup as the codecs |

#### Using a Rust (or C++) core from Go

Our Go repos already depend on cgo. opentile-go links its codecs (libjpeg-turbo, OpenJPEG,
libjxl, libwebp, libavif, openjph) and lcms2 through cgo, builds on Windows with vcpkg's
`x64-mingw-static` triplet and MinGW-w64, and keeps a `nocgo` build in which
codec-dependent paths return an error. wsitools is cgo-only and ships static binaries
through vcpkg. libjxl and openjph are C++, so static C++ in Go binaries on all three
OSes is already routine. A Rust or C++ `libwsiannotations` is one more native dependency of the
same kind, not a new burden:

1. **cgo over the C API, statically linked: the default.** C++: a vcpkg port built with
   the same triplets as the codecs. Rust: cargo builds a `staticlib` per platform
   (`x86_64-pc-windows-gnu` on Windows, which MinGW links with no C++ runtime to carry),
   shipped with the cbindgen header. Behind a build tag, like opentile-go's codecs:
   without cgo, annotation calls return an "unavailable" error.

   **What was done instead (2026-12-24, #65):** a Go package in this repository (`go/`,
   with the module at the root) whose cgo build compiles the library's sources, so a Go
   project depends on it as on any module, pinned by the library's version tag, and needs
   only a C++ compiler. No prebuilt library and no vcpkg port: wsitools uses vcpkg only for
   its static release binaries, and its CI and local builds use Homebrew and msys2, where
   a port would mean an extra step everywhere (and a port needs a home and its own version
   bumps). A vcpkg port is left for C and C++ consumers who want one. The build tag is the
   consumer's (wsitools: `nowsiannotations`). The cost is a second build description beside
   CMake; `go/wsiannotations_test.go` fails when they differ, in CI on Linux, macOS and
   Windows (MinGW).
2. **WASM in wazero, if annotation I/O must work without cgo.** Build the core for
   `wasm32-wasip1`, embed the `.wasm`, run it with [wazero](https://wazero.io), a pure-Go
   runtime (precedent: ncruces/go-sqlite3). Documents cross as bytes (JSON, WKB). Slower
   and a second build of the core, so only if a `nocgo` consumer needs it.
3. **purego** (load a shared library at run time without cgo): possible, but shipping and
   finding the `.so`/`.dll`/`.dylib` is worse than either of the above.

This weakens the Go option's main argument: "one toolchain shared with opentile-go" is
already Go plus cgo plus vcpkg, and a Rust or C++ library fits it about as well. It also
adds a point against a Go core: if `libwsiannotations` were a Go `c-shared` library like
`libopentile`, openscope and Python processes using both bindings would load two Go
runtimes into one process, which is known to be fragile (not tested here). A Rust or C++
library sits beside `libopentile` without that problem.

### 4. Library v1

Three targets from the first commit, not added later: the **C library** (`libwsiannotations`, a
C API over the C++ core), the **Python package**, and the **browser build** of the geometry
(WASM). Go bindings followed when wsitools needed them (#65).

```
core/          C++17 core (CMake): model, canonical JSON, readers and writers
core/geometry/ Clipper2 3.0.0 (vendored) and our operations: no I/O, threads or platform code
capi/          wsiannotations.h (hand-written) and its extern "C" implementation: libwsiannotations
python/        the wsiannotations package: ctypes over libwsiannotations, like opentile_go
js/            Emscripten build of core/geometry with a small TypeScript wrapper (npm)
go/            Go bindings: cgo compiles the library from these sources (the module is the root)
third_party/   small dependencies, vendored unchanged: Clipper2, yyjson (JSON), doctest
```

Dependencies are vendored rather than fetched with vcpkg: they're a few files each, and
the Emscripten and wheel builds then need nothing but a compiler.

- **C library.** Opaque handles, error codes and messages, buffers owned by the library;
  no C++ exceptions cross the boundary. Static and shared builds for Linux, macOS and
  Windows (MSVC, and MinGW for cgo), released per platform; consumers pin releases.
- **Python.** ctypes over `libwsiannotations`, the pattern `opentile_go` already uses: one wheel
  per platform for every Python version, and Python is the C API's first full client, so
  the C API can't fall behind. Geometry crosses as WKB or numpy arrays, which is what
  shapely interop needs. (nanobind over the C++ is the fallback if ctypes turns out too
  slow or awkward.)
- **Browser.** Geometry only: no readers, so the browser never parses files, and the
  bundle stays small. Coordinates cross as flat `Float64Array` rings in level-0 pixels.
  Same Clipper2 code as the server and openscope.
  - *Possible later (2026-12-05):* a second, optional module with the readers and writers,
    for hosts with no server to convert files (wsi-viewer on its own, the PowerPoint
    add-in). Measured at `-Oz`: geometry alone is 226 KB of wasm (83 KB gzip); readers and
    writers alone 980 KB (349 KB gzip); both in one module 1,108 KB (393 KB gzip). A
    separate module keeps geometry-only hosts at today's size. Not built for now:
    wsi-viewer reads and writes canonical JSON, and hosts convert vendor files.
- **One integer scale everywhere.** Clipper2 works on integers; the scale from level-0
  pixels to Clipper64 units (openscope uses 256 per pixel) is a library constant, the
  same in every target, so the browser and the server give identical results.
- **No feature lands in the core alone.** Each one comes with its C API, its Python
  binding, its JS binding if it's geometry, and corpus tests, in the same change.

Steps:

- [x] Repo created (this one).
- [x] **Skeleton** (#3, 2026-11-30): the layout above with one format (canonical JSON, read and write) and
      one operation (union) going through all three targets, and CI building and testing
      each: Linux, macOS and Windows for the C library and Python wheels, Emscripten and
      Node for the browser build. The corpus runner (step 2) runs in each target's CI.
- [x] Every reader fuzzed (libFuzzer) and the tests run under ASan/UBSan in CI, from the
      first reader on (`fuzz/`, with regressions in `fuzz/regressions/`).
- [x] Model and canonical JSON; plain and QuPath GeoJSON; wsi-viewer layers. **Done** but
      writing plain and QuPath GeoJSON (formats.md, "Plain GeoJSON"): reading takes both.
      **Split** (2026-12-01): plain and QuPath GeoJSON are separate writers (`geojson`,
      `qupath`), and readers report which a file is. Plain GeoJSON names each feature's
      layer in a `layer` property, and the reader rebuilds layers from it (2026-12-02).
- [x] Interop: Python `__geo_interface__` and setting geometry from shapely; WKB and GeoJSON
      in and out of the C API. **Done**; WKB too (2026-12-01): C API and Python, checked
      against shapely both ways; and WKT and ragged arrays (2026-12-02), the same way.
- [x] Operations: booleans, offset/buffer, simplify, make valid (repair self-intersecting
      freehand outlines), fill holes, remove small holes and pieces, split (including
      along a drawn line), rings inside and outside a boundary at a distance in µm, convex
      hull, area/perimeter/length, affine transforms. Later: raster masks to polygons and
      back (ML output, SAM). Several of these come from earlier studies
      ([prior-art](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/README.md)).
      The ones interactive editing needs (booleans, buffer, split along a line, simplify)
      come first, since the browser build exists from the start.
      Distances and measurements in pixels or µm: the slide's µm per pixel comes from the
      caller or the document's `slide` block, and with non-square pixels µm operations
      work in µm space (a µm buffer is round in µm). Line buffers take round, flat or square
      ends, and offsets and buffers round, miter, square or bevel corners.
      **Done** (2026-11-30), in all three targets with corpus fixtures: union, difference,
      intersection, symmetric difference, offset, buffer, simplify, split along lines,
      area, perimeter and length; and with the GEOS work below, make valid, convex hull and
      affine transforms. Fill holes, and remove small holes and pieces: **done** (2026-12-01),
      in all three targets with corpus fixtures (rings at a distance are `buffer` and
      `difference`).
- [x] What GEOS has and Clipper2 doesn't, built on Clipper2, in the order
      [operations.md](operations.md) sets out (every shapely 2.2 function, with its
      disposition): P1 predicates, with `dwithin` and bulk queries over an internal
      spatial index; P2 distance and nearest points; P3 bounds and clipping to a rectangle
      (tiles); P4 centroid and a point inside; P5 size (largest dimension, minimum rotated
      rectangle, bounding and inscribed circles, minimum width); P6 agreement (IoU, Dice,
      Hausdorff); P7 convex and concave hulls; P8 validity with reasons, and `make_valid`
      by name; P9 affine transforms. The rest waits until something needs it, and Python
      reaches all of GEOS through shapely meanwhile.
      **P1 and P2 done** (2026-11-30): predicates, `dwithin`, `select` (many items against one
      region, fast), distance and nearest points, matching shapely on random shapes.
      **P3 and P4 done** (2026-11-30): bounds, envelope, clipping to a rectangle (tiles),
      centroid and a point inside (the pole of inaccessibility); with it, P5's maximum
      inscribed circle.
      **P5 done** (2026-11-30): Feret diameter (largest dimension) and its line, minimum
      rotated rectangle, minimum width, minimum bounding circle; and P7's convex hull.
      **P6 done** (2026-11-30): `overlap` (IoU, Dice) and the Hausdorff distance, for
      comparing annotators or a model with ground truth.
      **P7-P9 done** (2026-11-30): concave hull, validity with reasons and `make_valid`,
      affine transforms. Every priority in operations.md is now built.
      No workflow functions on top: `createRegionsFromLine.py` (the band at an invasive
      front, split along the drawn front, each side classified by an arrow) was one study's
      workflow, and is `buffer(front, d, end="flat")` then `split(band, [front])`; which side
      is which is the caller's logic, with a predicate. The corpus has the band split as a
      fixture (`split/band-along-its-line`).
- [x] Go bindings (2026-12-24, #65, for wsitools' `sparsify --mask`): `go/`, package
      `wsiannotations` of the module `github.com/wsilabs/wsiannotations` (in 0.1.2 alone,
      `github.com/wsilabs/wsi-annotations`, before the rename). Reading (any
      format, issues), layers and features (properties, class, geometry), writing, geometry
      from and to GeoJSON, WKT and WKB, and the operations wsitools needs (union, offset,
      buffer, make-valid, bounds, predicates, clipping to a rectangle); the rest of the C
      API as Go users need it. Tested on the corpus in CI (gcc, Apple clang, MinGW gcc).
- [x] macOS back in pull-request CI (2026-12-04). From 2026-11-30 it ran on master and on
      demand only, as its runners kept queueing until canceled; public repositories' runners
      haven't (the wheels' macOS jobs ran on #38 without waiting).
- [x] Wheels built for every platform (2026-11-30, `.github/workflows/wheels.yml`,
      cibuildwheel): Linux x86_64 and aarch64 (manylinux_2_28), Windows AMD64 (C++ runtime
      linked in), macOS arm64 and x86_64 (11 and later; 13.3 in 0.1.0), each tested against
      the corpus, plus the sdist. Built on tags and on demand, and published as a GitHub
      release on a version tag (0.1.0, 2026-12-14).
- [x] Passes the whole corpus in CI on every platform and target: Linux, Windows and
      macOS, the wheels, and the browser build (geometry).

Out of scope: rendering, spatial indexes, undo and interactive tools. Those stay in the
apps.

### 5. Vendor formats, in order

1. Aperio ImageScope XML ([spec](aperio-annotation-format.md)) and Hamamatsu NDPA
   ([spec](ndpa-annotation-format.md)). NDPA needs slide geometry (mpp, size, scanner
   offsets): the library takes a small struct that opentile-go can fill in, without
   depending on opentile-go.
   **Readers done** (2026-11-30): `readAnnotations` detects the format (canonical JSON,
   GeoJSON, Aperio, NDPA) and reads it, a port of `corpus/tools/reference_reader.py`; the
   slide's geometry wins over a file's own values. Every corpus sample reads as its
   expected.json in C++ and Python, and the readers are fuzzed in CI (`fuzz/`).
   **Writers done** (2026-11-30): `writeAperio`, `writeNdpa`, reporting what they drop;
   each vendor sample written back to its own format drops nothing and reads the same. The
   open questions in formats.md are decided (a feature's color and class as Aperio region
   attributes, negative regions read back as holes, NDPA points as plain pins). **Output
   schemas done** (2026-11-30): `schema/aperio.xsd` and `schema/ndpa.xsd`; every file the
   writers produce from the corpus fits them, and so does every file the viewers wrote.
2. ASAP/CAMELYON XML; HALO XML (reading first). **ASAP reading done** (2026-11-30), from
   ASAP 2.2 files and ASAP's source; splines read with the new `spline` shape hint.
   **ASAP writer** (2026-11-30): ASAP's own files come back identical; `schema/asap.xsd`. **HALO reading done** (2026-11-30), from
   one export checked against HALO's rendering; formats.md "HALO XML".
3. HistomicsTK / Digital Slide Archive JSON. **Reading done** (2026-11-30), from
   large_image's schema and HistomicsTK's code, with a hand-written sample. **Writing done**
   (2026-12-01): the sample comes back element for element.
4. DICOM Microscopy Bulk Simple Annotations. **Reading done** (2026-12-01), with our own
   small DICOM parser (pydicom in the reference reader as the check), from highdicom's
   sample, three from IDC and two synthetic ones; Supplement 255's elements kept.
   **Writing done** (2026-12-01), on the slide's own DICOM file; read back by highdicom.
   **Checked with `dciodvfy`** (dicom3tools, the standard's validator; 2026-12-23,
   `corpus/tools/check_dicom.py`, in CI): it found the Z-planes flag on 2D groups, and the
   specimen left out (now copied from the slide, and kept by the reader); no errors of our
   own remain (formats.md, DICOM "Writing").
5. Old BioImagene XML (close to Aperio's). **Reading done** (2026-11-30), from the 2011
   sample. Current Roche/VENTANA software only if it
   turns out to export portable files.
6. 3DHISTECH SlideViewer, which saves annotations into the MRXS slide's own files
   (`Slidedat.ini`, `Index.dat`, new data files): XML annotation records, binary TMA cores
   and markers. **Format worked out, reference reader done** (2026-12-12), from one
   SlideViewer sample on CMU-3 checked against its snapshot, its measurements and the
   slide; SlideMaster's lossy XML export read too. **Library reader done** (2026-12-13):
   `readAnnotationsFile` takes the .mrxs file or its data folder and loads only the files
   holding annotations (0.3 s on CMU-3's 652 MB); `readSlideviewer` takes them in memory,
   with `slideviewerDataFiles` naming them. SlideMaster's export is detected by
   `readAnnotations`. Fuzzed with a seed made from the sample.
7. COCO and mask export for ML. **Done** (2026-12-01): `writeCoco` (one image, or tiles
   with overlap, cut to them; holes as cuts, since COCO's polygons have none) and
   `rasterize` (label and instance masks, pixel centers, later on top) with a PNG encoder of
   our own; formats.md "COCO and masks". Checked against a plain point-in-polygon fill in
   the Python tests.

The full list, with the maybes, is in [formats.md](formats.md#not-yet-researched).

**Output schemas.** Each format's writer gets a schema for what it writes, added with the
writer, once there's output to check and corpus samples to derive it from:

| Format | Checked with | Source |
|--------|--------------|--------|
| Aperio XML, NDPA | XSD | Ours: the vendors publish none. Derived from the format docs and the corpus files the viewers wrote. |
| ASAP XML | XSD | Ours (`schema/asap.xsd`), from ASAP's source and the files ASAP 2.2 wrote. |
| HALO, BioImagene XML | XSD | Ours, the same way, once they have writers. |
| HistomicsTK | JSON Schema | large_image's own annotation schema. |
| Plain GeoJSON | JSON Schema | geojson.org's; QuPath's conventions as a small schema of ours on top. |
| DICOM ANN | DICOM validation | `dciodvfy` (dicom3tools), in CI (`corpus/tools/check_dicom.py`). |
| COCO, TIAToolbox | JSON Schema or a script | Ours, if we write them. |

- **Our own vendor schemas check our writers' output only, never input.** They record what
  we've seen the viewers write, not everything the viewers accept. Used on input, a
  strict schema would reject real files from other versions, which readers must take.
- Passing a schema doesn't prove the vendor's viewer opens the file. Each writer's output
  is also opened in the viewer once and kept as a snapshot, as for reading.

### 6. Adoption

- [x] openscope switches its file I/O to the library (2026-12-05, WSILabs/openscope-qt#17,
      closing #2): every format the library reads and writes, pinned to `spec-1.0`, with
      the library's Clipper2 in place of its vendored copy; the pin moved to the class-color
      writers on 2026-12-06 (WSILabs/openscope-qt#20).
- [x] openscope's geometry moves onto the library (2026-12-26, WSILabs/openscope#22, on
      0.1.5; 0.1.6 since WSILabs/openscope#25): its booleans, offset, buffer, simplify and
      hull, checked against the old code on the corpus and app-like shapes. The work turned
      up #78 (slivers made into holes) and #79 (slow on shapes with many holes). Display
      clipping stays on Clipper2's `RectClip`.
- [x] wsi-viewer reads and writes the canonical document, spec 1.0, without loss
      (2026-12-05, WSILabs/wsi-viewer#9, 0.2.0). Its open issues: no UI for a class's color
      (wsi-viewer#12), and locked layers still take new features (wsi-viewer#10). Its hosts
      follow: openscope-webgpu (WSILabs/openscope-webgpu#36, #3), then called openscope, and Slidebox.
- Slidebox: server side, as above.
- Python tools and Go services move over as they're touched.

### 7. Layers and classes

Discussed 2026-12-02; see "Layers and classes" above. Four items moved into 1.0 on
2026-12-04 (step 1); what's left is additive, so a 1.1 minor version or a library release,
and 1.0 files stay valid.

- [x] **The definitions in model.md** (2026-12-04): class is meaning, layer is organization,
      provenance and display group (model.md, "Classes and layers").
- [x] **Provenance on layers** (2026-12-04): an open `provenance` object (creator, method,
      algorithm), read from and written to DICOM. HistomicsTK's `creatorId` (a Girder user
      id) stays in its kept record.
- [x] **Codes on classes** (2026-12-04): `category`, `code`, `modifiers`, DICOM's three,
      read from and written to DICOM.
- [x] **Style from the class** (2026-12-04): model.md, "Classes and layers". The vendor
      writers followed (2026-12-06, #46): Aperio, NDPA, ASAP and HistomicsTK color a feature
      by its own color, else its class's, else its layer's (formats.md).
- [x] **Vendors with one grouping used both ways** (Aperio and HALO layers, ASAP groups:
      sometimes "Tumor", sometimes "Region set 2"): a read option to take a file's groups
      as classes or as layers, rather than one fixed guess per format. Library work, after
      the tag (decided 2026-12-04): the files it makes are ordinary 1.0 documents. Done
      (0.1.4): `groupsAsClasses` makes each named group a class too, the layers staying as
      they are, so files write back as before (formats.md, "Groups as classes").
Semantic annotations (discussed 2026-12-02; all after the tag, decided 2026-12-04): case-specific tool kits, such as a colon cancer
kit based on the CAP checklist, whose annotations would fill in synoptic answers: a tumor
greatest-dimension measure, a pT3 depth-of-invasion pin, a PNI pin, and lymph node dots
counted across slides. The kits, the rollup rules (deepest pin, largest size, node counts)
and the report stay in the app. The model needs only the items below, plus codes on classes
above. This is for a possible mockup or publication, not a real LIS link. DICOM ANN has
most of it already: coded categories and types, measurements, and specimen identifiers.

- [ ] **A coded value on a feature:** an optional answer (scheme, code, meaning), such as
      pT3 on a depth-of-invasion pin or positive on a node. Make it generic rather than
      tied to CAP, so ICCR or a lab's own list work too. The code shape is 1.0's
      (model.md, "Codes").
- [ ] **The kit or protocol on the layer:** which kit and version made it (for example,
      a CAP template version), as part of layer provenance, along with status (proposed or
      confirmed, by whom, when). New keys in 1.0's `provenance` object, which readers
      already keep.
- [ ] **Case, part and block identifiers** on the document or image, so a case's slides
      can be rolled up together. This is the one real gap. Apps' databases already tie
      slides to cases, so it's for files that travel on their own (a DICOM export, a
      published dataset). An accession number is an identifier: writers may leave it
      out, with an option to strip it on export.
- [ ] **Images other than slides:** mark a gross photo as one, with its mm per pixel and
      how that was calibrated (a ruler in the image, a fixed camera). Sizes are computed
      from the geometry and that calibration, never stored.

## Waiting on the maintainer

Things only a person with the apps, licenses or slides can do. Kept current as work lands;
tick them off here.

- [x] **GitHub Actions billing** (2026-12-03): CI jobs weren't started for a $0 budget.
      Solved by making the repository public (standard runners are free); #37 and #38
      passed and merged.
- [x] **QuPath samples** for `corpus/formats/qupath/`: QuPath 0.7.0's three export forms,
      with a multipolygon, and a snapshot (2026-12-01). Optional: a fresh window screenshot
      (`mainscreen-withui.png` predates the arrow fix, so it isn't committed).
- [x] **wsi-viewer samples** for `corpus/formats/wsi-viewer/` (2026-12-06, #44): drawn in
      wsi-viewer 0.2.0's demo, with screenshots.
- [ ] **A real DSA export** (optional), if you have a DSA instance or access to one: an
      annotation on a public slide, downloaded as JSON. `corpus/formats/histomicstk/`'s
      sample is hand-written from the schema.
- [ ] **HistomicsTK written files in HistomicsUI** (optional; untested, set aside
      2026-12-04): DSA is a web application with no desktop client, so the viewer check
      the other six writers had needs a DSA instance (Kitware's `digital_slide_archive`
      docker-compose, or a demo server for public slides). Until then HistomicsTK writing
      is checked against large_image's schema only (formats.md).
- [x] **Open our written files in the viewers** (plan.md, "Output schemas": passing a
      schema doesn't prove the viewer opens a file): all six files in `corpus/written/`,
      2026-12-03, with a screenshot of each (`corpus/written/README.md`). They found four
      bugs, all fixed: open and closed rings in Aperio (the `unclosed` hint), Aperio's
      Description column, holes dropped in ASAP and NDPA (now polygons of their own, or
      left out with `skip_negative`), and self-crossing polygons QuPath refuses.
- [ ] **DICOM annotations from other tools** (optional): the WG-26 connectathons' `ANN`
      objects, which the 2024 requirements say are made public after each event but which
      aren't posted anywhere we found. Creators in 2024: 3DHISTECH, AIRAMatrix, Emory,
      Gestalt, Google, identify.bio, IDC, NTUNHS, Pramana, Techcyte; in 2025 also Aiforia,
      AIxMed, BMD, caMicroscope, DKFZ, Hologic, PathPresenter, Radical, Roche, Visiopharm,
      Voicebrook and others. Asking WG-26 (or a contact at one of them) for the released
      set would give `corpus/formats/dicom/` files from many writers.
- [x] **The project's license:** PolyForm Noncommercial 1.0.0, with commercial licenses
      from Toby C. Cornish (decided 2026-12-07, for every WSILabs repository:
      [LICENSING.md](https://github.com/WSILabs/.github/blob/main/LICENSING.md)). From
      2026-12-03 to `d230e60` the repository was public under GPL-3.0-or-later. `LICENSE`
      at the root (with the `Required Notice:` line), the `license` expression and file in
      `pyproject.toml`, `license` in `js/package.json`.
- [ ] **Moving the copyrights to an LLC** (later, optional): Toby C. Cornish holds and
      licenses them for now (2026-12-07). Moving them from Toby C. Cornish to Toby C.
      Cornish's LLC, likely once the LLC does business as WSILabs, takes a signed
      assignment (a draft exists) and a check of employment or institutional agreements
      for IP clauses.
- [x] **Spec 1.0:** tagging approved (2026-12-04); tagged `spec-1.0` on the merge of the 1.0 changes.
- [x] **Releases** (2026-12-14): 0.1.0, tagged `v0.1.0` (then 0.1.1, 2026-12-23, 0.1.2, 2026-12-24, the first with the Go module, 0.1.3, the same day, as wsiannotations, 0.1.4, with groups as classes, 0.1.5, 2026-12-25, with the geometry fixes, and 0.1.6, 2026-12-26, with valid slivers and quick validity), published as a GitHub release
      only, not on PyPI (PyPI can be added at a later release; a PyPI version can't be
      re-uploaded). A version tag makes `wheels.yml` build every wheel and the sdist and
      publish them with the version's `CHANGELOG.md` section as notes; it refuses a tag that
      doesn't match `pyproject.toml` or a section still marked unreleased. One version
      everywhere (checked by `python/tests/test_version.py`). Build release sdists in CI,
      not locally: a local one takes untracked files too.

## Open questions

- Which real-world sample files we're allowed to commit (see [corpus/](corpus/README.md)).
