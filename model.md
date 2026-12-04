# Canonical annotation model (draft)

**Status:** draft 1, 2026-11-29. The questions left open in draft 0 are settled; see
[Decisions](#decisions). It's written from what openscope-qt reads and writes today:
QuPath's GeoJSON conventions plus wsi-viewer's layer documents. Every app should be able
to read and write it without loss. It becomes spec 1.0 once the corpus has expected JSON
for it ([plan.md](plan.md), step 1). The written form is also a JSON Schema,
[schema/](schema/README.md).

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
    { "name": "Tumor", "color": "#c83232" },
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

### Classes

| Key | Type | Meaning |
|-----|------|---------|
| `name` | string | Unique within the document. Features refer to classes by name. |
| `color` | string | `#rrggbb`. |
| `visible` | bool | Default `true`. Written only when `false`. |

A class can be listed without any feature using it (a slide's working class list). A
feature can also name a class that isn't listed. Readers add it to the end of the list,
taking the color from the feature's `classification.color`.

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
| `features` | FeatureCollection, or a bare array of features | | The features, in drawing order. Writers write a FeatureCollection. |
| anything else | any | | Kept as-is. |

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
    "classification": { "name": "Tumor", "color": [200, 50, 50] },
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
| `classification` | `{name, color}` | QuPath | The feature's class. `color` is `[r, g, b]`. |
| `color` | `[r, g, b]` | QuPath | The feature's own color, above its class's and its layer's. |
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

Display color is resolved in this order: the feature's `color`, then its
`classification.color`, then its layer's `color`.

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

**Colors.** Readers accept `[r, g, b]` (extra values ignored), `"#rrggbb"`, and QuPath's
older packed ARGB integer, wherever a color appears.

**QuPath 0.3's spellings.** QuPath 0.3 wrote `object_type` and a classification's
`colorRGB` (a packed ARGB integer); 0.4 renamed them `objectType` and `color`, and still
reads the old ones. Readers do too: `object_type` becomes `objectType` (when its value is
one `objectType` takes), `colorRGB` becomes the classification's `color` (when it has none).
HALO's GeoJSON export writes these. Writers write `[r, g, b]` in feature
properties (QuPath's form, the most common in files) and `"#rrggbb"` for layers and
classes (wsi-viewer's form). wsi-viewer reads a feature's `color` only as a CSS string
today, so it has to learn to read arrays (see [Gaps](#gaps-in-todays-apps)).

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

**wsi-viewer:**

- It reads a feature's `color` only as a CSS string; it has to accept `[r, g, b]` too.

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
| Feature `color` | Written as `[r, g, b]` (QuPath's form). wsi-viewer learns to read arrays. |
| Size units | Screen px in 1.0; a level-0 option may come later. |
| Rotated shapes | Not in 1.0; plain polygons. An `angle` hint may come later. |
