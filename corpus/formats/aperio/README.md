# Aperio ImageScope XML

Made in ImageScope: open the slide from this folder and annotate. ImageScope saves `CMU-1-Small-Region.xml` beside the slide. That working file is git-ignored so ImageScope can keep editing it; commit a copy named `CMU-1-Small-Region.<case>.xml`. Spec: [aperio-annotation-format.md](../../../aperio-annotation-format.md).

Has:

| File | Layers | Regions | Covers |
|------|-------:|--------:|--------|
| `CMU-1-Small-Region.one-of-each.xml` | 11 | 33 | A freehand region and a negative freehand region (layer 1); a ruler; three rectangles; an arrow; an ellipse partly off the scanned area; five empty layers; a "Report Image" layer (`Type="8"`) with its rectangle; a counter layer (`Type="9"`) with 24 counter points (region `Type="5"`). Five layer colors; text on every drawn region. |

Not covered yet: named layers, layer attributes with values.

Each sample has:
- `<…>.expected.json`: the canonical document it reads as (`python tools/reference_reader.py`;
  rules in [formats.md](../../../formats.md#reading)).
- `<…>.imagescope.png`: ImageScope's own rendering, for checking placement.

The expected JSON was checked against ImageScope's stored measurements: every `Area`
matches, and every `Length` once freehand regions are measured as open paths, as
ImageScope does.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

More real-world ImageScope files (from earlier work, slides not public) are in
[wsi-knowledge prior-art samples](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/samples/README.md).
