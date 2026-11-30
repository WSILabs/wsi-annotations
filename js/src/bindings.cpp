// The browser build: core/geometry for JavaScript (Emscripten, embind).
//
// Geometry crosses as nested arrays ending in flat coordinate arrays, the cheapest form to
// copy: a multipolygon is an array of polygons, a polygon an array of rings, and a ring a
// Float64Array (or number array) [x0, y0, x1, y1, ...] in level-0 pixels. Results use
// Float64Arrays, with rings closed. js/index.mjs wraps this in GeoJSON.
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

g::Ring toRing(const val& flat) {
    const std::vector<double> v = emscripten::convertJSArrayToNumberVector<double>(flat);
    if (v.size() % 2) throwJs("a ring's coordinates must come in x, y pairs");
    g::Ring r;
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
        for (unsigned j = 0; j < m; ++j) p.push_back(toRing(poly[j]));
        mp.push_back(std::move(p));
    }
    return mp;
}

val fromMultiPolygon(const g::MultiPolygon& mp) {
    val out = val::array();
    for (const g::Polygon& poly : mp) {
        val p = val::array();
        for (const g::Ring& ring : poly) {
            std::vector<double> flat;
            flat.reserve(ring.size() * 2);
            for (const g::Point& pt : ring) {
                flat.push_back(pt.x);
                flat.push_back(pt.y);
            }
            // A copy that outlives this call (a view of wasm memory wouldn't).
            val arr = val::global("Float64Array").new_(flat.size());
            arr.call<void>("set", val(emscripten::typed_memory_view(flat.size(), flat.data())));
            p.call<void>("push", arr);
        }
        out.call<void>("push", p);
    }
    return out;
}

// union(multipolygons): the union of every polygon of every input.
val unite(const val& inputs) {
    try {
        std::vector<g::MultiPolygon> all;
        const unsigned n = inputs["length"].as<unsigned>();
        all.reserve(n);
        for (unsigned i = 0; i < n; ++i) all.push_back(toMultiPolygon(inputs[i]));
        return fromMultiPolygon(g::unite(all));
    } catch (const std::exception& e) {
        throwJs(std::string("union failed: ") + e.what());
    }
}

double area(const val& multipolygon) { return g::area(toMultiPolygon(multipolygon)); }

}  // namespace

EMSCRIPTEN_BINDINGS(wsiannotations_geometry) {
    emscripten::function("union", &unite);
    emscripten::function("area", &area);
    emscripten::constant("scale", g::kScale);
}
