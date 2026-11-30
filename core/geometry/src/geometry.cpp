#include "wsiannotations/geometry.hpp"

#include <cmath>
#include <iterator>

#include "clipper2/clipper.h"

namespace wsiannotations::geometry {

namespace C = Clipper2Lib;

namespace {

C::Path64 toPath(const Ring& ring) {
    size_t n = ring.size();
    if (n > 1 && ring.front() == ring.back()) --n;  // Clipper rings are implicitly closed
    C::Path64 p;
    p.reserve(n);
    for (size_t i = 0; i < n; ++i)
        p.emplace_back(std::llround(ring[i].x * kScale), std::llround(ring[i].y * kScale));
    return p;
}

Ring toRing(const C::Path64& p) {
    Ring r;
    r.reserve(p.size() + 1);
    for (const C::Point64& q : p) r.push_back({double(q.x) / kScale, double(q.y) / kScale});
    if (!r.empty()) r.push_back(r.front());
    return r;
}

// Each polygon read even-odd on its own (so ring orientation doesn't matter), giving
// consistently oriented paths: exteriors positive, holes negative. The result is meant for
// NonZero, which then unions overlapping polygons and keeps holes open.
C::Paths64 toPaths(const MultiPolygon& mp) {
    C::Paths64 all;
    for (const Polygon& poly : mp) {
        C::Paths64 rings;
        for (const Ring& ring : poly)
            if (ring.size() >= 3) rings.push_back(toPath(ring));
        if (rings.empty()) continue;
        C::Paths64 norm = C::Union(rings, C::FillRule::EvenOdd);
        all.insert(all.end(), std::make_move_iterator(norm.begin()), std::make_move_iterator(norm.end()));
    }
    return all;
}

// Outer paths are this node's children; their children are holes, whose children are
// islands inside the holes (outers again).
void collect(const C::PolyPath64& node, MultiPolygon* out) {
    for (const auto& outer : node) {
        Polygon poly{toRing(outer->Polygon())};
        for (const auto& hole : *outer) {
            poly.push_back(toRing(hole->Polygon()));
            collect(*hole, out);
        }
        out->push_back(std::move(poly));
    }
}

}  // namespace

MultiPolygon unite(const std::vector<MultiPolygon>& all) {
    C::Paths64 paths;
    for (const MultiPolygon& mp : all) {
        C::Paths64 p = toPaths(mp);
        paths.insert(paths.end(), std::make_move_iterator(p.begin()), std::make_move_iterator(p.end()));
    }
    C::Clipper64 c;
    c.AddSubject(paths);
    C::PolyTree64 tree;
    c.Execute(C::ClipType::Union, C::FillRule::NonZero, tree);
    MultiPolygon out;
    collect(tree, &out);
    return out;
}

double ringArea(const Ring& ring) {
    const size_t n = ring.size();
    if (n < 3) return 0;
    double s = 0;
    for (size_t i = 0; i < n; ++i) {
        const Point& a = ring[i];
        const Point& b = ring[(i + 1) % n];
        s += a.x * b.y - b.x * a.y;
    }
    return s / 2;
}

double area(const MultiPolygon& mp) {
    double total = 0;
    for (const Polygon& poly : mp)
        for (size_t i = 0; i < poly.size(); ++i)
            total += (i == 0 ? 1 : -1) * std::abs(ringArea(poly[i]));
    return total;
}

}  // namespace wsiannotations::geometry
