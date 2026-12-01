// Aperio and NDPA writers (formats.md, "Writing"). What the readers kept under "aperio" /
// "ndpa" is restored, so a vendor file read and written back is the same file in substance;
// what a format can't hold is reported as a Drop.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "pugixml.hpp"
#include "wsiannotations/formats.hpp"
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
std::string num(double v) {
    char buf[400];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed);
    return std::string(buf, r.ptr);
}

std::string fixed(double v, int digits) {
    std::ostringstream o;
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

bool rgbOf(yyjson_val* v, Rgb* out) {
    if (!yyjson_is_arr(v) || yyjson_arr_size(v) < 3) return false;
    *out = {uint8_t(yyjson_get_num(yyjson_arr_get(v, 0))), uint8_t(yyjson_get_num(yyjson_arr_get(v, 1))),
            uint8_t(yyjson_get_num(yyjson_arr_get(v, 2)))};
    return true;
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

// Properties every writer understands; the rest are reported when a format can't hold them.
bool known(const std::string& key, std::initializer_list<const char*> more) {
    for (const char* k : {"name", "description", "classification", "color", "type", "shape", "radius"})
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

FormatWriteResult writeAperio(const Document& doc) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    pugi::xml_document x;
    pugi::xml_node root = x.append_child("Annotations");
    const Extra* docAperio = extraOf(doc.extra, "aperio");
    if (docAperio) restoreAttributes(root, Json(docAperio->json).get("attributes"));
    const double mpp = doc.slide && doc.slide->mppX ? *doc.slide->mppX : 0;
    if (mpp > 0) setAttribute(root, "MicronsPerPixel", fixed(mpp, 6));

    if (!doc.classes.empty()) drop("document", "classes", "Aperio has no class list; each feature's class is a region attribute");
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
            if (yyjson_val* c = props.get("classification"); yyjson_is_obj(c) && !str(yyjson_obj_get(c, "name")).empty())
                extra.push_back({"Class", str(yyjson_obj_get(c, "name"))});
            if (Rgb c; rgbOf(props.get("color"), &c)) extra.push_back({"Color", hexColor(c)});
            if (const auto others = otherProperties(props, {"aperio", "negative"}); !others.empty())
                drop(f.id, "properties", "not in Aperio: " + joined(others));
            for (const Extra& e : f.extra) drop(f.id, "properties", "feature key " + e.key);
            if (f.geometry.parts.size() > 1)
                drop(f.id, "multipart", std::to_string(f.geometry.parts.size()) + " parts written as separate regions");
            if (hint == "square") drop(f.id, "shape hint", "Aperio has no square: written as a rectangle");
            if (hint == "spline") drop(f.id, "shape hint", "Aperio has no spline: written as the polygon through its points");
            if (circle) drop(f.id, "shape hint", "Aperio has no circle: written as an ellipse, read back with the ellipse hint");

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
                size_t holeIndex = 0;
                for (const auto& part : f.geometry.parts) {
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
                        // The type it was read with, when that still fits; else rectangle or freehand.
                        const std::string t = keptType == "0" || (keptType == "1" && rect) ? keptType : rect ? "1" : "0";
                        geometry::Ring closedOuter = outer;
                        closedOuter.push_back(outer.front());
                        region(kept, want, t, name, negative, outer, t == "1" ? openLength(closedOuter) : openLength(outer),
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
                            region(hk, "", "0", holeName, true, ring, openLength(ring), std::abs(geometry::ringArea(ring)), {});
                        }
                    }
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

FormatWriteResult writeNdpa(const Document& doc, const std::optional<Slide>& slideOverride) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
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
            Rgb color = l.color;
            rgbOf(props.get("color"), &color);
            if (const auto others = otherProperties(props, {"ndpa", "negative"}); !others.empty())
                drop(f.id, "properties", "not in NDPA: " + joined(others));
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

FormatWriteResult writeAsap(const Document& doc) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    foreignBlocks(doc, "asap", drop);
    if (!doc.classes.empty()) drop("document", "classes", "ASAP has no class list; its groups are the layers");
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
        Rgb own = l.color;
        const bool hasOwn = rgbOf(props.get("color"), &own);
        std::string color = hexColor(own);
        if (group != "None") {
            if (hasOwn && !(own.r == l.color.r && own.g == l.color.g && own.b == l.color.b))
                drop(f.id, "color", "ASAP draws an annotation in a group in the group's color");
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

FormatWriteResult writeGeojson(const Document& doc, bool pretty) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    if (doc.layers.size() > 1)
        drop("document", "layers", "GeoJSON has no layers: " + std::to_string(doc.layers.size()) + " merged, in order");
    else if (doc.layers.size() == 1)
        drop("document", "layers", "GeoJSON has no layers: layer " + doc.layers[0].id + "'s name and style aren't written");
    if (!doc.classes.empty()) drop("document", "classes", "GeoJSON has no class list; features keep their classification");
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
    size_t li = 0;
    yyjson_val* l;
    yyjson_arr_iter it = yyjson_arr_iter_with(layers);
    while ((l = yyjson_arr_iter_next(&it))) {
        const Rgb c = doc.layers[li++].color;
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
            // QuPath imports only what has an objectType; plain readers keep the look.
            if (!yyjson_mut_obj_get(props, "objectType")) yyjson_mut_obj_add_str(m.get(), props, "objectType", "annotation");
            if (!yyjson_mut_obj_get(props, "color") && !yyjson_mut_obj_get(props, "classification")) {
                yyjson_mut_val* rgb = yyjson_mut_arr(m.get());
                for (int v : {int(c.r), int(c.g), int(c.b)}) yyjson_mut_arr_add_int(m.get(), rgb, v);
                yyjson_mut_obj_add_val(m.get(), props, "color", rgb);
            }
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

FormatWriteResult writeHistomicstk(const Document& doc) {
    FormatWriteResult out;
    auto drop = [&](std::string where, std::string what, std::string detail) {
        out.drops.push_back({std::move(where), std::move(what), std::move(detail)});
    };
    foreignBlocks(doc, "histomicstk", drop);
    if (!doc.classes.empty()) drop("document", "classes", "HistomicsTK has no class list; elements keep their class as group");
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
                Rgb own = l.color;
                const bool hasOwn = rgbOf(props.get("color"), &own);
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
                        char a[32];
                        std::snprintf(a, sizeof a, "%g", opacity);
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

}  // namespace wsiannotations
