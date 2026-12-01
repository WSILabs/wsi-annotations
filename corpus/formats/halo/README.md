# HALO

Made in HALO: import the slide, annotate, then export the annotations (`.annotations` XML), named `CMU-1-Small-Region.<case>.annotations`. Note the HALO version.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

Has:

| File | Layers | Regions | Covers |
|------|-------:|--------:|--------|
| `CMU-1-Small-Region.one-of-each.annotations` | 8 | 39 | Closed freehand polygons, open freehand lines (one wandering line of 1,041 vertices), a rectangle, four ellipses (some off the scanned area), a ruler, 14 pins; negative regions: one inside a polygon (read as its hole), one around a polygon, and open negative lines, some alone in a layer. Five layer colors. |

Not covered yet: named layers, hidden layers, region text (if HALO exports any), HALO's
other tools.

Made in HALO, probably version 4.4 (to be confirmed).

Each sample has:
- `<…>.expected.json`: the canonical document it reads as (`python tools/reference_reader.py`;
  rules in [formats.md](../../../formats.md#halo-xml)).
- `<…>.halo.jpg`: HALO's own rendering, for checking placement. The open lines were checked
  against it: HALO draws no closing edge for a `Polygon` whose last vertex isn't its first.
  The ruler's label, 678.9 µm, is its length at the slide's 0.499 µm/px.
