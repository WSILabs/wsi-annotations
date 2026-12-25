# Plain GeoJSON

GeoJSON `FeatureCollection`s with no particular app's conventions: hand-written cases and files from tools that write generic GeoJSON. Coordinates are level-0 pixels, so no slide is needed. GeoJSON whose features carry QuPath's `objectType` (or 0.3's `object_type`) is QuPath's, and goes in `../qupath/`, whatever made it (HALO's export does).

**Slide:** none needed.

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

Has:

| File | Covers |
|------|--------|
| `CMU-1-Small-Region.one-of-each.geojson` | Hand-written, 9 features: every geometry type (a polygon with a hole, a point, a multipoint, a line, a multiline, a multipolygon, a polyline); `layer` properties making layers `Pins` and `Lines` in the order they first appear, with the features that have none, an empty one or a number staying in the file's layer (the last two keep the property); classes the features name, their colors given as `"#rrggbb"` and as `[r, g, b]` and once only; the model's `type`, `arrowhead`, `description` and `color`; a string id, a numeric one (read as `"7"`) and none; `metadata` with QuPath's keys but no `objectType`, kept as it is; unknown properties of every JSON type. |

Each sample has `<…>.expected.json` (`python tools/reference_reader.py`). The library's plain GeoJSON writer is tested in `tests/test_json.cpp`: GeoJSON has no layers, so writing a sample back can't give the same document (formats.md, "Plain GeoJSON").
