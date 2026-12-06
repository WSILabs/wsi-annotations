# wsi-viewer layers

Layer documents written by wsi-viewer, or by openscope-qt (**Export > wsi-viewer layers**, and its autosave files). The canonical model is built on this format.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

| Case | What it is |
|------|------------|
| `one-of-each` | One shape from each of wsi-viewer's tools in one layer ("Shapes"): point, line, arrow, rectangle, circle, a closed freehand outline (a polygon), an open freehand stroke (a line), and a polygon. Drawn on the slide in wsi-viewer 0.2.0 and exported. |
| `qupath-import` | QuPath's [one-of-each](../qupath/CMU-1-Small-Region.one-of-each.geojson) export imported into wsi-viewer 0.2.0 (one layer named after the file, its six classes listed with their colors), with the Stroma class hidden, then exported: classes, a hidden class, holes, multi-part shapes and QuPath's properties, kept as wsi-viewer saves them. |

Each `<case>.json` is wsi-viewer's export, `<case>.expected.json` what a reader makes of it
(the same document, with the slide block added), and `<case>.wsi-viewer.png` wsi-viewer
showing it.
