"""wsiannotations: whole-slide image annotations in one model, over libwsiannotations.

    import wsiannotations as wa

    doc = wa.Document.read("slide.geojson")      # canonical JSON or GeoJSON
    for issue in doc.issues:                    # what the reader fixed or skipped
        print(issue)
    for layer in doc.layers:
        for f in layer.features:
            print(f.id, f.properties, f.geometry.area)
    doc.write("slide.wsiannotations.json")

    merged = wa.union([f.geometry for f in doc.layers[0].features if f.geometry.is_area])
    shapely.geometry.shape(merged)              # any object with __geo_interface__ works both ways

    band = wa.buffer(line, 200, end="flat", units=doc.units)   # 200 µm each side, flat ends
    wa.area(band, units=doc.units)                             # µm²

Coordinates are level-0 pixels of the slide, y down. Distances and measurements are in
pixels unless `units` says µm (wa.microns(mpp_x, mpp_y), or a document's slide block via
doc.units). With non-square pixels µm operations work in µm space, so a µm buffer is round
in µm.

The guide, by example: https://github.com/WSILabs/wsiannotations/blob/master/docs/python.md.
The reference: https://wsilabs.github.io/wsiannotations/.
"""

import ctypes
import json
import os
from typing import Any, Dict, Iterable, List, NamedTuple, Optional, Sequence, Union

from . import _capi
from ._capi import lib

__all__ = ["Document", "Mask", "Layer", "Feature", "Geometry", "Issue", "WsiAnnotationsError", "Slide", "Units", "microns",
           "union", "difference", "intersection", "symmetric_difference", "offset", "buffer", "simplify",
           "split", "area", "length", "intersects", "disjoint", "touches", "within", "covered_by", "contains",
           "covers", "equals", "dwithin", "distance", "nearest_points", "shortest_line", "select", "select_points",
           "bounds", "envelope", "clip_by_rect", "centroid", "point_on_surface", "maximum_inscribed_circle",
           "convex_hull", "feret_diameter", "feret_line", "minimum_rotated_rectangle", "rectangle_sides",
           "minimum_width", "minimum_bounding_circle", "Overlap", "overlap", "iou", "dice", "hausdorff_distance",
           "concave_hull", "is_valid", "is_valid_reason", "make_valid", "fill_holes", "remove_small_pieces", "affine_transform", "translate", "scale",
           "rotate", "skew", "to_ragged_array", "from_ragged_array", "slideviewer_data_files",
           "__version__", "spec_version"]

__version__ = lib.wsiannotations_version().decode()
spec_version = lib.wsiannotations_spec_version().decode()

_STATUS = {1: "invalid argument", 2: "parse error", 3: "unsupported version", 4: "geometry error",
           5: "needs slide geometry", 6: "file error", 99: "internal error"}


class WsiAnnotationsError(Exception):
    """A libwsiannotations call failed. `status` is the C status code."""

    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status = status
        self.kind = _STATUS.get(status, "error")


def _check(status: int) -> None:
    if status != 0:
        raise WsiAnnotationsError(status, lib.wsiannotations_last_error().decode("utf-8", "replace"))


class Issue(NamedTuple):
    """Something the reader fixed, skipped or couldn't use."""

    severity: str  # "warning" or "error"
    code: str      # stable, e.g. "feature-skipped", "duplicate-id"
    message: str
    path: str      # a JSON pointer into the input, e.g. /layers/0/features/3

    def __str__(self) -> str:
        return f"{self.severity}: {self.message} ({self.path})"


class Slide(NamedTuple):
    """A slide's geometry, from the slide itself (opentile-go can fill it in). NDPA needs all
    of it (its coordinates are nm from the slide's center); where a file also says, the slide
    wins and a mismatch is reported."""

    width: Optional[float] = None    # level-0 size in px
    height: Optional[float] = None
    mpp_x: Optional[float] = None    # µm per level-0 px
    mpp_y: Optional[float] = None
    offset_x_nm: Optional[float] = None  # Hamamatsu: the image center's offset from the slide center
    offset_y_nm: Optional[float] = None


def _slide(slide: Optional[Slide]):
    if slide is None:
        return None
    nan = float("nan")
    return ctypes.byref(_capi.slide_t(*[nan if v is None else float(v) for v in slide]))


class Units(NamedTuple):
    """µm per level-0 pixel, in x and y: what makes distances and measurements µm."""

    mpp_x: float
    mpp_y: float


def microns(mpp_x: float, mpp_y: Optional[float] = None) -> Units:
    """Units in µm, with the slide's µm per pixel (mpp_y defaults to mpp_x)."""
    return Units(float(mpp_x), float(mpp_x if mpp_y is None else mpp_y))


def _units(units: Optional[Units]):
    return None if units is None else ctypes.byref(_capi.units_t(units[0], units[1]))


class Geometry:
    """A GeoJSON geometry in level-0 pixels, held by the library."""

    __slots__ = ("_h",)

    def __init__(self, handle: int):
        self._h = handle

    def __del__(self):
        h, self._h = getattr(self, "_h", None), None
        if h:
            lib.wsiannotations_geometry_free(h)

    @classmethod
    def from_geojson(cls, geometry: Union[str, bytes, dict, Any]) -> "Geometry":
        """From a GeoJSON geometry: text, a dict, or anything with __geo_interface__ (shapely)."""
        if isinstance(geometry, Geometry):
            geometry = geometry.to_geojson()
        elif hasattr(geometry, "__geo_interface__"):
            geometry = geometry.__geo_interface__
        if isinstance(geometry, dict):
            geometry = json.dumps(_plain(geometry))
        data = geometry.encode("utf-8") if isinstance(geometry, str) else geometry
        out = ctypes.c_void_p()
        _check(lib.wsiannotations_geometry_from_geojson(data, len(data), ctypes.byref(out)))
        return cls(out.value)

    @classmethod
    def from_wkb(cls, data: bytes) -> "Geometry":
        """From well-known binary (shapely's to_wkb, PostGIS, GDAL): either byte order; Z and M
        values are dropped."""
        data = bytes(data)
        out = ctypes.c_void_p()
        _check(lib.wsiannotations_geometry_from_wkb(data, len(data), ctypes.byref(out)))
        return cls(out.value)

    def to_wkb(self) -> bytes:
        """Well-known binary: little-endian, ISO, 2D (shapely.from_wkb takes it)."""
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_geometry_to_wkb(self._h, ctypes.byref(out), ctypes.byref(size)))
        return _capi.take_bytes(out.value, size.value)

    @classmethod
    def from_wkt(cls, text: Union[str, bytes]) -> "Geometry":
        """From well-known text (shapely's to_wkt, PostGIS, QGIS): any case; Z, M and PostGIS's
        SRID=n; prefix are dropped."""
        data = text.encode("utf-8") if isinstance(text, str) else bytes(text)
        out = ctypes.c_void_p()
        _check(lib.wsiannotations_geometry_from_wkt(data, len(data), ctypes.byref(out)))
        return cls(out.value)

    def to_wkt(self) -> str:
        """Well-known text in shapely's form, 2D: each number the shortest that reads back the same."""
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_geometry_to_wkt(self._h, ctypes.byref(out), ctypes.byref(size)))
        return _capi.take_string(out.value, size.value)

    @property
    def wkt(self) -> str:
        """to_wkt(), as shapely names it."""
        return self.to_wkt()

    def to_geojson(self) -> str:
        """The geometry as GeoJSON text (RFC 7946's geometry object; coordinates in pixels)."""
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_geometry_to_geojson(self._h, ctypes.byref(out), ctypes.byref(size)))
        return _capi.take_string(out.value, size.value)

    @property
    def __geo_interface__(self) -> dict:
        return json.loads(self.to_geojson())

    @property
    def type(self) -> str:
        """The GeoJSON type: "Point", "LineString", "Polygon" or a Multi type."""
        return self.__geo_interface__["type"]

    @property
    def is_area(self) -> bool:
        """Whether it's a Polygon or MultiPolygon, which the area operations take."""
        return self.type in ("Polygon", "MultiPolygon")

    @property
    def area(self) -> float:
        """Square level-0 pixels: outer rings minus holes; 0 for points and lines.
        wa.area(g, units=...) gives µm²."""
        return area(self)

    @property
    def length(self) -> float:
        """Level-0 pixels: a line's length, or polygons' perimeter; 0 for points.
        wa.length(g, units=...) gives µm."""
        return length(self)

    def __repr__(self) -> str:
        return f"<Geometry {self.type}>"


def _plain(obj):
    """Tuples (shapely's __geo_interface__) to lists, for json.dumps."""
    if isinstance(obj, dict):
        return {k: _plain(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [_plain(v) for v in obj]
    return obj


GeometryLike = Union[Geometry, dict, str, bytes, Any]


def _geom(g: GeometryLike) -> Geometry:
    if isinstance(g, Geometry):
        return g
    wkb = getattr(g, "wkb", None)  # shapely: binary is quicker than GeoJSON text, and exact
    if isinstance(wkb, bytes):
        return Geometry.from_wkb(wkb)
    return Geometry.from_geojson(g)


def _result(call, *args) -> Geometry:
    out = ctypes.c_void_p()
    _check(call(*args, ctypes.byref(out)))
    return Geometry(out.value)


def area(geometry: GeometryLike, units: Optional[Units] = None) -> float:
    """Outer rings minus holes; 0 for points and lines. Square pixels, or µm² with units."""
    g, out = _geom(geometry), ctypes.c_double()
    _check(lib.wsiannotations_geometry_area(g._h, _units(units), ctypes.byref(out)))
    return out.value


def length(geometry: GeometryLike, units: Optional[Units] = None) -> float:
    """A line's length, or polygons' perimeter; 0 for points. Pixels, or µm with units."""
    g, out = _geom(geometry), ctypes.c_double()
    _check(lib.wsiannotations_geometry_length(g._h, _units(units), ctypes.byref(out)))
    return out.value


def difference(a: GeometryLike, b: GeometryLike) -> Geometry:
    """a minus b (polygons and multipolygons)."""
    ga, gb = _geom(a), _geom(b)
    return _result(lib.wsiannotations_difference, ga._h, gb._h)


def intersection(a: GeometryLike, b: GeometryLike) -> Geometry:
    """What a and b share."""
    ga, gb = _geom(a), _geom(b)
    return _result(lib.wsiannotations_intersection, ga._h, gb._h)


def symmetric_difference(a: GeometryLike, b: GeometryLike) -> Geometry:
    """What's in exactly one of a and b."""
    ga, gb = _geom(a), _geom(b)
    return _result(lib.wsiannotations_symmetric_difference, ga._h, gb._h)


def _option(table, value, what):
    try:
        return table[value]
    except KeyError:
        raise ValueError(f"{what} must be one of {', '.join(table)}, not {value!r}") from None


def offset(areas: GeometryLike, distance: float, join: str = "round", miter_limit: float = 2,
           units: Optional[Units] = None) -> Geometry:
    """Grows (distance > 0) or shrinks (< 0) polygons, merged first. join: round, miter,
    square or bevel."""
    g = _geom(areas)
    return _result(lib.wsiannotations_offset, g._h, distance, _option(_capi.JOINS, join, "join"), miter_limit,
                   _units(units))


def buffer(lines: GeometryLike, distance: float, join: str = "round", end: str = "round", miter_limit: float = 2,
           units: Optional[Units] = None) -> Geometry:
    """The area within `distance` of lines, on both sides. end: round, flat (cut at the
    line's ends) or square (flat, extended past them by the distance)."""
    g = _geom(lines)
    return _result(lib.wsiannotations_buffer, g._h, distance, _option(_capi.JOINS, join, "join"),
                   _option(_capi.ENDS, end, "end"), miter_limit, _units(units))


def simplify(geometry: GeometryLike, tolerance: float, units: Optional[Units] = None) -> Geometry:
    """Fewer vertices, each within `tolerance` of the original; areas stay valid."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_simplify, g._h, tolerance, _units(units))


def split(areas: GeometryLike, lines: Iterable[GeometryLike]) -> Geometry:
    """Cuts polygons along lines, as openscope does: the pieces as a MultiPolygon. Each
    cut is 0.05 px wide, so the pieces don't touch and their areas add up to a hair less."""
    g = _geom(areas)
    owned = [_geom(l) for l in lines]
    arr = (ctypes.c_void_p * len(owned))(*[l._h for l in owned])
    return _result(lib.wsiannotations_split, g._h, arr, len(owned))


# ---- predicates and distance (any geometry types; shapely's meanings) ----


def _holds(a: GeometryLike, predicate: str, b: GeometryLike, distance: float = 0,
           units: Optional[Units] = None) -> bool:
    ga, gb, out = _geom(a), _geom(b), ctypes.c_int()
    _check(lib.wsiannotations_holds(ga._h, _capi.PREDICATES[predicate], gb._h, distance, _units(units),
                                    ctypes.byref(out)))
    return bool(out.value)


def intersects(a: GeometryLike, b: GeometryLike) -> bool:
    """They share at least one point (boundaries included)."""
    return _holds(a, "intersects", b)


def disjoint(a: GeometryLike, b: GeometryLike) -> bool:
    """They share no point: not intersects."""
    return _holds(a, "disjoint", b)


def touches(a: GeometryLike, b: GeometryLike) -> bool:
    """They meet only on their boundaries."""
    return _holds(a, "touches", b)


def within(a: GeometryLike, b: GeometryLike) -> bool:
    """a is inside b: a point on b's boundary is covered by b, but not within it."""
    return _holds(a, "within", b)


def covered_by(a: GeometryLike, b: GeometryLike) -> bool:
    """No part of a is outside b."""
    return _holds(a, "covered_by", b)


def contains(a: GeometryLike, b: GeometryLike) -> bool:
    """b is inside a: within(b, a). A point on a's boundary isn't contained."""
    return _holds(a, "contains", b)


def covers(a: GeometryLike, b: GeometryLike) -> bool:
    """No part of b is outside a: covered_by(b, a). Unlike contains, a's boundary counts."""
    return _holds(a, "covers", b)


def equals(a: GeometryLike, b: GeometryLike) -> bool:
    """The same point set."""
    return _holds(a, "equals", b)


def dwithin(a: GeometryLike, b: GeometryLike, distance: float, units: Optional[Units] = None) -> bool:
    """Within `distance` of each other (pixels, or µm with units)."""
    return _holds(a, "dwithin", b, distance, units)


def distance(a: GeometryLike, b: GeometryLike, units: Optional[Units] = None) -> float:
    """The shortest distance between them; 0 when they intersect."""
    ga, gb, out = _geom(a), _geom(b), ctypes.c_double()
    _check(lib.wsiannotations_distance(ga._h, gb._h, _units(units), ctypes.byref(out)))
    return out.value


def nearest_points(a: GeometryLike, b: GeometryLike) -> tuple:
    """The closest pair of points, one on each, as two Point geometries (as shapely)."""
    ga, gb = _geom(a), _geom(b)
    out = (ctypes.c_double * 4)()
    _check(lib.wsiannotations_nearest_points(ga._h, gb._h, None, out, None))
    return (Geometry.from_geojson({"type": "Point", "coordinates": [out[0], out[1]]}),
            Geometry.from_geojson({"type": "Point", "coordinates": [out[2], out[3]]}))


def shortest_line(a: GeometryLike, b: GeometryLike) -> Geometry:
    """The shortest line from a to b."""
    ga, gb = _geom(a), _geom(b)
    out = (ctypes.c_double * 4)()
    _check(lib.wsiannotations_nearest_points(ga._h, gb._h, None, out, None))
    return Geometry.from_geojson({"type": "LineString", "coordinates": [[out[0], out[1]], [out[2], out[3]]]})


def _predicate(name: str) -> int:
    return _option(_capi.PREDICATES, name, "predicate")


def select(items: Iterable[GeometryLike], predicate: str, region: GeometryLike, distance: float = 0,
           units: Optional[Units] = None) -> List[int]:
    """The indices of the items for which "item <predicate> region" holds: select(cells,
    "within", tumor), select(cells, "dwithin", tumor, 100, units=doc.units). The region
    is prepared once, so many items are fast."""
    owned = [_geom(g) for g in items]
    arr = (ctypes.c_void_p * len(owned))(*[g._h for g in owned])
    out = (ctypes.c_size_t * max(len(owned), 1))()
    n = ctypes.c_size_t()
    reg = _geom(region)
    _check(lib.wsiannotations_select(arr, len(owned), _predicate(predicate), reg._h, distance, _units(units),
                                     out, ctypes.byref(n)))
    return list(out[: n.value])


def select_points(xy: Any, predicate: str, region: GeometryLike, distance: float = 0,
                  units: Optional[Units] = None) -> List[int]:
    """select for points given as (x, y) pairs (a list, or an N x 2 numpy array): detections
    and cells, without a geometry for each. Returns their indices."""
    try:
        import numpy as np
        flat = np.ascontiguousarray(np.asarray(xy, dtype=np.float64).reshape(-1))
        n = flat.size // 2
        buf = flat.ctypes.data_as(_capi.c_double_p)
    except ImportError:
        pts = [c for p in xy for c in (float(p[0]), float(p[1]))]
        n = len(pts) // 2
        buf = (ctypes.c_double * len(pts))(*pts)
    out = (ctypes.c_size_t * max(n, 1))()
    count = ctypes.c_size_t()
    reg = _geom(region)
    _check(lib.wsiannotations_select_points(buf, n, _predicate(predicate), reg._h, distance, _units(units), out,
                                            ctypes.byref(count)))
    return list(out[: count.value])


# ---- bounds, clipping to a rectangle, representative points ----


def bounds(geometry: GeometryLike) -> tuple:
    """(x0, y0, x1, y1): the bounding box in pixels."""
    g, out = _geom(geometry), (ctypes.c_double * 4)()
    _check(lib.wsiannotations_geometry_bounds(g._h, out))
    return tuple(out)


def envelope(geometry: GeometryLike) -> Geometry:
    """The bounding box as a Polygon."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_envelope, g._h)


def clip_by_rect(geometry: GeometryLike, x0: float, y0: float, x1: float, y1: float) -> Geometry:
    """The part inside the rectangle (edges included), fast: for cutting annotations into
    tiles. Areas keep their holes, lines are cut, points outside are dropped."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_clip_by_rect, g._h, x0, y0, x1, y1)


def centroid(geometry: GeometryLike) -> Geometry:
    """The center of mass, as a Point; it may lie outside a concave shape."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_centroid, g._h)


def point_on_surface(geometry: GeometryLike) -> Geometry:
    """A Point on the geometry, for a label: inside areas, as far from their edges as possible."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_point_on_surface, g._h)


def maximum_inscribed_circle(areas: GeometryLike, precision: float = 0) -> tuple:
    """((cx, cy), radius): the largest circle inside the areas, in pixels."""
    g, out = _geom(areas), (ctypes.c_double * 3)()
    _check(lib.wsiannotations_maximum_inscribed_circle(g._h, precision, out))
    return (out[0], out[1]), out[2]


# ---- convex hull and size (in pixels, or µm with units: with non-square pixels the
# rectangle and circle are true in µm) ----


def convex_hull(geometry: GeometryLike) -> Geometry:
    """The smallest convex polygon around the geometry."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_convex_hull, g._h)


def _feret(geometry: GeometryLike, units: Optional[Units]):
    g, out = _geom(geometry), (ctypes.c_double * 5)()
    _check(lib.wsiannotations_feret_diameter(g._h, _units(units), out))
    return out


def feret_diameter(geometry: GeometryLike, units: Optional[Units] = None) -> float:
    """The largest dimension (maximum Feret diameter): a tumor's size as reports give it."""
    return _feret(geometry, units)[4]


def feret_line(geometry: GeometryLike) -> Geometry:
    """The largest dimension as a LineString, to draw as a measure."""
    o = _feret(geometry, None)
    return Geometry.from_geojson({"type": "LineString", "coordinates": [[o[0], o[1]], [o[2], o[3]]]})


def minimum_rotated_rectangle(geometry: GeometryLike, units: Optional[Units] = None) -> Geometry:
    """The smallest-area rectangle around the geometry, at any angle, as a Polygon."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_minimum_rotated_rectangle, g._h, _units(units))


def rectangle_sides(geometry: GeometryLike, units: Optional[Units] = None) -> tuple:
    """(length, width) of the minimum rotated rectangle, length >= width."""
    g, out, sides = _geom(geometry), ctypes.c_void_p(), (ctypes.c_double * 2)()
    _check(lib.wsiannotations_minimum_rotated_rectangle(g._h, _units(units), ctypes.byref(out), sides))
    Geometry(out.value)  # freed when dropped
    return sides[0], sides[1]


def minimum_width(geometry: GeometryLike, units: Optional[Units] = None) -> float:
    """The narrowest the geometry is at any angle (minimum caliper width)."""
    g, out = _geom(geometry), ctypes.c_double()
    _check(lib.wsiannotations_minimum_width(g._h, _units(units), ctypes.byref(out)))
    return out.value


def minimum_bounding_circle(geometry: GeometryLike, units: Optional[Units] = None) -> tuple:
    """((cx, cy), radius): the smallest circle around the geometry (center in pixels)."""
    g, out = _geom(geometry), (ctypes.c_double * 3)()
    _check(lib.wsiannotations_minimum_bounding_circle(g._h, _units(units), out))
    return (out[0], out[1]), out[2]


# ---- agreement: two annotators, or a model and ground truth ----


class Overlap(NamedTuple):
    """How much two areas overlap (each merged first), in pixels² or µm²."""

    intersection: float
    union: float
    area_a: float
    area_b: float
    iou: float   # intersection over union (Jaccard); NaN when both are empty
    dice: float  # 2 |a ∩ b| / (|a| + |b|); NaN when both are empty


def overlap(a: GeometryLike, b: GeometryLike, units: Optional[Units] = None) -> Overlap:
    """Intersection, union, each area, IoU and Dice of two areas in one call (pixels², or
    µm² with units). iou() and dice() give one of them."""
    ga, gb, out = _geom(a), _geom(b), (ctypes.c_double * 6)()
    _check(lib.wsiannotations_overlap(ga._h, gb._h, _units(units), out))
    return Overlap(*out)


def iou(a: GeometryLike, b: GeometryLike) -> float:
    """Intersection over union (Jaccard index) of two areas."""
    return overlap(a, b).iou


def dice(a: GeometryLike, b: GeometryLike) -> float:
    """Dice coefficient (F1) of two areas."""
    return overlap(a, b).dice


def hausdorff_distance(a: GeometryLike, b: GeometryLike, densify: float = 0,
                       units: Optional[Units] = None) -> float:
    """As shapely: the farthest any vertex of one lies from the other's edges, both ways.
    densify in (0, 1] splits each segment into 1 / densify parts first."""
    ga, gb, out = _geom(a), _geom(b), ctypes.c_double()
    _check(lib.wsiannotations_hausdorff_distance(ga._h, gb._h, densify, _units(units), ctypes.byref(out)))
    return out.value


# ---- concave hull, validity, affine transforms ----


def concave_hull(geometry: GeometryLike, ratio: float = 0.0) -> Geometry:
    """A tighter outline than the convex hull around the vertices (GEOS's method, as
    shapely's concave_hull): ratio 1 is the convex hull, 0 the tightest. For outlining a
    cluster of detected cells."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_concave_hull, g._h, ratio)


def _validity(geometry: GeometryLike):
    g, valid, reason, where = _geom(geometry), ctypes.c_int(), ctypes.c_char_p(), (ctypes.c_double * 2)()
    _check(lib.wsiannotations_is_valid(g._h, ctypes.byref(valid), ctypes.byref(reason), where))
    return bool(valid.value), reason.value.decode() if reason.value else "", (where[0], where[1])


def is_valid(geometry: GeometryLike) -> bool:
    """Whether the geometry is valid by the OGC rules."""
    return _validity(geometry)[0]


def is_valid_reason(geometry: GeometryLike) -> str:
    """"Valid Geometry", or why it isn't and where, in shapely's form ("reason[x y]"),
    though not always its words or point: "Too few points", "Ring self-intersection",
    "Self-intersection" (rings crossing, or parts overlapping), "Hole lies outside shell",
    "Nested holes" or "Nested shells"."""
    valid, reason, (x, y) = _validity(geometry)
    return "Valid Geometry" if valid else f"{reason}[{x:g} {y:g}]"


def make_valid(geometry: GeometryLike) -> Geometry:
    """Valid areas covering what the geometry encloses, read as every operation reads areas:
    each part's rings even-odd (a bow tie becomes two triangles), then the parts merged
    (overlapping parts count once). In shapely's terms: make_valid (its default "linework"
    method) on each part, then union_all. Parts that collapse to lines are dropped."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_make_valid, g._h)


def fill_holes(geometry: GeometryLike, max_area: Optional[float] = None, units: Optional[Units] = None) -> Geometry:
    """The areas with their holes filled: all of them, or those of at most max_area (square
    pixels, or µm² with units). Areas are read as make_valid reads them; an island in a filled
    hole merges into what now surrounds it. QuPath's "Fill holes"."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_fill_holes, g._h, float("inf") if max_area is None else max_area, _units(units))


def remove_small_pieces(geometry: GeometryLike, min_area: float, units: Optional[Units] = None) -> Geometry:
    """The areas without their parts smaller than min_area (each part's area with its holes
    subtracted; square pixels, or µm² with units): specks left by a brush, a wand or a model."""
    g = _geom(geometry)
    return _result(lib.wsiannotations_remove_small_pieces, g._h, min_area, _units(units))


def affine_transform(geometry: GeometryLike, matrix: Iterable[float]) -> Geometry:
    """x' = a x + b y + xoff, y' = d x + e y + yoff; matrix = [a, b, d, e, xoff, yoff]
    (shapely's order)."""
    g, m = _geom(geometry), (ctypes.c_double * 6)(*[float(v) for v in matrix])
    return _result(lib.wsiannotations_affine_transform, g._h, m)


def _origin(geometry: GeometryLike, origin) -> tuple:
    if origin == "center":
        x0, y0, x1, y1 = bounds(geometry)
        return (x0 + x1) / 2, (y0 + y1) / 2
    if origin == "centroid":
        return tuple(centroid(geometry).__geo_interface__["coordinates"])
    if hasattr(origin, "__geo_interface__") or isinstance(origin, dict):
        return tuple(_geom(origin).__geo_interface__["coordinates"][:2])
    return float(origin[0]), float(origin[1])


def translate(geometry: GeometryLike, xoff: float = 0, yoff: float = 0) -> Geometry:
    """Moves the geometry by (xoff, yoff) pixels."""
    return affine_transform(geometry, [1, 0, 0, 1, xoff, yoff])


def scale(geometry: GeometryLike, xfact: float = 1, yfact: float = 1, origin="center") -> Geometry:
    """Scales about origin: "center" (of the bounds, the default, as shapely), "centroid",
    or a point."""
    x0, y0 = _origin(geometry, origin)
    return affine_transform(geometry, [xfact, 0, 0, yfact, x0 - xfact * x0, y0 - yfact * y0])


def rotate(geometry: GeometryLike, angle: float, origin="center", use_radians: bool = False) -> Geometry:
    """Rotates by angle (degrees unless use_radians) about origin, as shapely: positive is
    counter-clockwise with y up, so clockwise on screen, where y points down."""
    import math
    a = angle if use_radians else math.radians(angle)
    c, s = math.cos(a), math.sin(a)
    x0, y0 = _origin(geometry, origin)
    return affine_transform(geometry, [c, -s, s, c, x0 - c * x0 + s * y0, y0 - s * x0 - c * y0])


def skew(geometry: GeometryLike, xs: float = 0, ys: float = 0, origin="center", use_radians: bool = False) -> Geometry:
    """Shears by angles xs and ys (degrees unless use_radians) about origin, as shapely."""
    import math
    tx = math.tan(xs if use_radians else math.radians(xs))
    ty = math.tan(ys if use_radians else math.radians(ys))
    x0, y0 = _origin(geometry, origin)
    return affine_transform(geometry, [1, tx, ty, 1, -y0 * tx, -x0 * ty])


def union(geometries: Iterable[Any]) -> Geometry:
    """The union of polygons and multipolygons: Geometry objects, GeoJSON dicts or text, or
    anything with __geo_interface__. A Polygon, or a MultiPolygon for several pieces or none."""
    owned = [g if isinstance(g, Geometry) else Geometry.from_geojson(g) for g in geometries]
    arr = (ctypes.c_void_p * len(owned))(*[g._h for g in owned])
    out = ctypes.c_void_p()
    _check(lib.wsiannotations_union(arr, len(owned), ctypes.byref(out)))
    return Geometry(out.value)


_FAMILIES = {None: 0, "points": 1, "lines": 2, "polygons": 3}


def _family(family: Optional[str]) -> int:
    if family not in _FAMILIES:
        raise ValueError(f"family must be None, 'points', 'lines' or 'polygons', not {family!r}")
    return _FAMILIES[family]


def _array(np, address: int, ctype, count: int, dtype):
    """A numpy copy of count values the library holds at address."""
    if not count:
        return np.empty(0, dtype=dtype)
    return np.frombuffer((ctype * count).from_address(address), dtype=dtype).copy()


def _take_ragged(h: int) -> tuple:
    import numpy as np
    try:
        t, n, k, m = ctypes.c_int(), ctypes.c_size_t(), ctypes.c_size_t(), ctypes.c_size_t()
        lib.wsiannotations_ragged_info(h, ctypes.byref(t), ctypes.byref(n), ctypes.byref(k), ctypes.byref(m))
        coords = _array(np, lib.wsiannotations_ragged_coords(h), ctypes.c_double, 2 * n.value, np.float64)
        offsets = []
        for i in range(k.value):
            size = ctypes.c_size_t()
            addr = lib.wsiannotations_ragged_offsets(h, i, ctypes.byref(size))
            offsets.append(_array(np, addr, ctypes.c_int64, size.value, np.int64))
        index = _array(np, lib.wsiannotations_ragged_index(h), ctypes.c_int64, m.value, np.int64)
        return t.value, coords.reshape(n.value, 2), tuple(offsets), index
    finally:
        lib.wsiannotations_ragged_free(h)


def to_ragged_array(geometries: Iterable[GeometryLike], family: Optional[str] = None, return_index: bool = False):
    """Many geometries as (geometry_type, coords, offsets), shapely's to_ragged_array (GeoArrow's
    layout), which shapely.from_ragged_array takes as it is: geometry_type is shapely's
    GeometryType as an int (0 Point, 1 LineString, 3 Polygon, 4-6 the Multi types; the Multi
    type when any geometry is one), coords an N x 2 float64 array, offsets a tuple of int64
    arrays. One family at a time: family "points", "lines" or "polygons" leaves the others
    out; None (the default) needs every geometry in one family. return_index=True adds a
    fourth item, the position of each geometry taken. Needs numpy."""
    owned = [_geom(g) for g in geometries]
    arr = (ctypes.c_void_p * max(len(owned), 1))(*[g._h for g in owned])
    out = ctypes.c_void_p()
    _check(lib.wsiannotations_ragged_from_geometries(arr, len(owned), _family(family), ctypes.byref(out)))
    t, coords, offsets, index = _take_ragged(out.value)
    return (t, coords, offsets, index) if return_index else (t, coords, offsets)


def from_ragged_array(geometry_type: int, coords: Any, offsets: Sequence[Any]) -> List[Geometry]:
    """Geometries from ragged arrays, shapely's from_ragged_array: what shapely.to_ragged_array
    (or to_ragged_array here) returns. A third coordinate column (include_z) is dropped. Needs
    numpy."""
    import numpy as np
    xy = np.asarray(coords, dtype=np.float64)
    if xy.ndim != 2 or xy.shape[1] < 2:
        raise ValueError("coords must be an N x 2 (or N x 3) array")
    xy = np.ascontiguousarray(xy[:, :2])
    offs = [np.ascontiguousarray(o, dtype=np.int64) for o in (offsets or ())]
    ptrs = (ctypes.c_void_p * max(len(offs), 1))(*[o.ctypes.data for o in offs])
    sizes = (ctypes.c_size_t * max(len(offs), 1))(*[len(o) for o in offs])
    out, count = ctypes.c_void_p(), ctypes.c_size_t()
    _check(lib.wsiannotations_geometries_from_ragged(int(geometry_type), xy.ctypes.data, len(xy), ptrs, sizes, len(offs),
                                                     ctypes.byref(out), ctypes.byref(count)))
    try:
        handles = (ctypes.c_void_p * count.value).from_address(out.value) if count.value else []
        return [Geometry(h) for h in handles]
    finally:
        lib.wsiannotations_free(out)


class Feature:
    """A feature of a document (a view: the document holds the data)."""

    __slots__ = ("_doc", "_layer", "_index")

    def __init__(self, doc: "Document", layer: int, index: int):
        self._doc, self._layer, self._index = doc, layer, index

    @property
    def id(self) -> str:
        """The feature's id, unique in the document (the reader makes one when a file has none)."""
        out = ctypes.c_char_p()
        _check(lib.wsiannotations_feature_id(self._doc._h, self._layer, self._index, ctypes.byref(out)))
        return out.value.decode("utf-8")

    @property
    def properties(self) -> dict:
        """The feature's properties (model.md): "name", "class", "style", "measurements" and
        the rest, as a new dict on each call; changing it doesn't change the document."""
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_feature_properties_json(
            self._doc._h, self._layer, self._index, ctypes.byref(out), ctypes.byref(size)))
        return json.loads(_capi.take_string(out.value, size.value))

    @property
    def geometry(self) -> Geometry:
        """The feature's geometry in level-0 pixels, a copy the caller owns."""
        out = ctypes.c_void_p()
        _check(lib.wsiannotations_feature_geometry(self._doc._h, self._layer, self._index, ctypes.byref(out)))
        return Geometry(out.value)

    @property
    def __geo_interface__(self) -> dict:
        return {"type": "Feature", "id": self.id, "geometry": self.geometry.__geo_interface__,
                "properties": self.properties}

    def __repr__(self) -> str:
        return f"<Feature {self.id}>"


class Layer:
    """A layer of a document (a view: the document holds the data)."""

    __slots__ = ("_doc", "_index")

    def __init__(self, doc: "Document", index: int):
        self._doc, self._index = doc, index

    @property
    def features(self) -> List[Feature]:
        """The layer's features, in the file's order. len(layer) counts them without the list."""
        n = lib.wsiannotations_layer_feature_count(self._doc._h, self._index)
        return [Feature(self._doc, self._index, i) for i in range(n)]

    def __len__(self) -> int:
        return lib.wsiannotations_layer_feature_count(self._doc._h, self._index)


def slideviewer_data_files(slidedat_ini: bytes, index_dat: bytes) -> List[str]:
    """The data files holding an MRXS slide's SlideViewer annotations, by the names its
    Slidedat.ini gives them, from its Slidedat.ini and Index.dat: what to load for
    Document.from_slideviewer, rather than the whole slide."""
    out = ctypes.c_void_p()
    ini, index = bytes(slidedat_ini), bytes(index_dat)
    _check(lib.wsiannotations_slideviewer_data_files(ini, len(ini), index, len(index), ctypes.byref(out)))
    return json.loads(_capi.take_string(out.value, len(ctypes.string_at(out.value))))


def _flags(best_effort: bool, reproducible_ids: bool, groups_as_classes: bool = False) -> int:
    return ((_capi.READ_BEST_EFFORT if best_effort else 0) | (_capi.READ_REPRODUCIBLE_IDS if reproducible_ids else 0)
            | (_capi.READ_GROUPS_AS_CLASSES if groups_as_classes else 0))


class Mask:
    """A label mask from Document.to_mask: `width` x `height` pixels, row by row, each
    `bytes_per_pixel` wide (little-endian), in `data`; value i + 1 is `labels[i]`, 0 the
    background. `drops` is what wasn't drawn."""

    def __init__(self, data: bytes, info: dict):
        self.data = data
        self.width = info["width"]
        self.height = info["height"]
        self.bytes_per_pixel = info["bytes_per_pixel"]
        self.labels = info["labels"]
        self.drops = info["drops"]

    def to_numpy(self):
        """The mask as a height x width numpy array of uint8, uint16 or uint32."""
        import numpy as np
        dtype = {1: np.uint8, 2: "<u2", 4: "<u4"}[self.bytes_per_pixel]
        return np.frombuffer(self.data, dtype=dtype).reshape(self.height, self.width).astype(
            {1: np.uint8, 2: np.uint16, 4: np.uint32}[self.bytes_per_pixel], copy=False)

    def __getitem__(self, xy) -> int:
        """The value at (x, y)."""
        x, y = xy
        if not (0 <= x < self.width and 0 <= y < self.height):
            raise IndexError("outside the mask")
        at = (y * self.width + x) * self.bytes_per_pixel
        return int.from_bytes(self.data[at:at + self.bytes_per_pixel], "little")


class Document:
    """An annotation document in the canonical model (model.md)."""

    __slots__ = ("_h", "format")

    def __init__(self, handle: int, format: str = "json"):
        self._h = handle
        self.format = format  # what it was read from: "json", "aperio", "ndpa", "slideviewer", ... (formats.md)

    def __del__(self):
        h, self._h = getattr(self, "_h", None), None
        if h:
            lib.wsiannotations_document_free(h)

    @classmethod
    def from_json(cls, data: Union[str, bytes], name: Optional[str] = None, best_effort: bool = False,
                  reproducible_ids: bool = False) -> "Document":
        """Reads canonical JSON, or GeoJSON (a FeatureCollection, a Feature or a bare array of
        features, put in one layer called `name`). best_effort reads a newer major version;
        reproducible_ids makes ids it generates count from 0 rather than the clock (tests)."""
        raw = data.encode("utf-8") if isinstance(data, str) else bytes(data)
        out = ctypes.c_void_p()
        flags = _flags(best_effort, reproducible_ids)
        _check(lib.wsiannotations_document_read_json(
            raw, len(raw), name.encode("utf-8") if name else None, flags, ctypes.byref(out)))
        return cls(out.value)

    @classmethod
    def from_data(cls, data: Union[str, bytes], name: Optional[str] = None, slide: Optional[Slide] = None,
                  best_effort: bool = False, reproducible_ids: bool = False,
                  groups_as_classes: bool = False) -> "Document":
        """Reads any supported format, detected from its content: canonical JSON, plain or
        QuPath GeoJSON, Aperio, HALO, ASAP or BioImagene XML, HistomicsTK JSON, Hamamatsu NDPA
        (which needs the slide's geometry), DICOM bulk annotations or 3DHISTECH SlideMaster
        XML. SlideViewer's annotations are a slide's files: see read and from_slideviewer.

        groups_as_classes makes Aperio and HALO layers and ASAP groups classes as well as
        layers, for files whose groups say what a feature is ("Tumor"): each named group is a
        class of its name (no color: features keep their layer's), given to its features
        that have none. Other formats ignore it."""
        raw = data.encode("utf-8") if isinstance(data, str) else bytes(data)
        out, fmt = ctypes.c_void_p(), ctypes.c_char_p()
        flags = _flags(best_effort, reproducible_ids, groups_as_classes)
        _check(lib.wsiannotations_document_read(raw, len(raw), name.encode("utf-8") if name else None,
                                                _slide(slide), flags, ctypes.byref(out), ctypes.byref(fmt)))
        return cls(out.value, fmt.value.decode())

    @classmethod
    def read(cls, path: Union[str, os.PathLike], slide: Optional[Slide] = None,
             best_effort: bool = False, reproducible_ids: bool = False,
             groups_as_classes: bool = False) -> "Document":
        """Reads a file in any supported format (see from_data, also for groups_as_classes),
        or 3DHISTECH SlideViewer's annotations from an MRXS slide: path is its .mrxs file or
        its data folder, of which only the files holding annotations are read."""
        if os.path.isdir(path) or os.fspath(path).lower().endswith(".mrxs"):
            out, fmt = ctypes.c_void_p(), ctypes.c_char_p()
            _check(lib.wsiannotations_document_read_file(
                os.fsencode(path), None, _slide(slide),
                _flags(best_effort, reproducible_ids, groups_as_classes), ctypes.byref(out), ctypes.byref(fmt)))
            return cls(out.value, fmt.value.decode())
        with open(path, "rb") as f:
            return cls.from_data(f.read(), name=os.path.basename(path), slide=slide, best_effort=best_effort,
                                 reproducible_ids=reproducible_ids, groups_as_classes=groups_as_classes)

    @classmethod
    def from_slideviewer(cls, files: Dict[str, bytes], slide: Optional[Slide] = None,
                         reproducible_ids: bool = False) -> "Document":
        """SlideViewer's annotations from a slide's files in memory, by name: "Slidedat.ini",
        "Index.dat" and the data files slideviewer_data_files names (matched ignoring case)."""
        names = list(files)
        blobs = [bytes(files[n]) for n in names]
        n = len(names)
        c_names = (ctypes.c_char_p * n)(*[k.encode("utf-8") for k in names])
        c_data = (ctypes.c_char_p * n)(*blobs)
        c_sizes = (ctypes.c_size_t * n)(*[len(b) for b in blobs])
        out = ctypes.c_void_p()
        _check(lib.wsiannotations_document_read_slideviewer(
            c_names, c_data, c_sizes, n, _slide(slide), _flags(False, reproducible_ids), ctypes.byref(out)))
        return cls(out.value, "slideviewer")

    def to_json(self, pretty: bool = False) -> str:
        """The document as canonical JSON (model.md), the format that loses nothing; pretty
        indents it."""
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_document_write_json(
            self._h, _capi.WRITE_PRETTY if pretty else 0, ctypes.byref(out), ctypes.byref(size)))
        return _capi.take_string(out.value, size.value)

    def to_format(self, format: str, slide: Optional[Slide] = None, pretty: bool = True,
                  skip_negative: bool = False) -> tuple:
        """(text, drops): the document as "json", "geojson" (plain), "qupath" (QuPath GeoJSON), "histomicstk" (DSA),
        "aperio", "asap" or "ndpa" (which needs the slide's
        geometry: slide, or the document's slide block), and what that format couldn't hold,
        as a list of {"where", "what", "detail"}. ASAP and NDPA have no holes or exclusions:
        each hole is written as a polygon of its own and a negative feature as an ordinary one,
        or with skip_negative both are left out."""
        out, size, drops = ctypes.c_void_p(), ctypes.c_size_t(), ctypes.c_void_p()
        flags = (_capi.WRITE_PRETTY if pretty else 0) | (_capi.WRITE_SKIP_NEGATIVE if skip_negative else 0)
        _check(lib.wsiannotations_document_write(self._h, format.encode(), _slide(slide),
                                                 flags, ctypes.byref(out),
                                                 ctypes.byref(size), ctypes.byref(drops)))
        text = _capi.take_string(out.value, size.value)
        dropped = json.loads(_capi.take_string(drops.value, len(ctypes.string_at(drops.value))))
        return text, dropped

    def to_dicom(self, slide: Union[str, os.PathLike, bytes, None] = None) -> tuple:
        """(bytes, drops): the document as DICOM Microscopy Bulk Simple Annotations on the slide
        whose DICOM file (an instance of its full-resolution image: a path, or its bytes) is
        `slide`. Only the file's first 64 MB are read (its header; the pixel data isn't needed).
        A document read from DICOM may leave `slide` out and reuse what it kept."""
        data = b""
        if isinstance(slide, (bytes, bytearray)):
            data = bytes(slide)
        elif slide is not None:
            with open(slide, "rb") as f:
                data = f.read(64 << 20)
        out, size, drops = ctypes.c_void_p(), ctypes.c_size_t(), ctypes.c_void_p()
        _check(lib.wsiannotations_document_write_dicom(self._h, data if data else None, len(data), ctypes.byref(out),
                                                       ctypes.byref(size), ctypes.byref(drops)))
        payload = _capi.take_bytes(out.value, size.value)
        dropped = json.loads(_capi.take_string(drops.value, len(ctypes.string_at(drops.value))))
        return payload, dropped

    def to_coco(self, downsample: float = 1, tile_size: float = 0, tile_overlap: float = 0, label_by: str = "auto",
                labels: Optional[Sequence[str]] = None, region: Optional[Sequence[float]] = None,
                empty_tiles: bool = False, image_name: str = "slide.png", decimals: int = 2) -> tuple:
        """(text, drops): COCO JSON for training (formats.md, "COCO and masks"). An image per
        tile_size x tile_size tile (output pixels, tile_overlap between neighbors; 0: one image,
        the whole slide or region), at `downsample`; a category per label, by class ("auto": the
        class, else the layer's name; "class"; "layer"), ids in the order of `labels` when given
        (then features with other labels are left out); an annotation per area feature per tile,
        clipped to it, holes kept by cuts. `region` is (x, y, width, height) in level-0 pixels.
        Each image has its level-0 "x", "y" and "downsample", to cut it from the slide; each
        annotation its "feature_id"."""
        options = {"downsample": downsample, "tile_size": tile_size, "tile_overlap": tile_overlap,
                   "label_by": label_by, "empty_tiles": empty_tiles, "image_name": image_name, "decimals": decimals}
        if labels is not None:
            options["labels"] = list(labels)
        if region is not None:
            options["region"] = [float(v) for v in region]
        out, size, drops = ctypes.c_void_p(), ctypes.c_size_t(), ctypes.c_void_p()
        _check(lib.wsiannotations_document_write_coco(self._h, json.dumps(options).encode(), ctypes.byref(out),
                                                      ctypes.byref(size), ctypes.byref(drops)))
        text = _capi.take_string(out.value, size.value)
        dropped = json.loads(_capi.take_string(drops.value, len(ctypes.string_at(drops.value))))
        return text, dropped

    def _mask(self, png: bool, downsample, region, label_by, labels, line_width):
        options = {"downsample": downsample, "label_by": label_by, "line_width": line_width, "png": png}
        if labels is not None:
            options["labels"] = list(labels)
        if region is not None:
            options["region"] = [float(v) for v in region]
        out, size, info = ctypes.c_void_p(), ctypes.c_size_t(), ctypes.c_void_p()
        _check(lib.wsiannotations_document_mask(self._h, json.dumps(options).encode(), ctypes.byref(out),
                                                ctypes.byref(size), ctypes.byref(info)))
        data = _capi.take_bytes(out.value, size.value)
        meta = json.loads(_capi.take_string(info.value, len(ctypes.string_at(info.value))))
        return data, meta

    def to_mask(self, downsample: float = 1, region: Optional[Sequence[float]] = None, label_by: str = "auto",
                labels: Optional[Sequence[str]] = None, line_width: float = 0) -> "Mask":
        """A label mask (formats.md, "COCO and masks"): 0 background, then a value per label, by
        class ("auto": the class, else the layer's name; "class"; "layer"; "feature": one value
        per feature, an instance mask), in the order of `labels` when given (then features with
        other labels are left out). A pixel takes a feature's value when its center is inside it,
        holes excluded; later features paint over earlier ones. The whole slide (or `region`,
        (x, y, width, height) in level-0 pixels) at `downsample`; lines `line_width` output pixels
        wide, or left out when 0."""
        data, meta = self._mask(False, downsample, region, label_by, labels, line_width)
        return Mask(data, meta)

    def write_mask(self, path: Union[str, os.PathLike], downsample: float = 1,
                   region: Optional[Sequence[float]] = None, label_by: str = "auto",
                   labels: Optional[Sequence[str]] = None, line_width: float = 0) -> "Mask":
        """Writes to_mask's mask as a grayscale PNG (8-bit, or 16-bit past 255 labels) and returns
        it without its pixels (labels and drops)."""
        data, meta = self._mask(True, downsample, region, label_by, labels, line_width)
        with open(path, "wb") as f:
            f.write(data)
        return Mask(b"", meta)

    def write(self, path: Union[str, os.PathLike], format: Optional[str] = None, slide: Optional[Slide] = None,
              pretty: bool = True, dicom_slide: Union[str, os.PathLike, bytes, None] = None) -> list:
        """Writes the file, in the format its name says (.xml Aperio, .ndpa NDPA, .geojson GeoJSON,
        .dcm DICOM, else canonical JSON) unless `format` says (an ASAP file is .xml too: say
        format="asap"; a HistomicsTK file is .json: say format="histomicstk"; QuPath GeoJSON is
        .geojson too: say format="qupath"; COCO
        format="coco", with to_coco's defaults); DICOM needs
        `dicom_slide` (see to_dicom);
        returns what the format couldn't hold."""
        if format is None:
            name = os.fspath(path).lower()
            format = ("aperio" if name.endswith(".xml") else "ndpa" if name.endswith(".ndpa")
                      else "geojson" if name.endswith(".geojson") else "dicom" if name.endswith(".dcm") else "json")
        if format == "coco":  # to_coco's defaults
            text, drops = self.to_coco()
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(text + "\n")
            return drops
        if format == "dicom":  # binary; dicom_slide is the slide's DICOM file (see to_dicom)
            payload, drops = self.to_dicom(dicom_slide)
            with open(path, "wb") as f:
                f.write(payload)
            return drops
        text, drops = self.to_format(format, slide=slide, pretty=pretty)
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(text if text.endswith("\n") else text + "\n")
        return drops

    @property
    def issues(self) -> List[Issue]:
        """What the reader fixed, skipped or couldn't use, in the input's order; empty for a
        clean file. A read that returns a document read what it could, errors included."""
        out = []
        for i in range(lib.wsiannotations_document_issue_count(self._h)):
            sev = ctypes.c_int()
            code, message, path = ctypes.c_char_p(), ctypes.c_char_p(), ctypes.c_char_p()
            _check(lib.wsiannotations_document_issue(
                self._h, i, ctypes.byref(sev), ctypes.byref(code), ctypes.byref(message), ctypes.byref(path)))
            out.append(Issue("error" if sev.value else "warning", code.value.decode(), message.value.decode(),
                             path.value.decode()))
        return out

    @property
    def layers(self) -> List[Layer]:
        """The document's layers, in order. A GeoJSON file reads as one layer, named after it."""
        return [Layer(self, i) for i in range(lib.wsiannotations_document_layer_count(self._h))]

    def to_ragged_array(self, family: Optional[str] = None, layer: Optional[int] = None) -> tuple:
        """The features' geometries as (geometry_type, coords, offsets, index), without a call
        per feature: to_ragged_array's arrays (shapely.from_ragged_array takes the first three),
        and index, each geometry's feature, counted over [f for l in doc.layers for f in
        l.features] (or the one layer's features, with layer). A document often has points,
        lines and polygons: family ("points", "lines" or "polygons") takes one of them. Needs
        numpy."""
        out = ctypes.c_void_p()
        which = ctypes.c_size_t(-1).value if layer is None else layer
        _check(lib.wsiannotations_ragged_from_document(self._h, which, _family(family), ctypes.byref(out)))
        return _take_ragged(out.value)

    @property
    def units(self) -> Units:
        """µm units from the document's slide block (mppX, mppY); an error when it has none."""
        u = _capi.units_t()
        _check(lib.wsiannotations_document_units(self._h, ctypes.byref(u)))
        return Units(u.mpp_x, u.mpp_y)
