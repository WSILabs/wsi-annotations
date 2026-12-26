# Changelog

The library, the C API, the Python package and the browser build share one version. The
canonical model's spec version (`wsiAnnotations.version` in documents, `spec_version` in
Python) is separate: several library versions read the same spec.

## 0.1.6 (2026-12-26)

**Geometry: no more slivers crossing themselves** (#83). Where an offset or a boolean leaves a
sliver thinner than Clipper2's grid (1/256 px), Clipper2 rounds the points where its edges
cross, and the sliver can come out crossing itself, which isn't valid. Such a ring is now
split where it crosses and united again on its own, keeping what it encloses the way it turns.

**Validity is quick on large shapes** (#82). Checking a ring took time growing with the square
of its points: a 50,000-point circle took about 6 s, a square with 8,400 points to a side about
10 s, and a 50,000-point outline with 2,000 holes about 2.5 s. They now take about 25, 15 and
50 ms.

## 0.1.5 (2026-12-25)

**The schema is `schema/wsiannotations-1.0.schema.json`**, with `$id`
`https://raw.githubusercontent.com/WSILabs/wsiannotations/master/schema/wsiannotations-1.0.schema.json`
and the old name gone from its title: it was `wsi-annotations-1.0.schema.json`, named before the
project became `wsiannotations`. The schema itself is unchanged, and still spec 1.0.
Schemas are named `wsiannotations-<major>.<minor>.schema.json` from now on.

**Geometry: holes are where the fill changes** (#78). An offset or buffer could return a
hole where Clipper2 fills the area: a sliver, a few 1/256 px grid units across, that
Clipper2's result tree puts at a hole's level while it turns the way outlines do. A ring's
role is now decided by winding, so such a sliver is no hole.

**Geometry: faster on large rings** (#79). On a shape with a 50,000-point outline and 2,000
holes, unite and difference take about 48 ms, down from 100 and 105, and offset about 150,
down from 240. Most of the time went to finding where rings touch themselves, which is now
done by sorting edges into cells. The results are the same.

## 0.1.4 (2026-12-24)

**Groups as classes** (formats.md, "Groups as classes"). Aperio and HALO layers and ASAP
groups are sometimes what a feature is ("Tumor") and sometimes how the work was organized
("Region set 2"). A read option, `groupsAsClasses` (C: `WSIANNOTATIONS_READ_GROUPS_AS_CLASSES`;
Python: `groups_as_classes=True`; Go: `ReadOptions.GroupsAsClasses`), makes each named group
a class of its name as well as a layer, and gives the class to its features that have none.
The classes have no color, so features look as before. Without the option, files read as
before.

**Decimals in DICOM text on older C runtimes.** The library no longer needs `_strtof_l`,
which older MinGW runtimes (msvcrt) lack, so the Go package now links statically with
them; DICOM's float text is read like every other number.

## 0.1.3 (2026-12-24)

**The project is `wsiannotations`**, as its packages already were: the repository is
`WSILabs/wsiannotations` (the old URLs redirect), and the Python reference moved to
https://wsilabs.github.io/wsiannotations/.
- **The Go module is `github.com/wsilabs/wsiannotations`** from this version. 0.1.2's
  `github.com/wsilabs/wsi-annotations` stays at 0.1.2: change the import path and
  require `github.com/wsilabs/wsiannotations v0.1.3`.
- **What the library writes into files** says `wsiannotations`: DICOM's Manufacturer's
  Model Name, content description and local coding scheme's name, and COCO's
  description.
- **Spec 1.0's schema** keeps its file name and `$id`
  (`wsi-annotations-1.0.schema.json`).

## 0.1.2 (2026-12-24)

**Go bindings** (#65; [docs/go.md](docs/go.md)). The package `wsiannotations` in `go/`,
of the module `github.com/wsilabs/wsi-annotations` (tagged with the library's versions):
cgo compiles the library from the module's sources, so a Go project needs only a C++
compiler (gcc, Apple clang, or MinGW gcc on Windows). It reads any format, with its issues;
walks layers and features (id, properties, class, geometry); writes canonical JSON and the
formats the library writes; makes geometry from and to GeoJSON, WKT and WKB; and has union,
difference, intersection, offset, buffer, simplify, make-valid, clipping to a rectangle,
area, length, bounds, validity, distance and the predicates. Tested on the corpus in CI on
Linux, macOS and Windows.

## 0.1.1 (2026-12-23)

**macOS wheels for macOS 11 and later.** 0.1.0's macOS wheels were labeled for macOS 13.0
but needed 13.3 (for `std::to_chars` on doubles), so on 13.0 to 13.2 pip installed a wheel
whose library couldn't load. The library now formats numbers itself, the same text as
before, and the wheels are built for macOS 11.

**DICOM checked by dciodvfy.** Every corpus sample written as DICOM now passes the
standard's validator (dicom3tools), in CI, but for one false positive of dciodvfy's and what
written-back files keep of their inputs. Fixed on the way:
- `AnnotationAppliesToAllZPlanes` is no longer written: the standard has it only for 3D
  coordinates, and ours are 2D.
- The slide's specimen (its Specimen module) and `Laterality` are copied into the
  annotations, so they name the same specimen and readers can tell whether a laterality
  applies. The reader keeps them whole as `dicom.specimen`, in DICOM's JSON model, so a
  DICOM file written back keeps its specimen too.
- `CodingSchemeIdentificationSequence` names the local scheme `99WSIANN` when it's used.

**Independent of the process's locale.** In an app that sets a locale with a decimal comma,
as Qt apps do from the environment on Linux and macOS, 0.1.0 formatted some numbers as
`20,5`: reading DICOM, HistomicsTK and SlideViewer files failed ("not JSON", from the JSON
it builds of what it keeps) and some written files had them. It also read XML coordinates
such as `20.5` as 20 (Aperio, ASAP). In a single-byte locale such as ISO 8859-1 it could also change bytes of
UTF-8 names when lowering or trimming them. Numbers and characters are now handled as in
the C locale whatever the process's, and the corpus is run in a German locale in CI too.

**Numbers in XML read whole** (formats.md, "Numbers"). The XML and INI readers took what
came before the first character that couldn't be part of a number, so `1234,5`, as an app
might write it in a German locale, was read as 1234 without a word. A decimal comma is now
read as a point and reported (`decimal-comma`); any other value that isn't wholly a number
is left out and reported (`not-a-number`).

## 0.1.0 (2026-12-14)

The first release, under the PolyForm Noncommercial License 1.0.0: free for noncommercial
use, with commercial licenses from Toby C. Cornish. Before the release the
repository was public under GPL-3.0-or-later, up to commit `d230e60`.

**Model.** One canonical model: GeoJSON features in level-0 pixels, an open property bag,
layers and a class list, with a JSON Schema (`schema/`). A class is what a feature is,
with optional codes (DICOM's category, type and modifiers, and their equivalents in other
schemes); a layer is how features are organized, with optional provenance (creator,
method, algorithm). Every color is `#rrggbb`. Holes are interior rings; shape hints
(rectangle, ellipse, spline), arrows and their heads, and measures are properties. Spec
version 1.0.

**Reading.** Canonical JSON; plain and QuPath GeoJSON (0.3 and 0.7 spellings, metadata
descriptions and arrowheads, repeated keys); Aperio ImageScope XML; Hamamatsu NDPA (with
the slide's geometry); HALO XML; ASAP XML; HistomicsTK / DSA JSON; BioImagene / VENTANA
XML; DICOM bulk annotations (Sup 222); 3DHISTECH SlideViewer's annotations, from an MRXS
slide's own files (its .mrxs file, its data folder, or the files in memory), and
SlideMaster's XML export. The format is detected from the content, and what a reader
can't take is reported as issues, not dropped silently.

**Writing.** Canonical JSON; plain GeoJSON (with each feature's layer) and QuPath GeoJSON;
Aperio XML; NDPA; ASAP XML; HistomicsTK JSON; DICOM bulk annotations, on the slide's own
DICOM file. Every writer draws a feature in its own color, else its class's, else its
layer's, as far as the format can show it, and reports what the format can't hold.

**Machine learning.** COCO JSON (whole slide or tiles, holes kept) and label or instance
masks, as arrays or PNG.

**Geometry.** On Clipper2 3.0.0 (PolyClipping, which continues it now that the original
repository is archived), in pixels or µm: booleans, offset and buffer, simplify, split
along lines, make valid, fill holes and remove small pieces, convex and concave hulls,
predicates and `select` over many items, distance and nearest points, bounds and clipping,
centroid and a point inside, Feret and minimum-width measures, IoU, Dice and the
Hausdorff distance, affine transforms. [operations.md](operations.md) has every shapely
function and what the library does with it.

**Interchange.** GeoJSON, WKB and WKT in and out; ragged arrays (shapely's
`to_ragged_array`), including a document's features at once; shapely geometries accepted
everywhere in Python.

**Targets.** `libwsiannotations` (the C API, `wsiannotations.h`); the Python package
`wsiannotations` (ctypes, one wheel per platform for every Python 3.9+: Linux x86_64 and
aarch64, macOS 13.3+ arm64 and x86_64, Windows x86_64); `@wsilabs/wsiannotations-geometry`,
the geometry as WebAssembly for browsers and Node 18+.

**Documentation.** A guide to the Python package (`docs/python.md`), whose examples run as
tests, a docstring on every public name, and the API reference generated from them
(https://wsilabs.github.io/wsi-annotations/).

**Tested** against the conformance corpus (`corpus/`: files from each vendor's viewer,
their expected reading, and a reference reader), under ASan and UBSan, and with every
reader fuzzed.
