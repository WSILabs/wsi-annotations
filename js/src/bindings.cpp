// The browser build: core/geometry for JavaScript (Emscripten, embind).
//
// Geometry crosses as nested arrays ending in flat coordinate arrays, the cheapest form to
// copy: a multipolygon is an array of polygons, a polygon an array of rings, a ring or a
// line a Float64Array (or number array) [x0, y0, x1, y1, ...] in level-0 pixels. Results
// use Float64Arrays, with rings closed. js/index.mjs wraps this in GeoJSON.
//
// Options are a plain object: { join, end, miterLimit, units: { mppX, mppY } }, all
// optional; join is "round" | "miter" | "square" | "bevel", end "round" | "flat" | "square".
#include <emscripten/bind.h>
#include <emscripten/val.h>

#include <exception>
#include <string>
#include <vector>

#include "wsiannotations/geometry.hpp"

using emscripten::val;
namespace g = wsiannotations::geometry;

namespace {

[[noreturn]] void throwJs(const std::string& message) { val::global("Error").new_(message).throw_(); }

std::vector<g::Point> toPoints(const val& flat) {
    const std::vector<double> v = emscripten::convertJSArrayToNumberVector<double>(flat);
    if (v.size() % 2) throwJs("coordinates must come in x, y pairs");
    std::vector<g::Point> r;
    r.reserve(v.size() / 2);
    for (size_t i = 0; i < v.size(); i += 2) r.push_back({v[i], v[i + 1]});
    return r;
}

g::MultiPolygon toMultiPolygon(const val& polygons) {
    g::MultiPolygon mp;
    const unsigned n = polygons["length"].as<unsigned>();
    mp.reserve(n);
    for (unsigned i = 0; i < n; ++i) {
        const val poly = polygons[i];
        const unsigned m = poly["length"].as<unsigned>();
        g::Polygon p;
        p.reserve(m);
        for (unsigned j = 0; j < m; ++j) p.push_back(toPoints(poly[j]));
        mp.push_back(std::move(p));
    }
    return mp;
}

val fromPoints(const std::vector<g::Point>& pts) {
    std::vector<double> flat;
    flat.reserve(pts.size() * 2);
    for (const g::Point& pt : pts) {
        flat.push_back(pt.x);
        flat.push_back(pt.y);
    }
    // A copy that outlives this call (a view of wasm memory wouldn't).
    val arr = val::global("Float64Array").new_(flat.size());
    arr.call<void>("set", val(emscripten::typed_memory_view(flat.size(), flat.data())));
    return arr;
}

val fromMultiPolygon(const g::MultiPolygon& mp) {
    val out = val::array();
    for (const g::Polygon& poly : mp) {
        val p = val::array();
        for (const g::Ring& ring : poly) p.call<void>("push", fromPoints(ring));
        out.call<void>("push", p);
    }
    return out;
}

std::string optString(const val& o, const char* key, const char* fallback) {
    if (o.isUndefined() || o.isNull()) return fallback;
    const val v = o[key];
    return v.isUndefined() ? fallback : v.as<std::string>();
}

double optNumber(const val& o, const char* key, double fallback) {
    if (o.isUndefined() || o.isNull()) return fallback;
    const val v = o[key];
    return v.isUndefined() ? fallback : v.as<double>();
}

g::Units units(const val& o) {
    if (o.isUndefined() || o.isNull() || o["units"].isUndefined() || o["units"].isNull()) return g::Units::pixels();
    const val u = o["units"];
    return g::Units::microns(optNumber(u, "mppX", 0), optNumber(u, "mppY", 0));
}

g::Join join(const val& o) {
    const std::string j = optString(o, "join", "round");
    if (j == "round") return g::Join::Round;
    if (j == "miter") return g::Join::Miter;
    if (j == "square") return g::Join::Square;
    if (j == "bevel") return g::Join::Bevel;
    throwJs("join must be round, miter, square or bevel");
}

g::End end(const val& o) {
    const std::string e = optString(o, "end", "round");
    if (e == "round") return g::End::Round;
    if (e == "flat") return g::End::Flat;
    if (e == "square") return g::End::Square;
    throwJs("end must be round, flat or square");
}

// C++ exceptions (bad units, Clipper2's range errors) become JavaScript errors.
template <typename F>
auto guarded(const char* what, F&& f) -> decltype(f()) {
    try {
        return f();
    } catch (const std::exception& e) {
        throwJs(std::string(what) + ": " + e.what());
    }
}

val unite(const val& inputs) {
    return guarded("union", [&] {
        std::vector<g::MultiPolygon> all;
        const unsigned n = inputs["length"].as<unsigned>();
        for (unsigned i = 0; i < n; ++i) all.push_back(toMultiPolygon(inputs[i]));
        return fromMultiPolygon(g::unite(all));
    });
}

val difference(const val& a, const val& b) {
    return guarded("difference", [&] { return fromMultiPolygon(g::difference(toMultiPolygon(a), toMultiPolygon(b))); });
}

val intersection(const val& a, const val& b) {
    return guarded("intersection",
                   [&] { return fromMultiPolygon(g::intersection(toMultiPolygon(a), toMultiPolygon(b))); });
}

val symmetricDifference(const val& a, const val& b) {
    return guarded("symmetricDifference",
                   [&] { return fromMultiPolygon(g::symmetricDifference(toMultiPolygon(a), toMultiPolygon(b))); });
}

val offset(const val& mp, double distance, const val& options) {
    return guarded("offset", [&] {
        g::OffsetOptions o;
        o.join = join(options);
        o.miterLimit = optNumber(options, "miterLimit", 2);
        o.units = units(options);
        return fromMultiPolygon(g::offset(toMultiPolygon(mp), distance, o));
    });
}

// lines: an array of flat lines; the buffers are united.
val buffer(const val& lines, double distance, const val& options) {
    return guarded("buffer", [&] {
        g::BufferOptions o;
        o.join = join(options);
        o.end = end(options);
        o.miterLimit = optNumber(options, "miterLimit", 2);
        o.units = units(options);
        std::vector<g::MultiPolygon> parts;
        const unsigned n = lines["length"].as<unsigned>();
        for (unsigned i = 0; i < n; ++i) parts.push_back(g::buffer(toPoints(lines[i]), distance, o));
        return fromMultiPolygon(parts.size() == 1 ? parts[0] : g::unite(parts));
    });
}

val simplifyAreas(const val& mp, double tolerance, const val& options) {
    return guarded("simplify", [&] { return fromMultiPolygon(g::simplify(toMultiPolygon(mp), tolerance, units(options))); });
}

val simplifyLines(const val& lines, double tolerance, const val& options) {
    return guarded("simplify", [&] {
        val out = val::array();
        const unsigned n = lines["length"].as<unsigned>();
        for (unsigned i = 0; i < n; ++i)
            out.call<void>("push", fromPoints(g::simplify(toPoints(lines[i]), tolerance, units(options))));
        return out;
    });
}

val split(const val& mp, const val& lines) {
    return guarded("split", [&] {
        std::vector<g::Line> cuts;
        const unsigned n = lines["length"].as<unsigned>();
        for (unsigned i = 0; i < n; ++i) cuts.push_back(toPoints(lines[i]));
        return fromMultiPolygon(g::splitByLines(toMultiPolygon(mp), cuts));
    });
}

double area(const val& mp, const val& options) {
    return guarded("area", [&] { return g::area(toMultiPolygon(mp), units(options)); });
}

double perimeter(const val& mp, const val& options) {
    return guarded("perimeter", [&] { return g::perimeter(toMultiPolygon(mp), units(options)); });
}

double length(const val& lines, const val& options) {
    return guarded("length", [&] {
        double total = 0;
        const unsigned n = lines["length"].as<unsigned>();
        for (unsigned i = 0; i < n; ++i) total += g::length(toPoints(lines[i]), units(options));
        return total;
    });
}

// ---- predicates and distance: shapes as { points: Float64Array, lines: [Float64Array],
// areas: [[Float64Array]] } (any of them may be missing) ----

g::Shape toShape(const val& s) {
    g::Shape out;
    if (!s["points"].isUndefined()) out.points = toPoints(s["points"]);
    if (!s["lines"].isUndefined()) {
        const unsigned n = s["lines"]["length"].as<unsigned>();
        for (unsigned i = 0; i < n; ++i) out.lines.push_back(toPoints(s["lines"][i]));
    }
    if (!s["areas"].isUndefined()) out.areas = toMultiPolygon(s["areas"]);
    return out;
}

g::Predicate predicateOf(const std::string& p) {
    static const std::pair<const char*, g::Predicate> names[] = {
        {"intersects", g::Predicate::Intersects}, {"disjoint", g::Predicate::Disjoint},
        {"touches", g::Predicate::Touches},       {"within", g::Predicate::Within},
        {"coveredBy", g::Predicate::CoveredBy},   {"contains", g::Predicate::Contains},
        {"covers", g::Predicate::Covers},         {"equals", g::Predicate::Equals},
        {"dwithin", g::Predicate::DWithin}};
    for (const auto& [name, pred] : names)
        if (p == name) return pred;
    throwJs("unknown predicate " + p);
}

val indices(const std::vector<size_t>& hits) {
    val out = val::global("Uint32Array").new_(hits.size());
    for (size_t i = 0; i < hits.size(); ++i) out.set(i, unsigned(hits[i]));
    return out;
}

bool holds(const val& a, const std::string& predicate, const val& b, double distance, const val& options) {
    return guarded("predicate", [&] {
        const g::Predicate p = predicateOf(predicate);
        if (p == g::Predicate::DWithin) return g::dwithin(toShape(a), toShape(b), distance, units(options));
        return !g::select({toShape(a)}, p, toShape(b)).empty();
    });
}

double shapeDistance(const val& a, const val& b, const val& options) {
    return guarded("distance", [&] { return g::distance(toShape(a), toShape(b), units(options)); });
}

val nearestPoints(const val& a, const val& b, const val& options) {
    return guarded("nearestPoints", [&] {
        const g::NearestPoints n = g::nearestPoints(toShape(a), toShape(b), units(options));
        val out = val::global("Float64Array").new_(5);
        out.set(0, n.a.x);
        out.set(1, n.a.y);
        out.set(2, n.b.x);
        out.set(3, n.b.y);
        out.set(4, n.distance);
        return out;
    });
}

val selectShapes(const val& items, const std::string& predicate, const val& region, double distance,
                 const val& options) {
    return guarded("select", [&] {
        std::vector<g::Shape> shapes;
        const unsigned n = items["length"].as<unsigned>();
        shapes.reserve(n);
        for (unsigned i = 0; i < n; ++i) shapes.push_back(toShape(items[i]));
        return indices(g::select(shapes, predicateOf(predicate), toShape(region), distance, units(options)));
    });
}

val selectPoints(const val& xy, const std::string& predicate, const val& region, double distance, const val& options) {
    return guarded("selectPoints", [&] {
        const std::vector<g::Point> pts = toPoints(xy);
        std::vector<g::Shape> shapes(pts.size());
        for (size_t i = 0; i < pts.size(); ++i) shapes[i].points = {pts[i]};
        return indices(g::select(shapes, predicateOf(predicate), toShape(region), distance, units(options)));
    });
}

val fromShape(const g::Shape& s) {
    val out = val::object();
    std::vector<g::Point> pts = s.points;
    out.set("points", fromPoints(pts));
    val lines = val::array();
    for (const g::Line& l : s.lines) lines.call<void>("push", fromPoints(l));
    out.set("lines", lines);
    out.set("areas", fromMultiPolygon(s.areas));
    return out;
}

val bounds(const val& s) {
    return guarded("bounds", [&] {
        const g::Bounds b = g::bounds(toShape(s));
        if (b.empty()) throwJs("an empty geometry has no bounds");
        val out = val::global("Float64Array").new_(4);
        out.set(0, b.x0);
        out.set(1, b.y0);
        out.set(2, b.x1);
        out.set(3, b.y1);
        return out;
    });
}

val clipByRect(const val& s, double x0, double y0, double x1, double y1) {
    return guarded("clipByRect", [&] { return fromShape(g::clipToRect(toShape(s), g::Bounds{x0, y0, x1, y1})); });
}

val pointVal(const g::Point& p) {
    val out = val::global("Float64Array").new_(2);
    out.set(0, p.x);
    out.set(1, p.y);
    return out;
}

val centroid(const val& s) {
    return guarded("centroid", [&] { return pointVal(g::centroid(toShape(s))); });
}

val pointOnSurface(const val& s) {
    return guarded("pointOnSurface", [&] { return pointVal(g::pointOnSurface(toShape(s))); });
}

val maximumInscribedCircle(const val& areas, double precision) {
    return guarded("maximumInscribedCircle", [&] {
        const g::Circle c = g::maximumInscribedCircle(toMultiPolygon(areas), precision);
        val out = val::global("Float64Array").new_(3);
        out.set(0, c.center.x);
        out.set(1, c.center.y);
        out.set(2, c.radius);
        return out;
    });
}

val convexHull(const val& s) {
    return guarded("convexHull", [&] { return fromPoints(g::convexHull(toShape(s))); });
}

val feretDiameter(const val& s, const val& options) {
    return guarded("feretDiameter", [&] {
        const g::Segment f = g::feretDiameter(toShape(s), units(options));
        val out = val::global("Float64Array").new_(5);
        out.set(0, f.a.x);
        out.set(1, f.a.y);
        out.set(2, f.b.x);
        out.set(3, f.b.y);
        out.set(4, f.length);
        return out;
    });
}

val minimumRotatedRectangle(const val& s, const val& options) {
    return guarded("minimumRotatedRectangle", [&] {
        const g::RotatedRectangle m = g::minimumRotatedRectangle(toShape(s), units(options));
        val out = val::object();
        out.set("corners", fromPoints(m.corners));
        out.set("length", m.length);
        out.set("width", m.width);
        return out;
    });
}

double minimumWidth(const val& s, const val& options) {
    return guarded("minimumWidth", [&] { return g::minimumWidth(toShape(s), units(options)); });
}

val minimumBoundingCircle(const val& s, const val& options) {
    return guarded("minimumBoundingCircle", [&] {
        const g::Circle c = g::minimumBoundingCircle(toShape(s), units(options));
        val out = val::global("Float64Array").new_(3);
        out.set(0, c.center.x);
        out.set(1, c.center.y);
        out.set(2, c.radius);
        return out;
    });
}

val overlap(const val& a, const val& b, const val& options) {
    return guarded("overlap", [&] {
        const g::Overlap o = g::overlap(toMultiPolygon(a), toMultiPolygon(b), units(options));
        val out = val::object();
        out.set("intersection", o.intersection);
        out.set("union", o.unionArea);
        out.set("areaA", o.areaA);
        out.set("areaB", o.areaB);
        out.set("iou", o.iou);
        out.set("dice", o.dice);
        return out;
    });
}

double hausdorffDistance(const val& a, const val& b, double densify, const val& options) {
    return guarded("hausdorffDistance", [&] { return g::hausdorffDistance(toShape(a), toShape(b), densify, units(options)); });
}

val concaveHull(const val& s, double ratio) {
    return guarded("concaveHull", [&] { return fromPoints(g::concaveHull(toShape(s), ratio)); });
}

val isValid(const val& areas) {
    return guarded("isValid", [&] {
        const g::Validity v = g::validity(toMultiPolygon(areas));
        val out = val::object();
        out.set("valid", v.valid);
        out.set("reason", v.reason);
        val where = val::array();
        where.call<void>("push", v.where.x);
        where.call<void>("push", v.where.y);
        out.set("where", where);
        return out;
    });
}

val makeValid(const val& areas) {
    return guarded("makeValid", [&] { return fromMultiPolygon(g::makeValid(toMultiPolygon(areas))); });
}

val fillHoles(const val& areas, double maxArea, const val& options) {
    return guarded("fillHoles", [&] { return fromMultiPolygon(g::fillHoles(toMultiPolygon(areas), maxArea, units(options))); });
}

val removeSmallPieces(const val& areas, double minArea, const val& options) {
    return guarded("removeSmallPieces",
                   [&] { return fromMultiPolygon(g::removeSmallPieces(toMultiPolygon(areas), minArea, units(options))); });
}

val affineTransform(const val& s, double a, double b, double d, double e, double xoff, double yoff) {
    return guarded("affineTransform", [&] { return fromShape(g::affineTransform(toShape(s), g::Affine{a, b, d, e, xoff, yoff})); });
}

}  // namespace

EMSCRIPTEN_BINDINGS(wsiannotations_geometry) {
    emscripten::function("concaveHull", &concaveHull);
    emscripten::function("isValid", &isValid);
    emscripten::function("makeValid", &makeValid);
    emscripten::function("fillHoles", &fillHoles);
    emscripten::function("removeSmallPieces", &removeSmallPieces);
    emscripten::function("affineTransform", &affineTransform);
    emscripten::function("overlap", &overlap);
    emscripten::function("hausdorffDistance", &hausdorffDistance);
    emscripten::function("convexHull", &convexHull);
    emscripten::function("feretDiameter", &feretDiameter);
    emscripten::function("minimumRotatedRectangle", &minimumRotatedRectangle);
    emscripten::function("minimumWidth", &minimumWidth);
    emscripten::function("minimumBoundingCircle", &minimumBoundingCircle);
    emscripten::function("bounds", &bounds);
    emscripten::function("clipByRect", &clipByRect);
    emscripten::function("centroid", &centroid);
    emscripten::function("pointOnSurface", &pointOnSurface);
    emscripten::function("maximumInscribedCircle", &maximumInscribedCircle);
    emscripten::function("holds", &holds);
    emscripten::function("distance", &shapeDistance);
    emscripten::function("nearestPoints", &nearestPoints);
    emscripten::function("select", &selectShapes);
    emscripten::function("selectPoints", &selectPoints);
    emscripten::function("union", &unite);
    emscripten::function("difference", &difference);
    emscripten::function("intersection", &intersection);
    emscripten::function("symmetricDifference", &symmetricDifference);
    emscripten::function("offset", &offset);
    emscripten::function("buffer", &buffer);
    emscripten::function("simplifyAreas", &simplifyAreas);
    emscripten::function("simplifyLines", &simplifyLines);
    emscripten::function("split", &split);
    emscripten::function("area", &area);
    emscripten::function("perimeter", &perimeter);
    emscripten::function("length", &length);
    emscripten::constant("scale", g::kScale);
}
