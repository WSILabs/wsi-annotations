// Predicates, distance and bulk selection (operations.md, P1 and P2).
//
// Decided on the 1/256 px grid the operations use. Orientation tests are exact there
// (64-bit products for coordinates up to about 8 million px, 128-bit beyond where the
// compiler has it). Where a question turns on boundaries running along each other (does
// a line lie on an area's edge?), one grid unit counts as touching: covers() tests
// against the shape grown by one unit, interiors against the area shrunk by one.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

#include "internal.hpp"

namespace wsiannotations::geometry {

using namespace detail;

namespace {

using P = C::Point64;

// ---- exact primitives on the grid ----

// Sign of (b - a) x (c - a).
int orient(const P& a, const P& b, const P& c) {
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

bool between(int64_t v, int64_t a, int64_t b) { return std::min(a, b) <= v && v <= std::max(a, b); }

bool onSegment(const P& p, const P& a, const P& b) {
    return between(p.x, a.x, b.x) && between(p.y, a.y, b.y) && orient(a, b, p) == 0;
}

bool segmentsIntersect(const P& a, const P& b, const P& c, const P& d) {
    const int o1 = orient(a, b, c), o2 = orient(a, b, d), o3 = orient(c, d, a), o4 = orient(c, d, b);
    if (o1 * o2 < 0 && o3 * o4 < 0) return true;  // a proper crossing
    if (o1 == 0 && onSegment(c, a, b)) return true;
    if (o2 == 0 && onSegment(d, a, b)) return true;
    if (o3 == 0 && onSegment(a, c, d)) return true;
    if (o4 == 0 && onSegment(b, c, d)) return true;
    return false;
}

struct Box {
    int64_t x0 = std::numeric_limits<int64_t>::max(), y0 = x0;
    int64_t x1 = std::numeric_limits<int64_t>::min(), y1 = x1;
    void add(const P& p) {
        x0 = std::min(x0, p.x);
        y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x);
        y1 = std::max(y1, p.y);
    }
    bool empty() const { return x0 > x1; }
    bool overlaps(const Box& o, int64_t pad = 0) const {
        return !empty() && !o.empty() && x0 - pad <= o.x1 && o.x0 <= x1 + pad && y0 - pad <= o.y1 && o.y0 <= y1 + pad;
    }
    bool holds(const Box& o, int64_t pad = 0) const {
        return !empty() && !o.empty() && x0 - pad <= o.x0 && o.x1 <= x1 + pad && y0 - pad <= o.y0 && o.y1 <= y1 + pad;
    }
};

// A segment of a line or of an area's ring. For lines, whether its ends are the line's
// ends (its boundary, when the line is open).
struct Seg {
    P a, b;
    int64_t x0, x1, y0, y1;
    bool lineStart = false, lineEnd = false;
    bool fromLine = false;
};

Seg makeSeg(const P& a, const P& b) {
    return {a, b, std::min(a.x, b.x), std::max(a.x, b.x), std::min(a.y, b.y), std::max(a.y, b.y)};
}

// Areas indexed for point location: each edge registered in the horizontal stripes it
// spans, so a point looks only at edges near its y.
class AreaIndex {
public:
    enum Where { Outside, Boundary, Inside };

    AreaIndex() = default;
    explicit AreaIndex(const C::Paths64& paths) {
        for (const auto& path : paths)
            for (size_t i = 0; i < path.size(); ++i) {
                edges_.push_back(makeSeg(path[i], path[(i + 1) % path.size()]));
                box_.add(path[i]);
            }
        if (edges_.empty()) return;
        const size_t n = std::clamp<size_t>(edges_.size() / 4, 1, 4096);
        height_ = (box_.y1 - box_.y0) / int64_t(n) + 1;
        stripes_.resize(n);
        for (uint32_t i = 0; i < edges_.size(); ++i)
            for (size_t s = stripe(edges_[i].y0); s <= stripe(edges_[i].y1); ++s) stripes_[s].push_back(i);
    }

    bool empty() const { return edges_.empty(); }

    Where locate(const P& p) const {
        if (edges_.empty() || p.x < box_.x0 || p.x > box_.x1 || p.y < box_.y0 || p.y > box_.y1) return Outside;
        int winding = 0;
        for (uint32_t i : stripes_[stripe(p.y)]) {
            const P& a = edges_[i].a;
            const P& b = edges_[i].b;
            if (onSegment(p, a, b)) return Boundary;
            if (a.y <= p.y) {
                if (b.y > p.y && orient(a, b, p) > 0) ++winding;
            } else if (b.y <= p.y && orient(a, b, p) < 0) {
                --winding;
            }
        }
        return winding != 0 ? Inside : Outside;
    }

private:
    size_t stripe(int64_t y) const { return size_t((y - box_.y0) / height_); }

    std::vector<Seg> edges_;
    std::vector<std::vector<uint32_t>> stripes_;
    Box box_;
    int64_t height_ = 1;
};

C::Paths64 offsetPaths(const C::Paths64& closed, const C::Paths64& open, const std::vector<P>& points, double delta) {
    C::ClipperOffset co(2.0, 0);
    if (!closed.empty()) co.AddPaths(closed, C::JoinType::Round, C::EndType::Polygon);
    if (!open.empty()) co.AddPaths(open, C::JoinType::Round, C::EndType::Round);
    for (const P& p : points) co.AddPath(C::Path64{p}, C::JoinType::Round, C::EndType::Round);
    C::Paths64 out;
    co.Execute(delta, out);
    return out;
}

double pathsArea(const C::Paths64& paths) {
    double a = 0;
    for (const auto& p : paths) a += C::Area(p);
    return a;
}

// A shape on the grid, with what predicates need about it, some of it made on first use.
struct Prepared {
    std::vector<P> points;
    C::Paths64 lines;
    C::Paths64 areas;      // normalized: outers positive, holes negative
    std::vector<Seg> segs;      // lines' and areas' edges, sorted by x0
    std::vector<Seg> lineSegs;  // just the lines', sorted by x0
    Box box;
    AreaIndex areaIndex;

    explicit Prepared(const Shape& s) {
        const Frame px{Units{}};
        for (const Point& p : s.points) points.push_back(toPoint(p));
        for (const Line& l : s.lines)
            if (!l.empty()) lines.push_back(toPath(l, false, px));
        areas = toPaths(s.areas, px);
        for (const P& p : points) box.add(p);
        for (const auto& l : lines) {
            for (const P& p : l) box.add(p);
            for (size_t i = 0; i + 1 < l.size(); ++i) {
                Seg g = makeSeg(l[i], l[i + 1]);
                g.fromLine = true;
                const bool open = !(l.front() == l.back());
                g.lineStart = open && i == 0;
                g.lineEnd = open && i + 2 == l.size();
                segs.push_back(g);
            }
            if (l.size() == 1) {  // a one-point line acts as a point
                Seg g = makeSeg(l[0], l[0]);
                g.fromLine = true;
                g.lineStart = g.lineEnd = true;
                segs.push_back(g);
            }
        }
        for (const auto& path : areas)
            for (size_t i = 0; i < path.size(); ++i) {
                segs.push_back(makeSeg(path[i], path[(i + 1) % path.size()]));
                box.add(path[i]);
            }
        std::sort(segs.begin(), segs.end(), [](const Seg& a, const Seg& b) { return a.x0 < b.x0; });
        for (const Seg& g : segs)
            if (g.fromLine) lineSegs.push_back(g);
        if (!areas.empty()) areaIndex = AreaIndex(areas);
    }

    bool empty() const { return points.empty() && lines.empty() && areas.empty(); }

    // Everything as area, grown by one grid unit: what covers() tests against.
    const AreaIndex& thick() const {
        if (!thick_) {
            thickPaths_ = offsetPaths(areas, lines, points, 1);
            thick_ = std::make_unique<AreaIndex>(thickPaths_);
        }
        return *thick_;
    }
    const C::Paths64& thickPaths() const {
        thick();
        return thickPaths_;
    }
    // The areas shrunk by one grid unit: their interior, for interior tests.
    const C::Paths64& shrunk() const {
        if (!shrunkReady_) {
            shrunk_ = areas.empty() ? C::Paths64{} : offsetPaths(areas, {}, {}, -1);
            shrunkReady_ = true;
        }
        return shrunk_;
    }

private:
    mutable std::unique_ptr<AreaIndex> thick_;
    mutable C::Paths64 thickPaths_, shrunk_;
    mutable bool shrunkReady_ = false;
};

// 0 outside, 1 on the boundary, 2 inside (a point's interior is the point; a line's is all
// but its ends, when open).
int locate(const P& p, const Prepared& s) {
    int where = 0;
    for (const P& q : s.points)
        if (q == p) return 2;
    const auto end = std::upper_bound(s.lineSegs.begin(), s.lineSegs.end(), p.x,
                                      [](int64_t x, const Seg& g) { return x < g.x0; });
    for (auto it = s.lineSegs.begin(); it != end; ++it) {
        const Seg& g = *it;
        if (p.x > g.x1 || !onSegment(p, g.a, g.b)) continue;
        if ((g.lineStart && p == g.a) || (g.lineEnd && p == g.b)) where = std::max(where, 1);
        else return 2;
    }
    switch (s.areaIndex.locate(p)) {
    case AreaIndex::Inside: return 2;
    case AreaIndex::Boundary: return std::max(where, 1);
    default: return where;
    }
}

// Calls f(a, b) for segment pairs whose boxes overlap; stops when f returns true.
template <typename F>
bool anySegmentPair(const std::vector<Seg>& A, const std::vector<Seg>& B, F f) {
    if (A.empty() || B.empty()) return false;
    for (const Seg& a : A) {
        const auto end = std::upper_bound(B.begin(), B.end(), a.x1, [](int64_t x, const Seg& s) { return x < s.x0; });
        for (auto it = B.begin(); it != end; ++it)
            if (it->x1 >= a.x0 && it->y1 >= a.y0 && it->y0 <= a.y1 && f(a, *it)) return true;
    }
    return false;
}

// One vertex of each of b's parts, for "is a part of b wholly inside a".
std::vector<P> representatives(const Prepared& s) {
    std::vector<P> out = s.points;
    for (const auto& l : s.lines)
        if (!l.empty()) out.push_back(l.front());
    for (const auto& a : s.areas)
        if (!a.empty()) out.push_back(a.front());
    return out;
}

bool intersects(const Prepared& a, const Prepared& b) {
    if (!a.box.overlaps(b.box)) return false;
    if (anySegmentPair(a.segs, b.segs, [](const Seg& s, const Seg& t) { return segmentsIntersect(s.a, s.b, t.a, t.b); }))
        return true;
    for (const P& p : representatives(b))
        if (locate(p, a)) return true;
    for (const P& p : representatives(a))
        if (locate(p, b)) return true;
    return false;
}

// Is the point where two touching segments meet a line's end (its boundary)?
bool isLineBoundary(const P& p, const Seg& s) { return (s.lineStart && p == s.a) || (s.lineEnd && p == s.b); }

// Do the interiors of two lines meet? (A crossing, an overlap, or a touch away from their
// ends.)
bool lineInteriorsMeet(const Seg& s, const Seg& t) {
    const int o1 = orient(s.a, s.b, t.a), o2 = orient(s.a, s.b, t.b);
    const int o3 = orient(t.a, t.b, s.a), o4 = orient(t.a, t.b, s.b);
    if (o1 * o2 < 0 && o3 * o4 < 0) return true;  // a proper crossing: inside both
    if (o1 == 0 && o2 == 0) {                      // collinear: overlap of positive length?
        const bool vertical = s.x0 == s.x1 && t.x0 == t.x1;
        const int64_t lo = vertical ? std::max(s.y0, t.y0) : std::max(s.x0, t.x0);
        const int64_t hi = vertical ? std::min(s.y1, t.y1) : std::min(s.x1, t.x1);
        if (lo < hi) return true;
    }
    // A touch: at an end of one segment that lies on the other.
    for (const P& p : {s.a, s.b})
        if (onSegment(p, t.a, t.b) && !isLineBoundary(p, s) && !isLineBoundary(p, t)) return true;
    for (const P& p : {t.a, t.b})
        if (onSegment(p, s.a, s.b) && !isLineBoundary(p, s) && !isLineBoundary(p, t)) return true;
    return false;
}

// Open paths of `lines` that fall inside `areas`.
bool linesEnter(const C::Paths64& lines, const C::Paths64& areas) {
    if (lines.empty() || areas.empty()) return false;
    C::Clipper64 c;
    c.AddOpenSubject(lines);
    c.AddClip(areas);
    C::Paths64 closed, open;
    c.Execute(C::ClipType::Intersection, C::FillRule::NonZero, closed, open);
    for (const auto& p : open)
        if (p.size() >= 2) return true;
    return false;
}

bool interiorsMeet(const Prepared& a, const Prepared& b) {
    if (!a.box.overlaps(b.box)) return false;
    for (const P& p : b.points)
        if (locate(p, a) == 2) return true;
    for (const P& p : a.points)
        if (locate(p, b) == 2) return true;
    if (anySegmentPair(a.lineSegs, b.lineSegs, lineInteriorsMeet)) return true;
    if (linesEnter(b.lines, a.shrunk()) || linesEnter(a.lines, b.shrunk())) return true;
    if (!a.areas.empty() && !b.areas.empty()) {
        const C::Paths64 both = C::Intersect(a.areas, b.areas, C::FillRule::NonZero);
        if (std::abs(pathsArea(both)) > 0) return true;
    }
    return false;
}

bool covers(const Prepared& a, const Prepared& b) {
    if (a.empty() || b.empty() || !a.box.holds(b.box, 1)) return false;
    const AreaIndex& thick = a.thick();
    for (const P& p : b.points)
        if (!locate(p, a) && thick.locate(p) == AreaIndex::Outside) return false;
    for (const auto& l : b.lines)
        for (const P& p : l)
            if (thick.locate(p) == AreaIndex::Outside) return false;
    if (!b.lines.empty()) {
        C::Clipper64 c;
        c.AddOpenSubject(b.lines);
        c.AddClip(a.thickPaths());
        C::Paths64 closed, open;
        c.Execute(C::ClipType::Difference, C::FillRule::NonZero, closed, open);
        for (const auto& p : open)
            if (p.size() >= 2) return false;
    }
    if (!b.areas.empty()) {
        const C::Paths64 rest = C::Difference(b.areas, a.thickPaths(), C::FillRule::NonZero);
        if (std::abs(pathsArea(rest)) > 0) return false;
    }
    return true;
}

bool contains(const Prepared& a, const Prepared& b) { return covers(a, b) && interiorsMeet(a, b); }

bool test(Predicate pred, const Prepared& item, const Prepared& region) {
    switch (pred) {
    case Predicate::Intersects: return intersects(item, region);
    case Predicate::Disjoint: return !intersects(item, region);
    case Predicate::Touches: return intersects(item, region) && !interiorsMeet(item, region);
    case Predicate::Within: return contains(region, item);
    case Predicate::CoveredBy: return covers(region, item);
    case Predicate::Contains: return contains(item, region);
    case Predicate::Covers: return covers(item, region);
    case Predicate::Equals: return covers(item, region) && covers(region, item);
    case Predicate::DWithin: break;
    }
    return false;
}

// ---- distance, in working units (pixels, or µm space) ----

struct DPoint {
    double x, y;
};

struct Closest {
    DPoint a{}, b{};
    double d2 = std::numeric_limits<double>::infinity();
    void offer(const DPoint& p, const DPoint& q) {
        const double dx = p.x - q.x, dy = p.y - q.y, v = dx * dx + dy * dy;
        if (v < d2) {
            d2 = v;
            a = p;
            b = q;
        }
    }
};

DPoint nearestOnSegment(const DPoint& p, const DPoint& a, const DPoint& b) {
    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    if (len2 == 0) return a;
    const double t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.0, 1.0);
    return {a.x + t * dx, a.y + t * dy};
}

// A shape's points and segments in working units.
struct Parts {
    std::vector<DPoint> points;
    std::vector<std::pair<DPoint, DPoint>> segs;
};

Parts partsOf(const Shape& s, const Frame& f) {
    Parts out;
    auto in = [&](const Point& p) {
        const Point q = f.in(p);
        return DPoint{q.x, q.y};
    };
    for (const Point& p : s.points) out.points.push_back(in(p));
    for (const Line& l : s.lines) {
        if (l.size() == 1) out.points.push_back(in(l[0]));
        for (size_t i = 0; i + 1 < l.size(); ++i) out.segs.push_back({in(l[i]), in(l[i + 1])});
    }
    for (const Polygon& poly : s.areas)
        for (const Ring& r : poly)
            for (size_t i = 0; i + 1 < r.size() || (i + 1 == r.size() && !(r.front() == r.back())); ++i)
                out.segs.push_back({in(r[i]), in(r[(i + 1) % r.size()])});
    return out;
}

Closest closest(const Parts& a, const Parts& b) {
    Closest c;
    for (const DPoint& p : a.points) {
        for (const DPoint& q : b.points) c.offer(p, q);
        for (const auto& [s, t] : b.segs) c.offer(p, nearestOnSegment(p, s, t));
    }
    for (const auto& [s, t] : a.segs) {
        for (const DPoint& q : b.points) c.offer(nearestOnSegment(q, s, t), q);
        for (const auto& [u, v] : b.segs) {  // apart (they don't intersect): an end is closest
            c.offer(s, nearestOnSegment(s, u, v));
            c.offer(t, nearestOnSegment(t, u, v));
            c.offer(nearestOnSegment(u, s, t), u);
            c.offer(nearestOnSegment(v, s, t), v);
        }
    }
    return c;
}

// A point both shapes share, when they intersect: for nearestPoints.
std::optional<Point> sharedPoint(const Shape& sa, const Shape& sb, const Prepared& a, const Prepared& b) {
    for (const P& p : representatives(b))
        if (locate(p, a)) return fromPoint(p);
    for (const P& p : representatives(a))
        if (locate(p, b)) return fromPoint(p);
    std::optional<Point> hit;
    anySegmentPair(a.segs, b.segs, [&](const Seg& s, const Seg& t) {
        if (!segmentsIntersect(s.a, s.b, t.a, t.b)) return false;
        for (const P& p : {s.a, s.b})
            if (onSegment(p, t.a, t.b)) {
                hit = fromPoint(p);
                return true;
            }
        for (const P& p : {t.a, t.b})
            if (onSegment(p, s.a, s.b)) {
                hit = fromPoint(p);
                return true;
            }
        // A proper crossing: where the lines through them meet.
        const double x1 = double(s.a.x), y1 = double(s.a.y), x2 = double(s.b.x), y2 = double(s.b.y);
        const double x3 = double(t.a.x), y3 = double(t.a.y), x4 = double(t.b.x), y4 = double(t.b.y);
        const double den = (x1 - x2) * (y3 - y4) - (y1 - y2) * (x3 - x4);
        const double u = ((x1 - x3) * (y3 - y4) - (y1 - y3) * (x3 - x4)) / den;
        hit = Point{(x1 + u * (x2 - x1)) / kScale, (y1 + u * (y2 - y1)) / kScale};
        return true;
    });
    (void)sa;
    (void)sb;
    return hit;
}

// The shape grown by `d` (round), as areas in pixels: everything within d of it, to within
// Clipper2's arc tolerance (round joins sit 0.2% inside the true circle).
Shape grown(const Shape& s, double d, const Units& units) {
    const Frame f(units);
    C::Paths64 lines;
    std::vector<P> points;
    for (const Line& l : s.lines)
        if (!l.empty()) lines.push_back(toPath(l, false, f));
    for (const Point& p : s.points) points.push_back(toPoint(f.in(p)));
    C::ClipperOffset co(2.0, 0);
    const C::Paths64 areas = toPaths(s.areas, f);
    if (!areas.empty()) co.AddPaths(C::Union(areas, C::FillRule::NonZero), C::JoinType::Round, C::EndType::Polygon);
    if (!lines.empty()) co.AddPaths(lines, C::JoinType::Round, C::EndType::Round);
    for (const P& p : points) co.AddPath(C::Path64{p}, C::JoinType::Round, C::EndType::Round);
    C::PolyTree64 tree;
    co.Execute(f.distance(d) * kScale, tree);
    Shape out;
    out.areas = fromTree(tree, f);
    return out;
}

}  // namespace

bool intersects(const Shape& a, const Shape& b) { return intersects(Prepared(a), Prepared(b)); }
bool disjoint(const Shape& a, const Shape& b) { return !intersects(a, b); }
bool touches(const Shape& a, const Shape& b) {
    const Prepared pa(a), pb(b);
    return intersects(pa, pb) && !interiorsMeet(pa, pb);
}
bool contains(const Shape& a, const Shape& b) { return contains(Prepared(a), Prepared(b)); }
bool within(const Shape& a, const Shape& b) { return contains(b, a); }
bool covers(const Shape& a, const Shape& b) { return covers(Prepared(a), Prepared(b)); }
bool coveredBy(const Shape& a, const Shape& b) { return covers(b, a); }
bool equals(const Shape& a, const Shape& b) {
    const Prepared pa(a), pb(b);
    return covers(pa, pb) && covers(pb, pa);
}

NearestPoints nearestPoints(const Shape& a, const Shape& b, const Units& units) {
    if (a.empty() || b.empty()) throw std::invalid_argument("distance to an empty geometry");
    const Prepared pa(a), pb(b);
    if (intersects(pa, pb)) {
        const Point p = sharedPoint(a, b, pa, pb).value_or(Point{});
        return {p, p, 0};
    }
    const Frame f(units);
    const Closest c = closest(partsOf(a, f), partsOf(b, f));
    return {f.out({c.a.x, c.a.y}), f.out({c.b.x, c.b.y}), std::sqrt(c.d2) * f.unit};
}

double distance(const Shape& a, const Shape& b, const Units& units) { return nearestPoints(a, b, units).distance; }

bool dwithin(const Shape& a, const Shape& b, double d, const Units& units) {
    if (!std::isfinite(d)) throw std::invalid_argument("the distance isn't a finite number");
    return d >= 0 && distance(a, b, units) <= d;
}

std::vector<size_t> select(const std::vector<Shape>& items, Predicate pred, const Shape& region, double d,
                           const Units& units) {
    std::vector<size_t> out;
    const Prepared r(region);
    if (pred == Predicate::DWithin) {
        if (!std::isfinite(d)) throw std::invalid_argument("the distance isn't a finite number");
        if (d < 0 || region.empty()) return out;
        if (d == 0) return select(items, Predicate::Intersects, region);
        // Within the region grown by just under d: certainly within d. Outside the region
        // grown by just over d: certainly not. Only the thin shell between needs an exact
        // distance.
        const Prepared inner(grown(region, d * 0.999, units)), outer(grown(region, d * 1.003, units));
        const Frame f(units);
        const Parts regionParts = partsOf(region, f);
        const double limit = d / f.unit;
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].empty()) continue;
            const Prepared it(items[i]);
            if (!it.box.overlaps(outer.box) || !intersects(it, outer)) continue;
            if (intersects(it, inner) || intersects(it, r) ||
                std::sqrt(closest(partsOf(items[i], f), regionParts).d2) <= limit)
                out.push_back(i);
        }
        return out;
    }
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].empty()) continue;
        const Prepared it(items[i]);
        bool ok;
        if (!it.box.overlaps(r.box, 1)) ok = pred == Predicate::Disjoint;
        else ok = test(pred, it, r);
        if (ok) out.push_back(i);
    }
    return out;
}

}  // namespace wsiannotations::geometry
