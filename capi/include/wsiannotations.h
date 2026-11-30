/* libwsiannotations: the C API of the wsi-annotations library.
 *
 * Conventions:
 * - Functions return a wsiannotations_status; WSIANNOTATIONS_OK is 0. On failure,
 *   wsiannotations_last_error() describes it (per thread, valid until the next call).
 * - Objects are opaque handles, freed with their own _free function. Strings and buffers
 *   the library returns are freed with wsiannotations_free().
 * - Text is UTF-8. Coordinates are level-0 pixels of the slide, y down.
 */
#ifndef WSIANNOTATIONS_H
#define WSIANNOTATIONS_H

#include <stddef.h>

#if defined(_WIN32)
#  if defined(WSIANNOTATIONS_BUILDING)
#    define WSIANNOTATIONS_API __declspec(dllexport)
#  elif defined(WSIANNOTATIONS_STATIC)
#    define WSIANNOTATIONS_API
#  else
#    define WSIANNOTATIONS_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__)
#  define WSIANNOTATIONS_API __attribute__((visibility("default")))
#else
#  define WSIANNOTATIONS_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum wsiannotations_status {
    WSIANNOTATIONS_OK = 0,
    WSIANNOTATIONS_ERROR_INVALID_ARGUMENT = 1, /* a null pointer, an index out of range, ... */
    WSIANNOTATIONS_ERROR_PARSE = 2,            /* not JSON, or nothing the model can read */
    WSIANNOTATIONS_ERROR_UNSUPPORTED_VERSION = 3, /* a newer major spec version */
    WSIANNOTATIONS_ERROR_GEOMETRY = 4,         /* geometry the operation can't take */
    WSIANNOTATIONS_ERROR_INTERNAL = 99
} wsiannotations_status;

typedef enum wsiannotations_severity {
    WSIANNOTATIONS_WARNING = 0,
    WSIANNOTATIONS_ERROR = 1
} wsiannotations_severity;

typedef struct wsiannotations_document wsiannotations_document;
typedef struct wsiannotations_geometry wsiannotations_geometry;

/* What distances and measurements are in. Operations take a pointer: NULL means level-0
 * pixels; otherwise µm, with the slide's µm per pixel (both positive). With non-square
 * pixels µm operations work in µm space: a 200 µm buffer is round in µm. */
typedef struct wsiannotations_units {
    double mpp_x;
    double mpp_y;
} wsiannotations_units;

/* How offset outlines turn corners. */
typedef enum wsiannotations_join {
    WSIANNOTATIONS_JOIN_ROUND = 0,
    WSIANNOTATIONS_JOIN_MITER = 1,
    WSIANNOTATIONS_JOIN_SQUARE = 2,
    WSIANNOTATIONS_JOIN_BEVEL = 3
} wsiannotations_join;

/* How a buffered line ends: round caps, flat at its ends, or flat but extended past them
 * by the distance. */
typedef enum wsiannotations_end {
    WSIANNOTATIONS_END_ROUND = 0,
    WSIANNOTATIONS_END_FLAT = 1,
    WSIANNOTATIONS_END_SQUARE = 2
} wsiannotations_end;

/* ---- library ---- */

/* The library's version, e.g. "0.1.0". */
WSIANNOTATIONS_API const char* wsiannotations_version(void);
/* The spec version documents are written in, e.g. "1.0". */
WSIANNOTATIONS_API const char* wsiannotations_spec_version(void);
/* What the last failed call on this thread was about. Never null. */
WSIANNOTATIONS_API const char* wsiannotations_last_error(void);
/* Frees a string or buffer the library returned. Null is allowed. */
WSIANNOTATIONS_API void wsiannotations_free(void* p);

/* ---- documents ---- */

/* Flags for wsiannotations_document_read_json. */
#define WSIANNOTATIONS_READ_BEST_EFFORT 1 /* read a newer major version best effort */

/* Reads a canonical document, or plain/QuPath GeoJSON (a FeatureCollection, a Feature or
 * a bare array of features, put in one layer called `name`; null means "Annotations").
 * Small problems are fixed or skipped and listed as issues (see below). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_read_json(
    const char* data, size_t size, const char* name, int flags, wsiannotations_document** out);

/* Flags for wsiannotations_document_write_json. */
#define WSIANNOTATIONS_WRITE_PRETTY 1

/* Writes the document as canonical JSON (spec 1.0). *out is NUL-terminated; *size (if
 * not null) excludes the NUL. Free *out with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_write_json(
    const wsiannotations_document* doc, int flags, char** out, size_t* size);

WSIANNOTATIONS_API void wsiannotations_document_free(wsiannotations_document* doc);

/* What the reader fixed, skipped or couldn't use. The strings belong to the document. */
WSIANNOTATIONS_API size_t wsiannotations_document_issue_count(const wsiannotations_document* doc);
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_issue(
    const wsiannotations_document* doc, size_t index, wsiannotations_severity* severity,
    const char** code, const char** message, const char** path);

/* The µm per pixel in the document's slide block, for the operations' units. An error when
 * the block or either value is missing (the slide itself, when at hand, is better: it wins
 * over the block). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_units(
    const wsiannotations_document* doc, wsiannotations_units* out);

WSIANNOTATIONS_API size_t wsiannotations_document_layer_count(const wsiannotations_document* doc);
/* The layer's features; 0 when the index is out of range. */
WSIANNOTATIONS_API size_t wsiannotations_layer_feature_count(const wsiannotations_document* doc, size_t layer);
/* The feature's id; the string belongs to the document. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_feature_id(
    const wsiannotations_document* doc, size_t layer, size_t feature, const char** id);
/* The feature's properties as a JSON object. Free *out with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_feature_properties_json(
    const wsiannotations_document* doc, size_t layer, size_t feature, char** out, size_t* size);
/* A copy of the feature's geometry. Free it with wsiannotations_geometry_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_feature_geometry(
    const wsiannotations_document* doc, size_t layer, size_t feature, wsiannotations_geometry** out);

/* ---- geometry ---- */

/* A geometry from a GeoJSON geometry object (Point ... MultiPolygon). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_from_geojson(
    const char* data, size_t size, wsiannotations_geometry** out);
/* The geometry as a GeoJSON geometry object. Free *out with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_to_geojson(
    const wsiannotations_geometry* g, char** out, size_t* size);
WSIANNOTATIONS_API void wsiannotations_geometry_free(wsiannotations_geometry* g);

/* Area: outer rings minus holes; 0 for points and lines. In square pixels, or µm² with
 * units. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_area(
    const wsiannotations_geometry* g, const wsiannotations_units* units, double* out);
/* Length of lines, or the perimeter (every ring) of polygons; 0 for points. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_length(
    const wsiannotations_geometry* g, const wsiannotations_units* units, double* out);

/* ---- operations ----
 * Booleans, offset and split take polygons and multipolygons ("areas"); buffer takes lines
 * and multilines; simplify takes either. The wrong kind is WSIANNOTATIONS_ERROR_GEOMETRY.
 * Area results are a Polygon, or a MultiPolygon when there are several pieces or none.
 * Each polygon is read even-odd on its own, so ring orientation doesn't matter. */

/* The union of polygons and multipolygons (NonZero; each polygon read even-odd on its
 * own, so ring orientation doesn't matter). The result is a Polygon, or a MultiPolygon
 * when there are several pieces or none. Points and lines are an error. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_union(
    const wsiannotations_geometry* const* inputs, size_t count, wsiannotations_geometry** out);


/* a minus b; what a and b share; what's in exactly one of them. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_difference(
    const wsiannotations_geometry* a, const wsiannotations_geometry* b, wsiannotations_geometry** out);
WSIANNOTATIONS_API wsiannotations_status wsiannotations_intersection(
    const wsiannotations_geometry* a, const wsiannotations_geometry* b, wsiannotations_geometry** out);
WSIANNOTATIONS_API wsiannotations_status wsiannotations_symmetric_difference(
    const wsiannotations_geometry* a, const wsiannotations_geometry* b, wsiannotations_geometry** out);

/* Grows (distance > 0) or shrinks (< 0) areas, merged first. miter_limit (Miter joins:
 * how far a spike may reach, in distances) is usually 2. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_offset(
    const wsiannotations_geometry* areas, double distance, wsiannotations_join join, double miter_limit,
    const wsiannotations_units* units, wsiannotations_geometry** out);

/* The area within `distance` of lines, on both sides. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_buffer(
    const wsiannotations_geometry* lines, double distance, wsiannotations_join join, wsiannotations_end end,
    double miter_limit, const wsiannotations_units* units, wsiannotations_geometry** out);

/* Fewer vertices, each within `tolerance` of the original; areas stay valid. Paths of fewer
 * than 4 points are left as they are (as Clipper2). The result has the input's type. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_simplify(
    const wsiannotations_geometry* g, double tolerance, const wsiannotations_units* units,
    wsiannotations_geometry** out);

/* Cuts areas along lines (each a LineString or MultiLineString), as openscope-qt does: the
 * lines are buffered by a hair (0.05 px) and subtracted. The cut reaches a hair past the
 * lines' ends, so a line drawn exactly to a boundary still cuts through it. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_split(
    const wsiannotations_geometry* areas, const wsiannotations_geometry* const* lines, size_t count,
    wsiannotations_geometry** out);

#ifdef __cplusplus
}
#endif

#endif /* WSIANNOTATIONS_H */
