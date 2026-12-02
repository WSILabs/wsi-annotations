# Plain GeoJSON

GeoJSON `FeatureCollection`s with no particular app's conventions: hand-written cases and files from tools that write generic GeoJSON. Coordinates are level-0 pixels, so no slide is needed. GeoJSON whose features carry QuPath's `objectType` (or 0.3's `object_type`) is QuPath's, and goes in `../qupath/`, whatever made it (HALO's export does).

**Slide:** none needed.

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

No files yet: the library's own plain GeoJSON writer is tested in `tests/test_json.cpp`.
