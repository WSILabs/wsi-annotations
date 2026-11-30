// Helpers shared by the geometry module's sources; not part of its interface.
#pragma once

#include <algorithm>
#include <cmath>
#include <iterator>

#include "clipper2/clipper.h"
#include "wsiannotations/geometry.hpp"

namespace wsiannotations::geometry::detail {

namespace C = Clipper2Lib;

// ---- µm space ----
//
// A µm operation scales x by mppX/m and y by mppY/m, where m is the smaller of the two,
// and divides distances by m. That's µm space measured in units of m: with square pixels
// it's pixel space exactly (same results as a pixel operation), and the integer grid is
// never coarser than 1/256 px.
struct Frame {
    double sx = 1, sy = 1;  // pixels to working units
    double unit = 1;        // µm (or px) per working unit

    explicit Frame(const Units& u) {
        if (!u.isMicrons()) return;
        unit = std::min(u.mppX, u.mppY);
        sx = u.mppX / unit;
        sy = u.mppY / unit;
    }
    bool identity() const { return sx == 1 && sy == 1; }
    double distance(double d) const { return d / unit; }
    Point in(const Point& p) const { return {p.x * sx, p.y * sy}; }
    Point out(const Point& p) const { return {p.x / sx, p.y / sy}; }
};

inline C::Point64 toPoint(const Point& p) { return {std::llround(p.x * kScale), std::llround(p.y * kScale)}; }
inline Point fromPoint(const C::Point64& q) { return {double(q.x) / kScale, double(q.y) / kScale}; }

inline C::Path64 toPath(const std::vector<Point>& pts, bool closed, const Frame& f) {
    size_t n = pts.size();
    if (closed && n > 1 && pts.front() == pts.back()) --n;  // Clipper rings are implicitly closed
    C::Path64 p;
    p.reserve(n);
    for (size_t i = 0; i < n; ++i) p.push_back(toPoint(f.in(pts[i])));
    return p;
}

inline Ring toRing(const C::Path64& p, const Frame& f) {
    Ring r;
    r.reserve(p.size() + 1);
    for (const C::Point64& q : p) r.push_back(f.out(fromPoint(q)));
    if (!r.empty()) r.push_back(r.front());
    return r;
}

// Each polygon read even-odd on its own (so ring orientation doesn't matter), giving
// consistently oriented paths: exteriors positive, holes negative. The result is meant for
// NonZero, which then unions overlapping polygons and keeps holes open.
inline C::Paths64 toPaths(const MultiPolygon& mp, const Frame& f = Frame(Units{})) {
    C::Paths64 all;
    for (const Polygon& poly : mp) {
        C::Paths64 rings;
        for (const Ring& ring : poly)
            if (ring.size() >= 3) rings.push_back(toPath(ring, true, f));
        if (rings.empty()) continue;
        C::Paths64 norm = C::Union(rings, C::FillRule::EvenOdd);
        all.insert(all.end(), std::make_move_iterator(norm.begin()), std::make_move_iterator(norm.end()));
    }
    return all;
}

// Outer paths are this node's children; their children are holes, whose children are
// islands inside the holes (outers again).
inline void collect(const C::PolyPath64& node, const Frame& f, MultiPolygon* out) {
    for (const auto& outer : node) {
        Polygon poly{toRing(outer->Polygon(), f)};
        for (const auto& hole : *outer) {
            poly.push_back(toRing(hole->Polygon(), f));
            collect(*hole, f, out);
        }
        out->push_back(std::move(poly));
    }
}

inline MultiPolygon fromTree(const C::PolyTree64& tree, const Frame& f = Frame(Units{})) {
    MultiPolygon out;
    collect(tree, f, &out);
    return out;
}

}  // namespace wsiannotations::geometry::detail
