// Helpers shared by the geometry module's sources; not part of its interface.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <vector>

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
//
// The edges go into a uniform grid of about one cell per vertex, each edge into the cells it
// passes through, so a vertex is tested against the edges near it and not against them all.
inline C::Path64 noded(const C::Path64& ring) {
    const size_t n = ring.size();
    if (n < 3) return ring;
    int64_t x0 = ring[0].x, x1 = x0, y0 = ring[0].y, y1 = y0;
    for (const P& p : ring) {
        x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
    }
    const int64_t g = std::max<int64_t>(1, std::llround(std::ceil(std::sqrt(double(n)))));
    const int64_t cw = (x1 - x0) / g + 1, ch = (y1 - y0) / g + 1;  // every column and row index is below g
    const auto cell = [&](int64_t col, int64_t row) { return size_t(col * g + row); };

    // Calls f with each cell edge i may pass through.
    const auto cellsOf = [&](size_t i, const auto& f) {
        const P& a = ring[i];
        const P& b = ring[(i + 1) % n];
        const int64_t ex0 = std::min(a.x, b.x), ex1 = std::max(a.x, b.x), ey0 = std::min(a.y, b.y), ey1 = std::max(a.y, b.y);
        const int64_t c0 = (ex0 - x0) / cw, c1 = (ex1 - x0) / cw, r0 = (ey0 - y0) / ch, r1 = (ey1 - y0) / ch;
        if (c0 == c1 || r0 == r1) {  // one column or one row: its bounding box is its cells
            for (int64_t c = c0; c <= c1; ++c)
                for (int64_t r = r0; r <= r1; ++r) f(cell(c, r));
            return;
        }
        // Column by column, the rows the edge covers there. y along the edge is taken in
        // floating point and widened by more than its error, so no cell is missed.
        const double dx = double(b.x - a.x), dy = double(b.y - a.y);
        const double margin = std::fabs(dy) * 0x1p-48 + 1;
        for (int64_t c = c0; c <= c1; ++c) {
            const int64_t xl = std::max(ex0, x0 + c * cw), xr = std::min(ex1, x0 + c * cw + (cw - 1));
            const double ya = dy * (double(xl - a.x) / dx), yb = dy * (double(xr - a.x) / dx);
            const int64_t lo = std::max(ey0, a.y + static_cast<int64_t>(std::floor(std::min(ya, yb) - margin)));
            const int64_t hi = std::min(ey1, a.y + static_cast<int64_t>(std::ceil(std::max(ya, yb) + margin)));
            for (int64_t r = (lo - y0) / ch, re = (hi - y0) / ch; r <= re; ++r) f(cell(c, r));
        }
    };
    std::vector<size_t> start(size_t(g * g) + 1, 0);  // cell -> its range in `items`
    for (size_t i = 0; i < n; ++i) cellsOf(i, [&](size_t c) { ++start[c + 1]; });
    for (size_t c = 1; c < start.size(); ++c) start[c] += start[c - 1];
    std::vector<size_t> items(start.back()), fill(start.begin(), start.end() - 1);
    for (size_t i = 0; i < n; ++i) cellsOf(i, [&](size_t c) { items[fill[c]++] = i; });

    std::vector<std::vector<P>> extra(n);  // vertices to insert into each edge
    bool any = false;
    for (const P& p : ring) {
        const size_t c = cell((p.x - x0) / cw, (p.y - y0) / ch);
        for (size_t k = start[c]; k < start[c + 1]; ++k) {
            const size_t i = items[k];
            const P& a = ring[i];
            const P& b = ring[(i + 1) % n];
            if (p == a || p == b || !onSegment(p, a, b)) continue;
            extra[i].push_back(p);
            any = true;
        }
    }
    if (!any) return ring;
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
    const size_t n = ring.size();
    constexpr size_t kNone = static_cast<size_t>(-1);
    // Equal points get equal ids, so "is this point on the stack, and where" is a lookup.
    std::vector<size_t> order(n), id(n);
    for (size_t i = 0; i < n; ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return ring[a].x != ring[b].x ? ring[a].x < ring[b].x : ring[a].y < ring[b].y;
    });
    size_t ids = 0;
    for (size_t k = 0; k < n; ++k) {
        if (k > 0 && !(ring[order[k]] == ring[order[k - 1]])) ++ids;
        id[order[k]] = ids;
    }
    if (n > 0) ++ids;
    std::vector<C::Path64> loops;
    if (ids == n) {  // no repeated vertex: the ring is its own only loop
        if (n >= 3) loops.push_back(ring);
        return loops;
    }
    std::vector<size_t> at(ids, kNone);  // id -> its place on the stack
    std::vector<size_t> stackId;
    C::Path64 stack;
    for (size_t k = 0; k < n; ++k) {
        const size_t seen = at[id[k]];
        if (seen != kNone) {
            C::Path64 loop(stack.begin() + static_cast<std::ptrdiff_t>(seen), stack.end());
            if (loop.size() >= 3) loops.push_back(std::move(loop));
            for (size_t j = seen + 1; j < stack.size(); ++j) at[stackId[j]] = kNone;
            stack.resize(seen + 1);
            stackId.resize(seen + 1);
        } else {
            at[id[k]] = stack.size();
            stack.push_back(ring[k]);
            stackId.push_back(id[k]);
        }
    }
    if (stack.size() >= 3) loops.push_back(std::move(stack));
    return loops;
}

// Which side of a ring a point is on, for many points against one ring: the edges are filed
// by the horizontal bands they cross, so a point is tested against the edges level with it.
// Bands are sized to hold, in all, about as many entries as the ring has edges.
class RingLocator {
public:
    explicit RingLocator(const C::Path64& ring) : ring_(ring) {
        const size_t n = ring.size();
        x0_ = x1_ = ring[0].x;
        y0_ = y1_ = ring[0].y;
        double travel = 0;  // total vertical distance the ring covers
        for (size_t i = 0; i < n; ++i) {
            const P& p = ring[i];
            x0_ = std::min(x0_, p.x), x1_ = std::max(x1_, p.x);
            y0_ = std::min(y0_, p.y), y1_ = std::max(y1_, p.y);
            travel += std::fabs(double(ring[(i + 1) % n].y - p.y));
        }
        const double want = std::ceil(travel / double(n));
        band_ = want >= double(y1_ - y0_) ? (y1_ - y0_) + 1 : std::max<int64_t>(1, static_cast<int64_t>(want));
        start_.assign(size_t((y1_ - y0_) / band_) + 2, 0);
        const auto bandsOf = [&](size_t i, const auto& f) {
            const int64_t a = ring[i].y, b = ring[(i + 1) % n].y;
            for (int64_t r = (std::min(a, b) - y0_) / band_, re = (std::max(a, b) - y0_) / band_; r <= re; ++r) f(size_t(r));
        };
        for (size_t i = 0; i < n; ++i) bandsOf(i, [&](size_t r) { ++start_[r + 1]; });
        for (size_t r = 1; r < start_.size(); ++r) start_[r] += start_[r - 1];
        items_.resize(start_.back());
        std::vector<size_t> fill(start_.begin(), start_.end() - 1);
        for (size_t i = 0; i < n; ++i) bandsOf(i, [&](size_t r) { items_[fill[r]++] = i; });
    }

    int side(const P& p) const {  // 0 outside, 1 on, 2 inside
        if (p.x < x0_ || p.x > x1_ || p.y < y0_ || p.y > y1_) return 0;
        const size_t r = size_t((p.y - y0_) / band_), n = ring_.size();
        int w = 0;
        for (size_t k = start_[r]; k < start_[r + 1]; ++k) {
            const P& a = ring_[items_[k]];
            const P& b = ring_[(items_[k] + 1) % n];
            if (onSegment(p, a, b)) return 1;
            if (a.y <= p.y) {
                if (b.y > p.y && orient(a, b, p) > 0) ++w;
            } else if (b.y <= p.y && orient(a, b, p) < 0) {
                --w;
            }
        }
        return w != 0 ? 2 : 0;
    }

    int64_t minX() const { return x0_; }
    int64_t maxX() const { return x1_; }

private:
    const C::Path64& ring_;
    int64_t x0_, x1_, y0_, y1_, band_;
    std::vector<size_t> start_, items_;  // band -> its range in items_, which holds edge numbers
};

inline void collectSimple(const C::PolyPath64& node, std::vector<C::Path64>* outers, std::vector<C::Path64>* holes) {
    for (const auto& outer : node) {
        const bool positive = C::Area(outer->Polygon()) > 0;
        for (auto& loop : simpleLoops(outer->Polygon())) ((C::Area(loop) > 0) == positive ? outers : holes)->push_back(std::move(loop));
        for (const auto& hole : *outer) {
            const bool hpos = C::Area(hole->Polygon()) > 0;
            for (auto& loop : simpleLoops(hole->Polygon())) ((C::Area(loop) > 0) == hpos ? holes : outers)->push_back(std::move(loop));
            collectSimple(*hole, outers, holes);
        }
    }
}

inline MultiPolygon fromTree(const C::PolyTree64& tree, const Frame& f = Frame(Units{})) {
    std::vector<C::Path64> outers, holes;
    collectSimple(tree, &outers, &holes);
    MultiPolygon out;
    for (const auto& o : outers) out.push_back({toRing(o, f)});
    if (holes.empty()) return out;

    // Each hole to the smallest outline it lies in (a vertex off that outline's boundary);
    // of equal ones, the first. Holes are taken left to right by their first vertex, with the
    // outlines whose extent in x holds that vertex kept at hand: no other can hold the hole.
    const size_t none = outers.size();
    std::vector<RingLocator> locators;
    locators.reserve(outers.size());
    std::vector<double> areas;
    areas.reserve(outers.size());
    for (const auto& o : outers) {
        locators.emplace_back(o);
        areas.push_back(std::abs(C::Area(o)));
    }
    std::vector<size_t> byX(outers.size()), holeOrder(holes.size());
    for (size_t i = 0; i < byX.size(); ++i) byX[i] = i;
    for (size_t i = 0; i < holeOrder.size(); ++i) holeOrder[i] = i;
    std::sort(byX.begin(), byX.end(), [&](size_t a, size_t b) { return locators[a].minX() < locators[b].minX(); });
    std::sort(holeOrder.begin(), holeOrder.end(), [&](size_t a, size_t b) { return holes[a][0].x < holes[b][0].x; });

    std::vector<size_t> owner(holes.size(), none), open;
    size_t next = 0;
    for (const size_t hi : holeOrder) {
        const C::Path64& h = holes[hi];
        const int64_t x = h[0].x;
        while (next < byX.size() && locators[byX[next]].minX() <= x) open.push_back(byX[next++]);
        size_t best = none;
        for (size_t k = 0; k < open.size();) {
            const size_t i = open[k];
            if (locators[i].maxX() < x) {  // behind every hole still to come
                open[k] = open.back();
                open.pop_back();
                continue;
            }
            ++k;
            int side = 1;
            for (const P& p : h) {
                side = locators[i].side(p);
                if (side != 1) break;
            }
            if (side != 2) continue;
            if (best == none || areas[i] < areas[best] || (areas[i] == areas[best] && i < best)) best = i;
        }
        owner[hi] = best;
    }
    for (size_t hi = 0; hi < holes.size(); ++hi)
        if (owner[hi] != none) out[owner[hi]].push_back(toRing(holes[hi], f));
    return out;
}

}  // namespace wsiannotations::geometry::detail
