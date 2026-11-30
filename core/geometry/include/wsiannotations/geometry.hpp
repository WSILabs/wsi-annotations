// Geometry: Clipper2 2.0.1 and the library's operations on polygons.
//
// No I/O, threads or platform code, so this module also builds with Emscripten for the
// browser. Coordinates are level-0 pixels (doubles); Clipper2 works on integers, so they
// are scaled by kScale, the same constant in every target and in openscope-qt.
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

// The union of every polygon in `all`. Each polygon is read even-odd on its own, so ring
// orientation doesn't matter and holes stay holes; overlapping polygons merge (NonZero).
// The result has outer rings with their holes; islands inside holes are polygons of their
// own. Matches openscope-qt's geom::unite.
MultiPolygon unite(const std::vector<MultiPolygon>& all);

// Area: outer rings minus holes, whatever their orientation.
double area(const MultiPolygon& mp);

// Signed area of one ring (shoelace; positive when clockwise on screen, y down).
double ringArea(const Ring& ring);

}  // namespace wsiannotations::geometry
