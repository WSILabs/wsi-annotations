# What each format can represent (draft)

For each format: what of the [canonical model](model.md) it can hold, and what a writer
has to drop or approximate. **Writers report what they dropped**, so nothing is lost
silently. Readers map everything a format has into the model, putting anything without a
canonical meaning in `properties`.

Status: the formats documented here (Aperio XML, NDPA) come from their specs. Plain
GeoJSON, QuPath and wsi-viewer come from what openscope-qt and wsi-viewer read and write.
The rest are still to research. Every row is to be confirmed against corpus files.

**Key:** ✓ native · ~ partial or approximated (see notes) · ✗ not representable ·
? not yet checked

## Summary

| | Plain GeoJSON | QuPath GeoJSON | wsi-viewer | Aperio XML | NDPA |
|--|:--:|:--:|:--:|:--:|:--:|
| Points | ✓ | ✓ | ✓ | ~ counter | ~ pin |
| Lines | ✓ | ✓ | ✓ | ✓ polyline | ✓ open freehand |
| Polygons | ✓ | ✓ | ✓ | ✓ | ✓ closed freehand |
| Holes | ✓ | ✓ | ✓ | ~ negative regions | ✗ |
| Multi-part | ✓ | ✓ | ✓ | ✗ one region per part | ✗ one annotation per part |
| Class list | ✗ | ✗ | ✗ (ours adds `classes`) | ✗ | ✗ |
| Feature class | ~ as a property | ✓ `classification` | ~ as a property | ~ layer name or attribute | ✗ |
| Feature color | ~ as a property | ✓ | ✓ | ✗ per layer only | ✓ |
| Layers | ✗ | ✗ | ✓ | ✓ | ✗ |
| Name / text | ~ as a property | ✓ `name` | ~ as a property | ✓ region `Text` | ✓ `title`, `details` |
| Arrows | ~ `type: arrow` | ~ property only | ✓ `type: arrow` | ~ 2 points only | ~ 2 points only |
| Measurements | ~ `type: measure` | ~ property only | ? | ~ ruler, 2 points | ~ ruler, 2 points |
| Circles | ~ polygon + hint | ~ polygon + hint | ~ polygon + hint | ~ as an ellipse | ✓ center + radius |
| Ellipses | ~ polygon + hint | ~ polygon + hint | ~ polygon + hint | ✓ box corners | ✗ polygon |
| Rectangles | ~ polygon | ~ polygon | ~ polygon | ~ polygon | ✓ `specialtype` |
| Lock | ~ as a property | ✓ `isLocked` | ✗ (ours adds `locked`) | ~ layer `ReadOnly` | ✗ |
| Other properties | ✓ | ? | ✓ | ~ string attributes | ✗ |
| Coordinates | level-0 px | level-0 px | level-0 px | level-0 px | nm from slide center |

## Plain GeoJSON

A `FeatureCollection` with the canonical features; the property bag goes through as-is.

- **Dropped on write:** layers and the class list. Features of every layer go out in
  layer order. **Open:** add an optional `layer` property (layer id or name) so a round
  trip can rebuild layers?
- **Added on write:** `objectType: "annotation"` when missing, and the layer's color as
  the feature's `color` when it has no class or color of its own (what openscope-qt does,
  so QuPath and others keep the look).
- **On read:** one layer named after the file.

## QuPath GeoJSON

The same file as plain GeoJSON, read with QuPath's property meanings.

- `classification {name, color}`, `name`, `color`, `isLocked`, `objectType`
  (`annotation`, `detection`, also `cell`, `tile`, `tma`?) have meanings in QuPath.
- **To check:** whether QuPath keeps other properties on import and re-export; how it
  handles `MultiPoint` (its points annotations) and `LineString`; its measurement block
  (`measurements`); older files' packed ARGB colors.

## wsi-viewer

The canonical document's layer list is wsi-viewer's format, so most of it maps directly.

- wsi-viewer reads per-feature `color` (a CSS string), `fillOpacity`, `strokeWidth` and
  `type: "arrow"`, and draws holes and every Multi type.
- `locked` on layers and the document's `classes` list are ours. wsi-viewer ignores them.
- **To check:** whether wsi-viewer keeps unknown layer and document keys when it saves.

## Aperio ImageScope XML

Spec: [aperio-annotation-format.md](aperio-annotation-format.md). Level-0 px, so no
conversion is needed.

- **Layers:** `<Annotation>` elements, each with its own `Name`, `LineColor` (a COLORREF)
  and `Visible`. Colors are per layer only, so features with their own color or class
  color need either a layer per color or the color dropped. **Open:** which one.
- **Classes:** no concept. **Open:** map a class to a layer (one layer per class, named
  after it), or to a region attribute?
- **Holes:** ImageScope's `NegativeROA="1"` regions are exclusion areas within their
  layer, not holes of one polygon. Writing a polygon with holes as an outer region plus
  negative regions keeps what's analyzed, but not which hole belongs to which polygon.
  Reading them back as holes requires matching each negative region to the region
  containing it.
- **Multi-part:** one region per part; the parts' connection is lost (**Open:** keep it
  with a region attribute?).
- **Points:** counter regions (Type 5). **To check:** whether a 1-vertex polyline is
  also used.
- **Arrows:** Type 3, exactly 2 points, **head at the first vertex** (ours is at the
  last, so writers reverse). Longer arrows are dropped to their last segment or written
  as polylines.
- **Measurements:** Type 4 ruler, exactly 2 points. Multi-segment measurements are written
  as polylines.
- **Ellipses:** Type 2 with the bounding box's two corners. Ellipse and circle hints map
  straight onto it, and readers make the 128-segment ring.
- **Rectangles:** Type 1 polygon with 4 corners (rectangle and square map onto it).
- **Text:** region `Text`; layer `Name` and attributes. Region `<Attributes>` are
  name/value strings: canonical properties that are strings can go there.
- **Kept only as properties:** `Zoom`, `ImageFocus` (z), stored `Length`/`Area`
  (recomputed on write), analysis provenance (`InputAnnotationId`, `MacroName`, …).

## Hamamatsu NDPA

Spec: [ndpa-annotation-format.md](ndpa-annotation-format.md). Coordinates in nm from the
slide center: reading and writing need the [slide geometry](model.md#slide-geometry).

- **No layers, classes, holes or multi-part geometry.** A polygon with holes is written
  as its outer ring (the holes dropped and reported); multi-part features become one
  annotation per part.
- **Points:** pins, which carry an icon (`pin`, `flag`, `place` in a color) rather than a
  marker shape. **Open:** map our marker shapes to icons and back.
- **Arrows:** `pointer`, 2 points (tail to head). **Measurements:** `linearmeasure`, 2
  points. Longer ones are written as open freehand lines.
- **Circles:** native `circle` (center and radius). Ellipses are written as freehand
  polygons.
- **Rectangles:** freehand with `specialtype=rectangle`; read with the rectangle's shape
  (and the square hint when it's square).
- **Text:** `title` (our `name`) and `details`.
- **Kept only as properties:** the view state (`lens`, `x`, `y`, `z`), `showtitle`,
  `showhistogram`, `showlineprofile`, `measuretype`.
- Coordinates may fall outside the image (annotations made on the macro view). That's
  valid: readers keep them.

## Not yet researched

In rough priority order:

1. **ASAP XML**: CAMELYON16/17 and many datasets that followed. Free viewer, so we can
   make our own samples.
2. **HALO XML** (`.annotations`): common in pharma and core facilities. Samples have to
   be made on a HALO license.
3. **HistomicsTK / Digital Slide Archive JSON**: Kitware's annotation schema, used by
   DSA deployments and datasets such as NuCLS.
4. **DICOM Microscopy Bulk Simple Annotations**: the standard; highdicom reads and
   writes it.
5. **BioImagene / VENTANA Image Viewer 3.x XML**: the BioImagene viewer and, very likely,
   the VENTANA Image Viewer 3.x built from it, which saves and exports annotations and
   counters as XML (its 2012 reference guide). Derived from Aperio's XML (region types as
   enum names, COLORREF colors, plus voice notes, a grid map and counters); one sample in
   the corpus.
6. **Roche current software (uPath, navify)**: unknown whether it can export annotations
   to a portable file at all.
7. **COCO and masks**: export for ML.
8. Maybe later: Sedeen session XML, OME-XML ROIs (OMERO, Bio-Formats), ImageJ ROI sets,
   SlideRunner SQLite (MIDOG), TIAToolbox's annotation store.
