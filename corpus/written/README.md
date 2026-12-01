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
| `CMU-1-Small-Region.aperio-one-of-each-as-geojson.geojson` | QuPath | `formats/qupath/CMU-1-Small-Region.svs` |

Each should look like its source sample's screenshot (`formats/<source>/`), less what its
`.drops.json` lists. To open one, copy it beside the slide under the name the viewer looks
for (ImageScope `CMU-1-Small-Region.xml`, NDP.view `CMU-1.ndpi.ndpa`; ASAP opens any file;
in QuPath, open the slide and drag the `.geojson` onto it, or File > Import objects from
file), then keep a screenshot here as `<file>.png`.

None checked yet.
