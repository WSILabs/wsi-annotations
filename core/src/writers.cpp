// Aperio and NDPA writers (formats.md, "Writing"). What the readers kept under "aperio" /
// "ndpa" is restored, so a vendor file read and written back is the same file in substance;
// what a format can't hold is reported as a Drop.
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <map>
#include <random>
#include <memory>
#include <optional>
#include <set>
#include <locale>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

#include "pugixml.hpp"
#include "wsiannotations/formats.hpp"
#include "dicom.hpp"
#include "internal.hpp"
#include "wsiannotations/json.hpp"
#include "yyjson.h"

namespace wsiannotations {

namespace {

// ---- JSON access to properties and format extras ---------------------------------------

struct Json {
    std::shared_ptr<yyjson_doc> doc;
    yyjson_val* root = nullptr;
    explicit Json(const std::string& text) {
        doc.reset(yyjson_read(text.data(), text.size(), 0), yyjson_doc_free);
        root = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
    }
    yyjson_val* get(const char* key) const { return yyjson_is_obj(root) ? yyjson_obj_get(root, key) : nullptr; }
};

std::string str(yyjson_val* v) { return yyjson_is_str(v) ? std::string(yyjson_get_str(v), yyjson_get_len(v)) : ""; }

const Extra* extraOf(const std::vector<Extra>& ex, const char* key) {
    for (const Extra& e : ex)
        if (e.key == key) return &e;
    return nullptr;
}

// Shortest round-trip text for a coordinate, as a plain decimal (no exponent).
std::string num(double v) { return detail::plainDecimal(v); }

std::string fixed(double v, int digits) {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o.setf(std::ios::fixed);
    o.precision(digits);
    o << v;
    return o.str();
}

// Copies a {"name": "value"} object onto an element's attributes, in order.
void restoreAttributes(pugi::xml_node n, yyjson_val* attrs) {
    if (!yyjson_is_obj(attrs)) return;
    size_t i, max;
    yyjson_val *k, *v;
    yyjson_obj_foreach(attrs, i, max, k, v) n.append_attribute(yyjson_get_str(k)) = str(v).c_str();
}

// A viewer's full attribute set, in its order: the kept value where there is one, else the
// default; then any other kept attributes.
void orderedAttributes(pugi::xml_node n, const std::vector<std::pair<const char*, std::string>>& defaults,
                       yyjson_val* kept) {
    for (const auto& [k, v] : defaults) {
        yyjson_val* was = yyjson_is_obj(kept) ? yyjson_obj_get(kept, k) : nullptr;
        n.append_attribute(k) = (yyjson_is_str(was) ? str(was) : v).c_str();
    }
    if (!yyjson_is_obj(kept)) return;
    size_t i, max;
    yyjson_val *k, *v;
    yyjson_obj_foreach(kept, i, max, k, v) {
        const char* name = yyjson_get_str(k);
        if (!n.attribute(name)) n.append_attribute(name) = str(v).c_str();
    }
}

void setAttribute(pugi::xml_node n, const char* name, const std::string& value) {
    pugi::xml_attribute a = n.attribute(name);
    if (!a) a = n.append_attribute(name);
    a = value.c_str();
}

// Leaf children a reader kept (tag: text, or tag: [texts]), except the keys named.
void restoreScalars(pugi::xml_node n, yyjson_val* obj, std::initializer_list<const char*> skip) {
    if (!yyjson_is_obj(obj)) return;
    size_t i, max;
    yyjson_val *k, *v;
    yyjson_obj_foreach(obj, i, max, k, v) {
        const std::string key = yyjson_get_str(k);
        bool skipped = false;
        for (const char* s : skip) skipped = skipped || key == s;
        if (skipped) continue;
        if (yyjson_is_str(v)) {
            n.append_child(key.c_str()).text() = str(v).c_str();
        } else if (yyjson_is_arr(v)) {
            size_t j, m;
            yyjson_val* e;
            yyjson_arr_foreach(v, j, m, e) n.append_child(key.c_str()).text() = str(e).c_str();
        }
    }
}

std::string save(const pugi::xml_document& x, bool declaration) {
    std::ostringstream o;
    x.save(o, "\t", declaration ? pugi::format_default : pugi::format_default | pugi::format_no_declaration,
           pugi::encoding_utf8);
    return o.str();
}

std::string hexColor(Rgb c) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.r, c.g, c.b);
    return buf;
}

// A feature color: "#rrggbb" (the model's form) or [r, g, b] (a document built by hand).
bool rgbOf(yyjson_val* v, Rgb* out) {
    if (yyjson_is_str(v)) {
        const std::string s = str(v);
        if (s.size() != 7 || s[0] != '#') return false;
        for (size_t i = 1; i < 7; ++i)
            if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
        const unsigned long rgb = std::strtoul(s.c_str() + 1, nullptr, 16);
        *out = {uint8_t((rgb >> 16) & 255), uint8_t((rgb >> 8) & 255), uint8_t(rgb & 255)};
        return true;
    }
    if (!yyjson_is_arr(v) || yyjson_arr_size(v) < 3) return false;
    *out = {uint8_t(yyjson_get_num(yyjson_arr_get(v, 0))), uint8_t(yyjson_get_num(yyjson_arr_get(v, 1))),
            uint8_t(yyjson_get_num(yyjson_arr_get(v, 2)))};
    return true;
}

// The listed class of this name, if any.
const Class* classNamed(const Document& doc, const std::string& name) {
    if (name.empty()) return nullptr;
    for (const Class& c : doc.classes)
        if (c.name == name) return &c;
    return nullptr;
}

// The listed class a feature's classification names, if any.
const Class* classOf(const Document& doc, const Json& props) {
    yyjson_val* cls = props.get("classification");
    return classNamed(doc, str(yyjson_is_obj(cls) ? yyjson_obj_get(cls, "name") : nullptr));
}

// Where a feature's color comes from (model.md, "Colors"): its own, else its listed class's,
// else its layer's.
enum class ColorFrom { Own, Class, Layer };
struct FeatureColor {
    Rgb rgb;
    ColorFrom from;
};
FeatureColor featureColor(const Document& doc, const Layer& l, const Json& props) {
    if (Rgb own; rgbOf(props.get("color"), &own)) return {own, ColorFrom::Own};
    if (const Class* k = classOf(doc, props); k && k->color) return {*k->color, ColorFrom::Class};
    return {l.color, ColorFrom::Layer};
}

// openscope-qt's ellipse ring is scaled so its area is the ellipse's: its box is this much
// larger than the ellipse's.
double ellipseScale() {
    const double pi = 3.14159265358979323846, n = 128;
    return std::sqrt(2 * pi / (n * std::sin(2 * pi / n)));
}

geometry::Ring openRing(geometry::Ring r) {
    if (r.size() > 1 && r.front() == r.back()) r.pop_back();
    return r;
}

double openLength(const geometry::Ring& r) {
    double l = 0;
    for (size_t i = 1; i < r.size(); ++i) l += std::hypot(r[i].x - r[i - 1].x, r[i].y - r[i - 1].y);
    return l;
}

// Properties every writer understands; the rest are reported when a format can't hold them
// (a description only where the format has one: Aperio, NDPA, the GeoJSONs).
// The rings a feature's "unclosed" hint names (model.md, "Shape hints"): numbered in order,
// each part's outer ring and then its holes.
std::set<size_t> unclosedRings(const Json& props) {
    std::set<size_t> out;
    yyjson_val* list = props.get("unclosed");
    size_t i, m;
    yyjson_val* e;
    if (yyjson_is_arr(list))
        yyjson_arr_foreach(list, i, m, e) if (yyjson_is_uint(e) || (yyjson_is_sint(e) && yyjson_get_sint(e) >= 0))
            out.insert(size_t(yyjson_get_uint(e)));
    return out;
}

bool known(const std::string& key, std::initializer_list<const char*> more) {
    for (const char* k : {"name", "classification", "color", "type", "arrowhead", "shape", "radius", "unclosed"})
        if (key == k) return true;
    for (const char* k : more)
        if (key == k) return true;
    return false;
}

// The formats' own blocks (formats.hpp): each kept for writing that format again.
bool vendorKey(const std::string& k) {
    for (const char* v : {"aperio", "ndpa", "halo", "asap", "histomicstk", "bioimagene", "dicom"})
        if (k == v) return true;
    return false;
}

// Another format's blocks can't go into this one; reported once per format, not per feature.
template <class Drop>
void foreignBlocks(const Document& doc, const char* own, Drop&& drop) {
    std::map<std::string, std::pair<int, int>> n;  // key -> (layers and the document, features)
    for (const Extra& e : doc.extra)
        if (vendorKey(e.key) && e.key != own) n[e.key].first++;
    for (const Layer& l : doc.layers) {
        for (const Extra& e : l.extra)
            if (vendorKey(e.key) && e.key != own) n[e.key].first++;
        for (const Feature& f : l.features) {
            const Json props(f.properties);
            if (!yyjson_is_obj(props.root)) continue;
            size_t i, max;
            yyjson_val *k, *v;
            yyjson_obj_foreach(props.root, i, max, k, v) {
                const std::string key = yyjson_get_str(k);
                if (vendorKey(key) && key != own) n[key].second++;
            }
        }
    }
    for (const auto& [key, c] : n)
        drop("document", "format properties",
             key + "'s own attributes (on " + std::to_string(c.second) + " features, " + std::to_string(c.first) +
                 " layers or the document), kept for writing " + key + " again");
}

// A layer's provenance (model.md, "Provenance"), where the format has no place for it.
template <class Drop>
void provenanceDropped(const Document& doc, const std::string& format, Drop&& drop) {
    for (const Layer& l : doc.layers)
        if (l.provenance) drop(l.id, "provenance", format + " has no place for who or what made a layer");
}

std::vector<std::string> otherProperties(const Json& props, std::initializer_list<const char*> more) {
    std::vector<std::string> out;
    if (!yyjson_is_obj(props.root)) return out;
    size_t i, max;
    yyjson_val *k, *v;
    yyjson_obj_foreach(props.root, i, max, k, v) {
        const std::string key = yyjson_get_str(k);
        if (!known(key, more) && !vendorKey(key)) out.push_back(key);
    }
    return out;
}

std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& e : v) s += (s.empty() ? "" : ", ") + e;
    return s;
}

}  // namespace

// ---- Aperio ---------------------------------------------------------------------------------

// For formats with neither holes nor exclusions (ASAP, NDPA): a copy of the document in which
// each hole is a polygon of its own, right after its feature, with the feature's name (marked
// "(hole)"), color and class, so the viewer draws every outline; or, with skipNegative, holes
// and features marked negative are left out. Each reported. Nothing to change: no copy.
static std::optional<Document> negativesAsPolygons(const Document& doc, bool skipNegative, const std::string& format,
                                                   std::vector<Drop>& drops) {
    // A hole's properties: the feature's name, color and class (nothing else applies to it).
    auto holeProperties = [](const std::string& properties) {
        const Json props(properties);
        std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> m(yyjson_mut_doc_new(nullptr), yyjson_mut_doc_free);
        yyjson_mut_val* obj = yyjson_mut_obj(m.get());
        yyjson_mut_doc_set_root(m.get(), obj);
        if (const std::string name = str(props.get("name")); !name.empty())
            yyjson_mut_obj_add_strcpy(m.get(), obj, "name", (name + " (hole)").c_str());
        for (const char* key : {"color", "classification"})
            if (yyjson_val* v = props.get(key)) yyjson_mut_obj_add_val(m.get(), obj, key, yyjson_val_mut_copy(m.get(), v));
        size_t len = 0;
        char* s = yyjson_mut_write(m.get(), 0, &len);
        if (!s) throw std::runtime_error("writing properties failed");
        std::string out(s, len);
        std::free(s);
        return out;
    };
    std::optional<Document> out;
    for (size_t li = 0; li < doc.layers.size(); ++li) {
        bool changed = false;
        std::vector<Feature> features;
        for (const Feature& f : doc.layers[li].features) {
            if (skipNegative && f.properties.find("\"negative\"") != std::string::npos &&
                yyjson_is_true(Json(f.properties).get("negative"))) {
                drops.push_back({f.id, "negative", format + " has no exclusion regions: left out (negative polygons skipped)"});
                changed = true;
                continue;
            }
            size_t holes = 0;
            if (f.geometry.type == GeometryType::Polygon || f.geometry.type == GeometryType::MultiPolygon)
                for (const auto& p : f.geometry.parts) holes += p.size() - 1;
            if (!holes) {
                features.push_back(f);
                continue;
            }
            changed = true;
            Feature outer = f;
            for (auto& p : outer.geometry.parts) p.resize(1);
            features.push_back(std::move(outer));
            const std::string n = std::to_string(holes) + (holes == 1 ? " hole" : " holes");
            if (skipNegative) {
                drops.push_back({f.id, "holes", format + " has no holes: " + n + " left out (negative polygons skipped)"});
                continue;
            }
            drops.push_back({f.id, "holes", format + " has no holes: " + n + " written as polygons of their own"});
            const std::string props = holeProperties(f.properties);
            size_t k = 0;
            for (const auto& p : f.geometry.parts)
                for (size_t h = 1; h < p.size(); ++h) {
                    Feature g;
                    g.id = "hole_" + f.id + "_" + std::to_string(++k);
                    g.geometry.type = GeometryType::Polygon;
                    g.geometry.parts = {{p[h]}};
                    g.properties = props;
                    features.push_back(std::move(g));
                }
        }
        if (changed) {
            if (!out) out = doc;
            out->layers[li].features = std::move(features);
        }
    }
    return out;
}

// For formats whose arrows have one head, at a fixed end (Aperio, NDPA, HistomicsTK): a copy
// of the document with every arrow's head at its last position, its arrowhead key gone. A head
// at the start reverses the line (the same picture); heads at both ends keep the end one, and
// the other is reported. Nothing to change: no copy.
static std::optional<Document> headsAtEnd(const Document& doc, std::vector<Drop>& drops) {
    std::optional<Document> out;
    for (size_t li = 0; li < doc.layers.size(); ++li)
        for (size_t fi = 0; fi < doc.layers[li].features.size(); ++fi) {
            const Feature& f = doc.layers[li].features[fi];
            if (f.properties.find("\"arrowhead\"") == std::string::npos) continue;
            std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> d(
                yyjson_read(f.properties.data(), f.properties.size(), 0), yyjson_doc_free);
            yyjson_val* root = d ? yyjson_doc_get_root(d.get()) : nullptr;
            yyjson_val* head = yyjson_is_obj(root) ? yyjson_obj_get(root, "arrowhead") : nullptr;
            if (!head || str(yyjson_obj_get(root, "type")) != "arrow") continue;
            if (!out) out = doc;
            Feature& g = out->layers[li].features[fi];
            const std::string h = str(head);
            if (h == "start" && (g.geometry.type == GeometryType::LineString ||
                                 g.geometry.type == GeometryType::MultiLineString)) {
                for (auto& part : g.geometry.parts)
                    for (auto& line : part) std::reverse(line.begin(), line.end());
            } else if (h == "both") {
                drops.push_back({f.id, "arrowhead", "one head per arrow: the one at the end is written"});
            }
            std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> m(yyjson_doc_mut_copy(d.get(), nullptr),
                                                                       yyjson_mut_doc_free);
            yyjson_mut_obj_remove_key(yyjson_mut_doc_get_root(m.get()), "arrowhead");
            size_t len = 0;
            char* s = yyjson_mut_write(m.get(), 0, &len);
            if (!s) throw std::runtime_error("writing properties failed");
            g.properties.assign(s, len);
            std::free(s);
        }
    return out;
}

FormatWriteResult writeAperio(const Document& input) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    const std::optional<Document> heads = headsAtEnd(input, out.drops);
    const Document& doc = heads ? *heads : input;
    pugi::xml_document x;
    pugi::xml_node root = x.append_child("Annotations");
    const Extra* docAperio = extraOf(doc.extra, "aperio");
    if (docAperio) restoreAttributes(root, Json(docAperio->json).get("attributes"));
    const double mpp = doc.slide && doc.slide->mppX ? *doc.slide->mppX : 0;
    if (mpp > 0) setAttribute(root, "MicronsPerPixel", fixed(mpp, 6));

    if (!doc.classes.empty()) drop("document", "classes", "Aperio has no class list; each feature's class is a region attribute");
    provenanceDropped(doc, "Aperio", drop);
    foreignBlocks(doc, "aperio", drop);
    for (const Extra& e : doc.extra)
        if (!vendorKey(e.key)) drop("document", "properties", "document key " + e.key);

    std::set<std::string> layerIds;
    int nextLayer = 1;
    for (const Layer& l : doc.layers) {
        // Ids: ours were "aperio_<Id>"; otherwise the next free number.
        std::string id = l.id.rfind("aperio_", 0) == 0 ? l.id.substr(7) : "";
        if (id.empty() || layerIds.count(id) || id.find_first_not_of("0123456789") != std::string::npos) {
            while (layerIds.count(std::to_string(nextLayer))) ++nextLayer;
            id = std::to_string(nextLayer);
        }
        layerIds.insert(id);
        const Extra* la = extraOf(l.extra, "aperio");
        const Json aperio(la ? la->json : "{}");

        pugi::xml_node a = root.append_child("Annotation");
        {
            // A layer of only points is a counter layer (Type 9), as ImageScope makes them.
            bool allPoints = !l.features.empty();
            for (const Feature& f : l.features)
                allPoints = allPoints && (f.geometry.type == GeometryType::Point || f.geometry.type == GeometryType::MultiPoint);
            orderedAttributes(a,
                              {{"Id", id}, {"Name", ""}, {"ReadOnly", "0"}, {"NameReadOnly", "0"}, {"LineColorReadOnly", "0"},
                               {"Incremental", "0"}, {"Type", allPoints ? "9" : "4"}, {"LineColor", ""}, {"Visible", "1"},
                               {"Selected", "0"}, {"MarkupImagePath", ""}, {"MacroName", ""}},
                              aperio.get("attributes"));
        }
        setAttribute(a, "Id", id);
        // The reader names an unnamed layer "Layer <Id>"; keep it unnamed.
        setAttribute(a, "Name", l.name == "Layer " + id ? std::string(a.attribute("Name").value()) : l.name);
        setAttribute(a, "LineColor", std::to_string(l.color.r | (l.color.g << 8) | (l.color.b << 16)));
        setAttribute(a, "Visible", l.visible ? "1" : "0");
        setAttribute(a, "ReadOnly", l.locked ? "1" : "0");
        if (l.fillOpacity != 0 || l.strokeWidth != 2 || l.opacity != 1 || l.type != "canvas")
            drop(l.id, "layer style", "fillOpacity, strokeWidth, opacity and type aren't in Aperio");
        for (const Extra& e : l.extra)
            if (!vendorKey(e.key)) drop(l.id, "properties", "layer key " + e.key);

        // ImageScope's order: InputAnnotationId (when it has one), Attributes, Regions, Plots.
        restoreScalars(a, aperio.root, {"attributes", "Attributes", "RegionAttributeHeaders"});
        pugi::xml_node attrs = a.append_child("Attributes");
        if (yyjson_val* list = aperio.get("Attributes"); yyjson_is_arr(list)) {
            size_t i, m;
            yyjson_val* e;
            yyjson_arr_foreach(list, i, m, e) restoreAttributes(attrs.append_child("Attribute"), e);
        }

        pugi::xml_node regions = a.append_child("Regions");
        // Columns: the layer's own, plus Class and Color when a feature needs them.
        std::map<std::string, std::string> columnId;  // name -> id
        int maxColumn = 0;
        pugi::xml_node headers = regions.append_child("RegionAttributeHeaders");
        if (yyjson_val* list = aperio.get("RegionAttributeHeaders"); !yyjson_is_arr(list)) {
            // ImageScope's own, on every layer it writes.
            for (const auto& [hid, name] : std::vector<std::pair<const char*, const char*>>{
                     {"9999", "Region"}, {"9997", "Length"}, {"9996", "Area"}, {"9998", "Text"}, {"1", "Description"}}) {
                pugi::xml_node h = headers.append_child("AttributeHeader");
                h.append_attribute("Id") = hid;
                h.append_attribute("Name") = name;
                h.append_attribute("ColumnWidth") = "-1";
                columnId[name] = hid;
            }
            maxColumn = 1;
        } else {
            size_t i, m;
            yyjson_val* e;
            yyjson_arr_foreach(list, i, m, e) {
                restoreAttributes(headers.append_child("AttributeHeader"), e);
                const std::string hid = str(yyjson_obj_get(e, "Id"));
                columnId[str(yyjson_obj_get(e, "Name"))] = hid;
                int n = 0;
                std::from_chars(hid.data(), hid.data() + hid.size(), n);
                if (n < 9000) maxColumn = std::max(maxColumn, n);
            }
        }
        auto column = [&](const std::string& name) {
            if (auto it = columnId.find(name); it != columnId.end()) return it->second;
            const std::string hid = std::to_string(++maxColumn);
            pugi::xml_node h = headers.append_child("AttributeHeader");
            h.append_attribute("Id") = hid.c_str();
            h.append_attribute("Name") = name.c_str();
            h.append_attribute("ColumnWidth") = "-1";
            columnId[name] = hid;
            return hid;
        };

        std::set<std::string> regionIds;
        int nextRegion = 1, display = 0;
        auto regionId = [&](const std::string& want) {
            if (!want.empty() && !regionIds.count(want) && want.find_first_not_of("0123456789") == std::string::npos) {
                regionIds.insert(want);
                return want;
            }
            while (regionIds.count(std::to_string(nextRegion))) ++nextRegion;
            regionIds.insert(std::to_string(nextRegion));
            return std::to_string(nextRegion);
        };

        // One <Region>: attributes restored from what the reader kept, then ours over them.
        auto region = [&](yyjson_val* kept, const std::string& want, const std::string& type, const std::string& text,
                          bool negative, const geometry::Ring& vertices, double length, double area,
                          const std::vector<std::pair<std::string, std::string>>& extraAttributes) {
            pugi::xml_node r = regions.append_child("Region");
            yyjson_val* keptAttrs = yyjson_is_obj(kept) ? yyjson_obj_get(kept, "attributes") : nullptr;
            ++display;
            orderedAttributes(r,
                              {{"Id", ""}, {"Type", ""}, {"Zoom", "1"}, {"Selected", "0"}, {"ImageLocation", ""},
                               {"ImageFocus", "-1"}, {"Length", ""}, {"Area", ""}, {"LengthMicrons", ""}, {"AreaMicrons", ""},
                               {"Text", ""}, {"NegativeROA", "0"}, {"InputRegionId", "0"}, {"Analyze", "1"},
                               {"DisplayId", std::to_string(display)}},
                              keptAttrs);
            setAttribute(r, "Id", regionId(keptAttrs ? str(yyjson_obj_get(keptAttrs, "Id")) : want));
            setAttribute(r, "Type", type);
            setAttribute(r, "Text", text);
            setAttribute(r, "NegativeROA", negative ? "1" : "0");
            setAttribute(r, "Length", fixed(length, 1));
            setAttribute(r, "Area", fixed(area, 1));
            setAttribute(r, "LengthMicrons", fixed(length * mpp, 1));
            setAttribute(r, "AreaMicrons", fixed(area * mpp * mpp, 1));
            pugi::xml_node ra = r.append_child("Attributes");
            const std::set<std::string> ours{columnId.count("Class") ? columnId["Class"] : "",
                                             columnId.count("Color") ? columnId["Color"] : ""};
            if (yyjson_val* list = yyjson_is_obj(kept) ? yyjson_obj_get(kept, "Attributes") : nullptr; yyjson_is_arr(list)) {
                size_t i, m;
                yyjson_val* e;
                yyjson_arr_foreach(list, i, m, e) {
                    const std::string name = str(yyjson_obj_get(e, "Name"));
                    bool replaced = false;
                    for (const auto& [col, value] : extraAttributes) replaced = replaced || column(col) == name;
                    if (!replaced) restoreAttributes(ra.append_child("Attribute"), e);
                }
            }
            for (const auto& [col, value] : extraAttributes) {
                pugi::xml_node at = ra.append_child("Attribute");
                at.append_attribute("Name") = column(col).c_str();
                at.append_attribute("Id") = "0";
                at.append_attribute("Value") = value.c_str();
            }
            pugi::xml_node vs = r.append_child("Vertices");
            for (const geometry::Point& p : vertices) {
                pugi::xml_node v = vs.append_child("Vertex");
                v.append_attribute("X") = num(p.x).c_str();
                v.append_attribute("Y") = num(p.y).c_str();
                v.append_attribute("Z") = "0";
            }
        };

        for (const Feature& f : l.features) {
            const Json props(f.properties);
            yyjson_val* kept = props.get("aperio");
            const std::string name = str(props.get("name"));
            const std::string type = str(props.get("type"));
            const std::string hint = str(props.get("shape"));
            const bool circle = yyjson_is_num(props.get("radius"));
            std::vector<std::pair<std::string, std::string>> extra;
            if (const std::string d = str(props.get("description")); !d.empty()) extra.push_back({"Description", d});
            if (yyjson_val* c = props.get("classification"); yyjson_is_obj(c) && !str(yyjson_obj_get(c, "name")).empty())
                extra.push_back({"Class", str(yyjson_obj_get(c, "name"))});
            // ImageScope draws the layer's color; a feature's own or class color goes in the Color
            // column, where readers find it.
            if (const FeatureColor c = featureColor(doc, l, props); c.from != ColorFrom::Layer)
                extra.push_back({"Color", hexColor(c.rgb)});
            if (const auto others = otherProperties(props, {"aperio", "negative", "description"}); !others.empty())
                drop(f.id, "properties", "not in Aperio: " + joined(others));
            for (const Extra& e : f.extra) drop(f.id, "properties", "feature key " + e.key);
            if (f.geometry.parts.size() > 1)
                drop(f.id, "multipart", std::to_string(f.geometry.parts.size()) + " parts written as separate regions");
            if (hint == "square") drop(f.id, "shape hint", "Aperio has no square: written as a rectangle");
            if (hint == "spline") drop(f.id, "shape hint", "Aperio has no spline: written as the polygon through its points");
            if (circle) drop(f.id, "shape hint", "Aperio has no circle: written as an ellipse, read back with the ellipse hint");
            const std::set<size_t> unclosed = unclosedRings(props);

            const std::string want = f.id.rfind("aperio_", 0) == 0 ? f.id.substr(f.id.rfind('_') + 1) : "";
            yyjson_val* keptAttrs = yyjson_is_obj(kept) ? yyjson_obj_get(kept, "attributes") : nullptr;
            const std::string keptType = str(yyjson_is_obj(keptAttrs) ? yyjson_obj_get(keptAttrs, "Type") : nullptr);
            // An exclusion: a negative region (NegativeROA), for areas and freehand lines.
            const bool negative = yyjson_is_true(props.get("negative"));
            const bool lineMark = (f.geometry.type == GeometryType::LineString || f.geometry.type == GeometryType::MultiLineString) &&
                                  (type == "arrow" || type == "measure");
            if (negative && (f.geometry.type == GeometryType::Point || f.geometry.type == GeometryType::MultiPoint || lineMark))
                drop(f.id, "negative", "Aperio's negative regions are areas: written as an ordinary " +
                                           std::string(lineMark ? type : "point"));
            switch (f.geometry.type) {
            case GeometryType::Point:
            case GeometryType::MultiPoint:
                for (const auto& part : f.geometry.parts) region(kept, want, "5", name, false, {part[0][0]}, 0, 0, extra);
                break;
            case GeometryType::LineString:
            case GeometryType::MultiLineString:
                for (const auto& part : f.geometry.parts) {
                    const geometry::Ring& line = part[0];
                    if (line.size() == 2 && type == "arrow") {
                        region(kept, want, "3", name, false, {line[1], line[0]}, openLength(line), 0, extra);
                    } else if (line.size() == 2 && type == "measure") {
                        region(kept, want, "4", name, false, line, openLength(line), 0, extra);
                    } else {
                        if (line.size() > 2)
                            drop(f.id, "open line", "Aperio freehand regions are closed: a line of " +
                                                        std::to_string(line.size()) + " points reads back as a polygon");
                        region(kept, want, "0", name, negative, line, openLength(line), 0, extra);
                    }
                }
                break;
            default: {
                yyjson_val* holes = yyjson_is_obj(kept) ? yyjson_obj_get(kept, "holes") : nullptr;
                size_t holeIndex = 0, ringBase = 0;
                for (const auto& part : f.geometry.parts) {
                    // ImageScope draws a freehand region's vertices as listed, without joining the last to
                    // the first: a ring drawn closed repeats its first vertex, one drawn open (the
                    // unclosed hint) doesn't.
                    auto drawn = [&](const geometry::Ring& ring, size_t number) {
                        geometry::Ring r = ring;
                        if (!unclosed.count(number)) r.push_back(ring.front());
                        return r;
                    };
                    const geometry::Ring outer = openRing(part[0]);
                    const double area = std::abs(geometry::ringArea(outer));
                    if ((hint == "ellipse" || circle) && outer.size() >= 3) {
                        // Type 2, two corners of the ellipse's box.
                        geometry::Bounds b = geometry::bounds(geometry::Shape{{}, {}, {{outer}}});
                        const double k = ellipseScale(), cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2;
                        const double rx = (b.x1 - b.x0) / 2 / k, ry = (b.y1 - b.y0) / 2 / k;
                        const double pi = 3.14159265358979323846;
                        const double perimeter = pi * (3 * (rx + ry) - std::sqrt((3 * rx + ry) * (rx + 3 * ry)));
                        region(kept, want, "2", name, negative, {{cx - rx, cy - ry}, {cx + rx, cy + ry}}, perimeter, pi * rx * ry, extra);
                    } else {
                        const bool rect = outer.size() == 4 && [&] {
                            for (size_t i = 0; i < 4; ++i) {
                                const auto& p = outer[i];
                                const auto& q = outer[(i + 1) % 4];
                                if (p.x != q.x && p.y != q.y) return false;
                            }
                            return true;
                        }();
                        // The type it was read with, when that still fits; else rectangle or freehand. A
                        // rectangle (which ImageScope closes itself) is never drawn open.
                        const bool open = unclosed.count(ringBase) > 0;
                        const std::string t =
                            keptType == "0" || (keptType == "1" && rect && !open) ? keptType : rect && !open ? "1" : "0";
                        geometry::Ring closedOuter = outer;
                        closedOuter.push_back(outer.front());
                        if (t == "1")
                            region(kept, want, t, name, negative, outer, openLength(closedOuter), area, extra);
                        else
                            region(kept, want, t, name, negative, drawn(outer, ringBase), openLength(drawn(outer, ringBase)),
                                   area, extra);
                    }
                    // Holes as negative regions, with what the reader kept of each.
                    for (size_t h = 1; h < part.size(); ++h, ++holeIndex) {
                        yyjson_val* hk = yyjson_is_arr(holes) ? yyjson_arr_get(holes, holeIndex) : nullptr;
                        const geometry::Ring ring = openRing(part[h]);
                        const std::string holeName = yyjson_is_obj(hk) ? str(yyjson_obj_get(hk, "name")) : "";
                        if (yyjson_is_obj(hk) && str(yyjson_obj_get(hk, "shape")) == "ellipse") {
                            geometry::Bounds b = geometry::bounds(geometry::Shape{{}, {}, {{ring}}});
                            const double k = ellipseScale(), cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2;
                            const double rx = (b.x1 - b.x0) / 2 / k, ry = (b.y1 - b.y0) / 2 / k, pi = 3.14159265358979323846;
                            region(hk, "", "2", holeName, true, {{cx - rx, cy - ry}, {cx + rx, cy + ry}},
                                   pi * (3 * (rx + ry) - std::sqrt((3 * rx + ry) * (rx + 3 * ry))), pi * rx * ry, {});
                        } else {
                            const geometry::Ring r = drawn(ring, ringBase + h);
                            region(hk, "", "0", holeName, true, r, openLength(r), std::abs(geometry::ringArea(ring)), {});
                        }
                    }
                    ringBase += part.size();
                }
            }
            }
        }
        a.append_child("Plots");
    }
    out.text = save(x, false);
    return out;
}

// ---- NDPA ----------------------------------------------------------------------------------

FormatWriteResult writeNdpa(const Document& input, const std::optional<Slide>& slideOverride, bool skipNegative) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    const std::optional<Document> separated = negativesAsPolygons(input, skipNegative, "NDPA", out.drops);
    const Document& unholed = separated ? *separated : input;
    const std::optional<Document> heads = headsAtEnd(unholed, out.drops);
    const Document& doc = heads ? *heads : unholed;
    const Slide s = slideOverride ? *slideOverride : doc.slide.value_or(Slide{});
    std::string missing;
    for (const auto& [v, name] : {std::pair{s.width, "width"}, {s.height, "height"}, {s.mppX, "mppX"}, {s.mppY, "mppY"},
                                  {s.offsetXnm, "offsetXnm"}, {s.offsetYnm, "offsetYnm"}})
        if (!v) missing += (missing.empty() ? "" : ", ") + std::string(name);
    if (!missing.empty())
        throw ReadError("NDPA is in nm from the slide's center, so writing it needs the slide's geometry; missing " + missing,
                        "needs-slide");
    const double w = *s.width, h = *s.height, nx = *s.mppX * 1000, ny = *s.mppY * 1000, ox = *s.offsetXnm, oy = *s.offsetYnm;
    auto nm = [&](const geometry::Point& p) {
        return std::pair<std::string, std::string>{std::to_string(std::llround((p.x - w / 2) * nx + ox)),
                                                    std::to_string(std::llround((p.y - h / 2) * ny + oy))};
    };

    foreignBlocks(doc, "ndpa", drop);
    if (!doc.classes.empty()) drop("document", "classes", "NDPA has no classes");
    provenanceDropped(doc, "NDPA", drop);
    if (doc.layers.size() > 1) drop("document", "layers", "NDPA has no layers: " + std::to_string(doc.layers.size()) + " merged");
    for (const Extra& e : doc.extra)
        if (!vendorKey(e.key)) drop("document", "properties", "document key " + e.key);

    pugi::xml_document x;
    pugi::xml_node root = x.append_child("annotations");
    std::set<std::string> ids;
    int nextId = 1;
    for (const Layer& l : doc.layers) {
        for (const Extra& e : l.extra)
            if (!vendorKey(e.key)) drop(l.id, "properties", "layer key " + e.key);
        for (const Feature& f : l.features) {
            const Json props(f.properties);
            yyjson_val* kept = props.get("ndpa");
            yyjson_val* keptAnn = yyjson_is_obj(kept) ? yyjson_obj_get(kept, "annotation") : nullptr;
            const std::string type = str(props.get("type"));
            const std::string hint = str(props.get("shape"));
            const bool circle = yyjson_is_num(props.get("radius"));
            const Rgb color = featureColor(doc, l, props).rgb;
            if (const auto others = otherProperties(props, {"ndpa", "negative", "description"}); !others.empty())
                drop(f.id, "properties", "not in NDPA: " + joined(others));
            if (!unclosedRings(props).empty())
                drop(f.id, "shape hint", "NDPA has no area drawn open: written closed");
            if (yyjson_is_true(props.get("negative")))
                drop(f.id, "negative", "NDPA has no exclusion regions: written as an ordinary one");
            if (yyjson_val* c = props.get("classification"); yyjson_is_obj(c)) drop(f.id, "classification", "NDPA has no classes");
            if (f.geometry.parts.size() > 1)
                drop(f.id, "multipart", std::to_string(f.geometry.parts.size()) + " parts written as separate annotations");

            for (size_t pi = 0; pi < f.geometry.parts.size(); ++pi) {
                const auto& part = f.geometry.parts[pi];
                pugi::xml_node vs = root.append_child("ndpviewstate");
                std::string id = f.id.rfind("ndpa_", 0) == 0 && pi == 0 ? f.id.substr(5) : "";
                if (id.empty() || ids.count(id)) {
                    while (ids.count(std::to_string(nextId))) ++nextId;
                    id = std::to_string(nextId);
                }
                ids.insert(id);
                restoreAttributes(vs, yyjson_is_obj(kept) ? yyjson_obj_get(kept, "attributes") : nullptr);
                setAttribute(vs, "id", id);
                // The text as it was, when the reader's trimmed value is still the same.
                auto keptText = [&](const char* tag, const std::string& now) {
                    const std::string was = str(yyjson_is_obj(kept) ? yyjson_obj_get(kept, tag) : nullptr);
                    const char* space = " \t\r\n";
                    const size_t a = was.find_first_not_of(space), b = was.find_last_not_of(space);
                    const std::string trimmed = a == std::string::npos ? "" : was.substr(a, b - a + 1);
                    return trimmed == now ? was : now;
                };
                vs.append_child("title").text() = keptText("title", str(props.get("name"))).c_str();
                vs.append_child("details").text() = keptText("details", str(props.get("description"))).c_str();
                // The rest of the view state, in NDP.view's order: as the file had it, or defaults
                // (the view centered on the annotation, at lens 1); anything else it had, after.
                double bx0 = HUGE_VAL, by0 = HUGE_VAL, bx1 = -HUGE_VAL, by1 = -HUGE_VAL;
                for (const auto& ring : part)
                    for (const geometry::Point& p : ring) {
                        bx0 = std::min(bx0, p.x);
                        by0 = std::min(by0, p.y);
                        bx1 = std::max(bx1, p.x);
                        by1 = std::max(by1, p.y);
                    }
                const auto [vx, vy] = nm({(bx0 + bx1) / 2, (by0 + by1) / 2});
                for (const auto& [tag, fallback] : std::vector<std::pair<const char*, std::string>>{
                         {"coordformat", "nanometers"}, {"lens", "1.000000"}, {"x", vx}, {"y", vy}, {"z", "0"},
                         {"showtitle", "0"}, {"showhistogram", "0"}, {"showlineprofile", "0"}}) {
                    yyjson_val* k = yyjson_is_obj(kept) ? yyjson_obj_get(kept, tag) : nullptr;
                    vs.append_child(tag).text() = (yyjson_is_str(k) ? str(k) : fallback).c_str();
                }
                restoreScalars(vs, kept, {"attributes", "annotation", "title", "details", "coordformat", "lens", "x", "y",
                                          "z", "showtitle", "showhistogram", "showlineprofile"});

                // What it is in NDPA.
                enum class Kind { Pin, Ruler, Pointer, Circle, Freehand };
                const bool lines = f.geometry.type == GeometryType::LineString || f.geometry.type == GeometryType::MultiLineString;
                const geometry::Ring& path = part[0];
                Kind kind = Kind::Freehand;
                geometry::Point center{0, 0};
                double radiusNm = 0;
                if (f.geometry.type == GeometryType::Point || f.geometry.type == GeometryType::MultiPoint) {
                    kind = Kind::Pin;
                } else if (lines && path.size() == 2 && (type == "arrow" || type == "measure")) {
                    kind = type == "arrow" ? Kind::Pointer : Kind::Ruler;
                } else if (!lines && (circle || hint == "ellipse") && !path.empty()) {
                    // A circle in nm: the radius hint, or an ellipse hint whose ring is round in nm (on
                    // a slide with non-square pixels a circle is a slight ellipse in pixels, and the
                    // reader marks it so). Center and radius from the ring's box (it's area-scaled).
                    geometry::Bounds b = geometry::bounds(geometry::Shape{{}, {}, {{path}}});
                    const double k = ellipseScale();
                    const double rxn = (b.x1 - b.x0) / 2 / k * nx, ryn = (b.y1 - b.y0) / 2 / k * ny;
                    if (std::abs(rxn - ryn) <= 1e-4 * std::max(rxn, ryn)) {
                        kind = Kind::Circle;
                        center = {(b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2};
                        radiusNm = (rxn + ryn) / 2;
                    }
                }
                const geometry::Ring outline = lines ? path : openRing(path);
                // A rectangle: one the file marked (NDP.view's own, axis-aligned in nm, comes back only
                // nearly so in pixels), or four axis-aligned corners.
                const bool marked = yyjson_is_obj(keptAnn) && yyjson_obj_get(keptAnn, "specialtype");
                bool rectangle = !lines && kind == Kind::Freehand && outline.size() == 4;
                for (size_t i = 0; rectangle && !marked && i < 4; ++i) {
                    const geometry::Point& p = outline[i];
                    const geometry::Point& q = outline[(i + 1) % 4];
                    rectangle = p.x == q.x || p.y == q.y;
                }

                // Attributes: type, displayname, color, then any others the file had.
                pugi::xml_node ann = vs.append_child("annotation");
                const char* typeName = kind == Kind::Pin       ? "pin"
                                       : kind == Kind::Ruler   ? "linearmeasure"
                                       : kind == Kind::Pointer ? "pointer"
                                       : kind == Kind::Circle  ? "circle"
                                                               : "freehand";
                const char* display = kind == Kind::Pin       ? "AnnotatePin"
                                      : kind == Kind::Ruler   ? "AnnotateRuler"
                                      : kind == Kind::Pointer ? "AnnotatePointer"
                                      : kind == Kind::Circle  ? "AnnotateCircle"
                                      : lines                 ? "AnnotateFreehandLine"
                                      : rectangle             ? "AnnotateRectangle"
                                                              : "AnnotateFreehand";
                ann.append_attribute("type") = typeName;
                ann.append_attribute("displayname") = display;
                ann.append_attribute("color") = hexColor(color).c_str();
                if (yyjson_val* ka = yyjson_is_obj(keptAnn) ? yyjson_obj_get(keptAnn, "attributes") : nullptr; yyjson_is_obj(ka)) {
                    size_t i, max;
                    yyjson_val *k, *v;
                    yyjson_obj_foreach(ka, i, max, k, v) {
                        const std::string name = yyjson_get_str(k);
                        if (name != "type" && name != "displayname" && name != "color")
                            ann.append_attribute(name.c_str()) = str(v).c_str();
                    }
                }

                // Children, in NDP.view's order for each kind; kept values where the file had them.
                auto keptOr = [&](const char* tag, const std::string& fallback) {
                    yyjson_val* k = yyjson_is_obj(keptAnn) ? yyjson_obj_get(keptAnn, tag) : nullptr;
                    if (yyjson_is_arr(k)) k = yyjson_arr_get_first(k);
                    return yyjson_is_str(k) ? str(k) : fallback;
                };
                auto add = [&](const char* tag, const std::string& v) { ann.append_child(tag).text() = v.c_str(); };
                switch (kind) {
                case Kind::Pin: {
                    const auto [px, py] = nm(part[0][0]);
                    add("x", px);
                    add("y", py);
                    const std::string icon = keptOr("icon", "pinred");
                    add("icon", icon);
                    add("stricon", keptOr("stricon", "icon" + icon));
                    break;
                }
                case Kind::Ruler:
                case Kind::Pointer: {
                    const auto [x1, y1] = nm(path[0]);
                    const auto [x2, y2] = nm(path[1]);
                    add("x1", x1);
                    add("y1", y1);
                    add("x2", x2);
                    add("y2", y2);
                    break;
                }
                case Kind::Circle: {
                    const auto [cx, cy] = nm(center);
                    add("x", cx);
                    add("y", cy);
                    add("radius", std::to_string(std::llround(radiusNm)));
                    add("measuretype", keptOr("measuretype", "0"));
                    if (part.size() > 1) drop(f.id, "holes", "NDPA has no holes");
                    break;
                }
                case Kind::Freehand: {
                    if (!lines && hint == "ellipse") drop(f.id, "shape hint", "NDPA has no ellipse: written as a freehand polygon");
                    if (!lines && hint == "spline")
                        drop(f.id, "shape hint", "NDPA has no spline: written as the polygon through its points");
                    if (lines && (type == "arrow" || type == "measure"))
                        drop(f.id, "line type", "a " + type + " of " + std::to_string(path.size()) + " points is a freehand line in NDPA");
                    if (!lines && part.size() > 1) drop(f.id, "holes", "NDPA has no holes: the outer ring only");
                    add("measuretype", keptOr("measuretype", "0"));
                    add("closed", lines ? "0" : "1");
                    pugi::xml_node pl = ann.append_child("pointlist");
                    for (const geometry::Point& p : outline) {
                        const auto [px, py] = nm(p);
                        pugi::xml_node pt = pl.append_child("point");
                        pt.append_child("x").text() = px.c_str();
                        pt.append_child("y").text() = py.c_str();
                    }
                    if (rectangle) {  // NDP.view writes it twice
                        add("specialtype", "rectangle");
                        add("specialtype", "rectangle");
                    }
                    break;
                }
                }
                restoreScalars(ann, keptAnn, {"attributes", "closed", "measuretype", "icon", "stricon", "specialtype", "x", "y",
                                              "x1", "y1", "x2", "y2", "radius", "pointlist"});
            }
        }
    }
    out.text = save(x, true);
    return out;
}

// ---- ASAP ----------------------------------------------------------------------------------

FormatWriteResult writeAsap(const Document& input, bool skipNegative) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    const std::optional<Document> separated = negativesAsPolygons(input, skipNegative, "ASAP", out.drops);
    const Document& doc = separated ? *separated : input;
    foreignBlocks(doc, "asap", drop);
    if (!doc.classes.empty()) drop("document", "classes", "ASAP has no class list; its groups are the layers");
    provenanceDropped(doc, "ASAP", drop);
    for (const Extra& e : doc.extra)
        if (!vendorKey(e.key)) drop("document", "properties", "document key " + e.key);

    pugi::xml_document x;
    pugi::xml_node root = x.append_child("ASAP_Annotations");
    pugi::xml_node annotations = root.append_child("Annotations");
    pugi::xml_node groupsNode = root.append_child("AnnotationGroups");

    // Groups: one per layer but the reader's ungrouped one. Names must be unique, and not
    // "None" (ASAP's word for no group).
    std::vector<std::string> groupOf(doc.layers.size());
    std::set<std::string> names;
    for (size_t li = 0; li < doc.layers.size(); ++li) {
        const Layer& l = doc.layers[li];
        if (l.id == "asap_ungrouped") continue;
        std::string name = l.name.empty() ? "Group " + std::to_string(li + 1) : l.name;
        if (names.count(name) || name == "None") {
            std::string fresh;
            for (int n = 2; names.count(fresh = name + " (" + std::to_string(n) + ")") || fresh == "None"; ++n) {}
            drop(l.id, "layer name", "ASAP group names are unique: " + name + " written as " + fresh);
            name = fresh;
        }
        names.insert(name);
        groupOf[li] = name;
    }
    for (size_t li = 0; li < doc.layers.size(); ++li) {
        const Layer& l = doc.layers[li];
        if (l.fillOpacity != 0 || l.strokeWidth != 2 || l.opacity != 1 || l.type != "canvas" || !l.visible || l.locked)
            drop(l.id, "layer style", "fillOpacity, strokeWidth, opacity, type, visible and locked aren't in ASAP");
        for (const Extra& e : l.extra)
            if (!vendorKey(e.key)) drop(l.id, "properties", "layer key " + e.key);
        if (groupOf[li].empty()) continue;
        const Extra* la = extraOf(l.extra, "asap");
        const Json asap(la ? la->json : "{}");
        yyjson_val* kept = asap.get("attributes");
        pugi::xml_node g = groupsNode.append_child("Group");
        // The parent it had, if it's still here; a nested group keeps its own color (ASAP draws
        // with the root's, which is the layer's).
        std::string parent = str(yyjson_is_obj(kept) ? yyjson_obj_get(kept, "PartOfGroup") : nullptr);
        if (parent.empty() || !names.count(parent) || parent == groupOf[li]) parent = "None";
        std::string color = hexColor(l.color);
        if (parent != "None" && yyjson_is_obj(kept) && yyjson_is_str(yyjson_obj_get(kept, "Color")))
            color = str(yyjson_obj_get(kept, "Color"));
        else if (yyjson_is_obj(kept) && yyjson_is_str(yyjson_obj_get(kept, "Color"))) {
            Rgb was;  // the kept spelling (ASAP writes some colors in capitals) when it's the same color
            const std::string k = str(yyjson_obj_get(kept, "Color"));
            if (k.size() == 7 && k[0] == '#') {
                const unsigned long v = std::strtoul(k.c_str() + 1, nullptr, 16);
                was = Rgb{uint8_t((v >> 16) & 255), uint8_t((v >> 8) & 255), uint8_t(v & 255)};
                if (was.r == l.color.r && was.g == l.color.g && was.b == l.color.b) color = k;
            }
        }
        orderedAttributes(g, {{"Name", groupOf[li]}, {"PartOfGroup", parent}, {"Color", color}}, nullptr);
        pugi::xml_node attrs = g.append_child("Attributes");
        if (yyjson_val* list = asap.get("Attributes"); yyjson_is_arr(list)) {
            size_t i, m;
            yyjson_val* e;
            yyjson_arr_foreach(list, i, m, e) restoreAttributes(attrs.append_child("Attribute"), e);
        }
    }

    // Annotations in their original order when every id is the reader's asap_<n>; else by layer.
    struct Item {
        size_t layer;
        const Feature* f;
        long order;
    };
    std::vector<Item> items;
    bool numbered = true;
    for (size_t li = 0; li < doc.layers.size(); ++li)
        for (const Feature& f : doc.layers[li].features) {
            long n = -1;
            if (f.id.rfind("asap_", 0) == 0 && f.id.size() > 5 && f.id.find_first_not_of("0123456789", 5) == std::string::npos)
                n = std::strtol(f.id.c_str() + 5, nullptr, 10);
            numbered = numbered && n >= 0;
            items.push_back({li, &f, n});
        }
    if (numbered) std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.order < b.order; });

    size_t count = 0;
    for (const Item& it : items) {
        const Layer& l = doc.layers[it.layer];
        const Feature& f = *it.f;
        const Json props(f.properties);
        yyjson_val* kept = props.get("asap");
        yyjson_val* keptAttrs = yyjson_is_obj(kept) ? yyjson_obj_get(kept, "attributes") : nullptr;
        const std::string type = str(props.get("type"));
        const std::string hint = str(props.get("shape"));
        const std::string group = groupOf[it.layer].empty() ? "None" : groupOf[it.layer];
        // Its color: grouped, ASAP draws the group's, so the feature's own goes in Color only to
        // keep it (reported if it differs from the layer's); ungrouped, its own or the layer's.
        // "Own" here is the feature's own color or its class's: either is what it's drawn in.
        const FeatureColor fc = featureColor(doc, l, props);
        const Rgb own = fc.rgb;
        const bool hasOwn = fc.from != ColorFrom::Layer;
        std::string color = hexColor(own);
        if (group != "None") {
            if (hasOwn && !(own.r == l.color.r && own.g == l.color.g && own.b == l.color.b))
                drop(f.id, "color", std::string("ASAP draws an annotation in a group in the group's color") +
                                        (fc.from == ColorFrom::Class ? ": its class's color isn't shown" : ""));
            if (!hasOwn && yyjson_is_obj(keptAttrs) && yyjson_is_str(yyjson_obj_get(keptAttrs, "Color")))
                color = str(yyjson_obj_get(keptAttrs, "Color"));
        }
        if (hasOwn || group != "None") {
            // the kept spelling when it's the same color
            const std::string k = str(yyjson_is_obj(keptAttrs) ? yyjson_obj_get(keptAttrs, "Color") : nullptr);
            if (k.size() == 7 && k[0] == '#') {
                const unsigned long v = std::strtoul(k.c_str() + 1, nullptr, 16);
                const Rgb was{uint8_t((v >> 16) & 255), uint8_t((v >> 8) & 255), uint8_t(v & 255)};
                const Rgb now = hasOwn ? own : l.color;
                if (was.r == now.r && was.g == now.g && was.b == now.b) color = k;
            }
        }
        if (const auto others = otherProperties(props, {"asap", "negative"}); !others.empty())
            drop(f.id, "properties", "not in ASAP: " + joined(others));
        if (!unclosedRings(props).empty()) drop(f.id, "shape hint", "ASAP has no area drawn open: written closed");
        if (yyjson_is_true(props.get("negative")))
            drop(f.id, "negative", "ASAP has no exclusion regions: written as an ordinary one");
        for (const Extra& e : f.extra) drop(f.id, "properties", "feature key " + e.key);

        // What it is in ASAP, part by part (ASAP has no multi-part annotations).
        std::vector<std::pair<std::string, geometry::Ring>> shapes;
        const auto& parts = f.geometry.parts;
        switch (f.geometry.type) {
        case GeometryType::Point: shapes.push_back({"Dot", {parts[0][0][0]}}); break;
        case GeometryType::MultiPoint: {
            geometry::Ring all;
            for (const auto& p : parts) all.push_back(p[0][0]);
            shapes.push_back({"PointSet", all});
            break;
        }
        case GeometryType::LineString:
        case GeometryType::MultiLineString:
            for (const auto& p : parts) {
                const geometry::Ring& line = p[0];
                if (line.size() == 2 && type == "measure") {
                    shapes.push_back({"Measurement", line});
                } else {
                    drop(f.id, "open line",
                         line.size() == 2 ? "ASAP's only open line is a measurement: written as one"
                                          : "ASAP has only closed outlines and 2-point measurements: written as a polygon");
                    shapes.push_back({line.size() == 2 ? "Measurement" : "Polygon", line});
                }
            }
            break;
        default:
            for (const auto& p : parts) {
                const geometry::Ring outline = openRing(p[0]);
                if (p.size() > 1) drop(f.id, "holes", "ASAP has no holes: the outer ring only");
                bool rect = outline.size() == 4;
                for (size_t i = 0; rect && i < 4; ++i) {
                    const auto& a = outline[i];
                    const auto& b = outline[(i + 1) % 4];
                    rect = a.x == b.x || a.y == b.y;
                }
                const std::string was = str(yyjson_is_obj(keptAttrs) ? yyjson_obj_get(keptAttrs, "Type") : nullptr);
                std::string t = hint == "spline" ? "Spline" : rect && (was == "Rectangle" || was.empty()) ? "Rectangle" : "Polygon";
                if (hint == "ellipse" || hint == "square" || yyjson_is_num(props.get("radius")))
                    drop(f.id, "shape hint", "ASAP has no ellipse, circle or square: written as a polygon");
                shapes.push_back({t, outline});
            }
        }
        if (shapes.size() > 1) drop(f.id, "multipart", std::to_string(shapes.size()) + " parts written as separate annotations");

        for (size_t si = 0; si < shapes.size(); ++si) {
            ++count;
            const auto& [t, pts] = shapes[si];
            std::string name = str(props.get("name"));
            if (name.empty()) name = "Annotation " + std::to_string(count - 1);
            if (si > 0) name += " (" + std::to_string(si + 1) + ")";
            pugi::xml_node a = annotations.append_child("Annotation");
            orderedAttributes(a, {{"Name", name}, {"Type", t}, {"PartOfGroup", group}, {"Color", color}}, nullptr);
            pugi::xml_node cs = a.append_child("Coordinates");
            for (size_t i = 0; i < pts.size(); ++i) {
                pugi::xml_node c = cs.append_child("Coordinate");
                c.append_attribute("Order") = std::to_string(i).c_str();
                c.append_attribute("X") = num(pts[i].x).c_str();
                c.append_attribute("Y") = num(pts[i].y).c_str();
            }
        }
    }
    out.text = save(x, true);
    return out;
}

// ---- Plain and QuPath GeoJSON ----------------------------------------------------------------

namespace {

// QuPath (JTS) won't import an invalid polygon (a freehand outline that crosses itself:
// "Reduction failed, possible invalid input", found 2026-12-03). A copy of the document with
// each one as makeValid reads it, which is how every operation reads it already, and its
// unclosed hint gone (its ring numbers no longer apply); reported. Nothing invalid: no copy.
std::optional<Document> validForQupath(const Document& doc, std::vector<Drop>& drops) {
    std::optional<Document> out;
    for (size_t li = 0; li < doc.layers.size(); ++li)
        for (size_t fi = 0; fi < doc.layers[li].features.size(); ++fi) {
            const Feature& f = doc.layers[li].features[fi];
            if (!f.geometry.isArea()) continue;
            // Coordinates past the geometry's range (about 2e15 px) can't be checked or
            // repaired: left as drawn (found by the fuzzer).
            geometry::Validity v;
            geometry::MultiPolygon repaired;
            try {
                v = geometry::validity(f.geometry.toMultiPolygon());
                if (v.valid) continue;
                repaired = geometry::makeValid(f.geometry.toMultiPolygon());
            } catch (const std::invalid_argument&) {
                continue;
            }
            if (!out) out = doc;
            Feature& g = out->layers[li].features[fi];
            g.geometry = Geometry::fromMultiPolygon(repaired);
            drops.push_back({f.id, "geometry", "QuPath won't import an invalid polygon (" + v.reason +
                                                   "): written as make_valid reads it"});
            if (g.properties.find("\"unclosed\"") != std::string::npos) {
                std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> d(
                    yyjson_read(g.properties.data(), g.properties.size(), 0), yyjson_doc_free);
                std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> m(yyjson_doc_mut_copy(d.get(), nullptr),
                                                                           yyjson_mut_doc_free);
                yyjson_mut_obj_remove_key(yyjson_mut_doc_get_root(m.get()), "unclosed");
                size_t len = 0;
                char* s = yyjson_mut_write(m.get(), 0, &len);
                if (!s) throw std::runtime_error("writing properties failed");
                g.properties.assign(s, len);
                std::free(s);
            }
        }
    return out;
}

FormatWriteResult geojson(const Document& input, bool pretty, bool qupath) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    const std::optional<Document> valid = qupath ? validForQupath(input, out.drops) : std::nullopt;
    const Document& doc = valid ? *valid : input;
    // Plain GeoJSON names each feature's layer in a "layer" property, which our reader
    // rebuilds layers from; QuPath has no layers, so its features are merged.
    if (qupath && doc.layers.size() > 1)
        drop("document", "layers", "QuPath has no layers: " + std::to_string(doc.layers.size()) + " merged, in order");
    else if (qupath && doc.layers.size() == 1)
        drop("document", "layers", "QuPath has no layers: layer " + doc.layers[0].id + "'s name and style aren't written");
    else
        for (const Layer& l : doc.layers)
            drop(l.id, "layer style", "GeoJSON has no layers: the name is each feature's \"layer\" property; the style isn't written");
    if (!doc.classes.empty())
        drop("document", "classes",
             "GeoJSON has no class list: features keep their class's name and color; codes, classes no feature uses and "
             "their visibility aren't written");
    provenanceDropped(doc, qupath ? "QuPath" : "GeoJSON", drop);
    if (doc.slide) drop("document", "slide", "GeoJSON has no slide block: the slide's size and resolution aren't written");
    // A format's blocks on the document and layers, once per format (features keep theirs).
    std::map<std::string, int> blocks;
    for (const Extra& e : doc.extra) {
        if (vendorKey(e.key)) blocks[e.key]++;
        else drop("document", "properties", "document key " + e.key);
    }
    for (const Layer& l : doc.layers)
        for (const Extra& e : l.extra) {
            if (vendorKey(e.key)) blocks[e.key]++;
            else drop(l.id, "properties", "layer key " + e.key);
        }
    for (const auto& [key, n] : blocks)
        drop("document", "format properties",
             key + "'s own attributes on the document and layers (" + std::to_string(n) +
                 ") aren't written; features keep theirs");

    // The canonical writer's features, as they are, in one collection.
    const std::string canonical = writeJson(doc);
    std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> in(yyjson_read(canonical.data(), canonical.size(), 0), yyjson_doc_free);
    std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> m(yyjson_mut_doc_new(nullptr), yyjson_mut_doc_free);
    yyjson_mut_val* root = yyjson_mut_obj(m.get());
    yyjson_mut_doc_set_root(m.get(), root);
    yyjson_mut_obj_add_str(m.get(), root, "type", "FeatureCollection");
    yyjson_mut_val* features = yyjson_mut_arr(m.get());
    yyjson_val* layers = yyjson_obj_get(yyjson_doc_get_root(in.get()), "layers");
    // Each layer's "layer" value: its name, or its id when it has none or shares it (ids are
    // unique, so the reader rebuilds the same layers).
    std::map<std::string, int> nameCount;
    for (const Layer& ly : doc.layers) nameCount[ly.name]++;
    std::vector<std::string> layerLabel;
    for (const Layer& ly : doc.layers)
        layerLabel.push_back(ly.name.empty() || nameCount[ly.name] > 1 ? ly.id : ly.name);
    size_t li = 0;
    yyjson_val* l;
    yyjson_arr_iter it = yyjson_arr_iter_with(layers);
    while ((l = yyjson_arr_iter_next(&it))) {
        const Layer& layer = doc.layers[li++];
        const Rgb c = layer.color;
        yyjson_val* fc = yyjson_obj_get(l, "features");
        yyjson_val* f;
        yyjson_arr_iter fit = yyjson_arr_iter_with(yyjson_obj_get(fc, "features"));
        while ((f = yyjson_arr_iter_next(&fit))) {
            yyjson_mut_val* mf = yyjson_val_mut_copy(m.get(), f);
            yyjson_mut_val* props = yyjson_mut_obj_get(mf, "properties");
            if (!yyjson_mut_is_obj(props)) {
                props = yyjson_mut_obj(m.get());
                yyjson_mut_obj_put(mf, yyjson_mut_str(m.get(), "properties"), props);
            }
            // Plain readers keep the look: the layer's color (below), and its name.
            if (!qupath && !yyjson_mut_obj_get(props, "layer")) {
                const std::string& label = layerLabel[li - 1];
                yyjson_mut_obj_add_strncpy(m.get(), props, "layer", label.c_str(), label.size());
            }
            if (qupath) {
                // Kept as properties, but QuPath draws neither: reported.
                yyjson_mut_val* mid = yyjson_mut_obj_get(mf, "id");
                const std::string fid = yyjson_mut_is_str(mid) ? yyjson_mut_get_str(mid) : "";
                if (yyjson_mut_is_true(yyjson_mut_obj_get(props, "negative")))
                    drop(fid, "negative", "QuPath has no exclusion regions: drawn as an ordinary one (the property is kept)");
                if (yyjson_mut_obj_get(props, "unclosed"))
                    drop(fid, "shape hint", "QuPath has no area drawn open: drawn closed (the hint is kept)");
                // QuPath imports only what has an objectType.
                if (!yyjson_mut_obj_get(props, "objectType")) yyjson_mut_obj_add_str(m.get(), props, "objectType", "annotation");
                // The description and an arrow's head go where QuPath keeps them, in metadata
                // (formats.md, QuPath GeoJSON); its reader, and ours, take them from there.
                yyjson_mut_val* desc = yyjson_mut_obj_get(props, "description");
                yyjson_mut_val* type = yyjson_mut_obj_get(props, "type");
                yyjson_mut_val* geomType = yyjson_mut_obj_get(yyjson_mut_obj_get(mf, "geometry"), "type");
                const bool arrow = yyjson_mut_is_str(type) && yyjson_mut_equals_str(type, "arrow") &&
                                   yyjson_mut_equals_str(geomType, "LineString");
                if (yyjson_mut_is_str(desc) || arrow) {
                    yyjson_mut_val* meta = yyjson_mut_obj_get(props, "metadata");
                    if (!meta) {
                        meta = yyjson_mut_obj(m.get());
                        yyjson_mut_obj_add_val(m.get(), props, "metadata", meta);
                    }
                    if (yyjson_mut_is_obj(meta)) {
                        if (yyjson_mut_is_str(desc) && !yyjson_mut_obj_get(meta, "ANNOTATION_DESCRIPTION")) {
                            // A copy: a value can be in only one object.
                            yyjson_mut_obj_put(meta, yyjson_mut_str(m.get(), "ANNOTATION_DESCRIPTION"),
                                               yyjson_mut_val_mut_copy(m.get(), desc));
                            yyjson_mut_obj_remove_key(props, "description");
                        }
                        if (arrow && !yyjson_mut_obj_get(meta, "arrowhead")) {
                            yyjson_mut_val* head = yyjson_mut_obj_get(props, "arrowhead");
                            const char* symbol = yyjson_mut_equals_str(head, "start")  ? "<"
                                                 : yyjson_mut_equals_str(head, "both") ? "<>"
                                                                                       : ">";
                            yyjson_mut_obj_add_str(m.get(), meta, "arrowhead", symbol);
                            yyjson_mut_obj_remove_key(props, "type");
                            yyjson_mut_obj_remove_key(props, "arrowhead");
                        }
                    }
                }
            }
            // Colors: "#rrggbb" in plain GeoJSON (the model's form), [r, g, b] for QuPath (its
            // form). With no class list, a class's color goes on each feature's classification,
            // and a feature with neither a color nor a class gets its layer's.
            auto colorValue = [&](Rgb x) {
                if (!qupath) return yyjson_mut_strcpy(m.get(), hexColor(x).c_str());
                yyjson_mut_val* a = yyjson_mut_arr(m.get());
                for (int v : {int(x.r), int(x.g), int(x.b)}) yyjson_mut_arr_add_int(m.get(), a, v);
                return a;
            };
            yyjson_val* fprops = yyjson_obj_get(f, "properties");
            Rgb own;
            const bool hasOwn = rgbOf(yyjson_obj_get(fprops, "color"), &own);
            if (hasOwn) {
                yyjson_mut_obj_remove_key(props, "color");
                yyjson_mut_obj_add_val(m.get(), props, "color", colorValue(own));
            }
            yyjson_mut_val* mcls = yyjson_mut_obj_get(props, "classification");
            if (yyjson_mut_is_obj(mcls)) {
                yyjson_val* fcls = yyjson_obj_get(fprops, "classification");
                const Class* k = classNamed(doc, str(yyjson_obj_get(fcls, "name")));
                yyjson_mut_obj_remove_key(mcls, "color");
                if (k && k->color) yyjson_mut_obj_add_val(m.get(), mcls, "color", colorValue(*k->color));
            }
            if (!hasOwn && !mcls) yyjson_mut_obj_add_val(m.get(), props, "color", colorValue(c));
            yyjson_mut_arr_append(features, mf);
        }
    }
    yyjson_mut_obj_add_val(m.get(), root, "features", features);
    size_t len = 0;
    char* s = yyjson_mut_write(m.get(), pretty ? YYJSON_WRITE_PRETTY_TWO_SPACES : 0, &len);
    if (!s) throw std::runtime_error("writing GeoJSON failed");
    out.text.assign(s, len);
    std::free(s);
    return out;
}

}  // namespace

FormatWriteResult writeGeojson(const Document& doc, bool pretty) { return geojson(doc, pretty, false); }
FormatWriteResult writeQupath(const Document& doc, bool pretty) { return geojson(doc, pretty, true); }

// ---- HistomicsTK / DSA JSON ------------------------------------------------------------------

namespace {

using MutDoc = std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)>;

// A number as an integer when it is one (1500, not 1500.0).
yyjson_mut_val* jnum(yyjson_mut_doc* m, double v) {
    if (std::floor(v) == v && std::abs(v) < 9007199254740992.0) return yyjson_mut_sint(m, int64_t(v));
    return yyjson_mut_real(m, v);
}

yyjson_mut_val* dsaPoint(yyjson_mut_doc* m, const geometry::Point& p) {
    yyjson_mut_val* a = yyjson_mut_arr(m);
    yyjson_mut_arr_append(a, jnum(m, p.x));
    yyjson_mut_arr_append(a, jnum(m, p.y));
    yyjson_mut_arr_append(a, yyjson_mut_sint(m, 0));
    return a;
}

yyjson_mut_val* dsaPoints(yyjson_mut_doc* m, const geometry::Ring& r) {
    yyjson_mut_val* a = yyjson_mut_arr(m);
    for (const geometry::Point& p : r) yyjson_mut_arr_append(a, dsaPoint(m, p));
    return a;
}

// Sets o[key] (the key copied: it may come from a document freed before the write).
void put(yyjson_mut_doc* m, yyjson_mut_val* o, const char* key, yyjson_mut_val* v) {
    yyjson_mut_obj_remove_key(o, key);
    yyjson_mut_obj_put(o, yyjson_mut_strcpy(m, key), v);
}

std::string rgbText(Rgb c) {
    return "rgb(" + std::to_string(c.r) + ", " + std::to_string(c.g) + ", " + std::to_string(c.b) + ")";
}

// Two rings the same within a millionth of their size.
bool sameRing(const geometry::Ring& a, const geometry::Ring& b) {
    if (a.size() != b.size() || a.empty()) return false;
    double size = 0;
    for (const geometry::Point& p : a) size = std::max({size, std::abs(p.x), std::abs(p.y)});
    const double tol = 1e-6 * std::max(size, 1.0);
    for (size_t i = 0; i < a.size(); ++i)
        if (std::abs(a[i].x - b[i].x) > tol || std::abs(a[i].y - b[i].y) > tol) return false;
    return true;
}

double keptNumber(yyjson_val* o, const char* key, double fallback) {
    yyjson_val* v = yyjson_obj_get(o, key);
    return yyjson_is_num(v) ? yyjson_get_num(v) : fallback;
}

bool keptCenter(yyjson_val* o, geometry::Point* p) {
    yyjson_val* c = yyjson_obj_get(o, "center");
    if (!yyjson_is_arr(c) || yyjson_arr_size(c) < 2 || !yyjson_is_num(yyjson_arr_get(c, 0)) || !yyjson_is_num(yyjson_arr_get(c, 1)))
        return false;
    *p = {yyjson_get_num(yyjson_arr_get(c, 0)), yyjson_get_num(yyjson_arr_get(c, 1))};
    return true;
}

// The ring a kept center-based element draws, as the reader makes it; empty if it isn't one.
geometry::Ring keptRing(yyjson_val* e) {
    const std::string t = str(yyjson_obj_get(e, "type"));
    geometry::Point c;
    if (!keptCenter(e, &c)) return {};
    const double rot = keptNumber(e, "rotation", 0), w = keptNumber(e, "width", -1), h = keptNumber(e, "height", -1);
    if (t == "circle") {
        const double r = keptNumber(e, "radius", -1);
        return r > 0 ? detail::ellipseRing(c.x, c.y, r, r) : geometry::Ring{};
    }
    if (w <= 0 || h <= 0) return {};
    if (t == "rectangle" || t == "rectanglegrid") {
        const double x0 = c.x - w / 2, x1 = c.x + w / 2, y0 = c.y - h / 2, y1 = c.y + h / 2;
        return detail::rotated({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}}, c.x, c.y, rot);
    }
    if (t == "ellipse") return detail::rotated(detail::ellipseRing(c.x, c.y, w / 2, h / 2), c.x, c.y, rot);
    return {};
}

// Keys that say where an element is; removed when it's written from its geometry instead.
const char* const kGeometryKeys[] = {"type", "center", "width", "height", "rotation", "radius", "points", "holes",
                                     "closed", "normal", "widthSubdivisions", "heightSubdivisions", "text"};

}  // namespace

FormatWriteResult writeHistomicstk(const Document& input) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    const std::optional<Document> heads = headsAtEnd(input, out.drops);
    const Document& doc = heads ? *heads : input;
    foreignBlocks(doc, "histomicstk", drop);
    // Elements keep their class's name as group, which is all a class read from HistomicsTK
    // has; what else a class holds isn't written.
    {
        // A class's color is written on the elements drawn in it, as lineColor; it's lost
        // only when no element takes its color from the class.
        std::set<std::string> used, colored;
        for (const Layer& l : doc.layers)
            for (const Feature& f : l.features) {
                const Json props(f.properties);
                yyjson_val* cls = props.get("classification");
                const std::string name = str(yyjson_is_obj(cls) ? yyjson_obj_get(cls, "name") : nullptr);
                used.insert(name);
                if (featureColor(doc, l, props).from == ColorFrom::Class) colored.insert(name);
            }
        std::vector<std::string> lost;
        for (const Class& c : doc.classes)
            if (!used.count(c.name) || (c.color && !colored.count(c.name)) || !c.visible || c.category || c.code || !c.modifiers.empty() ||
                !c.extra.empty())
                lost.push_back(c.name);
        if (!lost.empty())
            drop("document", "classes",
                 "HistomicsTK has no class list; elements keep their class as group, but classes no element uses and "
                 "classes' colors, visibility, codes and other keys aren't written: " + joined(lost));
    }
    provenanceDropped(doc, "HistomicsTK", drop);
    for (const Extra& e : doc.extra)
        if (!vendorKey(e.key)) drop("document", "properties", "document key " + e.key);

    MutDoc m(yyjson_mut_doc_new(nullptr), yyjson_mut_doc_free);
    yyjson_mut_doc* md = m.get();
    yyjson_mut_val* list = yyjson_mut_arr(md);
    yyjson_mut_doc_set_root(md, list);

    for (const Layer& l : doc.layers) {
        for (const Extra& e : l.extra)
            if (!vendorKey(e.key)) drop(l.id, "properties", "layer key " + e.key);
        const Extra* keptLayer = extraOf(l.extra, "histomicstk");
        const Json lk(keptLayer ? keptLayer->json : "{}");

        // The annotation: what the reader kept of it, its name, then its elements.
        yyjson_mut_val* ann = yyjson_mut_obj(md);
        yyjson_mut_obj_add_strcpy(md, ann, "name", l.name.c_str());
        if (yyjson_val* ka = lk.get("annotation"); yyjson_is_obj(ka)) {
            size_t i, max;
            yyjson_val *k, *v;
            yyjson_obj_foreach(ka, i, max, k, v) put(md, ann, yyjson_get_str(k), yyjson_val_mut_copy(md, v));
        }
        yyjson_mut_val* elements = yyjson_mut_arr(md);
        // Elements the reader kept but didn't draw (heatmaps, …) first, as it found them.
        if (yyjson_val* nd = lk.get("elements"); yyjson_is_arr(nd)) {
            size_t i, max;
            yyjson_val* v;
            yyjson_arr_foreach(nd, i, max, v) yyjson_mut_arr_append(elements, yyjson_val_mut_copy(md, v));
        }

        for (const Feature& f : l.features) {
            const Json props(f.properties);
            yyjson_val* kept = props.get("histomicstk");
            if (!yyjson_is_obj(kept)) kept = nullptr;
            const std::string type = str(props.get("type"));
            const std::string hint = str(props.get("shape"));
            const bool circle = yyjson_is_num(props.get("radius"));
            const std::string name = str(props.get("name"));
            for (const Extra& e : f.extra) drop(f.id, "properties", "feature key " + e.key);
            if (const auto others = otherProperties(props, {"histomicstk", "fillOpacity", "strokeWidth"}); !others.empty())
                drop(f.id, "properties", "not in HistomicsTK: " + joined(others));
            if (type == "measure") drop(f.id, "type", "HistomicsTK has no measurement: written as a line");
            if (hint == "spline") drop(f.id, "shape hint", "HistomicsTK has no spline: written as the polygon through its points");
            if (!unclosedRings(props).empty())
                drop(f.id, "shape hint", "HistomicsTK has no area drawn open: written closed");
            if (yyjson_is_true(props.get("negative")))
                drop(f.id, "negative", "HistomicsTK has no exclusion regions: written as an ordinary one");
            if (f.geometry.parts.size() > 1)
                drop(f.id, "multipart", std::to_string(f.geometry.parts.size()) + " parts written as separate elements");

            for (size_t pi = 0; pi < f.geometry.parts.size(); ++pi) {
                const auto& part = f.geometry.parts[pi];
                // The element as the reader kept it, when it still draws this part.
                const std::string keptType = kept ? str(yyjson_obj_get(kept, "type")) : "";
                bool fits = false;  // (set again below for polylines and arrows)
                if (kept && f.geometry.parts.size() == 1) {
                    geometry::Point c;
                    if (f.geometry.type == GeometryType::Point)
                        fits = (keptType == "point" || keptType == "text") && keptCenter(kept, &c) && sameRing({c}, {part[0][0]});
                    else if (f.geometry.type == GeometryType::Polygon && part.size() == 1)
                        fits = sameRing(keptRing(kept), part[0]);
                }
                yyjson_mut_val* el = kept ? yyjson_val_mut_copy(md, kept) : yyjson_mut_obj(md);
                if (pi > 0) yyjson_mut_obj_remove_key(el, "id");  // ids are unique
                // A kept polyline or arrow of the same kind: its keys as they were, new points.
                const bool line = f.geometry.type == GeometryType::LineString && f.geometry.parts.size() == 1;
                if (!fits && kept && line && type == "arrow" && keptType == "arrow" && part[0].size() == 2) {
                    put(md, el, "points", dsaPoints(md, {part[0][1], part[0][0]}));
                    fits = true;
                } else if (!fits && kept && line && type != "arrow" && keptType == "polyline" &&
                           !yyjson_is_true(yyjson_obj_get(kept, "closed"))) {
                    put(md, el, "points", dsaPoints(md, part[0]));
                    fits = true;
                } else if (!fits && kept && f.geometry.type == GeometryType::Polygon && keptType == "polyline") {
                    put(md, el, "closed", yyjson_mut_true(md));
                    put(md, el, "points", dsaPoints(md, openRing(part[0])));
                    if (part.size() > 1) {
                        yyjson_mut_val* holes = yyjson_mut_arr(md);
                        for (size_t h = 1; h < part.size(); ++h) yyjson_mut_arr_append(holes, dsaPoints(md, openRing(part[h])));
                        put(md, el, "holes", holes);
                    } else {
                        yyjson_mut_obj_remove_key(el, "holes");
                    }
                    fits = true;
                }
                if (!fits) {
                    for (const char* k : kGeometryKeys) yyjson_mut_obj_remove_key(el, k);
                    const geometry::Ring& outer = part[0];
                    switch (f.geometry.type) {
                    case GeometryType::Point:
                    case GeometryType::MultiPoint:
                        put(md, el, "type", yyjson_mut_str(md, "point"));
                        put(md, el, "center", dsaPoint(md, outer[0]));
                        break;
                    case GeometryType::LineString:
                    case GeometryType::MultiLineString:
                        if (type == "arrow" && outer.size() == 2) {  // DSA's head is its first point
                            put(md, el, "type", yyjson_mut_str(md, "arrow"));
                            put(md, el, "points", dsaPoints(md, {outer[1], outer[0]}));
                        } else {
                            if (type == "arrow")
                                drop(f.id, "arrow", "HistomicsTK arrows have 2 points: a line of " +
                                                        std::to_string(outer.size()) + " written as a polyline");
                            put(md, el, "type", yyjson_mut_str(md, "polyline"));
                            put(md, el, "closed", yyjson_mut_false(md));
                            put(md, el, "points", dsaPoints(md, outer));
                        }
                        break;
                    default: {
                        geometry::Bounds b = geometry::bounds(geometry::Shape{{}, {}, {{outer}}});
                        const double cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2, k = ellipseScale();
                        const bool aligned = outer.size() == 5 && [&] {
                            for (size_t i = 0; i < 4; ++i)
                                if (outer[i].x != outer[i + 1].x && outer[i].y != outer[i + 1].y) return false;
                            return true;
                        }();
                        if (part.size() == 1 && circle) {
                            put(md, el, "type", yyjson_mut_str(md, "circle"));
                            put(md, el, "center", dsaPoint(md, {cx, cy}));
                            put(md, el, "radius", jnum(md, yyjson_get_num(props.get("radius"))));
                        } else if (part.size() == 1 && hint == "ellipse") {
                            put(md, el, "type", yyjson_mut_str(md, "ellipse"));
                            put(md, el, "center", dsaPoint(md, {cx, cy}));
                            put(md, el, "width", jnum(md, (b.x1 - b.x0) / k));
                            put(md, el, "height", jnum(md, (b.y1 - b.y0) / k));
                        } else if (part.size() == 1 && aligned && b.x1 > b.x0 && b.y1 > b.y0) {
                            put(md, el, "type", yyjson_mut_str(md, "rectangle"));
                            put(md, el, "center", dsaPoint(md, {cx, cy}));
                            put(md, el, "width", jnum(md, b.x1 - b.x0));
                            put(md, el, "height", jnum(md, b.y1 - b.y0));
                        } else {
                            put(md, el, "type", yyjson_mut_str(md, "polyline"));
                            put(md, el, "closed", yyjson_mut_true(md));
                            put(md, el, "points", dsaPoints(md, openRing(outer)));
                            if (part.size() > 1) {
                                yyjson_mut_val* holes = yyjson_mut_arr(md);
                                for (size_t h = 1; h < part.size(); ++h) yyjson_mut_arr_append(holes, dsaPoints(md, openRing(part[h])));
                                put(md, el, "holes", holes);
                            }
                        }
                    }
                    }
                }

                // The model's properties over what was kept.
                // A text element without a label: the reader took its text as the name.
                const char* et = yyjson_mut_get_str(yyjson_mut_obj_get(el, "type"));
                const bool textNamed = et && std::string(et) == "text";
                yyjson_mut_val* label = yyjson_mut_obj_get(el, "label");
                if (!name.empty() && !(textNamed && !label && name == str(yyjson_obj_get(kept, "text")))) {
                    if (!yyjson_mut_is_obj(label)) {
                        label = yyjson_mut_obj(md);
                        put(md, el, "label", label);
                    }
                    put(md, label, "value", yyjson_mut_strcpy(md, name.c_str()));
                } else if (yyjson_mut_is_obj(label)) {
                    yyjson_mut_obj_remove_key(label, "value");
                    if (yyjson_mut_obj_size(label) == 0) yyjson_mut_obj_remove_key(el, "label");
                }
                yyjson_val* cls = props.get("classification");
                if (const std::string group = str(yyjson_is_obj(cls) ? yyjson_obj_get(cls, "name") : nullptr); !group.empty())
                    put(md, el, "group", yyjson_mut_strcpy(md, group.c_str()));
                else
                    yyjson_mut_obj_remove_key(el, "group");

                // Colors: the kept spelling when it's still the same color.
                // The feature's own color or its class's, as lineColor.
                const FeatureColor fc = featureColor(doc, l, props);
                const Rgb own = fc.rgb;
                const bool hasOwn = fc.from != ColorFrom::Layer;
                Rgb was;
                double wasAlpha = 1;
                const std::string keptLine = kept ? str(yyjson_obj_get(kept, "lineColor")) : "";
                const bool keptLineOk = detail::dsaColor(keptLine, &was, &wasAlpha);
                if (hasOwn || !(l.color == Rgb{0, 0, 0})) {
                    if (!(keptLineOk && was == own)) put(md, el, "lineColor", yyjson_mut_strcpy(md, rgbText(own).c_str()));
                } else if (keptLineOk || keptLine.empty()) {
                    yyjson_mut_obj_remove_key(el, "lineColor");  // black, DSA's default; an unreadable one stays
                }
                yyjson_val* fo = props.get("fillOpacity");
                const double opacity = yyjson_is_num(fo) ? yyjson_get_num(fo) : l.fillOpacity;
                const std::string keptFill = kept ? str(yyjson_obj_get(kept, "fillColor")) : "";
                Rgb fillWas;
                double fillAlpha = 1;
                const bool keptFillOk = detail::dsaColor(keptFill, &fillWas, &fillAlpha);
                if (yyjson_is_num(fo) || opacity > 0) {
                    if (!(keptFillOk && std::abs(fillAlpha - opacity) < 1e-9)) {
                        const std::string a = detail::cFormatG(opacity, 6);
                        const std::string rgba = "rgba(" + std::to_string(own.r) + ", " + std::to_string(own.g) + ", " +
                                                 std::to_string(own.b) + ", " + a + ")";
                        put(md, el, "fillColor", yyjson_mut_strcpy(md, rgba.c_str()));
                    }
                } else if (keptFillOk) {
                    yyjson_mut_obj_remove_key(el, "fillColor");
                }
                if (yyjson_val* sw = props.get("strokeWidth"); yyjson_is_num(sw))
                    put(md, el, "lineWidth", jnum(md, yyjson_get_num(sw)));
                else
                    yyjson_mut_obj_remove_key(el, "lineWidth");
                yyjson_mut_arr_append(elements, el);
            }
        }
        yyjson_mut_obj_add_val(md, ann, "elements", elements);

        // In its Girder record when the reader kept one (DSA's download shape).
        if (yyjson_val* kr = lk.get("record"); yyjson_is_obj(kr)) {
            yyjson_mut_val* rec = yyjson_val_mut_copy(md, kr);
            put(md, rec, "annotation", ann);
            yyjson_mut_arr_append(list, rec);
        } else {
            yyjson_mut_arr_append(list, ann);
        }
    }

    size_t len = 0;
    yyjson_write_err err{};
    char* s = yyjson_mut_write_opts(md, YYJSON_WRITE_PRETTY_TWO_SPACES, nullptr, &len, &err);
    if (!s) throw std::runtime_error(std::string("writing HistomicsTK JSON failed: ") + (err.msg ? err.msg : ""));
    out.text.assign(s, len);
    std::free(s);
    return out;
}

// ---- DICOM Microscopy Bulk Simple Annotations ---------------------------------------------------

namespace {

const char* const kAnnSopClass = "1.2.840.10008.5.1.4.1.1.91.1";
const char* const kWsiSopClass = "1.2.840.10008.5.1.4.1.1.77.1.6";
const char* const kImplementationUid = "2.25.170531229427311622931209938453389536081";  // this library's

// A new UID under 2.25 (a UUID as a decimal integer, PS3.5 B.2).
std::string newUid() {
    std::random_device rd;
    uint32_t limbs[4];
    for (uint32_t& l : limbs) l = rd();
    limbs[0] = (limbs[0] & 0xFFFF0FFFu) | 0x00004000u;  // version 4 in its usual place (cosmetic)
    std::string digits;
    while (limbs[0] || limbs[1] || limbs[2] || limbs[3]) {
        uint64_t rem = 0;
        for (uint32_t& l : limbs) {
            const uint64_t cur = (rem << 32) | l;
            l = uint32_t(cur / 10);
            rem = cur % 10;
        }
        digits += char('0' + rem);
    }
    if (digits.empty()) digits = "0";
    return "2.25." + std::string(digits.rbegin(), digits.rend());
}

using dicom::Out;
using dicom::OutSet;

Out dstr(uint32_t tag, const char* vr, std::string v) { return Out{tag, vr, std::move(v), {}}; }

template <class T>
std::string binary(const std::vector<T>& v) {
    std::string out(v.size() * sizeof(T), '\0');
    for (size_t i = 0; i < v.size(); ++i) {
        unsigned char b[sizeof(T)];
        std::memcpy(b, &v[i], sizeof(T));
        for (size_t k = 0; k < sizeof(T); ++k) out[i * sizeof(T) + k] = char(b[k]);  // little endian hosts
    }
    return out;
}

Out dseq(uint32_t tag, std::vector<OutSet> items) { return Out{tag, "SQ", "", std::move(items)}; }

OutSet code(const std::string& value, const std::string& scheme, const std::string& meaning,
            const std::string& version = "") {
    OutSet c;
    if (value.size() <= 16) c.push_back(dstr(dicom::tag(0x0008, 0x0100), "SH", value));
    else if (value.rfind("urn:", 0) == 0 || value.rfind("http:", 0) == 0 || value.rfind("https:", 0) == 0)
        c.push_back(dstr(dicom::tag(0x0008, 0x0120), "UR", value));
    else c.push_back(dstr(dicom::tag(0x0008, 0x0119), "UC", value));
    c.push_back(dstr(dicom::tag(0x0008, 0x0102), "SH", scheme));
    if (!version.empty()) c.push_back(dstr(dicom::tag(0x0008, 0x0103), "SH", version));
    c.push_back(dstr(dicom::tag(0x0008, 0x0104), "LO", meaning.substr(0, 64)));
    return c;
}

// A model code (model.md, "Codes") as a DICOM code item, its equivalents in an Equivalent
// Code Sequence.
OutSet code(const Code& k) {
    OutSet c = code(k.value, k.scheme, k.meaning, k.schemeVersion);
    if (!k.equivalents.empty()) {
        std::vector<OutSet> eq;
        for (const Code& e : k.equivalents) eq.push_back(code(e.value, e.scheme, e.meaning, e.schemeVersion));
        c.push_back(Out{dicom::tag(0x0008, 0x0121), "SQ", "", std::move(eq)});
    }
    return c;
}

// What a reader kept (keywords and JSON values, formats.md "DICOM") as elements again, for
// the elements in the parser's dictionary; others are left out.
OutSet fromKept(yyjson_val* o);

bool keptElement(const char* key, yyjson_val* v, Out* out) {
    uint32_t t;
    const char* vr;
    if (!dicom::lookup(key, &t, &vr)) return false;
    const std::string r = vr;
    *out = Out{t, r, "", {}};
    if (r == "SQ") {
        if (!yyjson_is_arr(v)) return false;
        size_t i, max;
        yyjson_val* item;
        yyjson_arr_foreach(v, i, max, item) out->items.push_back(fromKept(item));
        return true;
    }
    std::vector<double> nums;
    if (yyjson_is_num(v)) nums.push_back(yyjson_get_num(v));
    else if (yyjson_is_arr(v)) {
        size_t i, max;
        yyjson_val* x;
        yyjson_arr_foreach(v, i, max, x) if (yyjson_is_num(x)) nums.push_back(yyjson_get_num(x));
    }
    if (yyjson_is_str(v)) {
        out->bytes = str(v);
    } else if (r == "US") {
        std::vector<uint16_t> b;
        for (double d : nums) b.push_back(uint16_t(d));
        out->bytes = binary(b);
    } else if (r == "UL" || r == "OL") {
        std::vector<uint32_t> b;
        for (double d : nums) b.push_back(uint32_t(d));
        out->bytes = binary(b);
    } else if (r == "FL" || r == "OF") {
        std::vector<float> b;
        for (double d : nums) b.push_back(float(d));
        out->bytes = binary(b);
    } else if (r == "FD" || r == "OD") {
        out->bytes = binary(nums);
    } else {
        return false;
    }
    return true;
}

OutSet fromKept(yyjson_val* o) {
    OutSet out;
    size_t i, max;
    yyjson_val *k, *v;
    if (yyjson_is_obj(o)) {
        yyjson_obj_foreach(o, i, max, k, v) {
            Out e;
            if (keptElement(yyjson_get_str(k), v, &e)) out.push_back(std::move(e));
        }
    }
    return out;
}

// sRGB to DICOM's CIELab (16-bit, D50), as highdicom and DCMTK convert it.
std::vector<uint16_t> rgbToLab(Rgb c) {
    auto lin = [](double v) {
        v /= 255.0;
        return v > 0.04045 ? std::pow((v + 0.055) / 1.055, 2.4) : v / 12.92;
    };
    const double r = lin(c.r), g = lin(c.g), b = lin(c.b);
    // linear sRGB to XYZ (D65), then Bradford to D50
    const double x65 = 0.4124564 * r + 0.3575761 * g + 0.1804375 * b;
    const double y65 = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
    const double z65 = 0.0193339 * r + 0.1191920 * g + 0.9503041 * b;
    const double x = 1.0478112 * x65 + 0.0228866 * y65 - 0.0501270 * z65;
    const double y = 0.0295424 * x65 + 0.9904844 * y65 - 0.0170491 * z65;
    const double z = -0.0092345 * x65 + 0.0150436 * y65 + 0.7521316 * z65;
    const double wx = 0.3457 / 0.3585, wz = (1.0 - 0.3457 - 0.3585) / 0.3585;
    auto f = [](double t) { return t > 216.0 / 24389.0 ? std::cbrt(t) : ((24389.0 / 27.0) * t + 16.0) / 116.0; };
    const double fx = f(x / wx), fy = f(y), fz = f(z / wz);
    const double L = 116 * fy - 16, A = 500 * (fx - fy), B = 200 * (fy - fz);
    auto scale = [](double v, double lo, double span) {
        return uint16_t(std::lround(std::min(65535.0, std::max(0.0, (v - lo) * 65535.0 / span))));
    };
    return {scale(L, 0, 100), scale(A, -128, 255), scale(B, -128, 255)};
}

// An element of a parsed file as one to write, with its text in UTF-8 (the writer's
// character set). False if it, or anything in it, has no known VR (an implicit VR file's
// element outside the parser's dictionary), which can't be written faithfully.
bool copied(const dicom::Element& e, bool utf8, Out* out) {
    *out = Out{e.tag, e.vr, "", {}};
    if (e.sequence) {
        out->vr = "SQ";
        for (const dicom::Dataset& item : e.items) {
            OutSet s;
            for (const dicom::Element& c : item) {
                Out o;
                if (!copied(c, utf8, &o)) return false;
                s.push_back(std::move(o));
            }
            out->items.push_back(std::move(s));
        }
        return true;
    }
    if (std::strcmp(e.vr, "UN") == 0) return false;
    out->bytes = dicom::isStringVr(e.vr) ? dicom::text(&e, utf8) : std::string(e.value);
    return true;
}

std::string unbase64(std::string_view s) {
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (char ch : s) {
        int v;
        if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
        else if (ch == '+') v = 62;
        else if (ch == '/') v = 63;
        else continue;  // '=' and anything else
        acc = acc << 6 | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char(acc >> bits & 0xFF);
        }
    }
    return out;
}

// A dataset kept in DICOM's JSON model (formats.cpp, modelElement) as elements again. False
// if anything in it isn't in the model's shape.
bool fromModel(yyjson_val* dataset, OutSet* out, int depth = 0);

// A JSON number as T, if it's one exactly (an integer VR's value must be a whole number in
// its range; a float VR's, finite).
template <typename T>
bool asNumber(yyjson_val* x, T* out) {
    if (!yyjson_is_num(x)) return false;
    const double d = yyjson_get_num(x);
    if (!std::isfinite(d)) return false;
    if constexpr (std::is_floating_point_v<T>) {
        *out = T(d);
        return true;
    } else {
        // [min, max]: max + 1 is a power of two, exact as a double.
        const double hi = std::ldexp(1.0, std::numeric_limits<T>::digits);  // max + 1
        if (std::floor(d) != d || d < double(std::numeric_limits<T>::min()) || d >= hi) return false;
        *out = T(d);
        return true;
    }
}

bool fromModelElement(const char* key, yyjson_val* v, Out* out, int depth) {
    if (std::strlen(key) != 8 || !yyjson_is_obj(v)) return false;
    uint32_t t = 0;
    for (const char* c = key; *c; ++c) {
        const char h = detail::asciiUpper(static_cast<unsigned char>(*c));
        if (!std::isxdigit(static_cast<unsigned char>(h))) return false;
        t = t << 4 | uint32_t(h <= '9' ? h - '0' : h - 'A' + 10);
    }
    const uint16_t group = uint16_t(t >> 16);
    if (group == 0x0000 || group == 0x0002 || group == 0xFFFE) return false;  // not dataset elements
    const std::string vr = str(yyjson_obj_get(v, "vr"));
    const bool binaryVr = vr == "OB" || vr == "OD" || vr == "OF" || vr == "OL" || vr == "OV" || vr == "OW" ||
                          vr == "UN" || vr == "AT";
    if (!(vr == "SQ" || binaryVr || dicom::isStringVr(vr.c_str()) || dicom::isNumberVr(vr.c_str()))) return false;
    *out = Out{t, vr, "", {}};
    yyjson_val* value = yyjson_obj_get(v, "Value");
    if (yyjson_val* b = yyjson_obj_get(v, "InlineBinary")) {
        if (!binaryVr || value || !yyjson_is_str(b)) return false;
        out->bytes = unbase64(str(b));
        return true;
    }
    if (!value) return true;  // empty
    if (!yyjson_is_arr(value) || binaryVr) return false;
    size_t i, max;
    yyjson_val* x;
    if (vr == "SQ") {
        yyjson_arr_foreach(value, i, max, x) {
            OutSet item;
            if (!fromModel(x, &item, depth + 1)) return false;
            out->items.push_back(std::move(item));
        }
        return true;
    }
    bool ok = true;
    const auto put = [&](auto sample) {
        using T = decltype(sample);
        std::vector<T> b;
        yyjson_arr_foreach(value, i, max, x) {
            T n;
            if (!asNumber(x, &n)) ok = false;
            else b.push_back(n);
        }
        out->bytes = binary(b);
    };
    if (vr == "US") put(uint16_t());
    else if (vr == "SS") put(int16_t());
    else if (vr == "UL") put(uint32_t());
    else if (vr == "SL") put(int32_t());
    else if (vr == "UV") put(uint64_t());
    else if (vr == "SV") put(int64_t());
    else if (vr == "FL") put(float());
    else if (vr == "FD") put(double());
    else if (dicom::isStringVr(vr.c_str())) {
        std::string text;
        yyjson_arr_foreach(value, i, max, x) {
            if (i) text += '\\';
            if (yyjson_is_num(x) && std::isfinite(yyjson_get_num(x))) text += detail::shortestNumber(yyjson_get_num(x));  // IS, DS
            else if (yyjson_is_obj(x)) text += str(yyjson_obj_get(x, "Alphabetic"));  // PN
            else if (yyjson_is_str(x)) text += str(x);
            else ok = false;
        }
        out->bytes = text;
    } else {
        return false;
    }
    return ok;
}

bool fromModel(yyjson_val* dataset, OutSet* out, int depth) {
    if (!yyjson_is_obj(dataset) || depth > 32) return false;  // real specimens nest a few levels
    size_t i, max;
    yyjson_val *k, *v;
    yyjson_obj_foreach(dataset, i, max, k, v) {
        Out e;
        if (!fromModelElement(yyjson_get_str(k), v, &e, depth)) return false;
        out->push_back(std::move(e));
    }
    return true;
}

// Whether any element in the set, or in its sequences, has this value.
bool usesValue(const OutSet& set, const std::string& value) {
    for (const Out& o : set) {
        if (o.bytes == value) return true;
        for (const OutSet& item : o.items)
            if (usesValue(item, value)) return true;
    }
    return false;
}

struct Group {
    size_t layer;
    std::string cls, type;  // classification name, graphic type
    std::vector<const Feature*> features;
    std::vector<std::vector<geometry::Point>> annotations;  // points of each annotation
    std::vector<const Feature*> of;                          // the feature each came from
};

}  // namespace

FormatWriteResult writeDicom(const Document& doc, const DicomWriteOptions& options) {
    FormatWriteResult out;
    std::map<std::pair<std::string, std::string>, int> counted;  // (what, detail) -> features
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    auto count = [&](const std::string& what, const std::string& detail) { counted[{what, detail}]++; };
    using dicom::tag;

    // ---- the slide: its identity, from its file or from what the reader kept ----
    std::string studyUid, studyDate, studyTime, accession, referring, studyId, studyDescription;
    std::string patientName, patientId, birthDate, sex, refClass, refInstance, refSeries, seriesNumber = "1";
    OutSet fromSlide;  // the slide's specimen and laterality, copied as they are
    if (!options.slide.empty()) {
        const dicom::File s = dicom::parse(options.slide, true);
        const bool utf8 = dicom::text(dicom::find(s.data, tag(0x0008, 0x0005)), false).find("ISO_IR 192") != std::string::npos;
        auto t = [&](uint16_t g, uint16_t e) { return dicom::text(dicom::find(s.data, tag(g, e)), utf8); };
        refClass = t(0x0008, 0x0016);
        if (refClass != kWsiSopClass)
            throw ReadError("the slide file isn't a whole-slide image (SOP class " + refClass + ")", "bad-slide");
        const std::string imageType = t(0x0008, 0x0008);
        if (imageType.find("VOLUME") == std::string::npos)
            throw ReadError("the slide file isn't the slide's volume image (ImageType " + imageType + ")", "bad-slide");
        const std::vector<double> cols = dicom::numbers(dicom::find(s.data, tag(0x0048, 0x0006)));
        const std::vector<double> rows = dicom::numbers(dicom::find(s.data, tag(0x0048, 0x0007)));
        if (doc.slide && doc.slide->width && doc.slide->height && !cols.empty() && !rows.empty() &&
            (std::abs(cols[0] - *doc.slide->width) > 0.5 || std::abs(rows[0] - *doc.slide->height) > 0.5))
            throw ReadError("the slide file's image is " + num(cols[0]) + " x " + num(rows[0]) + ", not the slide's " +
                                num(*doc.slide->width) + " x " + num(*doc.slide->height) +
                                ": give an instance of its full-resolution image",
                            "bad-slide");
        refInstance = t(0x0008, 0x0018);
        refSeries = t(0x0020, 0x000E);
        studyUid = t(0x0020, 0x000D);
        studyDate = t(0x0008, 0x0020);
        studyTime = t(0x0008, 0x0030);
        accession = t(0x0008, 0x0050);
        referring = t(0x0008, 0x0090);
        studyId = t(0x0020, 0x0010);
        studyDescription = t(0x0008, 0x1030);
        patientName = t(0x0010, 0x0010);
        patientId = t(0x0010, 0x0020);
        birthDate = t(0x0010, 0x0030);
        sex = t(0x0010, 0x0040);
        // The Specimen module (PS3.3 C.7.6.22), which the annotations IOD allows: the same
        // specimen as the slide's, with what it is (which also tells a reader whether the
        // series' Laterality applies), and the slide's Laterality if it has one.
        OutSet specimen;
        bool whole = true;
        for (const uint16_t el : std::initializer_list<uint16_t>{0x0512, 0x0513, 0x0515, 0x0518, 0x051A, 0x0520, 0x0560})
            if (const dicom::Element* e = dicom::find(s.data, tag(0x0040, el))) {
                Out o;
                if (copied(*e, utf8, &o)) specimen.push_back(std::move(o));
                else whole = false;
            }
        if (whole) fromSlide = std::move(specimen);
        else drop("document", "specimen", "the slide file's specimen description has elements of unknown VR (an implicit VR file): not copied");
        if (const dicom::Element* e = dicom::find(s.data, tag(0x0020, 0x0060))) {
            Out o;
            if (copied(*e, utf8, &o)) fromSlide.push_back(std::move(o));
        }
    } else if (const Extra* k = extraOf(doc.extra, "dicom")) {
        const Json kept(k->json);
        if (str(kept.get("SOPClassUID")) != kAnnSopClass)
            throw ReadError("writing DICOM needs the slide's DICOM file", "needs-slide");
        yyjson_val* ri = kept.get("ReferencedImageSequence");
        yyjson_val* first = yyjson_is_arr(ri) ? yyjson_arr_get_first(ri) : nullptr;
        refClass = str(yyjson_obj_get(first, "ReferencedSOPClassUID"));
        refInstance = str(yyjson_obj_get(first, "ReferencedSOPInstanceUID"));
        yyjson_val* rs = kept.get("ReferencedSeriesSequence");
        refSeries = str(yyjson_obj_get(yyjson_is_arr(rs) ? yyjson_arr_get_first(rs) : nullptr, "SeriesInstanceUID"));
        studyUid = str(kept.get("StudyInstanceUID"));
        studyId = str(kept.get("StudyID"));
        patientName = str(kept.get("PatientName"));
        patientId = str(kept.get("PatientID"));
        if (const std::string n = str(kept.get("SeriesNumber")); !n.empty()) seriesNumber = n;
        if (yyjson_val* sp = kept.get("specimen"); sp && !fromModel(sp, &fromSlide)) {
            fromSlide.clear();
            drop("document", "specimen", "the kept specimen description isn't in DICOM's JSON model: not written");
        }
        if (refInstance.empty() || studyUid.empty())
            throw ReadError("writing DICOM needs the slide's DICOM file: the document doesn't say which image it's on",
                            "needs-slide");
    } else {
        throw ReadError("writing DICOM needs the slide's DICOM file (an instance of its full-resolution image)",
                        "needs-slide");
    }

    // ---- what DICOM has no place for ----
    foreignBlocks(doc, "dicom", drop);
    // Each class a feature uses is an annotation group, with its codes and color; the rest of
    // the class list isn't written.
    {
        std::set<std::string> used;
        for (const Layer& l : doc.layers)
            for (const Feature& f : l.features) {
                const Json props(f.properties);
                yyjson_val* cls = props.get("classification");
                used.insert(str(yyjson_is_obj(cls) ? yyjson_obj_get(cls, "name") : nullptr));
            }
        std::vector<std::string> unused, hidden, extra;
        for (const Class& c : doc.classes) {
            if (!used.count(c.name)) unused.push_back(c.name);
            else if (!c.visible) hidden.push_back(c.name);
            if (!c.extra.empty()) extra.push_back(c.name);
        }
        if (!unused.empty()) drop("document", "classes", "DICOM has no class list: classes no feature uses aren't written: " + joined(unused));
        if (!hidden.empty()) drop("document", "classes", "DICOM groups have no visibility: hidden classes written as shown: " + joined(hidden));
        if (!extra.empty()) drop("document", "classes", "other keys of classes aren't written: " + joined(extra));
    }
    // A creator is the document's in DICOM (Content Creator's Name): written when every layer
    // that names one names the same.
    std::string creator;
    {
        std::set<std::string> creators;
        for (const Layer& l : doc.layers)
            if (l.provenance && !l.provenance->creator.empty()) creators.insert(l.provenance->creator);
        if (creators.size() == 1) creator = *creators.begin();
        else if (creators.size() > 1)
            drop("document", "provenance", "DICOM has one creator for the document: the layers' creators (" +
                                               joined({creators.begin(), creators.end()}) + ") aren't written");
        for (const Layer& l : doc.layers)
            if (l.provenance && (!l.provenance->extra.empty() || !l.provenance->algorithmExtra.empty()))
                drop(l.id, "provenance", "other keys of the provenance aren't written");
    }
    for (const Extra& e : doc.extra)
        if (!vendorKey(e.key)) drop("document", "properties", "document key " + e.key);

    // ---- annotation groups: a layer's features by class and graphic type ----
    std::vector<Group> groups;
    for (size_t li = 0; li < doc.layers.size(); ++li) {
        const Layer& l = doc.layers[li];
        for (const Extra& e : l.extra)
            if (!vendorKey(e.key)) drop(l.id, "properties", "layer key " + e.key);
        const Extra* keptLayer = extraOf(l.extra, "dicom");
        const Json lk(keptLayer ? keptLayer->json : "{}");
        const std::string keptType = str(yyjson_obj_get(lk.get("group"), "GraphicType"));
        for (const Feature& f : l.features) {
            const Json props(f.properties);
            yyjson_val* cls = props.get("classification");
            const std::string className = str(yyjson_is_obj(cls) ? yyjson_obj_get(cls, "name") : nullptr);
            const std::string type = str(props.get("type"));
            const std::string hint = str(props.get("shape"));
            const bool circle = yyjson_is_num(props.get("radius"));
            for (const Extra& e : f.extra) drop(f.id, "properties", "feature key " + e.key);
            if (!str(props.get("name")).empty()) count("names", "DICOM annotations have no names");
            if (const auto others = otherProperties(props, {"dicom", "fillOpacity", "strokeWidth", "negative"});
                !others.empty())
                count("properties", "not in DICOM: " + joined(others));
            if (type == "arrow") count("type", "DICOM has no arrows: written as lines");
            if (type == "measure") count("type", "DICOM has no rulers: written as lines");
            if (hint == "spline") count("shape hint", "DICOM has no splines: written as the polygon through the points");
            if (circle) count("shape hint", "DICOM has no circles: written as ellipses");
            if (!unclosedRings(props).empty()) count("shape hint", "DICOM has no areas drawn open: written closed");
            if (yyjson_is_true(props.get("negative")))
                count("negative", "DICOM Simple annotations have no exclusions: written as ordinary regions");
            if (f.geometry.parts.size() > 1) count("multipart", "parts written as separate annotations");
            for (const auto& part : f.geometry.parts) {
                std::string gt;
                std::vector<geometry::Point> pts;
                switch (f.geometry.type) {
                case GeometryType::Point:
                case GeometryType::MultiPoint:
                    gt = "POINT";
                    pts = {part[0][0]};
                    break;
                case GeometryType::LineString:
                case GeometryType::MultiLineString:
                    gt = "POLYLINE";
                    pts = part[0];
                    break;
                default: {
                    if (part.size() > 1) count("holes", "DICOM Simple annotations have no holes: outer rings written");
                    const geometry::Ring outer = openRing(part[0]);
                    geometry::Bounds b = geometry::bounds(geometry::Shape{{}, {}, {{part[0]}}});
                    const double cx = (b.x0 + b.x1) / 2, cy = (b.y0 + b.y1) / 2, k = ellipseScale();
                    const bool aligned = outer.size() == 4 && [&] {
                        for (size_t i = 0; i < 4; ++i) {
                            const auto& p = outer[i];
                            const auto& q = outer[(i + 1) % 4];
                            if (p.x != q.x && p.y != q.y) return false;
                        }
                        return true;
                    }();
                    if (keptType == "ELLIPSE" && hint.empty() && !circle && part.size() == 1 && part[0].size() == 129) {
                        // A turned ellipse the reader made: its axes' ends from the model's ring
                        // (position 0 the major axis's end, 32 the minor's, scaled by k).
                        geometry::Point c{0, 0};
                        for (size_t i = 0; i < 128; ++i) c = {c.x + part[0][i].x / 128, c.y + part[0][i].y / 128};
                        const geometry::Point a{(part[0][0].x - c.x) / k, (part[0][0].y - c.y) / k};
                        const geometry::Point m{(part[0][32].x - c.x) / k, (part[0][32].y - c.y) / k};
                        gt = "ELLIPSE";
                        pts = {{c.x - a.x, c.y - a.y}, {c.x + a.x, c.y + a.y}, {c.x - m.x, c.y - m.y}, {c.x + m.x, c.y + m.y}};
                    } else if ((hint == "ellipse" || circle) && part.size() == 1) {
                        // The major axis's ends, then the minor axis's.
                        const double rx = (b.x1 - b.x0) / 2 / k, ry = (b.y1 - b.y0) / 2 / k;
                        gt = "ELLIPSE";
                        if (rx >= ry) pts = {{cx - rx, cy}, {cx + rx, cy}, {cx, cy - ry}, {cx, cy + ry}};
                        else pts = {{cx, cy - ry}, {cx, cy + ry}, {cx - rx, cy}, {cx + rx, cy}};
                    } else if (outer.size() == 4 && (aligned || keptType == "RECTANGLE") && keptType != "POLYGON") {
                        gt = "RECTANGLE";
                        pts = outer;
                    } else {
                        gt = "POLYGON";
                        pts = outer;
                    }
                }
                }
                auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) {
                    return g.layer == li && g.cls == className && g.type == gt;
                });
                if (it == groups.end()) {
                    groups.push_back(Group{li, className, gt, {}, {}, {}});
                    it = groups.end() - 1;
                }
                if (it->features.empty() || it->features.back() != &f) it->features.push_back(&f);
                it->annotations.push_back(std::move(pts));
                it->of.push_back(&f);
            }
        }
    }
    for (const auto& [key, n] : counted)
        drop("document", key.first, key.second + " (" + std::to_string(n) + (n == 1 ? " feature)" : " features)"));

    // ---- the groups as DICOM ----
    std::vector<OutSet> items;
    std::map<size_t, int> groupsOfLayer;
    std::map<size_t, std::set<std::string>> classesOfLayer;
    for (const Group& g : groups) {
        groupsOfLayer[g.layer]++;
        classesOfLayer[g.layer].insert(g.cls);
    }
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const Group& g = groups[gi];
        const Layer& l = doc.layers[g.layer];
        const Extra* keptLayer = extraOf(l.extra, "dicom");
        const Json lk(keptLayer ? keptLayer->json : "{}");
        yyjson_val* kg = lk.get("group");
        const bool oneToOne = groupsOfLayer[g.layer] == 1 && yyjson_is_obj(kg);
        OutSet item;
        item.push_back(Out{tag(0x0040, 0xA180), "US", binary(std::vector<uint16_t>{uint16_t(gi + 1)}), {}});
        const std::string keptUid = oneToOne ? str(yyjson_obj_get(kg, "AnnotationGroupUID")) : "";
        item.push_back(dstr(tag(0x006A, 0x0003), "UI", keptUid.empty() ? newUid() : keptUid));
        // The layer's name, or its class's when the layer has several classes.
        std::string label = classesOfLayer[g.layer].size() == 1 || g.cls.empty() ? l.name : g.cls;
        if (label.empty()) label = !g.cls.empty() ? g.cls : "Group " + std::to_string(gi + 1);
        item.push_back(dstr(tag(0x006A, 0x0005), "LO", label.substr(0, 64)));
        // Provenance: the method as the generation type (manual when there's none), and the
        // algorithm, as the reader kept it while its name and version are the same, else new.
        const Provenance* prov = l.provenance ? &*l.provenance : nullptr;
        std::string gen = prov ? prov->method : "";
        for (char& ch : gen) ch = detail::asciiUpper(static_cast<unsigned char>(ch));
        item.push_back(dstr(tag(0x006A, 0x0007), "CS", gen.empty() ? "MANUAL" : gen));
        if ((prov && prov->hasAlgorithm) || (!gen.empty() && gen != "MANUAL")) {
            const std::string name = prov && prov->hasAlgorithm ? prov->algorithmName : "unknown";
            const std::string version = prov && prov->hasAlgorithm && !prov->algorithmVersion.empty() ? prov->algorithmVersion
                                                                                                       : "unknown";
            yyjson_val* algo = oneToOne ? yyjson_obj_get(kg, "AnnotationGroupAlgorithmIdentificationSequence") : nullptr;
            yyjson_val* first = yyjson_is_arr(algo) ? yyjson_arr_get_first(algo) : nullptr;
            Out e;
            if (!(first && str(yyjson_obj_get(first, "AlgorithmName")) == name &&
                  str(yyjson_obj_get(first, "AlgorithmVersion")) == version &&
                  keptElement("AnnotationGroupAlgorithmIdentificationSequence", algo, &e)))
                e = dseq(tag(0x006A, 0x0008), {{dseq(tag(0x0066, 0x002F), {code("algorithm", "99WSIANN", "Algorithm")}),
                                                 dstr(tag(0x0066, 0x0031), "LO", version.substr(0, 64)),
                                                 dstr(tag(0x0066, 0x0036), "LO", name.substr(0, 64))}});
            item.push_back(e);
        }
        // Codes: the class's (model.md, "Codes"); a local one for what it doesn't have: the
        // category "Annotation", and a type made from the class's name (or the label).
        const Class* klass = classNamed(doc, g.cls);
        if (klass && klass->category) item.push_back(dseq(tag(0x006A, 0x0009), {code(*klass->category)}));
        else item.push_back(dseq(tag(0x006A, 0x0009), {code("annotation", "99WSIANN", "Annotation")}));
        if (klass && klass->code) {
            item.push_back(dseq(tag(0x006A, 0x000A), {code(*klass->code)}));
        } else {
            const std::string meaning = g.cls.empty() ? label : g.cls;
            item.push_back(dseq(tag(0x006A, 0x000A), {code(meaning.substr(0, 64), "99WSIANN", meaning)}));
        }
        if (klass && !klass->modifiers.empty()) {
            std::vector<OutSet> ms;
            for (const Code& m : klass->modifiers) ms.push_back(code(m));
            item.push_back(dseq(tag(0x006A, 0x000B), std::move(ms)));
        }
        item.push_back(Out{tag(0x006A, 0x000C), "UL", binary(std::vector<uint32_t>{uint32_t(g.annotations.size())}), {}});
        item.push_back(dstr(tag(0x006A, 0x000D), "CS", "YES"));
        // Annotation Applies to All Z Planes (006A,000F) only with 3D coordinates; these are 2D.
        item.push_back(dstr(tag(0x0070, 0x0023), "CS", g.type));

        // Color: the class's, else the layer's; features' own colors are lost.
        const Rgb color = klass && klass->color ? *klass->color : l.color;
        bool own = false, differ = false;
        for (const Feature* f : g.features) {
            const Json p(f->properties);
            Rgb c;
            if (rgbOf(p.get("color"), &c)) {
                own = true;
                differ = differ || !(c == color);
            }
        }
        if (own && differ) drop(l.id, "color", "DICOM colors annotation groups, not annotations: features' own colors not written");
        item.push_back(Out{tag(0x0062, 0x000D), "US", binary(rgbToLab(color)), {}});

        // Coordinates: floats when every one is exactly a float, else doubles.
        std::vector<double> values;
        for (const auto& a : g.annotations)
            for (const geometry::Point& p : a) {
                values.push_back(p.x);
                values.push_back(p.y);
            }
        const bool floats = std::all_of(values.begin(), values.end(), [](double v) { return double(float(v)) == v; });
        if (floats) {
            std::vector<float> fv;
            fv.reserve(values.size());
            for (double v : values) fv.push_back(float(v));  // exact: checked above
            item.push_back(Out{tag(0x0066, 0x0016), "OF", binary(fv), {}});
        } else {
            item.push_back(Out{tag(0x0066, 0x0022), "OD", binary(values), {}});
        }
        if (g.type == "POLYLINE" || g.type == "POLYGON") {
            std::vector<uint32_t> index;
            uint32_t at = 1;
            for (const auto& a : g.annotations) {
                index.push_back(at);
                at += uint32_t(a.size() * 2);
            }
            item.push_back(Out{tag(0x0066, 0x0040), "OL", binary(index), {}});
        }

        // Measurements the reader kept, with their definitions, when the group is the layer's.
        if (oneToOne) {
            yyjson_val* defs = lk.get("measurements");
            std::vector<OutSet> ms;
            size_t di, dmax;
            yyjson_val* def;
            std::vector<std::string> names;
            yyjson_arr_foreach(defs, di, dmax, def) {
                yyjson_val* cn = yyjson_obj_get(def, "ConceptNameCodeSequence");
                std::string name = str(yyjson_obj_get(yyjson_is_arr(cn) ? yyjson_arr_get_first(cn) : nullptr, "CodeMeaning"));
                if (name.empty()) name = "measurement";
                std::string unique = name;
                for (int k = 2; std::find(names.begin(), names.end(), unique) != names.end(); ++k)
                    unique = name + " (" + std::to_string(k) + ")";
                names.push_back(unique);
                std::vector<float> vals;
                std::vector<uint32_t> which;
                for (size_t ai = 0; ai < g.of.size(); ++ai) {
                    const Json p(g.of[ai]->properties);
                    yyjson_val* v = yyjson_obj_get(yyjson_obj_get(p.get("dicom"), "measurements"), unique.c_str());
                    if (yyjson_is_num(v)) {
                        vals.push_back(float(yyjson_get_num(v)));
                        which.push_back(uint32_t(ai + 1));
                    }
                }
                if (vals.empty()) continue;
                OutSet m = fromKept(def);
                OutSet valueItem{Out{tag(0x0066, 0x0125), "OF", binary(vals), {}}};
                if (which.size() != g.of.size()) valueItem.push_back(Out{tag(0x006A, 0x0011), "OL", binary(which), {}});
                m.push_back(dseq(tag(0x0066, 0x0132), {valueItem}));
                ms.push_back(m);
            }
            if (!ms.empty()) item.push_back(dseq(tag(0x0066, 0x0121), ms));
        }
        items.push_back(std::move(item));
    }

    // ---- the instance ----
    std::string date = options.contentDate, time = options.contentTime;
    if (date.empty() || time.empty()) {
        const std::time_t now = std::time(nullptr);
        std::tm utc{};
#ifdef _WIN32
        gmtime_s(&utc, &now);
#else
        gmtime_r(&now, &utc);
#endif
        char d[16], t[16];
        std::strftime(d, sizeof d, "%Y%m%d", &utc);
        std::strftime(t, sizeof t, "%H%M%S", &utc);
        if (date.empty()) date = d;
        if (time.empty()) time = t;
    }
    const std::string sop = options.sopInstanceUid.empty() ? newUid() : options.sopInstanceUid;
    const std::string series = options.seriesInstanceUid.empty() ? newUid() : options.seriesInstanceUid;
    OutSet ds{
        dstr(tag(0x0008, 0x0005), "CS", "ISO_IR 192"),
        dstr(tag(0x0008, 0x0016), "UI", kAnnSopClass),
        dstr(tag(0x0008, 0x0018), "UI", sop),
        dstr(tag(0x0008, 0x0020), "DA", studyDate),
        dstr(tag(0x0008, 0x0023), "DA", date),
        dstr(tag(0x0008, 0x0030), "TM", studyTime),
        dstr(tag(0x0008, 0x0033), "TM", time),
        dstr(tag(0x0008, 0x0050), "SH", accession),
        dstr(tag(0x0008, 0x0060), "CS", "ANN"),
        dstr(tag(0x0008, 0x0070), "LO", "WSILabs"),
        dstr(tag(0x0008, 0x0090), "PN", referring),
        dstr(tag(0x0008, 0x1090), "LO", "wsi-annotations"),
        dstr(tag(0x0010, 0x0010), "PN", patientName),
        dstr(tag(0x0010, 0x0020), "LO", patientId),
        dstr(tag(0x0010, 0x0030), "DA", birthDate),
        dstr(tag(0x0010, 0x0040), "CS", sex),
        dstr(tag(0x0018, 0x1000), "LO", "1"),
        dstr(tag(0x0018, 0x1020), "LO", libraryVersion()),
        dstr(tag(0x0020, 0x000D), "UI", studyUid),
        dstr(tag(0x0020, 0x000E), "UI", series),
        dstr(tag(0x0020, 0x0010), "SH", studyId),
        dstr(tag(0x0020, 0x0011), "IS", seriesNumber),
        dstr(tag(0x0020, 0x0013), "IS", "1"),
        dstr(tag(0x0048, 0x0301), "CS", "VOLUME"),
        dstr(tag(0x006A, 0x0001), "CS", "2D"),
        dseq(tag(0x006A, 0x0002), items),
        dstr(tag(0x0070, 0x0080), "CS", "ANNOTATIONS"),
        dstr(tag(0x0070, 0x0081), "LO", "Annotations written by wsi-annotations"),
        dstr(tag(0x0070, 0x0084), "PN", creator),
    };
    if (!studyDescription.empty()) ds.push_back(dstr(tag(0x0008, 0x1030), "LO", studyDescription));
    for (Out& o : fromSlide) ds.push_back(std::move(o));
    // Our local codes' scheme, named for readers (PS3.3 C.12.1.1.4; "99" marks a local one).
    if (std::any_of(items.begin(), items.end(), [](const OutSet& g) { return usesValue(g, "99WSIANN"); }))
        ds.push_back(dseq(tag(0x0008, 0x0110), {{dstr(tag(0x0008, 0x0102), "SH", "99WSIANN"),
                                                  dstr(tag(0x0008, 0x0115), "ST", "wsi-annotations local codes"),
                                                  dstr(tag(0x0008, 0x0116), "ST", "WSILabs")}}));
    OutSet ref{dstr(tag(0x0008, 0x1150), "UI", refClass.empty() ? kWsiSopClass : refClass),
               dstr(tag(0x0008, 0x1155), "UI", refInstance)};
    ds.push_back(dseq(tag(0x0008, 0x1140), {ref}));
    if (!refSeries.empty())
        ds.push_back(dseq(tag(0x0008, 0x1115), {{dseq(tag(0x0008, 0x114A), {ref}), dstr(tag(0x0020, 0x000E), "UI", refSeries)}}));
    OutSet meta{
        Out{tag(0x0002, 0x0001), "OB", std::string("\x00\x01", 2), {}},
        dstr(tag(0x0002, 0x0002), "UI", kAnnSopClass),
        dstr(tag(0x0002, 0x0003), "UI", sop),
        dstr(tag(0x0002, 0x0010), "UI", "1.2.840.10008.1.2.1"),
        dstr(tag(0x0002, 0x0012), "UI", kImplementationUid),
        dstr(tag(0x0002, 0x0013), "SH", "WSIANNOTATIONS"),
    };
    out.text = dicom::write(std::move(meta), std::move(ds));
    return out;
}

}  // namespace wsiannotations
