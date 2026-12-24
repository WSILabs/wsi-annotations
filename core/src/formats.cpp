// Aperio and NDPA readers: corpus/tools/reference_reader.py's rules (formats.md, "Reading")
// in C++. Format properties are kept as JSON under "aperio" / "ndpa".
#include "wsiannotations/formats.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "dicom.hpp"
#include "internal.hpp"
#include "pugixml.hpp"
#include "yyjson.h"

namespace wsiannotations {

namespace {

// ---- a small JSON builder (format properties are strings, lists and objects) ----------

std::string quote(std::string_view s) {
    std::string out = "\"";
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += ch;
            }
        }
    }
    return out + "\"";
}

std::string number(double v) {
    if (std::floor(v) == v && std::abs(v) < 9007199254740992.0) return std::to_string(static_cast<long long>(v));
    return detail::cFormatG(v, 17);
}

// An object built key by key, in order.
class Obj {
public:
    Obj& add(std::string_view key, const std::string& json) {
        body_ += (body_.empty() ? "" : ",") + quote(key) + ":" + json;
        return *this;
    }
    Obj& str(std::string_view key, std::string_view value) { return add(key, quote(value)); }
    bool empty() const { return body_.empty(); }
    std::string json() const { return "{" + body_ + "}"; }

private:
    std::string body_;
};

std::string attributes(const pugi::xml_node& n) {
    Obj o;
    for (const pugi::xml_attribute& a : n.attributes()) o.str(a.name(), a.value());
    return o.json();
}

// A list of each element child's attributes: <Attributes><Attribute .../></Attributes>.
std::string attributeList(const pugi::xml_node& n) {
    std::string out = "[";
    bool first = true;
    for (const pugi::xml_node& c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        out += (first ? "" : ",") + attributes(c);
        first = false;
    }
    return out + "]";
}

bool hasElementChildren(const pugi::xml_node& n) {
    for (const pugi::xml_node& c : n.children())
        if (c.type() == pugi::node_element) return true;
    return false;
}

// An element's leaf children as tag: text, in order; a repeated tag becomes a list.
void scalarChildren(const pugi::xml_node& n, std::initializer_list<const char*> skip, Obj* out) {
    std::vector<std::pair<std::string, std::vector<std::string>>> seen;
    for (const pugi::xml_node& c : n.children()) {
        if (c.type() != pugi::node_element || hasElementChildren(c)) continue;
        const std::string tag = c.name();
        bool skipped = false;
        for (const char* s : skip) skipped = skipped || tag == s;
        if (skipped) continue;
        auto it = std::find_if(seen.begin(), seen.end(), [&](const auto& e) { return e.first == tag; });
        if (it == seen.end()) seen.push_back({tag, {c.child_value()}});
        else it->second.push_back(c.child_value());
    }
    for (const auto& [tag, values] : seen) {
        if (values.size() == 1) {
            out->str(tag, values[0]);
            continue;
        }
        std::string list = "[";
        for (size_t i = 0; i < values.size(); ++i) list += (i ? "," : "") + quote(values[i]);
        out->add(tag, list + "]");
    }
}

std::string trim(std::string s) {
    const auto notSpace = [](unsigned char c) { return !detail::asciiSpace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

// A number: the whole value but for spaces around it, as the C locale reads it (whatever
// the process's locale), and finite. With decimalComma, a value with one comma and no point
// is read with the comma as its decimal point (1234,5), and *comma says so.
double parseNumber(const char* text, bool* ok, bool decimalComma = false, bool* comma = nullptr) {
    std::string s = trim(text);
    *ok = false;
    if (comma) *comma = false;
    const auto whole = [](const std::string& t, double* v) {
        char* end = nullptr;
        *v = detail::cStrtod(t.c_str(), &end);
        return !t.empty() && end == t.c_str() + t.size() && std::isfinite(*v);
    };
    double v = 0;
    if (whole(s, &v)) {
        *ok = true;
        return v;
    }
    const size_t c = s.find(',');
    if (decimalComma && c != std::string::npos && s.find(',', c + 1) == std::string::npos &&
        s.find('.') == std::string::npos) {
        s[c] = '.';
        if (whole(s, &v)) {
            *ok = true;
            *comma = true;
            return v;
        }
    }
    return 0;
}

// openscope's ring: 128 segments from east, clockwise on screen (y down), scaled so the
// polygon's area equals the true ellipse's, closed.
geometry::Ring ellipseRing(double cx, double cy, double rx, double ry) {
    const double pi = 3.14159265358979323846;
    const int n = 128;
    const double k = std::sqrt(2 * pi / (n * std::sin(2 * pi / n)));
    geometry::Ring r;
    for (int i = 0; i <= n; ++i) {
        const double t = 2 * pi * (i % n) / n;
        r.push_back({cx + std::cos(t) * rx * k, cy + std::sin(t) * ry * k});
    }
    return r;
}

geometry::Ring closedRing(geometry::Ring r) {
    if (!r.empty() && !(r.front() == r.back())) r.push_back(r.front());
    return r;
}

Geometry makeGeometry(GeometryType type, std::vector<std::vector<geometry::Point>> part) {
    Geometry g;
    g.type = type;
    g.parts = {std::move(part)};
    return g;
}

pugi::xml_document parseXml(std::string_view xml) {
    pugi::xml_document doc;
    const pugi::xml_parse_result r = doc.load_buffer(xml.data(), xml.size(), pugi::parse_default, pugi::encoding_auto);
    if (!r) throw ReadError(std::string("not XML: ") + r.description() + " at byte " + std::to_string(r.offset));
    return doc;
}

Layer makeLayer(std::string id, std::string name, Rgb color) {
    Layer l;
    l.id = std::move(id);
    l.name = std::move(name);
    l.color = color;
    l.fillOpacity = 0;  // vendor files draw outlines
    return l;
}

// The slide wins over what a file says (model.md); a difference is reported.
void applySlide(Document* doc, const ReadOptions& o, std::vector<Issue>* issues) {
    if (!o.slide) return;
    Slide merged = doc->slide.value_or(Slide{});
    auto take = [&](std::optional<double> Slide::*field, const char* name) {
        const auto& given = (*o.slide).*field;
        if (!given) return;
        auto& had = merged.*field;
        if (had && std::abs(*had - *given) > 1e-6 * std::max(std::abs(*given), 1.0))
            issues->push_back({Issue::Severity::Warning, "slide-mismatch",
                               std::string(name) + " " + number(*had) + " in the file differs from the slide's " +
                                   number(*given) + "; the slide's is used",
                               std::string("/slide/") + name});
        had = given;
    };
    take(&Slide::width, "width");
    take(&Slide::height, "height");
    take(&Slide::mppX, "mppX");
    take(&Slide::mppY, "mppY");
    take(&Slide::offsetXnm, "offsetXnm");
    take(&Slide::offsetYnm, "offsetYnm");
    doc->slide = merged;
}

void warn(std::vector<Issue>* issues, std::string code, std::string message, std::string path) {
    issues->push_back({Issue::Severity::Warning, std::move(code), std::move(message), std::move(path)});
}

// The numbers of an XML or INI file (formats.md, "Numbers"), each value whole. A decimal
// comma (1234,5), as an app may write numbers in a locale that has one, is read as a point;
// those and the values that aren't numbers at all are reported, once each per document.
class Numbers {
public:
    double operator()(const char* text, bool* ok) {
        bool comma = false;
        const double v = parseNumber(text, ok, true, &comma);
        if (comma && !commas_++) commaExample_ = example(text);
        if (!*ok && !trim(text).empty() && !bad_++) badExample_ = example(text);
        return v;
    }

    void report(std::vector<Issue>* issues) const {
        if (commas_)
            warn(issues, "decimal-comma",
                 count(commas_, "number") + " written with a decimal comma" + commaExample_ + ", read as decimal points", "");
        if (bad_)
            warn(issues, "not-a-number",
                 count(bad_, "value") + " that should be numbers but aren't" + badExample_ + "; what needed them was left out", "");
    }

private:
    // The value quoted, if it's short printable ASCII.
    static std::string example(const char* text) {
        const std::string s = trim(text);
        if (s.size() > 40 || std::any_of(s.begin(), s.end(), [](char c) { return c < 0x20 || c > 0x7E; })) return "";
        return " (\"" + s + "\")";
    }
    static std::string count(size_t n, const char* what) {
        return std::to_string(n) + " " + what + (n == 1 ? "" : "s");
    }
    size_t commas_ = 0, bad_ = 0;
    std::string commaExample_, badExample_;
};

// Properties with a class added, unless they have one: {"classification": {"name": name}}
// after what's there (the text is otherwise unchanged).
std::string withClass(const std::string& props, const std::string& name) {
    yyjson_doc* d = yyjson_read(props.data(), props.size(), 0);
    yyjson_val* root = d ? yyjson_doc_get_root(d) : nullptr;
    const bool usable = yyjson_is_obj(root) && !yyjson_obj_get(root, "classification");
    const size_t keys = usable ? yyjson_obj_size(root) : 0;
    yyjson_doc_free(d);
    const size_t end = props.rfind('}');
    if (!usable || end == std::string::npos) return props;
    return props.substr(0, end) + (keys ? "," : "") + "\"classification\":" + Obj().str("name", name).json() +
           props.substr(end);
}

// ReadOptions::groupsAsClasses (formats.md, "Groups as classes"): each named group's layer
// is also a class of the same name, and the layer's features without a class of their own
// get it. The class has no color, so its features draw their layer's as before, and the
// layers stay as they are.
void groupsAsClasses(Document* doc, const std::vector<std::string>& groups) {
    for (Layer& layer : doc->layers) {
        if (std::find(groups.begin(), groups.end(), layer.id) == groups.end()) continue;
        if (std::none_of(doc->classes.begin(), doc->classes.end(), [&](const Class& k) { return k.name == layer.name; })) {
            Class k;
            k.name = layer.name;
            doc->classes.push_back(std::move(k));
        }
        for (Feature& f : layer.features) f.properties = withClass(f.properties, layer.name);
    }
}

// Feature and layer ids unique within the document (model.md): the first keeps its id, a
// later one gets a suffix, and the change is reported.
void uniqueIds(ReadResult* r) {
    std::map<std::string, int> layers, features;
    auto unique = [&](std::string* id, std::map<std::string, int>* seen, const char* what) {
        if ((*seen)[*id]++ == 0) return;
        std::string fresh;
        for (int n = (*seen)[*id]; seen->count(fresh = *id + "_" + std::to_string(n)); ++n) {}
        (*seen)[fresh] = 1;
        warn(&r->issues, "duplicate-id", std::string(what) + " id " + *id + " is used twice; this one is now " + fresh, "");
        *id = fresh;
    };
    for (Layer& l : r->document.layers) {
        unique(&l.id, &layers, "layer");
        for (Feature& f : l.features) unique(&f.id, &features, "feature");
    }
}

}  // namespace

// ---- detection --------------------------------------------------------------------------

Format detectFormat(std::string_view data) {
    if (dicom::isPart10(data)) return Format::Dicom;
    size_t i = 0;
    if (data.size() >= 3 && static_cast<unsigned char>(data[0]) == 0xEF && static_cast<unsigned char>(data[1]) == 0xBB &&
        static_cast<unsigned char>(data[2]) == 0xBF)
        i = 3;
    while (i < data.size() && detail::asciiSpace(static_cast<unsigned char>(data[i]))) ++i;
    if (i >= data.size()) return Format::Unknown;
    if (data[i] == '{' || data[i] == '[') {
        // HistomicsTK / DSA: an annotation with "elements", bare or as a Girder record's
        // "annotation", alone or the first of a list.
        std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> d(yyjson_read(data.data(), data.size(), 0), yyjson_doc_free);
        yyjson_val* v = d ? yyjson_doc_get_root(d.get()) : nullptr;
        if (yyjson_is_arr(v)) v = yyjson_arr_get_first(v);
        if (yyjson_is_obj(v) && yyjson_is_obj(yyjson_obj_get(v, "annotation"))) v = yyjson_obj_get(v, "annotation");
        if (yyjson_is_obj(v) && yyjson_is_arr(yyjson_obj_get(v, "elements")) && !yyjson_obj_get(v, "layers") &&
            !yyjson_obj_get(v, "type"))
            return Format::Histomicstk;
        // Canonical JSON is a document with layers; anything else is GeoJSON, QuPath's when a
        // feature carries its objectType (or 0.3's object_type), which QuPath always writes.
        yyjson_val* root = d ? yyjson_doc_get_root(d.get()) : nullptr;
        if (!d || (yyjson_is_obj(root) && yyjson_obj_get(root, "layers"))) return Format::Json;
        yyjson_val* features = yyjson_is_arr(root) ? root : yyjson_is_obj(root) ? yyjson_obj_get(root, "features") : nullptr;
        auto qupath = [](yyjson_val* f) {
            yyjson_val* p = yyjson_is_obj(f) ? yyjson_obj_get(f, "properties") : nullptr;
            return yyjson_is_obj(p) && (yyjson_obj_get(p, "objectType") || yyjson_obj_get(p, "object_type"));
        };
        if (yyjson_is_arr(features)) {
            size_t k, n;
            yyjson_val* f;
            yyjson_arr_foreach(features, k, n, f) if (qupath(f)) return Format::Qupath;
        } else if (qupath(root)) {
            return Format::Qupath;
        }
        return Format::Geojson;
    }
    if (data[i] != '<') return Format::Unknown;
    // The root element: skip the declaration, comments and doctype.
    while (i < data.size()) {
        const size_t lt = data.find('<', i);
        if (lt == std::string_view::npos || lt + 1 >= data.size()) return Format::Unknown;
        const char c = data[lt + 1];
        if (c == '?' || c == '!') {
            i = data.find('>', lt);
            if (i == std::string_view::npos) return Format::Unknown;
            ++i;
            continue;
        }
        size_t end = lt + 1;
        while (end < data.size() && (detail::asciiAlnum(static_cast<unsigned char>(data[end])) || data[end] == '_' || data[end] == ':'))
            ++end;
        const std::string_view root = data.substr(lt + 1, end - lt - 1);
        if (root == "Annotations") {
            // BioImagene names its region types (rtPolyline) and has a slide note and grid map.
            if (data.find("Type=\"rt", end) != std::string_view::npos || data.find("<SlideAnnotation", end) != std::string_view::npos ||
                data.find("<GridMap", end) != std::string_view::npos)
                return Format::Bioimagene;
            // Aperio's vertices are <Vertex>, HALO's <V>: whichever comes first.
            for (size_t p = data.find("<V", end); p != std::string_view::npos; p = data.find("<V", p + 2)) {
                const char next = p + 2 < data.size() ? data[p + 2] : '\0';
                if (next == '/' || next == '>' || detail::asciiSpace(static_cast<unsigned char>(next))) return Format::Halo;
                if (data.substr(p, 7) == "<Vertex") return Format::Aperio;
            }
            return Format::Aperio;
        }
        if (root == "annotations") return Format::Ndpa;
        if (root == "ASAP_Annotations") return Format::Asap;
        if (root == "annotation_meta_data") return Format::Slidemaster;
        return Format::Unknown;
    }
    return Format::Unknown;
}

const char* formatName(Format f) {
    switch (f) {
    case Format::Json: return "json";
    case Format::Geojson: return "geojson";
    case Format::Qupath: return "qupath";
    case Format::Aperio: return "aperio";
    case Format::Ndpa: return "ndpa";
    case Format::Halo: return "halo";
    case Format::Asap: return "asap";
    case Format::Histomicstk: return "histomicstk";
    case Format::Bioimagene: return "bioimagene";
    case Format::Dicom: return "dicom";
    case Format::Slidemaster: return "slidemaster";
    case Format::Slideviewer: return "slideviewer";
    default: return "unknown";
    }
}

ReadResult readAnnotations(std::string_view data, const ReadOptions& options) {
    switch (detectFormat(data)) {
    case Format::Json:
    case Format::Geojson:
    case Format::Qupath: {
        ReadResult r = readJson(data, options);
        applySlide(&r.document, options, &r.issues);
        return r;
    }
    case Format::Aperio: return readAperio(data, options);
    case Format::Ndpa: return readNdpa(data, options);
    case Format::Halo: return readHalo(data, options);
    case Format::Asap: return readAsap(data, options);
    case Format::Histomicstk: return readHistomicstk(data, options);
    case Format::Bioimagene: return readBioimagene(data, options);
    case Format::Dicom: return readDicom(data, options);
    case Format::Slidemaster: return readSlidemaster(data, options);
    default:
        throw ReadError("not a format this library reads: canonical JSON, GeoJSON, HistomicsTK JSON, Aperio XML, "
                        "BioImagene XML, HALO XML, ASAP XML, NDPA, DICOM bulk annotations or SlideMaster XML "
                        "(SlideViewer's annotations are read from the slide's folder)",
                        "unknown-format");
    }
}

// ---- shared by the Aperio and HALO readers -------------------------------------------------

namespace {

// A region, before negative regions have found their hosts.
// A feature color as the model writes it: "#rrggbb", as JSON.
std::string rgbJson(Rgb c) {
    char buf[10];
    std::snprintf(buf, sizeof buf, "\"#%02x%02x%02x\"", c.r, c.g, c.b);
    return buf;
}

struct Pending {
    Feature f;
    std::string name, hint;  // its text, and "shape":"ellipse" when it was one
    Obj props;               // type, classification, color, ...
    Obj vendor;              // what the format keeps, under its key
    std::vector<std::string> holes;
    bool negative = false;
    bool unclosed = false;               // an area whose last vertex wasn't its first: drawn open
    std::vector<size_t> unclosedHoles;   // which of its holes were (ring numbers, outer ring 0)
};

// Windows COLORREF, 0x00BBGGRR, as a decimal integer; red when unreadable.
Rgb colorref(const char* text, const std::string& lid, const std::string& lpath, std::vector<Issue>* issues) {
    char* end = nullptr;
    errno = 0;
    long long ref = std::strtoll(text, &end, 10);
    if (end == text || errno == ERANGE) {
        warn(issues, "bad-color", "layer " + lid + " has an unreadable LineColor " + text + "; red used", lpath);
        ref = 255;
    }
    return Rgb{uint8_t(ref & 0xFF), uint8_t((ref >> 8) & 0xFF), uint8_t((ref >> 16) & 0xFF)};
}

// Even-odd point in ring; the ring's own vertices count as inside.
bool insideRing(const geometry::Point& p, const geometry::Ring& ring) {
    bool hit = false;
    for (size_t i = 0, n = ring.size(); i < n; ++i) {
        const geometry::Point& a = ring[i];
        const geometry::Point& b = ring[(i + 1) % n];
        if (a == p) return true;
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) hit = !hit;
    }
    return hit;
}

// A negative region wholly inside a positive polygon of its layer (every vertex, even-odd) is
// a hole of the smallest such polygon; its own details go with it, under "holes". Then the
// features, in order, with their properties: name, shape, negative (a negative region that
// found no host), the rest, and the format's own.
void assemble(std::vector<Pending>& pending, const char* key, Layer* layer) {
    std::vector<bool> absorbed(pending.size(), false);
    for (size_t i = 0; i < pending.size(); ++i) {
        Pending& neg = pending[i];
        if (!neg.negative || neg.f.geometry.type != GeometryType::Polygon) continue;
        const geometry::Ring& ring = neg.f.geometry.parts[0][0];
        size_t host = pending.size();
        double hostArea = 0;
        for (size_t j = 0; j < pending.size(); ++j) {
            const Pending& h = pending[j];
            if (j == i || h.negative || absorbed[j] || h.f.geometry.type != GeometryType::Polygon) continue;
            const geometry::Ring& outer = h.f.geometry.parts[0][0];
            bool all = true;
            for (const geometry::Point& p : ring) all = all && insideRing(p, outer);
            const double outerArea = std::abs(geometry::ringArea(outer));
            if (all && (host == pending.size() || outerArea < hostArea)) {
                host = j;
                hostArea = outerArea;
            }
        }
        if (host == pending.size()) continue;
        pending[host].f.geometry.parts[0].push_back(ring);
        if (neg.unclosed) pending[host].unclosedHoles.push_back(pending[host].f.geometry.parts[0].size() - 1);
        Obj hole = neg.vendor;
        if (!neg.name.empty()) hole.str("name", neg.name);
        if (!neg.hint.empty()) hole.str("shape", neg.hint);
        pending[host].holes.push_back(hole.json());
        absorbed[i] = true;
    }

    for (size_t i = 0; i < pending.size(); ++i) {
        if (absorbed[i]) continue;
        Pending& pf = pending[i];
        Obj props;
        if (!pf.name.empty()) props.str("name", pf.name);
        if (!pf.hint.empty()) props.str("shape", pf.hint);
        if (pf.negative) props.add("negative", "true");
        if (pf.unclosed || !pf.unclosedHoles.empty()) {
            std::string list = pf.unclosed ? "[0" : "[";
            for (size_t k : pf.unclosedHoles) list += (list.size() > 1 ? "," : "") + std::to_string(k);
            props.add("unclosed", list + "]");
        }
        const std::string extra = pf.props.json();
        Obj vendor = pf.vendor;
        if (!pf.holes.empty()) {
            std::string list = "[";
            for (size_t k = 0; k < pf.holes.size(); ++k) list += (k ? "," : "") + pf.holes[k];
            vendor.add("holes", list + "]");
        }
        std::string json = props.json();
        if (extra.size() > 2) json = json.size() > 2 ? json.substr(0, json.size() - 1) + "," + extra.substr(1) : extra;
        const std::string tail = std::string("\"") + key + "\":" + vendor.json() + "}";
        json = json.size() > 2 ? json.substr(0, json.size() - 1) + "," + tail : "{" + tail;
        pf.f.properties = json;
        layer->features.push_back(std::move(pf.f));
    }
}

}  // namespace

// ---- Aperio ImageScope XML ----------------------------------------------------------------

ReadResult readAperio(std::string_view xml, const ReadOptions& options) {
    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("Annotations");
    if (!root) throw ReadError("not Aperio XML: no <Annotations>", "not-a-document");
    ReadResult r;
    Numbers numbers;
    std::vector<std::string> namedGroups;  // their layers, for groupsAsClasses
    Document& doc = r.document;
    doc.extra.push_back({"aperio", Obj().add("attributes", attributes(root)).json()});

    // MicronsPerPixel, unless the slide says.
    if (const pugi::xml_attribute mpp = root.attribute("MicronsPerPixel")) {
        bool ok = false;
        const double v = numbers(mpp.value(), &ok);
        if (ok && v > 0) {
            Slide s;
            s.mppX = v;
            s.mppY = v;
            doc.slide = s;
        }
    }
    applySlide(&doc, options, &r.issues);

    size_t li = 0;
    for (const pugi::xml_node a : root.children("Annotation")) {
        const std::string lid = a.attribute("Id").value();
        const std::string lpath = "/Annotations/Annotation/" + std::to_string(li++);
        const std::string name = a.attribute("Name").value();
        Layer layer = makeLayer("aperio_" + lid, name.empty() ? "Layer " + lid : name,
                                colorref(a.attribute("LineColor").as_string("255"), lid, lpath, &r.issues));
        if (!name.empty()) namedGroups.push_back(layer.id);
        layer.visible = std::string(a.attribute("Visible").as_string("1")) != "0";
        layer.locked = std::string(a.attribute("ReadOnly").value()) == "1";

        const pugi::xml_node regions = a.child("Regions");
        Obj aperio;
        aperio.add("attributes", attributes(a));
        if (const pugi::xml_node at = a.child("Attributes"); at && hasElementChildren(at))
            aperio.add("Attributes", attributeList(at));
        if (const pugi::xml_node h = regions.child("RegionAttributeHeaders"); h && hasElementChildren(h))
            aperio.add("RegionAttributeHeaders", attributeList(h));
        scalarChildren(a, {"Attributes", "Regions", "Plots"}, &aperio);
        layer.extra.push_back({"aperio", aperio.json()});

        // Columns this library writes (formats.md, Aperio "Writing"): a feature's class and color.
        std::map<std::string, std::string> columns;
        for (const pugi::xml_node h : regions.child("RegionAttributeHeaders").children("AttributeHeader"))
            columns[h.attribute("Id").value()] = h.attribute("Name").value();

        // Features are assembled at the end, once negative regions have found their hosts.
        std::vector<Pending> pending;
        for (const pugi::xml_node reg : regions.children("Region")) {
            const std::string fid = "aperio_" + lid + "_" + reg.attribute("Id").value();
            geometry::Ring v;
            for (const pugi::xml_node vx : reg.child("Vertices").children("Vertex")) {
                bool okx = false, oky = false;
                const double px = numbers(vx.attribute("X").value(), &okx), py = numbers(vx.attribute("Y").value(), &oky);
                if (okx && oky) v.push_back({px, py});
            }
            if (v.empty()) {
                warn(&r.issues, "feature-skipped", "region " + fid + " has no vertices; skipped", lpath);
                continue;
            }
            Pending pf;
            pf.name = reg.attribute("Text").value();
            pf.vendor.add("attributes", attributes(reg));
            if (const pugi::xml_node at = reg.child("Attributes"); at && hasElementChildren(at))
                pf.vendor.add("Attributes", attributeList(at));
            pf.negative = std::string(reg.attribute("NegativeROA").value()) == "1";
            const std::string kind = reg.attribute("Type").value();
            Feature& f = pf.f;
            f.id = fid;
            if (kind == "2" && v.size() >= 2) {  // an ellipse: two corners of its box
                pf.hint = "ellipse";
                f.geometry = makeGeometry(GeometryType::Polygon,
                                          {ellipseRing((v[0].x + v[1].x) / 2, (v[0].y + v[1].y) / 2,
                                                       std::abs(v[1].x - v[0].x) / 2, std::abs(v[1].y - v[0].y) / 2)});
            } else if (kind == "3" && v.size() >= 2) {  // an arrow, head at the first vertex
                pf.props.str("type", "arrow");
                f.geometry = makeGeometry(GeometryType::LineString, {geometry::Ring(v.rbegin(), v.rend())});
            } else if (kind == "4" && v.size() >= 2) {  // a ruler
                pf.props.str("type", "measure");
                f.geometry = makeGeometry(GeometryType::LineString, {v});
            } else if (kind == "5" || v.size() == 1) {  // a counter mark
                f.geometry = makeGeometry(GeometryType::Point, {{v[0]}});
            } else if (v.size() == 2) {
                f.geometry = makeGeometry(GeometryType::LineString, {v});
            } else {  // 0 freehand, 1 rectangle
                if (kind != "0" && kind != "1")
                    warn(&r.issues, "unknown-type", "region " + fid + " has unknown Type " + kind + "; read as a polygon", lpath);
                // ImageScope draws a freehand region's vertices as listed: open unless the last is the first.
                pf.unclosed = kind == "0" && !(v.front() == v.back());
                f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(v)});
            }
            for (const pugi::xml_node at : reg.child("Attributes").children("Attribute")) {
                const auto col = columns.find(at.attribute("Name").value());
                const std::string value = at.attribute("Value").value();
                if (col == columns.end()) continue;
                if (col->second == "Description" && !value.empty()) {  // ImageScope's own column
                    pf.props.str("description", value);
                } else if (col->second == "Class" && !value.empty()) {
                    pf.props.add("classification", Obj().str("name", value).json());
                } else if (col->second == "Color" && value.size() == 7 && value[0] == '#') {
                    const unsigned long rgb = std::strtoul(value.c_str() + 1, nullptr, 16);
                    pf.props.add("color", rgbJson({uint8_t((rgb >> 16) & 255), uint8_t((rgb >> 8) & 255), uint8_t(rgb & 255)}));
                }
            }
            pending.push_back(std::move(pf));
        }

        assemble(pending, "aperio", &layer);
        doc.layers.push_back(std::move(layer));
    }
    if (options.groupsAsClasses) groupsAsClasses(&r.document, namedGroups);
    numbers.report(&r.issues);
    uniqueIds(&r);
    return r;
}

// ---- HALO XML --------------------------------------------------------------------------------

ReadResult readHalo(std::string_view xml, const ReadOptions& options) {
    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("Annotations");
    if (!root) throw ReadError("not HALO XML: no <Annotations>", "not-a-document");
    ReadResult r;
    Numbers numbers;
    std::vector<std::string> namedGroups;  // their layers, for groupsAsClasses
    Document& doc = r.document;
    if (root.first_attribute()) doc.extra.push_back({"halo", Obj().add("attributes", attributes(root)).json()});
    applySlide(&doc, options, &r.issues);

    // HALO's layers and regions have no ids: they're numbered from 1, in order.
    size_t li = 0;
    for (const pugi::xml_node a : root.children("Annotation")) {
        const std::string lid = std::to_string(++li);
        const std::string lpath = "/Annotations/Annotation/" + std::to_string(li - 1);
        const std::string name = a.attribute("Name").value();
        Layer layer = makeLayer("halo_" + lid, name.empty() ? "Layer " + lid : name,
                                colorref(a.attribute("LineColor").as_string("255"), lid, lpath, &r.issues));
        if (!name.empty()) namedGroups.push_back(layer.id);
        const std::string visible = a.attribute("Visible").as_string("True");
        layer.visible = visible != "False" && visible != "false" && visible != "0";
        layer.extra.push_back({"halo", Obj().add("attributes", attributes(a)).json()});

        std::vector<Pending> pending;
        size_t ri = 0;
        for (const pugi::xml_node reg : a.child("Regions").children("Region")) {
            const std::string fid = "halo_" + lid + "_" + std::to_string(++ri);
            geometry::Ring v;
            for (const pugi::xml_node vx : reg.child("Vertices").children("V")) {
                bool okx = false, oky = false;
                const double px = numbers(vx.attribute("X").value(), &okx), py = numbers(vx.attribute("Y").value(), &oky);
                if (okx && oky) v.push_back({px, py});
            }
            if (v.empty()) {
                warn(&r.issues, "feature-skipped", "region " + fid + " has no vertices; skipped", lpath);
                continue;
            }
            Pending pf;
            pf.vendor.add("attributes", attributes(reg));
            pf.negative = std::string(reg.attribute("NegativeROA").value()) == "1";
            const std::string kind = reg.attribute("Type").value();
            Feature& f = pf.f;
            f.id = fid;
            const bool closedPath = v.size() >= 4 && v.front() == v.back();
            if (kind == "Ellipse" && v.size() >= 2) {  // two corners of its box
                pf.hint = "ellipse";
                f.geometry = makeGeometry(GeometryType::Polygon,
                                          {ellipseRing((v[0].x + v[1].x) / 2, (v[0].y + v[1].y) / 2,
                                                       std::abs(v[1].x - v[0].x) / 2, std::abs(v[1].y - v[0].y) / 2)});
            } else if (kind == "Ruler" && v.size() >= 2) {
                pf.props.str("type", "measure");
                f.geometry = makeGeometry(GeometryType::LineString, {v});
            } else if (kind == "Pin" || v.size() == 1) {
                f.geometry = makeGeometry(GeometryType::Point, {{v[0]}});
            } else if (kind == "Rectangle" && v.size() >= 3) {
                f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(v)});
            } else if (kind == "Polygon" && closedRing(v).size() >= 4) {
                // An area, closed or not: HALO draws an unclosed one open but measures the
                // closed polygon (its area; its length is the open path).
                pf.unclosed = !(v.front() == v.back());
                f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(v)});
            } else {
                if (kind != "Polygon")
                    warn(&r.issues, "unknown-type", "region " + fid + " has unknown Type " + kind + "; read by its vertices", lpath);
                // Closed (last vertex the first) is an area; else a line (a 2-point Polygon too).
                f.geometry = closedPath ? makeGeometry(GeometryType::Polygon, {v}) : makeGeometry(GeometryType::LineString, {v});
            }
            pending.push_back(std::move(pf));
        }
        assemble(pending, "halo", &layer);
        doc.layers.push_back(std::move(layer));
    }
    if (options.groupsAsClasses) groupsAsClasses(&r.document, namedGroups);
    numbers.report(&r.issues);
    uniqueIds(&r);
    return r;
}

// ---- ASAP XML --------------------------------------------------------------------------------

namespace {

// "#rrggbb", either case.
bool hexColor(const std::string& s, Rgb* out) {
    if (s.size() != 7 || s[0] != '#') return false;
    for (size_t i = 1; i < 7; ++i)
        if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
    const unsigned long v = std::strtoul(s.c_str() + 1, nullptr, 16);
    *out = Rgb{uint8_t((v >> 16) & 255), uint8_t((v >> 8) & 255), uint8_t(v & 255)};
    return true;
}

}  // namespace

ReadResult readAsap(std::string_view xml, const ReadOptions& options) {
    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("ASAP_Annotations");
    if (!root) throw ReadError("not ASAP XML: no <ASAP_Annotations>", "not-a-document");
    ReadResult r;
    Numbers numbers;
    std::vector<std::string> namedGroups;  // their layers, for groupsAsClasses
    Document& doc = r.document;
    applySlide(&doc, options, &r.issues);
    const Rgb asapYellow{0xF4, 0xFA, 0x58};  // ASAP's color for anything without one

    // Groups, in order: each a layer, drawn (as ASAP draws its members) in its root group's color.
    struct GroupInfo {
        std::string parent;
        Rgb color;
        size_t layer;
    };
    std::map<std::string, GroupInfo> groups;
    size_t gi = 0;
    for (const pugi::xml_node g : root.child("AnnotationGroups").children("Group")) {
        const std::string name = g.attribute("Name").value();
        const std::string gpath = "/ASAP_Annotations/AnnotationGroups/Group/" + std::to_string(gi++);
        if (groups.count(name)) {
            warn(&r.issues, "duplicate-group", "group " + name + " is defined twice; the first is used", gpath);
            continue;
        }
        Rgb c = asapYellow;
        if (g.attribute("Color") && !hexColor(g.attribute("Color").value(), &c))
            warn(&r.issues, "bad-color", "group " + name + " has an unreadable Color; ASAP's yellow used", gpath);
        Obj asap;
        asap.add("attributes", attributes(g));
        if (const pugi::xml_node at = g.child("Attributes"); at && hasElementChildren(at))
            asap.add("Attributes", attributeList(at));
        Layer layer = makeLayer("asap_group_" + std::to_string(gi), name, c);
        if (!name.empty()) namedGroups.push_back(layer.id);
        layer.extra.push_back({"asap", asap.json()});
        groups[name] = {g.attribute("PartOfGroup").as_string("None"), c, doc.layers.size()};
        doc.layers.push_back(std::move(layer));
    }
    // The root group's color, following parents (a cycle stops where it repeats).
    for (auto& [name, info] : groups) {
        std::set<std::string> seen{name};
        std::string up = info.parent;
        Rgb c = info.color;
        while (up != "None" && groups.count(up) && seen.insert(up).second) {
            c = groups[up].color;
            up = groups[up].parent;
        }
        doc.layers[info.layer].color = c;
    }

    // Annotations: into their group's layer, or the ungrouped layer.
    std::vector<std::vector<Pending>> pending(doc.layers.size());
    std::vector<Pending> ungrouped;
    size_t ai = 0;
    for (const pugi::xml_node a : root.child("Annotations").children("Annotation")) {
        const std::string fid = "asap_" + std::to_string(++ai);
        const std::string apath = "/ASAP_Annotations/Annotations/Annotation/" + std::to_string(ai - 1);
        // Coordinates by Order, as ASAP places them; document order if the Orders aren't 0..n-1.
        std::vector<std::pair<long, geometry::Point>> cs;
        for (const pugi::xml_node c : a.child("Coordinates").children("Coordinate")) {
            bool okx = false, oky = false;
            const double px = numbers(c.attribute("X").value(), &okx), py = numbers(c.attribute("Y").value(), &oky);
            if (okx && oky) cs.push_back({c.attribute("Order").as_int(-1), {px, py}});
        }
        geometry::Ring v;
        {
            std::vector<bool> used(cs.size(), false);
            bool ordered = true;
            for (const auto& [o, p] : cs) {
                if (o < 0 || size_t(o) >= cs.size() || used[o]) ordered = false;
                else used[o] = true;
            }
            if (ordered) {
                v.resize(cs.size());
                for (const auto& [o, p] : cs) v[o] = p;
            } else {
                warn(&r.issues, "coordinate-order", "annotation " + fid + "'s Order values aren't 0 to n-1; read in document order", apath);
                for (const auto& [o, p] : cs) v.push_back(p);
            }
        }
        if (v.empty()) {
            warn(&r.issues, "feature-skipped", "annotation " + fid + " has no coordinates; skipped", apath);
            continue;
        }
        Pending pf;
        pf.f.id = fid;
        pf.name = a.attribute("Name").value();
        pf.vendor.add("attributes", attributes(a));
        const std::string kind = a.attribute("Type").value();
        Feature& f = pf.f;
        if (kind == "Dot") {
            f.geometry = makeGeometry(GeometryType::Point, {{v[0]}});
        } else if (kind == "PointSet") {
            f.geometry.type = GeometryType::MultiPoint;
            for (const geometry::Point& p : v) f.geometry.parts.push_back({{p}});
        } else if (kind == "Measurement" && v.size() >= 2) {  // ASAP measures first to last
            pf.props.str("type", "measure");
            f.geometry = makeGeometry(GeometryType::LineString, {{v.front(), v.back()}});
        } else if ((kind == "Polygon" || kind == "Rectangle" || kind == "Spline") && v.size() >= 3) {
            if (kind == "Spline") pf.hint = "spline";
            f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(v)});
        } else {
            warn(&r.issues, "unknown-type",
                 "annotation " + fid + " (Type " + kind + ", " + std::to_string(v.size()) + " coordinates) read by its coordinates",
                 apath);
            f.geometry = v.size() == 1   ? makeGeometry(GeometryType::Point, {{v[0]}})
                         : v.size() == 2 ? makeGeometry(GeometryType::LineString, {v})
                                         : makeGeometry(GeometryType::Polygon, {closedRing(v)});
        }
        const std::string group = a.attribute("PartOfGroup").as_string("None");
        auto g = groups.find(group);
        if (group != "None" && g == groups.end())
            warn(&r.issues, "unknown-group", "annotation " + fid + " is in group " + group + ", which isn't defined; read as ungrouped", apath);
        if (group == "None" || g == groups.end()) {
            // Drawn in its own color.
            Rgb c = asapYellow;
            if (a.attribute("Color") && !hexColor(a.attribute("Color").value(), &c))
                warn(&r.issues, "bad-color", "annotation " + fid + " has an unreadable Color; ASAP's yellow used", apath);
            pf.props.add("color", rgbJson(c));
            ungrouped.push_back(std::move(pf));
        } else {
            pending[g->second.layer].push_back(std::move(pf));
        }
    }
    for (size_t i = 0; i < doc.layers.size(); ++i) assemble(pending[i], "asap", &doc.layers[i]);
    if (!ungrouped.empty()) {
        Layer layer = makeLayer("asap_ungrouped", "Ungrouped", asapYellow);
        assemble(ungrouped, "asap", &layer);
        doc.layers.push_back(std::move(layer));
    }
    if (options.groupsAsClasses) groupsAsClasses(&r.document, namedGroups);
    numbers.report(&r.issues);
    uniqueIds(&r);
    return r;
}

// ---- HistomicsTK / Digital Slide Archive JSON ---------------------------------------------------

namespace {

std::string str(yyjson_val* v) { return yyjson_is_str(v) ? std::string(yyjson_get_str(v), yyjson_get_len(v)) : ""; }

std::string rawJson(yyjson_val* v) {
    size_t len = 0;
    char* s = yyjson_val_write(v, 0, &len);
    std::string out = s ? std::string(s, len) : "null";
    std::free(s);
    return out;
}

// large_image's color strings: #rgb, #rgba, #rrggbb, #rrggbbaa, rgb(r, g, b), rgba(r, g, b, a).
bool dsaColor(const std::string& s, Rgb* rgb, double* alpha) {
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    *alpha = 1;
    if (!s.empty() && s[0] == '#') {
        const size_t n = s.size() - 1;
        if (n != 3 && n != 4 && n != 6 && n != 8) return false;
        std::vector<int> d;
        for (size_t i = 1; i < s.size(); ++i) {
            if (hex(s[i]) < 0) return false;
            d.push_back(hex(s[i]));
        }
        auto channel = [&](size_t k) { return n <= 4 ? d[k] * 17 : d[2 * k] * 16 + d[2 * k + 1]; };
        *rgb = Rgb{uint8_t(channel(0)), uint8_t(channel(1)), uint8_t(channel(2))};
        if (n == 4 || n == 8) *alpha = channel(3) / 255.0;
        return true;
    }
    const bool hasAlpha = s.rfind("rgba(", 0) == 0;
    if (!hasAlpha && s.rfind("rgb(", 0) != 0) return false;
    if (s.back() != ')') return false;
    std::vector<double> v;
    std::string body = s.substr(hasAlpha ? 5 : 4, s.size() - (hasAlpha ? 6 : 5));
    size_t start = 0;
    while (start <= body.size()) {
        const size_t comma = body.find(',', start);
        std::string part = body.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        bool ok = false;
        const double x = parseNumber(part.c_str(), &ok);
        if (!ok) return false;
        v.push_back(x);
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    if (v.size() != (hasAlpha ? 4u : 3u)) return false;
    auto clamp = [](double x) { return uint8_t(std::lround(std::min(255.0, std::max(0.0, x)))); };
    *rgb = Rgb{clamp(v[0]), clamp(v[1]), clamp(v[2])};
    if (hasAlpha) *alpha = std::min(1.0, std::max(0.0, v[3]));
    return true;
}

bool dsaPoint(yyjson_val* v, geometry::Point* p, bool* nonzeroZ) {
    if (!yyjson_is_arr(v) || yyjson_arr_size(v) < 2) return false;
    yyjson_val* x = yyjson_arr_get(v, 0);
    yyjson_val* y = yyjson_arr_get(v, 1);
    if (!yyjson_is_num(x) || !yyjson_is_num(y)) return false;
    *p = {yyjson_get_num(x), yyjson_get_num(y)};
    if (yyjson_val* z = yyjson_arr_get(v, 2); yyjson_is_num(z) && yyjson_get_num(z) != 0) *nonzeroZ = true;
    return std::isfinite(p->x) && std::isfinite(p->y);
}

bool dsaPoints(yyjson_val* v, geometry::Ring* out, bool* nonzeroZ) {
    if (!yyjson_is_arr(v)) return false;
    size_t i, max;
    yyjson_val* e;
    yyjson_arr_foreach(v, i, max, e) {
        geometry::Point p;
        if (!dsaPoint(e, &p, nonzeroZ)) return false;
        out->push_back(p);
    }
    return true;
}

double dsaNumber(yyjson_val* o, const char* key, double fallback) {
    yyjson_val* v = yyjson_obj_get(o, key);
    return yyjson_is_num(v) ? yyjson_get_num(v) : fallback;
}

// A ring turned by `rotation` radians about (cx, cy), as large_image turns them (in pixel
// coordinates, y down: positive turns +x toward +y).
geometry::Ring rotated(geometry::Ring r, double cx, double cy, double rotation) {
    if (rotation == 0) return r;
    const double c = std::cos(rotation), s = std::sin(rotation);
    for (geometry::Point& p : r) {
        const double dx = p.x - cx, dy = p.y - cy;
        p = {dx * c - dy * s + cx, dx * s + dy * c + cy};
    }
    return r;
}

}  // namespace

ReadResult readHistomicstk(std::string_view json, const ReadOptions& options) {
    std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> d(yyjson_read(json.data(), json.size(), 0), yyjson_doc_free);
    if (!d) throw ReadError("not JSON", "not-json");
    ReadResult r;
    Document& doc = r.document;
    applySlide(&doc, options, &r.issues);

    // One annotation, a Girder record of one, or a list of either.
    std::vector<std::pair<yyjson_val*, yyjson_val*>> annotations;  // (annotation, its record or null)
    yyjson_val* root = yyjson_doc_get_root(d.get());
    auto take = [&](yyjson_val* v) {
        if (yyjson_is_obj(v) && yyjson_is_obj(yyjson_obj_get(v, "annotation")))
            annotations.push_back({yyjson_obj_get(v, "annotation"), v});
        else if (yyjson_is_obj(v))
            annotations.push_back({v, nullptr});
    };
    if (yyjson_is_arr(root)) {
        size_t i, max;
        yyjson_val* v;
        yyjson_arr_foreach(root, i, max, v) take(v);
    } else {
        take(root);
    }
    if (annotations.empty()) throw ReadError("not HistomicsTK JSON: no annotation", "not-a-document");

    size_t li = 0;
    for (const auto& [ann, record] : annotations) {
        const std::string lid = std::to_string(++li);
        const std::string lpath = "/" + std::to_string(li - 1);
        const std::string name = str(yyjson_obj_get(ann, "name"));
        Layer layer = makeLayer("histomicstk_" + lid, name.empty() ? "Annotation " + lid : name, Rgb{0, 0, 0});
        // Kept: the annotation but its name and elements, the record but its annotation, and
        // the elements this reader doesn't draw (raster ones).
        Obj keptAnnotation, keptRecord;
        size_t i, max;
        yyjson_val *k, *v;
        yyjson_obj_foreach(ann, i, max, k, v) {
            const std::string key = yyjson_get_str(k);
            if (key != "name" && key != "elements") keptAnnotation.add(key, rawJson(v));
        }
        if (record) {
            yyjson_obj_foreach(record, i, max, k, v) {
                const std::string key = yyjson_get_str(k);
                if (key != "annotation") keptRecord.add(key, rawJson(v));
            }
        }
        std::vector<std::string> notDrawn;
        bool nonzeroZ = false;

        size_t ei = 0;
        yyjson_val* elements = yyjson_obj_get(ann, "elements");
        yyjson_val* e;
        size_t ej, emax;
        yyjson_arr_foreach(elements, ej, emax, e) {
            ++ei;
            const std::string epath = lpath + "/elements/" + std::to_string(ei - 1);
            if (!yyjson_is_obj(e)) {
                warn(&r.issues, "feature-skipped", "element " + std::to_string(ei) + " isn't an object; skipped", epath);
                continue;
            }
            const std::string type = str(yyjson_obj_get(e, "type"));
            const std::string eid = str(yyjson_obj_get(e, "id"));
            const std::string fid = "histomicstk_" + (eid.empty() ? lid + "_" + std::to_string(ei) : eid);
            Feature f;
            f.id = fid;
            Obj props;
            std::string label = str(yyjson_obj_get(yyjson_obj_get(e, "label"), "value"));
            if (label.empty() && type == "text") label = str(yyjson_obj_get(e, "text"));
            if (!label.empty()) props.str("name", label);
            if (const std::string group = str(yyjson_obj_get(e, "group")); !group.empty()) {
                props.add("classification", Obj().str("name", group).json());
                // Groups are the file's classes: each is listed, in the order elements name
                // them (model.md, "Classes"). HistomicsTK gives a group no color.
                if (std::none_of(doc.classes.begin(), doc.classes.end(), [&](const Class& c) { return c.name == group; })) {
                    Class cls;
                    cls.name = group;
                    doc.classes.push_back(std::move(cls));
                }
            }

            geometry::Point center{0, 0};
            const bool hasCenter = dsaPoint(yyjson_obj_get(e, "center"), &center, &nonzeroZ);
            const double rotation = dsaNumber(e, "rotation", 0);
            std::string hint;
            double radius = -1;
            bool ok = true;
            if ((type == "point" || type == "text") && hasCenter) {
                f.geometry = makeGeometry(GeometryType::Point, {{center}});
            } else if (type == "arrow") {
                geometry::Ring pts;
                ok = dsaPoints(yyjson_obj_get(e, "points"), &pts, &nonzeroZ) && pts.size() >= 2;
                if (ok) {  // the first point is the head; the model's arrow ends at its head
                    props.str("type", "arrow");
                    f.geometry = makeGeometry(GeometryType::LineString, {geometry::Ring(pts.rbegin(), pts.rend())});
                }
            } else if (type == "circle" && hasCenter) {
                radius = dsaNumber(e, "radius", -1);
                ok = radius > 0;
                if (ok) f.geometry = makeGeometry(GeometryType::Polygon, {ellipseRing(center.x, center.y, radius, radius)});
            } else if ((type == "rectangle" || type == "rectanglegrid") && hasCenter) {
                const double w = dsaNumber(e, "width", -1), h = dsaNumber(e, "height", -1);
                ok = w > 0 && h > 0;
                if (ok) {
                    const double x0 = center.x - w / 2, x1 = center.x + w / 2, y0 = center.y - h / 2, y1 = center.y + h / 2;
                    f.geometry = makeGeometry(
                        GeometryType::Polygon,
                        {rotated({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}}, center.x, center.y, rotation)});
                    if (rotation == 0 && w == h && type == "rectangle") hint = "square";
                }
            } else if (type == "ellipse" && hasCenter) {
                const double w = dsaNumber(e, "width", -1), h = dsaNumber(e, "height", -1);
                ok = w > 0 && h > 0;
                if (ok) {
                    f.geometry = makeGeometry(GeometryType::Polygon,
                                              {rotated(ellipseRing(center.x, center.y, w / 2, h / 2), center.x, center.y, rotation)});
                    if (rotation == 0) hint = "ellipse";
                }
            } else if (type == "polyline") {
                geometry::Ring pts;
                ok = dsaPoints(yyjson_obj_get(e, "points"), &pts, &nonzeroZ) && !pts.empty();
                const bool closed = yyjson_is_true(yyjson_obj_get(e, "closed"));
                if (ok) {
                    geometry::Ring ring = closedRing(pts);
                    if (closed && ring.size() >= 4) {
                        std::vector<geometry::Ring> rings{ring};
                        size_t hi, hmax;
                        yyjson_val* hole;
                        yyjson_arr_foreach(yyjson_obj_get(e, "holes"), hi, hmax, hole) {
                            geometry::Ring hp;
                            if (dsaPoints(hole, &hp, &nonzeroZ) && closedRing(hp).size() >= 4) rings.push_back(closedRing(hp));
                            else warn(&r.issues, "hole-skipped", "a hole of " + fid + " has fewer than 3 points; skipped", epath);
                        }
                        f.geometry = makeGeometry(GeometryType::Polygon, rings);
                    } else {
                        if (closed) warn(&r.issues, "unknown-type", "closed polyline " + fid + " has fewer than 3 points; read as a line", epath);
                        f.geometry = pts.size() == 1 ? makeGeometry(GeometryType::Point, {pts})
                                                     : makeGeometry(GeometryType::LineString, {pts});
                    }
                }
            } else if (type == "heatmap" || type == "griddata" || type == "image" || type == "pixelmap") {
                notDrawn.push_back(rawJson(e));
                warn(&r.issues, "element-kept", "element " + std::to_string(ei) + " is a " + type +
                                                    ", not a shape: kept on the layer, not read", epath);
                continue;
            } else {
                ok = false;
            }
            if (!ok) {
                notDrawn.push_back(rawJson(e));
                warn(&r.issues, "element-kept", "element " + std::to_string(ei) + " (type " + type +
                                                    ") can't be read as a shape: kept on the layer", epath);
                continue;
            }

            // Colors: lineColor as the feature's, fillColor's alpha as its fill opacity.
            Rgb c;
            double alpha = 1;
            if (yyjson_val* lc = yyjson_obj_get(e, "lineColor"); yyjson_is_str(lc)) {
                if (dsaColor(str(lc), &c, &alpha))
                    props.add("color", rgbJson(c));
                else
                    warn(&r.issues, "bad-color", fid + " has an unreadable lineColor " + str(lc), epath);
            }
            if (yyjson_val* fc = yyjson_obj_get(e, "fillColor"); yyjson_is_str(fc)) {
                if (dsaColor(str(fc), &c, &alpha)) props.add("fillOpacity", number(alpha));
                else warn(&r.issues, "bad-color", fid + " has an unreadable fillColor " + str(fc), epath);
            }
            if (yyjson_val* lw = yyjson_obj_get(e, "lineWidth"); yyjson_is_num(lw) && yyjson_get_num(lw) >= 0)
                props.add("strokeWidth", number(yyjson_get_num(lw)));
            if (radius > 0) props.add("radius", number(radius));
            if (!hint.empty()) props.str("shape", hint);
            // The element as it was, but its coordinates.
            Obj kept;
            yyjson_obj_foreach(e, i, max, k, v) {
                const std::string key = yyjson_get_str(k);
                if (key != "points" && key != "holes") kept.add(key, rawJson(v));
            }
            props.add("histomicstk", kept.json());
            f.properties = props.json();
            layer.features.push_back(std::move(f));
        }
        if (nonzeroZ) warn(&r.issues, "z-ignored", "annotation " + lid + " has nonzero z coordinates; read in 2D", lpath);

        Obj extra;
        if (keptAnnotation.json().size() > 2) extra.add("annotation", keptAnnotation.json());
        if (record && keptRecord.json().size() > 2) extra.add("record", keptRecord.json());
        if (!notDrawn.empty()) {
            std::string list = "[";
            for (size_t n = 0; n < notDrawn.size(); ++n) list += (n ? "," : "") + notDrawn[n];
            extra.add("elements", list + "]");
        }
        if (extra.json().size() > 2) layer.extra.push_back({"histomicstk", extra.json()});
        doc.layers.push_back(std::move(layer));
    }
    uniqueIds(&r);
    return r;
}

// ---- BioImagene / VENTANA Image Viewer 3.x XML ------------------------------------------------

namespace {

// An element's children but `skip`, as {tag: {attribute: value}}, same-tag children's
// attributes merged (BioImagene's two <Area>s: Value and Microns).
std::string childAttributes(const pugi::xml_node& n, std::initializer_list<const char*> skip) {
    std::vector<std::pair<std::string, Obj>> tags;
    for (const pugi::xml_node c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        bool skipped = false;
        for (const char* s : skip) skipped = skipped || std::strcmp(c.name(), s) == 0;
        if (skipped) continue;
        auto it = std::find_if(tags.begin(), tags.end(), [&](const auto& t) { return t.first == c.name(); });
        if (it == tags.end()) {
            tags.push_back({c.name(), Obj()});
            it = tags.end() - 1;
        }
        for (const pugi::xml_attribute& a : c.attributes()) it->second.str(a.name(), a.value());
    }
    Obj out;
    for (auto& [tag, o] : tags) out.add(tag, o.json());
    return out.json();
}

}  // namespace

ReadResult readBioimagene(std::string_view xml, const ReadOptions& options) {
    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("Annotations");
    if (!root) throw ReadError("not BioImagene XML: no <Annotations>", "not-a-document");
    ReadResult r;
    Numbers numbers;
    Document& doc = r.document;
    {
        Obj kept;
        kept.add("attributes", attributes(root));
        const std::string children = childAttributes(root, {"Annotation", "GridMap"});
        if (children.size() > 2) kept.add("children", children);
        std::string mags = "[";
        for (const pugi::xml_node m : root.child("GridMap").children("Mag"))
            mags += std::string(mags.size() > 1 ? "," : "") + quote(m.attribute("Factor").value());
        if (root.child("GridMap")) kept.add("GridMap", mags + "]");
        doc.extra.push_back({"bioimagene", kept.json()});
    }
    applySlide(&doc, options, &r.issues);

    size_t li = 0;
    for (const pugi::xml_node a : root.children("Annotation")) {
        const std::string lid = std::to_string(++li);
        const std::string lpath = "/Annotations/Annotation/" + std::to_string(li - 1);
        Layer layer = makeLayer("bioimagene_" + lid, "Layer " + lid,
                                colorref(a.attribute("LineColor").as_string("255"), lid, lpath, &r.issues));
        layer.extra.push_back({"bioimagene", Obj().add("attributes", attributes(a)).json()});

        std::vector<Pending> pending;
        size_t ri = 0;
        for (const pugi::xml_node reg : a.child("Regions").children("Region")) {
            const std::string fid = "bioimagene_" + lid + "_" + std::to_string(++ri);
            geometry::Ring v;
            for (const pugi::xml_node vx : reg.child("Vertices").children("Vertex")) {
                bool okx = false, oky = false;
                const double px = numbers(vx.attribute("X").value(), &okx), py = numbers(vx.attribute("Y").value(), &oky);
                if (okx && oky) v.push_back({px, py});
            }
            if (v.empty()) {
                warn(&r.issues, "feature-skipped", "region " + fid + " has no vertices; skipped", lpath);
                continue;
            }
            Pending pf;
            pf.f.id = fid;
            pf.name = reg.child("Text").attribute("Value").value();
            pf.vendor.add("attributes", attributes(reg));
            pf.vendor.add("children", childAttributes(reg, {"Vertices"}));
            const std::string kind = reg.attribute("Type").value();
            pf.negative = kind == "rtNegativePen";
            Feature& f = pf.f;
            if (kind == "rtRuler" && v.size() >= 2) {
                pf.props.str("type", "measure");
                f.geometry = makeGeometry(GeometryType::LineString, {{v.front(), v.back()}});
            } else if ((kind == "rtPolyline" || kind == "rtNegativePen") && v.size() >= 3) {
                f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(v)});
            } else {
                warn(&r.issues, "unknown-type",
                     "region " + fid + " (Type " + kind + ", " + std::to_string(v.size()) + " vertices) read by its vertices", lpath);
                f.geometry = v.size() == 1   ? makeGeometry(GeometryType::Point, {{v[0]}})
                             : v.size() == 2 ? makeGeometry(GeometryType::LineString, {v})
                                             : makeGeometry(GeometryType::Polygon, {closedRing(v)});
            }
            pending.push_back(std::move(pf));
        }
        assemble(pending, "bioimagene", &layer);
        doc.layers.push_back(std::move(layer));
    }
    numbers.report(&r.issues);
    uniqueIds(&r);
    return r;
}

// ---- DICOM Microscopy Bulk Simple Annotations ---------------------------------------------

namespace {

const char* const kBulkSimpleAnnotations = "1.2.840.10008.5.1.4.1.1.91.1";

std::string base64(std::string_view b) {
    static const char* const abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < b.size(); i += 3) {
        const uint32_t n = uint32_t(uint8_t(b[i])) << 16 | (i + 1 < b.size() ? uint32_t(uint8_t(b[i + 1])) << 8 : 0) |
                           (i + 2 < b.size() ? uint32_t(uint8_t(b[i + 2])) : 0);
        out += abc[n >> 18 & 63];
        out += abc[n >> 12 & 63];
        out += i + 1 < b.size() ? abc[n >> 6 & 63] : '=';
        out += i + 2 < b.size() ? abc[n & 63] : '=';
    }
    return out;
}

// An element's value as JSON: a sequence as a list of objects, a string VR as its text, a
// number VR as a number (a list when there are several), anything else as base64.
std::string dicomJson(const dicom::Dataset& d, bool utf8, std::initializer_list<uint32_t> skip = {});

std::string dicomValue(const dicom::Element& e, bool utf8) {
    if (e.sequence) {
        std::string out = "[";
        for (size_t i = 0; i < e.items.size(); ++i) out += (i ? "," : "") + dicomJson(e.items[i], utf8);
        return out + "]";
    }
    if (dicom::isStringVr(e.vr)) return quote(dicom::text(&e, utf8));
    if (dicom::isNumberVr(e.vr)) {
        // NaN and infinities, which JSON can't hold, as null.
        const auto num = [](double x) { return std::isfinite(x) ? number(x) : std::string("null"); };
        const std::vector<double> v = dicom::numbers(&e);
        if (v.size() == 1) return num(v[0]);
        std::string out = "[";
        for (size_t i = 0; i < v.size(); ++i) out += (i ? "," : "") + num(v[i]);
        return out + "]";
    }
    return quote(base64(e.value));
}

std::string dicomJson(const dicom::Dataset& d, bool utf8, std::initializer_list<uint32_t> skip) {
    Obj o;
    for (const dicom::Element& e : d) {
        if (std::find(skip.begin(), skip.end(), e.tag) != skip.end()) continue;
        const char* k = dicom::keyword(e.tag);
        o.add(k ? std::string(k) : dicom::tagText(e.tag), dicomValue(e, utf8));
    }
    return o.json();
}

// An element in DICOM's JSON model (PS3.18 F.2), for what's kept whole whatever it holds:
// {"vr": ..., "Value": [...]}, person names as {"Alphabetic": ...}, IS and DS as numbers,
// OB/OD/OF/OL/OV/OW/UN (and any other VR that's neither text nor numbers) as "InlineBinary"
// (base64). A dataset is an object keyed by tag
// ("GGGGEEEE").
std::string modelDataset(const dicom::Dataset& d, bool utf8);

std::string modelElement(const dicom::Element& e, bool utf8) {
    const std::string vr = e.sequence ? "SQ" : e.vr;
    Obj o;
    o.str("vr", vr);
    if (e.sequence) {
        std::string items = "[";
        for (size_t i = 0; i < e.items.size(); ++i) items += (i ? "," : "") + modelDataset(e.items[i], utf8);
        if (!e.items.empty()) o.add("Value", items + "]");
        return o.json();
    }
    bool binary = !dicom::isStringVr(e.vr) && !dicom::isNumberVr(e.vr);  // UN, OB, AT, ...
    for (const char* b : {"OD", "OF", "OL", "OV", "OW"}) binary = binary || vr == b;
    if (binary) {
        if (!e.value.empty()) o.str("InlineBinary", base64(e.value));
        return o.json();
    }
    if (dicom::isNumberVr(e.vr)) {
        const std::vector<double> v = dicom::numbers(&e);
        std::string out = "[";
        for (size_t i = 0; i < v.size(); ++i) out += (i ? "," : "") + (std::isfinite(v[i]) ? number(v[i]) : std::string("null"));
        if (!v.empty()) o.add("Value", out + "]");
        return o.json();
    }
    const std::string text = dicom::text(&e, utf8);
    if (text.empty()) return o.json();
    std::string out = "[";
    size_t at = 0;
    for (bool first = true;; first = false) {
        const size_t end = text.find('\\', at);
        std::string part = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        while (!part.empty() && part.front() == ' ' && vr != "LT" && vr != "ST" && vr != "UT") part.erase(0, 1);
        if (!first) out += ",";
        // An IS or DS value as a number when it's one in JSON's grammar too (whatever the
        // locale), else as its text.
        bool numeric = false;
        if ((vr == "IS" || vr == "DS") && !part.empty() && part.find_first_not_of("+-.0123456789eE") == std::string::npos) {
            yyjson_doc* j = yyjson_read(part.data(), part.size(), 0);
            numeric = j && yyjson_is_num(yyjson_doc_get_root(j));
            yyjson_doc_free(j);
        }
        if (vr == "PN") out += Obj().str("Alphabetic", part).json();
        else if (numeric) out += part;
        else out += quote(part);
        if (end == std::string::npos) break;
        at = end + 1;
    }
    o.add("Value", out + "]");
    return o.json();
}

std::string modelDataset(const dicom::Dataset& d, bool utf8) {
    Obj o;
    for (const dicom::Element& e : d) {
        std::string t = dicom::tagText(e.tag);  // "GGGG,EEEE"
        t.erase(4, 1);
        o.add(t, modelElement(e, utf8));
    }
    return o.json();
}

// The first item of a code sequence's Code Meaning.
std::string codeMeaning(const dicom::Dataset& d, uint32_t sequence, bool utf8) {
    const dicom::Element* s = dicom::find(d, sequence);
    if (!s || s->items.empty()) return "";
    return dicom::text(dicom::find(s->items[0], dicom::tag(0x0008, 0x0104)), utf8);
}

// A code item as a model code (model.md, "Codes"); its Equivalent Code Sequence as the
// equivalents. None when it lacks a value, scheme or meaning.
std::optional<Code> codeOf(const dicom::Dataset& item, bool utf8, bool top = true) {
    auto t = [&](uint16_t g, uint16_t e) { return dicom::text(dicom::find(item, dicom::tag(g, e)), utf8); };
    Code c;
    c.value = t(0x0008, 0x0100);
    if (c.value.empty()) c.value = t(0x0008, 0x0119);
    if (c.value.empty()) c.value = t(0x0008, 0x0120);
    c.scheme = t(0x0008, 0x0102);
    c.schemeVersion = t(0x0008, 0x0103);
    c.meaning = t(0x0008, 0x0104);
    if (c.value.empty() || c.scheme.empty() || c.meaning.empty()) return std::nullopt;
    if (const dicom::Element* eq = top ? dicom::find(item, dicom::tag(0x0008, 0x0121)) : nullptr)
        for (const dicom::Dataset& e : eq->items)
            if (auto q = codeOf(e, utf8, false)) c.equivalents.push_back(*q);
    return c;
}

// The first item of a code sequence as a model code.
std::optional<Code> firstCode(const dicom::Dataset& d, uint32_t sequence, bool utf8) {
    const dicom::Element* s = dicom::find(d, sequence);
    if (!s || s->items.empty()) return std::nullopt;
    return codeOf(s->items[0], utf8);
}

// DICOM's CIELab (PS3.3 C.10.7.1.1: L*a*b* scaled to 0..65535, D50) to sRGB, as DCMTK and
// highdicom convert it, rounded and clipped.
Rgb labToRgb(const std::vector<double>& v) {
    const double l = v[0] * 100.0 / 65535.0, a = v[1] * 255.0 / 65535.0 - 128.0, bb = v[2] * 255.0 / 65535.0 - 128.0;
    const double wx = 0.3457 / 0.3585, wy = 1.0, wz = (1.0 - 0.3457 - 0.3585) / 0.3585;
    const auto f = [](double c) { return c > 6.0 / 29.0 ? c * c * c : (116.0 * c - 16.0) / (24389.0 / 27.0); };
    const double fy = (l + 16) / 116, fx = a / 500 + fy, fz = fy - bb / 200;
    const double x = wx * f(fx), y = wy * f(fy), z = wz * f(fz);
    const double x65 = 0.955473421488075 * x - 0.02309845494876471 * y + 0.06325924320057072 * z;
    const double y65 = -0.0283697093338637 * x + 1.0099953980813041 * y + 0.021041441191917323 * z;
    const double z65 = 0.012314014864481998 * x - 0.020507649298898964 * y + 1.330365926242124 * z;
    const double r = (12831.0 / 3959.0) * x65 - (329.0 / 214.0) * y65 - (1974.0 / 3959.0) * z65;
    const double g = (-851781.0 / 878810.0) * x65 + (1648619.0 / 878810.0) * y65 + (36519.0 / 878810.0) * z65;
    const double b = (705.0 / 12673.0) * x65 - (2585.0 / 12673.0) * y65 + (705.0 / 667.0) * z65;
    const auto gamma = [](double c) {
        const double s = c > 0.0031308 ? 1.055 * std::pow(c, 1.0 / 2.4) - 0.055 : 12.92 * c;
        return uint8_t(std::min(255.0, std::max(0.0, std::floor(s * 255 + 0.5))));
    };
    return Rgb{gamma(r), gamma(g), gamma(b)};
}

// Axis-aligned within a millionth of the shape's size.
bool level(double d, double size) { return std::abs(d) <= 1e-6 * size; }

}  // namespace

ReadResult readDicom(std::string_view bytes, const ReadOptions& options) {
    using dicom::find;
    using dicom::tag;
    const dicom::File file = dicom::parse(bytes);
    const dicom::Dataset& ds = file.data;
    const bool utf8 = dicom::text(find(ds, tag(0x0008, 0x0005)), false).find("ISO_IR 192") != std::string::npos;
    const auto txt = [&](const dicom::Dataset& d, uint32_t t) { return dicom::text(find(d, t), utf8); };

    ReadResult r;
    Document& doc = r.document;
    const std::string sop = txt(ds, tag(0x0008, 0x0016)), modality = txt(ds, tag(0x0008, 0x0060));
    if (sop != kBulkSimpleAnnotations) {
        if (modality != "ANN")
            throw ReadError("a DICOM file, but not bulk annotations (SOP class " + sop + ", modality " + modality + ")",
                            "not-a-document");
        warn(&r.issues, "unknown-type", "SOP class " + sop + " isn't Microscopy Bulk Simple Annotations; read as one", "");
    }
    const std::string coordinates = txt(ds, tag(0x006A, 0x0001));
    if (coordinates == "3D")
        throw ReadError("3D annotations (slide coordinates in mm) aren't read yet", "unsupported");
    if (txt(ds, tag(0x0048, 0x0301)) == "FRAME")
        warn(&r.issues, "unsupported", "coordinates relative to each frame (PixelOriginInterpretation FRAME) are read "
             "as if relative to the whole image", "");

    // The document's identity and content, and the images it's on.
    {
        Obj kept;
        for (uint32_t t : {tag(0x0008, 0x0005), tag(0x0008, 0x0016), tag(0x0008, 0x0018), tag(0x0020, 0x000D),
                           tag(0x0020, 0x000E), tag(0x0008, 0x0060), tag(0x0008, 0x0070), tag(0x0008, 0x1090),
                           tag(0x0018, 0x1020), tag(0x0008, 0x103E), tag(0x0020, 0x0011), tag(0x0020, 0x0013),
                           tag(0x0070, 0x0080), tag(0x0070, 0x0081), tag(0x0070, 0x0084), tag(0x0008, 0x0023),
                           tag(0x0008, 0x0033), tag(0x006A, 0x0001), tag(0x0048, 0x0301), tag(0x0040, 0x0512),
                           tag(0x0010, 0x0010), tag(0x0010, 0x0020), tag(0x0020, 0x0010), tag(0x0008, 0x1115),
                           tag(0x0008, 0x1140)})
            if (const dicom::Element* e = find(ds, t)) kept.add(dicom::keyword(t), dicomValue(*e, utf8));
        // Top-level 006A elements this reader doesn't know (a later supplement's).
        for (const dicom::Element& e : ds)
            if (e.tag >> 16 == 0x006A && !dicom::keyword(e.tag)) kept.add(dicom::tagText(e.tag), dicomValue(e, utf8));
        // The Specimen module (PS3.3 C.7.6.22) and the series' Laterality, whole, in DICOM's
        // JSON model, so a writer can put them back as they were.
        dicom::Dataset specimen;
        for (uint32_t t : {tag(0x0020, 0x0060), tag(0x0040, 0x0512), tag(0x0040, 0x0513), tag(0x0040, 0x0515),
                           tag(0x0040, 0x0518), tag(0x0040, 0x051A), tag(0x0040, 0x0520), tag(0x0040, 0x0560)})
            if (const dicom::Element* e = find(ds, t)) specimen.push_back(*e);
        if (!specimen.empty()) kept.add("specimen", modelDataset(specimen, utf8));
        doc.extra.push_back({"dicom", kept.json()});
    }
    applySlide(&doc, options, &r.issues);
    const std::string creator = txt(ds, tag(0x0070, 0x0084));

    const dicom::Element* groups = find(ds, tag(0x006A, 0x0002));
    if (!groups || groups->items.empty()) warn(&r.issues, "empty", "no annotation groups", "");
    for (size_t gi = 0; groups && gi < groups->items.size(); ++gi) {
        const dicom::Dataset& g = groups->items[gi];
        const std::vector<double> num = dicom::numbers(find(g, tag(0x0040, 0xA180)));
        const std::string lid = std::to_string(num.empty() ? gi + 1 : static_cast<long long>(num[0]));
        const std::string path = "/AnnotationGroupSequence/" + std::to_string(gi);
        std::string label = txt(g, tag(0x006A, 0x0005));
        const std::vector<double> lab = dicom::numbers(find(g, tag(0x0062, 0x000D)));
        Layer layer = makeLayer("dicom_" + lid, label.empty() ? "Group " + lid : label,
                                lab.size() == 3 ? labToRgb(lab) : Rgb{255, 255, 0});

        // Provenance (model.md): the generation type as the method, the algorithm's name and
        // version, and the document's creator.
        {
            Provenance p;
            std::string gen = txt(g, tag(0x006A, 0x0007));
            for (char& ch : gen) ch = detail::asciiLower(static_cast<unsigned char>(ch));
            if (gen == "manual" || gen == "automatic" || gen == "semiautomatic") p.method = gen;
            else if (!gen.empty()) warn(&r.issues, "unknown-type", "group " + lid + " has generation type " + gen + "; left out", path);
            if (const dicom::Element* a = find(g, tag(0x006A, 0x0008)); a && !a->items.empty()) {
                p.algorithmName = txt(a->items[0], tag(0x0066, 0x0036));
                p.algorithmVersion = txt(a->items[0], tag(0x0066, 0x0031));
                p.hasAlgorithm = !p.algorithmName.empty();
            }
            p.creator = creator;
            if (!p.method.empty() || p.hasAlgorithm || !p.creator.empty()) layer.provenance = p;
        }

        // The class: the type code's meaning names it, with the group's codes (model.md,
        // "Codes"); its color is the layer's.
        const std::string kind = codeMeaning(g, tag(0x006A, 0x000A), utf8);
        if (!kind.empty()) {
            Class k;
            k.name = kind;
            k.category = firstCode(g, tag(0x006A, 0x0009), utf8);
            k.code = firstCode(g, tag(0x006A, 0x000A), utf8);
            if (const dicom::Element* ms = find(g, tag(0x006A, 0x000B)))
                for (const dicom::Dataset& m : ms->items)
                    if (auto q = codeOf(m, utf8)) k.modifiers.push_back(*q);
            auto same = std::find_if(doc.classes.begin(), doc.classes.end(), [&](const Class& c) { return c.name == kind; });
            if (same == doc.classes.end())
                doc.classes.push_back(std::move(k));
            else if (!(same->category == k.category && same->code == k.code && same->modifiers == k.modifiers))
                warn(&r.issues, "class-codes-differ", "group " + lid + "'s codes for " + kind +
                                                          " aren't the earlier group's; the earlier group's are kept", path);
        }

        // The group as it was but its bulk data, and what the provenance and class hold;
        // measurements as their definitions.
        Obj kept;
        kept.add("group", dicomJson(g, utf8, {tag(0x0066, 0x0016), tag(0x0066, 0x0022), tag(0x0066, 0x0040),
                                              tag(0x0066, 0x0121), tag(0x006A, 0x0007), tag(0x006A, 0x0009),
                                              tag(0x006A, 0x000A), tag(0x006A, 0x000B)}));
        const dicom::Element* ms = find(g, tag(0x0066, 0x0121));
        if (ms) {
            std::string defs = "[";
            for (size_t i = 0; i < ms->items.size(); ++i)
                defs += (i ? "," : "") + dicomJson(ms->items[i], utf8, {tag(0x0066, 0x0132)});
            kept.add("measurements", defs + "]");
        }
        layer.extra.push_back({"dicom", kept.json()});

        const std::string type = txt(g, tag(0x0070, 0x0023));
        const std::vector<double> nv = dicom::numbers(find(g, tag(0x006A, 0x000C)));
        const size_t n = nv.empty() ? 0 : static_cast<size_t>(nv[0]);
        const dicom::Element* pc = find(g, tag(0x0066, 0x0016));
        if (!pc) pc = find(g, tag(0x0066, 0x0022));
        const std::vector<double> c = dicom::numbers(pc);
        if (!pc) warn(&r.issues, "feature-skipped", "group " + lid + " has no point coordinates", path);

        // Where each annotation's values start and end (value indices, not points).
        std::vector<std::pair<size_t, size_t>> spans;
        const size_t fixed = type == "POINT" ? 1 : type == "RECTANGLE" || type == "ELLIPSE" ? 4 : 0;
        if (fixed) {
            for (size_t i = 0; i < n && (i + 1) * fixed * 2 <= c.size(); ++i) spans.push_back({i * fixed * 2, (i + 1) * fixed * 2});
        } else if (type == "POLYLINE" || type == "POLYGON") {
            const std::vector<double> idx = dicom::numbers(find(g, tag(0x0066, 0x0040)));
            const double base = !idx.empty() && idx[0] == 0 ? 0 : 1;
            if (!idx.empty() && idx[0] == 0)
                warn(&r.issues, "index-base", "group " + lid + "'s point index list starts at 0; read as 0-based", path);
            for (size_t i = 0; i < n && i < idx.size(); ++i) {
                const double a = idx[i] - base, b = i + 1 < n && i + 1 < idx.size() ? idx[i + 1] - base : double(c.size());
                if (a < 0 || b > double(c.size()) || a >= b || std::fmod(a, 2) != 0 || std::fmod(b - a, 2) != 0) {
                    warn(&r.issues, "feature-skipped", "annotation " + std::to_string(i + 1) + " of group " + lid +
                                                           " has a bad point index", path);
                    spans.push_back({0, 0});
                    continue;
                }
                spans.push_back({size_t(a), size_t(b)});
            }
        } else if (pc) {
            warn(&r.issues, "unknown-type", "group " + lid + " has graphic type " + type + "; skipped", path);
        }
        if (fixed || type == "POLYLINE" || type == "POLYGON")
            if (spans.size() < n)
                warn(&r.issues, "feature-skipped", "group " + lid + " says " + std::to_string(n) + " annotations but has data for " +
                                                       std::to_string(spans.size()), path);

        // Each annotation's measurements, by name.
        std::vector<std::vector<std::pair<std::string, double>>> measured(spans.size());
        if (ms) {
            std::vector<std::string> names;
            for (const dicom::Dataset& m : ms->items) {
                std::string name = codeMeaning(m, tag(0x0040, 0xA043), utf8);
                if (name.empty()) name = "measurement";
                std::string unique = name;
                for (int k = 2; std::find(names.begin(), names.end(), unique) != names.end(); ++k)
                    unique = name + " (" + std::to_string(k) + ")";
                names.push_back(unique);
                const dicom::Element* vs = find(m, tag(0x0066, 0x0132));
                if (!vs || vs->items.empty()) continue;
                const std::vector<double> values = dicom::numbers(find(vs->items[0], tag(0x0066, 0x0125)));
                const dicom::Element* which = find(vs->items[0], tag(0x006A, 0x0011));
                const std::vector<double> at = dicom::numbers(which);
                for (size_t i = 0; i < values.size(); ++i) {
                    const double k = which ? (i < at.size() ? at[i] - 1 : -1) : double(i);
                    if (k >= 0 && k < double(measured.size()) && std::isfinite(values[i]))
                        measured[size_t(k)].push_back({unique, values[i]});
                }
            }
        }

        for (size_t i = 0; i < spans.size(); ++i) {
            const auto [a, b] = spans[i];
            if (a == b) continue;
            geometry::Ring pts;
            bool finite = true;
            for (size_t k = a; k + 1 < b; k += 2) {
                pts.push_back({c[k], c[k + 1]});
                finite = finite && std::isfinite(c[k]) && std::isfinite(c[k + 1]);
            }
            Feature f;
            f.id = "dicom_" + lid + "_" + std::to_string(i + 1);
            if (!finite) {
                warn(&r.issues, "feature-skipped", f.id + " has a coordinate that isn't a number; skipped", path);
                continue;
            }
            Obj props;
            std::string hint;
            if (type == "POINT") {
                f.geometry = makeGeometry(GeometryType::Point, {{pts[0]}});
            } else if (type == "RECTANGLE") {
                const geometry::Ring ring = closedRing(pts);
                f.geometry = makeGeometry(GeometryType::Polygon, {ring});
                geometry::Bounds bb = geometry::bounds(geometry::Shape{{}, {}, {{ring}}});
                const double w = bb.x1 - bb.x0, h = bb.y1 - bb.y0, size = std::max(w, h);
                bool aligned = size > 0;
                // The 4 corners' edges, around (the ring has 4 points when the last corner is the first).
                for (size_t k = 0; aligned && k < 4; ++k) {
                    const geometry::Point& p = pts[k];
                    const geometry::Point& q = pts[(k + 1) % 4];
                    aligned = level(p.x - q.x, size) || level(p.y - q.y, size);
                }
                if (aligned && level(w - h, size) && std::min(w, h) > 1e-6 * size) hint = "square";
            } else if (type == "ELLIPSE") {
                // The major axis's ends, then the minor axis's.
                const geometry::Point p0 = pts[0], p1 = pts[1], p2 = pts[2], p3 = pts[3];
                const double cx = (p0.x + p1.x) / 2, cy = (p0.y + p1.y) / 2;
                const double major = std::hypot(p1.x - p0.x, p1.y - p0.y) / 2, minor = std::hypot(p3.x - p2.x, p3.y - p2.y) / 2;
                const double size = std::max(major, minor);
                if (level(p1.y - p0.y, size) && level(p3.x - p2.x, size)) {
                    f.geometry = makeGeometry(GeometryType::Polygon, {ellipseRing(cx, cy, major, minor)});
                    hint = "ellipse";
                } else if (level(p1.x - p0.x, size) && level(p3.y - p2.y, size)) {
                    f.geometry = makeGeometry(GeometryType::Polygon, {ellipseRing(cx, cy, minor, major)});
                    hint = "ellipse";
                } else {  // turned: the model's ring, rotated to the major axis
                    const double t = std::atan2(p1.y - p0.y, p1.x - p0.x), ct = std::cos(t), st = std::sin(t);
                    geometry::Ring ring = ellipseRing(0, 0, major, minor);
                    for (geometry::Point& p : ring) p = {cx + p.x * ct - p.y * st, cy + p.x * st + p.y * ct};
                    f.geometry = makeGeometry(GeometryType::Polygon, {ring});
                }
            } else if (type == "POLYGON" && pts.size() >= 3) {
                f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(pts)});
            } else if (pts.size() >= 2) {
                if (type == "POLYGON")
                    warn(&r.issues, "unknown-type", f.id + " is a polygon of " + std::to_string(pts.size()) + " points; read as a line", path);
                f.geometry = makeGeometry(GeometryType::LineString, {pts});
            } else {
                f.geometry = makeGeometry(GeometryType::Point, {{pts[0]}});
            }
            bool drawable = true;  // an ellipse of huge axes can overflow
            for (const auto& part : f.geometry.parts)
                for (const auto& ring : part)
                    for (const geometry::Point& p : ring) drawable = drawable && std::isfinite(p.x) && std::isfinite(p.y);
            if (!drawable) {
                warn(&r.issues, "feature-skipped", f.id + " is too large to draw; skipped", path);
                continue;
            }
            if (!hint.empty()) props.str("shape", hint);
            if (!kind.empty()) props.add("classification", Obj().str("name", kind).json());
            if (!measured[i].empty()) {
                Obj m;
                for (const auto& [name, value] : measured[i]) m.add(name, number(value));
                props.add("dicom", Obj().add("measurements", m.json()).json());
            }
            f.properties = props.json();
            layer.features.push_back(std::move(f));
        }
        doc.layers.push_back(std::move(layer));
    }
    uniqueIds(&r);
    return r;
}

// ---- Hamamatsu NDPA ---------------------------------------------------------------------

ReadResult readNdpa(std::string_view xml, const ReadOptions& options) {
    const Slide s = options.slide.value_or(Slide{});
    std::string missing;
    for (const auto& [v, name] : {std::pair{s.width, "width"}, {s.height, "height"}, {s.mppX, "mppX"}, {s.mppY, "mppY"},
                                  {s.offsetXnm, "offsetXnm"}, {s.offsetYnm, "offsetYnm"}})
        if (!v) missing += (missing.empty() ? "" : ", ") + std::string(name);
    if (!missing.empty())
        throw ReadError("NDPA is in nm from the slide's center, so it needs the slide's geometry; missing " + missing,
                        "needs-slide");
    const double w = *s.width, h = *s.height, nx = *s.mppX * 1000, ny = *s.mppY * 1000, ox = *s.offsetXnm,
                 oy = *s.offsetYnm;
    Numbers numbers;
    auto px = [&](const char* xs, const char* ys, bool* ok) {
        bool okx = false, oky = false;
        const double xn = numbers(xs, &okx), yn = numbers(ys, &oky);
        *ok = okx && oky;
        return geometry::Point{(xn - ox) / nx + w / 2, (yn - oy) / ny + h / 2};
    };

    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("annotations");
    if (!root) throw ReadError("not NDPA: no <annotations>", "not-a-document");
    ReadResult r;
    r.document.slide = s;
    Layer layer = makeLayer("ndpa", "NDP.view", Rgb{255, 0, 0});

    size_t vi = 0;
    for (const pugi::xml_node vs : root.children("ndpviewstate")) {
        const std::string fid = std::string("ndpa_") + vs.attribute("id").value();
        const std::string vpath = "/annotations/ndpviewstate/" + std::to_string(vi++);
        const pugi::xml_node ann = vs.child("annotation");
        if (!ann) {
            warn(&r.issues, "feature-skipped", fid + " has no annotation; skipped", vpath);
            continue;
        }
        Obj ndpa;
        ndpa.add("attributes", attributes(vs));
        scalarChildren(vs, {"annotation"}, &ndpa);
        Obj annotation;
        annotation.add("attributes", attributes(ann));
        scalarChildren(ann, {"pointlist", "x", "y", "x1", "y1", "x2", "y2", "radius"}, &annotation);
        ndpa.add("annotation", annotation.json());

        Obj props;
        if (const std::string t = trim(vs.child_value("title")); !t.empty()) props.str("name", t);
        if (const std::string d = trim(vs.child_value("details")); !d.empty()) props.str("description", d);
        if (const std::string c = ann.attribute("color").value(); c.size() == 7 && c[0] == '#') {
            const unsigned long rgb = std::strtoul(c.c_str() + 1, nullptr, 16);
            props.add("color", rgbJson({uint8_t((rgb >> 16) & 255), uint8_t((rgb >> 8) & 255), uint8_t(rgb & 255)}));
        }

        const std::string kind = ann.attribute("type").value();
        Feature f;
        f.id = fid;
        bool ok = true;
        if (kind == "freehand") {
            geometry::Ring pts;
            for (const pugi::xml_node p : ann.child("pointlist").children("point")) {
                bool pok = false;
                const geometry::Point q = px(p.child_value("x"), p.child_value("y"), &pok);
                if (pok) pts.push_back(q);
            }
            const bool closed = std::string(ann.child_value("closed")) == "1";
            if (closed && pts.size() >= 3) f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(pts)});
            else if (pts.size() >= 2) f.geometry = makeGeometry(GeometryType::LineString, {pts});
            else ok = false;
        } else if (kind == "circle") {
            const geometry::Point c = px(ann.child_value("x"), ann.child_value("y"), &ok);
            bool rok = false;
            const double rn = numbers(ann.child_value("radius"), &rok);
            ok = ok && rok;
            const double rx = rn / nx, ry = rn / ny;
            if (std::abs(rx - ry) <= 1e-6 * std::max(rx, ry)) props.add("radius", number(std::round(rx * 1e6) / 1e6));
            else props.str("shape", "ellipse");  // round in nm, not quite in px when pixels aren't square
            f.geometry = makeGeometry(GeometryType::Polygon, {ellipseRing(c.x, c.y, rx, ry)});
        } else if (kind == "pointer" || kind == "linearmeasure") {
            props.str("type", kind == "pointer" ? "arrow" : "measure");
            bool ok2 = false;
            const geometry::Point a = px(ann.child_value("x1"), ann.child_value("y1"), &ok);
            const geometry::Point b = px(ann.child_value("x2"), ann.child_value("y2"), &ok2);
            ok = ok && ok2;
            f.geometry = makeGeometry(GeometryType::LineString, {{a, b}});
        } else if (kind == "pin") {
            const geometry::Point p = px(ann.child_value("x"), ann.child_value("y"), &ok);
            f.geometry = makeGeometry(GeometryType::Point, {{p}});
        } else {
            warn(&r.issues, "unknown-type", fid + " has unknown type " + kind + "; skipped", vpath);
            continue;
        }
        if (!ok) {
            warn(&r.issues, "feature-skipped", fid + " has missing or unreadable coordinates; skipped", vpath);
            continue;
        }
        props.add("ndpa", ndpa.json());
        f.properties = props.json();
        layer.features.push_back(std::move(f));
    }
    r.document.layers.push_back(std::move(layer));
    numbers.report(&r.issues);
    uniqueIds(&r);
    return r;
}

// ---- 3DHISTECH SlideViewer (MRXS slide object layers) ---------------------------------------

namespace {

using Ini = std::map<std::string, std::map<std::string, std::string>>;

// Slidedat.ini as Python's configparser reads it: [sections], key = value (or key: value),
// keys case-sensitive, a later duplicate winning; # and ; comment lines.
Ini parseIni(std::string_view text) {
    Ini out;
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    std::map<std::string, std::string>* section = nullptr;
    for (size_t i = 0; i < text.size();) {
        size_t e = text.find('\n', i);
        if (e == std::string_view::npos) e = text.size();
        const std::string line = trim(std::string(text.substr(i, e - i)));
        i = e + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = &out[line.substr(1, line.size() - 2)];
            continue;
        }
        const size_t eq = line.find_first_of("=:");
        if (section && eq != std::string::npos) (*section)[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    return out;
}

const std::string* iniValue(const Ini& ini, const std::string& section, const std::string& key) {
    const auto s = ini.find(section);
    if (s == ini.end()) return nullptr;
    const auto v = s->second.find(key);
    return v == s->second.end() ? nullptr : &v->second;
}

const std::string& iniRequired(const Ini& ini, const std::string& section, const std::string& key) {
    const std::string* v = iniValue(ini, section, key);
    if (!v) throw ReadError("Slidedat.ini has no " + key + " in [" + section + "]", "not-a-document");
    return *v;
}

long long iniCount(const Ini& ini, const std::string& section, const std::string& key) {
    const std::string& v = iniRequired(ini, section, key);
    char* end = nullptr;
    const long long n = std::strtoll(v.c_str(), &end, 10);
    if (end == v.c_str() || *end || n < 0 || n > 100000)
        throw ReadError("Slidedat.ini's " + key + " isn't a count: " + v, "not-a-document");
    return n;
}

// A little-endian int32 at o; a ReadError naming `what` when the data is cut short.
int32_t le32(std::string_view b, uint64_t o, const std::string& what) {
    if (o > b.size() || b.size() - o < 4) throw ReadError(what + " is cut short");
    const auto* p = reinterpret_cast<const unsigned char*>(b.data() + o);
    return static_cast<int32_t>(uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24);
}

// A GUID from its 16 bytes as Windows stores it (the first three groups little-endian),
// lowercase, without braces.
std::string guidText(std::string_view b) {
    static const int order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    std::string out;
    for (int i = 0; i < 16; ++i) {
        char buf[3];
        std::snprintf(buf, sizeof buf, "%02x", static_cast<unsigned char>(b[order[i]]));
        out += buf;
        if (i == 3 || i == 5 || i == 7 || i == 9) out += '-';
    }
    return out;
}

void appendUtf8(std::string* out, uint32_t c) {
    if (c < 0x80) {
        *out += char(c);
    } else if (c < 0x800) {
        *out += char(0xC0 | c >> 6);
        *out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        *out += char(0xE0 | c >> 12);
        *out += char(0x80 | ((c >> 6) & 0x3F));
        *out += char(0x80 | (c & 0x3F));
    } else {
        *out += char(0xF0 | c >> 18);
        *out += char(0x80 | ((c >> 12) & 0x3F));
        *out += char(0x80 | ((c >> 6) & 0x3F));
        *out += char(0x80 | (c & 0x3F));
    }
}

std::string latin1ToUtf8(std::string_view b) {
    std::string out;
    for (const char c : b) appendUtf8(&out, static_cast<unsigned char>(c));
    return out;
}

// UTF-16LE; an unpaired surrogate becomes U+FFFD.
std::string utf16ToUtf8(std::string_view b) {
    std::string out;
    const auto unit = [&](size_t i) {
        return uint32_t(static_cast<unsigned char>(b[i])) | uint32_t(static_cast<unsigned char>(b[i + 1])) << 8;
    };
    for (size_t i = 0; i + 1 < b.size(); i += 2) {
        uint32_t c = unit(i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < b.size() && unit(i + 2) >= 0xDC00 && unit(i + 2) < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (unit(i + 2) - 0xDC00);
            i += 2;
        } else if (c >= 0xD800 && c < 0xE000) {
            c = 0xFFFD;
        }
        appendUtf8(&out, c);
    }
    return out;
}

// A binary record's field: what its tag's type says it holds.
struct SvField {
    long long i = 0;
    std::string text;              // s, w (UTF-8), g (a GUID)
    std::vector<int32_t> rect;     // r
    unsigned char color[4] = {};   // c: RGBA
};

// A binary record's tagged fields from offset o to the 0 byte that ends the record: a tag
// byte, then a value of the tag's type: i int32, b byte, g GUID, r rectangle (4 int32), c
// color (RGBA), s an int32 byte count and Latin-1 text, w the same in UTF-16LE.
std::map<int, SvField> svFields(std::string_view b, size_t o, const std::map<int, char>& types) {
    std::map<int, SvField> out;
    const auto need = [&](size_t n) {
        if (o > b.size() || b.size() - o < n) throw ReadError("a binary record is cut short");
    };
    for (;;) {
        need(1);
        const int tag = static_cast<unsigned char>(b[o]);
        if (tag == 0) break;
        ++o;
        const auto t = types.find(tag);
        if (t == types.end()) throw ReadError("a binary record has a field of unknown tag " + std::to_string(tag));
        SvField f;
        switch (t->second) {
        case 'i': f.i = le32(b, o, "a binary record"); o += 4; break;
        case 'b': need(1); f.i = static_cast<unsigned char>(b[o]); o += 1; break;
        case 'g': need(16); f.text = guidText(b.substr(o, 16)); o += 16; break;
        case 'r':
            for (int k = 0; k < 4; ++k) f.rect.push_back(le32(b, o + 4 * k, "a binary record"));
            o += 16;
            break;
        case 'c': need(4); std::memcpy(f.color, b.data() + o, 4); o += 4; break;
        default: {  // s, w
            const int32_t n = le32(b, o, "a binary record");
            o += 4;
            if (n < 0) throw ReadError("a binary record has a negative text length");
            need(size_t(n));
            std::string s = t->second == 'w' ? utf16ToUtf8(b.substr(o, n)) : latin1ToUtf8(b.substr(o, n));
            while (!s.empty() && s.back() == '\0') s.pop_back();
            f.text = std::move(s);
            o += size_t(n);
        }
        }
        out[tag] = std::move(f);
    }
    if (o != b.size() - 1) throw ReadError("a binary record has " + std::to_string(b.size() - 1 - o) + " bytes after its fields");
    return out;
}

// A record of a BinaryAnnotationSeqDataStore: int32 length, bounding box (4 int32), GUID,
// version byte, tagged fields.
std::pair<std::string, std::map<int, SvField>> svRecord(std::string_view b, const std::map<int, char>& types) {
    if (b.size() < 38 || le32(b, 0, "a binary record") != static_cast<int64_t>(b.size()))
        throw ReadError("a binary record's length doesn't match");
    return {guidText(b.substr(20, 16)), svFields(b, 37, types)};
}

// "#rrggbb" from RGB bytes, as JSON.
std::string rgbBytesJson(const unsigned char* c) { return rgbJson(Rgb{c[0], c[1], c[2]}); }

const char* const kSvFlags = "SlideObjectLayer_SlideFlag";
const char* const kSvStore = "BinaryAnnotationSeqDataStore";
std::string svBinaryLayer(const char* type) { return std::string("BinaryAnnotationLayer_UserName=\"Everyone\"_type:") + type + "\""; }

// Where a record's blobs are: Index.dat's non-hierarchical root has a pointer per value
// (NONHIER_<n>_VAL_<v>, in Slidedat.ini's order) to (0, first page); a page is (count, next
// page) and count entries of five int32s: image index, 0, offset, length, file number.
struct SvEntry {
    int32_t file;
    int32_t offset, length;
};

class SvIndex {
public:
    SvIndex(const Ini& ini, std::string_view index) : ini_(ini), index_(index) {
        const long long layers = iniCount(ini, "HIERARCHICAL", "NONHIER_COUNT");
        for (long long n = 0; n < layers; ++n) {
            const std::string k = "NONHIER_" + std::to_string(n);
            const std::string& name = iniRequired(ini, "HIERARCHICAL", k + "_NAME");
            const long long values = iniCount(ini, "HIERARCHICAL", k + "_COUNT");
            for (long long v = 0; v < values; ++v)
                records_.push_back({name, iniRequired(ini, "HIERARCHICAL", k + "_VAL_" + std::to_string(v))});
        }
        const std::string& id = iniRequired(ini, "GENERAL", "SLIDE_ID");
        root_ = le32(index, 5 + id.size() + 4, "Index.dat");
    }

    std::vector<SvEntry> entries(const std::string& layer, const std::string& value) const {
        std::vector<SvEntry> out;
        const auto at = std::find(records_.begin(), records_.end(), std::make_pair(layer, value));
        if (at == records_.end()) return out;
        if (root_ < 0) throw ReadError("Index.dat's root pointer is negative");
        const int32_t p = le32(index_, uint64_t(root_) + 4 * uint64_t(at - records_.begin()), "Index.dat");
        if (p <= 0) return out;
        std::set<int32_t> seen;
        for (int32_t page = le32(index_, uint64_t(p) + 4, "Index.dat"); page;) {
            if (page < 0 || !seen.insert(page).second) throw ReadError("Index.dat's pages for " + value + " loop or go negative");
            const int32_t count = le32(index_, uint64_t(page), "Index.dat"), next = le32(index_, uint64_t(page) + 4, "Index.dat");
            if (count < 0 || uint64_t(count) > index_.size() / 20) throw ReadError("Index.dat has a page of " + std::to_string(count) + " entries");
            for (int32_t j = 0; j < count; ++j) {
                const uint64_t e = uint64_t(page) + 8 + 20 * uint64_t(j);
                out.push_back({le32(index_, e + 16, "Index.dat"), le32(index_, e + 8, "Index.dat"), le32(index_, e + 12, "Index.dat")});
            }
            page = next;
        }
        return out;
    }

    // Every annotation record's entries.
    std::vector<SvEntry> all() const {
        std::vector<SvEntry> out;
        for (const auto& [layer, value] : annotationRecords()) {
            const std::vector<SvEntry> e = entries(layer, value);
            out.insert(out.end(), e.begin(), e.end());
        }
        return out;
    }

    static std::vector<std::pair<std::string, std::string>> annotationRecords() {
        return {{"Slide object layer", kSvFlags},
                {svBinaryLayer("BinAnnotTmaMasterLayer"), kSvStore},
                {svBinaryLayer("BinAnnotTmaExtLayer"), kSvStore},
                {svBinaryLayer("BinAnnotMarkerCatLayer"), kSvStore},
                {svBinaryLayer("BinAnnotMarkerLayer"), kSvStore}};
    }

    std::string fileName(int32_t file) const {
        const std::string* name = iniValue(ini_, "DATAFILE", "FILE_" + std::to_string(file));
        if (!name) throw ReadError("Index.dat names data file " + std::to_string(file) + ", which Slidedat.ini doesn't list");
        return *name;
    }

private:
    const Ini& ini_;
    std::string_view index_;
    std::vector<std::pair<std::string, std::string>> records_;
    int32_t root_ = 0;
};

std::string lower(std::string s) {
    for (char& c : s) c = detail::asciiLower(static_cast<unsigned char>(c));
    return s;
}

std::string_view slideFile(const SlideFiles& files, const std::string& name) {
    if (const auto it = files.find(name); it != files.end()) return it->second;
    for (const auto& [k, v] : files)
        if (lower(k) == lower(name)) return v;
    throw ReadError("the slide's " + name + " wasn't given", "missing-file");
}

// An element's attributes as an object, but those `drop` says to leave out.
template <typename Drop>
std::string attributesBut(const pugi::xml_node& n, Drop drop) {
    Obj o;
    for (const pugi::xml_attribute& a : n.attributes())
        if (!drop(std::string(a.name()))) o.str(a.name(), a.value());
    return o.json();
}

void descendants(const pugi::xml_node& n, const char* name, std::vector<pugi::xml_node>* out) {
    for (const pugi::xml_node c : n.children()) {
        if (c.type() != pugi::node_element) continue;
        if (std::strcmp(c.name(), name) == 0) out->push_back(c);
        descendants(c, name, out);
    }
}

}  // namespace

std::vector<std::string> slideviewerDataFiles(std::string_view slidedatIni, std::string_view indexDat) {
    const Ini ini = parseIni(slidedatIni);
    const SvIndex index(ini, indexDat);
    std::vector<std::string> out;
    for (const SvEntry& e : index.all()) {
        const std::string name = index.fileName(e.file);
        if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
    }
    return out;
}

ReadResult readSlideviewer(const SlideFiles& files, const ReadOptions& options) {
    const Ini ini = parseIni(slideFile(files, "Slidedat.ini"));
    if (!ini.count("HIERARCHICAL")) throw ReadError("not an MRXS slide: Slidedat.ini has no [HIERARCHICAL]", "not-a-document");
    const SvIndex index(ini, slideFile(files, "Index.dat"));
    // Records don't overlap, so what's read from a file can't add up to more than the file:
    // an Index.dat listing one span many times would otherwise be read that many times.
    std::map<std::string, uint64_t> taken;
    const auto blobs = [&](const std::string& layer, const std::string& value) {
        std::vector<std::string_view> out;
        for (const SvEntry& e : index.entries(layer, value)) {
            const std::string name = index.fileName(e.file);
            const std::string_view data = slideFile(files, name);
            if (e.offset < 0 || e.length < 0 || uint64_t(e.offset) + uint64_t(e.length) > data.size())
                throw ReadError("Index.dat points past the end of " + name);
            if ((taken[name] += uint64_t(e.length)) > data.size())
                throw ReadError("Index.dat's records in " + name + " overlap");
            out.push_back(data.substr(size_t(e.offset), size_t(e.length)));
        }
        return out;
    };

    ReadResult r;
    Numbers numbers;
    Document& doc = r.document;
    // µm per pixel: the slide's level 0, unless the slide says.
    std::optional<double> mppX, mppY;
    for (const auto& [key, field] : {std::pair<const char*, std::optional<double>*>{"MICROMETER_PER_PIXEL_X", &mppX},
                                     {"MICROMETER_PER_PIXEL_Y", &mppY}}) {
        if (const std::string* v = iniValue(ini, "LAYER_0_LEVEL_0_SECTION", key)) {
            bool ok = false;
            const double d = numbers(v->c_str(), &ok);
            if (ok && d > 0) *field = d;
        }
    }
    if (mppX && mppY) {
        Slide s;
        s.mppX = mppX;
        s.mppY = mppY;
        doc.slide = s;
    }
    applySlide(&doc, options, &r.issues);
    if (doc.slide) {
        if (doc.slide->mppX) mppX = doc.slide->mppX;
        if (doc.slide->mppY) mppY = doc.slide->mppY;
    }

    // Annotations: XML, one <data> per object; entry 0 is the header describing the attributes.
    {
        Layer layer = makeLayer("slideviewer", "Annotations", Rgb{0, 0, 255});
        const std::vector<std::string_view> records = blobs("Slide object layer", kSvFlags);
        const std::set<std::string> labels{"SimpleBookmark", "SimpleBookmark2", "SlideFlag", "TMABookmark"};
        const std::set<std::string> shapes{"polygon_data", "MeasureingBookmark"};
        for (size_t k = 1; k < records.size(); ++k) {
            const std::string path = "/Slide object layer/" + std::to_string(k);
            pugi::xml_document x;
            if (!x.load_buffer(records[k].data(), records[k].size(), pugi::parse_default, pugi::encoding_utf8)) {
                warn(&r.issues, "feature-skipped", "annotation record " + std::to_string(k) + " isn't XML; skipped", path);
                continue;
            }
            const pugi::xml_node data = x.child("data");
            const pugi::xml_node flagData = data.child("slide_flag_data");
            const pugi::xml_node flag = flagData.child("slide_flag");
            std::string fid = flag.attribute("ObjectGUID").value();
            if (!fid.empty() && fid.front() == '{') fid.erase(0, 1);
            if (!fid.empty() && fid.back() == '}') fid.pop_back();
            fid = lower(fid);
            if (!flag || fid.empty()) {
                warn(&r.issues, "feature-skipped", "annotation record " + std::to_string(k) + " has no slide_flag or ObjectGUID; skipped", path);
                continue;
            }
            Obj sv;
            const pugi::xml_node privilege = data.child("object_privilege");
            const pugi::xml_node descriptor = privilege.child("descriptor");
            sv.add("descriptor", attributes(descriptor));
            std::string accessors = "[";
            for (const pugi::xml_node a : privilege.child("accessors").children("accessor"))
                accessors += (accessors.size() > 1 ? "," : "") + attributes(a);
            sv.add("accessors", accessors + "]");
            sv.add("slide_flag", attributesBut(flag, [](const std::string& k) { return k.rfind("br", 0) == 0 || k.rfind("ap", 0) == 0; }));

            Obj props;
            pugi::xml_node label, shape;
            for (const pugi::xml_node c : flagData.children()) {
                if (c.type() != pugi::node_element) continue;
                if (!label && labels.count(c.name())) label = c;
                if (!shape && shapes.count(c.name())) shape = c;
            }
            std::string name;
            if (label) {
                name = label.attribute("Caption").value();
                if (!name.empty()) props.str("name", name);
                if (const std::string desc = label.attribute("Desc").value(); !desc.empty()) props.str("description", desc);
                sv.add(label.name(), attributesBut(label, [](const std::string& k) { return k == "Caption" || k == "Desc"; }));
            }
            // LineColor: a Windows COLORREF, 0x00BBGGRR, in decimal.
            const char* lineColor = flag.attribute("LineColor").as_string("255");
            char* end = nullptr;
            long long ref = std::strtoll(lineColor, &end, 10);
            if (end == lineColor) {
                warn(&r.issues, "bad-color", fid + " has an unreadable LineColor " + lineColor + "; red used", path);
                ref = 255;
            }
            props.add("color", rgbJson(Rgb{uint8_t(ref & 0xFF), uint8_t((ref >> 8) & 0xFF), uint8_t((ref >> 16) & 0xFF)}));
            // CreationDate, "dd/mm/yyyy hh:mm:ss" in UTC.
            const std::string created = descriptor.attribute("CreationDate").value();
            // Its digits in place: dd/mm/yyyy hh:mm:ss.
            const auto digitsAt = [&](std::initializer_list<size_t> at) {
                for (size_t i : at)
                    if (!std::isdigit(static_cast<unsigned char>(created[i]))) return false;
                return true;
            };
            if (created.size() == 19 && created[2] == '/' && created[5] == '/' && created[10] == ' ' && created[13] == ':' &&
                created[16] == ':' && digitsAt({0, 1, 3, 4, 6, 7, 8, 9, 11, 12, 14, 15, 17, 18})) {
                props.str("created", created.substr(6, 4) + "-" + created.substr(3, 2) + "-" + created.substr(0, 2) + "T" +
                                         created.substr(11, 8) + ".000Z");
            } else if (!created.empty()) {
                warn(&r.issues, "bad-date", fid + " has an unreadable CreationDate " + created, path);
            }

            Feature f;
            f.id = fid;
            if (shape) {
                sv.add(shape.name(), attributes(shape));
                std::vector<pugi::xml_node> nodes;
                descendants(shape, "polygon_point", &nodes);
                geometry::Ring points;
                for (const pugi::xml_node p : nodes) {
                    bool okx = false, oky = false;
                    const double px = numbers(p.attribute("polypointX").value(), &okx), py = numbers(p.attribute("polypointY").value(), &oky);
                    if (okx && oky) points.push_back({px, py});
                }
                if (points.size() < 2) {
                    warn(&r.issues, "feature-skipped", fid + " has fewer than two points; skipped", path);
                    continue;
                }
                if (std::strcmp(shape.name(), "MeasureingBookmark") == 0) {
                    props.str("type", "measure");
                    f.geometry = makeGeometry(GeometryType::LineString, {points});
                } else if (points.size() >= 4 && points.front() == points.back()) {
                    f.geometry = makeGeometry(GeometryType::Polygon, {points});
                    if (geometry::ringArea(points) == 0)
                        warn(&r.issues, "no-area", fid + " (" + name + ") has no area", path);
                } else {
                    f.geometry = makeGeometry(GeometryType::LineString, {points});  // drawn open
                }
            } else if (label && std::strcmp(label.name(), "SlideFlag") == 0) {  // an arrow: its tip
                bool okx = false, oky = false;
                const double ax = numbers(flag.attribute("apX").value(), &okx), ay = numbers(flag.attribute("apY").value(), &oky);
                if (!okx || !oky) {
                    warn(&r.issues, "feature-skipped", fid + " is an arrow without its point; skipped", path);
                    continue;
                }
                f.geometry = makeGeometry(GeometryType::Point, {{{ax, ay}}});
            } else {
                warn(&r.issues, "feature-skipped", fid + " has no shape; skipped", path);
                continue;
            }
            props.add("slideviewer", sv.json());
            f.properties = props.json();
            layer.features.push_back(std::move(f));
        }
        if (!layer.features.empty()) doc.layers.push_back(std::move(layer));
    }

    // TMA cores: a master record (center, sizes in µm, color) and an extension (name), by GUID.
    {
        std::map<std::string, std::map<int, SvField>> names;
        for (const std::string_view b : blobs(svBinaryLayer("BinAnnotTmaExtLayer"), kSvStore)) {
            try {
                if (b.size() < 23 || b[0] != 1 || le32(b, 2, "a TMA extension record") != static_cast<int64_t>(b.size()))
                    throw ReadError("a TMA extension record is framed wrong");
                names[guidText(b.substr(6, 16))] = svFields(b, 22, {{6, 's'}, {7, 's'}});
            } catch (const ReadError& e) {
                warn(&r.issues, "feature-skipped", std::string(e.what()) + "; a TMA core's name is skipped", "/TMA cores");
            }
        }
        Layer layer = makeLayer("slideviewer_tma", "TMA cores", Rgb{0, 0, 255});
        for (const std::string_view b : blobs(svBinaryLayer("BinAnnotTmaMasterLayer"), kSvStore)) {
            std::string guid;
            std::map<int, SvField> f;
            try {
                std::tie(guid, f) = svRecord(b, {{1, 'g'}, {2, 'r'}, {3, 'i'}, {4, 'i'}, {5, 'c'}});
            } catch (const ReadError& e) {
                warn(&r.issues, "feature-skipped", std::string(e.what()) + "; a TMA core is skipped", "/TMA cores");
                continue;
            }
            if (!f.count(2) || !f.count(3) || !f.count(5)) {
                warn(&r.issues, "feature-skipped", "TMA core " + guid + " lacks its center, size or color; skipped", "/TMA cores");
                continue;
            }
            if (!mppX) {
                warn(&r.issues, "feature-skipped", "TMA core " + guid + ": the slide's µm per pixel isn't known; skipped", "/TMA cores");
                continue;
            }
            const auto ext = names.find(f.count(1) ? f[1].text : guid);
            const double radius = double(f[3].i) / 2 / *mppX;
            Obj props;
            if (ext != names.end() && ext->second.count(6) && !ext->second.at(6).text.empty()) props.str("name", ext->second.at(6).text);
            props.add("color", rgbBytesJson(f[5].color));
            props.add("radius", number(std::round(radius * 1e6) / 1e6));
            Obj sv;
            sv.str("guid", guid).add("diameterUm", number(double(f[3].i)));
            sv.add("field4", f.count(4) ? number(double(f[4].i)) : "null");
            sv.add("alpha", std::to_string(f[5].color[3]));
            sv.str("field7", ext != names.end() && ext->second.count(7) ? ext->second.at(7).text : "");
            props.add("slideviewer", sv.json());
            if (mppY && std::abs(*mppX - *mppY) > 1e-9)
                warn(&r.issues, "non-square-pixels", "TMA core " + guid + ": pixels aren't square; the core is drawn round in x", "/TMA cores");
            Feature feat;
            feat.id = guid;
            feat.geometry = makeGeometry(GeometryType::Polygon, {ellipseRing(f[2].rect[0], f[2].rect[1], radius, radius)});
            feat.properties = props.json();
            layer.features.push_back(std::move(feat));
        }
        if (!layer.features.empty()) doc.layers.push_back(std::move(layer));
    }

    // Markers: points in categories; the categories are the document's classes.
    {
        std::map<std::string, std::string> categories;  // GUID -> name
        std::string raw = "[";                            // everything a category holds, kept on the layer
        for (const std::string_view b : blobs(svBinaryLayer("BinAnnotMarkerCatLayer"), kSvStore)) {
            std::string guid;
            std::map<int, SvField> f;
            try {
                std::tie(guid, f) = svRecord(b, {{1, 'i'}, {2, 'b'}, {3, 'c'}, {4, 'c'}, {5, 'i'}, {6, 'w'}});
            } catch (const ReadError& e) {
                warn(&r.issues, "class-skipped", std::string(e.what()) + "; a marker category is skipped", "/Markers");
                continue;
            }
            if (!f.count(1) || !f.count(2) || !f.count(3) || !f.count(4) || !f.count(5) || !f.count(6)) {
                warn(&r.issues, "class-skipped", "marker category " + guid + " lacks a field; skipped", "/Markers");
                continue;
            }
            categories[guid] = f[6].text;
            Class c;
            c.name = f[6].text;
            c.color = Rgb{f[3].color[0], f[3].color[1], f[3].color[2]};
            doc.classes.push_back(std::move(c));
            Obj o;
            o.str("guid", guid).str("name", f[6].text).add("field1", number(double(f[1].i))).add("field2", number(double(f[2].i)));
            o.add("color", rgbBytesJson(f[3].color)).add("alpha", std::to_string(f[3].color[3]));
            o.add("color2", rgbBytesJson(f[4].color)).add("alpha2", std::to_string(f[4].color[3]));
            o.add("field5", number(double(f[5].i)));
            raw += (raw.size() > 1 ? "," : "") + o.json();
        }
        Layer layer = makeLayer("slideviewer_markers", "Markers", Rgb{0, 0, 255});
        for (const std::string_view b : blobs(svBinaryLayer("BinAnnotMarkerLayer"), kSvStore)) {
            std::string guid;
            std::map<int, SvField> f;
            try {
                std::tie(guid, f) = svRecord(b, {{1, 'i'}, {2, 'g'}});
            } catch (const ReadError& e) {
                warn(&r.issues, "feature-skipped", std::string(e.what()) + "; a marker is skipped", "/Markers");
                continue;
            }
            // The point is the bounding box's top-left.
            const double x = le32(b, 4, "a marker"), y = le32(b, 8, "a marker");
            Obj props;
            const std::string category = f.count(2) ? f[2].text : "";
            if (const auto c = categories.find(category); c != categories.end())
                props.add("classification", Obj().str("name", c->second).json());
            else if (!category.empty())
                warn(&r.issues, "unknown-class", "marker " + guid + " names category " + category + ", which isn't listed", "/Markers");
            Obj sv;
            sv.str("guid", guid).add("category", category.empty() ? "null" : quote(category));
            sv.add("field1", f.count(1) ? number(double(f[1].i)) : "null");
            props.add("slideviewer", sv.json());
            Feature feat;
            feat.id = guid;
            feat.geometry = makeGeometry(GeometryType::Point, {{{x, y}}});
            feat.properties = props.json();
            layer.features.push_back(std::move(feat));
        }
        if (!layer.features.empty() || !doc.classes.empty()) {
            layer.extra.push_back({"slideviewer", Obj().add("categories", raw + "]").json()});
            doc.layers.push_back(std::move(layer));
        }
    }
    numbers.report(&r.issues);
    uniqueIds(&r);
    return r;
}

ReadResult readSlideviewerFolder(const std::string& path, const ReadOptions& options) {
    namespace fs = std::filesystem;
    fs::path folder = fs::u8path(path);
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) {
        if (lower(folder.extension().u8string()) != ".mrxs")
            throw ReadError("not an MRXS slide or its data folder: " + path, "not-a-document");
        folder = folder.parent_path() / folder.stem();  // the data folder beside it, of the same name
    }
    std::map<std::string, std::string> owned;
    const auto load = [&](const std::string& name) {
        std::ifstream in(folder / fs::u8path(name), std::ios::binary);
        if (!in) throw ReadError("can't read " + (folder / fs::u8path(name)).u8string(), "missing-file");
        owned[name] = std::string(std::istreambuf_iterator<char>(in), {});
    };
    load("Slidedat.ini");
    load("Index.dat");
    for (const std::string& name : slideviewerDataFiles(owned["Slidedat.ini"], owned["Index.dat"])) load(name);
    SlideFiles files;
    for (const auto& [name, data] : owned) files[name] = data;
    return readSlideviewer(files, options);
}

ReadResult readAnnotationsFile(const std::string& path, const ReadOptions& options, Format* format) {
    namespace fs = std::filesystem;
    const fs::path p = fs::u8path(path);
    std::error_code ec;
    if (fs::is_directory(p, ec) || lower(p.extension().u8string()) == ".mrxs") {
        if (format) *format = Format::Slideviewer;
        return readSlideviewerFolder(path, options);
    }
    std::ifstream in(p, std::ios::binary);
    if (!in) throw ReadError("can't read " + path, "missing-file");
    const std::string data(std::istreambuf_iterator<char>(in), {});
    if (format) *format = detectFormat(data);
    return readAnnotations(data, options);
}

// ---- 3DHISTECH SlideMaster's XML export -------------------------------------------------------

ReadResult readSlidemaster(std::string_view xml, const ReadOptions& options) {
    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("annotation_meta_data");
    if (!root) throw ReadError("not SlideMaster XML: no <annotation_meta_data>", "not-a-document");
    ReadResult r;
    Numbers numbers;
    applySlide(&r.document, options, &r.issues);
    const pugi::xml_node dest = root.child("destination");
    Layer layer = makeLayer("slidemaster", "SlideMaster export", Rgb{0, 0, 255});
    std::vector<pugi::xml_node> annotations;
    descendants(dest, "annotation", &annotations);
    size_t n = 0;
    for (const pugi::xml_node a : annotations) {
        const std::string fid = "slidemaster_" + std::to_string(++n);
        const std::string path = "/annotation_meta_data/destination/annotation/" + std::to_string(n - 1);
        Obj props;
        if (const std::string name = a.attribute("name").value(); !name.empty()) props.str("name", name);
        const std::string bgr = a.attribute("color_bgr").as_string("0000FF");
        Rgb color{255, 0, 0};
        if (!hexColor("#" + bgr.substr(bgr.size() >= 6 ? 4 : 0, 2) + bgr.substr(bgr.size() >= 6 ? 2 : 0, 2) + bgr.substr(0, 2), &color))
            warn(&r.issues, "bad-color", fid + " has an unreadable color_bgr " + bgr + "; red used", path);
        props.add("color", rgbJson(color));
        const std::string kind = a.attribute("type").value();
        Feature f;
        f.id = fid;
        if (kind == "polygon") {
            std::vector<pugi::xml_node> nodes;
            descendants(a, "p", &nodes);
            geometry::Ring points;
            for (const pugi::xml_node p : nodes) {
                bool okx = false, oky = false;
                const double px = numbers(p.attribute("x").value(), &okx), py = numbers(p.attribute("y").value(), &oky);
                if (okx && oky) points.push_back({px, py});
            }
            points = closedRing(points);
            if (points.size() < 4) {
                warn(&r.issues, "feature-skipped", fid + " has fewer than three points; skipped", path);
                continue;
            }
            f.geometry = makeGeometry(GeometryType::Polygon, {points});
        } else if (kind == "circle") {
            bool okx = false, oky = false, okr = false;
            const double cx = numbers(a.attribute("x").value(), &okx), cy = numbers(a.attribute("y").value(), &oky);
            const double radius = numbers(a.attribute("r").value(), &okr);
            if (!okx || !oky || !okr || radius <= 0) {
                warn(&r.issues, "feature-skipped", fid + " is a circle without its center or radius; skipped", path);
                continue;
            }
            props.add("radius", number(radius));
            f.geometry = makeGeometry(GeometryType::Polygon, {ellipseRing(cx, cy, radius, radius)});
        } else {
            warn(&r.issues, "unknown-type", fid + " has unknown type " + kind + "; skipped", path);
            continue;
        }
        f.properties = props.json();
        layer.features.push_back(std::move(f));
    }
    // The export's regions of interest: the source's (with its zoom level) and the destination's.
    const auto merged = [](std::initializer_list<pugi::xml_node> nodes, const char* first, const char* firstValue) {
        std::vector<std::pair<std::string, std::string>> kv;
        if (first) kv.push_back({first, firstValue ? quote(firstValue) : "null"});
        for (const pugi::xml_node n : nodes)
            for (const pugi::xml_attribute& at : n.attributes()) {
                auto it = std::find_if(kv.begin(), kv.end(), [&](const auto& e) { return e.first == at.name(); });
                if (it == kv.end()) kv.push_back({at.name(), quote(at.value())});
                else it->second = quote(at.value());
            }
        Obj o;
        for (const auto& [k, v] : kv) o.add(k, v);
        return o.json();
    };
    const pugi::xml_node source = root.child("source");
    const pugi::xml_attribute zoom = source.attribute("zoom_level");
    Obj sm;
    sm.add("source", merged({source.child("region_of_interest")}, "zoom_level", zoom ? zoom.value() : nullptr));
    sm.add("destination", merged({dest, dest.child("region_of_interest")}, nullptr, nullptr));
    layer.extra.push_back({"slidemaster", sm.json()});
    r.document.layers.push_back(std::move(layer));
    numbers.report(&r.issues);
    uniqueIds(&r);
    return r;
}

// ---- shared with the writers (internal.hpp) -------------------------------------------------

namespace detail {

geometry::Ring ellipseRing(double cx, double cy, double rx, double ry) {
    return wsiannotations::ellipseRing(cx, cy, rx, ry);
}
geometry::Ring rotated(geometry::Ring r, double cx, double cy, double rotation) {
    return wsiannotations::rotated(std::move(r), cx, cy, rotation);
}
bool dsaColor(const std::string& s, Rgb* rgb, double* alpha) { return wsiannotations::dsaColor(s, rgb, alpha); }

}  // namespace detail

}  // namespace wsiannotations
