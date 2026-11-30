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

}  // namespace

EMSCRIPTEN_BINDINGS(wsiannotations_geometry) {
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
