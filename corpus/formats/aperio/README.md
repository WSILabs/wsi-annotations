# Aperio ImageScope XML

Made in ImageScope: open the slide from this folder and annotate. ImageScope saves `CMU-1-Small-Region.xml` beside the slide. That working file is git-ignored so ImageScope can keep editing it; commit a copy named `CMU-1-Small-Region.<case>.xml`. Spec: [aperio-annotation-format.md](../../../aperio-annotation-format.md).

Has:

| File | Layers | Regions | Covers |
|------|-------:|--------:|--------|
| `CMU-1-Small-Region.one-of-each.xml` | 11 | 32 | A freehand region and a negative freehand region (layer 1); a ruler; three rectangles; an arrow; five empty layers; a "Report Image" layer (`Type="8"`) with its rectangle; a counter layer (`Type="9"`) with 24 counter points (region `Type="5"`). Five layer colors; text on every drawn region. |

Not covered yet: an ellipse (region `Type="2"`), named layers, layer attributes with values.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

More real-world ImageScope files (from earlier work, slides not public) are in
[../../../prior-art/samples/](../../../prior-art/samples/README.md).
