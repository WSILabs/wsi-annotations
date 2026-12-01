// Aperio and NDPA readers: corpus/tools/reference_reader.py's rules (formats.md, "Reading")
// in C++. Format properties are kept as JSON under "aperio" / "ndpa".
#include "wsiannotations/formats.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "pugixml.hpp"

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
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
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
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

double toNumber(const char* text, bool* ok) {
    char* end = nullptr;
    const double v = std::strtod(text, &end);
    *ok = end != text && std::isfinite(v);
    return v;
}

// openscope-qt's ring: 128 segments from east, clockwise on screen (y down), scaled so the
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
    size_t i = 0;
    if (data.size() >= 3 && static_cast<unsigned char>(data[0]) == 0xEF && static_cast<unsigned char>(data[1]) == 0xBB &&
        static_cast<unsigned char>(data[2]) == 0xBF)
        i = 3;
    while (i < data.size() && std::isspace(static_cast<unsigned char>(data[i]))) ++i;
    if (i >= data.size()) return Format::Unknown;
    if (data[i] == '{' || data[i] == '[') return Format::Json;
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
        while (end < data.size() && (std::isalnum(static_cast<unsigned char>(data[end])) || data[end] == '_' || data[end] == ':'))
            ++end;
        const std::string_view root = data.substr(lt + 1, end - lt - 1);
        if (root == "Annotations") {
            // Aperio's vertices are <Vertex>, HALO's <V>: whichever comes first.
            for (size_t p = data.find("<V", end); p != std::string_view::npos; p = data.find("<V", p + 2)) {
                const char next = p + 2 < data.size() ? data[p + 2] : '\0';
                if (next == '/' || next == '>' || std::isspace(static_cast<unsigned char>(next))) return Format::Halo;
                if (data.substr(p, 7) == "<Vertex") return Format::Aperio;
            }
            return Format::Aperio;
        }
        if (root == "annotations") return Format::Ndpa;
        if (root == "ASAP_Annotations") return Format::Asap;
        return Format::Unknown;
    }
    return Format::Unknown;
}

const char* formatName(Format f) {
    switch (f) {
    case Format::Json: return "json";
    case Format::Aperio: return "aperio";
    case Format::Ndpa: return "ndpa";
    case Format::Halo: return "halo";
    case Format::Asap: return "asap";
    default: return "unknown";
    }
}

ReadResult readAnnotations(std::string_view data, const ReadOptions& options) {
    switch (detectFormat(data)) {
    case Format::Json: {
        ReadResult r = readJson(data, options);
        applySlide(&r.document, options, &r.issues);
        return r;
    }
    case Format::Aperio: return readAperio(data, options);
    case Format::Ndpa: return readNdpa(data, options);
    case Format::Halo: return readHalo(data, options);
    case Format::Asap: return readAsap(data, options);
    default:
        throw ReadError("not a format this library reads: canonical JSON, GeoJSON, Aperio XML, HALO XML, ASAP XML or NDPA",
                        "unknown-format");
    }
}

// ---- shared by the Aperio and HALO readers -------------------------------------------------

namespace {

// A region, before negative regions have found their hosts.
struct Pending {
    Feature f;
    std::string name, hint;  // its text, and "shape":"ellipse" when it was one
    Obj props;               // type, classification, color, ...
    Obj vendor;              // what the format keeps, under its key
    std::vector<std::string> holes;
    bool negative = false;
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
// features, in order, with their properties: name, shape, the rest, and the format's own.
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
    Document& doc = r.document;
    doc.extra.push_back({"aperio", Obj().add("attributes", attributes(root)).json()});

    // MicronsPerPixel, unless the slide says.
    if (const pugi::xml_attribute mpp = root.attribute("MicronsPerPixel")) {
        bool ok = false;
        const double v = toNumber(mpp.value(), &ok);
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
                const double px = toNumber(vx.attribute("X").value(), &okx), py = toNumber(vx.attribute("Y").value(), &oky);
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
                f.geometry = makeGeometry(GeometryType::Polygon, {closedRing(v)});
            }
            for (const pugi::xml_node at : reg.child("Attributes").children("Attribute")) {
                const auto col = columns.find(at.attribute("Name").value());
                const std::string value = at.attribute("Value").value();
                if (col == columns.end()) continue;
                if (col->second == "Class" && !value.empty()) {
                    pf.props.add("classification", Obj().str("name", value).json());
                } else if (col->second == "Color" && value.size() == 7 && value[0] == '#') {
                    const unsigned long rgb = std::strtoul(value.c_str() + 1, nullptr, 16);
                    pf.props.add("color", "[" + std::to_string((rgb >> 16) & 255) + "," + std::to_string((rgb >> 8) & 255) +
                                              "," + std::to_string(rgb & 255) + "]");
                }
            }
            pending.push_back(std::move(pf));
        }

        assemble(pending, "aperio", &layer);
        doc.layers.push_back(std::move(layer));
    }
    uniqueIds(&r);
    return r;
}

// ---- HALO XML --------------------------------------------------------------------------------

ReadResult readHalo(std::string_view xml, const ReadOptions& options) {
    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("Annotations");
    if (!root) throw ReadError("not HALO XML: no <Annotations>", "not-a-document");
    ReadResult r;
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
                const double px = toNumber(vx.attribute("X").value(), &okx), py = toNumber(vx.attribute("Y").value(), &oky);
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
            } else {
                if (kind != "Polygon")
                    warn(&r.issues, "unknown-type", "region " + fid + " has unknown Type " + kind + "; read by its vertices", lpath);
                // Closed (last vertex the first) is an area; open is a line, as HALO draws it.
                f.geometry = closedPath ? makeGeometry(GeometryType::Polygon, {v}) : makeGeometry(GeometryType::LineString, {v});
            }
            pending.push_back(std::move(pf));
        }
        assemble(pending, "halo", &layer);
        doc.layers.push_back(std::move(layer));
    }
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

std::string rgbJson(Rgb c) {
    return "[" + std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b) + "]";
}

}  // namespace

ReadResult readAsap(std::string_view xml, const ReadOptions& options) {
    const pugi::xml_document x = parseXml(xml);
    const pugi::xml_node root = x.child("ASAP_Annotations");
    if (!root) throw ReadError("not ASAP XML: no <ASAP_Annotations>", "not-a-document");
    ReadResult r;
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
            const double px = toNumber(c.attribute("X").value(), &okx), py = toNumber(c.attribute("Y").value(), &oky);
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
    auto px = [&](const char* xs, const char* ys, bool* ok) {
        bool okx = false, oky = false;
        const double xn = toNumber(xs, &okx), yn = toNumber(ys, &oky);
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
            props.add("color", "[" + std::to_string((rgb >> 16) & 255) + "," + std::to_string((rgb >> 8) & 255) + "," +
                                   std::to_string(rgb & 255) + "]");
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
            const double rn = toNumber(ann.child_value("radius"), &rok);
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
    uniqueIds(&r);
    return r;
}

}  // namespace wsiannotations
