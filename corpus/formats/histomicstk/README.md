# HistomicsTK / Digital Slide Archive JSON

**Hand-written, not exported from DSA:** there's no DSA instance to make samples with yet.
`CMU-1-Small-Region.every-element.json` follows large_image's annotation schema and DSA's
download shape (a list of Girder records, each with an `annotation`), with every vector
element type on `CMU-1-Small-Region.svs`: closed polylines (one with a hole, one with its
closing point repeated), an open polyline, an axis-aligned square and a rotated rectangle,
an ellipse and a rotated one, a circle, a point, an arrow, a text, a rectangle grid, and,
in a second annotation, a heatmap (kept, not read) and a point with `user` data. Colors in
all six of large_image's forms.

Each sample has `<…>.expected.json`, the canonical document it reads as
(`python tools/reference_reader.py`; rules in
[formats.md](../../../formats.md#histomicstk--digital-slide-archive-json)).

A real export from DSA (`GET /annotation/item/{id}`, or HistomicsTK's
`dump_annotations_locally`) on a public slide would replace or join this one.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).
