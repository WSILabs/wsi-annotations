// Well-known text (OGC Simple Features / ISO 19125): geometry as shapely, GEOS, PostGIS and
// QGIS print it. 2D; Z and M are read and dropped. Read through readGeometry, so WKT loads
// exactly what GeoJSON would.
#include <cctype>
#include <charconv>
#include <cstring>
#include <string>

#include "wsiannotations/json.hpp"

namespace wsiannotations {

namespace {

class WktReader {
public:
    explicit WktReader(std::string_view s) : s_(s) {}

    // The whole text as a GeoJSON geometry object.
    std::string geometry() {
        skipSpace();
        // PostGIS's extended WKT: "SRID=4326;" before the geometry. Pixels have no CRS.
        if (s_.size() - at_ >= 5 && upper(s_.substr(at_, 5)) == "SRID=") {
            at_ += 5;
            while (at_ < s_.size() && s_[at_] != ';') ++at_;
            if (at_ == s_.size()) fail("SRID= without a ;");
            ++at_;
        }
        std::string word = upper(name());
        // A dimension: a separate Z, M or ZM, or glued on (POINTZ).
        for (const char* suffix : {"ZM", "Z", "M"}) {
            const size_t n = std::strlen(suffix);
            if (word.size() > n && word.compare(word.size() - n, n, suffix) == 0 && known(word.substr(0, word.size() - n))) {
                word.resize(word.size() - n);
                break;
            }
        }
        if (word == "GEOMETRYCOLLECTION") fail("a GeometryCollection: not in the model");
        if (!known(word)) fail(word.empty() ? "no geometry type" : "unknown geometry type " + word);
        skipSpace();
        if (at_ < s_.size() && std::isalpha(uint8_t(s_[at_]))) {
            const std::string next = upper(name());
            if (next == "EMPTY") return empty(word);
            if (next != "Z" && next != "M" && next != "ZM") fail("unexpected " + next);
            skipSpace();
            if (at_ < s_.size() && std::isalpha(uint8_t(s_[at_]))) {
                if (upper(name()) != "EMPTY") fail("unexpected text after the dimension");
                return empty(word);
            }
        }
        std::string out = "{\"type\":\"" + pretty(word) + "\",\"coordinates\":";
        if (word == "POINT") out += point();
        else if (word == "LINESTRING") out += list(&WktReader::coord);
        else if (word == "POLYGON") out += list(&WktReader::ring);
        else if (word == "MULTIPOINT") out += list(&WktReader::memberPoint);
        else if (word == "MULTILINESTRING") out += list(&WktReader::ring);
        else out += list(&WktReader::polygon);
        out += "}";
        skipSpace();
        if (at_ != s_.size()) fail("text left after the geometry");
        return out;
    }

private:
    [[noreturn]] static void fail(const std::string& why) { throw ReadError("WKT: " + why, "bad-geometry"); }

    static std::string upper(std::string_view w) {
        std::string u(w);
        for (char& c : u) c = char(std::toupper(uint8_t(c)));
        return u;
    }
    static bool known(const std::string& w) {
        return w == "POINT" || w == "LINESTRING" || w == "POLYGON" || w == "MULTIPOINT" || w == "MULTILINESTRING" ||
               w == "MULTIPOLYGON" || w == "GEOMETRYCOLLECTION";
    }
    static std::string pretty(const std::string& w) {
        if (w == "POINT") return "Point";
        if (w == "LINESTRING") return "LineString";
        if (w == "POLYGON") return "Polygon";
        if (w == "MULTIPOINT") return "MultiPoint";
        if (w == "MULTILINESTRING") return "MultiLineString";
        return "MultiPolygon";
    }
    std::string empty(const std::string& word) {
        if (word.compare(0, 5, "MULTI") != 0) fail("an empty " + pretty(word) + ": not in the model");
        skipSpace();
        if (at_ != s_.size()) fail("text left after the geometry");
        return "{\"type\":\"" + pretty(word) + "\",\"coordinates\":[]}";
    }

    void skipSpace() {
        while (at_ < s_.size() && std::isspace(uint8_t(s_[at_]))) ++at_;
    }
    std::string_view name() {
        const size_t from = at_;
        while (at_ < s_.size() && std::isalpha(uint8_t(s_[at_]))) ++at_;
        return s_.substr(from, at_ - from);
    }
    bool take(char c) {
        skipSpace();
        if (at_ < s_.size() && s_[at_] == c) {
            ++at_;
            return true;
        }
        return false;
    }
    void expect(char c) {
        if (!take(c)) fail(std::string("expected '") + c + "'" + (at_ < s_.size() ? "" : " (the text ends early)"));
    }

    // A number, as JSON wants it: no leading +, a digit on each side of the point. Anything
    // that isn't a finite decimal (nan, inf) is refused here.
    bool number(std::string* out) {
        skipSpace();
        size_t i = at_;
        std::string n;
        if (i < s_.size() && (s_[i] == '+' || s_[i] == '-')) {
            if (s_[i] == '-') n += '-';
            ++i;
        }
        size_t digits = 0;
        while (i < s_.size() && std::isdigit(uint8_t(s_[i]))) n += s_[i++], ++digits;
        if (i < s_.size() && s_[i] == '.') {
            if (!digits) n += '0';
            n += s_[i++];
            size_t frac = 0;
            while (i < s_.size() && std::isdigit(uint8_t(s_[i]))) n += s_[i++], ++frac;
            if (!frac) n += '0';
            digits += frac;
        }
        if (!digits) return false;
        if (i < s_.size() && (s_[i] == 'e' || s_[i] == 'E')) {
            n += 'e';
            ++i;
            if (i < s_.size() && (s_[i] == '+' || s_[i] == '-')) n += s_[i++];
            size_t exp = 0;
            while (i < s_.size() && std::isdigit(uint8_t(s_[i]))) n += s_[i++], ++exp;
            if (!exp) fail("a number with an empty exponent");
        }
        if (i < s_.size() && std::isalpha(uint8_t(s_[i]))) fail("a coordinate that isn't a finite number");
        at_ = i;
        *out = std::move(n);
        return true;
    }

    // x y, then up to two more (Z, M) that are dropped.
    std::string coord() {
        std::string x, y, extra;
        if (!number(&x)) fail(at_ < s_.size() ? "expected a number" : "the text ends early");
        if (!number(&y)) fail("a position with one number");
        for (int k = 0; k < 2 && number(&extra); ++k) {
        }
        return "[" + x + "," + y + "]";
    }
    std::string point() {
        expect('(');
        std::string p = coord();
        expect(')');
        return p;
    }
    // MULTIPOINT ((1 2), (3 4)) or the older MULTIPOINT (1 2, 3 4).
    std::string memberPoint() {
        skipSpace();
        return at_ < s_.size() && s_[at_] == '(' ? point() : coord();
    }
    std::string list(std::string (WktReader::*item)()) {
        expect('(');
        std::string out = "[";
        do {
            if (out.size() > 1) out += ',';
            out += (this->*item)();
        } while (take(','));
        expect(')');
        return out + "]";
    }
    std::string ring() { return list(&WktReader::coord); }
    std::string polygon() { return list(&WktReader::ring); }

    std::string_view s_;
    size_t at_ = 0;
};

void putNumber(std::string& out, double v) {
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);  // shortest that reads back the same
    out.append(buf, r.ptr);
}
void putPoints(std::string& out, const std::vector<geometry::Point>& pts) {
    out += '(';
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i) out += ", ";
        putNumber(out, pts[i].x);
        out += ' ';
        putNumber(out, pts[i].y);
    }
    out += ')';
}
void putRings(std::string& out, const std::vector<std::vector<geometry::Point>>& rings) {
    out += '(';
    for (size_t i = 0; i < rings.size(); ++i) {
        if (i) out += ", ";
        putPoints(out, rings[i]);
    }
    out += ')';
}

}  // namespace

Geometry readWkt(std::string_view text) { return readGeometry(WktReader(text).geometry()); }

std::string writeWkt(const Geometry& g) {
    static const char* names[] = {"POINT", "LINESTRING", "POLYGON", "MULTIPOINT", "MULTILINESTRING", "MULTIPOLYGON"};
    std::string out = names[int(g.type)];
    const bool multi = g.type == GeometryType::MultiPoint || g.type == GeometryType::MultiLineString ||
                       g.type == GeometryType::MultiPolygon;
    if (multi && g.parts.empty()) return out + " EMPTY";
    out += ' ';
    switch (g.type) {
    case GeometryType::Point:
    case GeometryType::LineString: putPoints(out, g.parts.at(0).at(0)); break;
    case GeometryType::Polygon: putRings(out, g.parts.at(0)); break;
    case GeometryType::MultiPoint:
    case GeometryType::MultiLineString:
        out += '(';
        for (size_t i = 0; i < g.parts.size(); ++i) {
            if (i) out += ", ";
            putPoints(out, g.parts[i].at(0));
        }
        out += ')';
        break;
    case GeometryType::MultiPolygon:
        out += '(';
        for (size_t i = 0; i < g.parts.size(); ++i) {
            if (i) out += ", ";
            putRings(out, g.parts[i]);
        }
        out += ')';
        break;
    }
    return out;
}

}  // namespace wsiannotations
