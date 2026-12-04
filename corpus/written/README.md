# Written by this library

Files our writers make from other corpus samples, for opening in the vendors' viewers:
passing a schema (`schema/*.xsd`) doesn't prove a viewer opens a file (plan.md, "Output
schemas"). Made by `python tools/write_samples.py`; the Python tests check they're current.

| File | Open in | With |
|------|---------|------|
| `CMU-1-Small-Region.halo-one-of-each-as-aperio.xml` | ImageScope | `formats/aperio/CMU-1-Small-Region.svs` |
| `CMU-1-Small-Region.asap-one-of-each-as-aperio.xml` | ImageScope | the same |
| `CMU-1-Small-Region.halo-one-of-each-as-asap.xml` | ASAP | `formats/asap/CMU-1-Small-Region.svs` |
| `CMU-1-Small-Region.aperio-one-of-each-as-asap.xml` | ASAP | the same |
| `CMU-1.ndpa-one-of-each-as-ndpa.ndpa` | NDP.view 2 | `formats/ndpa/CMU-1.ndpi` |
| `CMU-1-Small-Region.aperio-one-of-each-as-qupath.geojson` | QuPath | `formats/qupath/CMU-1-Small-Region.svs` |

Each should look like its source sample's screenshot (`formats/<source>/`), less what its
`.drops.json` lists. Open the slide in the viewer and load the file from here (in QuPath,
drag the `.geojson` onto the slide, or File > Import objects from file), then keep a
screenshot here as `<file>.png`. NDP.view 2 is the exception: it reads annotations only
from `CMU-1.ndpi.ndpa` beside the slide, with no way to open another file, so copy the
`.ndpa` there (`formats/ndpa/`; the sample it replaces is kept as `CMU-1.one-of-each.ndpa`).

Checked:

- `CMU-1-Small-Region.halo-one-of-each-as-aperio.xml` in ImageScope (2026-12-03): every
  shape from HALO's screenshot is there, holes drawn as ImageScope's dashed negative regions,
  the 14 pins as numbered points, and the ruler at 678.9 µm. Only HALO's own attributes
  were dropped, as its `.drops.json` says. **But** freehand rings drawn closed in HALO
  were open in ImageScope (the yellow concentric outlines, the inner squares): ImageScope
  doesn't join a freehand region's last vertex to its first, and the writer left the
  closing vertex off every ring. Readers now keep which rings were drawn open (the
  `unclosed` hint, model.md "Shape hints"), and the writer closes the rest (formats.md,
  Aperio, "Open and closed freehand rings"). Opened again after the fix (the screenshot
  here): the concentric outlines, their holes and the inner squares close, and what HALO
  drew open (the big outline around the tissue, the small loops, the green shapes at the
  bottom) stays open. Matches HALO.
- `CMU-1-Small-Region.asap-one-of-each-as-aperio.xml` in ImageScope (2026-12-03): every
  shape from ASAP's screenshot is there: the two magenta rectangles, the yellow rectangle,
  both yellow polygons closed, the three rulers (56.40 and 63.04 µm readable; 57.59 under
  the labels), and the dots as counter marks. As expected from formats.md and the
  `.drops.json`: the spline is the polygon through its points; the two point sets are
  separate marks; features drawn in their own colors in ASAP (the ungrouped blue, navy and
  cream points) are in their layer's yellow, since ImageScope draws only layer colors (the
  colors are in each region's `Color` column); and ASAP's names ("Annotation 0", …) show
  as ImageScope's region labels. ASAP names every annotation itself and doesn't draw the
  names; ImageScope draws a region's `Text` beside it. Left as is (2026-12-03): `Text` is
  ImageScope's name, and names from other formats are meant to be seen.
- `CMU-1.ndpa-one-of-each-as-ndpa.ndpa` in NDP.view 2 (2026-12-03): the same as NDP.view's
  own screenshot of the sample. Every shape is in place in its color, with its title, the
  three markers (pin, flag, marker), and NDP.view's own measurements unchanged (8.39 mm²
  and 1.63 mm, 19.7 mm² and 18 mm, 16.5 mm, 2.58 mm² and 6.55 mm, 23.7 mm² and 19.7 mm).
- `CMU-1-Small-Region.halo-one-of-each-as-asap.xml` in ASAP (2026-12-03): every outline
  from HALO's screenshot, in its color: the pins as dots, the ruler (678.9 µm), the
  ellipses as polygons. The first look found the holes missing (the writer kept outer
  rings only); holes are now polygons of their own (formats.md, ASAP "Negative polygons"),
  and the inner squares, the concentric green rings and the yellow outline's hole are
  there. Expected, as the `.drops.json` says: what HALO drew open is closed, since ASAP
  has no open shapes, and holes and exclusions are ordinary polygons.
- `CMU-1-Small-Region.aperio-one-of-each-as-asap.xml` in ASAP (2026-12-03): every shape
  from ImageScope's screenshot, in its layer's color: the report rectangle, the three red
  rectangles, the 24 counter marks as dots, the ruler (966.2 µm), the ellipse as a
  polygon. Expected, as the `.drops.json` says: the two pen regions ImageScope draws open
  are closed; the arrow is a measurement (ASAP's only line: drawn as a ruler, 386.6 µm, no
  head); the negative pen is an ordinary polygon; descriptions and names aren't shown.
- `CMU-1-Small-Region.aperio-one-of-each-as-qupath.geojson` in QuPath (2026-12-03): every
  shape from ImageScope's screenshot, in its color, with its name as QuPath's label: the
  report rectangle, the three red rectangles, the arrow (with its head), the ruler, the
  ellipse, the 24 counter marks, and each description in the annotation's description.
  The first try was refused ("Reduction failed, possible invalid input"): the pen region
  crosses itself, which QuPath won't import, so the QuPath writer now writes an invalid
  polygon as `make_valid` reads it (formats.md, QuPath GeoJSON). Expected, as the
  `.drops.json` says: the pen regions are closed and filled, the negative pen an ordinary
  area, the layers merged.
