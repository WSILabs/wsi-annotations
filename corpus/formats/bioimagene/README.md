# BioImagene XML (old)

The annotation XML of BioImagene's viewer, from before Roche/Ventana took BioImagene
over. Its structure is derived from Aperio ImageScope's
([aperio-annotation-format.md](../../../aperio-annotation-format.md)):

- `<Annotations file="…">`, then `<Annotation LineColor>` layers holding `<Regions>`
  of `<Region>`s with `<Vertices>` of `<Vertex X Y>`, as in Aperio.
- `LineColor` is a Win32 COLORREF, as in Aperio.
- Region `Type` is Aperio's enum **name** rather than its number (`rtPolyline`, not `0`).
  Types seen so far: `rtPolyline`, `rtNegativePen` (a negative region, where Aperio uses
  `NegativeROA`) and `rtRuler` (two vertices).
- Each region has `<Text Value>` and `<Area Value>` / `<Area Microns>` (px² and µm²)
  as child elements, where Aperio uses attributes.
- BioImagene's own additions: `<Voice Path>` (voice notes, on the slide and on each
  region), `regSelected`, `<SlideAnnotation Text Voice>`, `<GridMap>` of
  `<Mag Factor>`, and `<Counters>`.
- `file` names the image the annotations belong to. In our sample it's a `.jp2`.
- **To check:** whether vertices are level-0 pixels of that image (likely, given
  Aperio's model and the stored px² areas).

**Slide:** `Ventana-1.bif`, linked into this folder by `python tools/fetch_slides.py`
(never committed), for new samples if the old viewer turns up and opens it. The
existing sample's own slide isn't available.

Has:
- `jp2-slide.freehand-40.xml`: 40 freehand regions (`rtPolyline`), with empty text, from
  a 2011 file. See [../../SOURCES.md](../../SOURCES.md).

Name new files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give
each shape a name or text that says what it is, nothing that identifies a person or a
case. See [../../README.md](../../README.md).
