# BioImagene / VENTANA Image Viewer 3.x XML

The annotation XML of BioImagene's viewer and, very likely, of the VENTANA Image Viewer
3.x that Roche/Ventana built from it after taking BioImagene over (see
[../ventana/](../ventana/README.md)). Its structure is derived from Aperio ImageScope's
([aperio-annotation-format.md](../../../aperio-annotation-format.md)):

- `<Annotations file="…">`, then `<Annotation LineColor>` layers holding `<Regions>`
  of `<Region>`s with `<Vertices>` of `<Vertex X Y>`, as in Aperio.
- `LineColor` is a Win32 COLORREF, as in Aperio.
- Region `Type` is Aperio's enum **name** rather than its number (`rtPolyline`, not `0`).
  Types seen so far: `rtPolyline`, `rtNegativePen` (a negative region, where Aperio uses
  `NegativeROA`) and `rtRuler` (two vertices). VENTANA Image Viewer 3.1.4 also has
  rectangle, ellipse and arrow tools, so expect types for those too.
- Each region has `<Text Value>` and `<Area Value>` / `<Area Microns>` (px² and µm²)
  as child elements, where Aperio uses attributes.
- BioImagene's own additions: `<Voice Path>` (voice notes, on the slide and on each
  region), `regSelected`, `<SlideAnnotation Text Voice>`, `<GridMap>` of
  `<Mag Factor>`, and `<Counters>` (VENTANA Image Viewer's counters: a name, a color and
  a circle diameter, with marks that can be exported, imported and merged as XML).
- `file` names the image the annotations belong to. In our sample it's a `.jp2`.
- Vertices are level-0 pixels of that image: each region's stored `<Area Value>` (px²)
  matches the area of its vertices within 3%, and `<Area Microns>` / `<Area Value>` is
  the same for every region (0.2162 µm²/px², so 0.465 µm/px).
- **To check:** with a file saved from VENTANA Image Viewer 3.x, that it really is this
  format, and the names of its rectangle, ellipse and arrow types.

**Slide:** `Ventana-1.bif`, linked into this folder by `python tools/fetch_slides.py`
(never committed), for new samples if a 3.x viewer turns up and opens it. The existing
sample's own slide isn't available.

Has:
- `jp2-slide.freehand-40.xml`: 40 freehand regions (`rtPolyline`), with empty text, from
  a 2011 file. See [../../SOURCES.md](../../SOURCES.md). Its slide isn't public, so its
  `expected.json` has no slide block (the runners read such samples without one).

Name new files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give
each shape a name or text that says what it is, nothing that identifies a person or a
case. See [../../README.md](../../README.md).
