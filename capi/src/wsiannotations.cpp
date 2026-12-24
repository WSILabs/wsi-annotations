// The C API over the C++ core. No exception crosses this boundary.
#include "wsiannotations.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>

#include "wsiannotations/formats.hpp"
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

struct wsiannotations_ragged {
    RaggedArrays r;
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
                    : e.code() == "needs-slide"       ? WSIANNOTATIONS_ERROR_NEEDS_SLIDE
                    : e.code() == "missing-file"      ? WSIANNOTATIONS_ERROR_FILE
                                                      : WSIANNOTATIONS_ERROR_PARSE,
                    e.what());
    } catch (const std::invalid_argument& e) {
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, e.what());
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

geometry::Units unitsOf(const wsiannotations_units* u) {
    return u ? geometry::Units::microns(u->mpp_x, u->mpp_y) : geometry::Units::pixels();
}

bool isLines(const Geometry& g) {
    return g.type == GeometryType::LineString || g.type == GeometryType::MultiLineString;
}

std::vector<geometry::Line> linesOf(const Geometry& g) {
    std::vector<geometry::Line> out;
    for (const auto& part : g.parts) out.push_back(part.at(0));
    return out;
}

wsiannotations_status give(const geometry::MultiPolygon& mp, wsiannotations_geometry** out) {
    *out = new wsiannotations_geometry{Geometry::fromMultiPolygon(mp)};
    return WSIANNOTATIONS_OK;
}

wsiannotations_status needAreas(std::initializer_list<const wsiannotations_geometry*> gs) {
    for (const auto* g : gs) {
        if (!g) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null geometry");
        if (!g->g.isArea()) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "this operation takes polygons and multipolygons");
    }
    return WSIANNOTATIONS_OK;
}

template <typename Op>
wsiannotations_status binaryOp(const wsiannotations_geometry* a, const wsiannotations_geometry* b,
                               wsiannotations_geometry** out, Op op) {
    if (!out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (auto st = needAreas({a, b})) return st;
    return guarded([&] { return give(op(a->g.toMultiPolygon(), b->g.toMultiPolygon()), out); });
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
        if (flags & WSIANNOTATIONS_READ_REPRODUCIBLE_IDS) o.idClock = 0;
        ReadResult r = readJson(std::string_view(data ? data : "", size), o);
        *out = new wsiannotations_document{std::move(r.document), std::move(r.issues)};
        return WSIANNOTATIONS_OK;
    });
}

}  // extern "C"

namespace {

std::optional<Slide> slideOf(const wsiannotations_slide* slide) {
    if (!slide) return std::nullopt;
    Slide s;
    auto set = [](double v, std::optional<double>* f) {
        if (!std::isnan(v)) *f = v;
    };
    set(slide->width, &s.width);
    set(slide->height, &s.height);
    set(slide->mpp_x, &s.mppX);
    set(slide->mpp_y, &s.mppY);
    set(slide->offset_x_nm, &s.offsetXnm);
    set(slide->offset_y_nm, &s.offsetYnm);
    return s;
}

std::string jsonQuote(const std::string& s) {
    std::string out = "\"";
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += ch;
        } else if (c < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        } else {
            out += ch;
        }
    }
    return out + "\"";
}


// The drops as a JSON list of {where, what, detail}.
std::string dropsJson(const std::vector<Drop>& drops) {
    std::string list = "[";
    for (size_t i = 0; i < drops.size(); ++i)
        list += std::string(i ? "," : "") + "{\"where\":" + jsonQuote(drops[i].where) + ",\"what\":" +
                jsonQuote(drops[i].what) + ",\"detail\":" + jsonQuote(drops[i].detail) + "}";
    return list + "]";
}

ReadOptions readOptions(const char* name, const wsiannotations_slide* slide, int flags) {
    ReadOptions o;
    if (name) o.name = name;
    o.bestEffortNewerMajor = (flags & WSIANNOTATIONS_READ_BEST_EFFORT) != 0;
    if (flags & WSIANNOTATIONS_READ_REPRODUCIBLE_IDS) o.idClock = 0;
    o.groupsAsClasses = (flags & WSIANNOTATIONS_READ_GROUPS_AS_CLASSES) != 0;
    o.slide = slideOf(slide);
    return o;
}
}  // namespace

extern "C" {

wsiannotations_status wsiannotations_document_read(const char* data, size_t size, const char* name,
                                                   const wsiannotations_slide* slide, int flags,
                                                   wsiannotations_document** out, const char** format) {
    if (!out || (!data && size)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        const std::string_view text(data ? data : "", size);
        if (format) *format = formatName(detectFormat(text));
        ReadResult r = readAnnotations(text, readOptions(name, slide, flags));
        *out = new wsiannotations_document{std::move(r.document), std::move(r.issues)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_document_read_file(const char* path, const char* name,
                                                        const wsiannotations_slide* slide, int flags,
                                                        wsiannotations_document** out, const char** format) {
    if (!out || !path) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        Format f = Format::Unknown;
        ReadResult r = readAnnotationsFile(path, readOptions(name, slide, flags), &f);
        if (format) *format = formatName(f);
        *out = new wsiannotations_document{std::move(r.document), std::move(r.issues)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_slideviewer_data_files(const char* ini, size_t ini_size, const char* index,
                                                            size_t index_size, char** out) {
    if (!out || (!ini && ini_size) || (!index && index_size)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        std::string list = "[";
        for (const std::string& n : slideviewerDataFiles({ini ? ini : "", ini_size}, {index ? index : "", index_size}))
            list += (list.size() > 1 ? "," : "") + jsonQuote(n);
        return giveString(list + "]", out, nullptr);
    });
}

wsiannotations_status wsiannotations_document_read_slideviewer(const char* const* names, const char* const* data,
                                                               const size_t* sizes, size_t count,
                                                               const wsiannotations_slide* slide, int flags,
                                                               wsiannotations_document** out) {
    if (!out || (count && (!names || !data || !sizes))) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        SlideFiles files;
        for (size_t i = 0; i < count; ++i) {
            if (!names[i] || (!data[i] && sizes[i])) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
            files[names[i]] = std::string_view(data[i] ? data[i] : "", sizes[i]);
        }
        ReadResult r = readSlideviewer(files, readOptions(nullptr, slide, flags));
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


wsiannotations_status wsiannotations_document_write(const wsiannotations_document* doc, const char* format,
                                                    const wsiannotations_slide* slide, int flags, char** out,
                                                    size_t* size, char** drops) {
    if (!doc || !format || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (drops) *drops = nullptr;
    return guarded([&] {
        const std::string f = format;
        FormatWriteResult w;
        if (f == "json") {
            WriteOptions o;
            o.pretty = (flags & WSIANNOTATIONS_WRITE_PRETTY) != 0;
            w.text = writeJson(doc->doc, o);
        } else if (f == "aperio") {
            w = writeAperio(doc->doc);
        } else if (f == "asap") {
            w = writeAsap(doc->doc, (flags & WSIANNOTATIONS_WRITE_SKIP_NEGATIVE) != 0);
        } else if (f == "histomicstk") {
            w = writeHistomicstk(doc->doc);
        } else if (f == "geojson") {
            w = writeGeojson(doc->doc, (flags & WSIANNOTATIONS_WRITE_PRETTY) != 0);
        } else if (f == "qupath") {
            w = writeQupath(doc->doc, (flags & WSIANNOTATIONS_WRITE_PRETTY) != 0);
        } else if (f == "ndpa") {
            w = writeNdpa(doc->doc, slideOf(slide), (flags & WSIANNOTATIONS_WRITE_SKIP_NEGATIVE) != 0);
        } else {
            return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "unknown format " + f + ": json, geojson, qupath, histomicstk, aperio, ndpa or asap");
        }
        if (drops)
            if (auto st = giveString(dropsJson(w.drops), drops, nullptr)) return st;
        return giveString(w.text, out, size);
    });
}

wsiannotations_status wsiannotations_document_write_dicom(const wsiannotations_document* doc, const char* slide,
                                                          size_t slide_size, char** out, size_t* size, char** drops) {
    if (!doc || !out || !size || (!slide && slide_size)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (drops) *drops = nullptr;
    return guarded([&] {
        DicomWriteOptions o;
        if (slide) o.slide.assign(slide, slide_size);
        const FormatWriteResult w = writeDicom(doc->doc, o);
        if (drops)
            if (auto st = giveString(dropsJson(w.drops), drops, nullptr)) return st;
        return giveString(w.text, out, size);
    });
}

wsiannotations_status wsiannotations_document_write_coco(const wsiannotations_document* doc, const char* options,
                                                         char** out, size_t* size, char** drops) {
    if (!doc || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (drops) *drops = nullptr;
    return guarded([&] {
        const FormatWriteResult w = writeCoco(doc->doc, cocoOptionsFromJson(options ? options : ""));
        if (drops)
            if (auto st = giveString(dropsJson(w.drops), drops, nullptr)) return st;
        return giveString(w.text, out, size);
    });
}

wsiannotations_status wsiannotations_document_mask(const wsiannotations_document* doc, const char* options,
                                                   unsigned char** out, size_t* size, char** info) {
    if (!doc || !out || !size) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (info) *info = nullptr;
    return guarded([&] {
        bool png = false;
        const Mask m = rasterize(doc->doc, maskOptionsFromJson(options ? options : "", &png));
        std::string text = "{\"width\":" + std::to_string(m.width) + ",\"height\":" + std::to_string(m.height) +
                           ",\"bytes_per_pixel\":" + std::to_string(m.bytesPerPixel) + ",\"labels\":[";
        for (size_t i = 0; i < m.labels.size(); ++i) text += (i ? "," : "") + jsonQuote(m.labels[i]);
        text += "],\"drops\":" + dropsJson(m.drops) + "}";
        if (info)
            if (auto st = giveString(text, info, nullptr)) return st;
        const std::string pngBytes = png ? encodePng(m) : std::string();
        const size_t n = png ? pngBytes.size() : m.pixels.size();
        auto* p = static_cast<unsigned char*>(std::malloc(n ? n : 1));
        if (!p) return fail(WSIANNOTATIONS_ERROR_INTERNAL, "out of memory");
        if (n) std::memcpy(p, png ? reinterpret_cast<const unsigned char*>(pngBytes.data()) : m.pixels.data(), n);
        *out = p;
        *size = n;
        return WSIANNOTATIONS_OK;
    });
}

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

wsiannotations_status wsiannotations_geometry_from_wkb(const unsigned char* data, size_t size,
                                                       wsiannotations_geometry** out) {
    if (!out || (!data && size)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        const char* bytes = data ? reinterpret_cast<const char*>(data) : "";
        *out = new wsiannotations_geometry{readWkb(std::string_view(bytes, size))};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_geometry_to_wkb(const wsiannotations_geometry* g, unsigned char** out, size_t* size) {
    if (!g || !out || !size) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        const std::string w = writeWkb(g->g);
        auto* p = static_cast<unsigned char*>(std::malloc(w.size() ? w.size() : 1));
        if (!p) return fail(WSIANNOTATIONS_ERROR_INTERNAL, "out of memory");
        std::memcpy(p, w.data(), w.size());
        *out = p;
        *size = w.size();
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_geometry_from_wkt(const char* data, size_t size, wsiannotations_geometry** out) {
    if (!out || (!data && size)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        *out = new wsiannotations_geometry{readWkt(std::string_view(data ? data : "", size))};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_geometry_to_wkt(const wsiannotations_geometry* g, char** out, size_t* size) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] { return giveString(writeWkt(g->g), out, size); });
}

static bool raggedFamily(int family, RaggedFamily* out) {
    if (family < 0 || family > 3) return false;
    *out = RaggedFamily(family);
    return true;
}

wsiannotations_status wsiannotations_ragged_from_geometries(const wsiannotations_geometry* const* geometries, size_t count,
                                                            int family, wsiannotations_ragged** out) {
    RaggedFamily f;
    if (!out || (!geometries && count)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    if (!raggedFamily(family, &f)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "family is 0 to 3");
    *out = nullptr;
    return guarded([&] {
        std::vector<const Geometry*> gs;
        gs.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (!geometries[i]) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null geometry");
            gs.push_back(&geometries[i]->g);
        }
        *out = new wsiannotations_ragged{toRagged(gs, f)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_ragged_from_document(const wsiannotations_document* doc, size_t layer, int family,
                                                          wsiannotations_ragged** out) {
    RaggedFamily f;
    if (!doc || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    if (!raggedFamily(family, &f)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "family is 0 to 3");
    if (layer != size_t(-1) && layer >= doc->doc.layers.size())
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "no such layer");
    *out = nullptr;
    return guarded([&] {
        std::vector<const Geometry*> gs;
        for (size_t li = 0; li < doc->doc.layers.size(); ++li)
            if (layer == size_t(-1) || li == layer)
                for (const Feature& ft : doc->doc.layers[li].features) gs.push_back(&ft.geometry);
        *out = new wsiannotations_ragged{toRagged(gs, f)};
        return WSIANNOTATIONS_OK;
    });
}

void wsiannotations_ragged_info(const wsiannotations_ragged* r, int* type, size_t* point_count, size_t* offset_arrays,
                                size_t* geometry_count) {
    if (type) *type = r ? r->r.type : -1;
    if (point_count) *point_count = r ? r->r.coords.size() / 2 : 0;
    if (offset_arrays) *offset_arrays = r ? r->r.offsets.size() : 0;
    if (geometry_count) *geometry_count = r ? r->r.index.size() : 0;
}

const double* wsiannotations_ragged_coords(const wsiannotations_ragged* r) { return r ? r->r.coords.data() : nullptr; }

const int64_t* wsiannotations_ragged_offsets(const wsiannotations_ragged* r, size_t i, size_t* size) {
    if (!r || i >= r->r.offsets.size()) {
        if (size) *size = 0;
        return nullptr;
    }
    if (size) *size = r->r.offsets[i].size();
    return r->r.offsets[i].data();
}

const int64_t* wsiannotations_ragged_index(const wsiannotations_ragged* r) { return r ? r->r.index.data() : nullptr; }

void wsiannotations_ragged_free(wsiannotations_ragged* r) { delete r; }

wsiannotations_status wsiannotations_geometries_from_ragged(int type, const double* coords, size_t point_count,
                                                            const int64_t* const* offsets, const size_t* offset_sizes,
                                                            size_t offset_arrays, wsiannotations_geometry*** out,
                                                            size_t* count) {
    if (!out || !count || (offset_arrays && (!offsets || !offset_sizes)))
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    *count = 0;
    return guarded([&] {
        std::vector<std::pair<const int64_t*, size_t>> o;
        for (size_t k = 0; k < offset_arrays; ++k) o.emplace_back(offsets[k], offset_sizes[k]);
        std::vector<Geometry> gs = fromRagged(type, coords, point_count, o);
        auto** arr = static_cast<wsiannotations_geometry**>(std::malloc((gs.size() ? gs.size() : 1) * sizeof(void*)));
        if (!arr) return fail(WSIANNOTATIONS_ERROR_INTERNAL, "out of memory");
        size_t made = 0;
        try {
            for (; made < gs.size(); ++made) arr[made] = new wsiannotations_geometry{std::move(gs[made])};
        } catch (...) {
            for (size_t i = 0; i < made; ++i) delete arr[i];
            std::free(arr);
            throw;
        }
        *out = arr;
        *count = made;
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_geometry_area(const wsiannotations_geometry* g, const wsiannotations_units* units,
                                                   double* out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        *out = geometry::area(g->g.toMultiPolygon(), unitsOf(units));
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_geometry_length(const wsiannotations_geometry* g,
                                                     const wsiannotations_units* units, double* out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        const geometry::Units u = unitsOf(units);
        double total = 0;
        if (g->g.isArea()) {
            total = geometry::perimeter(g->g.toMultiPolygon(), u);
        } else if (isLines(g->g)) {
            for (const auto& l : linesOf(g->g)) total += geometry::length(l, u);
        }
        *out = total;
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_document_units(const wsiannotations_document* doc, wsiannotations_units* out) {
    if (!doc || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    const auto& slide = doc->doc.slide;
    if (!slide) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "the document has no slide block, so no mppX or mppY");
    if (!slide->mppX) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "the document's slide block has no mppX");
    if (!slide->mppY) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "the document's slide block has no mppY");
    *out = {*slide->mppX, *slide->mppY};
    return WSIANNOTATIONS_OK;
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


wsiannotations_status wsiannotations_difference(const wsiannotations_geometry* a, const wsiannotations_geometry* b,
                                                wsiannotations_geometry** out) {
    return binaryOp(a, b, out, geometry::difference);
}

wsiannotations_status wsiannotations_intersection(const wsiannotations_geometry* a, const wsiannotations_geometry* b,
                                                  wsiannotations_geometry** out) {
    return binaryOp(a, b, out, geometry::intersection);
}

wsiannotations_status wsiannotations_symmetric_difference(const wsiannotations_geometry* a,
                                                          const wsiannotations_geometry* b,
                                                          wsiannotations_geometry** out) {
    return binaryOp(a, b, out, geometry::symmetricDifference);
}

wsiannotations_status wsiannotations_offset(const wsiannotations_geometry* areas, double distance,
                                            wsiannotations_join join, double miter_limit,
                                            const wsiannotations_units* units, wsiannotations_geometry** out) {
    if (!out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (auto st = needAreas({areas})) return st;
    if (join < WSIANNOTATIONS_JOIN_ROUND || join > WSIANNOTATIONS_JOIN_BEVEL)
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "unknown join");
    return guarded([&] {
        geometry::OffsetOptions o;
        o.join = static_cast<geometry::Join>(join);
        o.miterLimit = miter_limit;
        o.units = unitsOf(units);
        return give(geometry::offset(areas->g.toMultiPolygon(), distance, o), out);
    });
}

wsiannotations_status wsiannotations_buffer(const wsiannotations_geometry* lines, double distance,
                                            wsiannotations_join join, wsiannotations_end end, double miter_limit,
                                            const wsiannotations_units* units, wsiannotations_geometry** out) {
    if (!out || !lines) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (!isLines(lines->g)) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "buffer takes lines and multilines");
    if (join < WSIANNOTATIONS_JOIN_ROUND || join > WSIANNOTATIONS_JOIN_BEVEL || end < WSIANNOTATIONS_END_ROUND ||
        end > WSIANNOTATIONS_END_SQUARE)
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "unknown join or end");
    return guarded([&] {
        geometry::BufferOptions o;
        o.join = static_cast<geometry::Join>(join);
        o.end = static_cast<geometry::End>(end);
        o.miterLimit = miter_limit;
        o.units = unitsOf(units);
        std::vector<geometry::MultiPolygon> parts;
        for (const auto& l : linesOf(lines->g)) parts.push_back(geometry::buffer(l, distance, o));
        return give(parts.size() == 1 ? parts[0] : geometry::unite(parts), out);
    });
}

wsiannotations_status wsiannotations_simplify(const wsiannotations_geometry* g, double tolerance,
                                              const wsiannotations_units* units, wsiannotations_geometry** out) {
    if (!out || !g) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (!g->g.isArea() && !isLines(g->g)) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "simplify takes areas and lines");
    return guarded([&] {
        const geometry::Units u = unitsOf(units);
        if (g->g.isArea()) return give(geometry::simplify(g->g.toMultiPolygon(), tolerance, u), out);
        Geometry r = g->g;
        for (auto& part : r.parts) part.at(0) = geometry::simplify(part.at(0), tolerance, u);
        *out = new wsiannotations_geometry{std::move(r)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_fill_holes(const wsiannotations_geometry* g, double max_area,
                                                const wsiannotations_units* units, wsiannotations_geometry** out) {
    if (!out || !g) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (!g->g.isArea()) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "fill holes takes areas");
    return guarded([&] { return give(geometry::fillHoles(g->g.toMultiPolygon(), max_area, unitsOf(units)), out); });
}

wsiannotations_status wsiannotations_remove_small_pieces(const wsiannotations_geometry* g, double min_area,
                                                         const wsiannotations_units* units, wsiannotations_geometry** out) {
    if (!out || !g) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (!g->g.isArea()) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "remove small pieces takes areas");
    return guarded([&] { return give(geometry::removeSmallPieces(g->g.toMultiPolygon(), min_area, unitsOf(units)), out); });
}

wsiannotations_status wsiannotations_split(const wsiannotations_geometry* areas,
                                           const wsiannotations_geometry* const* lines, size_t count,
                                           wsiannotations_geometry** out) {
    if (!out || (!lines && count)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (auto st = needAreas({areas})) return st;
    std::vector<geometry::Line> cuts;
    for (size_t i = 0; i < count; ++i) {
        if (!lines[i]) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null geometry");
        if (!isLines(lines[i]->g)) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "split cuts along lines and multilines");
        for (auto& l : linesOf(lines[i]->g)) cuts.push_back(std::move(l));
    }
    return guarded([&] { return give(geometry::splitByLines(areas->g.toMultiPolygon(), cuts), out); });
}

namespace {

wsiannotations_status checkPredicate(wsiannotations_predicate p) {
    if (p < WSIANNOTATIONS_INTERSECTS || p > WSIANNOTATIONS_DWITHIN)
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "unknown predicate");
    return WSIANNOTATIONS_OK;
}

wsiannotations_status selected(const std::vector<size_t>& hits, size_t* indices, size_t* count) {
    std::copy(hits.begin(), hits.end(), indices);
    *count = hits.size();
    return WSIANNOTATIONS_OK;
}

}  // namespace

wsiannotations_status wsiannotations_holds(const wsiannotations_geometry* a, wsiannotations_predicate predicate,
                                           const wsiannotations_geometry* b, double distance,
                                           const wsiannotations_units* units, int* out) {
    if (!a || !b || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    if (auto st = checkPredicate(predicate)) return st;
    return guarded([&] {
        const geometry::Shape sa = a->g.toShape(), sb = b->g.toShape();
        if (predicate == WSIANNOTATIONS_DWITHIN) {
            *out = geometry::dwithin(sa, sb, distance, unitsOf(units)) ? 1 : 0;
        } else {
            *out = geometry::select({sa}, static_cast<geometry::Predicate>(predicate), sb).empty() ? 0 : 1;
        }
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_distance(const wsiannotations_geometry* a, const wsiannotations_geometry* b,
                                              const wsiannotations_units* units, double* out) {
    if (!a || !b || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        *out = geometry::distance(a->g.toShape(), b->g.toShape(), unitsOf(units));
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_nearest_points(const wsiannotations_geometry* a, const wsiannotations_geometry* b,
                                                    const wsiannotations_units* units, double out[4], double* distance) {
    if (!a || !b || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        const geometry::NearestPoints n = geometry::nearestPoints(a->g.toShape(), b->g.toShape(), unitsOf(units));
        out[0] = n.a.x;
        out[1] = n.a.y;
        out[2] = n.b.x;
        out[3] = n.b.y;
        if (distance) *distance = n.distance;
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_select(const wsiannotations_geometry* const* items, size_t count,
                                            wsiannotations_predicate predicate, const wsiannotations_geometry* region,
                                            double distance, const wsiannotations_units* units, size_t* indices,
                                            size_t* selected_count) {
    if (!region || !selected_count || (count && (!items || !indices)))
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    if (auto st = checkPredicate(predicate)) return st;
    std::vector<geometry::Shape> shapes;
    shapes.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        if (!items[i]) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null geometry");
        shapes.push_back(items[i]->g.toShape());
    }
    return guarded([&] {
        return selected(geometry::select(shapes, static_cast<geometry::Predicate>(predicate), region->g.toShape(),
                                         distance, unitsOf(units)),
                        indices, selected_count);
    });
}

wsiannotations_status wsiannotations_select_points(const double* xy, size_t count, wsiannotations_predicate predicate,
                                                   const wsiannotations_geometry* region, double distance,
                                                   const wsiannotations_units* units, size_t* indices,
                                                   size_t* selected_count) {
    if (!region || !selected_count || (count && (!xy || !indices)))
        return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    if (auto st = checkPredicate(predicate)) return st;
    return guarded([&] {
        std::vector<geometry::Shape> shapes(count);
        for (size_t i = 0; i < count; ++i) shapes[i].points = {{xy[2 * i], xy[2 * i + 1]}};
        return selected(geometry::select(shapes, static_cast<geometry::Predicate>(predicate), region->g.toShape(),
                                         distance, unitsOf(units)),
                        indices, selected_count);
    });
}

wsiannotations_status wsiannotations_geometry_bounds(const wsiannotations_geometry* g, double out[4]) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    const geometry::Bounds b = geometry::bounds(g->g.toShape());
    if (b.empty()) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "an empty geometry has no bounds");
    out[0] = b.x0;
    out[1] = b.y0;
    out[2] = b.x1;
    out[3] = b.y1;
    return WSIANNOTATIONS_OK;
}

wsiannotations_status wsiannotations_envelope(const wsiannotations_geometry* g, wsiannotations_geometry** out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    const geometry::Bounds b = geometry::bounds(g->g.toShape());
    if (b.empty()) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "an empty geometry has no envelope");
    return guarded([&] {
        Geometry e;
        if (b.x0 == b.x1 && b.y0 == b.y1) {
            e.type = GeometryType::Point;
            e.parts = {{{{b.x0, b.y0}}}};
        } else if (b.x0 == b.x1 || b.y0 == b.y1) {
            e.type = GeometryType::LineString;
            e.parts = {{{{b.x0, b.y0}, {b.x1, b.y1}}}};
        } else {
            e.type = GeometryType::Polygon;
            e.parts = {{{{b.x0, b.y0}, {b.x1, b.y0}, {b.x1, b.y1}, {b.x0, b.y1}, {b.x0, b.y0}}}};
        }
        *out = new wsiannotations_geometry{std::move(e)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_clip_by_rect(const wsiannotations_geometry* g, double x0, double y0, double x1,
                                                  double y1, wsiannotations_geometry** out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    if (!(x0 <= x1 && y0 <= y1)) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "the rectangle is empty");
    return guarded([&] {
        const geometry::Shape clipped = geometry::clipToRect(g->g.toShape(), geometry::Bounds{x0, y0, x1, y1});
        *out = new wsiannotations_geometry{Geometry::fromShape(clipped, g->g.type)};
        return WSIANNOTATIONS_OK;
    });
}

namespace {

wsiannotations_status givePoint(const geometry::Point& p, wsiannotations_geometry** out) {
    Geometry g;
    g.type = GeometryType::Point;
    g.parts = {{{p}}};
    *out = new wsiannotations_geometry{std::move(g)};
    return WSIANNOTATIONS_OK;
}

}  // namespace

wsiannotations_status wsiannotations_centroid(const wsiannotations_geometry* g, wsiannotations_geometry** out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] { return givePoint(geometry::centroid(g->g.toShape()), out); });
}

wsiannotations_status wsiannotations_point_on_surface(const wsiannotations_geometry* g,
                                                      wsiannotations_geometry** out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] { return givePoint(geometry::pointOnSurface(g->g.toShape()), out); });
}

wsiannotations_status wsiannotations_maximum_inscribed_circle(const wsiannotations_geometry* areas, double precision,
                                                              double out[3]) {
    if (!out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    if (auto st = needAreas({areas})) return st;
    return guarded([&] {
        const geometry::Circle c = geometry::maximumInscribedCircle(areas->g.toMultiPolygon(), precision);
        out[0] = c.center.x;
        out[1] = c.center.y;
        out[2] = c.radius;
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_convex_hull(const wsiannotations_geometry* g, wsiannotations_geometry** out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        const geometry::Ring h = geometry::convexHull(g->g.toShape());
        if (h.empty()) return fail(WSIANNOTATIONS_ERROR_GEOMETRY, "an empty geometry has no hull");
        Geometry r;
        if (h.size() == 1) {
            r.type = GeometryType::Point;
            r.parts = {{{h[0]}}};
        } else if (h.size() == 2) {
            r.type = GeometryType::LineString;
            r.parts = {{h}};
        } else {
            r.type = GeometryType::Polygon;
            r.parts = {{h}};
        }
        *out = new wsiannotations_geometry{std::move(r)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_feret_diameter(const wsiannotations_geometry* g, const wsiannotations_units* units,
                                                    double out[5]) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        const geometry::Segment f = geometry::feretDiameter(g->g.toShape(), unitsOf(units));
        out[0] = f.a.x;
        out[1] = f.a.y;
        out[2] = f.b.x;
        out[3] = f.b.y;
        out[4] = f.length;
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_minimum_rotated_rectangle(const wsiannotations_geometry* g,
                                                               const wsiannotations_units* units,
                                                               wsiannotations_geometry** out, double sides[2]) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        const geometry::RotatedRectangle m = geometry::minimumRotatedRectangle(g->g.toShape(), unitsOf(units));
        Geometry r;
        r.type = GeometryType::Polygon;
        r.parts = {{m.corners}};
        *out = new wsiannotations_geometry{std::move(r)};
        if (sides) {
            sides[0] = m.length;
            sides[1] = m.width;
        }
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_minimum_width(const wsiannotations_geometry* g, const wsiannotations_units* units,
                                                   double* out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        *out = geometry::minimumWidth(g->g.toShape(), unitsOf(units));
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_minimum_bounding_circle(const wsiannotations_geometry* g,
                                                             const wsiannotations_units* units, double out[3]) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        const geometry::Circle c = geometry::minimumBoundingCircle(g->g.toShape(), unitsOf(units));
        out[0] = c.center.x;
        out[1] = c.center.y;
        out[2] = c.radius;
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_overlap(const wsiannotations_geometry* a, const wsiannotations_geometry* b,
                                             const wsiannotations_units* units, double out[6]) {
    if (!out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    if (auto st = needAreas({a, b})) return st;
    return guarded([&] {
        const geometry::Overlap o = geometry::overlap(a->g.toMultiPolygon(), b->g.toMultiPolygon(), unitsOf(units));
        out[0] = o.intersection;
        out[1] = o.unionArea;
        out[2] = o.areaA;
        out[3] = o.areaB;
        out[4] = o.iou;
        out[5] = o.dice;
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_hausdorff_distance(const wsiannotations_geometry* a,
                                                        const wsiannotations_geometry* b, double densify,
                                                        const wsiannotations_units* units, double* out) {
    if (!a || !b || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        *out = geometry::hausdorffDistance(a->g.toShape(), b->g.toShape(), densify, unitsOf(units));
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_concave_hull(const wsiannotations_geometry* g, double ratio,
                                                 wsiannotations_geometry** out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        const geometry::Ring h = geometry::concaveHull(g->g.toShape(), ratio);
        Geometry r;
        if (h.size() == 1) {
            r.type = GeometryType::Point;
            r.parts = {{{h[0]}}};
        } else if (h.size() == 2) {
            r.type = GeometryType::LineString;
            r.parts = {{h}};
        } else {
            r.type = GeometryType::Polygon;
            r.parts = {{h}};
        }
        *out = new wsiannotations_geometry{std::move(r)};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_is_valid(const wsiannotations_geometry* g, int* valid, const char** reason,
                                              double where[2]) {
    if (!g || !valid) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    return guarded([&] {
        thread_local std::string why;
        const geometry::Validity v = g->g.isArea() ? geometry::validity(g->g.toMultiPolygon()) : geometry::Validity{};
        why = v.reason;
        *valid = v.valid ? 1 : 0;
        if (reason) *reason = why.c_str();
        if (where) {
            where[0] = v.where.x;
            where[1] = v.where.y;
        }
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_make_valid(const wsiannotations_geometry* g, wsiannotations_geometry** out) {
    if (!g || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    return guarded([&] {
        *out = new wsiannotations_geometry{g->g.isArea() ? Geometry::fromMultiPolygon(geometry::makeValid(g->g.toMultiPolygon()))
                                                         : g->g};
        return WSIANNOTATIONS_OK;
    });
}

wsiannotations_status wsiannotations_affine_transform(const wsiannotations_geometry* g, const double m[6],
                                                      wsiannotations_geometry** out) {
    if (!g || !m || !out) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "null argument");
    *out = nullptr;
    for (int i = 0; i < 6; ++i)
        if (!std::isfinite(m[i])) return fail(WSIANNOTATIONS_ERROR_INVALID_ARGUMENT, "the matrix isn't finite");
    return guarded([&] {
        const geometry::Shape t = geometry::affineTransform(g->g.toShape(), geometry::Affine{m[0], m[1], m[2], m[3], m[4], m[5]});
        *out = new wsiannotations_geometry{Geometry::fromShape(t, g->g.type)};
        return WSIANNOTATIONS_OK;
    });
}

}  // extern "C"
