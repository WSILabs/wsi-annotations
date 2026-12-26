// Helpers shared by the geometry module's sources; not part of its interface.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <stdexcept>
#include <utility>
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

// Sorts items by cellOf(item), a number below top, least significant 11 bits first. Small
// lists go to std::sort.
template <typename T, typename F>
void radixSort(std::vector<T>* items, uint64_t top, const F& cellOf) {
    if (items->size() < 1024) {
        std::sort(items->begin(), items->end(), [&](const T& a, const T& b) { return cellOf(a) < cellOf(b); });
        return;
    }
    std::vector<T> other(items->size());
    for (int at = 0; at < 64 && (top >> at) != 0; at += 11) {
        std::vector<size_t> count(2049, 0);
        for (const T& it : *items) ++count[((cellOf(it) >> at) & 2047) + 1];
        for (size_t b = 0; b < 2048; ++b) count[b + 1] += count[b];
        for (const T& it : *items) other[count[(cellOf(it) >> at) & 2047]++] = it;
        items->swap(other);
    }
}

inline bool properlyCross(const P& a, const P& b, const P& c, const P& d) {
    return orient(a, b, c) * orient(a, b, d) < 0 && orient(c, d, a) * orient(c, d, b) < 0;
}

// Edges 0..n-1 (ends(i) gives edge i's two ends) in a grid of square cells about as wide as
// the edges are long on average, each edge in the cells it passes through, so an edge meets
// only the edges near it. Rings are curves, so they pass through few of the cells in their
// bounding box: only those are kept, as (cell, edge) items sorted by cell (a radix sort) and
// read in order, so memory is read in order too.
//
// visit(edges, inCell) is called for each cell an edge passes through, in order, with those
// edges (ascending) and inCell(p), whether point p lies in that cell: two edges that meet
// share a cell, and a point is in one cell only. n must be below 2^32.
template <typename Ends, typename Visit>
void edgeCells(size_t n, const Ends& ends, const Visit& visit) {
    if (n == 0) return;
    int64_t x0 = ends(0).first.x, x1 = x0, y0 = ends(0).first.y, y1 = y0;
    double travel = 0;  // the edges' lengths along their longer axis
    for (size_t i = 0; i < n; ++i) {
        const auto e = ends(i);
        for (const P& p : {e.first, e.second}) {
            x0 = std::min(x0, p.x), x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
        }
        travel += std::max(std::fabs(double(e.second.x - e.first.x)), std::fabs(double(e.second.y - e.first.y)));
    }
    // Cells of at least travel / n, a power of 2 so a coordinate's cell is a shift, and large
    // enough that cell numbers fit 32 bits. A closed ring travels at least twice its width and
    // its height, so there are at most n / 2 + 1 columns and rows: up to about 130,000 edges
    // the first size fits, and more edges get larger cells, a few more edges in each.
    int shift = 0;
    while (shift < 62 && double(int64_t(1) << shift) < travel / double(n)) ++shift;
    const auto cellsUpTo = [&](int sh) {  // above every cell number
        return (uint64_t((x1 - x0) >> sh) + 1) * (uint64_t((y1 - y0) >> sh) + 1);
    };
    while (cellsUpTo(shift) > (uint64_t(1) << 32)) ++shift;
    const int64_t cs = int64_t(1) << shift;
    const uint64_t rows = uint64_t((y1 - y0) >> shift) + 1;
    const auto key = [&](int64_t col, int64_t row) { return uint64_t(col) * rows + uint64_t(row); };

    // Calls f(column, row) with each cell edge i may pass through.
    const auto cellsOf = [&](size_t i, const auto& f) {
        const auto e = ends(i);
        const P& a = e.first;
        const P& b = e.second;
        const int64_t ex0 = std::min(a.x, b.x), ex1 = std::max(a.x, b.x), ey0 = std::min(a.y, b.y), ey1 = std::max(a.y, b.y);
        const int64_t c0 = (ex0 - x0) >> shift, c1 = (ex1 - x0) >> shift, r0 = (ey0 - y0) >> shift, r1 = (ey1 - y0) >> shift;
        if (c0 == c1 || r0 == r1) {  // one column or one row: its bounding box is its cells
            for (int64_t c = c0; c <= c1; ++c)
                for (int64_t r = r0; r <= r1; ++r) f(c, r);
            return;
        }
        // Column by column, the rows the edge covers there. y along the edge is taken in
        // floating point and widened by more than its error, so no cell is missed.
        const double dx = double(b.x - a.x), dy = double(b.y - a.y);
        const double margin = std::fabs(dy) * 0x1p-48 + 1;
        for (int64_t c = c0; c <= c1; ++c) {
            const int64_t xl = std::max(ex0, x0 + c * cs), xr = std::min(ex1, x0 + c * cs + (cs - 1));
            const double ya = dy * (double(xl - a.x) / dx), yb = dy * (double(xr - a.x) / dx);
            const int64_t lo = std::max(ey0, a.y + static_cast<int64_t>(std::floor(std::min(ya, yb) - margin)));
            const int64_t hi = std::min(ey1, a.y + static_cast<int64_t>(std::ceil(std::max(ya, yb) + margin)));
            for (int64_t r = (lo - y0) >> shift, re = (hi - y0) >> shift; r <= re; ++r) f(c, r);
        }
    };
    // The cell in the high 32 bits, the edge in the low 32.
    std::vector<uint64_t> items;
    items.reserve(2 * n);
    for (size_t i = 0; i < n; ++i) cellsOf(i, [&](int64_t col, int64_t row) { items.push_back(key(col, row) << 32 | i); });
    radixSort(&items, cellsUpTo(shift), [](uint64_t it) { return it >> 32; });
    std::vector<uint32_t> edges;  // the edges in the cell being read
    for (size_t g = 0; g < items.size();) {
        const uint64_t cell = items[g] >> 32;
        edges.clear();
        size_t e = g;
        for (; e < items.size() && (items[e] >> 32) == cell; ++e) edges.push_back(uint32_t(items[e]));
        visit(edges, [&](const P& p) { return key((p.x - x0) >> shift, (p.y - y0) >> shift) == cell; });
        g = e;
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
// The edges go into a grid of cells (edgeCells), so a vertex is tested against the edges
// near it. Rings of up to 16 points are checked vertex by edge.
//
// *repeats, when given, says whether the result has a repeated vertex (equal points fall in
// the same cell, so they're found on the way); without one it's its own only simple loop.
// *crosses, when given, says whether two edges of the ring cross (each passing from one side
// of the other to the other side): Clipper2 rounds the points where edges cross to its grid,
// which can leave a thin sliver crossing itself. Where they cross, the nearest grid point is
// then inserted into both edges too.
inline C::Path64 noded(const C::Path64& ring, bool* repeats = nullptr, bool* crosses = nullptr) {
    const size_t n = ring.size();
    if (repeats) *repeats = true;  // unless found otherwise
    if (crosses) *crosses = false;
    if (n < 3) return ring;
    const auto next = [n](size_t i) { return i + 1 == n ? 0 : i + 1; };
    std::vector<std::pair<size_t, P>> extra;  // (edge, a vertex to insert into it)
    // Whether two edges that aren't neighbors cross; if so, where goes into both.
    const auto crossing = [&](size_t i, size_t k) {
        if (k == i || next(i) == k || next(k) == i) return false;
        const P &a = ring[i], &b = ring[next(i)], &c = ring[k], &d = ring[next(k)];
        if (!properlyCross(a, b, c, d)) return false;
        const double ex = double(b.x - a.x), ey = double(b.y - a.y), fx = double(d.x - c.x), fy = double(d.y - c.y);
        const double t = (double(c.x - a.x) * fy - double(c.y - a.y) * fx) / (ex * fy - ey * fx);
        const P at{a.x + static_cast<int64_t>(std::llround(t * ex)), a.y + static_cast<int64_t>(std::llround(t * ey))};
        extra.emplace_back(i, at);
        extra.emplace_back(k, at);
        return true;
    };
    if (n <= 16) {  // small: each vertex against each edge, with nothing to set up
        bool touched = false;
        for (size_t v = 0; v < n && !touched; ++v)
            for (size_t i = 0; i < n && !touched; ++i) {
                const size_t j = next(i);
                if (v == i || v == j) continue;
                touched = ring[v] == ring[i] || onSegment(ring[v], ring[i], ring[j]);
            }
        if (crosses)
            for (size_t i = 0; i < n; ++i)
                for (size_t k = i + 2; k < n; ++k) *crosses |= crossing(i, k);
        if (!touched && extra.empty()) {
            if (repeats) *repeats = false;
            return ring;
        }  // else as any ring, below
    }
    if (n <= 16) extra.clear();  // the crossings are found again below
    bool repeated = false;
    // Every vertex is in a cell of the edge it starts, so it's tested in that cell against the
    // edges there.
    const auto visit = [&](const std::vector<uint32_t>& edges, const auto& inCell) {
        for (const uint32_t v : edges) {
            const P& p = ring[v];
            if (!inCell(p)) continue;
            for (const uint32_t i : edges) {
                const P& a = ring[i];
                const P& b = ring[next(i)];
                if (p == a || p == b) {
                    repeated |= (p == a && i != v) || (p == b && next(i) != v);
                    continue;
                }
                if (onSegment(p, a, b)) extra.emplace_back(i, p);
            }
        }
        // A pair of edges in several cells is found in each; the repeats go below.
        if (crosses)
            for (size_t x = 0; x < edges.size(); ++x)
                for (size_t y = x + 1; y < edges.size(); ++y) *crosses |= crossing(edges[x], edges[y]);
    };
    edgeCells(n, [&](size_t i) { return std::pair<const P&, const P&>(ring[i], ring[next(i)]); }, visit);
    if (repeats) *repeats = repeated || !extra.empty();  // an inserted vertex repeats one
    if (extra.empty()) return ring;
    // By edge, and along each edge from its start.
    std::sort(extra.begin(), extra.end(), [&](const std::pair<size_t, P>& u, const std::pair<size_t, P>& w) {
        if (u.first != w.first) return u.first < w.first;
        const P& a = ring[u.first];
        return std::llabs(u.second.x - a.x) + std::llabs(u.second.y - a.y) <
               std::llabs(w.second.x - a.x) + std::llabs(w.second.y - a.y);
    });
    extra.erase(std::unique(extra.begin(), extra.end()), extra.end());
    C::Path64 out;
    out.reserve(n + extra.size());
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) {
        out.push_back(ring[i]);
        for (; k < extra.size() && extra[k].first == i; ++k) out.push_back(extra[k].second);
    }
    return out;
}

inline std::vector<C::Path64> simpleLoops(const C::Path64& input, bool* crosses = nullptr) {
    bool repeats = true;
    const C::Path64 ring = noded(input, &repeats, crosses);
    const size_t n = ring.size();
    if (!repeats) return {ring};  // n >= 3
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

// A ring's simple loops (simpleLoops), each turning the way the ring does or the other way.
//
// A ring crossing itself (a thin sliver whose crossings Clipper2 rounded to its grid) is first
// united on its own with the fill rule of its turn, Positive or Negative: what's inside it once,
// the way it turns, is kept as its own, and a lobe turning the other way, which only adds to
// the fill around it, goes. Clipper2 doesn't split edges this close to parallel where they
// cross, so the crossings go in as vertices first (noded). That rounds them to the grid too,
// which can leave a new crossing, so this is tried a few times.
inline std::vector<C::Path64> untangledLoops(const C::Path64& ring, int tries = 3) {
    bool crosses = false;
    std::vector<C::Path64> loops = simpleLoops(ring, tries > 0 ? &crosses : nullptr);
    if (!crosses) return loops;
    const bool positive = C::Area(ring) > 0;
    C::Paths64 parts = C::Union(C::Paths64{noded(ring, nullptr, &crosses)}, positive ? C::FillRule::Positive : C::FillRule::Negative);
    loops.clear();
    for (C::Path64& part : parts) {
        // Clipper2 gives outlines turning positively: turn them back the ring's way.
        if (!positive) std::reverse(part.begin(), part.end());
        for (C::Path64& loop : untangledLoops(part, tries - 1)) loops.push_back(std::move(loop));
    }
    return loops;
}

// The rings of a Clipper2 tree, split into simple loops (simpleLoops), as outlines and holes.
//
// A ring's role is where the fill changes across it, by NonZero winding over the tree (each
// ring adds 1 turning the way outlines do, -1 the other way), not its level: an offset can
// put a ring turning the way outlines do at a hole's level, a sliver inside the filled area.
// It would punch a hole there, but it changes nothing (2 is filled, as 1 is), so it's
// dropped, as is any ring the fill doesn't change across (#78).
//
// A hole whose outline is a ring of its own (not split) is that outline's; the others, holes
// of split outlines and the inward loops of split rings, are found by fromTree.
struct Collected {
    static constexpr size_t kNone = static_cast<size_t>(-1);
    std::vector<C::Path64> outers, holes;
    std::vector<size_t> owner;  // each hole's outer, or kNone to be found
};

// parentWinding: the winding just inside node's ring (0 for the tree); parentOuter: the outer
// whose polygon holds the region just inside it, when that's known.
inline void collectSimple(const C::PolyPath64& node, int parentWinding, size_t parentOuter, Collected* out) {
    for (const auto& child : node) {
        const C::Path64& ring = child->Polygon();
        const double a = C::Area(ring);
        const int winding = parentWinding + (a > 0 ? 1 : a < 0 ? -1 : 0);
        const bool was = parentWinding != 0, filled = winding != 0;
        if (was == filled) {  // not a boundary
            collectSimple(*child, winding, filled ? parentOuter : Collected::kNone, out);
            continue;
        }
        std::vector<C::Path64> loops = untangledLoops(ring);
        const bool whole = loops.size() == 1;
        size_t inner = Collected::kNone;  // the outer holding the region inside this ring
        for (auto& loop : loops) {
            // Loops turning the way the ring does keep its role; the others take the opposite.
            const bool asRing = (C::Area(loop) > 0) == (a > 0);
            if (asRing == filled) {
                if (whole) inner = out->outers.size();
                out->outers.push_back(std::move(loop));
            } else {
                out->owner.push_back(asRing ? parentOuter : Collected::kNone);
                out->holes.push_back(std::move(loop));
            }
        }
        collectSimple(*child, winding, inner, out);
    }
}

inline MultiPolygon fromTree(const C::PolyTree64& tree, const Frame& f = Frame(Units{})) {
    Collected c;
    collectSimple(tree, 0, Collected::kNone, &c);
    const std::vector<C::Path64>& outers = c.outers;
    const std::vector<C::Path64>& holes = c.holes;
    std::vector<size_t>& owner = c.owner;
    MultiPolygon out;
    for (const auto& o : outers) out.push_back({toRing(o, f)});
    if (holes.empty()) return out;

    // Each hole still without an outline to the smallest outline it lies in (a vertex off that
    // outline's boundary); of equal ones, the first. Holes are taken left to right by their
    // first vertex, with the outlines whose extent in x holds that vertex kept at hand: no
    // other can hold the hole.
    std::vector<size_t> holeOrder;
    for (size_t i = 0; i < holes.size(); ++i)
        if (owner[i] == Collected::kNone) holeOrder.push_back(i);
    if (!holeOrder.empty()) {
        const size_t none = outers.size();
        std::vector<RingLocator> locators;
        locators.reserve(outers.size());
        std::vector<double> areas;
        areas.reserve(outers.size());
        for (const auto& o : outers) {
            locators.emplace_back(o);
            areas.push_back(std::abs(C::Area(o)));
        }
        std::vector<size_t> byX(outers.size());
        for (size_t i = 0; i < byX.size(); ++i) byX[i] = i;
        std::sort(byX.begin(), byX.end(), [&](size_t a, size_t b) { return locators[a].minX() < locators[b].minX(); });
        std::sort(holeOrder.begin(), holeOrder.end(), [&](size_t a, size_t b) { return holes[a][0].x < holes[b][0].x; });

        std::vector<size_t> open;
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
            owner[hi] = best == none ? Collected::kNone : best;
        }
    }
    for (size_t hi = 0; hi < holes.size(); ++hi)
        if (owner[hi] != Collected::kNone) out[owner[hi]].push_back(toRing(holes[hi], f));
    return out;
}

}  // namespace wsiannotations::geometry::detail
