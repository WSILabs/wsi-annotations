# Canonical annotation model (draft)

**Status:** draft 0, 2026-11-29. Not versioned yet. It's written from what openscope-qt
reads and writes today: QuPath's GeoJSON conventions plus wsi-viewer's layer documents.
Every app should be able to read and write it without loss. Points still to settle are
marked **Open** and collected at the end.

Plan and context: [plan.md](plan.md).

## Coordinates

- **Level-0 pixels** of the slide, origin at the top-left of the full-resolution image,
  x to the right, **y down**. Values are doubles, and fractional pixels are allowed.
- No physical units in the model. Formats that store microns or nanometers (Aperio
  measurements, NDPA's nm from the slide center) are converted by their reader and writer
  using the slide's geometry (see [Slide geometry](#slide-geometry)).
- Only 2D. Readers ignore a third coordinate. **Open:** keep z and focal plane as a property?

## Document

A canonical document is a JSON object. Its layer list is wsi-viewer's:

```json
{
  "version": "1.0",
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
| `version` | string | Spec version, `"major.minor"`. **Open:** the key's name and form (openscope-qt doesn't write one yet). See [Versioning](#versioning). |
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

- A string. Readers turn numeric ids into strings (`'g'`, 17 digits).
- openscope-qt generates `<tool>_<epoch ms>` (wsi-viewer style), for example
  `polygon_1764400000123`.
- **Open:** must ids be unique within a document? What do readers do with duplicates or
  missing ids (generate one, or keep it missing)?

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
- **Open:** ring closure. GeoJSON requires the last position to repeat the first. Draft
  rule: readers accept closed or open rings; writers write closed rings. openscope-qt's
  rectangles, squares, circles and ellipses are closed; check its other tools and its
  operation results.
- **Open:** winding order. RFC 7946's counterclockwise rule assumes y up. Draft rule:
  readers must not depend on winding; writers don't promise one.
- Self-intersecting polygons are allowed in the file. Operations may repair them, but I/O
  never changes geometry.

### Properties

`properties` is an open bag: **readers keep every property they don't understand, and
writers write it back.** These are the ones with a defined meaning:

| Property | Type | From | Meaning |
|----------|------|------|---------|
| `name` | string | QuPath | Display name. |
| `classification` | `{name, color}` | QuPath | The feature's class. `color` is `[r, g, b]`. |
| `color` | `[r, g, b]` | QuPath | The feature's own color, above its class's and its layer's. wsi-viewer reads the same key as a CSS color string. **Open:** which form to write. |
| `fillOpacity`, `strokeWidth` | number | wsi-viewer | Per-feature overrides of the layer's values. openscope-qt keeps them but doesn't use them yet. |
| `isLocked` | bool | QuPath | The feature can't be edited or deleted. |
| `objectType` | string | QuPath | `"annotation"` or `"detection"`. Plain GeoJSON writers add `"annotation"` when it's missing, so QuPath imports the file. |
| `created` | string | openscope-qt | When it was made: ISO 8601, UTC, milliseconds. |
| `type` | string | openscope-qt | What a line is: `"arrow"` (head at the last position) or `"measure"` (drawn with end ticks and its length). Absent for plain features. |
| `arrowSize` | number | openscope-qt | Arrowhead size in screen px, 4–30, default 15. |
| `markerShape` | string | openscope-qt | Point marker: `"circle"` (default), `"square"`, `"diamond"`, `"cross"`. |
| `markerSize` | number | openscope-qt | Point marker size in screen px, 4–24, default 10. |
| `radius` | number | openscope-qt | Shape hint: the polygon is a circle of this radius (level-0 px). |
| `shape` | string | openscope-qt | Shape hint: `"square"` or `"ellipse"`. |

Display color is resolved in this order: the feature's `color`, then its
`classification.color`, then its layer's `color`.

**Colors on input.** Readers accept `[r, g, b]` (extra values ignored), `"#rrggbb"`, and
QuPath's older packed ARGB integer, wherever a color appears. Writers write `[r, g, b]` in
feature properties (QuPath's form) and `"#rrggbb"` for layers and classes (wsi-viewer's
form).

### Shape hints

Circles, ellipses and squares are stored as plain polygons, so every reader can draw
them. A hint says what the polygon was drawn as:

- `radius`: a circle, stored as a 128-segment ring. Its area is that of the true circle,
  so area measurements (a microscope field of view, for example) come out exact.
- `shape: "ellipse"`: an ellipse, stored the same way.
- `shape: "square"`: a square, stored as a 4-corner ring.

Hints let editors keep a circle a circle while resizing, and let writers use a format's
native ellipse or circle where it has one (Aperio, NDPA). An app that edits the geometry
into something else drops the hint.

Readers check a hint against the geometry and ignore one that doesn't fit. These are
openscope-qt's checks (`SelectEditor::shapeOf`); the shape needs a single polygon with one
closed ring of n positions, the last repeating the first:

| Hint | Holds when |
|------|------------|
| `shape: "ellipse"` | n = 129, and positions 0 and 32 are the east and south points of the bounding box (still axis-aligned), within 1e-6 of the box size. |
| `radius` | n = 129 (or 33, from before circles had 128 segments). |
| `shape: "square"` | n = 5, every edge is horizontal or vertical, the shape isn't degenerate, and width equals height within 1e-6 of the box size. |

A 5-position axis-aligned ring without the hint is a rectangle. **Open:** whether the
`radius` check should also test that the ring is round.

## Other inputs

Readers also accept these, and put them in a single layer named after the file:

- A GeoJSON `FeatureCollection` (plain or QuPath).
- A single GeoJSON `Feature`.
- A bare JSON array of features (QuPath's "export as array").

## Slide geometry

Some formats need the slide's dimensions to convert coordinates: NDPA stores nm from the
slide center, and Aperio stores microns in its measurements. Their readers and writers
take a small struct, which opentile-go can fill in without the library depending on it:

- level-0 width and height in px;
- µm per px in x and y;
- for Hamamatsu, the X/Y offset of the image center from the slide center, in nm.

**Open:** should a document be able to carry this (an optional `slide` block), so a file
converts without the slide at hand?

## Versioning

Draft rules:

- `version` is `"major.minor"`. A minor version only adds optional keys or values.
- A reader handles every minor version of its major version. It keeps keys it doesn't know
  (properties, and document and layer keys), so a newer minor version survives a round
  trip through an older reader.
- A reader given a newer major version reports it and either stops or reads best effort
  (the app chooses). It never writes that version back.
- A file without `version` is read as 1.0.

## Gaps in today's openscope-qt

Things the draft asks for that openscope-qt doesn't do yet:

- It keeps unknown feature properties, but not unknown document or layer keys.
- It writes no `version`.

## Open questions

Gathered from above:

1. The `version` key's name and form.
2. id uniqueness, and duplicates or missing ids on read.
3. Ring closure on write.
4. Winding order.
5. Whether the `radius` check should test roundness.
6. An optional `slide` block in the document.
7. z and focal plane.
8. The form of a feature's `color` on write: `[r, g, b]` for QuPath, or a string for
   wsi-viewer.
9. Whether stroke width and marker sizes should stay in screen px (as openscope-qt and
   wsi-viewer use them) or have a level-0 option for print and export.
