#include "wsiannotations/geometry.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

#include "clipper2/clipper.h"
#include "internal.hpp"

namespace wsiannotations::geometry {

namespace C = Clipper2Lib;
using namespace detail;

namespace {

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
    co.Execute(toDelta(f.distance(distance)), tree);
    requireInRange(co);
    return fromTree(tree, f);
}

MultiPolygon buffer(const Line& line, double distance, const BufferOptions& o) {
    requireFinite(distance, "the buffer distance");
    if (line.size() < 2 || distance <= 0) return {};
    const Frame f(o.units);
    C::ClipperOffset co(o.miterLimit, kArcTolerance);
    co.AddPath(toPath(line, false, f), joinType(o.join), endType(o.end));
    C::PolyTree64 tree;
    co.Execute(toDelta(f.distance(distance)), tree);
    requireInRange(co);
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
