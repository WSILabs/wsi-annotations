# Using wsi-annotations from Python

The `wsiannotations` package reads whole-slide image annotations from the formats the
viewers write, holds them in one model ([model.md](../model.md)), does geometry on them
([operations.md](../operations.md)) and writes them back out, to a vendor format or to
training data. This guide walks through it with the sample files in the repository's
[corpus](../corpus/README.md). Each function's own documentation is in its docstring
(`help(wa.buffer)`), and all of them are in the
[reference](https://wsilabs.github.io/wsi-annotations/).

Every example here runs as a test (`python/tests/test_docs.py`, from the repository's
root), so what it shows is what the library does.

## Installing

Releases are on GitHub, not PyPI, with a wheel for each platform (Linux x86_64 and
aarch64, macOS 13.3+ arm64 and x86_64, Windows x86_64) that serves every Python 3.9+. pip
picks the right one from the release's page:

```
pip install wsiannotations --find-links https://github.com/WSILabs/wsi-annotations/releases/expanded_assets/v0.1.0
```

To install from the repository instead (unreleased changes, or another platform), pip
builds the C++ library, so it needs CMake and a C++ compiler (on Windows, the Visual Studio
Build Tools):

```
pip install "git+https://github.com/WSILabs/wsi-annotations"
```

To pin a commit, add `@<commit>` to the URL. shapely and numpy are optional: the package
works with them where they're installed, and only the ragged-array and mask functions need
numpy.

```pycon
>>> import wsiannotations as wa
>>> wa.spec_version
'1.0'

```

## Reading a file

`Document.read` takes any format the library reads and tells it from the content, not the
file's name: canonical JSON, plain and QuPath GeoJSON, Aperio ImageScope XML, Hamamatsu
NDPA, HALO XML, ASAP XML, HistomicsTK JSON, BioImagene XML, DICOM bulk annotations and
3DHISTECH SlideMaster XML. [formats.md](../formats.md) has what each holds and how it reads.

```pycon
>>> from pathlib import Path
>>> corpus = Path("corpus/formats")
>>> doc = wa.Document.read(corpus / "aperio/CMU-1-Small-Region.one-of-each.xml")
>>> doc.format
'aperio'

```

A reader doesn't stop at something it can't use. It reads what it can and reports the
rest in `doc.issues`, each with a stable `code` and a JSON pointer into the input:

```pycon
>>> doc.issues
[]

```

### Slide geometry

Coordinates in the model are the slide's level-0 pixels, with y down. Most formats store
pixels, but NDPA stores nanometers from the center of the glass slide, and the file has
nothing else to convert them with. The rest is in the `.ndpi`: its level-0 size and µm
per pixel (opentile-go and wsitools report them), and the scanned image's offset from the
slide's center, in NDPI's TIFF tags 65422 and 65423 (which opentile-go doesn't report yet,
WSILabs/opentile-go#142; tifffile reads them). Pass them as a `Slide`:

```pycon
>>> cmu1 = wa.Slide(width=51200, height=38144, mpp_x=0.45641259698767683,
...                 mpp_y=0.45506257110352677, offset_x_nm=4876667, offset_y_nm=-2340000)
>>> ndpa = wa.Document.read(corpus / "ndpa/CMU-1.one-of-each.ndpa", slide=cmu1)
>>> ndpa.format
'ndpa'

```

Without it the read fails with a `WsiAnnotationsError` whose `kind` says why:

```pycon
>>> try:
...     wa.Document.read(corpus / "ndpa/CMU-1.one-of-each.ndpa")
... except wa.WsiAnnotationsError as e:
...     print(e.kind)
needs slide geometry

```

### MRXS slides

3DHISTECH SlideViewer keeps no annotation file: it saves into the slide's own files. Give
`Document.read` the slide's `.mrxs` file or its data folder, and it reads only the files
that hold annotations, not the image. The corpus's sample is a copy of those files:

```pycon
>>> mrxs = wa.Document.read(corpus / "3dhistech/CMU-3.one-of-each.slideviewer")
>>> mrxs.format, [len(layer) for layer in mrxs.layers]  # annotations, TMA cores, markers
('slideviewer', [16, 7, 63])
>>> [(i.code, i.message) for i in mrxs.issues]
[('no-area', '4dc1dc66-42bd-4953-a8d1-2b1fd15f5824 (Annotation 10) has no area')]

```

When the files aren't on disk, `slideviewer_data_files` names the data files to fetch,
from `Slidedat.ini` and `Index.dat`, and `Document.from_slideviewer` reads them by name.

## Layers, features and properties

A document holds layers, and a layer holds features. A feature has an `id`, a GeoJSON
`geometry` in level-0 pixels and `properties`: its name, class, style, measurements and
anything else the file said ([model.md](../model.md)).

```pycon
>>> [len(layer) for layer in doc.layers]
[2, 1, 3, 1, 0, 0, 1, 0, 0, 1, 24]
>>> f = doc.layers[0].features[0]
>>> f.id
'aperio_1_1'
>>> f.geometry
<Geometry Polygon>
>>> sorted(f.properties)
['aperio', 'description', 'name', 'unclosed']

```

What only one format has goes under its name (`aperio` here), and shape hints keep how a
shape was drawn: ImageScope drew this region open, so its ring is closed in the geometry
and `"unclosed": [0]` says ring 0 is drawn without its closing side ([model.md](../model.md#shape-hints)).

```pycon
>>> f.properties["name"], f.properties["unclosed"]
('pospen text', [0])

```

Features and layers are views into the document; `geometry` and `properties` return
copies. `__geo_interface__` makes a feature or a geometry readable by anything that takes
GeoJSON-like objects, such as shapely and geopandas.

The whole document is canonical JSON, the one format that loses nothing:

```pycon
>>> import json
>>> canonical = json.loads(doc.to_json())
>>> canonical["wsiAnnotations"]["version"]
'1.0'

```

`Document.from_json` and `Document.from_data` read text or bytes instead of a file. A
GeoJSON file reads as one layer named after the file (or `name=`):

```pycon
>>> square = {"type": "Polygon", "coordinates": [[[0, 0], [100, 0], [100, 100], [0, 100], [0, 0]]]}
>>> fc = {"type": "FeatureCollection",
...       "features": [{"type": "Feature", "id": "a", "geometry": square, "properties": {}}]}
>>> small = wa.Document.from_json(json.dumps(fc), name="squares")
>>> [(f.id, f.geometry.area) for f in small.layers[0].features]
[('a', 10000.0)]

```

## Geometry

`Geometry` holds one GeoJSON geometry. Every function takes a `Geometry`, a GeoJSON dict
or text, or any object with `__geo_interface__`, such as a shapely geometry, and the
results are `Geometry` objects. They convert to and from GeoJSON, WKB and WKT:

```pycon
>>> g = wa.Geometry.from_geojson(square)
>>> g.type, g.is_area, g.area, g.length
('Polygon', True, 10000.0, 400.0)
>>> g.wkt
'POLYGON ((0 0, 100 0, 100 100, 0 100, 0 0))'
>>> wa.Geometry.from_wkb(g.to_wkb()).wkt == g.wkt
True

```

With shapely, the conversion goes both ways:

```pycon
>>> import shapely
>>> shapely.geometry.shape(g).area
10000.0
>>> wa.area(shapely.box(0, 0, 10, 20))
200.0

```

### Pixels and micrometers

Distances and measurements are in level-0 pixels. Pass `units` to work in µm: either
`wa.microns(mpp_x, mpp_y)` or `doc.units`, from the document's slide block. With
non-square pixels the µm operations work in µm space, so a 10 µm buffer is round in µm.

```pycon
>>> um = wa.microns(0.5)
>>> wa.area(square, units=um)
2500.0
>>> wa.length(square, units=um)
200.0

```

## Operations

[operations.md](../operations.md) lists every function with its shapely counterpart. The
main ones:

**Combining areas.** `union` merges many; `difference`, `intersection` and
`symmetric_difference` take two.

```pycon
>>> shifted = wa.translate(square, 50, 50)
>>> wa.union([square, shifted]).area
17500.0
>>> wa.intersection(square, shifted).area
2500.0
>>> wa.difference(square, shifted).area
7500.0

```

**Growing and shrinking.** `offset` grows or shrinks areas; `buffer` makes the area around
lines, with round, flat or square ends.

```pycon
>>> round(wa.offset(square, -10).area)
6400
>>> line = {"type": "LineString", "coordinates": [[0, 0], [100, 0]]}
>>> round(wa.buffer(line, 10, end="flat").area)
2000

```

**Simplifying and cutting.** `simplify` drops vertices within a tolerance; `split` cuts
areas along lines. Each cut is 0.05 px wide, so the pieces don't touch and add up to a hair
less than the whole.

```pycon
>>> cut = {"type": "LineString", "coordinates": [[50, -10], [50, 110]]}
>>> pieces = wa.split(square, [cut])
>>> pieces.type, len(pieces.__geo_interface__["coordinates"]), pieces.area
('MultiPolygon', 2, 9995.3125)
>>> round(wa.simplify(wa.buffer(line, 10), 1).area)
2294

```

**Relations.** The predicates have shapely's meanings: `intersects`, `disjoint`,
`touches`, `within`, `covered_by`, `contains`, `covers`, `equals` and `dwithin`.
`distance`, `nearest_points` and `shortest_line` measure the gap.

```pycon
>>> wa.intersects(square, shifted), wa.contains(square, shifted)
(True, False)
>>> point = {"type": "Point", "coordinates": [150, 50]}
>>> wa.distance(square, point)
50.0

```

**Selecting many at once.** `select` gives the indices of the items for which "item
predicate region" holds, and `select_points` does the same for plain (x, y) pairs, such as
cell detections. The region is prepared once, so many items are fast.

```pycon
>>> cells = [(10, 10), (90, 90), (150, 50), (105, 50)]
>>> wa.select_points(cells, "within", square)
[0, 1]
>>> wa.select_points(cells, "dwithin", square, 10)
[0, 1, 3]

```

**Measuring shapes.** `bounds`, `centroid`, `point_on_surface`, `convex_hull`,
`feret_diameter` (the largest dimension, as reports give a tumor's size),
`minimum_rotated_rectangle` and `rectangle_sides`, `minimum_width`,
`minimum_bounding_circle` and `maximum_inscribed_circle`.

```pycon
>>> wa.bounds(square)
(0.0, 0.0, 100.0, 100.0)
>>> round(wa.feret_diameter(square), 3)
141.421
>>> wa.rectangle_sides(wa.scale(square, 2, 1))
(200.0, 100.0)

```

**Agreement.** `overlap` compares two areas, such as two annotators' outlines or a model's
and the ground truth, and `iou`, `dice` and `hausdorff_distance` give single numbers.

```pycon
>>> o = wa.overlap(square, shifted)
>>> o.intersection, o.union, round(o.iou, 4), o.dice
(2500.0, 17500.0, 0.1429, 0.25)

```

**Cleaning up.** `is_valid` and `is_valid_reason` check a geometry; `make_valid` repairs
one; `fill_holes` and `remove_small_pieces` tidy what a brush, a wand or a model left.

```pycon
>>> bowtie = {"type": "Polygon", "coordinates": [[[0, 0], [10, 10], [10, 0], [0, 10], [0, 0]]]}
>>> wa.is_valid(bowtie), wa.is_valid_reason(bowtie)
(False, 'Ring self-intersection[10 0]')
>>> fixed = wa.make_valid(bowtie)
>>> fixed.type, fixed.area
('MultiPolygon', 50.0)

```

**Moving.** `translate`, `scale`, `rotate`, `skew` and `affine_transform`, as in
`shapely.affinity`.

## Many geometries at once

`Document.to_ragged_array` hands over every feature's geometry in three numpy arrays
(shapely's and GeoArrow's layout) instead of a call per feature, and
`shapely.from_ragged_array` takes them as they are. A document usually mixes points, lines
and areas, so `family` picks one; `index` says which feature each geometry came from.

```pycon
>>> kind, coords, offsets, index = doc.to_ragged_array(family="polygons")
>>> polygons = shapely.from_ragged_array(kind, coords, offsets)
>>> len(polygons) == len(index)
True

```

`wa.to_ragged_array` and `wa.from_ragged_array` do the same for any list of geometries.

## Writing

`Document.write` writes the format the file's name says (`.xml` Aperio, `.ndpa` NDPA,
`.geojson` GeoJSON, `.dcm` DICOM, else canonical JSON), or the one `format=` names. It
returns the *drops*: what the format couldn't hold, so nothing is lost silently.

```pycon
>>> import tempfile
>>> out = Path(tempfile.mkdtemp())
>>> drops = doc.write(out / "slide.geojson", format="qupath")
>>> [d["what"] for d in drops]
['geometry', 'layers', 'slide', 'format properties', 'negative', 'shape hint']
>>> drops[1]["detail"]
'QuPath has no layers: 11 merged, in order'
>>> drops = doc.write(out / "slide.asap.xml", format="asap")
>>> sorted({d["what"] for d in drops})
['format properties', 'negative', 'open line', 'properties', 'shape hint']

```

`to_format` returns the text and the drops instead of writing a file. NDPA needs the
slide geometry, as for reading; a document that has a slide block uses its own.

```pycon
>>> text, drops = doc.to_format("ndpa", slide=cmu1)
>>> text.startswith("<?xml")
True

```

DICOM bulk annotations refer to the slide's own DICOM image, so `to_dicom` and
`write(..., dicom_slide=...)` need that file, unless the document was read from DICOM and
keeps what it needs. [formats.md](../formats.md#dicom-microscopy-bulk-simple-annotations)
has the details.

## Training data

`to_coco` writes COCO JSON, optionally cut into tiles; `to_mask` and `write_mask` draw a
label mask. Labels come from each feature's class, or its layer's name, and `labels=` fixes
their order. [formats.md](../formats.md#coco-and-masks) has the rules.

```pycon
>>> text, drops = doc.to_coco(tile_size=512)
>>> coco = json.loads(text)
>>> sorted(coco)
['annotations', 'categories', 'images', 'info', 'licenses']
>>> mask = doc.to_mask(downsample=8)
>>> mask.width, mask.height, mask.labels
(266, 200, ['Layer 1', 'Layer 2', 'Layer 3', 'Layer 4', 'Layer 7', 'Report Image', 'Layer 11'])
>>> mask.to_numpy().shape
(200, 266)

```

## Errors

A failed call raises `WsiAnnotationsError`. Its `kind` names the failure ("parse error",
"needs slide geometry", "geometry error" and so on), `status` is the C library's code,
and the message says what was wrong.

```pycon
>>> try:
...     wa.Document.from_json("{not json")
... except wa.WsiAnnotationsError as e:
...     print(e.kind)
parse error

```
