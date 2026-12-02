# QuPath GeoJSON

Made in QuPath: open the slide, annotate, then **File > Export objects as GeoJSON** (try both "FeatureCollection" and the plain array, and "pretty JSON" on and off). Note the QuPath version in the case's file name or in `SOURCES.md`.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

Has:

| File | Covers |
|------|--------|
| `CMU-1-Small-Region.one-of-each.geojson` | QuPath 0.7.0's default export, a plain array of 27 features: a locked rectangle with a description, an ellipse, polygons (one with a feature color over its class's), two rings with holes, lines and a polyline, arrows with heads at the end (`>`), start (`<`) and both ends (`<>`), points and a 76-point points annotation, a brushed multipolygon (4 parts, one with 2 holes, clipped by QuPath at the slide's top edge); `metadata` written twice in each feature that has it. |
| `CMU-1-Small-Region.one-of-each-featurecollection.geojson` | The same as a `FeatureCollection`. |
| `CMU-1-Small-Region.one-of-each-pretty-no-measurements.geojson` | The same, pretty, excluding measurements: no `metadata` at all, so no descriptions or arrowheads. |
| `CMU-1-Small-Region.one-of-each.qupath.jpg` | QuPath's snapshot of them. |
| `CMU-1-Small-Region.one-of-each.qpdata` | QuPath's project data for the image, which made the exports (QuPath's own format; not read). |

Each sample has `<…>.expected.json` (`python tools/reference_reader.py`). formats.md, "QuPath GeoJSON", says what they showed.
