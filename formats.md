# What each format can represent (draft)

For each format: what of the [canonical model](model.md) it can hold, and what a writer
has to drop or approximate. **Writers report what they dropped**, so nothing is lost
silently: each drop names the feature or layer, what kind of thing was lost (`classes`,
`holes`, `multipart`, `properties`, `shape hint`, `open line`, `layer style`, `layers`, …)
and a sentence about it. Another format's own blocks (`aperio`, `ndpa`, `halo`, `asap`)
are one drop per format, `format properties`, not one per feature. A vendor file read and written back to its own format drops
nothing (the corpus's `drops.json` files say so), and reads the same, but for what writers
recompute (Aperio's stored Length and Area). Readers map everything a format has into the model, putting anything without a
canonical meaning in `properties`.

Status: the formats documented here (Aperio XML, NDPA) come from their specs. Plain
GeoJSON, QuPath and wsi-viewer come from what openscope and wsi-viewer read and write.
The rest are still to research. Every row is to be confirmed against corpus files.

**Key:** ✓ native · ~ partial or approximated (see notes) · ✗ not representable ·
? not yet checked

## Summary

| | Plain GeoJSON | QuPath GeoJSON | wsi-viewer | Aperio XML | NDPA |
|--|:--:|:--:|:--:|:--:|:--:|
| Points | ✓ | ✓ | ✓ | ~ counter | ~ pin |
| Lines | ✓ | ✓ | ✓ | ✓ polyline | ✓ open freehand |
| Polygons | ✓ | ✓ | ✓ | ✓ | ✓ closed freehand |
| Holes | ✓ | ✓ | ✓ | ~ negative regions | ✗ |
| Multi-part | ✓ | ✓ | ✓ | ✗ one region per part | ✗ one annotation per part |
| Class list | ✗ | ✗ | ✓ `classes` | ✗ | ✗ |
| Class codes | ✗ | ✗ | ~ kept, shown, not edited | ✗ | ✗ |
| Provenance | ✗ | ✗ | ~ kept, not shown | ✗ | ✗ |
| Feature class | ~ as a property | ✓ `classification` | ✓ `classification` | ~ layer name or attribute | ✗ |
| Feature color | ~ as a property | ✓ | ✓ | ✗ per layer only | ✓ |
| Layers | ✗ | ✗ | ✓ | ✓ | ✗ |
| Name / text | ~ as a property | ✓ `name`, `metadata` description | ~ as a property | ✓ region `Text` | ✓ `title`, `details` |
| Arrows | ~ `type: arrow` | ✓ `metadata.arrowhead` | ✓ `type: arrow` | ~ 2 points only | ~ 2 points only |
| Measurements | ~ `type: measure` | ~ property only | ~ kept, drawn as a line | ~ ruler, 2 points | ~ ruler, 2 points |
| Circles | ~ polygon + hint | ~ polygon + hint | ~ polygon + hint | ~ as an ellipse | ✓ center + radius |
| Ellipses | ~ polygon + hint | ~ polygon + hint | ~ polygon + hint | ✓ box corners | ✗ polygon |
| Rectangles | ~ polygon | ~ polygon | ~ polygon | ~ polygon | ✓ `specialtype` |
| Lock | ~ as a property | ✓ `isLocked` | ~ `locked` kept; blocks deleting | ~ layer `ReadOnly` | ✗ |
| Other properties | ✓ | ? | ✓ | ~ string attributes | ✗ |
| Coordinates | level-0 px | level-0 px | level-0 px | level-0 px | nm from slide center |
| The library | reads, writes (`geojson`) | reads, writes (`qupath`) | reads, writes (canonical) | reads, writes | reads, writes |

| | HALO XML | ASAP XML | HistomicsTK JSON | BioImagene XML | DICOM ANN | SlideViewer |
|--|:--:|:--:|:--:|:--:|:--:|:--:|
| Points | ✓ pin | ✓ dot, point set | ✓ point | ? unseen | ✓ | ✓ markers |
| Lines | ~ open polygon | ~ 2-point measurement only | ✓ open polyline | ~ ruler | ✓ polyline | ~ open polygon, ruler |
| Polygons | ✓ | ✓ (and splines) | ✓ closed polyline | ✓ | ✓ | ✓ |
| Holes | ~ negative regions | ✗ | ✓ `holes` | ~ negative pen | ✗ (Sup. 255: exclusivity) | ✗ |
| Multi-part | ✗ | ✗ | ✗ | ✗ | ✗ | ✗ |
| Class list | ✗ | ~ groups | ~ groups | ✗ | ~ groups, coded | ~ marker categories |
| Class codes | ✗ | ✗ | ✗ | ✗ | ✓ category, type, modifiers | ✗ (an unseen `ICD` code) |
| Provenance | ✗ | ✗ | ~ Girder's `creatorId`, kept | ✗ | ✓ generation type, algorithm; creator per document | ~ creator GUID, kept |
| Feature class | ~ layer | ~ group | ✓ `group` | ✗ | ✓ group's type code | ~ markers only |
| Feature color | ✗ per layer only | ✓ (a grouped one draws its group's) | ✓ `lineColor` | ✗ per layer only | ✗ per group only | ✓ |
| Layers | ✓ | ~ groups | ✓ one per annotation | ✓ | ✓ one per group | ✗ fixed: annotations, TMA, markers |
| Name / text | ✗ | ✓ `Name` | ✓ `label` | ✓ `Text` | ✗ | ✓ `Caption`, `Desc` |
| Arrows | ✗ | ✗ | ✓ | ? unseen | ✗ | ~ tip and direction, screen size |
| Measurements | ✓ ruler | ✓ measurement | ✗ | ✓ ruler | ~ values per annotation (area, …) | ✓ ruler |
| Circles | ~ as an ellipse | ✗ polygon | ✓ center + radius | ? unseen | ~ as an ellipse | ~ polygon; TMA cores ✓ center + diameter |
| Ellipses | ✓ box corners | ✗ polygon | ✓ center, axes, rotation | ? unseen | ✓ axis ends | ~ polygon |
| Rectangles | ✓ | ✓ | ✓ center, size, rotation | ? unseen | ✓ 4 corners | ~ polygon |
| Lock | ✗ | ✗ | ✗ | ✗ | ✗ | ✗ |
| Other properties | ~ string attributes | ~ string attributes | ✓ `user` | ~ string attributes | ~ coded measurements | ~ kept |
| Coordinates | level-0 px | level-0 px | level-0 px | level-0 px | level-0 px (2D); mm (3D, not read) | level-0 px |
| The library | reads | reads, writes | reads | reads | reads | reads (and SlideMaster XML) |

## Numbers

The JSON formats and DICOM have one way to write a number. The XML formats (Aperio, HALO,
ASAP, BioImagene, NDPA, SlideMaster) and SlideViewer's `Slidedat.ini` hold numbers as text,
which an app might write in its user's locale, so the readers take each value whole:
- **With a point:** `1234.5`, spaces around it allowed, as the C locale reads it, whatever
  locale the process has set.
- **With a decimal comma** (`1234,5`, one comma and no point): read as `1234.5`, and
  reported once per document (`decimal-comma`, with how many and an example). No file in the
  corpus has one yet; `1,234` is read as 1.234.
- **Anything else** (`1234.5px`, `1,234.5`, `inf`): not a number. What needed it is left out
  (a vertex, a slide's Âµm per pixel, a feature that has nothing left), and that's reported
  once per document (`not-a-number`). Before 0.1.1 the readers took what came before the
  first character that couldn't be part of a number (`1234,5` was 1234).

Writers always write numbers with a point.

## Groups as classes

Aperio and HALO layers and ASAP groups are used two ways: as what a feature is ("Tumor",
"Stroma") and as how the work was organized ("Region set 2", "Layer 1"). The readers make
them layers, the model's word for the second, unless the caller says otherwise: the read
option `groupsAsClasses` (C: `WSIANNOTATIONS_READ_GROUPS_AS_CLASSES`; Python:
`groups_as_classes=True`; Go: `ReadOptions.GroupsAsClasses`) makes them classes as well.
- **Each named group is a class** of its name, in layer order; two layers of the same name
  are one class. The class has no color: its features draw their layer's, as before.
- **Its features get the class**, unless they have one of their own (an Aperio region's
  `Class` column, as the library writes it).
- **The layers stay as they are.** Written back to its format, a file differs only where
  the format holds a feature's class: Aperio's region `Class` column, which ImageScope lists
  but doesn't draw. ASAP's files come out as without the option (the library doesn't write
  HALO). Either way the class list itself is reported as dropped, as for any document with
  classes.
- **Groups without a name aren't classes:** an Aperio or HALO layer whose `Name` is empty
  (read as `Layer <Id>`), and ASAP's annotations in no group (the `Ungrouped` layer).
- Other formats ignore the option. BioImagene's layers have no names; HistomicsTK, DICOM and
  QuPath have classes of their own, and NDPA and SlideViewer have no groups.

Which way a file means its groups is the caller's to say: a lab that names its layers after
tissue classes reads with the option, one that numbers its region sets reads without it.

## Plain GeoJSON

A `FeatureCollection` with the canonical features; the property bag goes through as-is.

- **Which GeoJSON:** a file is QuPath's when any feature has QuPath's `objectType` (or 0.3's
  `object_type`), which QuPath always writes; otherwise it's plain GeoJSON. Readers report
  `"qupath"` or `"geojson"` (canonical JSON, a document with `layers`, is `"json"`). Both
  read the same way, but QuPath's `metadata` fields (below) are taken only from QuPath's
  features: `metadata` is a name other tools use too.
- **Written** by the library as format `"geojson"` (a `.geojson` file in Python): properties
  as the model has them (`description`, `type`, `arrowhead`), nothing of QuPath's added.
  QuPath's form is its own writer, `"qupath"` (below).
- **Dropped on write,** and reported: a layer's style and provenance, the class list (its
  codes, visibility, and classes no feature uses), the slide block, and document and layer
  properties. Features of every layer go out in layer order, their properties as they are
  (format blocks included), colors `#rrggbb`.
- **Added on write:** a `layer` property naming the feature's layer (its name; its id when
  it has no name or shares one with another layer); the class's color on each feature's
  `classification` (there's no class list to hold it), so a reader adds the classes back
  with their colors; and the layer's color as the feature's `color` when it has no class or
  color of its own (what openscope does, so other apps keep the look). A feature that
  already has a `layer` property keeps it.
- **On read:** features with a `layer` string go to a layer of that name, in the order the
  names first appear, and lose the property (the layer holds it); the rest go to one layer
  named after the file, first. So canonical JSON written as plain GeoJSON reads back with
  its layers and their features, though not the layers' style. QuPath's writer doesn't
  add `layer`: QuPath has no layers, only classes.

## QuPath GeoJSON

The same file as plain GeoJSON, read with QuPath's property meanings. From QuPath 0.7.0's
exports of one annotation of each kind (`corpus/formats/qupath/`), checked against its
snapshot:

- **Export forms:** File > Export objects as GeoJSON writes a plain array of features by
  default, or a `FeatureCollection`; either reads the same. "Pretty JSON" only indents.
  **"Exclude measurements" also drops `metadata`**, and with it descriptions and
  arrowheads, so prefer the default.
- **Repeated keys:** with measurements included, QuPath writes `"metadata"` twice in each
  feature that has it (the same value both times). Readers keep the last value of any
  repeated key, as QuPath's own reader does, and report a `duplicate-key` warning.
- **Ids** are UUIDs. **Rectangles** are 5-position polygons, **ellipses** 101-position
  rings with no hint, **holes** interior rings, **lines and polylines** `LineString`s (one
  drawn closed by hand stays a line), **points** a `Point` each or a `MultiPoint` for a
  points annotation, **several areas in one annotation** (brushed apart, or merged) a
  `MultiPolygon`, holes and all. QuPath clips annotations to the slide.
- `classification {name, color}`, `name`, `color`, `isLocked`, `objectType`
  (`annotation`, `detection`, also `cell`, `tile`, `tma`?) have meanings in QuPath. A
  feature's own `color` is drawn over its class's. QuPath has no class list, so each
  feature carries its class's color: the reader makes the class list from them (the first
  color each class has) and doesn't keep them on the features (model.md, "Classes").
- **`metadata`** holds QuPath's other annotation fields:
  - `ANNOTATION_DESCRIPTION`, the description, is read as `description`.
  - `arrowhead` on a line: `">"` a head at the last position, `"<"` at the first, `"<>"`
    at both. Read as `type: "arrow"`, with `arrowhead` `"start"` for `"<"` and `"both"` for
    `"<>"` (model.md).
  - Both move out of `metadata` when read (it goes when nothing else is left), and the
    GeoJSON writer puts them back, so a file comes back as QuPath wrote it.
- **QuPath 0.3's spellings,** `object_type` and the classification's `colorRGB` (packed
  ARGB), are read as `objectType` and `color` (model.md). QuPath's changelog has the
  switch to `object_type` in 0.3.0 and to `objectType` and `color` in 0.4.0; its current
  reader still takes `object_type`, with a warning.
- **Written** by the library as format `"qupath"` (Python: `format="qupath"`): the plain
  writer's collection, with QuPath's color form (`[r, g, b]`, a feature's own and its
  class's on its `classification`), plus `objectType: "annotation"` when missing (QuPath
  imports only what has one), and the description and arrowheads moved into `metadata`. An invalid
  polygon (a freehand outline that crosses itself) is written as `make_valid` reads it,
  which may be a multipolygon, and reported: QuPath refuses the whole file otherwise
  ("Reduction failed, possible invalid input", its geometry library's precision reducer;
  found 2026-12-03 with ImageScope's pen region). Plain GeoJSON keeps the outline as drawn.
- **To check:** whether QuPath keeps other properties on import and re-export; its
  measurement block (`measurements`, which these annotations didn't have).

## wsi-viewer

wsi-viewer (0.2.0 and later) saves, exports and imports the canonical document itself, so
there's no mapping: it reads and writes it without loss (checked against this corpus and the
schema in its tests). Samples: [corpus/formats/wsi-viewer](corpus/formats/wsi-viewer/README.md).

- **What it keeps:** everything the model has. Keys it doesn't use (the `slide` block, a layer's
  `provenance`, class codes, an app's own blocks, unknown layer, feature and property keys)
  are written back as they were, and a layer it read writes only the keys it had, unless
  one is changed. Unknown keys on a geometry are dropped, as every reader drops them.
- **What it draws:** a feature's own `color`, then its class's, then its layer's;
  `fillOpacity`, `strokeWidth`, `type: "arrow"`, holes and every Multi type. A class with
  `visible: false` isn't drawn. `type: "measure"` is drawn as a plain line.
- **What it edits:** layers (added and deleted, their color and visibility), features
  (drawn with its tools: point, line, arrow, rectangle, circle with the `radius` hint,
  freehand, polygon), and a class's visibility. A `locked` layer's features can't be deleted. It has no class
  editor yet: classes come from what's loaded or imported.
- **Writing:** colors as lowercase `#rrggbb`; new feature ids `<tool>_<epoch ms>`, unique in
  the document; new layers with id, name, color, fillOpacity, strokeWidth, opacity, visible
  and type. A document with no version block (wsi-viewer before 0.2.0) is read as 1.0 and
  written with one; one of a newer major version isn't read, and isn't overwritten.
- **Importing:** a canonical document adds its layers and classes (ids already taken get
  new ones); plain or QuPath GeoJSON becomes one layer named after the file, as the readers
  here read it.

## Aperio ImageScope XML

Spec: [aperio-annotation-format.md](aperio-annotation-format.md). Level-0 px, so no
conversion is needed.

### Reading

These are the rules [corpus/tools/reference_reader.py](corpus/tools/reference_reader.py)
implements and the corpus's expected JSON follows.

- **Document:** `slide.mppX`/`mppY` from the root's `MicronsPerPixel` (the slide's own
  values win when known; a difference is reported). The root's attributes are kept as
  `aperio.attributes`.
- **Layers:** one per `<Annotation>`, in file order (and classes too with the read option
  `groupsAsClasses`: "Groups as classes", above). `id` is `aperio_<Id>`; `name` is
  `Name`, or `Layer <Id>` when it's empty; `color` from `LineColor` (a COLORREF,
  `0x00BBGGRR`); `visible` from `Visible`; `locked` when `ReadOnly="1"`; `fillOpacity`
  0, since ImageScope draws outlines only. Empty layers are kept. The layer's attributes
  (including `Type`: 4 normal, 8 Report Image, 9 counter), its `<Attributes>`, its
  `<RegionAttributeHeaders>` and other leaf elements (`InputAnnotationId`, …) are kept
  under the layer's `aperio` key, verbatim, as strings.
- **Features:** one per `<Region>`; `id` is `aperio_<layer Id>_<region Id>`; `name` is
  `Text` when it isn't empty, and `description` the region's value in ImageScope's own
  `Description` column (a `RegionAttributeHeaders` column, usually Id 1) when it isn't. The region's attributes and `<Attributes>` are kept as
  `properties.aperio`, verbatim, as strings, including the stored `Length` and `Area`,
  `NegativeROA`, `Zoom` and `ImageFocus`.

  | Region `Type` | Geometry |
  |---------------|----------|
  | 0 freehand, 1 rectangle | `Polygon`, ring closed. A freehand region whose last vertex isn't its first is drawn open by ImageScope: `unclosed: [0]` (model.md, "Shape hints"), or its ring number on the host when it's a hole. |
  | 2 ellipse | `Polygon`: the 128-segment ellipse in the two corners' box, with `shape: "ellipse"`. |
  | 3 arrow | `LineString`, **reversed** (Aperio's head is the first vertex, ours the last), with `type: "arrow"`. |
  | 4 ruler | `LineString`, with `type: "measure"`. |
  | 5 counter | `Point`. |
  | other | `Polygon` (3+ vertices), `LineString` (2) or `Point` (1), reported. |

- **Negative regions** (`NegativeROA="1"`): one wholly inside a positive polygon of its
  layer is a hole of the smallest such polygon (see Writing, "Holes"); the rest are
  features of their own with `"negative": true` (model.md), since Aperio subtracts them
  from the whole layer rather than one polygon.
- **Stored measurements:** ImageScope's `Area` matches the closed polygon, but a freehand
  region's `Length` is the **open** path, without the closing segment (rectangles do
  include it). Confirmed against the corpus sample. Writers that fill in `Length` must
  do the same. For an ellipse, ImageScope's `Area` and `Length` come from its own
  polygon and run slightly under the true ellipse (0.24% and 0.14% in the sample), so
  compare them with a tolerance, not exactly.
- Coordinates may be negative or past the image (counter marks and boxes drawn off the
  scanned area). Readers keep them.

### Writing

- **Layers:** `<Annotation>` elements, each with its own `Name`, `LineColor` (a COLORREF)
  and `Visible`. Colors are per layer only.
- **Attributes** are ImageScope's full set, in its order, for layers and regions alike:
  the file's own values where it has them, else ImageScope's defaults. A layer without
  columns gets ImageScope's five (`Region`, `Length`, `Area`, `Text`, `Description`).
  Coordinates are plain decimals, never with an exponent. `schema/aperio.xsd` has the
  shape.
- **A feature's color and class** (decided 2026-11-30): region attributes, in columns
  named `Color` (`#rrggbb`) and `Class` (the class's name) of the layer's
  `RegionAttributeHeaders`, added when needed. The layers stay as the document has them;
  ImageScope draws the layer's color but lists both in its region table, and readers map
  them back. `Color` is the feature's own color, else its class's (2026-12-06), so a
  class's color isn't lost. The class list itself has no place: reported as dropped.
- **A feature's description:** ImageScope's own `Description` column (found 2026-12-03:
  until then written nowhere, and not reported). The name is `Text`, which ImageScope
  draws beside the region; the description is only in its region table.
- **Holes** (decided 2026-11-30): negative regions (`NegativeROA="1"`) in the same layer,
  after their polygon. Readers make a negative region a hole of the smallest positive
  polygon in its layer that holds every one of its vertices; one that isn't wholly inside a
  positive polygon (an exclusion drawn across regions) stays a feature of its own, with
  `"negative": true`. What the reader kept of a hole's region goes under the host's
  `aperio.holes`, so writing it back restores it.
- **Exclusions:** a feature with `"negative": true` is a negative region: areas and
  freehand lines get `NegativeROA="1"`; a point, arrow or ruler can't be one, so it's
  written as an ordinary one and reported. NDPA and ASAP have no exclusions: see
  "Negative polygons" under ASAP.
- **Open and closed freehand rings** (found 2026-12-03, in ImageScope): ImageScope draws a
  freehand region's vertices as listed and doesn't join the last to the first, though it
  counts the area as closed. So a ring drawn closed repeats its first vertex at the end,
  and one with the `unclosed` hint (model.md, "Shape hints") doesn't; `Length` is the path
  as written, either way. Rectangles (Type 1) ImageScope closes itself; one drawn open is
  written as freehand. ImageScope's own files, and HALO's, come back as they were drawn.
- **Multi-part:** one region per part; the parts' connection is lost, and reported.
- **Points:** counter regions (Type 5), in a counter layer (`Type="9"`).
- **Arrows:** Type 3, exactly 2 points, **head at the first vertex** (ours is at the
  last, so writers reverse). Longer arrows are dropped to their last segment or written
  as polylines.
- **Measurements:** Type 4 ruler, exactly 2 points. Multi-segment measurements are written
  as polylines.
- **Ellipses:** Type 2 with the bounding box's two corners. Ellipse and circle hints map
  straight onto it, and readers make the 128-segment ring.
- **Rectangles:** Type 1 polygon with 4 corners (rectangle and square map onto it).
- **Text:** region `Text`; layer `Name` and attributes. Region `<Attributes>` are
  name/value strings: canonical properties that are strings can go there.
- **Kept only as properties:** `Zoom`, `ImageFocus` (z), stored `Length`/`Area`
  (recomputed on write), analysis provenance (`InputAnnotationId`, `MacroName`, …).

## Hamamatsu NDPA

Spec: [ndpa-annotation-format.md](ndpa-annotation-format.md). Coordinates in nm from the
slide center: reading and writing need the [slide geometry](model.md#slide-geometry),
including the Hamamatsu offsets (opentile-go doesn't report those yet:
WSILabs/opentile-go#142).

### Reading

Implemented by [corpus/tools/reference_reader.py](corpus/tools/reference_reader.py).

- **Coordinates:** `px = (x_nm − offsetXnm) / (mppX × 1000) + width / 2`, and the same for
  y. Without the full slide geometry the reader fails and names the missing value.
- **Document:** the slide block; one layer, `id` `ndpa`, `name` `NDP.view`, `fillOpacity`
  0 (NDP.view draws outlines).
- **Features:** one per `<ndpviewstate>`; `id` is `ndpa_<id>`; `name` from `title` and
  `description` from `details` when they aren't empty; `color` from the annotation's
  `color`. Everything else in the `ndpviewstate` and its `annotation` except the shape's
  coordinates is kept as `properties.ndpa`, verbatim, as strings (a repeated element,
  like the duplicated `specialtype`, becomes a list).

  | `type` | Geometry |
  |--------|----------|
  | `freehand`, `closed` 1 (including rectangles) | `Polygon`, ring closed. |
  | `freehand`, `closed` 0 | `LineString`. |
  | `circle` | `Polygon`: the 128-segment ring. Round in nm, so with non-square pixels it's an ellipse in px: `radius` hint when the x and y radii in px agree within 1e-6, otherwise `shape: "ellipse"`. |
  | `pointer` | `LineString` tail to head, with `type: "arrow"`. From the format notes only: NDP.view 2 has no tool that draws one, so there's no sample. |
  | `linearmeasure` | `LineString`, with `type: "measure"`. |
  | `pin` | `Point`. |

- Rectangles get no `square` hint: NDP.view has no square tool.
- Confirmed against the corpus sample: lengths, areas, perimeters and the circle's
  radius match what NDP.view displays.

### Writing

- **No layers, classes, holes or multi-part geometry.** Holes and negative features as in
  ASAP ("Negative polygons"); multi-part features become one annotation per part.
- **Points:** pins, which carry an icon (`pin`, `flag`, `place` in a color) rather than a
  marker shape. Decided 2026-11-30: points are written as plain pins and a marker shape is
  dropped and reported; an NDPA file's own icon is kept under `ndpa`, so NDPA files
  round-trip.
- **Arrows:** `pointer`, 2 points (tail to head). **Unconfirmed:** NDP.view 2 can't draw
  one, so whether it shows a written `pointer` is untested; the fallback is a 2-point
  open freehand line. **Measurements:** `linearmeasure`, 2
  points. Longer ones are written as open freehand lines.
- **Circles:** native `circle` (center and radius): the `radius` hint, or an `ellipse` hint
  whose ring is round in nm (on a slide whose pixels aren't square, a circle is a slight
  ellipse in pixels, and readers mark it so). Other ellipses are written as freehand
  polygons.
- **Rectangles:** freehand with `specialtype=rectangle` (written twice, as NDP.view does):
  one the file marked, or four axis-aligned corners.
- **Pins** get an icon, as NDP.view's always have: the file's own, else `pinred`.
- **The view state** (`coordformat`, `lens`, `x`, `y`, `z`, `showtitle`, `showhistogram`,
  `showlineprofile`) is written in full, as NDP.view does: the file's own, else the view
  centered on the annotation at lens 1, nothing shown.
- **Element order** is NDP.view's, per type (`schema/ndpa.xsd` has it).
- **Text:** `title` (our `name`) and `details` (our `description`).
- **Color:** each annotation's `color` is the feature's own, else its class's, else its
  layer's (model.md, "Colors"; class colors since 2026-12-06).
- **Kept only as properties:** the view state (`lens`, `x`, `y`, `z`), `showtitle`,
  `showhistogram`, `showlineprofile`, `measuretype`.
- Coordinates may fall outside the image (annotations made on the macro view). That's
  valid: readers keep them.

## HALO XML

Indica Labs HALO's `.annotations` export: common in pharma and core facilities. No public
spec; what follows is from one export made by HALO 4.2.6399.90 (`corpus/formats/halo/`),
checked against HALO's own rendering of it. It looks like Aperio's XML, simplified:

```xml
<Annotations>
  <Annotation Name="Layer 1" Visible="True" LineColor="5634047">   <!-- a layer; COLORREF -->
    <Regions>
      <Region Type="Polygon" HasEndcaps="0" NegativeROA="0">
        <Vertices><V X="-661" Y="1332" /> ...</Vertices>
      </Region>
```

### Reading

- **Detection:** the root is `<Annotations>`, as in Aperio; HALO's vertices are `<V>`,
  Aperio's `<Vertex>`.
- **Coordinates:** level-0 pixels, origin top-left, as integers. They may fall outside the
  image.
- **Layers:** `<Annotation>`, with `Name`, `Visible` (`True`/`False`) and `LineColor` (a
  COLORREF, as Aperio). No ids: layers are `halo_<n>` and regions `halo_<n>_<m>`, numbered
  from 1 in order. Classes too with `groupsAsClasses` ("Groups as classes", above).
- **Region types:**
  - `Polygon`: an **area**, closed by the reader when its last vertex isn't its first. HALO
    draws an unclosed one open, but measures it closed: its area is the closed polygon's,
    its length the open path's (settled 2026-12-01 against HALO's region table: three open
    shapes, ends 2.5 to 127 µm apart, each with the closed polygon's area to 0.01 µm²). One
    drawn open gets `unclosed: [0]` (or its ring number on the host, as a hole), as in
    Aperio; HALO repeats the first vertex of one drawn closed. Its
    freehand line tool saves as `Polygon` too, so a "line" drawn with it is an area as well.
    Fewer than 3 distinct vertices: a line.
  - `Rectangle`: 5 vertices, closed.
  - `Ellipse`: two corners of its box; read as the 128-segment ring with the ellipse hint.
  - `Ruler`: two vertices; a line with `"type": "measure"`.
  - `Pin`: one vertex; a point.
- **Negative regions** (`NegativeROA="1"`): holes by the Aperio rule (a closed negative
  region wholly inside a positive polygon of its layer is a hole of the smallest one);
  anything else stays a feature with `"negative": true` (and `NegativeROA` kept). An
  unclosed exclusion is an area like any `Polygon` (the sample's small loops in layers 7
  and 8).
- **Measurements** (HALO's region table, not in the export): area of the closed polygon;
  length of the open path (as Aperio's `Length`).
- **Kept under `halo`:** every attribute of the root (if any), layer and region
  (`HasEndcaps`'s meaning is unknown: the sample's ruler has `0` and is drawn with end caps).
- Regions have no text, class or color of their own in this export.

### HALO's GeoJSON export

HALO also exports GeoJSON (`corpus/formats/qupath/CMU-1-Small-Region.halo-one-of-each.geojson`,
the same 52 regions). It's QuPath 0.3's form, so the library reads it as GeoJSON, but it
loses much of what the XML has: prefer the XML.

- **Exclusions are gone:** HALO warns that "all exclusion regions are converted to regular
  annotation regions for GeoJSON compatibility", and nothing marks them.
- **Lines and areas look the same:** every freehand `Polygon` is a `LineString`, closed or
  not, though HALO measures them all as areas; only rectangles (closed `Polygon`s) and
  ellipses (101-position rings, no hint) come out as polygons.
- **Rulers** are plain 2-point `LineString`s; **pins** `Point`s.
- **Layers** are only each feature's `classification.name` (with the layer's color as
  `colorRGB`); `object_type` and `isLocked` as QuPath 0.3 wrote them.

### Writing

Not yet: reading first (plan.md). A writer would follow Aperio's: holes as negative
regions, everything kept under `halo` restored.

## ASAP XML

ASAP's annotation XML, also the format of CAMELYON16/17 and many datasets since. No spec;
what follows is from ASAP's source (2.x, `annotation/XmlRepository.cpp` and the
`ASAP/annotation/*QtAnnotation.cpp` drawing code) and two files saved by ASAP 2.2
(`corpus/formats/asap/`), checked against its rendering and its own mask export.

```xml
<ASAP_Annotations>
  <Annotations>
    <Annotation Name="Annotation 0" Type="Polygon" PartOfGroup="Tumor" Color="#F4FA58">
      <Coordinates><Coordinate Order="0" X="683.959351" Y="790.353027" /> ...</Coordinates>
    </Annotation>
  </Annotations>
  <AnnotationGroups>
    <Group Name="Tumor" PartOfGroup="None" Color="#64FE2E"><Attributes /></Group>
  </AnnotationGroups>
</ASAP_Annotations>
```

### Reading

- **Coordinates:** level-0 pixels, as floats. Placed by `Order`, as ASAP does; if the
  Orders aren't 0 to n-1, document order, reported.
- **Layers:** one per `<Group>`, in order (`asap_group_<n>`, named after the group). Groups
  can nest (`PartOfGroup`); layers are flat, and the nesting is kept under `asap`. Classes
  too with `groupsAsClasses` ("Groups as classes", above): a feature's class is its own
  group.
- **Colors:** ASAP draws an annotation in a group in the color of its *root* group,
  ignoring its own `Color` and any inner group's. So a layer's color is its root group's,
  and its features carry no color of their own (their `Color` is kept under `asap`).
  Annotations in no group (`PartOfGroup="None"`, or a group that isn't defined, reported)
  go in a last layer, `asap_ungrouped` ("Ungrouped"), each with its own `Color` as its
  color. Missing colors are ASAP's yellow, `#F4FA58`.
- **Types:**
  - `Dot`: a point. `PointSet`: a multipoint (ASAP draws a point set blue whatever its
    color, unless selected; not modeled).
  - `Polygon`, `Rectangle`: a polygon (ASAP always closes them).
  - `Spline`: a polygon through its points with `"shape": "spline"` (model.md). ASAP draws
    the smooth curve, but its mask export fills the polygon through the points:
    checked with the corpus's `regrouped.mask.tif`, where the spline's mask overlaps the
    polygon 0.985 and the curve 0.876.
  - `Measurement`: a line from the first point to the last, `"type": "measure"`. ASAP
    labels it with that length. (ASAP overwrites a measurement's color with black when it
    loads one, so files it saves again have `#000000`.)
  - `None` or unknown types (ASAP never draws them): read by their point count, reported.
- **Kept under `asap`:** every attribute of each annotation and group, and a group's
  `<Attributes>` (key/value pairs, each `<Attribute>`'s own XML attributes).

### Writing

ASAP's own files come back identical (but for whitespace): the corpus samples round-trip
with nothing dropped. `schema/asap.xsd` has the shape.

- **Groups:** a `<Group>` per layer, but the reader's `asap_ungrouped` layer, whose
  annotations go out with `PartOfGroup="None"`. Group names are unique and never `None`
  (ASAP's word for no group); a clash is renamed, reported. A nested group keeps its parent
  if the parent is still there, and its own color (ASAP draws the root's).
- **Order:** annotations in their original order when every id is the reader's
  `asap_<n>`, else layer by layer.
- **Colors:** a feature's color is its own, else its class's (2026-12-06). An annotation
  in a group is drawn in the group's color, so a feature or class color that differs is
  reported (it's still written as the annotation's `Color`). Ungrouped, the feature's
  color, else its class's, else the layer's.
- **Types:** points `Dot`, multipoints `PointSet`, 2-point measures `Measurement`,
  polygons `Polygon` (`Spline` with the spline hint, `Rectangle` for 4 axis-aligned
  corners). ASAP has no open lines (written as polygons, or a `Measurement` for 2 points),
  holes or exclusions (below), multi-part annotations (one per part), ellipse, circle or
  square hints, classes, or layer style: each reported.
- **Negative polygons** (decided 2026-12-03, from the HALO sample in ASAP; NDPA the same):
  by default every outline is drawn. Each hole is written as a polygon of its own, right
  after its feature, with the feature's name (plus " (hole)"), color and class; a feature
  marked `negative` as an ordinary one. Read back, they're separate polygons, not holes or
  exclusions, and a mask made from them fills them, as it would fill the hole if it were
  dropped. The `skip_negative` option (Python `to_format`; `WSIANNOTATIONS_WRITE_SKIP_NEGATIVE`
  in C) leaves holes and negative features out instead. Reported either way.

## HistomicsTK / Digital Slide Archive JSON

Kitware's annotation JSON, used by DSA deployments and datasets such as NuCLS and BCSS.
The schema is large_image's (`girder_annotation/.../models/annotation.py`,
`AnnotationSchema`; Apache-2.0); what follows is from it and from HistomicsTK's own code
(read at large_image 7cab393, HistomicsTK e9b8752).

```json
[{"_id": "…", "itemId": "…", "annotation": {
   "name": "Regions", "description": "", "attributes": {},
   "elements": [{"type": "polyline", "id": "…", "group": "tumor", "label": {"value": "…"},
                 "closed": true, "points": [[x, y, 0], …], "holes": [[[x, y, 0], …]],
                 "lineColor": "rgb(255, 0, 0)", "lineWidth": 2, "fillColor": "rgba(255, 0, 0, 0.25)"}]}}]
```

### Reading

- **Shapes of a file:** one annotation, a Girder record of one (`{"_id", …, "annotation":
  {…}}`, what DSA's `GET /annotation/item/{id}` and HistomicsTK's downloads give), or a list
  of either. Detected by an object with an `elements` array (and no `layers` or `type`).
- **Coordinates:** level-0 pixels, origin top-left, y down, as `[x, y, z]`; z is ignored
  (reported if it isn't 0).
- **Layers:** one per annotation (`histomicstk_<n>`, its `name`), black (`rgb(0,0,0)`, what
  DSA draws without a `lineColor`), no fill.
- **Elements:**
  - `point`, and `text` (its `text` as the name when it has no label): points.
  - `polyline`: `closed` true is a polygon, its `holes` the holes (rings are closed if
    they aren't, and a repeated closing point isn't doubled); otherwise a line.
  - `rectangle`, `rectanglegrid` (its outline): the four corners turned by `rotation`
    (radians, default 0) about the center, as large_image turns them: in pixel coordinates,
    so a positive rotation turns +x toward +y (clockwise on screen, though the schema says
    counterclockwise). Unrotated and square, the square hint.
  - `ellipse`: `width` and `height` are the full axes. The model's 128-segment ring, turned
    by `rotation`; unrotated, the ellipse hint.
  - `circle`: the model's circle, with the `radius` hint.
  - `arrow`: a line with `"type": "arrow"`; DSA's first point is the head, so it's reversed.
  - `heatmap`, `griddata`, `image`, `pixelmap` aren't shapes: kept in the layer's
    `histomicstk.elements`, reported. So is anything unreadable or unknown.
- **Properties:** `label.value` as `name`; `group` as the `classification` (HistomicsTK's
  class, which its masks are made from), each group listed in `classes` (no color), in the
  order elements name them; `lineColor` as `color`; `fillColor`'s alpha as
  `fillOpacity`; `lineWidth` as `strokeWidth`. Colors are large_image's forms: `#rgb`,
  `#rgba`, `#rrggbb`, `#rrggbbaa`, `rgb(r, g, b)`, `rgba(r, g, b, a)`; anything else is
  reported and dropped.
- **Kept under `histomicstk`:** each element as it was but its `points` and `holes` (so
  `user`, `label`'s display settings, colors with alpha and the like survive); on the
  layer, the annotation but its name and elements (`description`, `attributes`,
  `display`, `legend`), the Girder record but its annotation (`_id`, `itemId`, `created`,
  …), and the elements not read.

### Writing

- **The file:** a JSON list with an annotation per layer: `{"name", …kept, "elements"}`, in
  its Girder record (`{"_id", …, "annotation"}`) when the reader kept one, so DSA's own
  downloads come back in the same shape. Upload each annotation to DSA
  (`POST /annotation?itemId=…`, or HistomicsTK's import).
- **Elements:** an element the reader kept is written back as it was (its `id`, `user`,
  `normal`, label settings, …) when it still draws the feature: a center-based shape
  (rectangle, rectangle grid, ellipse, circle, point, text) whose center, size and
  rotation make the same ring, or a polyline or arrow of the same kind, with new points.
  Otherwise from the geometry: a point; an arrow (2 points, head first) for
  `"type": "arrow"`; an open polyline; a circle for the `radius` hint, an ellipse for the
  ellipse hint, a rectangle for an axis-aligned 4-corner ring, and otherwise a closed
  polyline with its `holes`. A Multi* feature is an element per part (reported).
  Elements the reader didn't draw (heatmaps, …) go first, as it found them.
- **Properties:** `name` as `label.value` (a text element's own text stays its name);
  `classification` as `group`; `color`, else the class's color (2026-12-06), as
  `lineColor` (`rgb(r, g, b)`, or the kept spelling when it's the same color), the
  layer's when the layer isn't black (a class's color is reported lost only when no
  element takes it);
  `fillOpacity` as `fillColor`'s alpha; `strokeWidth` as `lineWidth`. Measurements
  (`"type": "measure"`) are written as lines, splines as their polygon, `negative` regions
  as ordinary ones, and other properties are left out; each is reported.
- The corpus sample comes back the same but for the closing point a polyline repeated
  (the reader drops it).
- **Not checked in a viewer.** DSA is a web application with no desktop client, so no
  written file has been opened in HistomicsUI (the other writers' files have been,
  `corpus/written/README.md`); the corpus sample is hand-written from the schema. Both
  are untested against the real thing until a DSA instance is at hand (plan.md, "Waiting
  on the maintainer").

## BioImagene / VENTANA Image Viewer 3.x XML

The annotation XML of BioImagene's viewer and, very likely, of the VENTANA Image Viewer
3.x built from it. Aperio's structure (corpus/formats/bioimagene/README.md has more), with
region types by name and text and areas as child elements. From one file saved by
BioImagene's viewer in 2011 (40 freehand regions).

### Reading

- **Detection:** `<Annotations>` as in Aperio, with `rt…` region types, a
  `<SlideAnnotation>` or a `<GridMap>`.
- **Coordinates:** level-0 pixels of the image `file` names: the stored `<Area Value>`
  (px²) matches each region's vertices within 3% (pixel counting); the µm² to px² ratio
  is constant (0.2162, so 0.465 µm/px for that scan). The file doesn't give the slide's
  size or resolution, so the slide block comes from the caller.
- **Layers:** `<Annotation>` (no id or name: `bioimagene_<n>`, "Layer <n>"), `LineColor`
  a COLORREF.
- **Regions:** `rtPolyline` a polygon; `rtNegativePen` a negative region, made a hole by
  the Aperio rule or else marked `"negative": true`; `rtRuler` a line from its first vertex to its last, `"type": "measure"`.
  Other types (VENTANA Image Viewer 3.1 has rectangles, ellipses and arrows; their names
  are unseen) are read by vertex count and reported. `<Text Value>` is the name.
- **Kept under `bioimagene`:** the root's attributes (`file`), its `<SlideAnnotation>` and
  `<Counters>` attributes and `<GridMap>` factors; each layer's and region's attributes,
  and a region's child elements but its vertices (`Text`, `Voice`, `Area` with `Value`
  and `Microns`).

### Writing

Not yet.

## 3DHISTECH SlideViewer (MRXS slide object layers)

SlideViewer (and CaseViewer, its predecessor, very likely) saves annotations into the MRXS
slide itself, not beside it: non-hierarchical layers declared in `Slidedat.ini`, indexed
in `Index.dat`, stored in new `DataNNNN.dat` files in the slide's data folder. Worked out
from one sample (corpus/formats/3dhistech/, SlideViewer 2.9); 3DHISTECH publishes nothing on it.
OpenSlide's `Index.dat` layout (its MIRAX driver) is the starting point.

**Index.dat.** After the 5-byte version and the 32-character `SLIDE_ID`, two int32s point
to the hierarchical and non-hierarchical roots. The non-hierarchical root is one int32
pointer per value of every `NONHIER_<n>` layer, in `Slidedat.ini`'s order. Each points to
a record (int32 0, int32 first page); a page is int32 count, int32 next page (0 at the
end), then entries of five int32s: image index, 0, offset, length, file number
(`FILE_<n>` of `[DATAFILE]`). Only listed entries are current: the data files are
append-only, and edited and deleted annotations stay in them.

**Coordinates:** level-0 pixels of the image as OpenSlide reads it, origin its top-left
(not OpenSlide's `bounds-x`/`-y`), so they can be negative or past the image's edge.
Checked by markers placed on nuclei, and by SlideViewer's own lengths and areas at
`LAYER_0_LEVEL_0_SECTION`'s `MICROMETER_PER_PIXEL_X`.

**Layers it adds:**

| `NONHIER_<n>_NAME` | Value | Data |
|--------------------|-------|------|
| `Slide object layer` | `SlideObjectLayer_SlideFlag` | Annotations, XML: entry 0 is a header describing each attribute, the rest one `<data>` each. |
| | `SlideObjectLayer_SlideFlag_History` | The edit log, XML (`<Diff>`, `<SubDiff>`, user and time per change). Not read. |
| `BinaryAnnotationLayer_UserName="Everyone"_type:BinAnnotTmaMasterLayer"` | `BinaryAnnotationSeqDataStore` | TMA cores. |
| `…BinAnnotTmaExtLayer"` | same | TMA core names. |
| `…BinAnnotMarkerCatLayer"` | same | Marker categories. |
| `…BinAnnotMarkerLayer"` | same | Markers. |

Each binary layer also declares a `BinaryAnnotationDataDescription` value, but the sample
stores nothing for it, so the field meanings below are inferred.

**Annotation records** (`<data>`): `object_privilege` (a `descriptor` with `ID`,
`Creator`, `Owner`, `CreationDate` in UTC as `dd/mm/yyyy hh:mm:ss`, `DeletionDate`;
`accessors`), then `slide_flag_data` with a `slide_flag` (bounding box `brLeft`…`brBottom`,
anchor `apX`/`apY`, `Text`, `ObjectGUID`, `LineColor` a COLORREF, `TextBkColor`,
`TextBoxX`/`Y`), a label element and a shape element:

- Label: `SimpleBookmark` (`Caption`, `Desc`) for regions and rulers, `SlideFlag`
  (`Caption`, `Desc`, `Direction`) for arrows. The header also defines `SimpleBookmark2`,
  `TMABookmark` and `ICD` (`Code`, `Desc`, `Version`), unseen. `Caption` is the name shown;
  `Text` keeps the default name ("Annotation 1") after a rename.
- Shape: `polygon_data` with `polygon_points` of `polygon_point` (`polypointX`/`Y`): every
  region tool (rectangle, circle and ellipse as 5- or 31-point polygons, closed by
  repeating the first point; an open polygon without it). `MeasureingBookmark` (sic) with
  two points: a ruler. An arrow has no shape element: its tip is the anchor, and it's
  drawn at a fixed screen size, its tail in the `Direction` (1 is toward the upper right,
  the only value seen).

**Binary records** (TMA master, marker categories, markers): int32 length (the whole
record), bounding box (4 int32), GUID (16 bytes), version byte, then tagged fields, each
a tag byte and a value, up to a 0 byte. Values: int32, byte, GUID, rectangle (4 int32),
color (4 bytes R, G, B, A), and text (int32 byte count, then Latin-1 or UTF-16LE with a
terminating NUL). The TMA extension's records differ: byte 1, version byte, int32
length, GUID, tagged fields.

| Layer | Version | Fields |
|-------|---------|--------|
| TMA master | 0x10 | 1 GUID (its own, the extension's key), 2 rectangle (the 1-px center), 3 int32 the core's diameter in µm, 4 int32 a second size in µm (larger than 3: an outer ring?), 5 color |
| TMA extension | 0x10 | 6 text (name), 7 text (empty) |
| Marker category | 0x10 | 1 int32 (5), 2 byte (1 or 0), 3 color, 4 color (the same as 3 so far), 5 int32 (2), 6 UTF-16 text (name) |
| Marker | 0x11 | 1 int32 (−1), 2 GUID (its category); the point is the bounding box's top-left |

### Reading

Implemented by [corpus/tools/reference_reader.py](corpus/tools/reference_reader.py) and the
library (`readSlideviewer` and friends in `core/src/formats.cpp`). The input is the slide's
data folder (or a copy of the files SlideViewer wrote):

- **On disk:** `readAnnotationsFile` (C: `wsiannotations_document_read_file`; Python:
  `Document.read`) takes the slide's `.mrxs` file, which means the data folder beside it
  of the same name, or the data folder itself. It reads `Slidedat.ini` and `Index.dat`,
  then only the data files the annotation records point into, never the image tiles.
- **In memory** (an archive, a server's blob store): `slideviewerDataFiles` names the data
  files to load, from `Slidedat.ini` and `Index.dat`; `readSlideviewer` takes all of them
  by name (matched ignoring case). C: `wsiannotations_slideviewer_data_files` and
  `wsiannotations_document_read_slideviewer`; Python: `slideviewer_data_files` and
  `Document.from_slideviewer`.
- **Errors:** a file missing is `missing-file` (C: `WSIANNOTATIONS_ERROR_FILE`); a
  `Slidedat.ini` without the keys it needs, or an `Index.dat` cut short or pointing past
  a file's end, is a read error. A record that doesn't parse is skipped and reported
  (`feature-skipped`, `class-skipped`), and the rest are read.

The slide block's µm per pixel come from `Slidedat.ini` (`LAYER_0_LEVEL_0_SECTION`), and
the caller's slide wins (its width and height too: `Slidedat.ini` doesn't say them as
OpenSlide does). A TMA core's radius uses that µm per pixel.

- **Layers:** `slideviewer` "Annotations", `slideviewer_tma` "TMA cores",
  `slideviewer_markers` "Markers", each only when it has something; `fillOpacity` 0.
- **Annotations:** `id` the `ObjectGUID` (lowercase, no braces); `name` from `Caption`,
  `description` from `Desc` when not empty, `color` from `LineColor`, `created` from
  `CreationDate`. A closed `polygon_data` is a `Polygon`, an open one a `LineString`; a
  ruler a `LineString` with `type: "measure"`; an arrow a `Point` at its tip (the model's
  arrows are lines, and SlideViewer's has no length in slide pixels). A polygon with no
  area is kept and reported. Everything else, but coordinates, is kept under
  `slideviewer`: `descriptor`, `accessors`, `slide_flag` (without the bounding box and
  anchor), and the label and shape elements' attributes by element name.
- **TMA cores:** `id` the GUID; a `Polygon` (the 128-segment ring) with a `radius` hint of
  half the diameter; `name` from the extension, `color` from field 5. Kept under
  `slideviewer`: `guid`, `diameterUm`, `field4`, `alpha`, `field7`.
- **Markers:** `Point`s with `classification` their category's name. The categories are
  the document's classes, in order, with field 3 as the color; everything a category
  holds is kept on the markers layer as `slideviewer.categories`.

### SlideMaster's XML export

`<annotation_meta_data version="1.1">`: a `source` and a `destination` region of interest
(the image's and the non-empty area's sizes, offsets 0), µm per pixel, and `annotation`s
(`name`, `color_bgr` as hex in B, G, R order, `type`) in the same coordinates as the slide's
own records. `polygon` has `p` points; `circle` (TMA cores) `x`, `y` and `r` in px. It
holds only regions and TMA cores, closes open polygons and reverses point order. The
reference reader and the library (`readSlidemaster`, detected by `readAnnotations` from
the root element) read it into one layer, `slidemaster` "SlideMaster export": `id`
`slidemaster_<n>` in file order, `name`, `color`; a `polygon` closed, a `circle` the
128-segment ring with a `radius` hint. The regions of interest are kept on the layer
under `slidemaster`.

### Writing

Not planned: writing means adding records to a slide's own files.

## DICOM Microscopy Bulk Simple Annotations

The standard's annotation object (Supplement 222; PS3.3 A.87 and C.37; SOP class
1.2.840.10008.5.1.4.1.1.91.1, modality `ANN`): groups of annotations of one graphic type,
their coordinates in bulk binary arrays. Made by highdicom, IDC's converters and the
WG-26 connectathons' tools. From the standard, highdicom's code, and the samples in
`corpus/formats/dicom/` (highdicom's, three from IDC, two synthetic).

### Reading

- **The file:** a DICOM Part 10 file (`DICM` after a 128-byte preamble), explicit or
  implicit VR little endian, read by the library's own small parser (`core/src/dicom.cpp`;
  the reference reader uses pydicom, as the independent check). Sequences and items of
  defined and undefined length. Deflated and big endian files are refused ("unsupported").
  Implicit VR knows only the elements in the parser's dictionary; others are kept as
  base64.
- **Not annotations:** a DICOM file of another SOP class is refused, unless its modality is
  `ANN` (read as Simple, reported).
- **Coordinates:** `AnnotationCoordinateType` `2D`: level-0 pixels of the image's total
  pixel matrix, (column, row), as the model's. `3D` (slide coordinates in mm) is refused
  for now. `PixelOriginInterpretation` `FRAME` is read as if `VOLUME`, and reported.
- **Layers:** one per annotation group (`dicom_<AnnotationGroupNumber>`), named by its
  `AnnotationGroupLabel` ("Group <n>" without one), colored by its
  `RecommendedDisplayCIELabValue` converted to sRGB as DCMTK and highdicom convert it
  (D50 to D65, linear Bradford), yellow without one.
- **Annotations,** `dicom_<group>_<n>`, by `GraphicType`:
  - `POINT`: a point.
  - `POLYLINE`: a line; `POLYGON`: a polygon (closed by the reader; one of fewer than 3
    points is read as a line, reported). Both through `LongPrimitivePointIndexList`, the
    1-based index of each annotation's first value (not point) in the coordinates; one
    starting at 0 is read as 0-based, reported.
  - `RECTANGLE`: its 4 corners as a polygon; an axis-aligned square gets the square hint.
  - `ELLIPSE`: 4 points, the major axis's ends then the minor's. Axis-aligned, the model's
    ring with the ellipse hint; turned, the ring turned to the major axis, without a hint.
  - Coordinates from `PointCoordinatesData` (32-bit floats, read as the shortest decimal
    that's the same float) or `DoublePointCoordinatesData`.
- **Classes:** one per `AnnotationPropertyTypeCodeSequence` meaning (e.g. "Nucleus"), each
  annotation's `classification`, with the group's codes as the class's (model.md,
  "Codes"): the category code, the type code, the type modifier codes, each with its
  `CodingSchemeVersion` and its `EquivalentCodeSequence` as `equivalents` (one level). Its
  color is the group's, on the layer. Two groups with the same meaning but different codes:
  the first group's are kept, reported.
- **Provenance** (model.md): the group's `AnnotationGroupGenerationType` as the `method`,
  the first algorithm's `AlgorithmName` and `AlgorithmVersion` as the `algorithm`, and the
  document's `ContentCreatorName` as the `creator` of every layer.
- **Properties:** each annotation's measurements under
  `dicom.measurements`, by the measurement's concept name (`{"Area": 40}`; a repeated name
  gets " (2)"), the values for every annotation or those in `AnnotationIndexList`.
- **Kept under `dicom`:** on the document, its identity (SOP class and instance, study,
  series, patient and container IDs, manufacturer), content label and description, the
  coordinate type and origin, the images it refers to, and any top-level `006A` element
  the reader doesn't know; on each layer, the group but its bulk data and what the class
  and provenance hold (`group`: number, UID, label, the algorithm (for its family code,
  source and parameters), and any element the reader doesn't know,
  keyed `gggg,eeee`, so Supplement 255's will be there), and its measurements'
  definitions (concept and unit codes). Values: text, numbers, lists of objects for
  sequences, base64 for anything else. The specimen (the Specimen module: container and
  specimen descriptions, with their preparation steps and anatomy codes) and the series'
  `Laterality` are kept whole as `dicom.specimen`, in DICOM's JSON model (PS3.18 F.2:
  keyed `GGGGEEEE`, `{"vr", "Value"}`, person names as `{"Alphabetic"}`, IS and DS as
  numbers when they're JSON numbers, binary values as `InlineBinary`), since they hold
  elements of every kind.
- **No holes:** Supplement 222 has none, and forbids keyholing.
- **Supplement 255** (Microscopy Bulk Enhanced Annotations; a public comment draft, 2026,
  its tags not yet assigned): groups in a "mutual exclusivity group" with an order, the
  higher order winning where they overlap: holes and exclusions, like Aperio's and HALO's
  negative regions. Until its tags are assigned, a file of it reads as Simple (reported),
  its new elements kept under `dicom`. Once they are, the reader resolves the order into
  holes (Clipper2), as the model has them (interior rings).

### Writing

- **On a slide:** an annotation file joins the slide's study and refers to its
  full-resolution image, so the writer takes the slide's DICOM file (any instance of that
  image; only its header is read, so its first megabytes will do). It must be a whole-slide
  image (`VL Whole Slide Microscopy Image`), its `ImageType` `VOLUME`, and, when the
  document has the slide's size, a total pixel matrix of that size (another level's
  coordinates would be wrong). A document read from DICOM may instead reuse what the reader
  kept (study, patient, the image it was on). Otherwise writing refuses ("needs-slide").
- **The file:** a new instance in a new series of the slide's study: Supplement 222, explicit
  VR little endian, `2D`, `VOLUME`, new 2.25 UIDs, the slide's patient and study fields,
  `ReferencedImageSequence` and `ReferencedSeriesSequence` to the image, and this library
  as the equipment. The slide's specimen (its Specimen module, which the annotations IOD
  allows) and `Laterality`, copied as they are, text in UTF-8; or, for a document read from
  DICOM, the kept `dicom.specimen`. Besides naming the specimen, it tells a reader whether
  the series needs a laterality. `CodingSchemeIdentificationSequence` names `99WSIANN` when
  the file uses it. No `AnnotationAppliesToAllZPlanes` or `CommonZCoordinateValue`: the
  standard has them only for `3D` coordinates.
- **Groups:** one per layer, class and graphic type, in order: a point `POINT`, a line
  `POLYLINE`, a polygon `ELLIPSE` (ellipse or circle hint, or a turned ellipse the reader
  made), `RECTANGLE` (an axis-aligned 4-corner ring, or one from a `RECTANGLE` group), else
  `POLYGON`; a Multi* feature an annotation per part. Labeled by the layer's name (by the
  class when a layer has several), colored by the class's color or the layer's (CIELab).
  Codes: the class's category, code and modifiers, with their versions and equivalents
  (model.md, "Codes"); for what the class doesn't have, the local category "Annotation"
  and a type named after the class (scheme `99WSIANN`). A value longer than 16 characters
  goes in `LongCodeValue`, or `URNCodeValue` when it's a URN or URL. The layer's provenance:
  its `method` as the generation type (`MANUAL` without one); its `algorithm` as the
  algorithm, the reader's kept item while its name and version are the same (so its family
  code, source and parameters stay), else a new one with a local family code; an
  automatic or semiautomatic layer without an algorithm gets one named "unknown", since
  DICOM requires it. The creator is the document's `ContentCreatorName` when every layer
  that names one names the same; different creators are reported. Coordinates as 32-bit
  floats when every one is exactly one, else doubles. A layer the reader made from a group
  gets its measurements (`dicom.measurements`, with their kept definitions) back.
- **Reported, once per kind:** holes (Supplement 222 has none: outer rings are written),
  `negative` regions, names, arrows and rulers (lines), splines and circles, features' own
  colors, multi-part features, classes no feature uses, hidden classes (written as shown),
  and other properties.
- The corpus samples come back the same, but for the synthetic one's 2-point polygon, which
  reads as a line and so goes out as one.
- **Checked by dciodvfy** (dicom3tools, the standard's validator; `corpus/tools/check_dicom.py`,
  run in CI): every corpus sample written as DICOM, each DICOM sample written back and every
  other format's on a synthetic slide with a specimen, has no errors of its own. What's
  left is dciodvfy's false positive on `CommonZCoordinateValue` (reported on every 2D group
  whether it's there or not; highdicom's and IDC's files get it too), and, for a sample
  written back, the errors its input has (two highdicom samples' incomplete specimens and
  missing referenced series). Warnings: `99WSIANN`, like any scheme outside dciodvfy's
  list, and the inputs' own.

## COCO and masks

Export for machine learning, one way: nothing reads these back. Both label features the same
way, and both cover the slide (its size from the slide block, else 0,0 to the features' far
corner) or a `region` (x, y, width, height in level-0 pixels), at a `downsample` (output
pixels are that many level-0 pixels wide).

**Labels.** By class (`properties.classification.name`), else the layer's name (`auto`, the
default); by class only; by layer; or, for masks, by feature (an instance mask). Values and
category ids are 1, 2, ... in order: the document's classes first, then other labels as
features name them. Each feature gets one whether or not it's drawn, so drawing lines or not
doesn't renumber anything. Give `labels`, a list of names, to fix the order across slides (a
training set needs the same value for "tumor" on every slide); features with other labels are
then left out and reported as `unlabeled`.

**Areas** are read as every operation reads them (operations.md, `makeValid`): each polygon's
rings even-odd, then its parts merged. A self-crossing freehand outline covers what it
encloses, in the mask and in COCO alike.

### Masks

- A pixel takes a feature's value when its center is inside the feature, holes excluded. So
  a 4 x 4 square from (2, 2) to (6, 6) is exactly 16 pixels, and a hole shows whatever lies
  under it. Later features paint over earlier ones, in layer and feature order.
- **Lines** are drawn `line_width` output pixels wide (round ends), or left out (reported)
  when it's 0, the default. **Points** are always left out (reported).
- **Pixels:** 1 byte when the labels fit (255 or fewer), else 2, else 4, little-endian, row
  by row. Python: `Document.to_mask()` returns them (`Mask.to_numpy()` gives an array),
  `Document.write_mask(path)` a grayscale PNG, 8- or 16-bit, with no palette; over 65535
  labels needs the raw pixels. The PNG encoder is ours (a fixed-Huffman deflate, which
  compresses masks well enough), so there's no zlib dependency.
- At most 4 GiB of pixels: a whole slide at full resolution usually needs a `downsample` or
  a `region`.

### COCO

[COCO](https://cocodataset.org/#format-data)'s object detection and instance segmentation
JSON, as Detectron2, MMDetection, torchvision and pycocotools read it.

- **Images:** one for the slide or region, or with `tile_size` (output pixels) one per
  tile, `tile_overlap` pixels shared with each neighbor. Every tile is the full size: one at
  the right or bottom edge reaches past the slide as padding, and its annotations stop at
  the slide's edge. Tiles with no annotation are left out unless `empty_tiles`. Each image
  has COCO's `id`, `file_name`, `width` and `height`, and ours: `x` and `y` (its corner in
  level-0 pixels) and `downsample`, which say where to cut it from the slide. A tile's
  `file_name` is `image_name` with `_<x>_<y>` before its extension (`slide_4096_8192.png`).
- **Categories:** one per label (above), `supercategory` empty.
- **Annotations:** one per area feature per image it reaches, cut to the image: COCO's
  `segmentation` (polygons, one per part), `area` (of the cut shape, holes subtracted),
  `bbox` (x, y, width, height), `iscrowd` 0, and our `feature_id`, the feature it came from.
  Coordinates, areas and boxes are rounded to `decimals` (2).
- **Holes:** COCO's polygons have none, and listing a hole as one more polygon fills it
  (pycocotools merges a segmentation's polygons). So each hole is joined to the outline by
  a cut: the ring walks from the outline to the hole's leftmost point, around the hole the
  other way, and back the same way. A segment walked twice adds nothing to the fill, under
  even-odd or nonzero, so the hole stays empty and the area is right. The cut shows as a
  hairline when the polygon is drawn as an outline. RLE would also do, but needs the whole
  image's size per annotation; polygons stay readable.
- **Lines and points** have no place and are reported (`line`, `point`).

## Not yet researched

In rough priority order:

1. **Roche current software (uPath, navify)**: unknown whether it can export annotations
   to a portable file at all.
2. Maybe later: Sedeen session XML, OME-XML ROIs (OMERO, Bio-Formats), ImageJ ROI sets,
   SlideRunner SQLite (MIDOG), TIAToolbox's annotation store.
