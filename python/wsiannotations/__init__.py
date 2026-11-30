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

Coordinates are level-0 pixels of the slide, y down.
"""

import ctypes
import json
import os
from typing import Any, Iterable, List, NamedTuple, Optional, Union

from . import _capi
from ._capi import lib

__all__ = ["Document", "Layer", "Feature", "Geometry", "Issue", "WsiAnnotationsError", "union",
           "__version__", "spec_version"]

__version__ = lib.wsiannotations_version().decode()
spec_version = lib.wsiannotations_spec_version().decode()

_STATUS = {1: "invalid argument", 2: "parse error", 3: "unsupported version", 4: "geometry error", 99: "internal error"}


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

    def to_geojson(self) -> str:
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_geometry_to_geojson(self._h, ctypes.byref(out), ctypes.byref(size)))
        return _capi.take_string(out.value, size.value)

    @property
    def __geo_interface__(self) -> dict:
        return json.loads(self.to_geojson())

    @property
    def type(self) -> str:
        return self.__geo_interface__["type"]

    @property
    def is_area(self) -> bool:
        return self.type in ("Polygon", "MultiPolygon")

    @property
    def area(self) -> float:
        """Square level-0 pixels: outer rings minus holes; 0 for points and lines."""
        return lib.wsiannotations_geometry_area(self._h)

    def __repr__(self) -> str:
        return f"<Geometry {self.type}>"


def _plain(obj):
    """Tuples (shapely's __geo_interface__) to lists, for json.dumps."""
    if isinstance(obj, dict):
        return {k: _plain(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [_plain(v) for v in obj]
    return obj


def union(geometries: Iterable[Any]) -> Geometry:
    """The union of polygons and multipolygons: Geometry objects, GeoJSON dicts or text, or
    anything with __geo_interface__. A Polygon, or a MultiPolygon for several pieces or none."""
    owned = [g if isinstance(g, Geometry) else Geometry.from_geojson(g) for g in geometries]
    arr = (ctypes.c_void_p * len(owned))(*[g._h for g in owned])
    out = ctypes.c_void_p()
    _check(lib.wsiannotations_union(arr, len(owned), ctypes.byref(out)))
    return Geometry(out.value)


class Feature:
    """A feature of a document (a view: the document holds the data)."""

    __slots__ = ("_doc", "_layer", "_index")

    def __init__(self, doc: "Document", layer: int, index: int):
        self._doc, self._layer, self._index = doc, layer, index

    @property
    def id(self) -> str:
        out = ctypes.c_char_p()
        _check(lib.wsiannotations_feature_id(self._doc._h, self._layer, self._index, ctypes.byref(out)))
        return out.value.decode("utf-8")

    @property
    def properties(self) -> dict:
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_feature_properties_json(
            self._doc._h, self._layer, self._index, ctypes.byref(out), ctypes.byref(size)))
        return json.loads(_capi.take_string(out.value, size.value))

    @property
    def geometry(self) -> Geometry:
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
        n = lib.wsiannotations_layer_feature_count(self._doc._h, self._index)
        return [Feature(self._doc, self._index, i) for i in range(n)]

    def __len__(self) -> int:
        return lib.wsiannotations_layer_feature_count(self._doc._h, self._index)


class Document:
    """An annotation document in the canonical model (model.md)."""

    __slots__ = ("_h",)

    def __init__(self, handle: int):
        self._h = handle

    def __del__(self):
        h, self._h = getattr(self, "_h", None), None
        if h:
            lib.wsiannotations_document_free(h)

    @classmethod
    def from_json(cls, data: Union[str, bytes], name: Optional[str] = None, best_effort: bool = False) -> "Document":
        """Reads canonical JSON, or GeoJSON (a FeatureCollection, a Feature or a bare array of
        features, put in one layer called `name`). best_effort reads a newer major version."""
        raw = data.encode("utf-8") if isinstance(data, str) else bytes(data)
        out = ctypes.c_void_p()
        flags = _capi.READ_BEST_EFFORT if best_effort else 0
        _check(lib.wsiannotations_document_read_json(
            raw, len(raw), name.encode("utf-8") if name else None, flags, ctypes.byref(out)))
        return cls(out.value)

    @classmethod
    def read(cls, path: Union[str, os.PathLike], best_effort: bool = False) -> "Document":
        with open(path, "rb") as f:
            return cls.from_json(f.read(), name=os.path.basename(path), best_effort=best_effort)

    def to_json(self, pretty: bool = False) -> str:
        out, size = ctypes.c_void_p(), ctypes.c_size_t()
        _check(lib.wsiannotations_document_write_json(
            self._h, _capi.WRITE_PRETTY if pretty else 0, ctypes.byref(out), ctypes.byref(size)))
        return _capi.take_string(out.value, size.value)

    def write(self, path: Union[str, os.PathLike], pretty: bool = True) -> None:
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(self.to_json(pretty=pretty))
            f.write("\n")

    @property
    def issues(self) -> List[Issue]:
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
        return [Layer(self, i) for i in range(lib.wsiannotations_document_layer_count(self._h))]
