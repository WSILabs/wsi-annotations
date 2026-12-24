/* libwsiannotations: the C API of the wsiannotations library.
 *
 * Conventions:
 * - Enums are 32-bit (each has a *_FORCE_32BIT_ value, never valid as an argument), so any
 *   int a caller passes is a value the library can check and refuse.
 * - Functions return a wsiannotations_status; WSIANNOTATIONS_OK is 0. On failure,
 *   wsiannotations_last_error() describes it (per thread, valid until the next call).
 * - Objects are opaque handles, freed with their own _free function. Strings and buffers
 *   the library returns are freed with wsiannotations_free().
 * - Text is UTF-8. Coordinates are level-0 pixels of the slide, y down.
 */
#ifndef WSIANNOTATIONS_H
#define WSIANNOTATIONS_H

#include <stddef.h>
#include <stdint.h>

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
    WSIANNOTATIONS_ERROR_NEEDS_SLIDE = 5,      /* the format needs the slide's geometry (NDPA) */
    WSIANNOTATIONS_ERROR_FILE = 6,             /* a file, or a file a slide needs, can't be read */
    WSIANNOTATIONS_ERROR_INTERNAL = 99,
    WSIANNOTATIONS_STATUS_FORCE_32BIT_ = 0x7FFFFFFF
} wsiannotations_status;

typedef enum wsiannotations_severity {
    WSIANNOTATIONS_WARNING = 0,
    WSIANNOTATIONS_ERROR = 1,
    WSIANNOTATIONS_SEVERITY_FORCE_32BIT_ = 0x7FFFFFFF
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
    WSIANNOTATIONS_JOIN_BEVEL = 3,
    WSIANNOTATIONS_JOIN_FORCE_32BIT_ = 0x7FFFFFFF
} wsiannotations_join;

/* Spatial predicates, with shapely's (OGC) meanings: "a <predicate> b". A point on an
 * area's boundary intersects and touches it, and is covered by it, but isn't within it. */
typedef enum wsiannotations_predicate {
    WSIANNOTATIONS_INTERSECTS = 0,
    WSIANNOTATIONS_DISJOINT = 1,
    WSIANNOTATIONS_TOUCHES = 2,    /* they meet only on their boundaries */
    WSIANNOTATIONS_WITHIN = 3,     /* a is inside b (not just on its boundary) */
    WSIANNOTATIONS_COVERED_BY = 4, /* no part of a is outside b */
    WSIANNOTATIONS_CONTAINS = 5,
    WSIANNOTATIONS_COVERS = 6,
    WSIANNOTATIONS_EQUALS = 7,     /* the same point set */
    WSIANNOTATIONS_DWITHIN = 8,    /* within a distance of each other */
    WSIANNOTATIONS_PREDICATE_FORCE_32BIT_ = 0x7FFFFFFF
} wsiannotations_predicate;

/* How a buffered line ends: round caps, flat at its ends, or flat but extended past them
 * by the distance. */
typedef enum wsiannotations_end {
    WSIANNOTATIONS_END_ROUND = 0,
    WSIANNOTATIONS_END_FLAT = 1,
    WSIANNOTATIONS_END_SQUARE = 2,
    WSIANNOTATIONS_END_FORCE_32BIT_ = 0x7FFFFFFF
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
#define WSIANNOTATIONS_READ_REPRODUCIBLE_IDS 2 /* generated ids count from 0, not the clock (tests) */
/* Aperio and HALO layers and ASAP groups are classes too: each named group a class of its
 * name (no color), given to its features that have none (formats.md, "Groups as classes").
 * Other formats ignore it. For wsiannotations_document_read, _read_file and
 * _read_slideviewer. */
#define WSIANNOTATIONS_READ_GROUPS_AS_CLASSES 4

/* Reads a canonical document, or plain/QuPath GeoJSON (a FeatureCollection, a Feature or
 * a bare array of features, put in one layer called `name`; null means "Annotations").
 * Small problems are fixed or skipped and listed as issues (see below). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_read_json(
    const char* data, size_t size, const char* name, int flags, wsiannotations_document** out);

/* A slide's geometry, from the slide itself (opentile-go can fill it in): what formats in
 * physical units need (NDPA: all six), and what wins over a file's own values. A field
 * that's NaN is unknown. */
typedef struct wsiannotations_slide {
    double width, height;          /* level-0 size in px */
    double mpp_x, mpp_y;           /* µm per level-0 px */
    double offset_x_nm, offset_y_nm; /* Hamamatsu: the image center's offset from the slide center */
} wsiannotations_slide;

/* Reads any supported format, detected from its content: canonical JSON or GeoJSON (plain or
 * QuPath's), Aperio, HALO, ASAP or BioImagene XML, HistomicsTK JSON, Hamamatsu NDPA, DICOM
 * bulk annotations or 3DHISTECH SlideMaster XML. slide may be null (NDPA can't be read
 * without it). name names the layer for GeoJSON input, as in
 * wsiannotations_document_read_json. *format (if not null) gets its name, as formatName:
 * "json", "geojson", "qupath", "aperio", ...; static. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_read(
    const char* data, size_t size, const char* name, const wsiannotations_slide* slide, int flags,
    wsiannotations_document** out, const char** format);

/* The same from a file (path in UTF-8), or 3DHISTECH SlideViewer's annotations from an MRXS
 * slide: path is its .mrxs file or its data folder, and only Slidedat.ini, Index.dat and the
 * data files holding annotations are read (*format "slideviewer"). A file that can't be
 * read is WSIANNOTATIONS_ERROR_FILE. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_read_file(
    const char* path, const char* name, const wsiannotations_slide* slide, int flags,
    wsiannotations_document** out, const char** format);

/* SlideViewer's annotations from a slide's files in memory (a browser, an archive). First
 * the data files to load: *out gets a JSON array of their names, as Slidedat.ini names them,
 * from the slide's Slidedat.ini and Index.dat; free it with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_slideviewer_data_files(
    const char* ini, size_t ini_size, const char* index, size_t index_size, char** out);

/* Then the document, from count files: names[i] ("Slidedat.ini", "Index.dat" and those data
 * files; matched ignoring case) and their bytes, data[i] of sizes[i]. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_read_slideviewer(
    const char* const* names, const char* const* data, const size_t* sizes, size_t count,
    const wsiannotations_slide* slide, int flags, wsiannotations_document** out);

/* Flags for wsiannotations_document_write_json and wsiannotations_document_write. */
#define WSIANNOTATIONS_WRITE_PRETTY 1
/* For "asap" and "ndpa", which have no holes or exclusions: leave holes and negative
 * features out, rather than writing each as a polygon of its own (reported either way). */
#define WSIANNOTATIONS_WRITE_SKIP_NEGATIVE 2

/* Writes the document as canonical JSON (spec 1.0). *out is NUL-terminated; *size (if
 * not null) excludes the NUL. Free *out with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_write_json(
    const wsiannotations_document* doc, int flags, char** out, size_t* size);

WSIANNOTATIONS_API void wsiannotations_document_free(wsiannotations_document* doc);

/* Writes the document in a format: "json" (canonical; flags as write_json), "geojson" (plain
 * GeoJSON; flags as write_json), "qupath" (QuPath GeoJSON; flags as write_json), "histomicstk" (DSA), "aperio", "asap" or "ndpa" (which needs the
 * slide's geometry: slide, or else the document's slide block). For "asap" and "ndpa",
 * WSIANNOTATIONS_WRITE_SKIP_NEGATIVE leaves holes and negative features out.
 * *drops (if not null) gets a JSON array of what the format couldn't hold, each
 * {"where", "what", "detail"} (always "[]" for json). Free *out and *drops with
 * wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_write(
    const wsiannotations_document* doc, const char* format, const wsiannotations_slide* slide, int flags, char** out,
    size_t* size, char** drops);

/* Writes the document as DICOM Microscopy Bulk Simple Annotations: *out gets the file's
 * bytes (*size of them). slide is the slide's DICOM file, an instance of its full-resolution
 * image (its first megabytes will do: the pixel data isn't read), whose study and patient the
 * annotations join; it may be null for a document read from DICOM, which reuses what it kept
 * (else WSIANNOTATIONS_ERROR_NEEDS_SLIDE). *drops as wsiannotations_document_write. Free *out
 * and *drops with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_write_dicom(
    const wsiannotations_document* doc, const char* slide, size_t slide_size, char** out, size_t* size, char** drops);

/* Writes the document as COCO JSON for machine learning (formats.md, "COCO and masks").
 * options is a JSON object or null for the defaults: "label_by" ("auto", "class" or
 * "layer"), "labels" (a list of names: category ids in that order), "downsample", "region"
 * ([x, y, width, height], level-0 px), "tile_size" and "tile_overlap" (output px; 0: one
 * image), "empty_tiles", "image_name", "decimals". *drops as wsiannotations_document_write.
 * Free *out and *drops with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_write_coco(
    const wsiannotations_document* doc, const char* options, char** out, size_t* size, char** drops);

/* A label mask of the document (formats.md, "COCO and masks"): *out gets its pixels, row by
 * row, little-endian when wider than a byte, or a PNG file when options has "png": true.
 * options is a JSON object or null: "label_by" ("auto", "class", "layer" or "feature"),
 * "labels", "downsample", "region", "line_width" (output px; 0 leaves lines out), "png".
 * *info gets {"width", "height", "bytes_per_pixel", "labels", "drops"}, labels naming
 * values 1, 2, ... Free *out and *info with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_document_mask(
    const wsiannotations_document* doc, const char* options, unsigned char** out, size_t* size, char** info);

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
/* A geometry from well-known binary (WKB): either byte order, ISO or PostGIS types; Z and M
 * values are dropped. What the model can't hold (a GeometryCollection, an empty point) is
 * WSIANNOTATIONS_ERROR_PARSE. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_from_wkb(
    const unsigned char* data, size_t size, wsiannotations_geometry** out);
/* The geometry as WKB: little-endian, ISO, 2D. Free *out with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_to_wkb(
    const wsiannotations_geometry* g, unsigned char** out, size_t* size);
/* A geometry from well-known text (WKT): any case; Z, M and PostGIS's SRID=n; prefix are
 * dropped. What the model can't hold (a GeometryCollection, an empty point) is
 * WSIANNOTATIONS_ERROR_PARSE. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_from_wkt(
    const char* data, size_t size, wsiannotations_geometry** out);
/* The geometry as WKT, shapely's form, 2D. Free *out with wsiannotations_free. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_to_wkt(
    const wsiannotations_geometry* g, char** out, size_t* size);

/* Ragged arrays: many geometries of one family as one coordinate array and offset arrays
 * (shapely's to_ragged_array, GeoArrow's layout). type is shapely's GeometryType: 0 Point,
 * 1 LineString, 3 Polygon, 4 MultiPoint, 5 MultiLineString, 6 MultiPolygon; the Multi type
 * when any geometry is one. family: 0 any (the one every geometry is in; more than one is
 * WSIANNOTATIONS_ERROR_INVALID_ARGUMENT), 1 points, 2 lines, 3 polygons (the others are left
 * out). Read the arrays with the accessors below, then free with wsiannotations_ragged_free. */
typedef struct wsiannotations_ragged wsiannotations_ragged;
WSIANNOTATIONS_API wsiannotations_status wsiannotations_ragged_from_geometries(
    const wsiannotations_geometry* const* geometries, size_t count, int family, wsiannotations_ragged** out);
/* A document's features' geometries: one layer's, or every layer's in order (layer =
 * (size_t)-1). The index counts features in that order. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_ragged_from_document(
    const wsiannotations_document* doc, size_t layer, int family, wsiannotations_ragged** out);
/* The type, and the arrays' lengths: point_count x, y pairs, offset_arrays offset arrays
 * (0 to 3), geometry_count geometries (and index entries). */
WSIANNOTATIONS_API void wsiannotations_ragged_info(const wsiannotations_ragged* r, int* type, size_t* point_count,
                                                   size_t* offset_arrays, size_t* geometry_count);
WSIANNOTATIONS_API const double* wsiannotations_ragged_coords(const wsiannotations_ragged* r);
/* Offset array i (0 indexes the coordinates), and its length. */
WSIANNOTATIONS_API const int64_t* wsiannotations_ragged_offsets(const wsiannotations_ragged* r, size_t i, size_t* size);
/* Each geometry's position among the geometries (or features) given. */
WSIANNOTATIONS_API const int64_t* wsiannotations_ragged_index(const wsiannotations_ragged* r);
WSIANNOTATIONS_API void wsiannotations_ragged_free(wsiannotations_ragged* r);
/* Geometries back from ragged arrays: coords[2 * point_count]; offsets[k] of
 * offset_sizes[k] entries, k < offset_arrays. *out is a malloc'd array of *count geometries:
 * free each with wsiannotations_geometry_free and the array with wsiannotations_free. Offsets
 * that don't fit, and what GeoJSON wouldn't load (an empty point), are
 * WSIANNOTATIONS_ERROR_INVALID_ARGUMENT. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometries_from_ragged(
    int type, const double* coords, size_t point_count, const int64_t* const* offsets, const size_t* offset_sizes,
    size_t offset_arrays, wsiannotations_geometry*** out, size_t* count);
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

/* Areas with their holes filled: those of at most max_area (square pixels, or µm² with
 * units; INFINITY for all of them). A part that sat in a filled hole merges into what
 * surrounds it. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_fill_holes(
    const wsiannotations_geometry* g, double max_area, const wsiannotations_units* units,
    wsiannotations_geometry** out);

/* Areas without their parts smaller than min_area (holes subtracted; square pixels, or µm²
 * with units). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_remove_small_pieces(
    const wsiannotations_geometry* g, double min_area, const wsiannotations_units* units,
    wsiannotations_geometry** out);

/* Cuts areas along lines (each a LineString or MultiLineString), as openscope does: the
 * lines are buffered by a hair (0.05 px) and subtracted. The cut reaches a hair past the
 * lines' ends, so a line drawn exactly to a boundary still cuts through it. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_split(
    const wsiannotations_geometry* areas, const wsiannotations_geometry* const* lines, size_t count,
    wsiannotations_geometry** out);


/* ---- predicates and distance ----
 * Any geometry types. Decided on the same 1/256 px grid as the operations. */

/* Whether "a <predicate> b" holds: *out is 1 or 0. distance and units are for
 * WSIANNOTATIONS_DWITHIN, and ignored otherwise. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_holds(
    const wsiannotations_geometry* a, wsiannotations_predicate predicate, const wsiannotations_geometry* b,
    double distance, const wsiannotations_units* units, int* out);

/* The shortest distance between a and b; 0 when they intersect. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_distance(
    const wsiannotations_geometry* a, const wsiannotations_geometry* b, const wsiannotations_units* units,
    double* out);

/* The closest pair of points, one on a and one on b, as out[4] = {ax, ay, bx, by} in pixels
 * (shapely's nearest_points; the segment between them is shortest_line). *distance (if not
 * null) is their distance, in units. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_nearest_points(
    const wsiannotations_geometry* a, const wsiannotations_geometry* b, const wsiannotations_units* units,
    double out[4], double* distance);

/* The indices of the items for which "item <predicate> region" holds (the items within the
 * region, the items within a distance of it, ...), in order. indices must have room for
 * count; *selected is how many were written. The region is prepared once, so many items
 * are fast. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_select(
    const wsiannotations_geometry* const* items, size_t count, wsiannotations_predicate predicate,
    const wsiannotations_geometry* region, double distance, const wsiannotations_units* units, size_t* indices,
    size_t* selected);

/* The same for points given as xy[2 * count] = {x0, y0, x1, y1, ...}: detections and cells,
 * without making a geometry for each. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_select_points(
    const double* xy, size_t count, wsiannotations_predicate predicate, const wsiannotations_geometry* region,
    double distance, const wsiannotations_units* units, size_t* indices, size_t* selected);


/* ---- bounds, clipping to a rectangle, representative points ---- */

/* The bounding box: out[4] = {x0, y0, x1, y1}. An error for an empty geometry. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_geometry_bounds(const wsiannotations_geometry* g, double out[4]);

/* The bounding box as a Polygon (a LineString or Point when it has no width or height). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_envelope(
    const wsiannotations_geometry* g, wsiannotations_geometry** out);

/* The part of g inside the rectangle (its edges included): for cutting annotations into
 * tiles. Areas keep their holes, lines are cut into the pieces inside, points outside are
 * dropped; parts wholly inside or outside the rectangle skip clipping. The result has g's kind (an empty Multi
 * type when nothing is inside). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_clip_by_rect(
    const wsiannotations_geometry* g, double x0, double y0, double x1, double y1, wsiannotations_geometry** out);

/* The center of mass, as a Point: of the areas (holes subtracted), else the lines (by
 * length), else the points. It may lie outside a concave shape. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_centroid(
    const wsiannotations_geometry* g, wsiannotations_geometry** out);

/* A Point on g, for a label: for areas, inside and as far from the edges as possible (the
 * pole of inaccessibility); for lines, the interior vertex nearest the centroid; for points,
 * the one nearest the centroid. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_point_on_surface(
    const wsiannotations_geometry* g, wsiannotations_geometry** out);

/* The largest circle inside areas: out[3] = {cx, cy, radius} in pixels, to within
 * `precision` px (0 picks one from the shape's size). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_maximum_inscribed_circle(
    const wsiannotations_geometry* areas, double precision, double out[3]);


/* ---- convex hull and size ----
 * With units these work in µm space: with non-square pixels the rectangle and circle are
 * true in µm, and lengths are µm. */

/* The smallest convex polygon around g (a Point or LineString when g has fewer than 3
 * non-collinear points). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_convex_hull(
    const wsiannotations_geometry* g, wsiannotations_geometry** out);

/* The largest dimension (maximum Feret diameter): out[5] = {ax, ay, bx, by, length}, the
 * farthest pair of points in pixels and their distance in units. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_feret_diameter(
    const wsiannotations_geometry* g, const wsiannotations_units* units, double out[5]);

/* The smallest-area rectangle around g at any angle, as a Polygon; sides[2] (if not null)
 * = {length, width} in units, length >= width. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_minimum_rotated_rectangle(
    const wsiannotations_geometry* g, const wsiannotations_units* units, wsiannotations_geometry** out,
    double sides[2]);

/* The narrowest g is at any angle (minimum caliper width), in units. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_minimum_width(
    const wsiannotations_geometry* g, const wsiannotations_units* units, double* out);

/* The smallest circle around g: out[3] = {cx, cy, radius}, the center in pixels and the
 * radius in units. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_minimum_bounding_circle(
    const wsiannotations_geometry* g, const wsiannotations_units* units, double out[3]);


/* ---- agreement: two annotators, or a model and ground truth ---- */

/* How much two area geometries overlap, each merged first: out[6] = {intersection, union,
 * area_a, area_b, iou, dice}, areas in units² (µm² with units). iou and dice are NaN when
 * both are empty. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_overlap(
    const wsiannotations_geometry* a, const wsiannotations_geometry* b, const wsiannotations_units* units,
    double out[6]);

/* The discrete Hausdorff distance, as GEOS and shapely compute it: the farthest any vertex
 * of one lies from the other's edges (a polygon counts as its rings), both ways. densify
 * in (0, 1] first splits each segment into 1 / densify parts; 0 doesn't. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_hausdorff_distance(
    const wsiannotations_geometry* a, const wsiannotations_geometry* b, double densify,
    const wsiannotations_units* units, double* out);


/* ---- concave hull, validity, affine transforms ---- */

/* A tighter outline than the convex hull around g's vertices, as GEOS's concave hull:
 * ratio 1 is the convex hull, 0 the tightest; one polygon, no holes. For outlining a
 * cluster of detected cells. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_concave_hull(
    const wsiannotations_geometry* g, double ratio, wsiannotations_geometry** out);

/* Whether g is valid (OGC rules; lines and points always are). *valid is 1 or 0; when 0,
 * *reason (owned by the library, valid until the next call on this thread) says why and
 * where[2] where. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_is_valid(
    const wsiannotations_geometry* g, int* valid, const char** reason, double where[2]);

/* Valid areas covering what g encloses (each polygon read even-odd: a bow tie becomes two
 * triangles, overlapping parts merge). Lines and points come back as they are. */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_make_valid(
    const wsiannotations_geometry* g, wsiannotations_geometry** out);

/* x' = a x + b y + xoff, y' = d x + e y + yoff, with m[6] = {a, b, d, e, xoff, yoff}
 * (shapely's order). */
WSIANNOTATIONS_API wsiannotations_status wsiannotations_affine_transform(
    const wsiannotations_geometry* g, const double m[6], wsiannotations_geometry** out);

#ifdef __cplusplus
}
#endif

#endif /* WSIANNOTATIONS_H */
