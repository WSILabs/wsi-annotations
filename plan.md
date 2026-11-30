# Unified annotations: plan

One annotation model, one format library and one conformance corpus for all WSILabs
apps, so annotation handling doesn't drift apart the way the two C wrappers around
opentile-go did (WSILabs/opentile-go#120). Tracked in
[WSILabs/wsi-knowledge#1](https://github.com/WSILabs/wsi-knowledge/issues/1).

**Status (2026-11-29):** spec and corpus. The model is at draft 1, with its open questions
settled ([model.md](model.md)). The corpus has ImageScope and NDP.view samples with their
expected JSON and a reference reader ([corpus/](corpus/README.md)). The earlier attempts are
summarized in [prior-art](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/README.md).
This repo was split out of wsi-knowledge on 2026-11-29, before the spike, so the schema,
writers and spike land where the library will live. The spike hasn't run.

## Decisions so far

| Question | Decision |
|----------|----------|
| What the library is for | Reading and writing every annotation format through one model. Shape operations are an optional extra. |
| Partial use | An app may use only the model and I/O and keep its own geometry. openscope-qt keeps C++ Clipper2 for its interactive tools. |
| Operations nobody has thought of | Interop rather than plugins: hand geometry to the libraries people already use and take the result back without losing properties, classes or layers. That means `__geo_interface__`/shapely in Python, and WKB and GeoJSON in the C API and Go. |
| Coordinates | Level-0 pixels, top-left origin, y down. Physical units only where a format demands them, converted with the slide's geometry. |
| Where formats are implemented | Only in the library. Apps don't grow their own vendor readers (WSILabs/openscope-qt#2 points here). |
| Slidebox (web) | The browser speaks canonical GeoJSON only. Import, export and occasional operations run server side through the library. A WASM build of the same core comes only if in-browser geometry editing ever needs it, never a separate JavaScript geometry library. |
| Core language | Go or Rust, decided by the spike (step 3). |
| Library repo | This one, `wsi-annotations`, created early (2026-11-29) so the spec, corpus and code share one history. A C build, if there is one, is released as `libwsiann`, the way opentile-go releases libopentile. |

## Consumers

Expected in the next few months:

| Consumer | Language | Uses |
|----------|----------|------|
| openscope-qt | C++ (C API) | I/O and model; keeps its own geometry |
| Slidebox | server side | I/O and occasional operations |
| Python tooling (e.g. wsi-annotation-tools) | Python | I/O, model, operations, shapely interop |
| Go services | Go | I/O and model |
| openscope-native | Rust (C API, or native if the core is Rust) | I/O and model |

## Steps

### 1. Canonical model spec: [model.md](model.md)

- [x] First draft from what openscope-qt reads and writes today.
- [x] Settle the open questions in model.md (draft 1, 2026-11-29).
- [x] A JSON Schema for the document ([schema/](schema/README.md)), checked against the corpus
      by `schema/validate.py`, with the rules the schema can't express (2026-11-29).
- [ ] Per-format gap tables: [formats.md](formats.md).
- [ ] Tag v1 of the spec.

### 2. Conformance corpus: [corpus/](corpus/README.md)

The corpus comes before the library: it catches drift even if some app ends up with its
own implementation.

- [ ] Canonical documents covering every geometry type, holes, multi-part shapes, classes,
      layers and unknown properties.
- [ ] Format samples with their expected canonical JSON: GeoJSON (plain and QuPath),
      wsi-viewer, Aperio XML, NDPA. Real files where the license allows.
- [ ] Geometry fixtures with expected results for each operation, starting from
      openscope-qt's operation tests.
- [ ] A small runner contract (what a binding must report) so every binding's CI can run it.

### 3. Spike: is pure-Go Clipper2 good enough?

[bolom009/go-clipper2](https://pkg.go.dev/github.com/bolom009/go-clipper2) claims to be a
pure-Go port of Clipper2, the engine openscope-qt uses. Go's other options buffer only
through GEOS via cgo.

- [ ] Correctness: Clipper2's own test cases and our geometry fixtures, compared with C++
      Clipper2 on the same input. Union, difference, intersection, XOR; offset with round,
      square and miter joins; simplify; input with holes, multipolygons and
      self-intersections.
- [ ] Speed: 10k+ vertex polygons and 100k-shape documents, against C++ Clipper2.
- [ ] Maintenance: activity, open issues, test coverage, license.
- [ ] Find out what epit3d/goclipper2 is (cgo bindings or a port).

**Decision rule:** if go-clipper2 matches C++ Clipper2 on the corpus, with no crashes and
acceptable speed, the core is **Go** (one toolchain and C API build, shared with
opentile-go). Otherwise it's **Rust** (PyO3 wheels, a cbindgen header, clean WASM).
Record the results and the decision here.

### 4. Library v1

- [x] Repo created (this one).
- [ ] Laid out like WSILabs/opentile-go#120: core, C API with a generated header,
      Python bindings, release binaries per platform. Consumers use pinned releases.
- [ ] Model and canonical JSON; plain and QuPath GeoJSON; wsi-viewer layers.
- [ ] Interop: Python `__geo_interface__` and setting geometry from shapely; WKB and GeoJSON
      in and out of the C API and Go.
- [ ] Operations: booleans, offset/buffer, simplify, make valid (repair self-intersecting
      freehand outlines), fill holes, remove small holes and pieces, split (including
      along a drawn line), rings inside and outside a boundary at a distance in µm, convex
      hull, area/perimeter/length, affine transforms. Later: raster masks to polygons and
      back (ML output, SAM). Several of these come from earlier studies
      ([prior-art](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/README.md)).
- [ ] Passes the whole corpus in CI on every platform.

Out of scope: rendering, spatial indexes, undo and interactive tools. Those stay in the
apps.

### 5. Vendor formats, in order

1. Aperio ImageScope XML ([spec](aperio-annotation-format.md)) and Hamamatsu NDPA
   ([spec](ndpa-annotation-format.md)). NDPA needs slide geometry (mpp, size, scanner
   offsets): the library takes a small struct that opentile-go can fill in, without
   depending on opentile-go.
2. ASAP/CAMELYON XML; HALO XML (reading first).
3. HistomicsTK / Digital Slide Archive JSON.
4. DICOM Microscopy Bulk Simple Annotations.
5. Old BioImagene XML (close to Aperio's). Current Roche/VENTANA software only if it
   turns out to export portable files.
6. COCO and mask export for ML.

The full list, with the maybes, is in [formats.md](formats.md#not-yet-researched).

**Output schemas.** Each format's writer gets a schema for what it writes, added with the
writer, once there's output to check and corpus samples to derive it from:

| Format | Checked with | Source |
|--------|--------------|--------|
| Aperio XML, NDPA | XSD | Ours: the vendors publish none. Derived from the format docs and the corpus files the viewers wrote. |
| ASAP, HALO, BioImagene XML | XSD | Ours, the same way, once there are samples. |
| HistomicsTK | JSON Schema | large_image's own annotation schema. |
| Plain GeoJSON | JSON Schema | geojson.org's; QuPath's conventions as a small schema of ours on top. |
| DICOM ANN | DICOM validation | `dciodvfy` (dicom3tools). |
| COCO, TIAToolbox | JSON Schema or a script | Ours, if we write them. |

- **Our own vendor schemas check our writers' output only, never input.** They record what
  we've seen the viewers write, not everything the viewers accept. Used on input, a
  strict schema would reject real files from other versions, which readers must take.
- Passing a schema doesn't prove the vendor's viewer opens the file. Each writer's output
  is also opened in the viewer once and kept as a snapshot, as for reading.

### 6. Adoption

- openscope-qt switches its file I/O to the library once v1 passes the corpus
  (WSILabs/openscope-qt#2).
- Slidebox: server side, as above.
- Python tools and Go services move over as they're touched.

## Open questions

- Whether the spec's version follows the library's releases or is versioned separately.
  Separately seems safer: several library versions will read the same spec version.
- Which real-world sample files we're allowed to commit (see [corpus/](corpus/README.md)).
