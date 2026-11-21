# Aperio ImageScope annotation format

The XML annotation format written/read by Aperio **ImageScope** for SVS slides — the
Aperio counterpart to Hamamatsu NDPA (`ndpa-annotation-format.md`). Stored as a sidecar
`<slide>.xml` next to the `.svs` (e.g. `105359.xml` beside `105359.svs`).

**Host:** `ImageScope.exe` is a **.NET Framework 4.5** managed app (v12.4.6.5003, ported
from VB6). The annotation **object model and XML serializer are native, in
`viewport.ocx`** (COM library `VIEWPORTLib`), driven from managed code through
`Interop.VIEWPORTLib.dll`; every object (Annotations/Annotation/Regions/Region/
Attribute/AttributeHeader/AnnotationLink) exposes `XML` get/set properties — the
serializer is the COM object itself. **Documented from real samples** (`105359.xml` =
169 polygons; `svs_text.xml` = one of every shape type) **and, as of 2026-10-24, from
the complete COM type library** (Interop.VIEWPORTLib.dll metadata: interfaces
IAnnotations/IAnnotation/IRegions/IRegion/IAttributes/IAttribute/IAttributeHeaders/
IAttributeHeader/IAnnotationLinks/IAnnotationLink/IPlots/IPlot + enums, below).

---

## Structure

Hierarchical (vs NDPA's flat list):

```xml
<Annotations MicronsPerPixel="0.498400">
  <Annotation Id="1032" Type="4" LineColor="65280" Visible="1" …>      <!-- a layer -->
    <InputAnnotationId>0</InputAnnotationId>
    <Attributes><Attribute Name="Total Tissue" Value=""/></Attributes>
    <Regions>
      <RegionAttributeHeaders>…</RegionAttributeHeaders>               <!-- table columns -->
      <Region Id="1" Type="0" Length="40859.9" Area="61110669.6"
              LengthMicrons="20364.6" AreaMicrons="15180046.9" NegativeROA="0" …>
        <Attributes/>
        <Vertices>
          <Vertex X="9790.452620" Y="3645.385917"/>
          …
        </Vertices>
      </Region>
    </Regions>
  </Annotation>
</Annotations>
```

- **`<Annotations MicronsPerPixel>`** — root; MPP (µm/px) of the slide's level-0, used to
  convert pixel coordinates/measurements to microns.
- **`<Annotation>`** — an annotation **layer** (a named group with one colour/pen). Holds
  many regions.
- **`<Region>`** — one shape, with its geometry and **stored** measurements.
- **`<Vertex>`** — a point, in **level-0 image pixels**.

## `<Annotation>` (layer) attributes

| Attribute | Meaning |
|-----------|---------|
| `Id` | layer id |
| `Name` | layer name (blank by default) |
| `Type` | layer kind — **authoritative enum `VIEWPORTLib.enumAnnotationType`**: 1=`atAAFInput`, 2=`atAAFInAll`, 3=`atAAFResult` (Aperio Algorithm Framework input/input-on-all/result layers), **4=`atManual`** (normal user layer ✓ samples), 5=`atZStack`, 6=`atCWSRegion` (legacy CWS), 7=`atTrack`, **8=`atReport`** (✓ samples: "Report Image"), 9=`atCounter` (counting tool) |
| `LineColor` | pen colour as a **Win32 COLORREF** `0x00BBGGRR` (R is the low byte): `65280`=0x00FF00=green, `255`=red, `65535`=yellow |
| `Visible`, `Selected` | display state (0/1) |
| `ReadOnly`, `NameReadOnly`, `LineColorReadOnly` | edit locks |
| `Incremental` | incremental-drawing flag |
| `MarkupImagePath`, `MacroName` | analysis-markup overlay path / macro that produced it (blank for hand annotations) |
| child `<InputAnnotationId>` | source layer id for derived/analysis layers (0 = authored) |
| child `<Attributes>` | layer-level `<Attribute Name="" Value=""/>` key/value pairs |

## `<Regions>` wrapper

- **`<RegionAttributeHeaders>`** — defines the columns shown in ImageScope's region table:
  `<AttributeHeader Id Name ColumnWidth/>` for Region(9999) / Length(9997) / Area(9996) /
  Text(9998) / Description(1). Presentation metadata; not geometry.

## `<Region>` (shape) attributes

| Attribute | Meaning |
|-----------|---------|
| `Id` | region id (within the layer) |
| `Type` | **shape type** — see table below |
| `Zoom` | the viewer zoom at which the region was drawn |
| `Length`, `Area` | **stored** perimeter/length and area in **pixels** / px² |
| `LengthMicrons`, `AreaMicrons` | same in microns (= px × MPP, px² × MPP²; verified) |
| `NegativeROA` | `1` = a **negative** region (exclusion / hole in the region-of-analysis) |
| `Analyze` | include in analysis (0/1) |
| `Text` | per-region label/caption |
| `ImageFocus` | focal plane (z); `0` for 2D |
| `InputRegionId`, `DisplayId` | provenance / display ordering (present in newer files) |
| `ImageLocation` | associated image path (blank for main image) |
| child `<Attributes>` | per-region `<Attribute Name Value/>` (e.g. analysis results) |
| child `<Vertices>` | the geometry |

### Shape types (`Region Type`)

Authoritative enum **`VIEWPORTLib.enumRegionType`** (vendor names), with the observed
sample geometry alongside. Note two corrections vs the earlier sample-only reading:
the vendor calls Type 0 *Polyline* and Type 1 *Polygon* (the GUI rectangle tool emits
Type 1 with corner vertices), and Types 3/4 are *Arrow*/*Ruler* respectively (both are
2-endpoint lines in the XML; the earlier guess of 3=ruler was wrong).

| Type | Vendor name | Observed geometry | Closed / Area |
|-----:|-------------|-------------------|---------------|
| 0 | `rtPolyline` | freehand pen, N vertices | closed when drawn as loop; Area stored |
| 1 | `rtPolygon` | rectangle tool: corner vertices | closed, has Area |
| 2 | `rtEllipse` | **2** bounding-box corners (TL, BR) | closed, has Area |
| 3 | `rtArrow` | 2 endpoints (head at first vertex) | open, `Area=0` |
| 4 | `rtRuler` | 2 endpoints, Length = measurement | open, `Area=0` |
| 5 | `rtCounter` | counter mark (counting tool) | point-like |

## Coordinate system → microns / levels

Vertex `X`,`Y` are **level-0 image pixels** (float), origin **top-left**, Y-down — the
native SVS pixel grid. No slide-centre origin, no rotation (unlike NDPA). Conversions:

```
microns   = pixels × MicronsPerPixel
µm length = Length × MicronsPerPixel
µm² area  = Area  × MicronsPerPixel²     (verified: 61110669.6 px² × 0.4984² ≈ 15,180,046 µm²)
level-L px = level-0 px / 2^L            (SVS pyramid, downsample ~2 per level)
```

So reading/applying is direct (vertices are already image pixels); writing needs only the
pixel coordinates — ImageScope recomputes Length/Area on load, but writing correct values
keeps the region table accurate without a reopen.

## Complete COM object model (authoritative, from Interop.VIEWPORTLib)

Every XML attribute corresponds to a property on these COM interfaces (property name =
XML attribute name; confirmed against samples). Full inventories:

- **IAnnotations** (the collection / `<Annotations>`): Count/Item/AddNew/Add/Remove/
  ClearAnnotations, **LoadAnnotationsFile/SaveAnnotationsFile**, XML, SelectedAnnotation,
  Dirty, **AnnotationLinks**, RemoveRegionLinks, **MicronsPerPixel**,
  TransformPoint/UnTransformPoint, FireAnnotationsChanged, **DataServerVersion**,
  GetNextAnnotationLinkId, AddNewAnnotationWithType.
- **IAnnotation** (`<Annotation>`): Regions, Attributes, Select, LineColor, Type,
  ParentAnnotations, XML, Selected, AnnotationId, Visible, **MarkupImagePath**,
  NewLayer, ReadOnly, Dirty, **InputAnnotationId**, Text, Name, **Exported**,
  NameReadOnly, LineColorReadOnly, Incremental, **MacroName, MacroId**, Plots,
  DataServerVersion. (MacroName/MacroId/MarkupImagePath/InputAnnotationId are the
  analysis-workflow provenance fields; Plots attach algorithm result charts.)
- **IRegions** (`<Regions>`): Item/AddNew/Add/Remove/Count, SelectedRegion,
  **AttributeHeaders** (→ `<RegionAttributeHeaders>`), ParentAnnotation, XML, Dirty,
  AnnotationsObj, GetNextRegionId, **DefaultHeaders**.
- **IRegion** (`<Region>`): full vertex API in int and double precision —
  AddVertex/AddVertexDbl/AddHead-/AddTail-/InsertVertexDbl/RemoveVertex/ClearVertices,
  VertexX/Y[Dbl], **VertexZ[Dbl] and AddVertexXYZ… variants** (3D vertices),
  VertexXDblUntransformed/..., bounds Top/Left/Bottom/Right[Dbl] + **Front/Back[Dbl]**
  (z-extent) + CenterX/Y/ZDbl, Scale/Translate[XYZ]Dbl, ShiftRegion, HitTest[Dbl];
  properties Attributes, Type, ParentRegions, **Zoom**, VertexXML, XML, Selected,
  **ImageLocation**, **NegativeROA**, Dirty, RegionId, Text, **ImageFocus** (focal
  plane), Length, Area, **InputRegionId**, **Analyze**, Plots, **DisplayId**.
  → Regions are modelled in 3D: z-stack annotations (`atZStack` layers) carry Z per
  vertex; 2D files simply omit it.
- **IAttribute** (`<Attribute>`): ID, Value, ParentAttributes, XML, Dirty,
  NameReadOnly/ValueReadOnly, **DisplayColor**, **dbId** (eSlide DB id).
- **IAttributeHeader** (`<AttributeHeader>`): Name, ID, ParentAttributeHeaders,
  **ColumnWidth**, XML, Dirty.
- **IAnnotationLink** — cross-slide/region link model: ID, **TargetFilename**,
  XML, **LinkType**, Dirty, **SourceAnnotationId, SourceRegionId, TargetAnnotationId,
  TargetRegionId**, LinkId, LinkToId. (Serialized under the Annotations collection's
  AnnotationLinks; no XML sample on hand — element naming unverified.)

Managed-side wrappers in ImageScope.exe add eSlide transport (`GetAnnotationXML`/
`PutAnnotationXML`/`PutNavAnnotationXML`) and `BuildMakeAfiXML` (AFI authoring),
but the on-disk schema is entirely the viewport.ocx model above.

## Contrast with Hamamatsu NDPA

| | Aperio (ImageScope) | Hamamatsu (NDP.view) |
|--|---------------------|----------------------|
| File | `<slide>.xml` sidecar | `<slide>.ndpi.ndpa` sidecar |
| Structure | hierarchical: Annotations→Annotation(layer)→Regions→Region→Vertices | flat list of `<ndpviewstate>` |
| Coordinates | **level-0 pixels**, top-left origin | **nanometres from slide centre** |
| Unit metadata | `MicronsPerPixel` on root | `coordformat=nanometers`; convert via tags 65422/65423 + mpp |
| Shapes | one Region per shape, `Type` 0–4 | one `<annotation>`, `type`=freehand/circle/pointer/linearmeasure/pin |
| Measurements | **stored** (Length/Area, px + microns) | display-flag only (`measuretype`) |
| Colour | Win32 COLORREF int | `#RRGGBB` hex |
| Layers | explicit (`<Annotation>` groups) | none (per-annotation only) |
| Exclusions | `NegativeROA=1` | none |

---

Parsed 2026-10-23 from `105359.xml` and `svs_text.xml` (Aperio ImageScope annotation
sidecars on D:\Dropbox). ImageScope triage: managed .NET 4.5 (VB6-ported) over native
`TiffComp.ocx`/`viewport.ocx`; SVS pixel grid is the annotation coordinate space.
