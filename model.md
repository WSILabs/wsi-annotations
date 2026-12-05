# Canonical annotation model

**Status:** spec 1.0, tagged `spec-1.0` on 2026-12-04. Draft 1 (2026-11-29) settled the
questions left open in draft 0, and the 1.0 scope (classes and layers, codes, provenance,
colors) was settled on 2026-12-04; see [Decisions](#decisions). It started from what
openscope-qt reads and writes: QuPath's GeoJSON conventions plus wsi-viewer's layer
documents. Every app should be able to read and write it without loss. Later changes are
minor versions that only add optional keys ([Versioning](#versioning)). The written form is
also a JSON Schema, [schema/](schema/README.md).

## Coordinates

- **Level-0 pixels** of the slide, origin at the top-left of the full-resolution image,
  x to the right, **y down**. Values are doubles, and fractional pixels are allowed.
- No physical units in the model. Formats that store microns or nanometers (Aperio
  measurements, NDPA's nm from the slide center) are converted by their reader and writer
  using the slide's geometry (see [Slide geometry](#slide-geometry)).
- Only 2D. Readers ignore a third coordinate. A format's focal plane or z (Aperio's
  `ImageFocus`, NDPA's `z`) is kept as a property under the format's own name; it has no
  canonical meaning in 1.0.

## Document

A canonical document is a JSON object. Its layer list is wsi-viewer's:

```json
{
  "wsiAnnotations": { "version": "1.0" },
  "slide": { "width": 51200, "height": 38144, "mppX": 0.4561, "mppY": 0.4561 },
  "classes": [
    { "name": "Tumor", "color": "#c83232",
      "code": { "scheme": "SCT", "value": "108369006", "meaning": "Neoplasm" } },
    { "name": "Stroma", "color": "#96c864", "visible": false }
  ],
  "layers": [
    {
      "id": "layer_1764400000000",
      "name": "Annotations",
      "color": "#ff0000",
      "fillOpacity": 0.3,
      "strokeWidth": 2,
      "opacity": 1,
      "visible": true,
      "type": "canvas",
      "provenance": { "creator": "Dr. A", "method": "manual" },
      "features": { "type": "FeatureCollection", "features": [ ... ] }
    }
  ]
}
```

| Key | Type | Meaning |
|-----|------|---------|
| `wsiAnnotations` | object | `{ "version": "major.minor" }`: the spec version the file follows. Writers may add `"writer": { "name", "version" }`. See [Versioning](#versioning). |
| `slide` | object | Optional: the slide's geometry, so formats in physical units convert without the slide at hand. See [Slide geometry](#slide-geometry). |
| `classes` | array | The document's class list, in display order. Optional. |
| `layers` | array | The layers, in drawing order (the first is drawn first, at the bottom). Required, and may be empty. |
| anything else | any | Kept as-is (for example openscope-qt's `openscope` block in autosave files). |

### Classes and layers

A document groups its features two ways, and each has one job:

- A **class** is what a feature **is**: tumor, stroma, a lymph node. It's the meaning that
  masks, counts and reports are built from, and it's the same whoever or whatever drew the
  feature. A feature has at most one class (its `classification`).
- A **layer** is how features are **organized**: who or what made them (its
  [provenance](#provenance)), and which are shown, hidden, locked or drawn over each other
  together. "Dr. A's review", "model v2 output" and "Region set 2" are layers.

So a layer named "Tumor" holding only tumor is a layer used as a class, and a reader that
can tell should make it a class (formats.md says what each reader does with a format's
groups). A document can have one layer and many classes (one annotator's work), or many
layers and one class (several annotators' outlines of the same thing).

**Color follows meaning.** A feature is drawn in the first of:

1. its own `color`: an exception for one feature, kept but not the usual way to style;
2. its class's `color`: the usual one, so tumor looks like tumor whoever drew it;
3. its layer's `color`: the fallback, for features with no class (or a class without a
   color), and for apps with no classes (wsi-viewer).

A layer's own job is visibility, opacity and lock. An app may offer to color by layer
instead (to compare annotators, say); the stored colors mean what's above.

### Classes

| Key | Type | Meaning |
|-----|------|---------|
| `name` | string | Unique within the document. Features refer to classes by name. |
| `color` | string | `#rrggbb`. Optional: a class without one leaves its features to their layer's color. |
| `visible` | bool | Default `true`. Written only when `false`. |
| `category` | code | The broad kind, such as "Morphologically abnormal structure". Optional. See [Codes](#codes). |
| `code` | code | What it is, such as SNOMED CT "Neoplasm". Optional. |
| `modifiers` | array of codes | Refinements, such as "Left". Optional. |

A class can be listed without any feature using it (a slide's working class list). A
feature can also name a class that isn't listed. Readers add it to the end of the list,
taking the color from the first of its features' `classification.color` that has one, or
no color. The class list holds a class's only color: a feature's `classification.color`
is read for that and nothing else, and isn't kept. A different one from the listed class's
is reported, and the class's is used.

### Codes

A class can say what it is in a standard vocabulary, so it survives conversion and can be
matched across documents by meaning rather than by spelling. The three keys are DICOM's
annotation codes, one to one:

| Class key | DICOM (Microscopy Bulk Simple Annotations) |
|-----------|----------------------|
| `category` | Annotation Property Category Code Sequence |
| `code` | Annotation Property Type Code Sequence |
| `modifiers` | Annotation Property Type Modifier Code Sequence |

Every code has the same shape:

```json
{ "scheme": "SCT", "value": "108369006", "meaning": "Neoplasm", "schemeVersion": "2025-09",
  "equivalents": [ { "scheme": "NCIt", "value": "C3262", "meaning": "Neoplasm" } ] }
```

| Key | Type | Meaning | DICOM |
|-----|------|---------|-------|
| `scheme` | string | The coding scheme designator: `SCT`, `NCIt`, `DCM`, or a lab's own. Required. | Coding Scheme Designator |
| `value` | string | The code. Required. | Code Value (Long Code Value or URN Code Value when it's long) |
| `meaning` | string | Readable text. Required. | Code Meaning |
| `schemeVersion` | string | Optional, when the scheme needs one. | Coding Scheme Version |
| `equivalents` | array of codes | The same concept in other schemes. One level only: an equivalent has no equivalents. | Equivalent Code Sequence |

- All three class keys are optional, and so is each on its own. DICOM requires a category
  and a type for each annotation group, so its writer fills in what's missing: the local
  category "Annotation" (scheme `99WSIANN`, private schemes begin with `99`) and a type
  made from the class's name. `schema/validate.py` warns about a class with a `code` and
  no `category`.
- A code is only on the class. A feature names its class, so the thousands of features in
  a detection layer don't repeat it.
- Readers drop a code without a scheme, value or meaning, and an equivalent's own
  equivalents, and report it. Other keys in a code are kept.

### Layers

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `id` | string | generated | Unique within the document. |
| `name` | string | `id` | Display name. |
| `color` | string | `#ff0000` | `#rrggbb`. Stroke color for features without their own. |
| `fillOpacity` | number | 0.3 | Area fill, 0–1. |
| `strokeWidth` | number | 2 | Screen pixels. |
| `opacity` | number | 1 | The whole layer, 0–1. |
| `visible` | bool | `true` | |
| `locked` | bool | `false` | Its features can't be edited or deleted. Written only when `true` (wsi-viewer has no lock). |
| `type` | string | `"canvas"` | wsi-viewer's renderer hint. Kept as-is. |
| `provenance` | object | | Who or what made its features. Optional. See [Provenance](#provenance). |
| `features` | FeatureCollection, or a bare array of features | | The features, in drawing order. Writers write a FeatureCollection. |
| anything else | any | | Kept as-is. |

### Provenance

Where a layer's features came from:

```json
"provenance": { "creator": "Dr. A", "method": "semiautomatic",
                "algorithm": { "name": "tumor-seg", "version": "1.4" } }
```

| Key | Type | Meaning | DICOM |
|-----|------|---------|-------|
| `creator` | string | The annotator: a name or an id. | Content Creator's Name (the document's: written when every layer that names one names the same) |
| `method` | string | `"manual"`, `"automatic"` or `"semiautomatic"`. | Annotation Group Generation Type |
| `algorithm` | `{name, version}` | For automatic and semiautomatic layers: the algorithm. `name` is required, `version` optional. | Annotation Group Algorithm Identification Sequence |

Every key is optional. Readers repair a method in the wrong case and drop what doesn't
fit, reporting either. `provenance` is an object so it can grow in a later minor version
(a kit or protocol, a sign-off status): readers keep keys in it they don't know.

## Features

A feature is a GeoJSON `Feature` (RFC 7946 structure, but in pixel coordinates rather
than WGS 84):

```json
{
  "type": "Feature",
  "id": "polygon_1764400000123",
  "geometry": { "type": "Polygon", "coordinates": [[[100, 100], [400, 100], [400, 300], [100, 100]]] },
  "properties": {
    "objectType": "annotation",
    "name": "Region 1",
    "classification": { "name": "Tumor" },
    "created": "2026-11-29T15:04:05.123Z"
  }
}
```

### id

- A string, **unique within the document** (across all layers). Readers turn numeric ids
  into strings (`'g'`, 17 digits).
- openscope-qt generates `<tool>_<epoch ms>` (wsi-viewer style), for example
  `polygon_1764400000123`.
- **Missing id:** readers generate one in the same style. For tests, readers can count
  generated ids from 0 instead of the clock (`polygon_0`, `line_1`, …; the library's
  "reproducible ids" read option), so a file without ids reads the same every time.
- **Duplicate id:** readers keep the first feature with it, give each later one a new id,
  and report the change.

### Geometry

| Type | Rules |
|------|-------|
| `Point` | One position. |
| `LineString` | At least 2 positions. |
| `Polygon` | One or more rings of at least 3 positions. The first ring is the outer boundary; the rest are holes. |
| `MultiPoint`, `MultiLineString`, `MultiPolygon` | One or more parts, each following the single type's rules. |

- `GeometryCollection` isn't supported. Readers skip such features and report it.
- A feature without valid geometry is skipped with a warning. The rest of the file still
  loads.
- **Ring closure:** writers write closed rings (the last position repeats the first), as
  GeoJSON requires. Readers accept open rings too, and close them.
- **Winding order:** readers must not depend on it, and writers don't promise one.
  (RFC 7946's counterclockwise rule assumes y up, which pixel coordinates aren't.)
- Self-intersecting polygons are allowed in the file. Operations may repair them, but I/O
  never changes geometry (beyond closing open rings).

### Properties

`properties` is an open bag: **readers keep every property they don't understand, and
writers write it back.** These are the ones with a defined meaning:

| Property | Type | From | Meaning |
|----------|------|------|---------|
| `name` | string | QuPath | Display name. |
| `description` | string | NDPA, QuPath | Free text about the feature (NDPA's `details`, QuPath's description in `metadata`). |
| `classification` | `{name}` | QuPath | The feature's class, by name. Its color is the class list's (see [Classes](#classes)). |
| `color` | string | QuPath | `#rrggbb`. The feature's own color, above its class's and its layer's. |
| `fillOpacity`, `strokeWidth` | number | wsi-viewer | Per-feature overrides of the layer's values. openscope-qt keeps them but doesn't use them yet. |
| `isLocked` | bool | QuPath | The feature can't be edited or deleted. |
| `objectType` | string | QuPath | `"annotation"` or `"detection"`. The QuPath GeoJSON writer adds `"annotation"` when it's missing, so QuPath imports the file. Its presence marks a feature, and a file, as QuPath's. |
| `created` | string | openscope-qt | When it was made: ISO 8601, UTC, milliseconds. |
| `type` | string | openscope-qt | What a line is: `"arrow"` (head at the last position, unless `arrowhead` says otherwise) or `"measure"` (drawn with end ticks and its length). Absent for plain features. |
| `arrowhead` | string | QuPath | With `type: "arrow"`: where its heads are, `"end"` (the last position; the default, so usually absent), `"start"` (the first) or `"both"`. Formats whose arrows have one head at a fixed end get a start arrow reversed (the same picture) and lose the second head of a both (reported). |
| `arrowSize` | number | openscope-qt | Arrowhead size in screen px, 4–30, default 15. |
| `markerShape` | string | openscope-qt | Point marker: `"circle"` (default), `"square"`, `"diamond"`, `"cross"`. |
| `markerSize` | number | openscope-qt | Point marker size in screen px, 4–24, default 10. |
| `radius` | number | openscope-qt | Shape hint: the polygon is a circle of this radius (level-0 px). |
| `shape` | string | openscope-qt, ASAP | Shape hint: `"square"`, `"ellipse"` or `"spline"`. |
| `unclosed` | array of integers | Aperio, HALO | Shape hint: which of a polygon's rings are drawn without their closing side (see [Shape hints](#shape-hints)). |
| `negative` | bool | Aperio, HALO, BioImagene | An exclusion: the feature's area is taken out of its layer's other regions, as Aperio's and HALO's negative regions are. Readers make a negative region inside a polygon of its layer a hole of that polygon, and mark the rest `negative: true`. Absent means false. The library's geometry operations don't apply it yet: they see the feature as drawn. |

Display color is resolved in this order: the feature's `color`, then its class's `color`
(from the class list), then its layer's `color` ([Classes and layers](#classes-and-layers)).

**Values out of range.** A property in the table whose value doesn't fit its type or
range is **repaired** by readers where that's possible, and **dropped** where it isn't;
either way the reader reports it. Repairs: a `created` time to UTC with milliseconds (an
offset is converted, a missing zone is taken as UTC, extra fraction digits are cut), a
number clamped to its range or read from a string, an enum value in the wrong case, a
number or boolean `name`, `"true"`/`"false"` or 0/1 for `isLocked`, and a bare string
`classification` as its name, and `shape: "circle"` as the hint the ring fits: `radius` when it's
a circle by the rules below, `shape: "ellipse"` when it's an ellipse. So what writers write
is always a valid document. Unknown
properties are never changed.

**Format properties.** A reader keeps whatever a vendor format has that the model doesn't
under a key named after the format (`aperio`, `ndpa`, …), on the document, the layer or
the feature, verbatim, with values as strings. A writer for the same format uses them to
restore what it can (an NDPA circle, an Aperio layer's type), and every other writer
passes them through. [formats.md](formats.md) lists what each reader keeps.

**Colors.** Every color is written `"#rrggbb"`, in lowercase: layers', classes' and
features'. Opacity is separate (`fillOpacity`, `opacity`), so there's no alpha. Readers
accept `[r, g, b]` (extra values ignored), uppercase, and QuPath's older packed ARGB
integer, wherever a color appears, and rewrite them so.

**QuPath 0.3's spellings.** QuPath 0.3 wrote `object_type` and a classification's
`colorRGB` (a packed ARGB integer); 0.4 renamed them `objectType` and `color`, and still
reads the old ones. Readers do too: `object_type` becomes `objectType` (when its value is
one `objectType` takes), `colorRGB` becomes the classification's `color` (when it has none).
HALO's GeoJSON export writes these. The QuPath GeoJSON writer writes QuPath's own
forms: `[r, g, b]`, and each feature's class color on its `classification`, since QuPath
has no class list.

**Sizes.** Stroke widths, marker sizes and arrowhead sizes are screen pixels: they look
the same at every zoom. A level-0 option, for figures and export at a fixed scale, may
come in a later minor version.

### Shape hints

Circles, ellipses, squares and splines are stored as plain polygons, so every reader can
draw them. A hint says what the polygon was drawn as:

- `radius`: a circle, stored as a 128-segment ring. Its area is that of the true circle,
  so area measurements (a microscope field of view, for example) come out exact.
- `shape: "ellipse"`: an ellipse, stored the same way.
- `shape: "square"`: a square, stored as a 4-corner ring.
- `shape: "spline"`: a smooth closed curve through the ring's positions, which are stored
  as they are (no points added). The polygon through them is the shape for every
  measurement and operation; the curve is for drawing only. It's the closed centripetal
  Catmull-Rom curve (alpha 0.5) through the positions in order, wrapping at the ends. ASAP
  draws its splines this way (with a small kink where the ring closes, which the hint
  doesn't keep), and fills the polygon, not the curve, in its masks.

One more hint is about drawing, not shape:

- `unclosed`: rings drawn **open**, without the side from the last position back to the
  first, as a list of ring numbers. Rings are numbered in order across the polygon's
  parts, each part's outer ring and then its holes, from 0: `[0]` is the outer ring of a
  single polygon, `[1]` its first hole. ImageScope and HALO store an area as a list of
  vertices and draw it as listed, so one whose last vertex isn't its first appears open,
  though both still measure and analyze it as the closed area (formats.md). The polygon
  is an area either way: the ring is stored closed, as every ring is, and measurements and
  operations ignore the hint. Its readers set it, so a file written back looks as it was
  drawn; formats with no such distinction draw the ring closed and report the hint as
  dropped. Absent means every ring is drawn closed.

Hints let editors keep a circle a circle while resizing, and let writers use a format's
native ellipse, circle or spline where it has one (Aperio, NDPA, ASAP). An app that edits the geometry
into something else drops the hint.

Readers check a hint against the geometry and ignore one that doesn't fit. The shape
needs a single polygon with one closed ring of n positions, the last repeating the first.
Tolerances are relative to the bounding box's larger side.

| Hint | Holds when |
|------|------------|
| `shape: "ellipse"` | n = 129, and positions 0 and 32 are the east and south points of the bounding box (still axis-aligned), within 1e-6. |
| `radius` | n = 129 (or 33, from before circles had 128 segments), and every position is the same distance from the bounding box's center, within 1e-6: the ring is still round. |
| `shape: "square"` | n = 5, every edge is horizontal or vertical, the shape isn't degenerate, and width equals height within 1e-6. |
| `shape: "spline"` | Always, given the single ring (n ≥ 4). |
| `unclosed` | Every number is one of the polygon's rings (a `Polygon` or `MultiPolygon`). Readers repair the list itself (removing what isn't a non-negative integer, repeats, and sorting; dropping it if nothing's left) and, like other hints, keep but ignore a number with no ring. |

A 5-position axis-aligned ring without the hint is a rectangle.

Rotated rectangles and ellipses (an earlier attempt had them, see
[prior-art](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/README.md)) aren't in 1.0: they're stored as plain polygons with no
hint. An `angle` hint may come in a later minor version.

## Other inputs

Readers also accept these, and put them in a single layer named after the file (or, for
features with a `layer` property, in layers of those names: formats.md, "Plain GeoJSON"):

- A GeoJSON `FeatureCollection` (plain or QuPath).
- A single GeoJSON `Feature`.
- A bare JSON array of features (QuPath's "export as array").

## Slide geometry

Some formats need the slide's dimensions to convert coordinates: NDPA stores nm from the
slide center, and Aperio stores microns in its measurements. Their readers and writers
take the slide's geometry, which opentile-go can fill in without the library depending on
it, and a document can carry it in an optional `slide` block:

| Key | Type | Meaning |
|-----|------|---------|
| `width`, `height` | number | Level-0 size in px. |
| `mppX`, `mppY` | number | µm per level-0 px. |
| `offsetXnm`, `offsetYnm` | number | Hamamatsu only: the image center's offset from the slide center, in nm (NDPI tags 65422 and 65423). |

- Writers fill in what they know, and leave out what they don't.
- When a converter has both the slide and the block, **the slide wins**, and a mismatch is
  reported (the annotations may belong to another scan).
- A conversion that needs a value that's in neither fails and says which value is
  missing, rather than guessing.

## Versioning

- `wsiAnnotations.version` is `"major.minor"`. A minor version only adds optional keys or
  values.
- A reader handles every minor version of its major version. It keeps keys it doesn't
  know (properties, and document and layer keys), so a newer minor version survives a
  round trip through an older reader.
- A reader given a newer major version reports it and either stops or reads best effort
  (the app chooses). It never writes that version back.
- A file without `wsiAnnotations` is read as 1.0. That covers today's wsi-viewer and
  openscope-qt files, and plain GeoJSON.

## Gaps in today's apps

**openscope-qt:**

- It keeps unknown feature properties, but not unknown document or layer keys.
- It writes no `wsiAnnotations` block and no `slide` block.
- Its `radius` check doesn't test roundness yet.
- It doesn't re-id duplicate feature ids on read.
- It writes QuPath's color forms in features (`[r, g, b]`, and a class color on each
  feature's `classification`); 1.0 writes `"#rrggbb"`, and a class's color only in the
  class list. Readers accept both.
- It has no provenance or codes yet.

## Decisions

The questions left open in draft 0, settled on 2026-11-29:

| Question | Decision |
|----------|----------|
| Version key | A namespaced `wsiAnnotations: { version }` object, which can't collide with another app's top-level `version` and has room for the writer's name. |
| Feature ids | Unique within the document. Readers generate missing ones, and keep the first of duplicates, re-id the rest and report it. |
| Ring closure | Writers close rings; readers accept open ones and close them. |
| Winding order | Readers don't depend on it; writers don't promise one. |
| `radius` check | Also tests that the ring is round. |
| Slide geometry | An optional `slide` block. The slide itself wins when both are present. |
| z and focal plane | Not in 1.0; kept as format-named properties. |
| Feature `color` | `"#rrggbb"`, like every other color (2026-12-04; was `[r, g, b]`, QuPath's form, which only the QuPath writer writes now). |
| Size units | Screen px in 1.0; a level-0 option may come later. |
| Rotated shapes | Not in 1.0; plain polygons. An `angle` hint may come later. |

Settled on 2026-12-04, before tagging 1.0:

| Question | Decision |
|----------|----------|
| Class or layer | A class is what a feature is; a layer is how features are organized (provenance, visibility, lock). |
| Display color | The class's is the usual one; the layer's a fallback; a feature's own an exception. The class list holds the only class color. |
| Provenance | An optional, open `provenance` object on the layer: creator, method, algorithm. |
| Codes | Optional `category`, `code` and `modifiers` on a class, DICOM's three; each code with optional `schemeVersion` and one level of `equivalents`. No category is required; DICOM's writer fills one in. |
| Later (1.1 or after) | A coded value on a feature, kit and sign-off status in provenance, case, part and block identifiers, images other than slides. |
