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
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "wsiannotations/geometry.hpp"
#include "wsiannotations/json.hpp"
#include "yyjson.h"

namespace fs = std::filesystem;
using namespace wsiannotations;

namespace {

int failures = 0;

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
        if (std::abs(yyjson_get_num(a) - yyjson_get_num(b)) <= 1e-6) return true;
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

void fixture(const fs::path& file, const fs::path& root) {
    const std::string name = rel(file, root);
    Doc f(slurp(file));
    yyjson_val* op = yyjson_obj_get(f.root(), "operation");
    const std::string operation = yyjson_is_str(op) ? sv(op) : "?";
    if (operation != "union") return report("SKIP", name, operation, "operation not supported yet");
    try {
        std::vector<geometry::MultiPolygon> inputs;
        size_t idx, max;
        yyjson_val* g;
        yyjson_arr_foreach(yyjson_obj_get(f.root(), "input"), idx, max, g) {
            size_t len = 0;
            char* text = yyjson_val_write(g, 0, &len);
            inputs.push_back(readGeometry(std::string(text, len)).toMultiPolygon());
            std::free(text);
        }
        const geometry::MultiPolygon result = geometry::unite(inputs);
        yyjson_val* expect = yyjson_obj_get(f.root(), "expect");
        const double area = geometry::area(result);
        const double want = yyjson_get_num(yyjson_obj_get(expect, "area"));
        yyjson_val* tol = yyjson_obj_get(expect, "tolerance");
        const double tolerance = yyjson_is_num(tol) ? yyjson_get_num(tol) : 1e-6;
        if (std::abs(area - want) > tolerance * std::max(std::abs(want), 1.0))
            return report("FAIL", name, operation, "area " + std::to_string(area) + ", want " + std::to_string(want));
        size_t holes = 0;
        for (const auto& p : result) holes += p.size() - 1;
        if (yyjson_val* n = yyjson_obj_get(expect, "polygons"); n && size_t(yyjson_get_num(n)) != result.size())
            return report("FAIL", name, operation, std::to_string(result.size()) + " polygons, want " +
                                                       std::to_string(size_t(yyjson_get_num(n))));
        if (yyjson_val* n = yyjson_obj_get(expect, "holes"); n && size_t(yyjson_get_num(n)) != holes)
            return report("FAIL", name, operation,
                          std::to_string(holes) + " holes, want " + std::to_string(size_t(yyjson_get_num(n))));
        report("PASS", name, operation);
    } catch (const std::exception& e) {
        report("FAIL", name, operation, e.what());
    }
}

std::vector<fs::path> files(const fs::path& dir, const std::string& suffix) {
    std::vector<fs::path> out;
    if (!fs::exists(dir)) return out;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        const std::string n = e.path().filename().string();
        if (e.is_regular_file() && n.size() >= suffix.size() && n.compare(n.size() - suffix.size(), suffix.size(), suffix) == 0)
            out.push_back(e.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path root = argc > 1 ? argv[1] : ".";
    for (const auto& p : files(root / "schema/tests/valid", ".json")) canonical(p, root);
    for (const auto& p : files(root / "corpus/canonical", ".json")) canonical(p, root);
    for (const auto& p : files(root / "corpus/formats", ".expected.json")) canonical(p, root);
    for (const auto& p : files(root / "schema/tests/invalid", ".json")) invalid(p, root);
    for (const auto& p : files(root / "corpus/geometry", ".json")) fixture(p, root);
    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
