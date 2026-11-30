// Agreement between two annotations (operations.md, P6): overlap (IoU, Dice) and the
// discrete Hausdorff distance.
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include "internal.hpp"

namespace wsiannotations::geometry {

using namespace detail;

namespace {

struct Seg {
    Point a, b;
};

double distanceToSegment(const Point& p, const Seg& s) {
    const double dx = s.b.x - s.a.x, dy = s.b.y - s.a.y, len2 = dx * dx + dy * dy;
    double t = len2 == 0 ? 0 : ((p.x - s.a.x) * dx + (p.y - s.a.y) * dy) / len2;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x - (s.a.x + t * dx), p.y - (s.a.y + t * dy));
}

// A shape's vertices (densified) and edges, in working units. A polygon is its rings.
struct Parts {
    std::vector<Point> vertices;
    std::vector<Seg> edges;  // points are zero-length edges
};

Parts partsOf(const Shape& s, double densify, const Frame& f) {
    Parts out;
    auto path = [&](const std::vector<Point>& pts, bool closed) {
        const size_t n = pts.size();
        if (n == 0) return;
        const size_t segs = closed ? n : n - 1;
        for (size_t i = 0; i < segs; ++i) {
            const Point a = f.in(pts[i]), b = f.in(pts[(i + 1) % n]);
            if (closed && i + 1 == n && a == b) continue;  // the closing point repeated
            out.edges.push_back({a, b});
            out.vertices.push_back(a);
            if (densify > 0) {
                const int pieces = int(std::ceil(1 / densify - 1e-9));
                for (int k = 1; k < pieces; ++k) {
                    const double t = double(k) / pieces;
                    out.vertices.push_back({a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)});
                }
            }
        }
        if (!closed) out.vertices.push_back(f.in(pts.back()));
        if (n == 1) out.edges.push_back({f.in(pts[0]), f.in(pts[0])});
    };
    for (const Point& p : s.points) path({p}, false);
    for (const Line& l : s.lines) path(l, false);
    for (const Polygon& poly : s.areas)
        for (const Ring& r : poly) path(r, r.size() > 1 && r.front() == r.back());
    return out;
}

double farthest(const Parts& from, const Parts& to) {
    double worst = 0;
    for (const Point& v : from.vertices) {
        double best = std::numeric_limits<double>::infinity();
        for (const Seg& e : to.edges) {
            best = std::min(best, distanceToSegment(v, e));
            if (best <= worst) break;  // can't raise the maximum
        }
        worst = std::max(worst, best);
    }
    return worst;
}

}  // namespace

Overlap overlap(const MultiPolygon& a, const MultiPolygon& b, const Units& units) {
    Overlap o;
    o.areaA = area(unite({a}), units);
    o.areaB = area(unite({b}), units);
    o.intersection = area(intersection(a, b), units);
    o.unionArea = area(unite({a, b}), units);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    o.iou = o.unionArea > 0 ? o.intersection / o.unionArea : nan;
    o.dice = o.areaA + o.areaB > 0 ? 2 * o.intersection / (o.areaA + o.areaB) : nan;
    return o;
}

double hausdorffDistance(const Shape& a, const Shape& b, double densify, const Units& units) {
    if (a.empty() || b.empty()) throw std::invalid_argument("the Hausdorff distance to an empty geometry");
    if (!(densify >= 0 && densify <= 1)) throw std::invalid_argument("densify must be in (0, 1], or 0 for none");
    const Frame f(units);
    const Parts pa = partsOf(a, densify, f), pb = partsOf(b, densify, f);
    return std::max(farthest(pa, pb), farthest(pb, pa)) * f.unit;
}

}  // namespace wsiannotations::geometry
