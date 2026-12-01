// Bounds, clipping to a rectangle, and representative points (operations.md, P3 and P4).
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <stdexcept>
#include <vector>

#include "internal.hpp"

namespace wsiannotations::geometry {

using namespace detail;

namespace {

void grow(Bounds* b, const Point& p) {
    if (b->empty()) {
        *b = {p.x, p.y, p.x, p.y};
        return;
    }
    b->x0 = std::min(b->x0, p.x);
    b->y0 = std::min(b->y0, p.y);
    b->x1 = std::max(b->x1, p.x);
    b->y1 = std::max(b->y1, p.y);
}

// ---- the pole of inaccessibility (Mapbox's "polylabel") ----

double segmentDistance2(const Point& p, const Point& a, const Point& b) {
    double x = a.x, y = a.y, dx = b.x - x, dy = b.y - y;
    if (dx != 0 || dy != 0) {
        const double t = ((p.x - x) * dx + (p.y - y) * dy) / (dx * dx + dy * dy);
        if (t > 1) {
            x = b.x;
            y = b.y;
        } else if (t > 0) {
            x += dx * t;
            y += dy * t;
        }
    }
    dx = p.x - x;
    dy = p.y - y;
    return dx * dx + dy * dy;
}

// Distance from p to the areas' edges: positive inside (even-odd within each polygon, any
// polygon), negative outside.
double signedDistance(const Point& p, const MultiPolygon& areas) {
    bool inside = false;
    double best = std::numeric_limits<double>::infinity();
    for (const Polygon& poly : areas) {
        bool in = false;
        for (const Ring& ring : poly) {
            const size_t n = ring.size();
            for (size_t i = 0, j = n - 1; i < n; j = i++) {
                const Point& a = ring[i];
                const Point& b = ring[j];
                if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
                best = std::min(best, segmentDistance2(p, a, b));
            }
        }
        inside = inside || in;
    }
    return (inside ? 1 : -1) * std::sqrt(best);
}

struct Cell {
    double x, y, h, d, max;
    Cell(double x_, double y_, double h_, const MultiPolygon& areas)
        : x(x_), y(y_), h(h_), d(signedDistance({x_, y_}, areas)), max(d + h_ * std::sqrt(2.0)) {}
};

Circle polylabel(const MultiPolygon& areas, double precision) {
    Bounds b;
    for (const Polygon& poly : areas)
        if (!poly.empty())
            for (const Point& p : poly[0]) grow(&b, p);
    if (b.empty()) throw std::invalid_argument("no area");
    const double w = b.x1 - b.x0, h = b.y1 - b.y0, size = std::min(w, h);
    if (precision <= 0) precision = std::max(1 / kScale, std::max(w, h) * 1e-4);
    if (size == 0) return {{b.x0, b.y0}, 0};
    auto cmp = [](const Cell& a, const Cell& c) { return a.max < c.max; };
    std::priority_queue<Cell, std::vector<Cell>, decltype(cmp)> queue(cmp);
    const double cell = size / 2;
    for (double x = b.x0; x < b.x1; x += size)
        for (double y = b.y0; y < b.y1; y += size) queue.emplace(x + cell, y + cell, cell, areas);
    // Start from the centroid and the box's center, whichever is better.
    Cell best((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2, 0, areas);
    Shape s;
    s.areas = areas;
    const Point c = centroid(s);
    if (const Cell cc(c.x, c.y, 0, areas); cc.d > best.d) best = cc;
    while (!queue.empty()) {
        const Cell next = queue.top();
        queue.pop();
        if (next.d > best.d) best = next;
        if (next.max - best.d <= precision) continue;
        const double half = next.h / 2;
        queue.emplace(next.x - half, next.y - half, half, areas);
        queue.emplace(next.x + half, next.y - half, half, areas);
        queue.emplace(next.x - half, next.y + half, half, areas);
        queue.emplace(next.x + half, next.y + half, half, areas);
    }
    return {{best.x, best.y}, std::max(best.d, 0.0)};
}

// GEOS's interior point for areas, as a fallback for slivers too thin for polylabel's
// grid: the midpoint of the widest stretch of a horizontal line through the middle of
// the largest polygon.
Point scanlinePoint(const MultiPolygon& areas) {
    const Polygon* largest = nullptr;
    double largestArea = -1;
    for (const Polygon& poly : areas) {
        const double a = area({poly});
        if (a > largestArea) {
            largestArea = a;
            largest = &poly;
        }
    }
    Bounds b;
    for (const Point& p : (*largest)[0]) grow(&b, p);
    const double y = (b.y0 + b.y1) / 2;
    std::vector<double> xs;
    for (const Ring& ring : *largest)
        for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
            const Point& a = ring[i];
            const Point& c = ring[j];
            if ((a.y > y) != (c.y > y)) xs.push_back(a.x + (y - a.y) * (c.x - a.x) / (c.y - a.y));
        }
    std::sort(xs.begin(), xs.end());
    double bestWidth = -1, bestX = (b.x0 + b.x1) / 2;
    for (size_t i = 0; i + 1 < xs.size(); i += 2)
        if (xs[i + 1] - xs[i] > bestWidth) {
            bestWidth = xs[i + 1] - xs[i];
            bestX = (xs[i] + xs[i + 1]) / 2;
        }
    return {bestX, y};
}

}  // namespace

Bounds bounds(const Shape& s) {
    Bounds b;
    for (const Point& p : s.points) grow(&b, p);
    for (const Line& l : s.lines)
        for (const Point& p : l) grow(&b, p);
    for (const Polygon& poly : s.areas)
        if (!poly.empty())
            for (const Point& p : poly[0]) grow(&b, p);  // holes lie inside the outer ring
    return b;
}

// Clipper2's own rectangle clipper (RectClip) isn't used: with GCC 15 and recent AppleClang
// at -O3 it put a corner one grid unit off (a 2 x 2 tile over a square's corner came out
// with area 3.996), while debug builds, MSVC, older GCC and WebAssembly gave 4. Upstream is
// archived. The general intersection is exact on every platform, and the box tests below
// keep tiling fast: most shapes are wholly inside a tile or miss it.
Shape clipToRect(const Shape& s, const Bounds& rect) {
    Shape out;
    if (rect.empty()) return out;
    auto inside = [&](const Bounds& b) { return b.x0 >= rect.x0 && b.x1 <= rect.x1 && b.y0 >= rect.y0 && b.y1 <= rect.y1; };
    auto misses = [&](const Bounds& b) { return b.x1 < rect.x0 || b.x0 > rect.x1 || b.y1 < rect.y0 || b.y0 > rect.y1; };
    const C::Path64 tile{toPoint({rect.x0, rect.y0}), toPoint({rect.x1, rect.y0}), toPoint({rect.x1, rect.y1}),
                         toPoint({rect.x0, rect.y1})};
    for (const Point& p : s.points)
        if (p.x >= rect.x0 && p.x <= rect.x1 && p.y >= rect.y0 && p.y <= rect.y1) out.points.push_back(p);
    if (!s.lines.empty()) {
        const Frame px{Units{}};
        C::Paths64 cut;
        for (const Line& l : s.lines) {
            if (l.size() < 2) continue;
            const Bounds b = bounds(Shape{{}, {l}, {}});
            if (misses(b)) continue;
            if (inside(b)) {
                out.lines.push_back(l);
                continue;
            }
            cut.push_back(toPath(l, false, px));
        }
        if (!cut.empty()) {
            C::Clipper64 c;
            c.AddOpenSubject(cut);
            c.AddClip({tile});
            C::Paths64 closed, open;
            c.Execute(C::ClipType::Intersection, C::FillRule::NonZero, closed, open);
            for (const C::Path64& piece : open) {
                Line l;
                for (const C::Point64& q : piece) l.push_back(fromPoint(q));
                if (l.size() >= 2) out.lines.push_back(std::move(l));
            }
        }
    }
    if (!s.areas.empty()) {
        MultiPolygon cut;
        for (const Polygon& poly : s.areas) {
            if (poly.empty()) continue;
            const Bounds b = bounds(Shape{{}, {}, {poly}});
            if (misses(b)) continue;
            if (inside(b)) {
                out.areas.push_back(poly);
                continue;
            }
            cut.push_back(poly);
        }
        if (!cut.empty()) {
            C::Clipper64 c;
            c.AddSubject(toPaths(cut));
            c.AddClip({tile});
            C::PolyTree64 tree;
            c.Execute(C::ClipType::Intersection, C::FillRule::NonZero, tree);
            const MultiPolygon pieces = fromTree(tree);
            out.areas.insert(out.areas.end(), pieces.begin(), pieces.end());
        }
    }
    return out;
}

Point centroid(const Shape& s) {
    // Areas: each ring's centroid weighted by its area, holes negative.
    double sx = 0, sy = 0, total = 0;
    for (const Polygon& poly : s.areas)
        for (size_t k = 0; k < poly.size(); ++k) {
            const Ring& ring = poly[k];
            double a = 0, mx = 0, my = 0;
            for (size_t i = 0, n = ring.size(); i < n; ++i) {
                const Point& p = ring[i];
                const Point& q = ring[(i + 1) % n];
                const double cross = p.x * q.y - q.x * p.y;
                a += cross;
                mx += (p.x + q.x) * cross;
                my += (p.y + q.y) * cross;
            }
            if (a == 0) continue;
            const double weight = (k == 0 ? 1 : -1) * std::abs(a / 2);
            sx += weight * mx / (3 * a);
            sy += weight * my / (3 * a);
            total += weight;
        }
    if (total != 0) return {sx / total, sy / total};
    // Lines: each segment's midpoint weighted by its length.
    sx = sy = total = 0;
    for (const Line& l : s.lines)
        for (size_t i = 1; i < l.size(); ++i) {
            const double len = std::hypot(l[i].x - l[i - 1].x, l[i].y - l[i - 1].y);
            sx += len * (l[i].x + l[i - 1].x) / 2;
            sy += len * (l[i].y + l[i - 1].y) / 2;
            total += len;
        }
    if (total != 0) return {sx / total, sy / total};
    // Points (and zero-length lines, zero-area areas): their mean.
    std::vector<Point> pts = s.points;
    for (const Line& l : s.lines) pts.insert(pts.end(), l.begin(), l.end());
    for (const Polygon& poly : s.areas)
        if (!poly.empty()) pts.insert(pts.end(), poly[0].begin(), poly[0].end());
    if (pts.empty()) throw std::invalid_argument("the centroid of an empty geometry");
    sx = sy = 0;
    for (const Point& p : pts) {
        sx += p.x;
        sy += p.y;
    }
    return {sx / double(pts.size()), sy / double(pts.size())};
}

Circle maximumInscribedCircle(const MultiPolygon& areas, double precision) {
    if (areas.empty()) throw std::invalid_argument("the inscribed circle of nothing");
    return polylabel(areas, precision);
}

Point pointOnSurface(const Shape& s, double precision) {
    if (s.empty()) throw std::invalid_argument("a point on an empty geometry");
    auto nearest = [](const std::vector<Point>& pts, const Point& c) {
        return *std::min_element(pts.begin(), pts.end(), [&](const Point& a, const Point& b) {
            return std::hypot(a.x - c.x, a.y - c.y) < std::hypot(b.x - c.x, b.y - c.y);
        });
    };
    if (!s.areas.empty() && area(s.areas) > 0) {
        const Circle c = polylabel(s.areas, precision);
        if (c.radius > 0) return c.center;
        return scanlinePoint(s.areas);
    }
    if (!s.lines.empty()) {
        const Point c = centroid(Shape{{}, s.lines, {}});
        std::vector<Point> inner, ends;
        for (const Line& l : s.lines)
            for (size_t i = 0; i < l.size(); ++i) (i == 0 || i + 1 == l.size() ? ends : inner).push_back(l[i]);
        return nearest(inner.empty() ? ends : inner, c);
    }
    if (!s.points.empty()) return nearest(s.points, centroid(Shape{s.points, {}, {}}));
    return centroid(s);  // degenerate areas
}

}  // namespace wsiannotations::geometry
