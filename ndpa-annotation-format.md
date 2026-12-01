# NDPA annotation format

NDPA = **N**ano**z**oomer **D**igital **P**athology **A**nnotation — the XML sidecar
NDP.view reads/writes for slide annotations. One file per slide, named
`<slide>.ndpi.ndpa` in the same folder (e.g. `liver-case_9995_HE_a.ndpi.ndpa`).

NDP.view's DLL exposes it via exports `ndpvImageGetAnnotationXML`,
`ndpvImageAddAnnotationFromXML`, `ndpvImageGetAnnotationText`,
`ndpvImageDeleteAnnotation`, `ndpvImageGoToAnnotation`.

**Documented from** a reference file authored by NDP.view 2.10.0 containing one of each
geometry type (`liver-case_9995_HE_a.ndpi.ndpa`, 2026-10-22).

---

## Document structure

```xml
<?xml version="1.0" encoding="utf-8" standalone="yes"?>
<annotations>
  <ndpviewstate id="1"> … </ndpviewstate>
  <ndpviewstate id="2"> … </ndpviewstate>
  …
</annotations>
```

- Root element `<annotations>`.
- One `<ndpviewstate>` per annotation, with a sequential integer `id` attribute (1, 2, …).
  ("View state" because it also stores the view/camera position the annotation was made at.)

## `<ndpviewstate>` — common elements

Every annotation carries this wrapper regardless of shape:

| Element | Example | Meaning |
|---------|---------|---------|
| `id` (attr) | `1` | sequential annotation id |
| `<title>` | `black polygon` | annotation name (shown on slide when `showtitle=1`) |
| `<details>` | `black polygon details` / `<details/>` | free-text comment; empty-element when blank |
| `<coordformat>` | `nanometers` | units for all coordinates in this annotation |
| `<lens>` | `0.493552` | magnification/zoom the annotation was created at (here ≈0.49× = whole-slide view) |
| `<x>` `<y>` `<z>` | `18995014` `3916155` `0` | **view center** when created — nm from slide center; clicking the annotation recenters here. (≈ tags 65422/65423, the scanned-region center.) |
| `<showtitle>` | `1` | render the title on the slide (0/1) |
| `<showhistogram>` | `0` | show intensity histogram (0/1) |
| `<showlineprofile>` | `0` | show line profile (0/1; for line/measure types) |
| `<annotation>` | — | the geometry (see below) |

## `<annotation>` — geometry

Attributes on every `<annotation>`:
- `type` — **serialization class** (freehand / circle / pointer / linearmeasure / pin)
- `displayname` — the **tool** that created it (AnnotateFreehand, AnnotateRectangle, …)
- `color` — `#RRGGBB` hex

The shape is identified by `type` + `displayname` (+ `<specialtype>` where present) —
note that several distinct tools serialize as `type="freehand"`.

| Tool (displayname) | `type` | Geometry child elements | Notes |
|--------------------|--------|-------------------------|-------|
| AnnotateFreehand (closed region) | `freehand` | `<measuretype>`, `<closed>1</closed>`, `<pointlist>` of `<point><x/><y/></point>` | filled/closed polygon |
| AnnotateFreehandLine (open) | `freehand` | `<measuretype>`, `<closed>0</closed>`, `<pointlist>` | open polyline |
| AnnotateRectangle | `freehand` | `<measuretype>`, `<closed>1</closed>`, 4-point `<pointlist>`, `<specialtype>rectangle</specialtype>` | axis-aligned rect as a 4-vertex freehand; `specialtype` is emitted **twice** (writer quirk) |
| AnnotateCircle | `circle` | `<x/>` `<y/>` `<radius/>` `<measuretype>` | center + radius (nm) |
| AnnotatePointer (arrow) | `pointer` | `<x1/>` `<y1/>` `<x2/>` `<y2/>` | tail→head segment |
| AnnotateRuler (measurement) | `linearmeasure` | `<x1/>` `<y1/>` `<x2/>` `<y2/>` | measured line; distance shown in UI |
| AnnotatePin | `pin` | `<x/>` `<y/>` `<icon/>` `<stricon/>` | point marker with an icon |

### Field notes

- **Coordinates** (`point`, `x1/y1/x2/y2`, circle/pin `x/y`, `radius`) are in **nanometers**
  in the **physical-slide** coordinate system, origin = slide center (negative values are
  valid). This is the **same origin as TIFF tags 65422/65423** (XOffset/YOffsetFromSlideCentre).
- **`measuretype`** — a **display-only flag** (which on-screen measurement NDP.view shows:
  none / length / area). It does **not** affect the geometry, so it is irrelevant for
  reading, applying, or transforming an annotation; for writing, copy the source value (or
  use `0`). Decoding the full enum therefore adds nothing to working with the format, so
  it's left unresolved. Observed: `0` (most shapes), `3` (one closed polygon; plausibly area).
- **`closed`** — `1` = closed region, `0` = open polyline (freehand types only).
- **`radius`** — circle radius in nm.
- **`icon` / `stricon`** (pins) — marker icon id, pattern `<shape><color>` / `icon<shape><color>`.
  Observed: `pinred`/`iconpinred`, `flaggreen`/`iconflaggreen`, `placeblue`/`iconplaceblue`
  (shapes: pin, flag, place[=map-marker]).
- **`color`** — `#RRGGBB`; observed `#000000 #ff0000 #00ff00 #00ffff #ff00ff #ffff00 #0000ff`.

## Coordinate system → image pixels

NDPA coordinates are **physical-slide nanometers from slide center**, so they can — and in
this sample do — extend **beyond** the scanned tissue image (the file was annotated on the
0.49× whole-slide view; the point cloud spans ~21 × 11.5 mm vs. the 4.6 × 14.6 mm tissue).

The transform is **axis-aligned (no rotation)** — confirmed two ways: (a) the DLL export
`ndpvImageGetPhysicalCoordinateSystem` returns only an offset + scale (no rotation
matrix/angle), and (b) empirically, under the no-rotation mapping **100 % of this sample's
166 points** fall within the image-height axis `[0,H]` vs. only 77 % under a 90° rotation.

**NDPA point → level-0 pixel:**
```
px = (x_nm − XOffsetFromSlideCentre) / mpp_x_nm + ImageWidth/2
py = (y_nm − YOffsetFromSlideCentre) / mpp_y_nm + ImageHeight/2
```

**Level-0 pixel → NDPA point (for writing annotations):**
```
x_nm = (px − ImageWidth/2) * mpp_x_nm + XOffsetFromSlideCentre
y_nm = (py − ImageHeight/2) * mpp_y_nm + YOffsetFromSlideCentre
```

where `XOffsetFromSlideCentre` = tag 65422, `YOffsetFromSlideCentre` = tag 65423 (the
image **center's** offset from slide center), `mpp = 1e7 / XResolution` nm/px
(ResolutionUnit = cm), `ImageWidth/Height` = level-0 dims. Points placed off the scanned
tissue (e.g. on the whole-slide/macro view) correctly map outside `[0,W]×[0,H]` — valid,
they're in physical-slide space.

## Writer quirks observed

- `<specialtype>rectangle</specialtype>` is written **twice** for rectangles.
- Empty comments serialize as the empty element `<details/>`.
- `type="freehand"` is reused for freehand regions, freehand lines, **and** rectangles —
  disambiguate with `closed` + `specialtype` + `displayname`.

## Related: `.ano` templates and review-area files

NDP.view ships two template variants that reuse this schema (in the install dir):

**`.ano` — annotation stamp/template** (`NDP.view\annotations\*.ano`). A **bare
`<ndpviewstate id="0">`** with **no `<annotations>` root and no `<coordformat>`**; the
`<title>` is a localization token in brackets; geometry coordinates are **relative to the
placement origin (0,0)** (the stamp is dropped at the cursor). Shipped examples are
pathology measurement tools:
- `1 x RBC.ano` — `circle` radius **3600 nm** (one red-blood-cell diameter; a size
  reference for mitosis assessment). `2 x RBC` = double.
- `Mitotic Density Box.ano` — `AnnotateRectangle` 1,000,000 × 1,000,000 nm (**1 mm²**
  mitotic-count field), centered on origin (−500000…500000).

**Review-area files** (`NDP.view\reviewareas\*.ndpa`) — full NDPA files (with
`<annotations>` root + `coordformat`) whose geometry marks the region to review
systematically. Shipped: `ThinPrep.ndpa` / `SurePath.ndpa` — a single `circle` at the
cytology-prep deposition spot (ThinPrep: center (13000000, −208000) nm, radius
**11,000,000 nm** ≈ 22 mm diameter).

(Formatting note: app-written `.ndpa` uses tabs + `encoding="utf-8"`; these shipped
templates use 2-space indent + `encoding="UTF-8"` — cosmetic writer differences only.)

---

Parsed 2026-10-22 from `liver-case_9995_HE_a.ndpi.ndpa` (10 annotations: freehand region,
freehand line, rectangle, circle, arrow, ruler, 3 pins); `.ano`/review-area templates from
the NDP.view install dir. Coord check: `/tmp/ndpa_coords.py`.
