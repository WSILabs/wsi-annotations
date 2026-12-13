# slides

The slides the corpus's annotations are made on. They aren't committed: run
`python tools/fetch_slides.py` to download them here (the list and checksums are in
[../slides.json](../slides.json)). The script also hard-links each slide into every
`formats/<format>/` folder that uses it.

## Making annotation files

Vendor viewers write their sidecar next to the slide, so open the slide from its
format's folder (each folder's README says how), annotate, then rename the sidecar to
`<slide>.<case>.<ext>` with the slide's name minus its extension, for example
`CMU-1-Small-Region.one-of-each.xml`. Sidecars left
here aren't committed.

| Format | Viewer | Slide | Sidecar it writes |
|--------|--------|-------|-------------------|
| `aperio` | ImageScope | CMU-1-Small-Region.svs | `CMU-1-Small-Region.xml` |
| `ndpa` | NDP.view 2 | CMU-1.ndpi | `CMU-1.ndpi.ndpa` |
| `ventana` | VENTANA Image Viewer | Ventana-1.bif | to find out (in the BIF or beside it) |
| `asap` | ASAP | CMU-1-Small-Region.svs | `CMU-1-Small-Region.xml` (chosen on save) |
| `qupath` | QuPath | CMU-1-Small-Region.svs | exported GeoJSON |
| `halo` | HALO | CMU-1-Small-Region.svs | exported `.annotations` |
| `3dhistech` | SlideViewer | CMU-3.mrxs (unzip `CMU-3.zip` into the folder) | none: it writes into the slide's own files |

Use the same slide across formats where the viewer can open it, so the same shapes can
be compared between formats.

Give every annotation a name or text that says what it is ("red rectangle",
"polygon with 2 holes"), and nothing that identifies a person or a case.
