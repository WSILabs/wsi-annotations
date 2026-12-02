# Plain GeoJSON

GeoJSON `FeatureCollection`s with no particular app's conventions: hand-written cases and files from tools that write generic GeoJSON. Coordinates are level-0 pixels, so no slide is needed.

**Slide:** none needed.

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

Has:

| File | From | Covers |
|------|------|--------|
| `CMU-1-Small-Region.halo-one-of-each.geojson` | HALO 4.2.6399.90's GeoJSON export of `../halo/CMU-1-Small-Region.one-of-each.annotations` | 52 features, no ids: freehand regions as `LineString`s (closed or not), rectangles and 101-position ellipses as `Polygon`s, pins as `Point`s; QuPath 0.3's `object_type` and `classification.colorRGB`; HALO's layers as class names. |

`CMU-1-Small-Region.halo-one-of-each.halo-warning.png` is the warning HALO shows on that
export: its exclusion regions become ordinary ones. formats.md, "HALO's GeoJSON export",
says what else it loses.

Each sample has `<…>.expected.json` (`python tools/reference_reader.py`); ids the reader
generates are counted from 0 there (the reproducible-ids read option).
