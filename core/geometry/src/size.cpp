// Convex hull and size measures (operations.md, P5 and P7): Feret diameter, minimum rotated
// rectangle, minimum width, minimum bounding circle. All on the convex hull, in working
// units (pixels, or µm space).
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>

#include "internal.hpp"

namespace wsiannotations::geometry {

using namespace detail;

namespace {

double cross(const Point& o, const Point& a, const Point& b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

std::vector<Point> vertices(const Shape& s, const Frame& f) {
    std::vector<Point> pts;
    for (const Point& p : s.points) pts.push_back(f.in(p));
    for (const Line& l : s.lines)
        for (const Point& p : l) pts.push_back(f.in(p));
    for (const Polygon& poly : s.areas)
        if (!poly.empty())
            for (const Point& p : poly[0]) pts.push_back(f.in(p));  // holes are inside the outer ring
    return pts;
}

// Andrew's monotone chain: the hull without the closing point, counter-clockwise in the
// mathematical sense (y up); duplicates and collinear points dropped.
std::vector<Point> hull(std::vector<Point> pts) {
    std::sort(pts.begin(), pts.end(), [](const Point& a, const Point& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    if (pts.size() < 3) return pts;
    std::vector<Point> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i-- > 0;) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
        h[k++] = pts[i];
    }
    h.resize(k - 1);
    return h;
}

std::vector<Point> hullOf(const Shape& s, const Frame& f) {
    std::vector<Point> h = hull(vertices(s, f));
    if (h.empty()) throw std::invalid_argument("an empty geometry has no size");
    return h;
}

double dist(const Point& a, const Point& b) { return std::hypot(a.x - b.x, a.y - b.y); }

struct Disc {
    Point c;
    double r = -1;
    bool holds(const Point& p) const { return dist(c, p) <= r * (1 + 1e-12) + 1e-12; }
};

Disc circle2(const Point& a, const Point& b) { return {{(a.x + b.x) / 2, (a.y + b.y) / 2}, dist(a, b) / 2}; }

Disc circle3(const Point& a, const Point& b, const Point& c) {
    const double bx = b.x - a.x, by = b.y - a.y, cx = c.x - a.x, cy = c.y - a.y;
    const double d = 2 * (bx * cy - by * cx);
    if (d == 0) {  // collinear: the widest pair
        Disc best = circle2(a, b);
        for (const Disc& o : {circle2(a, c), circle2(b, c)})
            if (o.r > best.r) best = o;
        return best;
    }
    const double ux = (cy * (bx * bx + by * by) - by * (cx * cx + cy * cy)) / d;
    const double uy = (bx * (cx * cx + cy * cy) - cx * (bx * bx + by * by)) / d;
    return {{a.x + ux, a.y + uy}, std::hypot(ux, uy)};
}

// Welzl's algorithm, iterative, on shuffled points (expected linear time).
Disc smallestDisc(std::vector<Point> pts) {
    std::mt19937 rng(12345);  // fixed: the same answer every run
    std::shuffle(pts.begin(), pts.end(), rng);
    Disc d{pts[0], 0};
    for (size_t i = 1; i < pts.size(); ++i) {
        if (d.holds(pts[i])) continue;
        d = {pts[i], 0};
        for (size_t j = 0; j < i; ++j) {
            if (d.holds(pts[j])) continue;
            d = circle2(pts[i], pts[j]);
            for (size_t k = 0; k < j; ++k)
                if (!d.holds(pts[k])) d = circle3(pts[i], pts[j], pts[k]);
        }
    }
    return d;
}

}  // namespace

Ring convexHull(const Shape& s) {
    const Frame px{Units{}};
    std::vector<Point> h = hull(vertices(s, px));
    if (h.size() >= 3) h.push_back(h.front());
    return h;
}

Segment feretDiameter(const Shape& s, const Units& units) {
    const Frame f(units);
    const std::vector<Point> h = hullOf(s, f);
    Segment best{f.out(h[0]), f.out(h[0]), 0};
    double bestLen = 0;
    auto offer = [&](const Point& a, const Point& b) {
        const double d = dist(a, b);
        if (d > bestLen) {
            bestLen = d;
            best = {f.out(a), f.out(b), d * f.unit};
        }
    };
    const size_t n = h.size();
    if (n <= 3) {
        for (size_t i = 0; i < n; ++i)
            for (size_t j = i + 1; j < n; ++j) offer(h[i], h[j]);
        return best;
    }
    // Rotating calipers: for each edge, the vertex farthest from it, and its neighbours.
    size_t j = 1;
    for (size_t i = 0; i < n; ++i) {
        const Point& a = h[i];
        const Point& b = h[(i + 1) % n];
        while (std::abs(cross(a, b, h[(j + 1) % n])) > std::abs(cross(a, b, h[j]))) j = (j + 1) % n;
        offer(a, h[j]);
        offer(b, h[j]);
    }
    return best;
}

RotatedRectangle minimumRotatedRectangle(const Shape& s, const Units& units) {
    const Frame f(units);
    const std::vector<Point> h = hullOf(s, f);
    const size_t n = h.size();
    if (n < 3) {  // a point or a segment: a degenerate rectangle
        const Point a = h.front(), b = h.back();
        const double len = dist(a, b) * f.unit;
        return {{f.out(a), f.out(b), f.out(b), f.out(a), f.out(a)}, len, 0};
    }
    double bestArea = std::numeric_limits<double>::infinity();
    RotatedRectangle best;
    for (size_t i = 0; i < n; ++i) {
        const Point& a = h[i];
        const Point& b = h[(i + 1) % n];
        const double len = dist(a, b);
        if (len == 0) continue;
        const double ux = (b.x - a.x) / len, uy = (b.y - a.y) / len;  // along the edge
        double lo = std::numeric_limits<double>::infinity(), hi = -lo, top = 0;
        for (const Point& p : h) {
            const double along = (p.x - a.x) * ux + (p.y - a.y) * uy;
            const double away = (p.x - a.x) * -uy + (p.y - a.y) * ux;
            lo = std::min(lo, along);
            hi = std::max(hi, along);
            if (std::abs(away) > std::abs(top)) top = away;
        }
        const double area = (hi - lo) * std::abs(top);
        if (area < bestArea) {
            bestArea = area;
            auto at = [&](double s1, double s2) { return f.out({a.x + s1 * ux - s2 * uy, a.y + s1 * uy + s2 * ux}); };
            const Point c0 = at(lo, 0), c1 = at(hi, 0), c2 = at(hi, top), c3 = at(lo, top);
            const double w = (hi - lo) * f.unit, t = std::abs(top) * f.unit;
            best = {{c0, c1, c2, c3, c0}, std::max(w, t), std::min(w, t)};
        }
    }
    return best;
}

double minimumWidth(const Shape& s, const Units& units) {
    const Frame f(units);
    const std::vector<Point> h = hullOf(s, f);
    const size_t n = h.size();
    if (n < 3) return 0;
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < n; ++i) {
        const Point& a = h[i];
        const Point& b = h[(i + 1) % n];
        const double len = dist(a, b);
        if (len == 0) continue;
        double far = 0;
        for (const Point& p : h) far = std::max(far, std::abs(cross(a, b, p)) / len);
        best = std::min(best, far);
    }
    return best * f.unit;
}

Circle minimumBoundingCircle(const Shape& s, const Units& units) {
    const Frame f(units);
    const Disc d = smallestDisc(hullOf(s, f));
    return {f.out(d.c), d.r * f.unit};
}

}  // namespace wsiannotations::geometry
