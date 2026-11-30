// Geometry: Clipper2 2.0.1 and the library's operations on polygons and lines.
//
// No I/O, threads or platform code, so this module also builds with Emscripten for the
// browser. Coordinates are level-0 pixels (doubles); Clipper2 works on integers, so they
// are scaled by kScale, the same constant in every target and in openscope-qt.
//
// Distances and measurements can be in pixels (the default) or in µm (Units::microns),
// with the slide's µm per pixel. With non-square pixels a µm operation works in µm space,
// so a 200 µm buffer is round in µm (an ellipse in pixels).
#pragma once

#include <vector>

namespace wsiannotations::geometry {

// Clipper64 units per level-0 pixel: 1/256 px resolution, as openscope-qt uses.
inline constexpr double kScale = 256;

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

// ---- measures ----

// Area: outer rings minus holes, whatever their orientation. In µm² with Units::microns.
double area(const MultiPolygon& mp, const Units& units = {});
// Signed area of one ring in pixels (shoelace; positive when clockwise on screen, y down).
double ringArea(const Ring& ring);
// Length of a line, and the perimeter (every ring) of polygons. In µm with Units::microns.
double length(const Line& line, const Units& units = {});
double perimeter(const MultiPolygon& mp, const Units& units = {});

}  // namespace wsiannotations::geometry
