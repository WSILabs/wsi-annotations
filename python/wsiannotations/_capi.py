"""ctypes declarations for libwsiannotations (capi/include/wsiannotations.h).

The library is found, in order: the WSIANNOTATIONS_LIBRARY environment variable (a path
to the file), then next to this module (where the wheel puts it).
"""

import ctypes
import os
import sys
from pathlib import Path

if sys.platform == "win32":
    _NAME = "libwsiannotations.dll"
elif sys.platform == "darwin":
    _NAME = "libwsiannotations.dylib"
else:
    _NAME = "libwsiannotations.so"


def _load():
    override = os.environ.get("WSIANNOTATIONS_LIBRARY")
    path = Path(override) if override else Path(__file__).with_name(_NAME)
    if not path.exists():
        raise ImportError(
            f"libwsiannotations not found at {path}; install the wheel, or set "
            "WSIANNOTATIONS_LIBRARY to the library built from this repo"
        )
    return ctypes.CDLL(str(path))


lib = _load()

c_char_pp = ctypes.POINTER(ctypes.c_char_p)
c_void_pp = ctypes.POINTER(ctypes.c_void_p)
c_size_p = ctypes.POINTER(ctypes.c_size_t)
c_int_p = ctypes.POINTER(ctypes.c_int)
c_double_p = ctypes.POINTER(ctypes.c_double)

# Returned strings that the caller frees come back as c_void_p, so ctypes doesn't copy
# and lose the pointer.
_SIGNATURES = {
    "wsiannotations_version": (ctypes.c_char_p, []),
    "wsiannotations_spec_version": (ctypes.c_char_p, []),
    "wsiannotations_last_error": (ctypes.c_char_p, []),
    "wsiannotations_free": (None, [ctypes.c_void_p]),
    "wsiannotations_document_read_json": (
        ctypes.c_int, [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_int, c_void_pp]),
    "wsiannotations_document_write_json": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_int, c_void_pp, c_size_p]),
    "wsiannotations_document_write": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, c_void_pp, c_size_p, c_void_pp]),
    "wsiannotations_document_write_dicom": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, c_void_pp, c_size_p, c_void_pp]),
    "wsiannotations_document_write_coco": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_char_p, c_void_pp, c_size_p, c_void_pp]),
    "wsiannotations_document_mask": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_char_p, c_void_pp, c_size_p, c_void_pp]),
    "wsiannotations_document_read": (
        ctypes.c_int,
        [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, c_void_pp, c_char_pp]),
    "wsiannotations_document_read_file": (
        ctypes.c_int, [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, c_void_pp, c_char_pp]),
    "wsiannotations_slideviewer_data_files": (
        ctypes.c_int, [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t, c_void_pp]),
    "wsiannotations_document_read_slideviewer": (
        ctypes.c_int, [c_char_pp, c_char_pp, c_size_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int, c_void_pp]),
    "wsiannotations_document_free": (None, [ctypes.c_void_p]),
    "wsiannotations_document_issue_count": (ctypes.c_size_t, [ctypes.c_void_p]),
    "wsiannotations_document_issue": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_size_t, c_int_p, c_char_pp, c_char_pp, c_char_pp]),
    "wsiannotations_document_layer_count": (ctypes.c_size_t, [ctypes.c_void_p]),
    "wsiannotations_layer_feature_count": (ctypes.c_size_t, [ctypes.c_void_p, ctypes.c_size_t]),
    "wsiannotations_feature_id": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t, c_char_pp]),
    "wsiannotations_feature_properties_json": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t, c_void_pp, c_size_p]),
    "wsiannotations_feature_geometry": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_size_t, c_void_pp]),
    "wsiannotations_geometry_from_geojson": (ctypes.c_int, [ctypes.c_char_p, ctypes.c_size_t, c_void_pp]),
    "wsiannotations_geometry_to_geojson": (ctypes.c_int, [ctypes.c_void_p, c_void_pp, c_size_p]),
    "wsiannotations_geometry_free": (None, [ctypes.c_void_p]),
    "wsiannotations_geometry_area": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_double_p]),
    "wsiannotations_geometry_length": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_double_p]),
    "wsiannotations_document_units": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p]),
    "wsiannotations_union": (ctypes.c_int, [ctypes.POINTER(ctypes.c_void_p), ctypes.c_size_t, c_void_pp]),
    "wsiannotations_difference": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_intersection": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_symmetric_difference": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_offset": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_double, ctypes.c_int, ctypes.c_double, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_buffer": (
        ctypes.c_int,
        [ctypes.c_void_p, ctypes.c_double, ctypes.c_int, ctypes.c_int, ctypes.c_double, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_simplify": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_double, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_split": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p), ctypes.c_size_t, c_void_pp]),
    "wsiannotations_holds": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_double, ctypes.c_void_p, c_int_p]),
    "wsiannotations_distance": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, c_double_p]),
    "wsiannotations_nearest_points": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, c_double_p, c_double_p]),
    "wsiannotations_select": (
        ctypes.c_int,
        [ctypes.POINTER(ctypes.c_void_p), ctypes.c_size_t, ctypes.c_int, ctypes.c_void_p, ctypes.c_double,
         ctypes.c_void_p, c_size_p, c_size_p]),
    "wsiannotations_geometry_bounds": (ctypes.c_int, [ctypes.c_void_p, c_double_p]),
    "wsiannotations_envelope": (ctypes.c_int, [ctypes.c_void_p, c_void_pp]),
    "wsiannotations_clip_by_rect": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_double, ctypes.c_double, ctypes.c_double, ctypes.c_double, c_void_pp]),
    "wsiannotations_centroid": (ctypes.c_int, [ctypes.c_void_p, c_void_pp]),
    "wsiannotations_point_on_surface": (ctypes.c_int, [ctypes.c_void_p, c_void_pp]),
    "wsiannotations_maximum_inscribed_circle": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_double, c_double_p]),
    "wsiannotations_convex_hull": (ctypes.c_int, [ctypes.c_void_p, c_void_pp]),
    "wsiannotations_feret_diameter": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_double_p]),
    "wsiannotations_minimum_rotated_rectangle": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_void_pp, c_double_p]),
    "wsiannotations_minimum_width": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_double_p]),
    "wsiannotations_minimum_bounding_circle": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, c_double_p]),
    "wsiannotations_overlap": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, c_double_p]),
    "wsiannotations_hausdorff_distance": (
        ctypes.c_int, [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_double, ctypes.c_void_p, c_double_p]),
    "wsiannotations_concave_hull": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_double, c_void_pp]),
    "wsiannotations_is_valid": (ctypes.c_int, [ctypes.c_void_p, c_int_p, c_char_pp, c_double_p]),
    "wsiannotations_make_valid": (ctypes.c_int, [ctypes.c_void_p, c_void_pp]),
    "wsiannotations_fill_holes": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_double, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_remove_small_pieces": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_double, ctypes.c_void_p, c_void_pp]),
    "wsiannotations_geometry_from_wkb": (ctypes.c_int, [ctypes.c_char_p, ctypes.c_size_t, c_void_pp]),
    "wsiannotations_geometry_to_wkb": (ctypes.c_int, [ctypes.c_void_p, c_void_pp, c_size_p]),
    "wsiannotations_geometry_from_wkt": (ctypes.c_int, [ctypes.c_char_p, ctypes.c_size_t, c_void_pp]),
    "wsiannotations_geometry_to_wkt": (ctypes.c_int, [ctypes.c_void_p, c_void_pp, c_size_p]),
    "wsiannotations_ragged_from_geometries": (ctypes.c_int, [ctypes.POINTER(ctypes.c_void_p), ctypes.c_size_t,
                                                             ctypes.c_int, c_void_pp]),
    "wsiannotations_ragged_from_document": (ctypes.c_int, [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int, c_void_pp]),
    "wsiannotations_ragged_info": (None, [ctypes.c_void_p, ctypes.POINTER(ctypes.c_int), c_size_p, c_size_p, c_size_p]),
    "wsiannotations_ragged_coords": (ctypes.c_void_p, [ctypes.c_void_p]),
    "wsiannotations_ragged_offsets": (ctypes.c_void_p, [ctypes.c_void_p, ctypes.c_size_t, c_size_p]),
    "wsiannotations_ragged_index": (ctypes.c_void_p, [ctypes.c_void_p]),
    "wsiannotations_ragged_free": (None, [ctypes.c_void_p]),
    "wsiannotations_geometries_from_ragged": (ctypes.c_int, [ctypes.c_int, ctypes.c_void_p, ctypes.c_size_t,
                                                             ctypes.POINTER(ctypes.c_void_p), c_size_p, ctypes.c_size_t,
                                                             c_void_pp, c_size_p]),
    "wsiannotations_affine_transform": (ctypes.c_int, [ctypes.c_void_p, c_double_p, c_void_pp]),
    "wsiannotations_select_points": (
        ctypes.c_int,
        [c_double_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_void_p, ctypes.c_double, ctypes.c_void_p, c_size_p,
         c_size_p]),
}


class slide_t(ctypes.Structure):
    _fields_ = [("width", ctypes.c_double), ("height", ctypes.c_double), ("mpp_x", ctypes.c_double),
                ("mpp_y", ctypes.c_double), ("offset_x_nm", ctypes.c_double), ("offset_y_nm", ctypes.c_double)]


class units_t(ctypes.Structure):
    _fields_ = [("mpp_x", ctypes.c_double), ("mpp_y", ctypes.c_double)]


JOINS = {"round": 0, "miter": 1, "square": 2, "bevel": 3}
PREDICATES = {"intersects": 0, "disjoint": 1, "touches": 2, "within": 3, "covered_by": 4, "contains": 5,
              "covers": 6, "equals": 7, "dwithin": 8}
ENDS = {"round": 0, "flat": 1, "square": 2}

for _name, (_res, _args) in _SIGNATURES.items():
    _f = getattr(lib, _name)
    _f.restype = _res
    _f.argtypes = _args

READ_BEST_EFFORT = 1
READ_REPRODUCIBLE_IDS = 2
READ_GROUPS_AS_CLASSES = 4
WRITE_PRETTY = 1
WRITE_SKIP_NEGATIVE = 2


def take_bytes(ptr, size):
    """Copies a library-owned buffer into bytes and frees it."""
    try:
        return ctypes.string_at(ptr, size)
    finally:
        lib.wsiannotations_free(ptr)


def take_string(ptr, size):
    """Copies a library-owned buffer into a str and frees it."""
    try:
        return ctypes.string_at(ptr, size).decode("utf-8")
    finally:
        lib.wsiannotations_free(ptr)
