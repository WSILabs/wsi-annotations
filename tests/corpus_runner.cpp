// The conformance corpus, by corpus/README.md's runner contract: one line per case,
// PASS, FAIL or SKIP, and a nonzero exit when anything fails.
//
//   corpus_runner <repo root>
//
// Canonical documents (schema/tests/valid, corpus/canonical, every expected.json): read,
// written back, and compared with the input by the README's rules ("Comparing documents"),
// allowing what model.md says a reader adds: the writer, default layer keys, and classes
// features name but the list doesn't. Writing must also be stable: read(write(x)) writes
// the same bytes.
// Invalid documents (schema/tests/invalid): readers are lenient, so these must read without
// crashing (except a newer major version, which must be refused).
// Geometry fixtures (corpus/geometry/<operation>/*.json): area, polygon and hole counts.
#include <algorithm>
#include <clocale>
#include <locale>
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "wsiannotations/formats.hpp"
#include "wsiannotations/geometry.hpp"
#include "wsiannotations/json.hpp"
#include "yyjson.h"

namespace fs = std::filesystem;
using namespace wsiannotations;

namespace {

int failures = 0;
double coordinateTolerance = 1e-6;  // corpus/README.md: 1e-3 px for formats in physical units (NDPA)
// Aperio's stored measurements, which writers recompute (formats.md): compared as numbers,
// within 1%, when comparing a file read, written and read again.
bool recomputedMeasures = false;

bool isMeasure(const std::string& path) {
    for (const char* k : {"/Length", "/Area", "/LengthMicrons", "/AreaMicrons"}) {
        const std::string key = k;
        if (path.size() > key.size() && path.compare(path.size() - key.size(), key.size(), key) == 0 &&
            path.find("/aperio/") != std::string::npos)
            return true;
    }
    return false;
}

void report(const char* verdict, const std::string& name, const std::string& what, const std::string& why = "") {
    std::printf("%s %s %s%s%s\n", verdict, name.c_str(), what.c_str(), why.empty() ? "" : ": ", why.c_str());
    if (verdict[0] == 'F') ++failures;
}

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

struct Doc {
    yyjson_doc* d = nullptr;
    explicit Doc(const std::string& s) : d(yyjson_read(s.data(), s.size(), 0)) {}
    ~Doc() { yyjson_doc_free(d); }
    yyjson_val* root() const { return yyjson_doc_get_root(d); }
};

std::string sv(yyjson_val* v) { return std::string(yyjson_get_str(v), yyjson_get_len(v)); }

bool equalValues(yyjson_val* a, yyjson_val* b, const std::string& path, std::string* why);

// A key missing on one side matches when the other side has the default a reader fills in.
bool isDefault(const std::string& parentPath, const std::string& key, yyjson_val* v, yyjson_val* owner) {
    const bool layer = parentPath.rfind("/layers/", 0) == 0 && parentPath.find('/', 8) == std::string::npos;
    const bool cls = parentPath.rfind("/classes/", 0) == 0 && parentPath.find('/', 9) == std::string::npos;
    if (layer) {
        if (key == "color") return yyjson_is_str(v) && sv(v) == "#ff0000";
        if (key == "fillOpacity") return yyjson_is_num(v) && yyjson_get_num(v) == 0.3;
        if (key == "strokeWidth") return yyjson_is_num(v) && yyjson_get_num(v) == 2;
        if (key == "opacity") return yyjson_is_num(v) && yyjson_get_num(v) == 1;
        if (key == "visible") return yyjson_is_true(v);
        if (key == "locked") return yyjson_is_false(v);
        if (key == "type") return yyjson_is_str(v) && sv(v) == "canvas";
        if (key == "name") return yyjson_is_str(v) && yyjson_equals(v, yyjson_obj_get(owner, "id"));
    }
    if (cls && key == "visible") return yyjson_is_true(v);
    return false;
}

bool equalObjects(yyjson_val* a, yyjson_val* b, const std::string& path, std::string* why) {
    size_t idx, max;
    yyjson_val *k, *v;
    yyjson_obj_foreach(a, idx, max, k, v) {
        const std::string key(yyjson_get_str(k), yyjson_get_len(k));
        if (path.empty() && key == "wsiAnnotations") continue;  // the writer is ours now
        yyjson_val* other = yyjson_obj_get(b, key.c_str());
        if (!other) {
            if (isDefault(path, key, v, a)) continue;
            *why = "missing " + path + "/" + key;
            return false;
        }
        if (path.empty() && key == "classes") {
            // The reader may append classes that features name but the list doesn't.
            if (!yyjson_is_arr(v) || !yyjson_is_arr(other) || yyjson_arr_size(other) < yyjson_arr_size(v)) {
                *why = "classes lost";
                return false;
            }
            for (size_t i = 0; i < yyjson_arr_size(v); ++i)
                if (!equalValues(yyjson_arr_get(v, i), yyjson_arr_get(other, i), "/classes/" + std::to_string(i), why))
                    return false;
            continue;
        }
        if (!equalValues(v, other, path + "/" + key, why)) return false;
    }
    yyjson_obj_foreach(b, idx, max, k, v) {
        const std::string key(yyjson_get_str(k), yyjson_get_len(k));
        if (path.empty() && (key == "wsiAnnotations" || key == "classes")) continue;
        if (!yyjson_obj_get(a, key.c_str()) && !isDefault(path, key, v, b)) {
            *why = "added " + path + "/" + key;
            return false;
        }
    }
    return true;
}

bool equalValues(yyjson_val* a, yyjson_val* b, const std::string& path, std::string* why) {
    if (yyjson_is_num(a) && yyjson_is_num(b)) {
        if (std::abs(yyjson_get_num(a) - yyjson_get_num(b)) <= coordinateTolerance) return true;
        *why = "number differs at " + path;
        return false;
    }
    if (yyjson_get_type(a) != yyjson_get_type(b)) {
        *why = "type differs at " + path;
        return false;
    }
    if (yyjson_is_obj(a)) return equalObjects(a, b, path, why);
    if (yyjson_is_arr(a)) {
        if (yyjson_arr_size(a) != yyjson_arr_size(b)) {
            *why = "array length differs at " + path;
            return false;
        }
        for (size_t i = 0; i < yyjson_arr_size(a); ++i)
            if (!equalValues(yyjson_arr_get(a, i), yyjson_arr_get(b, i), path + "/" + std::to_string(i), why))
                return false;
        return true;
    }
    if (recomputedMeasures && yyjson_is_str(a) && yyjson_is_str(b) && isMeasure(path)) {
        const double x = std::atof(yyjson_get_str(a)), y = std::atof(yyjson_get_str(b));
        if (std::abs(x - y) <= 0.01 * std::max(std::abs(x), 1.0)) return true;
        *why = "measure differs by more than 1% at " + path + ": " + yyjson_get_str(a) + " vs " + yyjson_get_str(b);
        return false;
    }
    if (!yyjson_equals(a, b)) {
        *why = "value differs at " + path;
        return false;
    }
    return true;
}

std::string rel(const fs::path& p, const fs::path& root) { return fs::relative(p, root).generic_string(); }

void canonical(const fs::path& file, const fs::path& root) {
    const std::string name = rel(file, root);
    try {
        const std::string in = slurp(file);
        const std::string out = writeJson(readJson(in).document);
        Doc a(in), b(out);
        std::string why;
        if (!equalValues(a.root(), b.root(), "", &why)) return report("FAIL", name, "round-trip", why);
        if (writeJson(readJson(out).document) != out) return report("FAIL", name, "round-trip", "writing isn't stable");
        report("PASS", name, "round-trip");
    } catch (const std::exception& e) {
        report("FAIL", name, "round-trip", e.what());
    }
}

void invalid(const fs::path& file, const fs::path& root) {
    const std::string name = rel(file, root);
    const std::string in = slurp(file);
    const bool newer = in.find(R"("version": "2.)") != std::string::npos || in.find(R"("version":"2.)") != std::string::npos;
    try {
        ReadResult r = readJson(in);
        if (newer) return report("FAIL", name, "lenient-read", "a newer major version was read");
        writeJson(r.document);
        report("PASS", name, "lenient-read");
    } catch (const ReadError& e) {
        if (newer && e.code() == "unsupported-version") return report("PASS", name, "lenient-read");
        report("FAIL", name, "lenient-read", e.what());
    }
}

// A geometry fixture's result: areas, or lines (simplify on a line).
struct Result {
    geometry::MultiPolygon areas;
    std::vector<geometry::Line> lines;
    bool isLines = false;
};

double num(yyjson_val* obj, const char* key, double fallback) {
    yyjson_val* v = yyjson_obj_get(obj, key);
    return yyjson_is_num(v) ? yyjson_get_num(v) : fallback;
}

std::string text(yyjson_val* obj, const char* key, const char* fallback) {
    yyjson_val* v = yyjson_obj_get(obj, key);
    return yyjson_is_str(v) ? sv(v) : fallback;
}

geometry::Join joinOf(yyjson_val* params) {
    const std::string j = text(params, "join", "round");
    if (j == "miter") return geometry::Join::Miter;
    if (j == "square") return geometry::Join::Square;
    if (j == "bevel") return geometry::Join::Bevel;
    if (j != "round") throw std::invalid_argument("unknown join " + j);
    return geometry::Join::Round;
}

geometry::End endOf(yyjson_val* params) {
    const std::string e = text(params, "end", "round");
    if (e == "flat") return geometry::End::Flat;
    if (e == "square") return geometry::End::Square;
    if (e != "round") throw std::invalid_argument("unknown end " + e);
    return geometry::End::Round;
}

geometry::Units unitsOf(yyjson_val* params) {
    yyjson_val* u = yyjson_obj_get(params, "units");
    if (!yyjson_is_obj(u)) return geometry::Units::pixels();
    return geometry::Units::microns(num(u, "mppX", 0), num(u, "mppY", 0));
}

std::vector<geometry::Line> linesOf(const Geometry& g) {
    if (g.type != GeometryType::LineString && g.type != GeometryType::MultiLineString)
        throw std::invalid_argument("expected a LineString or MultiLineString");
    std::vector<geometry::Line> out;
    for (const auto& part : g.parts) out.push_back(part.at(0));
    return out;
}

Result run(const std::string& op, const std::vector<Geometry>& in, yyjson_val* params) {
    Result r;
    auto area = [&](size_t i) {
        if (i >= in.size() || !in[i].isArea()) throw std::invalid_argument("input " + std::to_string(i) + " isn't an area");
        return in[i].toMultiPolygon();
    };
    if (op == "union") {
        std::vector<geometry::MultiPolygon> all;
        for (size_t i = 0; i < in.size(); ++i) all.push_back(area(i));
        r.areas = geometry::unite(all);
    } else if (op == "difference") {
        r.areas = geometry::difference(area(0), area(1));
    } else if (op == "intersection") {
        r.areas = geometry::intersection(area(0), area(1));
    } else if (op == "symmetric-difference") {
        r.areas = geometry::symmetricDifference(area(0), area(1));
    } else if (op == "offset") {
        geometry::OffsetOptions o;
        o.join = joinOf(params);
        o.miterLimit = num(params, "miterLimit", 2);
        o.units = unitsOf(params);
        r.areas = geometry::offset(area(0), num(params, "distance", 0), o);
    } else if (op == "buffer") {
        geometry::BufferOptions o;
        o.join = joinOf(params);
        o.end = endOf(params);
        o.miterLimit = num(params, "miterLimit", 2);
        o.units = unitsOf(params);
        std::vector<geometry::MultiPolygon> parts;
        for (const auto& l : linesOf(in.at(0))) parts.push_back(geometry::buffer(l, num(params, "distance", 0), o));
        r.areas = geometry::unite(parts);
    } else if (op == "simplify") {
        const double tol = num(params, "tolerance", 0);
        if (in.at(0).isArea()) {
            r.areas = geometry::simplify(area(0), tol, unitsOf(params));
        } else {
            r.isLines = true;
            for (const auto& l : linesOf(in.at(0))) r.lines.push_back(geometry::simplify(l, tol, unitsOf(params)));
        }
    } else if (op == "fill-holes") {
        r.areas = geometry::fillHoles(area(0), num(params, "maxArea", std::numeric_limits<double>::infinity()),
                                      unitsOf(params));
    } else if (op == "remove-small-pieces") {
        r.areas = geometry::removeSmallPieces(area(0), num(params, "minArea", 0), unitsOf(params));
    } else if (op == "split") {
        std::vector<geometry::Line> cuts;
        for (size_t i = 1; i < in.size(); ++i)
            for (auto& l : linesOf(in[i])) cuts.push_back(std::move(l));
        r.areas = geometry::splitByLines(area(0), cuts);
    } else {
        throw std::logic_error("unsupported");
    }
    return r;
}

void fixture(const fs::path& file, const fs::path& root) {
    const std::string name = rel(file, root);
    Doc f(slurp(file));
    yyjson_val* op = yyjson_obj_get(f.root(), "operation");
    const std::string operation = yyjson_is_str(op) ? sv(op) : "?";
    try {
        std::vector<Geometry> inputs;
        size_t idx, max;
        yyjson_val* g;
        yyjson_arr_foreach(yyjson_obj_get(f.root(), "input"), idx, max, g) {
            size_t len = 0;
            char* t = yyjson_val_write(g, 0, &len);
            inputs.push_back(readGeometry(std::string(t, len)));
            std::free(t);
        }
        yyjson_val* params = yyjson_obj_get(f.root(), "params");
        yyjson_val* expect = yyjson_obj_get(f.root(), "expect");
        if (operation == "predicates") {
            const geometry::Shape a = inputs.at(0).toShape(), b = inputs.at(1).toShape();
            const std::pair<const char*, bool> got[] = {
                {"intersects", geometry::intersects(a, b)}, {"disjoint", geometry::disjoint(a, b)},
                {"touches", geometry::touches(a, b)},       {"within", geometry::within(a, b)},
                {"coveredBy", geometry::coveredBy(a, b)},   {"contains", geometry::contains(a, b)},
                {"covers", geometry::covers(a, b)},         {"equals", geometry::equals(a, b)}};
            for (const auto& [key, value] : got) {
                yyjson_val* want = yyjson_obj_get(expect, key);
                if (want && yyjson_get_bool(want) != value)
                    return report("FAIL", name, operation, std::string(key) + " is " + (value ? "true" : "false"));
            }
            return report("PASS", name, operation);
        }
        if (operation == "distance") {
            const double got = geometry::distance(inputs.at(0).toShape(), inputs.at(1).toShape(), unitsOf(params));
            const double want = num(expect, "distance", 0);
            if (std::abs(got - want) > num(expect, "tolerance", 1e-9) * std::max(want, 1.0))
                return report("FAIL", name, operation, "distance " + std::to_string(got) + ", want " + std::to_string(want));
            return report("PASS", name, operation);
        }
        if (operation == "select") {
            static const std::pair<const char*, geometry::Predicate> preds[] = {
                {"intersects", geometry::Predicate::Intersects}, {"disjoint", geometry::Predicate::Disjoint},
                {"touches", geometry::Predicate::Touches},       {"within", geometry::Predicate::Within},
                {"coveredBy", geometry::Predicate::CoveredBy},   {"contains", geometry::Predicate::Contains},
                {"covers", geometry::Predicate::Covers},         {"equals", geometry::Predicate::Equals},
                {"dwithin", geometry::Predicate::DWithin}};
            const std::string p = text(params, "predicate", "");
            const auto it = std::find_if(std::begin(preds), std::end(preds), [&](const auto& e) { return p == e.first; });
            if (it == std::end(preds)) return report("FAIL", name, operation, "unknown predicate " + p);
            std::vector<geometry::Shape> items;
            for (size_t i = 1; i < inputs.size(); ++i) items.push_back(inputs[i].toShape());
            const auto got = geometry::select(items, it->second, inputs.at(0).toShape(), num(params, "distance", 0),
                                              unitsOf(params));
            std::vector<size_t> want;
            size_t wi, wmax;
            yyjson_val* v;
            yyjson_arr_foreach(yyjson_obj_get(expect, "indices"), wi, wmax, v) want.push_back(size_t(yyjson_get_num(v)));
            if (got != want) return report("FAIL", name, operation, "other indices");
            return report("PASS", name, operation);
        }
        const double tol = num(expect, "tolerance", 1e-9);
        auto near = [&](double got, double want) { return std::abs(got - want) <= tol * std::max(std::abs(want), 1.0); };
        auto pointIs = [&](const geometry::Point& p) {
            yyjson_val* w = yyjson_obj_get(expect, "point");
            return !w || (near(p.x, yyjson_get_num(yyjson_arr_get(w, 0))) && near(p.y, yyjson_get_num(yyjson_arr_get(w, 1))));
        };
        if (operation == "bounds") {
            const geometry::Bounds b = geometry::bounds(inputs.at(0).toShape());
            yyjson_val* w = yyjson_obj_get(expect, "bounds");
            const double got[] = {b.x0, b.y0, b.x1, b.y1};
            for (size_t i = 0; i < 4; ++i)
                if (!near(got[i], yyjson_get_num(yyjson_arr_get(w, i)))) return report("FAIL", name, operation, "other bounds");
            return report("PASS", name, operation);
        }
        if (operation == "centroid") {
            if (!pointIs(geometry::centroid(inputs.at(0).toShape()))) return report("FAIL", name, operation, "other point");
            return report("PASS", name, operation);
        }
        if (operation == "point-on-surface") {
            const geometry::Shape s = inputs.at(0).toShape();
            const geometry::Point p = geometry::pointOnSurface(s);
            if (!pointIs(p)) return report("FAIL", name, operation, "other point");
            yyjson_val* w = yyjson_obj_get(expect, "within");
            if (w && yyjson_get_bool(w) != geometry::within(geometry::Shape{{p}, {}, {}}, s))
                return report("FAIL", name, operation, "the point isn't within the shape");
            return report("PASS", name, operation);
        }
        if (operation == "convex-hull") {
            const double a = std::abs(geometry::ringArea(geometry::convexHull(inputs.at(0).toShape())));
            if (!near(a, num(expect, "area", 0))) return report("FAIL", name, operation, "area " + std::to_string(a));
            return report("PASS", name, operation);
        }
        if (operation == "feret-diameter" || operation == "minimum-width") {
            const geometry::Shape s = inputs.at(0).toShape();
            const double len = operation == "feret-diameter" ? geometry::feretDiameter(s, unitsOf(params)).length
                                                             : geometry::minimumWidth(s, unitsOf(params));
            if (!near(len, num(expect, "length", 0))) return report("FAIL", name, operation, "length " + std::to_string(len));
            return report("PASS", name, operation);
        }
        if (operation == "minimum-rotated-rectangle") {
            const geometry::RotatedRectangle m = geometry::minimumRotatedRectangle(inputs.at(0).toShape(), unitsOf(params));
            if (!near(m.length * m.width, num(expect, "area", 0)))
                return report("FAIL", name, operation, "area " + std::to_string(m.length * m.width));
            return report("PASS", name, operation);
        }
        if (operation == "minimum-bounding-circle") {
            const double r = geometry::minimumBoundingCircle(inputs.at(0).toShape(), unitsOf(params)).radius;
            if (!near(r, num(expect, "radius", 0))) return report("FAIL", name, operation, "radius " + std::to_string(r));
            return report("PASS", name, operation);
        }
        if (operation == "overlap") {
            const geometry::Overlap o =
                geometry::overlap(inputs.at(0).toMultiPolygon(), inputs.at(1).toMultiPolygon(), unitsOf(params));
            if (!near(o.iou, num(expect, "iou", o.iou)) || !near(o.dice, num(expect, "dice", o.dice)) ||
                !near(o.intersection, num(expect, "intersection", o.intersection)))
                return report("FAIL", name, operation, "iou " + std::to_string(o.iou));
            return report("PASS", name, operation);
        }
        if (operation == "hausdorff-distance") {
            const double h = geometry::hausdorffDistance(inputs.at(0).toShape(), inputs.at(1).toShape(),
                                                         num(params, "densify", 0), unitsOf(params));
            if (!near(h, num(expect, "distance", 0))) return report("FAIL", name, operation, "distance " + std::to_string(h));
            return report("PASS", name, operation);
        }
        if (operation == "concave-hull") {
            const double a = std::abs(geometry::ringArea(geometry::concaveHull(inputs.at(0).toShape(), num(params, "ratio", 0))));
            if (!near(a, num(expect, "area", 0))) return report("FAIL", name, operation, "area " + std::to_string(a));
            return report("PASS", name, operation);
        }
        if (operation == "is-valid") {
            const bool v = !inputs.at(0).isArea() || geometry::validity(inputs.at(0).toMultiPolygon()).valid;
            if (v != yyjson_get_bool(yyjson_obj_get(expect, "valid"))) return report("FAIL", name, operation, v ? "valid" : "invalid");
            return report("PASS", name, operation);
        }
        if (operation == "make-valid") {
            const geometry::MultiPolygon m = geometry::makeValid(inputs.at(0).toMultiPolygon());
            if (!geometry::validity(m).valid) return report("FAIL", name, operation, "still invalid");
            if (!near(geometry::area(m), num(expect, "area", 0))) return report("FAIL", name, operation, "area " + std::to_string(geometry::area(m)));
            return report("PASS", name, operation);
        }
        if (operation == "affine-transform") {
            yyjson_val* m = yyjson_obj_get(params, "matrix");
            const geometry::Affine a{yyjson_get_num(yyjson_arr_get(m, 0)), yyjson_get_num(yyjson_arr_get(m, 1)), yyjson_get_num(yyjson_arr_get(m, 2)),
                                     yyjson_get_num(yyjson_arr_get(m, 3)), yyjson_get_num(yyjson_arr_get(m, 4)), yyjson_get_num(yyjson_arr_get(m, 5))};
            const geometry::Shape t = geometry::affineTransform(inputs.at(0).toShape(), a);
            const geometry::Bounds b = geometry::bounds(t);
            yyjson_val* w = yyjson_obj_get(expect, "bounds");
            const double got[] = {b.x0, b.y0, b.x1, b.y1};
            for (size_t i = 0; i < 4; ++i)
                if (!near(got[i], yyjson_get_num(yyjson_arr_get(w, i)))) return report("FAIL", name, operation, "other bounds");
            if (!near(geometry::area(t.areas), num(expect, "area", 0))) return report("FAIL", name, operation, "other area");
            return report("PASS", name, operation);
        }
        if (operation == "maximum-inscribed-circle") {
            const double r = geometry::maximumInscribedCircle(inputs.at(0).toMultiPolygon()).radius;
            if (!near(r, num(expect, "radius", 0))) return report("FAIL", name, operation, "radius " + std::to_string(r));
            return report("PASS", name, operation);
        }
        if (operation == "clip-by-rect") {
            yyjson_val* rect = yyjson_obj_get(params, "rect");
            const geometry::Shape c = geometry::clipToRect(
                inputs.at(0).toShape(), geometry::Bounds{yyjson_get_num(yyjson_arr_get(rect, 0)), yyjson_get_num(yyjson_arr_get(rect, 1)),
                                                         yyjson_get_num(yyjson_arr_get(rect, 2)), yyjson_get_num(yyjson_arr_get(rect, 3))});
            if (yyjson_obj_get(expect, "length")) {
                double len = 0;
                for (const auto& l : c.lines) len += geometry::length(l);
                if (!near(len, num(expect, "length", 0))) return report("FAIL", name, operation, "length " + std::to_string(len));
                return report("PASS", name, operation);
            }
            size_t holes = 0;
            for (const auto& poly : c.areas) holes += poly.size() - 1;
            if (!near(geometry::area(c.areas), num(expect, "area", 0)) ||
                c.areas.size() != size_t(num(expect, "polygons", double(c.areas.size()))) ||
                holes != size_t(num(expect, "holes", double(holes))))
                return report("FAIL", name, operation, "area " + std::to_string(geometry::area(c.areas)));
            return report("PASS", name, operation);
        }
        Result r;
        try {
            r = run(operation, inputs, params);
        } catch (const std::logic_error& e) {
            if (std::string(e.what()) == "unsupported") return report("SKIP", name, operation, "operation not supported");
            throw;
        }
        const double tolerance = num(expect, "tolerance", 1e-6);
        if (yyjson_val* a = yyjson_obj_get(expect, "area")) {
            const double area = geometry::area(r.areas), want = yyjson_get_num(a);
            if (std::abs(area - want) > tolerance * std::max(std::abs(want), 1.0))
                return report("FAIL", name, operation, "area " + std::to_string(area) + ", want " + std::to_string(want));
        }
        size_t holes = 0, vertices = 0;
        for (const auto& p : r.areas) {
            holes += p.size() - 1;
            for (const auto& ring : p) vertices += ring.size() - 1;
        }
        for (const auto& l : r.lines) vertices += l.size();
        auto count = [&](const char* key, size_t got) {
            yyjson_val* n = yyjson_obj_get(expect, key);
            if (!n || size_t(yyjson_get_num(n)) == got) return true;
            report("FAIL", name, operation,
                   std::to_string(got) + " " + key + ", want " + std::to_string(size_t(yyjson_get_num(n))));
            return false;
        };
        if (!count("polygons", r.areas.size()) || !count("holes", holes) || !count("vertices", vertices)) return;
        report("PASS", name, operation);
    } catch (const std::exception& e) {
        report("FAIL", name, operation, e.what());
    }
}

// corpus/slides.json: each slide's geometry (the model's slide block), by the slide's name
// without its extension.
std::map<std::string, Slide> slideGeometry(const fs::path& root) {
    std::map<std::string, Slide> out;
    Doc d(slurp(root / "corpus/slides.json"));
    size_t i, n;
    yyjson_val* s;
    yyjson_arr_foreach(yyjson_obj_get(d.root(), "slides"), i, n, s) {
        const std::string name = sv(yyjson_obj_get(s, "name"));
        yyjson_val* g = yyjson_obj_get(s, "geometry");
        Slide sl;
        auto get = [&](const char* k, std::optional<double>* v) {
            if (yyjson_val* x = yyjson_obj_get(g, k); yyjson_is_num(x)) *v = yyjson_get_num(x);
        };
        get("width", &sl.width);
        get("height", &sl.height);
        get("mppX", &sl.mppX);
        get("mppY", &sl.mppY);
        get("offsetXnm", &sl.offsetXnm);
        get("offsetYnm", &sl.offsetYnm);
        out[name.substr(0, name.rfind('.'))] = sl;
    }
    return out;
}

// A vendor sample, formats/<format>/<slide>.<case>.<ext>, must read as its expected.json.
// Viewers' working sidecars (<slide>.xml, <slide>.ndpi.ndpa) aren't samples.
void formatSample(const fs::path& file, const fs::path& root, const std::map<std::string, Slide>& slides) {
    const std::string fname = file.filename().string(), ext = file.extension().string();
    std::vector<std::pair<std::string, std::optional<Slide>>> candidates;
    for (const auto& [stem, slide] : slides)
        if (fname.rfind(stem + ".", 0) == 0) candidates.push_back({stem, slide});
    // A sample of a slide that isn't public (not in slides.json) is read without its geometry.
    if (candidates.empty() && fname.find('.') != std::string::npos)
        candidates.push_back({fname.substr(0, fname.find('.')), std::nullopt});
    for (const auto& [stem, slide] : candidates) {
        if (fname.size() <= stem.size() + 1 + ext.size()) return;  // <slide><ext>: a working sidecar
        const std::string kase = fname.substr(stem.size() + 1, fname.size() - stem.size() - 1 - ext.size());
        if (kase.empty() || kase.find('.') != std::string::npos || kase == "svs" || kase == "ndpi" || kase == "bif") return;
        const std::string name = rel(file, root);
        const fs::path expected = file.parent_path() / (stem + "." + kase + ".expected.json");
        if (!fs::exists(expected)) return report("SKIP", name, "read", "no expected.json");
        try {
            ReadOptions o;
            o.slide = slide;
            o.name = fname;
            o.idClock = 0;  // ids a reader generates, the same every run
            // A file, or a SlideViewer sample: the files SlideViewer wrote into the slide's folder.
            const std::string out = writeJson(readAnnotationsFile(file.u8string(), o).document);
            Doc a(slurp(expected)), b(out);
            std::string why;
            coordinateTolerance = file.parent_path().filename() == "ndpa" ? 1e-3 : 1e-6;
            const bool same = equalValues(a.root(), b.root(), "", &why);
            coordinateTolerance = 1e-6;
            if (!same) return report("FAIL", name, "read", why);
            report("PASS", name, "read");

            // Written back to its own format: nothing dropped, and it reads the same.
            const std::string format = file.parent_path().filename().string();
            if (format != "aperio" && format != "ndpa" && format != "asap" && format != "histomicstk") return;  // no writer yet
            const Document doc = readAnnotations(slurp(file), o).document;
            const bool ndpa = format == "ndpa";
            const FormatWriteResult w = ndpa                     ? writeNdpa(doc)
                                        : format == "asap"        ? writeAsap(doc)
                                        : format == "histomicstk" ? writeHistomicstk(doc)
                                                                  : writeAperio(doc);
            // What it drops must be what drops.json says (for a vendor's own sample, nothing).
            const fs::path dropsFile = file.parent_path() / (stem + "." + kase + ".drops.json");
            size_t expectedDrops = 0;
            if (fs::exists(dropsFile)) expectedDrops = yyjson_arr_size(Doc(slurp(dropsFile)).root());
            if (w.drops.size() != expectedDrops)
                return report("FAIL", name, "write", std::to_string(w.drops.size()) + " drops, want " +
                                                         std::to_string(expectedDrops) +
                                                         (w.drops.empty() ? "" : "; e.g. " + w.drops[0].what + " at " +
                                                                                      w.drops[0].where + ": " + w.drops[0].detail));
            Doc first(writeJson(doc)), again(writeJson(readAnnotations(w.text, o).document));
            coordinateTolerance = ndpa ? 1e-3 : 1e-6;
            recomputedMeasures = true;
            const bool kept = equalValues(first.root(), again.root(), "", &why);
            recomputedMeasures = false;
            coordinateTolerance = 1e-6;
            if (!kept) return report("FAIL", name, "write", why);
            report("PASS", name, "write");
        } catch (const std::exception& e) {
            report("FAIL", name, "read", e.what());
        }
        return;
    }
}

// Files (or, with folders, folders) under dir whose names end in suffix.
std::vector<fs::path> files(const fs::path& dir, const std::string& suffix, bool folders = false) {
    std::vector<fs::path> out;
    if (!fs::exists(dir)) return out;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        const std::string n = e.path().filename().string();
        if ((folders ? e.is_directory() : e.is_regular_file()) && n.size() >= suffix.size() &&
            n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0)
            out.push_back(e.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

// With --comma-locale, the corpus is run in a locale with a decimal comma and a single-byte
// character set (German, ISO 8859-1 or Windows-1252), as an app may set one: the library's
// numbers and text must come out as they do in the C locale. Exits 77 (skipped) if the
// system has no such locale.
bool commaLocale() {
    for (const char* name : {"de_DE.ISO-8859-1", "de_DE.ISO8859-1", "de_DE.iso88591", "de_DE", "de_DE@euro", "de-DE",
                             "German_Germany.1252"}) {
        if (!std::setlocale(LC_ALL, name)) continue;
        const std::lconv* l = std::localeconv();
        if (std::string(l->decimal_point) != ",") continue;
        try {
            std::locale::global(std::locale(name));
        } catch (const std::runtime_error&) {
            // the C library's locale alone
        }
        std::printf("locale %s\n", name);
        return true;
    }
    return false;
}

int main(int argc, char** argv) {
    int arg = 1;
    if (argc > arg && std::string(argv[arg]) == "--comma-locale") {
        if (!commaLocale()) {
            std::printf("skipped: no German locale with a decimal comma on this system\n");
            return 77;
        }
        ++arg;
    }
    const fs::path root = argc > arg ? argv[arg] : ".";
    for (const auto& p : files(root / "schema/tests/valid", ".json")) canonical(p, root);
    for (const auto& p : files(root / "corpus/canonical", ".json")) canonical(p, root);
    for (const auto& p : files(root / "corpus/formats", ".expected.json")) canonical(p, root);
    for (const auto& p : files(root / "schema/tests/invalid", ".json")) invalid(p, root);
    const auto slides = slideGeometry(root);
    for (const char* ext : {".xml", ".ndpa", ".annotations", ".json", ".dcm", ".geojson"})
        for (const auto& p : files(root / "corpus/formats", ext)) formatSample(p, root, slides);
    for (const auto& p : files(root / "corpus/formats", ".slideviewer", true)) formatSample(p, root, slides);
    for (const auto& p : files(root / "corpus/geometry", ".json")) fixture(p, root);
    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
