// Well-known binary (OGC Simple Features / ISO 19125): geometry in and out of the library
// without GeoJSON text, as shapely, GEOS, PostGIS and GDAL exchange it. 2D; Z and M are read
// and dropped. Read through readGeometry, so WKB loads exactly what GeoJSON would.
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "wsiannotations/json.hpp"
#include "yyjson.h"

namespace wsiannotations {

namespace {

constexpr uint32_t kEwkbZ = 0x80000000u, kEwkbM = 0x40000000u, kEwkbSrid = 0x20000000u;

class WkbReader {
public:
    explicit WkbReader(std::string_view data) : d_(data) {}

    // One geometry as a GeoJSON geometry object in m; top: a Multi* member when false.
    yyjson_mut_val* geometry(yyjson_mut_doc* m, uint32_t wantMember = 0) {
        const bool little = byte() == 1;
        little_ = little;
        uint32_t type = u32();
        int dims = 2;
        if (type & (kEwkbZ | kEwkbM | kEwkbSrid)) {  // PostGIS's extended WKB
            dims += (type & kEwkbZ ? 1 : 0) + (type & kEwkbM ? 1 : 0);
            if (type & kEwkbSrid) (void)u32();
            type &= 0x0FFFFFFFu;
        } else if (type >= 1000 && type < 4000) {  // ISO: +1000 Z, +2000 M, +3000 ZM
            dims += type >= 3000 ? 2 : 1;
            type %= 1000;
        }
        if (wantMember && type != wantMember) fail("a multi-geometry's member is the wrong type");
        static const char* names[] = {"", "Point", "LineString", "Polygon", "MultiPoint", "MultiLineString", "MultiPolygon"};
        if (type == 7) fail("a GeometryCollection: not in the model");
        if (type < 1 || type > 6) fail("unknown geometry type " + std::to_string(type));
        yyjson_mut_val* g = yyjson_mut_obj(m);
        yyjson_mut_obj_add_str(m, g, "type", names[type]);
        yyjson_mut_val* coords = nullptr;
        switch (type) {
        case 1: coords = point(m, dims); break;
        case 2: coords = points(m, dims); break;
        case 3: coords = rings(m, dims); break;
        default: {
            const uint32_t n = count(1 + 4);
            coords = yyjson_mut_arr(m);
            for (uint32_t i = 0; i < n; ++i) {
                yyjson_mut_val* member = geometry(m, type - 3);
                yyjson_mut_arr_append(coords, yyjson_mut_obj_get(member, "coordinates"));
            }
        }
        }
        yyjson_mut_obj_add_val(m, g, "coordinates", coords);
        return g;
    }

    bool done() const { return at_ == d_.size(); }

private:
    [[noreturn]] static void fail(const std::string& why) { throw ReadError("WKB: " + why, "bad-geometry"); }

    void need(size_t n) const {
        if (d_.size() - at_ < n) fail("ends early");
    }
    uint8_t byte() {
        need(1);
        const uint8_t b = uint8_t(d_[at_++]);
        if (b > 1) fail("not WKB (byte order " + std::to_string(b) + ")");
        return b;
    }
    uint64_t raw(int n) {
        need(size_t(n));
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) {
            const uint64_t b = uint8_t(d_[at_ + size_t(i)]);
            v |= little_ ? b << (8 * i) : b << (8 * (n - 1 - i));
        }
        at_ += size_t(n);
        return v;
    }
    uint32_t u32() { return uint32_t(raw(4)); }
    double f64() {
        const uint64_t bits = raw(8);
        double v;
        std::memcpy(&v, &bits, 8);
        return v;
    }
    // A count of items at least `each` bytes long, checked against what's left first.
    uint32_t count(size_t each) {
        const uint32_t n = u32();
        if (each && n > (d_.size() - at_) / each) fail("a count longer than the data");
        return n;
    }

    yyjson_mut_val* point(yyjson_mut_doc* m, int dims) {
        const double x = f64(), y = f64();
        for (int k = 2; k < dims; ++k) (void)f64();
        if (std::isnan(x) && std::isnan(y)) fail("an empty point: not in the model");
        if (!std::isfinite(x) || !std::isfinite(y)) fail("a coordinate that isn't a finite number");
        yyjson_mut_val* p = yyjson_mut_arr(m);
        yyjson_mut_arr_add_real(m, p, x);
        yyjson_mut_arr_add_real(m, p, y);
        return p;
    }
    yyjson_mut_val* points(yyjson_mut_doc* m, int dims) {
        const uint32_t n = count(size_t(8 * dims));
        yyjson_mut_val* a = yyjson_mut_arr(m);
        for (uint32_t i = 0; i < n; ++i) yyjson_mut_arr_append(a, point(m, dims));
        return a;
    }
    yyjson_mut_val* rings(yyjson_mut_doc* m, int dims) {
        const uint32_t n = count(4);
        yyjson_mut_val* a = yyjson_mut_arr(m);
        for (uint32_t i = 0; i < n; ++i) yyjson_mut_arr_append(a, points(m, dims));
        return a;
    }

    std::string_view d_;
    size_t at_ = 0;
    bool little_ = true;
};

void put32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(char((v >> (8 * i)) & 0xFF));
}
void putPoint(std::string& out, const geometry::Point& p) {
    for (double v : {p.x, p.y}) {
        uint64_t bits;
        std::memcpy(&bits, &v, 8);
        for (int i = 0; i < 8; ++i) out.push_back(char((bits >> (8 * i)) & 0xFF));
    }
}
void putHeader(std::string& out, uint32_t type) {
    out.push_back(1);  // little-endian
    put32(out, type);
}
void putPart(std::string& out, GeometryType single, const std::vector<std::vector<geometry::Point>>& lists) {
    switch (single) {
    case GeometryType::Point:
        putHeader(out, 1);
        putPoint(out, lists.at(0).at(0));
        break;
    case GeometryType::LineString:
        putHeader(out, 2);
        put32(out, uint32_t(lists.at(0).size()));
        for (const auto& p : lists.at(0)) putPoint(out, p);
        break;
    default:
        putHeader(out, 3);
        put32(out, uint32_t(lists.size()));
        for (const auto& ring : lists) {
            put32(out, uint32_t(ring.size()));
            for (const auto& p : ring) putPoint(out, p);
        }
    }
}

}  // namespace

Geometry readWkb(std::string_view data) {
    WkbReader r(data);
    std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> m(yyjson_mut_doc_new(nullptr), yyjson_mut_doc_free);
    yyjson_mut_doc_set_root(m.get(), r.geometry(m.get()));
    if (!r.done()) throw ReadError("WKB: bytes left after the geometry", "bad-geometry");
    size_t len = 0;
    char* s = yyjson_mut_write(m.get(), 0, &len);
    if (!s) throw ReadError("WKB: could not convert", "bad-geometry");
    std::string text(s, len);
    std::free(s);
    return readGeometry(text);
}

std::string writeWkb(const Geometry& g) {
    std::string out;
    switch (g.type) {
    case GeometryType::Point: putPart(out, GeometryType::Point, g.parts.at(0)); break;
    case GeometryType::LineString: putPart(out, GeometryType::LineString, g.parts.at(0)); break;
    case GeometryType::Polygon: putPart(out, GeometryType::Polygon, g.parts.at(0)); break;
    case GeometryType::MultiPoint:
    case GeometryType::MultiLineString:
    case GeometryType::MultiPolygon: {
        const GeometryType single = g.type == GeometryType::MultiPoint        ? GeometryType::Point
                                    : g.type == GeometryType::MultiLineString ? GeometryType::LineString
                                                                              : GeometryType::Polygon;
        putHeader(out, g.type == GeometryType::MultiPoint ? 4 : g.type == GeometryType::MultiLineString ? 5 : 6);
        put32(out, uint32_t(g.parts.size()));
        for (const auto& part : g.parts) putPart(out, single, part);
        break;
    }
    }
    return out;
}

}  // namespace wsiannotations
