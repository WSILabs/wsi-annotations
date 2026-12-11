# Geometry operations: what the library does, and what it leaves out

The library's geometry is [Clipper2](https://github.com/PolyClipping/Clipper2) 3.0.0 plus
operations of our own built on it (see [plan.md](plan.md), "Geometry engine"). This
document goes through everything shapely 2.2 (GEOS) offers and decides, function by
function, what whole-slide image annotation work needs. Python users still reach all of
GEOS through shapely (`__geo_interface__` both ways), so anything marked Skip or Later stays
one call away there.

Reviewed 2026-11-30, against shapely 2.2.0.

## Dispositions

| | Meaning |
|---|---|
| **Have** | Built, in all three targets (C library, Python, browser), with corpus fixtures. |
| **P1 … P9** | To add, in this order (the priorities below). |
| **Model** | Covered by the annotation model or its I/O, not by an operation. |
| **Internal** | Used inside the library, not offered on its own. |
| **Later** | Not now; add when something needs it. |
| **Skip** | Not for this library: GIS-specific, binding plumbing, or analysis better done elsewhere. |

## Priorities

What to add, in order. Each lands in all three targets with corpus fixtures, and takes
pixels or µm like the operations already there.

| | What | Why, for annotations on whole-slide images |
|---|---|---|
| **P1** ✓ | Predicates: `intersects`, `contains`, `within`, `covers`, `covered_by`, `touches`, `disjoint`, `equals`, and **`dwithin`** (within a distance). Bulk forms (one region against many features) use a spatial index inside the library. | Which detections lie in a region; cells within 100 µm of a tumor boundary (TILs at an invasive front); classifying pieces after a split. |
| **P2** ✓ | `distance`, `nearest_points`, `shortest_line` | Distance from a cell to the tumor edge; the closest approach of two annotations. |
| **P3** ✓ | `bounds`, `envelope`, and **clip to a rectangle** | Cutting annotations into tiles or patches (ML training data, masks per tile); viewport culling. |
| **P4** ✓ | `centroid`, `point_on_surface` (a point guaranteed inside) | Label placement; a cell's position for counting. |
| **P5** ✓ | Size: **largest dimension (Feret diameter)**, `minimum_rotated_rectangle` (and its width), `minimum_bounding_circle`, `maximum_inscribed_circle`, `minimum_width` | Tumor size as pathology reports state it (greatest dimension); thickness of a lesion or a band. |
| **P6** ✓ | Agreement: **IoU and Dice** (overlap ratios), `hausdorff_distance` | Comparing two annotators, or a model against ground truth. |
| **P7** ✓ | `convex_hull`, **`concave_hull`** | Outlining a lesion; drawing a region around a cluster of detected cells. |
| **P8** ✓ | `is_valid` with a reason, and `make_valid` under that name | Checking annotations before analysis, and saying why one is broken, not just repairing it. |
| **P9** ✓ | Affine transforms: `translate`, `rotate`, `scale`, `skew`, `affine_transform` | Moving annotations between registered serial sections (H&E to IHC), and between scans. |

Raster masks to polygons and back, already in the plan, isn't a GEOS function but sits with
these: it's the most used conversion in ML work.

Not in shapely, and added with P5: the **Feret diameter** (`feret_diameter`, the largest
dimension, by rotating calipers on the hull) and its segment (`feret_line`, to draw as a
measure). Size measures take µm with non-square pixels, computed in µm space.

Every operation's result is valid by the OGC rules: where Clipper2 returns a ring that touches
itself, the library splits it into simple rings (found by comparing `make_valid` with shapely).

## Every function

How each would be built on Clipper2 is noted where it isn't obvious.

### Set operations

| shapely | Disposition | Notes |
|---|---|---|
| `union`, `union_all`, `unary_union` | **Have** | `union`. |
| `difference` | **Have** | |
| `intersection` | **Have** | |
| `symmetric_difference` | **Have** | |
| `intersection_all`, `symmetric_difference_all` | Later | Folds of the binary forms, if a caller needs them. |
| `coverage_union`, `coverage_union_all` | Skip | A faster union for polygons known not to overlap; Clipper2's union is fast enough. |
| `disjoint_subset_union`, `disjoint_subset_union_all` | Skip | The same, for disjoint subsets. |

### Constructive

| shapely | Disposition | Notes |
|---|---|---|
| `buffer` (polygons) | **Have** | `offset`: round, miter, square or bevel corners; merged first. |
| `buffer` (lines) | **Have** | `buffer`: round, flat or square ends. |
| `buffer(single_sided=True)` | Later | Buffer then `split` along the line gives each side; a `side` option if it's wanted often. |
| `offset_curve` | Later | A line parallel to a line. Clipper2 offsets open paths only as closed outlines, so it would be our own. |
| `simplify` | **Have** | Areas stay valid (always topology-preserving); lines too. |
| `split` | **Have** | Along lines, including a line that ends exactly on the boundary. |
| `make_valid` | **Have** | Each part's rings even-odd, then the parts merged: shapely's default (linework) on each part, then a union. So overlapping parts merge (as shapely's structure method) and a hole crossing its shell adds its outside part (as linework). |
| `convex_hull` | **Have** | Monotone chain on the vertices (done with P5, which needs it). |
| (none) | **Have** | `fill_holes` (all holes, or those up to an area; an island in a filled hole merges in) and `remove_small_pieces` (parts under an area, holes subtracted): QuPath's "Fill holes" and "Remove fragments & holes". In shapely: rebuilding polygons from their exteriors, and filtering `geoms` by area. px² or µm². |
| `concave_hull` | **Have** | GEOS's method: our own Delaunay triangulation (Bowyer-Watson) of the vertices, border triangles eroded longest edge first down to the ratio, one polygon without holes. Areas within a few percent of shapely's on random points (equal-length edges may break ties differently). |
| `envelope` | **Have** | |
| `clip_by_rect` | **Have** | Clipper2's general intersection, after box tests (most shapes are wholly inside a tile or miss it); holes kept. Not Clipper2's `RectClip`: with GCC 15 and recent AppleClang at `-O3` it put a corner one grid unit off. Cut points land on the 1/256 px grid. |
| `centroid` | **Have** | Area-weighted with holes subtracted; else lines by length; else points. Matches shapely. |
| `point_on_surface` | **Have** | Pole of inaccessibility (the "polylabel" algorithm): a point inside and well away from the edge, which suits labels. It's also P5's maximum inscribed circle. |
| `minimum_rotated_rectangle`, `oriented_envelope` | **Have** | On the convex hull, a side along each edge in turn; with its length and width. |
| `minimum_bounding_circle`, `minimum_bounding_radius` | **Have** | Welzl's algorithm on the hull. |
| `maximum_inscribed_circle` | **Have** | Polylabel (as `point_on_surface`), to a precision. Matches shapely. |
| `minimum_width` | **Have** | On the convex hull. |
| `boundary` | Later | The rings as lines; `Geometry` already gives them. |
| `normalize` | Internal | The corpus compares paths order-free already. |
| `orient_polygons` | Internal | Writers for formats that require a winding order. The model doesn't promise one. |
| `reverse` | Later | |
| `segmentize` | Later | Adds vertices along edges; useful before non-linear warps from registration. |
| `remove_repeated_points` | Internal | The 1/256 px grid and simplify already drop them. |
| `extract_unique_points` | Later | |
| `delaunay_triangles`, `constrained_delaunay_triangles`, `voronoi_polygons` | Skip | Cell graphs and cell territories are spatial analysis, better in shapely or scipy. Revisit if annotation tools need them. |
| `polygonize`, `polygonize_full` | Skip | The prior art used them to repair outlines (union does) and to split (split does). |
| `build_area` | Skip | The same, from rings. |
| `node` | Skip | Clipper2 nodes inside every operation. |
| `snap` | Skip | GIS: lining up nearly coincident edges. |
| `minimum_clearance`, `minimum_clearance_line` | Skip | Robustness metric for GIS data. |

### Coverages (polygons that tile without overlapping)

| shapely | Disposition | Notes |
|---|---|---|
| `coverage_simplify` | Later | Simplifies shared edges once, so neighbors stay matched. Useful for tissue segmentation maps from ML, where regions tile the slide. |
| `coverage_is_valid`, `coverage_invalid_edges`, `coverage_clean` | Later | With `coverage_simplify`, if segmentation maps become a format we handle. |

### Predicates

| shapely | Disposition | Notes |
|---|---|---|
| `intersects`, `contains`, `within`, `covers`, `covered_by`, `touches`, `disjoint`, `equals` | **Have** | Exact orientation tests on the grid, a point-in-area index (edges in horizontal stripes), and Clipper2 for lines against areas. Matches shapely on 3,200 random pairs of every geometry type (`python/tests/test_vs_shapely.py`). |
| `dwithin` | **Have** | For many items, the region grown by just under and just over the distance decides all but a thin shell, which gets an exact distance. |
| `contains_xy`, `intersects_xy` | **Have** | As `select_points`: any predicate, for points given as coordinates. |
| `contains_properly` | Later | |
| `crosses`, `overlaps` | Skip | GIS distinctions that `intersects`, `contains` and `touches` cover for annotations. |
| `relate`, `relate_pattern` | Skip | The DE-9IM matrix; GIS detail. |
| `equals_exact`, `equals_identical` | Internal | The corpus compares within tolerances its own way. |
| `is_valid`, `is_valid_reason` | **Have** | Our own checks, on the grid: too few points, ring self-intersection (repeated vertices are fine, as GEOS), rings crossing, holes outside their shell, nested holes and shells, overlapping parts. The verdict matches shapely on 2,000 random polygons; the wording of reasons is ours. |
| `is_simple`, `is_ring`, `is_closed`, `is_ccw` | Later | |
| `is_empty`, `is_geometry`, `is_missing`, `is_valid_input`, `is_prepared` | Skip | Binding plumbing. |
| `has_z`, `has_m` | Model | 2D only; z is dropped on read. |

### Measurement

| shapely | Disposition | Notes |
|---|---|---|
| `area` | **Have** | Pixels² or µm². |
| `length` | **Have** | Lines; perimeter for polygons. |
| `distance` | **Have** | The minimum over points and segments; 0 when they intersect. Matches shapely. |
| `bounds`, `total_bounds` | **Have** | `bounds`. |
| `hausdorff_distance` | **Have** | Discrete, as GEOS: each vertex (optionally densified) to the other's edges, a polygon counting as its rings. Matches shapely. |
| IoU, Dice | **Have** | Not in shapely: `overlap` gives both, with the intersection, union and each side's area (each side merged first), in px² or µm². |
| `frechet_distance` | Skip | Order-dependent curve similarity; Hausdorff covers boundary agreement. |

### Linear referencing

| shapely | Disposition | Notes |
|---|---|---|
| `nearest_points`, `shortest_line` | **Have** | |
| `line_interpolate_point`, `line_locate_point` (`interpolate`, `project`), `substring` | Later | The prior art used them only to snap a line's ends onto a band, which split now handles. |
| `line_merge`, `linemerge` | Later | Joining touching line pieces, e.g. a line drawn in strokes. |
| `shared_paths` | Skip | |

### Affine transforms (`shapely.affinity`)

| shapely | Disposition | Notes |
|---|---|---|
| `translate`, `rotate`, `scale`, `skew`, `affine_transform` | **Have** | `affine_transform` in the core; the others, with shapely's origins and angle conventions, in each binding. Match shapely. (Dropping shape hints a transform breaks is for document-level transforms, when they come.) |
| `interpret_origin` | Skip | Helper. |

### Coordinates and parts

| shapely | Disposition | Notes |
|---|---|---|
| `get_coordinates`, `set_coordinates`, `count_coordinates`, `transform`, `transform_coordseq` | Model | Geometry crosses as GeoJSON, flat arrays (browser) or numpy (Python, with WKB); callers transform coordinates themselves. |
| `get_parts`, `get_rings`, `get_exterior_ring`, `get_interior_ring`, `get_geometry`, `get_point`, `get_segments`, `get_num_*`, `get_x`, `get_y` | Model | The geometry's own structure. |
| `get_z`, `get_m`, `force_2d`, `force_3d`, `get_coordinate_dimension`, `get_dimensions` | Model | 2D only. |
| `get_type_id` | Model | The GeoJSON type. |
| `get_precision`, `set_precision` | Internal | Fixed: 1/256 px (`kScale`). |
| `get_srid`, `set_srid` | Skip | Pixels have no coordinate reference system. |

### Creation and I/O

| shapely | Disposition | Notes |
|---|---|---|
| `points`, `linestrings`, `linearrings`, `polygons`, `multi*`, `box`, `empty`, `shape`, `mapping` | Model | Geometry comes from documents, GeoJSON or `__geo_interface__`. A `box` helper may come with P3. |
| `geometrycollections` | Skip | Not in the model (model.md). |
| `from_geojson`, `to_geojson` | **Have** | |
| `from_wkb`, `to_wkb` | **Have** | C API `wsiannotations_geometry_from_wkb`/`_to_wkb`, Python `Geometry.from_wkb`/`to_wkb` (and shapely geometries cross as WKB into every operation). Reads either byte order, ISO or PostGIS types, and drops Z and M; writes little-endian ISO 2D. Not in the browser build, where geometry is GeoJSON. |
| `from_wkt`, `to_wkt` | **Have** | C API `wsiannotations_geometry_from_wkt`/`_to_wkt`, Python `Geometry.from_wkt`/`to_wkt` (and `.wkt`). Reads any case, Z, M and ZM (dropped), PostGIS's `SRID=n;` prefix and both forms of `MULTIPOINT`; writes shapely's form, 2D, each number the shortest that reads back the same. Not in the browser build, where geometry is GeoJSON. |
| `from_ragged_array`, `to_ragged_array` | **Have** | C API `wsiannotations_ragged_from_geometries`/`_from_document` and `wsiannotations_geometries_from_ragged`; Python `to_ragged_array`, `from_ragged_array` and `Document.to_ragged_array` (with each geometry's feature). shapely's arrays and types (GeoArrow's layout), one family at a time, the Multi type when any geometry is one; offsets are int64. A document's 100,000 polygons into shapely: 0.3 s, against 5.5 s a feature at a time. Not in the browser build, where geometry is GeoJSON. |
| `prepare`, `destroy_prepared` | Internal | `select` prepares the region once. |

### Spatial index (`STRtree`)

| shapely | Disposition | Notes |
|---|---|---|
| `STRtree.query`, `query_nearest`, `nearest` | Internal | Behind `select` (a bounding-box filter, and the region's edges indexed for point location) and P2's nearest feature: "which of 200,000 detections are in this region" needs one. Not offered on its own (plan.md: spatial indexes are out of scope as a feature). |

### Other `shapely.ops`

| shapely | Disposition | Notes |
|---|---|---|
| `split` | **Have** | |
| `orient` | Internal | As `orient_polygons`. |
| `validate` | **Have** | As `is_valid_reason`. |
| `triangulate`, `voronoi_diagram` | Skip | As `delaunay_triangles`, `voronoi_polygons`. |
