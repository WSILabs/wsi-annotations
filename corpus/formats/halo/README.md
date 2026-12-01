# HALO

Made in HALO: import the slide, annotate, then export the annotations (`.annotations` XML), named `CMU-1-Small-Region.<case>.annotations`. Note the HALO version.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

Has:

| File | Layers | Regions | Covers |
|------|-------:|--------:|--------|
| `CMU-1-Small-Region.one-of-each.annotations` | 10 | 52 | Freehand polygons, closed and left open (HALO measures an open one closed, so it reads as an area: one wandering shape of 1,041 vertices drawn as a line, three green shapes, and the small exclusion loops), a rectangle, four ellipses (some off the scanned area), a ruler, 14 pins; negative regions: one inside a polygon (read as its hole), one around a polygon, and others alone in a layer. Nested: "squares in squares in squares", six rectangles alternately positive and negative (three rectangles with holes, the inner ones islands in the outer ones' holes), and "green polys", concentric rings (two polygons with holes). Two named layers; five layer colors. |

Not covered yet: hidden layers, region text (if HALO exports any), HALO's other tools.

Made in HALO 4.2.6399.90 (HALO AI 4.2.6399).

Each sample has:
- `<…>.expected.json`: the canonical document it reads as (`python tools/reference_reader.py`;
  rules in [formats.md](../../../formats.md#halo-xml)).
- `<…>.halo.jpg`: HALO's own rendering, for checking placement. HALO draws no closing edge
  for a `Polygon` whose last vertex isn't its first, but its region table gives each the
  closed polygon's area (formats.md, "HALO XML").
  The ruler's label, 678.9 µm, is its length at the slide's 0.499 µm/px.
