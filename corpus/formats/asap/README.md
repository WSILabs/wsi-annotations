# ASAP XML

Made in ASAP (2.x): open the slide, annotate, then save the annotations as XML, named `CMU-1-Small-Region.<case>.xml`. Also the format of CAMELYON16/17 and later datasets.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

Has (made in ASAP 2.2):

| File | Groups | Annotations | Covers |
|------|-------:|------------:|--------|
| `CMU-1-Small-Region.one-of-each.xml` | 3 | 20 | Every type ASAP draws: 10 dots, 3 rectangles, a polygon, a spline, 3 measurements, 2 point sets. Annotations in groups (drawn in the group's color) and not (drawn in their own); one dot recolored. |
| `CMU-1-Small-Region.regrouped.xml` | 5 | 20 | The same, saved again after moving the rectangle, polygon and spline into groups: ASAP rewrote the measurements' colors as `#000000`. |

Each sample has:
- `<…>.expected.json`: the canonical document it reads as (`python tools/reference_reader.py`;
  rules in [formats.md](../../../formats.md#asap-xml)).
- `one-of-each.asap.png`: ASAP's rendering, for checking placement and colors. The
  measurements' labels (56.4, 57.59 and 63.04 µm) are their lengths at 0.499 µm/px; the
  cream point set was selected.
- `regrouped.mask.tif`: ASAP's own mask export of `regrouped.xml` (labels 1 to 5, one per
  group). It shows ASAP fills a spline's polygon, not the curve it draws.
