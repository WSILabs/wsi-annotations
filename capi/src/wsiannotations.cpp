// The C API over the C++ core. No exception crosses this boundary.
#include "wsiannotations.h"

#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <string>

#include "wsiannotations/geometry.hpp"
#include "wsiannotations/json.hpp"

using namespace wsiannotations;

struct wsiannotations_document {
    Document doc;
    std::vector<Issue> issues;
};

struct wsiannotations_geometry {
    Geometry g;
};

namespace {

thread_local std::string lastError;

wsiannotations_status fail(wsiannotations_status s, std::string message) {
    lastError = std::move(message);
    return s;
}

// Runs f, turning exceptions into a status and the last error.
template <typename F>
wsiannotations_status guarded(F&& f) {
    try {
        return f();
    } catch (const ReadError& e) {
        return fail(e.code() == "unsupported-version" ? WSIANNOTATIONS_ERROR_UNSUPPORTED_VERSION
                                                     : WSIANNOTATIONS_ERROR_PARSE,
                    e.what());
    } catch (const std::bad_alloc&) {
        return fail(WSIANNOTATIONS_ERROR_INTERNAL, "out of memory");
    } catch (const std::exception& e) {
        return fail(WSIANNOTATIONS_ERROR_INTERNAL, e.what());
    } catch (...) {
        return fail(WSIANNOTATIONS_ERROR_INTERNAL, "unknown error");
    }
}

// A malloc'd, NUL-terminated copy, for wsiannotations_free.
wsiannotations_status giveString(const std::string& s, char** out, size_t* size) {
    char* p = static_cast<char*>(std::malloc(s.size() + 1));
    if (!p) return fail(WSIANNOTATIONS_ERROR_INTERNAL, "out of memory");
    std::memcpy(p, s.data(), s.size());
    p[s.size()] = '\0';
    *out = p;
    if (size) *size = s.size();
    return WSIANNOTATIONS_OK;
}

const Feature* featureAt(const wsiannotations_document* d, size_t layer, size_t feature) {
    if (!d || layer >= d->doc.layers.size() || feature >= d->doc.layers[layer].features.size()) return nullptr;
    return &d->doc.layers[layer].features[feature];
}

}  // namespace

extern "C" {

const char* wsiannotations_version(void) { return libraryVersion(); }
const char* wsiannotations_spec_version(void) { return kSpecVersion; }
const char* wsiannotations_last_error(void) { return lastError.c_str(); }
void wsiannotations_free(void* p) { std::free(p); }

wsiannotations_status wsiannotations_document_read_json(const char* data, size_t size, const char* name, int flags,
                                                        wsiannotations_document** out) {
    if (!out || (!data && size)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        ReadOptions o;
        if (name) o.name = name;
        o.bestEffortNewerMajor = (flags & WSIANNOTATIONS_READ_BEST_EFFORT) != 0;
        ReadResult r = readJson(std::string_view(data ? data : "", size), o);
        *out = new wsiannotations_document{std::move(r.document), std::move(r.issues)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_document_write_json(const wsiannotations_document* doc, int flags, char** out,
                                                         size_t* size) {
    if (!doc || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        WriteOptions o;
        o.pretty = (flags & WSIANNOTATIONS_WRITE_PRETTY) != 0;
        return giveString(writeJson(doc->doc, o), out, size);
    });
}

void wsiannotations_document_free(wsiannotations_document* doc) { delete doc; }

size_t wsiannotations_document_issue_count(const wsiannotations_document* doc) { return doc ? doc->issues.size() : 0; }

wsiannotations_status wsiannotations_document_issue(const wsiannotations_document* doc, size_t index,
                                                    wsiannotations_severity* severity, const char** code,
                                                    const char** message, const char** path) {
    if (!doc || index >= doc->issues.size()) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "no such issue");
    const Issue& i = doc->issues[index];
    if (severity) *severity = i.severity == Issue::Severity::Error ? WSIANNOTATIONS_ERROR : WSIANNOTATIONS_WARNING;
    if (code) *code = i.code.c_str();
    if (message) *message = i.message.c_str();
    if (path) *path = i.path.c_str();
    return WSIANNOTATIONS_OK;
}

size_t wsiannotations_document_layer_count(const wsiannotations_document* doc) {
    return doc ? doc->doc.layers.size() : 0;
}

size_t wsiannotations_layer_feature_count(const wsiannotations_document* doc, size_t layer) {
    return doc && layer < doc->doc.layers.size() ? doc->doc.layers[layer].features.size() : 0;
}

wsiannotations_status wsiannotations_feature_id(const wsiannotations_document* doc, size_t layer, size_t feature,
                                                const char** id) {
    const Feature* f = featureAt(doc, layer, feature);
    if (!f || !id) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "no such feature");
    *id = f->id.c_str();
    return WSIANNOTATIONS_OK;
}

wsiannotations_status wsiannotations_feature_properties_json(const wsiannotations_document* doc, size_t layer,
                                                             size_t feature, char** out, size_t* size) {
    const Feature* f = featureAt(doc, layer, feature);
    if (!f || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "no such feature");
    return guarded([&] { return giveString(f->properties, out, size); });
}

wsiannotations_status wsiannotations_feature_geometry(const wsiannotations_document* doc, size_t layer,
                                                      size_t feature, wsiannotations_geometry** out) {
    const Feature* f = featureAt(doc, layer, feature);
    if (!f || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "no such feature");
    return guarded([&] {
        *out = new wsiannotations_geometry{f->geometry};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_geometry_from_geojson(const char* data, size_t size,
                                                           wsiannotations_geometry** out) {
    if (!out || (!data && size)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        *out = new wsiannotations_geometry{readGeometry(std::string_view(data ? data : "", size))};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_geometry_to_geojson(const wsiannotations_geometry* g, char** out, size_t* size) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] { return giveString(writeGeometry(g->g), out, size); });
}

void wsiannotations_geometry_free(wsiannotations_geometry* g) { delete g; }

double wsiannotations_geometry_area(const wsiannotations_geometry* g) {
    return g ? geometry::area(g->g.toMultiPolygon()) : 0;
}

wsiannotations_status wsiannotations_union(const wsiannotations_geometry* const* inputs, size_t count,
                                           wsiannotations_geometry** out) {
    if (!out || (!inputs && count)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    std::vector<geometry::MultiPolygon> all;
    all.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        if (!inputs[i]) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null geometry");
        if (!inputs[i]->g.isArea())
            return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "union takes polygons and multipolygons only");
        all.push_back(inputs[i]->g.toMultiPolygon());
    }
    return guarded([&] {
        *out = new wsiannotations_geometry{Geometry::fromMultiPolygon(geometry::unite(all))};
        return WSIANNOTATIONS_OK;
    });
}

}  // extern "C"
