#include "wsiannotations/geometry.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

#include "clipper2/clipper.h"

namespace wsiannotations::geometry {

namespace C = Clipper2Lib;

namespace {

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

C::Point64 toPoint(const Point& p) { return {std::llround(p.x * kScale), std::llround(p.y * kScale)}; }
Point fromPoint(const C::Point64& q) { return {double(q.x) / kScale, double(q.y) / kScale}; }

C::Path64 toPath(const std::vector<Point>& pts, bool closed, const Frame& f) {
    size_t n = pts.size();
    if (closed && n > 1 && pts.front() == pts.back()) --n;  // Clipper rings are implicitly closed
    C::Path64 p;
    p.reserve(n);
    for (size_t i = 0; i < n; ++i) p.push_back(toPoint(f.in(pts[i])));
    return p;
}

Ring toRing(const C::Path64& p, const Frame& f) {
    Ring r;
    r.reserve(p.size() + 1);
    for (const C::Point64& q : p) r.push_back(f.out(fromPoint(q)));
    if (!r.empty()) r.push_back(r.front());
    return r;
}

// Each polygon read even-odd on its own (so ring orientation doesn't matter), giving
// consistently oriented paths: exteriors positive, holes negative. The result is meant for
// NonZero, which then unions overlapping polygons and keeps holes open.
C::Paths64 toPaths(const MultiPolygon& mp, const Frame& f = Frame(Units{})) {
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
void collect(const C::PolyPath64& node, const Frame& f, MultiPolygon* out) {
    for (const auto& outer : node) {
        Polygon poly{toRing(outer->Polygon(), f)};
        for (const auto& hole : *outer) {
            poly.push_back(toRing(hole->Polygon(), f));
            collect(*hole, f, out);
        }
        out->push_back(std::move(poly));
    }
}

MultiPolygon fromTree(const C::PolyTree64& tree, const Frame& f = Frame(Units{})) {
    MultiPolygon out;
    collect(tree, f, &out);
    return out;
}

MultiPolygon boolean(C::ClipType ct, const MultiPolygon& a, const MultiPolygon& b) {
    C::Clipper64 c;
    c.AddSubject(toPaths(a));
    c.AddClip(toPaths(b));
    C::PolyTree64 tree;
    c.Execute(ct, C::FillRule::NonZero, tree);
    return fromTree(tree);
}

C::JoinType joinType(Join j) {
    switch (j) {
    case Join::Miter: return C::JoinType::Miter;
    case Join::Square: return C::JoinType::Square;
    case Join::Bevel: return C::JoinType::Bevel;
    default: return C::JoinType::Round;
    }
}

C::EndType endType(End e) {
    switch (e) {
    case End::Flat: return C::EndType::Butt;
    case End::Square: return C::EndType::Square;
    default: return C::EndType::Round;
    }
}

// Round joins: Clipper's default (0) keeps the arc within 0.2% of the offset distance,
// about 50 segments per full turn at any size. As openscope-qt.
constexpr double kArcTolerance = 0;

void requireFinite(double v, const char* what) {
    if (!std::isfinite(v)) throw std::invalid_argument(std::string(what) + " isn't a finite number");
}

}  // namespace

Units Units::microns(double mppX, double mppY) {
    if (!(mppX > 0) || !(mppY > 0) || !std::isfinite(mppX) || !std::isfinite(mppY))
        throw std::invalid_argument("µm per pixel must be positive in x and y");
    return {mppX, mppY};
}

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
    return fromTree(tree);
}

MultiPolygon difference(const MultiPolygon& a, const MultiPolygon& b) { return boolean(C::ClipType::Difference, a, b); }
MultiPolygon intersection(const MultiPolygon& a, const MultiPolygon& b) {
    return boolean(C::ClipType::Intersection, a, b);
}
MultiPolygon symmetricDifference(const MultiPolygon& a, const MultiPolygon& b) {
    return boolean(C::ClipType::Xor, a, b);
}

MultiPolygon offset(const MultiPolygon& a, double distance, const OffsetOptions& o) {
    requireFinite(distance, "the offset distance");
    const Frame f(o.units);
    // Union first, so overlapping polygons grow as one shape.
    C::Paths64 paths = C::Union(toPaths(a, f), C::FillRule::NonZero);
    C::PolyTree64 tree;
    if (distance == 0) {
        C::Clipper64 c;
        c.AddSubject(paths);
        c.Execute(C::ClipType::Union, C::FillRule::NonZero, tree);
        return fromTree(tree, f);
    }
    C::ClipperOffset co(o.miterLimit, kArcTolerance);
    co.AddPaths(paths, joinType(o.join), C::EndType::Polygon);
    co.Execute(f.distance(distance) * kScale, tree);
    return fromTree(tree, f);
}

MultiPolygon buffer(const Line& line, double distance, const BufferOptions& o) {
    requireFinite(distance, "the buffer distance");
    if (line.size() < 2 || distance <= 0) return {};
    const Frame f(o.units);
    C::ClipperOffset co(o.miterLimit, kArcTolerance);
    co.AddPath(toPath(line, false, f), joinType(o.join), endType(o.end));
    C::PolyTree64 tree;
    co.Execute(f.distance(distance) * kScale, tree);
    return fromTree(tree, f);
}

MultiPolygon simplify(const MultiPolygon& a, double tolerance, const Units& units) {
    requireFinite(tolerance, "the tolerance");
    const Frame f(units);
    C::Paths64 paths = C::Union(toPaths(a, f), C::FillRule::NonZero);
    paths = C::SimplifyPaths(paths, f.distance(tolerance) * kScale, true);
    // Simplifying rings independently can make them cross; tidy up.
    C::Clipper64 c;
    c.AddSubject(paths);
    C::PolyTree64 tree;
    c.Execute(C::ClipType::Union, C::FillRule::NonZero, tree);
    return fromTree(tree, f);
}

Line simplify(const Line& line, double tolerance, const Units& units) {
    requireFinite(tolerance, "the tolerance");
    if (line.size() < 3) return line;
    const Frame f(units);
    const C::Path64 path = C::SimplifyPath(toPath(line, false, f), f.distance(tolerance) * kScale, false);
    Line out;
    out.reserve(path.size());
    for (const C::Point64& q : path) out.push_back(f.out(fromPoint(q)));
    return out.size() >= 2 ? out : line;
}

MultiPolygon splitByLines(const MultiPolygon& a, const std::vector<Line>& lines) {
    std::vector<MultiPolygon> cuts;
    BufferOptions cut;
    cut.join = Join::Square;
    // Square ends reach a hair past the line's ends, so a line drawn exactly to a boundary
    // (a band split along the line it was buffered from) still cuts through it; with flat
    // ends rounding can leave a hairline bridge.
    cut.end = End::Square;
    for (const Line& l : lines) cuts.push_back(buffer(l, kCutWidth / 2, cut));
    return difference(a, unite(cuts));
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

double area(const MultiPolygon& mp, const Units& units) {
    double total = 0;
    for (const Polygon& poly : mp)
        for (size_t i = 0; i < poly.size(); ++i) total += (i == 0 ? 1 : -1) * std::abs(ringArea(poly[i]));
    return units.isMicrons() ? total * units.mppX * units.mppY : total;
}

double length(const Line& line, const Units& units) {
    const double kx = units.isMicrons() ? units.mppX : 1;
    const double ky = units.isMicrons() ? units.mppY : 1;
    double total = 0;
    for (size_t i = 1; i < line.size(); ++i)
        total += std::hypot((line[i].x - line[i - 1].x) * kx, (line[i].y - line[i - 1].y) * ky);
    return total;
}

double perimeter(const MultiPolygon& mp, const Units& units) {
    double total = 0;
    for (const Polygon& poly : mp)
        for (const Ring& ring : poly) {
            total += length(ring, units);
            if (!ring.empty() && !(ring.front() == ring.back())) total += length(Line{ring.back(), ring.front()}, units);
        }
    return total;
}

}  // namespace wsiannotations::geometry
