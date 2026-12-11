// Helpers shared by the geometry module's sources; not part of its interface.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <stdexcept>

#include "clipper2/clipper.h"
#include "wsiannotations/geometry.hpp"

namespace wsiannotations::geometry::detail {

namespace C = Clipper2Lib;

using P = C::Point64;

// ---- exact primitives on the grid ----

// Sign of (b - a) x (c - a).
inline int orient(const P& a, const P& b, const P& c) {
    const int64_t dx1 = b.x - a.x, dy1 = b.y - a.y, dx2 = c.x - a.x, dy2 = c.y - a.y;
    constexpr int64_t kLimit = int64_t(1) << 31;
    if (std::llabs(dx1) < kLimit && std::llabs(dy1) < kLimit && std::llabs(dx2) < kLimit && std::llabs(dy2) < kLimit) {
        const int64_t v = dx1 * dy2 - dy1 * dx2;
        return (v > 0) - (v < 0);
    }
#if defined(__SIZEOF_INT128__)
    const __int128 v = static_cast<__int128>(dx1) * dy2 - static_cast<__int128>(dy1) * dx2;
    return (v > 0) - (v < 0);
#else
    const long double v = static_cast<long double>(dx1) * dy2 - static_cast<long double>(dy1) * dx2;
    return (v > 0) - (v < 0);
#endif
}

inline bool between(int64_t v, int64_t a, int64_t b) { return std::min(a, b) <= v && v <= std::max(a, b); }

inline bool onSegment(const P& p, const P& a, const P& b) {
    return between(p.x, a.x, b.x) && between(p.y, a.y, b.y) && orient(a, b, p) == 0;
}

inline bool segmentsIntersect(const P& a, const P& b, const P& c, const P& d) {
    const int o1 = orient(a, b, c), o2 = orient(a, b, d), o3 = orient(c, d, a), o4 = orient(c, d, b);
    if (o1 * o2 < 0 && o3 * o4 < 0) return true;  // a proper crossing
    if (o1 == 0 && onSegment(c, a, b)) return true;
    if (o2 == 0 && onSegment(d, a, b)) return true;
    if (o3 == 0 && onSegment(a, c, d)) return true;
    if (o4 == 0 && onSegment(b, c, d)) return true;
    return false;
}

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

// Clipper2 works in 64-bit integers up to INT64_MAX / 4; a quarter of that leaves room for
// offsets and its own arithmetic. About 2e15 px, far past any slide: beyond it (or NaN) is
// refused, not wrapped.
inline constexpr double kMaxScaled = double(INT64_MAX >> 4);
inline int64_t toScaled(double v) {
    const double s = v * kScale;
    if (!(std::fabs(s) <= kMaxScaled)) throw std::invalid_argument("coordinate out of range");
    return std::llround(s);
}
inline C::Point64 toPoint(const Point& p) { return {toScaled(p.x), toScaled(p.y)}; }

// An offset or buffer distance in working units, scaled and held to the same range.
inline double toDelta(double d) {
    const double s = d * kScale;
    if (!(std::fabs(s) <= kMaxScaled)) throw std::invalid_argument("distance out of range");
    return s;
}
// Clipper2 3 fails an offset whose result would leave its coordinate range (a wide miter
// can take it there) and returns nothing; that's refused too, not passed off as empty.
inline void requireInRange(const C::ClipperOffset& co) {
    if (co.ErrorCode()) throw std::invalid_argument("offset out of range");
}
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

// Clipper2 may return a ring that touches itself at a vertex (where a hole meets its outline,
// or two parts meet at a point). OGC calls that invalid, so such rings are split there into
// simple loops: loops turning the way the ring does keep its role, the others take the
// opposite one (an outline's inward loop is a hole, a hole's outward loop an island), and
// holes go to the outline that holds them.
// A vertex lying on another edge of the same ring (not at its ends) is inserted into that
// edge, so the touch becomes a repeated vertex that simpleLoops splits at.
inline C::Path64 noded(const C::Path64& ring) {
    const size_t n = ring.size();
    struct E {
        int64_t x0, x1, y0, y1;
        size_t i;
    };
    std::vector<E> edges(n);
    for (size_t i = 0; i < n; ++i) {
        const P& a = ring[i];
        const P& b = ring[(i + 1) % n];
        edges[i] = {std::min(a.x, b.x), std::max(a.x, b.x), std::min(a.y, b.y), std::max(a.y, b.y), i};
    }
    std::sort(edges.begin(), edges.end(), [](const E& a, const E& b) { return a.x0 < b.x0; });
    std::vector<std::vector<P>> extra(n);  // vertices to insert into each edge
    for (size_t v = 0; v < n; ++v) {
        const P& p = ring[v];
        const auto end = std::upper_bound(edges.begin(), edges.end(), p.x, [](int64_t x, const E& e) { return x < e.x0; });
        for (auto it = edges.begin(); it != end; ++it) {
            if (it->x1 < p.x || p.y < it->y0 || p.y > it->y1) continue;
            const P& a = ring[it->i];
            const P& b = ring[(it->i + 1) % n];
            if (p == a || p == b || !onSegment(p, a, b)) continue;
            extra[it->i].push_back(p);
        }
    }
    C::Path64 out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        out.push_back(ring[i]);
        auto& add = extra[i];
        if (add.empty()) continue;
        const P& a = ring[i];
        std::sort(add.begin(), add.end(), [&](const P& u, const P& w) {
            return std::llabs(u.x - a.x) + std::llabs(u.y - a.y) < std::llabs(w.x - a.x) + std::llabs(w.y - a.y);
        });
        add.erase(std::unique(add.begin(), add.end()), add.end());
        out.insert(out.end(), add.begin(), add.end());
    }
    return out;
}

inline std::vector<C::Path64> simpleLoops(const C::Path64& input) {
    const C::Path64 ring = noded(input);
    std::vector<C::Path64> loops;
    C::Path64 stack;
    for (const P& p : ring) {
        auto seen = std::find(stack.begin(), stack.end(), p);
        if (seen != stack.end()) {
            C::Path64 loop(seen, stack.end());
            if (loop.size() >= 3) loops.push_back(std::move(loop));
            stack.erase(seen + 1, stack.end());
        } else {
            stack.push_back(p);
        }
    }
    if (stack.size() >= 3) loops.push_back(std::move(stack));
    return loops;
}

inline int ringSide(const P& p, const C::Path64& ring) {  // 0 outside, 1 on, 2 inside
    int w = 0;
    for (size_t i = 0, n = ring.size(); i < n; ++i) {
        const P& a = ring[i];
        const P& b = ring[(i + 1) % n];
        if (onSegment(p, a, b)) return 1;
        if (a.y <= p.y) {
            if (b.y > p.y && orient(a, b, p) > 0) ++w;
        } else if (b.y <= p.y && orient(a, b, p) < 0) {
            --w;
        }
    }
    return w != 0 ? 2 : 0;
}

inline void collectSimple(const C::PolyPath64& node, std::vector<C::Path64>* outers, std::vector<C::Path64>* holes) {
    for (const auto& outer : node) {
        const bool positive = C::Area(outer->Polygon()) > 0;
        for (auto& loop : simpleLoops(outer->Polygon())) ((C::Area(loop) > 0) == positive ? outers : holes)->push_back(loop);
        for (const auto& hole : *outer) {
            const bool hpos = C::Area(hole->Polygon()) > 0;
            for (auto& loop : simpleLoops(hole->Polygon())) ((C::Area(loop) > 0) == hpos ? holes : outers)->push_back(loop);
            collectSimple(*hole, outers, holes);
        }
    }
}

inline MultiPolygon fromTree(const C::PolyTree64& tree, const Frame& f = Frame(Units{})) {
    std::vector<C::Path64> outers, holes;
    collectSimple(tree, &outers, &holes);
    MultiPolygon out;
    for (const auto& o : outers) out.push_back({toRing(o, f)});
    // Each hole to the smallest outline it lies in (a vertex off that outline's boundary).
    for (const auto& h : holes) {
        size_t best = out.size();
        double bestArea = 0;
        for (size_t i = 0; i < outers.size(); ++i) {
            int side = 1;
            for (const P& p : h) {
                side = ringSide(p, outers[i]);
                if (side != 1) break;
            }
            const double a = std::abs(C::Area(outers[i]));
            if (side == 2 && (best == out.size() || a < bestArea)) {
                best = i;
                bestArea = a;
            }
        }
        if (best < out.size()) out[best].push_back(toRing(h, f));
    }
    return out;
}

}  // namespace wsiannotations::geometry::detail
