// Geometry: Clipper2 3.0.0 and the library's operations on polygons and lines.
//
// No I/O, threads or platform code, so this module also builds with Emscripten for the
// browser. Coordinates are level-0 pixels (doubles); Clipper2 works on integers, so they
// are scaled by kScale, the same constant in every target and in openscope-qt.
//
// Distances and measurements can be in pixels (the default) or in µm (Units::microns),
// with the slide's µm per pixel. With non-square pixels a µm operation works in µm space,
// so a 200 µm buffer is round in µm (an ellipse in pixels).
#pragma once

#include <limits>
#include <string>
#include <vector>

namespace wsiannotations::geometry {

// Clipper64 units per level-0 pixel: 1/256 px resolution, as openscope-qt uses.
inline constexpr double kScale = 256;
// Operations on Clipper2 throw std::invalid_argument for a coordinate beyond about 2e15 px
// (or NaN), which its 64-bit integers can't hold with room to work; offset and buffer also
// for a distance that large, or a result (a long miter) that would leave Clipper2's range.

struct Point {
    double x = 0;
    double y = 0;
    bool operator==(const Point& o) const { return x == o.x && y == o.y; }
};

// A ring as GeoJSON writes it: closed, the last point repeating the first. Inputs may
// also be open; results are always closed.
using Ring = std::vector<Point>;
// The first ring is the outer boundary, the rest are holes.
using Polygon = std::vector<Ring>;
using MultiPolygon = std::vector<Polygon>;
// An open path of at least 2 points.
using Line = std::vector<Point>;

// What distances and measurements are in.
struct Units {
    double mppX = 0;  // µm per pixel; 0 means pixels
    double mppY = 0;
    static Units pixels() { return {}; }
    // Throws std::invalid_argument unless both are positive.
    static Units microns(double mppX, double mppY);
    bool isMicrons() const { return mppX > 0; }
};

// How offset outlines turn corners.
enum class Join { Round, Miter, Square, Bevel };
// How a buffered line ends: round caps, flat at the ends, or flat but extended past them
// by the distance.
enum class End { Round, Flat, Square };

struct OffsetOptions {
    Join join = Join::Round;
    double miterLimit = 2;  // Join::Miter: how far a spike may reach, in distances
    Units units;
};

struct BufferOptions {
    Join join = Join::Round;
    End end = End::Round;
    double miterLimit = 2;
    Units units;
};

// ---- booleans ----
// Each polygon is read even-odd on its own, so ring orientation doesn't matter and holes
// stay holes; overlapping polygons merge (NonZero). Results have outer rings with their
// holes; islands inside holes are polygons of their own. As openscope-qt.

// The union of every polygon in `all`.
MultiPolygon unite(const std::vector<MultiPolygon>& all);
// a minus b.
MultiPolygon difference(const MultiPolygon& a, const MultiPolygon& b);
MultiPolygon intersection(const MultiPolygon& a, const MultiPolygon& b);
// What's in exactly one of a and b.
MultiPolygon symmetricDifference(const MultiPolygon& a, const MultiPolygon& b);

// ---- offset and buffer ----

// Grows (distance > 0) or shrinks (< 0) the polygons, merged first so overlapping ones
// grow as one shape. Shrinking can remove pieces, or split them.
MultiPolygon offset(const MultiPolygon& a, double distance, const OffsetOptions& options = {});
// The area within `distance` of the line, on both sides.
MultiPolygon buffer(const Line& line, double distance, const BufferOptions& options = {});

// ---- simplify ----

// Fewer vertices, each within `tolerance` of the original (Ramer-Douglas-Peucker on
// Clipper2's integers), then tidied so the rings don't cross. As Clipper2 (and openscope-qt),
// a path of fewer than 4 points is left as it is.
MultiPolygon simplify(const MultiPolygon& a, double tolerance, const Units& units = {});
Line simplify(const Line& line, double tolerance, const Units& units = {});

// ---- split ----

// Cuts the polygons along the lines: each line is buffered by a hair (kCutWidth px) and
// subtracted, as openscope-qt does, but with square ends, so the cut reaches a hair past
// the line's ends and a line drawn exactly to a boundary still cuts (a band split along
// the line it was buffered from). Lines that don't cross an area leave it whole.
inline constexpr double kCutWidth = 0.05;
MultiPolygon splitByLines(const MultiPolygon& a, const std::vector<Line>& lines);

// ---- predicates and distance (operations.md, P1 and P2) ----
//
// On any geometry: a Shape is a GeoJSON geometry as its parts. Predicates are decided on the
// same 1/256 px grid as the operations, with the OGC meanings shapely uses: a point on an
// area's boundary intersects and touches it, but isn't within it (it's covered by it). Where
// boundaries run along each other, they count as touching within one grid unit.

struct Shape {
    std::vector<Point> points;
    std::vector<Line> lines;
    MultiPolygon areas;
    bool empty() const { return points.empty() && lines.empty() && areas.empty(); }
};

bool intersects(const Shape& a, const Shape& b);
bool disjoint(const Shape& a, const Shape& b);
// They meet, but only on their boundaries.
bool touches(const Shape& a, const Shape& b);
// No point of b is outside a, and some point of b is inside a's interior.
bool contains(const Shape& a, const Shape& b);
bool within(const Shape& a, const Shape& b);
// No point of b is outside a (b may lie on a's boundary).
bool covers(const Shape& a, const Shape& b);
bool coveredBy(const Shape& a, const Shape& b);
// The same point set.
bool equals(const Shape& a, const Shape& b);

// The shortest distance between them; 0 when they intersect. In µm with Units::microns.
double distance(const Shape& a, const Shape& b, const Units& units = {});
bool dwithin(const Shape& a, const Shape& b, double distance, const Units& units = {});

// The closest pair of points, one on each (shapely's nearest_points; the segment between
// them is shortest_line). When they intersect, both are a shared point.
struct NearestPoints {
    Point a, b;
    double distance = 0;
};
NearestPoints nearestPoints(const Shape& a, const Shape& b, const Units& units = {});

// For many items against one region.
enum class Predicate { Intersects, Disjoint, Touches, Within, CoveredBy, Contains, Covers, Equals, DWithin };

// The indices of the items for which "item <predicate> region" holds: the items within the
// region, the items that intersect it, the items within `distance` of it (DWithin). The
// region is prepared once (its edges indexed), so many items are fast.
std::vector<size_t> select(const std::vector<Shape>& items, Predicate predicate, const Shape& region,
                           double distance = 0, const Units& units = {});

// ---- bounds and clipping to a rectangle (operations.md, P3) ----

struct Bounds {
    double x0 = 1, y0 = 1, x1 = 0, y1 = 0;  // empty until something is added
    bool empty() const { return !(x0 <= x1 && y0 <= y1); }
};

// The smallest axis-aligned box around the shape; empty for an empty shape.
Bounds bounds(const Shape& s);

// The part of the shape inside the rectangle (its edges included), for cutting annotations
// into tiles. Areas stay areas (holes kept), lines are cut into the pieces inside, and
// points outside are dropped. Parts wholly inside or outside the rectangle skip clipping.
Shape clipToRect(const Shape& s, const Bounds& rect);

// ---- representative points (operations.md, P4) ----

// The center of mass: of the areas if there are any (holes subtracted), else of the
// lines (by length), else of the points. It may lie outside a concave shape. Throws
// std::invalid_argument for an empty shape.
Point centroid(const Shape& s);

// A point on the shape, for a label: for areas, the pole of inaccessibility (inside, and
// as far from the edges as possible, found to within `precision` px; 0 picks one from the
// shape's size); for lines, the interior vertex nearest the centroid; for points, the one
// nearest the centroid. Throws std::invalid_argument for an empty shape.
Point pointOnSurface(const Shape& s, double precision = 0);

// The largest circle inside the areas: its center (the pole of inaccessibility) and radius,
// to within `precision` px.
struct Circle {
    Point center;
    double radius = 0;
};
Circle maximumInscribedCircle(const MultiPolygon& areas, double precision = 0);

// ---- convex hull and size (operations.md, P5 and P7) ----
//
// With Units::microns these work in µm space, so with non-square pixels the rectangle and
// circle are true in µm (a parallelogram and an ellipse in pixels), and lengths are µm.

// The smallest convex polygon around every vertex, as a closed ring in pixels; fewer than 3
// non-collinear points give what they are (1 or 2 points, not closed).
Ring convexHull(const Shape& s);

// The largest dimension (maximum Feret, maximum caliper diameter): the farthest pair of
// points, and their distance.
struct Segment {
    Point a, b;
    double length = 0;
};
Segment feretDiameter(const Shape& s, const Units& units = {});

// The smallest-area rectangle around the shape, at any angle: its corners (a closed ring)
// and its sides, length >= width.
struct RotatedRectangle {
    Ring corners;
    double length = 0, width = 0;
};
RotatedRectangle minimumRotatedRectangle(const Shape& s, const Units& units = {});

// The narrowest the shape is at any angle (minimum caliper width).
double minimumWidth(const Shape& s, const Units& units = {});

// The smallest circle around the shape: its center in pixels, its radius in units.
Circle minimumBoundingCircle(const Shape& s, const Units& units = {});

// ---- agreement (operations.md, P6): comparing two annotators, or a model and ground truth ----

// How much two sets of areas overlap. Each side is merged first, so overlapping parts of one
// annotation aren't counted twice. Areas are in units² (µm² with Units::microns). iou and
// dice are NaN when both are empty.
struct Overlap {
    double intersection = 0;  // area of a ∩ b
    double unionArea = 0;     // area of a ∪ b
    double areaA = 0, areaB = 0;
    double iou = 0;   // intersection over union (Jaccard)
    double dice = 0;  // 2 |a ∩ b| / (|a| + |b|)
};
Overlap overlap(const MultiPolygon& a, const MultiPolygon& b, const Units& units = {});

// The discrete Hausdorff distance, as GEOS (and shapely) compute it: the farthest any vertex
// of one lies from the other's edges (a polygon counts as its rings), both ways. With
// densify in (0, 1], each segment is first split into 1 / densify equal parts, which brings
// it closer to the true Hausdorff distance.
double hausdorffDistance(const Shape& a, const Shape& b, double densify = 0, const Units& units = {});

// ---- concave hull (operations.md, P7) ----

// A tighter outline than the convex hull around the shape's vertices, as GEOS computes it
// (and shapely's concave_hull): the Delaunay triangulation of the vertices, with border
// triangles removed longest edge first while their longest border edge is over
// min + ratio * (max - min) of the triangulation's edge lengths. ratio 1 gives the convex
// hull, 0 the tightest; the result stays one polygon without holes. For outlining a
// cluster of detected cells.
Ring concaveHull(const Shape& s, double ratio);

// ---- validity (operations.md, P8) ----

// Whether the areas are valid by the OGC rules (lines and points always are), and if not
// why and where: "Too few points", "Ring self-intersection", "Self-intersection" (rings
// crossing, or parts overlapping), "Hole lies outside shell", "Nested holes", "Nested
// shells". As shapely's is_valid_reason, but the wording of the reasons is ours.
struct Validity {
    bool valid = true;
    std::string reason;  // empty when valid
    Point where;
};
Validity validity(const MultiPolygon& areas);

// Valid areas covering what the input encloses, read as every operation (and openscope-qt)
// reads areas: each polygon's rings even-odd (a bow tie becomes two triangles; a hole
// crossing its shell adds its outside part), then the parts merged (overlapping parts
// count once). In shapely's terms, its "linework" make_valid on each part, then a union.
// Parts that collapse to lines or points are dropped.
MultiPolygon makeValid(const MultiPolygon& areas);

// ---- holes and small pieces ----

// The areas with their holes filled: all of them, or those of at most maxArea (square
// pixels, or µm² with units). Areas are read as makeValid reads them; a part that sat in a
// filled hole merges into what now surrounds it. QuPath's "Fill holes", and with a limit the
// hole half of its "Remove fragments & holes". std::invalid_argument for a negative or NaN
// limit.
MultiPolygon fillHoles(const MultiPolygon& areas, double maxArea = std::numeric_limits<double>::infinity(),
                       const Units& units = {});

// The areas without their parts smaller than minArea (each part's area with its holes
// subtracted; square pixels, or µm² with units): specks left by a brush, a wand or a model.
// The other half of QuPath's "Remove fragments & holes". Read as makeValid reads them.
MultiPolygon removeSmallPieces(const MultiPolygon& areas, double minArea, const Units& units = {});

// ---- affine transforms (operations.md, P9) ----

// x' = a x + b y + xoff, y' = d x + e y + yoff: shapely's affine_transform matrix order
// [a, b, d, e, xoff, yoff]. Applied to every vertex.
struct Affine {
    double a = 1, b = 0, d = 0, e = 1, xoff = 0, yoff = 0;
};
Shape affineTransform(const Shape& s, const Affine& m);

// ---- measures ----

// Area: outer rings minus holes, whatever their orientation. In µm² with Units::microns.
double area(const MultiPolygon& mp, const Units& units = {});
// Signed area of one ring in pixels (shoelace; positive when clockwise on screen, y down).
double ringArea(const Ring& ring);
// Length of a line, and the perimeter (every ring) of polygons. In µm with Units::microns.
double length(const Line& line, const Units& units = {});
double perimeter(const MultiPolygon& mp, const Units& units = {});

}  // namespace wsiannotations::geometry
