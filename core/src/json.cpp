#include "wsiannotations/json.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "yyjson.h"

namespace wsiannotations {

namespace {

// ---- small helpers ------------------------------------------------------------------------

struct DocFree {
    void operator()(yyjson_doc* d) const { yyjson_doc_free(d); }
};
struct MutDocFree {
    void operator()(yyjson_mut_doc* d) const { yyjson_mut_doc_free(d); }
};
using DocPtr = std::unique_ptr<yyjson_doc, DocFree>;
using MutDocPtr = std::unique_ptr<yyjson_mut_doc, MutDocFree>;

DocPtr parse(std::string_view text) {
    yyjson_read_err err{};
    yyjson_doc* doc = yyjson_read_opts(const_cast<char*>(text.data()), text.size(), YYJSON_READ_ALLOW_BOM,
                                       nullptr, &err);
    if (!doc) throw ReadError("not JSON: " + std::string(err.msg) + " at byte " + std::to_string(err.pos));
    return DocPtr(doc);
}

// ---- repeated keys ------------------------------------------------------------------------
//
// JSON says keys should be unique and doesn't say what a repeat means; QuPath writes some
// (its "metadata" twice when measurements are exported). Readers keep the last value, as
// QuPath's own reader (Gson) and most others do, in the first one's place.

bool hasRepeatedKeys(yyjson_val* v) {
    if (yyjson_is_arr(v)) {
        size_t i, n;
        yyjson_val* e;
        yyjson_arr_foreach(v, i, n, e) if (hasRepeatedKeys(e)) return true;
    } else if (yyjson_is_obj(v)) {
        std::unordered_set<std::string_view> seen;
        size_t i, n;
        yyjson_val *k, *e;
        yyjson_obj_foreach(v, i, n, k, e) {
            if (!seen.insert(std::string_view(yyjson_get_str(k), yyjson_get_len(k))).second) return true;
            if (hasRepeatedKeys(e)) return true;
        }
    }
    return false;
}

yyjson_mut_val* withoutRepeats(yyjson_mut_doc* m, yyjson_val* v, const std::string& path,
                               std::vector<std::pair<std::string, std::string>>* found) {
    if (yyjson_is_arr(v)) {
        yyjson_mut_val* a = yyjson_mut_arr(m);
        size_t i, n;
        yyjson_val* e;
        yyjson_arr_foreach(v, i, n, e) yyjson_mut_arr_append(a, withoutRepeats(m, e, path + "/" + std::to_string(i), found));
        return a;
    }
    if (!yyjson_is_obj(v)) return yyjson_val_mut_copy(m, v);
    std::vector<std::pair<std::string_view, yyjson_val*>> items;
    std::unordered_map<std::string_view, size_t> last;
    size_t i, n;
    yyjson_val *k, *e;
    yyjson_obj_foreach(v, i, n, k, e) {
        const std::string_view key(yyjson_get_str(k), yyjson_get_len(k));
        last[key] = items.size();
        items.push_back({key, e});
    }
    yyjson_mut_val* o = yyjson_mut_obj(m);
    std::unordered_set<std::string_view> done;
    for (const auto& [key, unused] : items) {
        (void)unused;
        if (!done.insert(key).second) continue;
        const std::string sub = path + "/" + std::string(key);
        yyjson_val* value = items[last[key]].second;
        if (value != unused) found->push_back({std::string(key), sub});
        yyjson_mut_obj_add(o, yyjson_mut_strncpy(m, key.data(), key.size()), withoutRepeats(m, value, sub, found));
    }
    return o;
}

std::string toText(yyjson_val* v) {
    size_t len = 0;
    char* s = yyjson_val_write(v, 0, &len);
    if (!s) return "null";
    std::string out(s, len);
    std::free(s);
    return out;
}

std::string str(yyjson_val* v) { return std::string(yyjson_get_str(v), yyjson_get_len(v)); }

std::string keyOf(yyjson_val* k) { return std::string(yyjson_get_str(k), yyjson_get_len(k)); }

bool isKnown(const std::string& key, std::initializer_list<const char*> known) {
    for (const char* k : known)
        if (key == k) return true;
    return false;
}

std::vector<Extra> extras(yyjson_val* obj, std::initializer_list<const char*> known) {
    std::vector<Extra> out;
    size_t idx, max;
    yyjson_val *k, *v;
    yyjson_obj_foreach(obj, idx, max, k, v) {
        std::string key = keyOf(k);
        if (!isKnown(key, known)) out.push_back({std::move(key), toText(v)});
    }
    return out;
}

std::string formatNumberId(double d) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.17g", d);
    return buf;
}

// "#rrggbb", [r, g, b] (extra values ignored), or QuPath's packed ARGB integer.
bool parseColor(yyjson_val* v, Rgb* out) {
    if (yyjson_is_str(v)) {
        std::string s = str(v);
        if (s.size() != 7 || s[0] != '#') return false;
        for (size_t i = 1; i < 7; ++i)
            if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
        const unsigned long rgb = std::strtoul(s.c_str() + 1, nullptr, 16);
        *out = {uint8_t((rgb >> 16) & 255), uint8_t((rgb >> 8) & 255), uint8_t(rgb & 255)};
        return true;
    }
    if (yyjson_is_arr(v)) {
        if (yyjson_arr_size(v) < 3) return false;
        double c[3];
        for (size_t i = 0; i < 3; ++i) {
            yyjson_val* e = yyjson_arr_get(v, i);
            if (!yyjson_is_num(e)) return false;
            c[i] = yyjson_get_num(e);
            if (!(c[i] >= 0 && c[i] <= 255)) return false;
        }
        *out = {uint8_t(std::lround(c[0])), uint8_t(std::lround(c[1])), uint8_t(std::lround(c[2]))};
        return true;
    }
    if (yyjson_is_int(v)) {
        const int64_t packed = yyjson_is_sint(v) ? yyjson_get_sint(v) : int64_t(yyjson_get_uint(v));
        const uint32_t argb = uint32_t(packed);
        *out = {uint8_t((argb >> 16) & 255), uint8_t((argb >> 8) & 255), uint8_t(argb & 255)};
        return true;
    }
    return false;
}

std::string hex(Rgb c) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.r, c.g, c.b);
    return buf;
}

// ---- defined properties ------------------------------------------------------------------

// Normalized: an accepted form rewritten in the written form (a color as "#rrggbb"), not reported.
enum class Verdict { Valid, Normalized, Repaired, Invalid };

enum class Kind { String, Bool, Range, Positive, Enum, Timestamp, Color };

// A property model.md defines, and what a valid value is (schema/wsi-annotations-1.0).
struct PropertyRule {
    const char* key;
    Kind kind;
    double lo, hi;            // Range
    const char* values[5];    // Enum, null-terminated
    const char* expect;       // for the report
};

constexpr double kNoLimit = 1e308;

const PropertyRule kPropertyRules[] = {
    {"name", Kind::String, 0, 0, {}, "not a string"},
    {"description", Kind::String, 0, 0, {}, "not a string"},
    {"color", Kind::Color, 0, 0, {}, "not a color"},
    {"fillOpacity", Kind::Range, 0, 1, {}, "not a number"},
    {"strokeWidth", Kind::Range, 0, kNoLimit, {}, "not a number"},
    {"isLocked", Kind::Bool, 0, 0, {}, "not true or false"},
    {"objectType", Kind::Enum, 0, 0, {"annotation", "detection"}, "not annotation or detection"},
    {"created", Kind::Timestamp, 0, 0, {}, "not an ISO 8601 time"},
    {"type", Kind::Enum, 0, 0, {"arrow", "measure"}, "not arrow or measure"},
    {"arrowhead", Kind::Enum, 0, 0, {"end", "start", "both"}, "not end, start or both"},
    {"arrowSize", Kind::Range, 4, 30, {}, "not a number"},
    {"markerShape", Kind::Enum, 0, 0, {"circle", "square", "diamond", "cross"}, "not circle, square, diamond or cross"},
    {"markerSize", Kind::Range, 4, 24, {}, "not a number"},
    {"radius", Kind::Positive, 0, 0, {}, "not a positive number"},
    {"shape", Kind::Enum, 0, 0, {"square", "ellipse", "spline"}, "not square, ellipse or spline"},
    {"negative", Kind::Bool, 0, 0, {}, "not true or false"},
};

std::string jsonString(const std::string& s) {
    MutDocPtr m(yyjson_mut_doc_new(nullptr));
    yyjson_mut_doc_set_root(m.get(), yyjson_mut_strncpy(m.get(), s.data(), s.size()));
    size_t len = 0;
    char* out = yyjson_mut_write(m.get(), 0, &len);
    std::string r(out, len);
    std::free(out);
    return r;
}

std::string jsonNumber(double d) {
    MutDocPtr m(yyjson_mut_doc_new(nullptr));
    yyjson_mut_val* v = std::floor(d) == d && std::abs(d) < 9007199254740992.0 ? yyjson_mut_sint(m.get(), int64_t(d))
                                                                               : yyjson_mut_real(m.get(), d);
    yyjson_mut_doc_set_root(m.get(), v);
    size_t len = 0;
    char* out = yyjson_mut_write(m.get(), 0, &len);
    std::string r(out, len);
    std::free(out);
    return r;
}

bool equalsIgnoringCase(const std::string& a, const char* b) {
    if (a.size() != std::strlen(b)) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

// Days since 1970-01-01 from a civil date, and back (H. Hinnant's algorithms).
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}

void civilFromDays(int64_t z, int64_t* y, unsigned* m, unsigned* d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = unsigned(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = int64_t(yoe) + era * 400 + (*m <= 2);
}

// An ISO 8601 time as model.md writes it: UTC, milliseconds (2026-11-29T15:04:05.123Z).
// Accepts a date alone, a space for the T, minutes without seconds, any number of
// fraction digits (kept to milliseconds), and Z, an offset (converted to UTC) or no zone
// (taken as UTC).
bool repairTimestamp(const std::string& s, std::string* out) {
    size_t i = 0;
    auto digits = [&](size_t n, int* v) {
        if (i + n > s.size()) return false;
        int r = 0;
        for (size_t k = 0; k < n; ++k) {
            if (!std::isdigit(static_cast<unsigned char>(s[i + k]))) return false;
            r = r * 10 + (s[i + k] - '0');
        }
        i += n;
        *v = r;
        return true;
    };
    auto expect = [&](char c) {
        if (i < s.size() && s[i] == c) {
            ++i;
            return true;
        }
        return false;
    };
    int y, mo, d, h = 0, mi = 0, sec = 0, ms = 0, offset = 0;
    if (!digits(4, &y) || !expect('-') || !digits(2, &mo) || !expect('-') || !digits(2, &d)) return false;
    if (i < s.size()) {
        if (!(expect('T') || expect('t') || expect(' '))) return false;
        if (!digits(2, &h) || !expect(':') || !digits(2, &mi)) return false;
        if (expect(':')) {
            if (!digits(2, &sec)) return false;
            if (expect('.') || expect(',')) {
                int n = 0;
                while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
                    if (n < 3) ms = ms * 10 + (s[i] - '0');
                    ++n;
                    ++i;
                }
                if (n == 0) return false;
                for (; n < 3; ++n) ms *= 10;
            }
        }
        if (expect('Z') || expect('z')) {
        } else if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
            const int sign = s[i++] == '-' ? -1 : 1;
            int oh, om = 0;
            if (!digits(2, &oh)) return false;
            if (i < s.size()) {
                expect(':');
                if (!digits(2, &om)) return false;
            }
            if (oh > 23 || om > 59) return false;
            offset = sign * (oh * 60 + om);
        }
        if (i != s.size()) return false;
    }
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 59) return false;
    const int64_t days = daysFromCivil(y, unsigned(mo), unsigned(d));
    int64_t cy;
    unsigned cm, cd;
    civilFromDays(days, &cy, &cm, &cd);
    if (cy != y || cm != unsigned(mo) || cd != unsigned(d)) return false;  // e.g. February 30
    int64_t t = ((days * 24 + h) * 60 + mi - offset) * 60 + sec;
    int64_t day = t >= 0 ? t / 86400 : (t - 86399) / 86400;
    int64_t rest = t - day * 86400;
    civilFromDays(day, &cy, &cm, &cd);
    if (cy < 0 || cy > 9999) return false;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d-%02u-%02uT%02d:%02d:%02d.%03dZ", int(cy), cm, cd, int(rest / 3600),
                  int(rest / 60 % 60), int(rest % 60), ms);
    *out = buf;
    return true;
}

// "#rrggbb" in lowercase is valid; the other forms model.md accepts ([r, g, b], extra values,
// a packed integer, uppercase) are normalized.
Verdict checkColor(yyjson_val* v, std::string* now, Rgb* rgb) {
    if (!parseColor(v, rgb)) return Verdict::Invalid;
    if (yyjson_is_str(v) && str(v) == hex(*rgb)) return Verdict::Valid;
    *now = "\"" + hex(*rgb) + "\"";
    return Verdict::Normalized;
}

Verdict checkProperty(const PropertyRule& rule, yyjson_val* v, std::string* now) {
    switch (rule.kind) {
    case Kind::String:
        if (yyjson_is_str(v)) return Verdict::Valid;
        if (yyjson_is_num(v) || yyjson_is_bool(v)) {
            *now = jsonString(toText(v));
            return Verdict::Repaired;
        }
        return Verdict::Invalid;
    case Kind::Bool:
        if (yyjson_is_bool(v)) return Verdict::Valid;
        if (yyjson_is_str(v) && (equalsIgnoringCase(str(v), "true") || equalsIgnoringCase(str(v), "false"))) {
            *now = equalsIgnoringCase(str(v), "true") ? "true" : "false";
            return Verdict::Repaired;
        }
        if (yyjson_is_int(v) && (yyjson_get_num(v) == 0 || yyjson_get_num(v) == 1)) {
            *now = yyjson_get_num(v) == 1 ? "true" : "false";
            return Verdict::Repaired;
        }
        return Verdict::Invalid;
    case Kind::Range:
    case Kind::Positive: {
        double d;
        bool repaired = false;
        if (yyjson_is_num(v)) {
            d = yyjson_get_num(v);
        } else if (yyjson_is_str(v)) {  // a number written as a string
            const std::string s = str(v);
            char* end = nullptr;
            d = std::strtod(s.c_str(), &end);
            if (s.empty() || end != s.c_str() + s.size() || !std::isfinite(d)) return Verdict::Invalid;
            repaired = true;
        } else {
            return Verdict::Invalid;
        }
        if (rule.kind == Kind::Positive) {
            if (!(d > 0)) return Verdict::Invalid;
        } else if (d < rule.lo || d > rule.hi) {
            d = d < rule.lo ? rule.lo : rule.hi;
            repaired = true;
        }
        if (!repaired) return Verdict::Valid;
        *now = jsonNumber(d);
        return Verdict::Repaired;
    }
    case Kind::Enum:
        if (!yyjson_is_str(v)) return Verdict::Invalid;
        for (const char* allowed : rule.values) {
            if (!allowed) break;
            if (str(v) == allowed) return Verdict::Valid;
            if (equalsIgnoringCase(str(v), allowed)) {
                *now = jsonString(allowed);
                return Verdict::Repaired;
            }
        }
        return Verdict::Invalid;
    case Kind::Timestamp: {
        if (!yyjson_is_str(v)) return Verdict::Invalid;
        std::string fixed;
        if (!repairTimestamp(str(v), &fixed)) return Verdict::Invalid;
        if (fixed == str(v)) return Verdict::Valid;
        *now = jsonString(fixed);
        return Verdict::Repaired;
    }
    case Kind::Color: {
        Rgb rgb;
        return checkColor(v, now, &rgb);
    }
    }
    return Verdict::Invalid;
}

// ---- shape hints (model.md, "Shape hints") ------------------------------------------------

// openscope-qt draws circles and ellipses as 128 segments with the true shape's area, so
// the ring's points lie this factor outside the radius.
constexpr int kEllipseSegments = 128;
double ellipseScale() {
    constexpr double pi = 3.14159265358979323846;
    const double n = kEllipseSegments;
    return std::sqrt(2 * pi / (n * std::sin(2 * pi / n)));
}

struct Box {
    double x0, y0, x1, y1;
    double cx() const { return (x0 + x1) / 2; }
    double cy() const { return (y0 + y1) / 2; }
    double side() const { return std::max(x1 - x0, y1 - y0); }
};

// The single closed ring a hint needs, or null.
const std::vector<geometry::Point>* hintRing(const Geometry& g, Box* box) {
    if (g.type != GeometryType::Polygon || g.parts.size() != 1 || g.parts[0].size() != 1) return nullptr;
    const auto& ring = g.parts[0][0];
    if (ring.size() < 4 || !(ring.front() == ring.back())) return nullptr;
    *box = {ring[0].x, ring[0].y, ring[0].x, ring[0].y};
    for (const auto& p : ring) {
        box->x0 = std::min(box->x0, p.x);
        box->y0 = std::min(box->y0, p.y);
        box->x1 = std::max(box->x1, p.x);
        box->y1 = std::max(box->y1, p.y);
    }
    return box->side() > 0 ? &ring : nullptr;
}

// radius holds: n = 129 (or 33, older circles), every position the same distance from the
// bounding box's center. Returns that distance (the circumradius), or 0.
double roundRing(const Geometry& g, size_t* n) {
    Box b;
    const auto* ring = hintRing(g, &b);
    if (!ring || (ring->size() != 129 && ring->size() != 33)) return 0;
    const double tol = 1e-6 * b.side();
    const double r = std::hypot((*ring)[0].x - b.cx(), (*ring)[0].y - b.cy());
    for (const auto& p : *ring)
        if (std::abs(std::hypot(p.x - b.cx(), p.y - b.cy()) - r) > tol) return 0;
    *n = ring->size();
    return r;
}

// shape "ellipse" holds: n = 129, and positions 0 and 32 are the east and south points of
// the bounding box (still axis-aligned).
bool ellipseRing(const Geometry& g) {
    Box b;
    const auto* ring = hintRing(g, &b);
    if (!ring || ring->size() != 129) return false;
    const double tol = 1e-6 * b.side();
    const auto& e = (*ring)[0];
    const auto& s = (*ring)[32];
    return std::abs(e.x - b.x1) <= tol && std::abs(e.y - b.cy()) <= tol && std::abs(s.y - b.y1) <= tol &&
           std::abs(s.x - b.cx()) <= tol;
}

// ---- geometry ----------------------------------------------------------------------------

bool readPosition(yyjson_val* v, geometry::Point* p) {
    if (!yyjson_is_arr(v) || yyjson_arr_size(v) < 2) return false;
    yyjson_val* x = yyjson_arr_get(v, 0);
    yyjson_val* y = yyjson_arr_get(v, 1);
    if (!yyjson_is_num(x) || !yyjson_is_num(y)) return false;
    p->x = yyjson_get_num(x);
    p->y = yyjson_get_num(y);
    return std::isfinite(p->x) && std::isfinite(p->y);  // a third coordinate is ignored
}

bool readPositions(yyjson_val* v, std::vector<geometry::Point>* out, std::string* why) {
    if (!yyjson_is_arr(v)) {
        *why = "positions aren't an array";
        return false;
    }
    size_t idx, max;
    yyjson_val* e;
    yyjson_arr_foreach(v, idx, max, e) {
        geometry::Point p;
        if (!readPosition(e, &p)) {
            *why = "a position isn't two numbers";
            return false;
        }
        out->push_back(p);
    }
    return true;
}

bool readLine(yyjson_val* v, std::vector<geometry::Point>* out, std::string* why) {
    if (!readPositions(v, out, why)) return false;
    if (out->size() < 2) {
        *why = "a line has fewer than 2 positions";
        return false;
    }
    return true;
}

// Rings are closed on read (model.md: readers accept open rings and close them).
bool readRing(yyjson_val* v, std::vector<geometry::Point>* out, std::string* why) {
    if (!readPositions(v, out, why)) return false;
    if (!out->empty() && !(out->front() == out->back())) out->push_back(out->front());
    if (out->size() < 4) {
        *why = "a ring has fewer than 3 distinct positions";
        return false;
    }
    return true;
}

bool readPolygon(yyjson_val* v, std::vector<std::vector<geometry::Point>>* rings, std::string* why) {
    if (!yyjson_is_arr(v) || yyjson_arr_size(v) == 0) {
        *why = "a polygon has no rings";
        return false;
    }
    size_t idx, max;
    yyjson_val* e;
    yyjson_arr_foreach(v, idx, max, e) {
        std::vector<geometry::Point> ring;
        if (!readRing(e, &ring, why)) return false;
        rings->push_back(std::move(ring));
    }
    return true;
}

// allowEmpty: a Multi* with no members (an empty result) is fine as a standalone geometry,
// but not as a feature's geometry (model.md: one or more parts).
bool readGeometryValue(yyjson_val* v, Geometry* g, std::string* why, bool allowEmpty = false) {
    if (!yyjson_is_obj(v)) {
        *why = "no geometry";
        return false;
    }
    yyjson_val* type = yyjson_obj_get(v, "type");
    if (!yyjson_is_str(type)) {
        *why = "geometry has no type";
        return false;
    }
    const std::string t = str(type);
    yyjson_val* c = yyjson_obj_get(v, "coordinates");
    g->parts.clear();
    auto eachMember = [&](auto readOne) -> bool {
        if (allowEmpty && yyjson_is_arr(c) && yyjson_arr_size(c) == 0) return true;
        if (!yyjson_is_arr(c) || yyjson_arr_size(c) == 0) {
            *why = t + " has no members";
            return false;
        }
        size_t idx, max;
        yyjson_val* e;
        yyjson_arr_foreach(c, idx, max, e) {
            g->parts.emplace_back();
            if (!readOne(e, &g->parts.back())) return false;
        }
        return true;
    };
    if (t == "Point") {
        g->type = GeometryType::Point;
        geometry::Point p;
        if (!readPosition(c, &p)) {
            *why = "a point isn't two numbers";
            return false;
        }
        g->parts = {{{p}}};
        return true;
    }
    if (t == "LineString") {
        g->type = GeometryType::LineString;
        g->parts.resize(1);
        g->parts[0].resize(1);
        return readLine(c, &g->parts[0][0], why);
    }
    if (t == "Polygon") {
        g->type = GeometryType::Polygon;
        g->parts.resize(1);
        return readPolygon(c, &g->parts[0], why);
    }
    if (t == "MultiPoint") {
        g->type = GeometryType::MultiPoint;
        return eachMember([&](yyjson_val* e, std::vector<std::vector<geometry::Point>>* part) {
            geometry::Point p;
            if (!readPosition(e, &p)) {
                *why = "a point isn't two numbers";
                return false;
            }
            *part = {{p}};
            return true;
        });
    }
    if (t == "MultiLineString") {
        g->type = GeometryType::MultiLineString;
        return eachMember([&](yyjson_val* e, std::vector<std::vector<geometry::Point>>* part) {
            part->resize(1);
            return readLine(e, &(*part)[0], why);
        });
    }
    if (t == "MultiPolygon") {
        g->type = GeometryType::MultiPolygon;
        return eachMember([&](yyjson_val* e, std::vector<std::vector<geometry::Point>>* part) {
            return readPolygon(e, part, why);
        });
    }
    *why = t == "GeometryCollection" ? "GeometryCollection isn't supported" : "unknown geometry type " + t;
    return false;
}

const char* typeName(GeometryType t) {
    switch (t) {
    case GeometryType::Point: return "Point";
    case GeometryType::LineString: return "LineString";
    case GeometryType::Polygon: return "Polygon";
    case GeometryType::MultiPoint: return "MultiPoint";
    case GeometryType::MultiLineString: return "MultiLineString";
    case GeometryType::MultiPolygon: return "MultiPolygon";
    }
    return "Point";
}

const char* toolName(GeometryType t) {
    switch (t) {
    case GeometryType::Point:
    case GeometryType::MultiPoint: return "point";
    case GeometryType::LineString:
    case GeometryType::MultiLineString: return "line";
    default: return "polygon";
    }
}

// ---- reading ------------------------------------------------------------------------------

// Ids in wsi-viewer's style, <tool>_<epoch ms>, unique within the document.
class IdMaker {
public:
    explicit IdMaker(std::optional<long long> from)
        : ms_(from ? *from
                   : std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count()) {}
    void reserve(const std::string& id) { reserved_.insert(id); }
    bool used(const std::string& id) const { return used_.count(id) > 0; }
    void use(const std::string& id) { used_.insert(id); }
    std::string make(const char* tool) {
        for (;;) {
            std::string id = std::string(tool) + "_" + std::to_string(ms_++);
            if (!used_.count(id) && !reserved_.count(id)) {
                used_.insert(id);
                return id;
            }
        }
    }

private:
    long long ms_;
    std::unordered_set<std::string> used_, reserved_;
};

class Reader {
public:
    explicit Reader(const ReadOptions& o) : opts_(o), ids_(o.idClock), layerIds_(o.idClock) {}

    ReadResult read(std::string_view text) {
        DocPtr doc = parse(text);
        if (hasRepeatedKeys(yyjson_doc_get_root(doc.get()))) {
            std::vector<std::pair<std::string, std::string>> found;
            MutDocPtr m(yyjson_mut_doc_new(nullptr));
            yyjson_mut_doc_set_root(m.get(), withoutRepeats(m.get(), yyjson_doc_get_root(doc.get()), "", &found));
            doc.reset(yyjson_mut_doc_imut_copy(m.get(), nullptr));
            if (!doc) throw std::bad_alloc();
            const size_t shown = std::min<size_t>(found.size(), 20);
            for (size_t i = 0; i < shown; ++i)
                warn("duplicate-key", "key \"" + found[i].first + "\" appears more than once; the last is kept",
                     found[i].second);
            if (found.size() > shown)
                warn("duplicate-key", std::to_string(found.size() - shown) + " more repeated keys; the last of each is kept", "");
        }
        yyjson_val* root = yyjson_doc_get_root(doc.get());
        ReadResult r;
        if (yyjson_is_arr(root)) {
            reserveFeatureIds(root);
            r.document.layers.push_back(bareLayer());
            readFeatures(root, &r.document.layers.back(), "");
        } else if (yyjson_is_obj(root)) {
            yyjson_val* type = yyjson_obj_get(root, "type");
            const std::string t = yyjson_is_str(type) ? str(type) : "";
            if (yyjson_obj_get(root, "layers")) {
                readDocument(root, &r.document);
            } else if (t == "FeatureCollection") {
                yyjson_val* feats = yyjson_obj_get(root, "features");
                if (!yyjson_is_arr(feats)) throw ReadError("a FeatureCollection without a features array");
                reserveFeatureIds(feats);
                r.document.layers.push_back(bareLayer());
                r.document.layers.back().extra = extras(root, {"type", "features"});
                readFeatures(feats, &r.document.layers.back(), "/features");
            } else if (t == "Feature") {
                if (yyjson_val* id = yyjson_obj_get(root, "id"); yyjson_is_str(id)) ids_.reserve(str(id));
                r.document.layers.push_back(bareLayer());
                readFeature(root, &r.document.layers.back(), "");
            } else {
                throw ReadError("not an annotation document: no layers, and not GeoJSON features", "not-a-document");
            }
        } else {
            throw ReadError("not an annotation document: the top level isn't an object or an array", "not-a-document");
        }
        if (!yyjson_is_obj(root) || !yyjson_obj_get(root, "layers")) splitByLayerProperty(&r.document);
        addUnlistedClasses(&r.document);
        r.issues = std::move(issues_);
        return r;
    }

private:
    void warn(std::string code, std::string message, std::string path) {
        issues_.push_back({Issue::Severity::Warning, std::move(code), std::move(message), std::move(path)});
    }

    Layer bareLayer() {
        Layer l;
        l.id = layerIds_.make("layer");
        l.name = opts_.name;
        return l;
    }

    // GeoJSON has no layers; our plain GeoJSON writer names each feature's layer in a
    // "layer" property (formats.md, "Plain GeoJSON"). Features with one go to a layer of that
    // name, in the order the names first appear, and the property goes (the layer holds it);
    // the rest stay in the file's layer.
    void splitByLayerProperty(Document* doc) {
        if (doc->layers.size() != 1) return;
        Layer& bare = doc->layers[0];
        std::vector<Layer> named;
        std::unordered_map<std::string, size_t> at;
        std::vector<Feature> kept;
        for (Feature& f : bare.features) {
            if (f.properties.find("\"layer\"") == std::string::npos) {
                kept.push_back(std::move(f));
                continue;
            }
            std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> p(
                yyjson_read(f.properties.data(), f.properties.size(), 0), yyjson_doc_free);
            yyjson_val* name = p ? yyjson_obj_get(yyjson_doc_get_root(p.get()), "layer") : nullptr;
            if (!yyjson_is_str(name) || yyjson_get_len(name) == 0) {
                kept.push_back(std::move(f));
                continue;
            }
            const std::string n = str(name);
            auto [it, fresh] = at.try_emplace(n, named.size());
            if (fresh) {
                Layer l;
                l.id = layerIds_.make("layer");
                l.name = n;
                named.push_back(std::move(l));
            }
            std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> m(
                yyjson_doc_mut_copy(p.get(), nullptr), yyjson_mut_doc_free);
            yyjson_mut_obj_remove_key(yyjson_mut_doc_get_root(m.get()), "layer");
            size_t len = 0;
            char* s = yyjson_mut_write(m.get(), 0, &len);
            if (!s) throw std::bad_alloc();
            f.properties.assign(s, len);
            std::free(s);
            named[it->second].features.push_back(std::move(f));
        }
        bare.features = std::move(kept);
        if (named.empty()) return;
        std::vector<Layer> layers;
        if (!bare.features.empty()) layers.push_back(std::move(bare));
        for (Layer& l : named) layers.push_back(std::move(l));
        doc->layers = std::move(layers);
    }

    void readVersion(yyjson_val* block, Document* doc) {
        if (!yyjson_is_obj(block)) {
            if (block) warn("bad-version", "wsiAnnotations isn't an object; read as 1.0", "/wsiAnnotations");
            return;
        }
        doc->wsiAnnotationsExtra = extras(block, {"version", "writer"});
        yyjson_val* v = yyjson_obj_get(block, "version");
        if (!yyjson_is_str(v)) {
            warn("bad-version", "wsiAnnotations.version isn't a string; read as 1.0", "/wsiAnnotations/version");
            return;
        }
        const std::string s = str(v);
        int major = 0, minor = 0;
        const char* end = s.data() + s.size();
        auto [dot, e1] = std::from_chars(s.data(), end, major);
        auto [last, e2] = e1 == std::errc() && dot < end && *dot == '.' ? std::from_chars(dot + 1, end, minor)
                                                                         : std::from_chars_result{dot, std::errc::invalid_argument};
        if (e1 != std::errc() || e2 != std::errc() || last != end) {
            warn("bad-version", "wsiAnnotations.version isn't major.minor; read as 1.0", "/wsiAnnotations/version");
            return;
        }
        if (major > 1) {
            if (!opts_.bestEffortNewerMajor)
                throw ReadError("spec version " + s + " is newer than this library reads (1.x)", "unsupported-version");
            warn("newer-version", "spec version " + s + " is newer than 1.x; read best effort", "/wsiAnnotations/version");
        }
        doc->version = s;
    }

    void readDocument(yyjson_val* root, Document* doc) {
        readVersion(yyjson_obj_get(root, "wsiAnnotations"), doc);
        doc->extra = extras(root, {"wsiAnnotations", "slide", "classes", "layers"});

        if (yyjson_val* s = yyjson_obj_get(root, "slide"); yyjson_is_obj(s)) {
            Slide slide;
            // Sizes must be positive; one that isn't is dropped and reported.
            auto num = [&](const char* k, std::optional<double>* out, bool positive) {
                yyjson_val* v = yyjson_obj_get(s, k);
                if (!yyjson_is_num(v)) return;
                if (positive && !(yyjson_get_num(v) > 0)) {
                    warn("out-of-range", std::string("slide ") + k + " isn't positive; dropped", std::string("/slide/") + k);
                    return;
                }
                *out = yyjson_get_num(v);
            };
            num("width", &slide.width, true);
            num("height", &slide.height, true);
            num("mppX", &slide.mppX, true);
            num("mppY", &slide.mppY, true);
            num("offsetXnm", &slide.offsetXnm, false);
            num("offsetYnm", &slide.offsetYnm, false);
            slide.extra = extras(s, {"width", "height", "mppX", "mppY", "offsetXnm", "offsetYnm"});
            doc->slide = std::move(slide);
        }

        if (yyjson_val* cs = yyjson_obj_get(root, "classes"); yyjson_is_arr(cs)) {
            size_t idx, max;
            yyjson_val* c;
            yyjson_arr_foreach(cs, idx, max, c) {
                const std::string path = "/classes/" + std::to_string(idx);
                yyjson_val* name = yyjson_obj_get(c, "name");
                if (!yyjson_is_obj(c) || !yyjson_is_str(name)) {
                    warn("class-skipped", "a class without a name", path);
                    continue;
                }
                Class k;
                k.name = str(name);
                if (classNames_.count(k.name)) {
                    warn("duplicate-class", "class " + k.name + " is listed twice; the first is kept", path);
                    continue;
                }
                if (yyjson_val* col = yyjson_obj_get(c, "color")) {
                    Rgb rgb;
                    if (parseColor(col, &rgb)) k.color = rgb;
                    else warn("bad-color", "class " + k.name + " has no usable color; its features take their layer's", path + "/color");
                }
                if (yyjson_val* vis = yyjson_obj_get(c, "visible"); yyjson_is_bool(vis)) k.visible = yyjson_get_bool(vis);
                if (yyjson_val* v = yyjson_obj_get(c, "category")) k.category = readCode(v, path + "/category");
                if (yyjson_val* v = yyjson_obj_get(c, "code")) k.code = readCode(v, path + "/code");
                if (yyjson_val* v = yyjson_obj_get(c, "modifiers")) {
                    if (!yyjson_is_arr(v)) {
                        warn("property-dropped", "modifiers " + toText(v) + " dropped: not a list of codes", path + "/modifiers");
                    } else {
                        size_t i, n;
                        yyjson_val* e;
                        yyjson_arr_foreach(v, i, n, e) {
                            if (auto q = readCode(e, path + "/modifiers/" + std::to_string(i))) k.modifiers.push_back(*q);
                        }
                    }
                }
                k.extra = extras(c, {"name", "color", "visible", "category", "code", "modifiers"});
                classNames_.insert(k.name);
                listedColor_[k.name] = k.color;
                doc->classes.push_back(std::move(k));
            }
        }

        yyjson_val* layers = yyjson_obj_get(root, "layers");
        if (!yyjson_is_arr(layers)) throw ReadError("layers isn't an array", "not-a-document");
        // Explicit ids first, so generated ones can't take an id a later feature names.
        size_t idx, max;
        yyjson_val* l;
        yyjson_arr_foreach(layers, idx, max, l) {
            if (yyjson_val* id = yyjson_obj_get(l, "id"); yyjson_is_str(id)) layerIds_.reserve(str(id));
            yyjson_val* f = yyjson_obj_get(l, "features");
            if (yyjson_is_obj(f)) f = yyjson_obj_get(f, "features");
            if (yyjson_is_arr(f)) reserveFeatureIds(f);
        }
        yyjson_arr_foreach(layers, idx, max, l) {
            const std::string path = "/layers/" + std::to_string(idx);
            if (!yyjson_is_obj(l)) {
                warn("layer-skipped", "a layer that isn't an object", path);
                continue;
            }
            doc->layers.push_back(readLayer(l, path));
        }
    }

    Layer readLayer(yyjson_val* l, const std::string& path) {
        Layer layer;
        yyjson_val* id = yyjson_obj_get(l, "id");
        std::string want = yyjson_is_str(id) ? str(id) : yyjson_is_num(id) ? formatNumberId(yyjson_get_num(id)) : "";
        if (want.empty()) {
            layer.id = layerIds_.make("layer");
        } else if (layerIds_.used(want)) {
            layer.id = layerIds_.make("layer");
            warn("duplicate-id", "layer id " + want + " is used twice; this one is now " + layer.id, path + "/id");
        } else {
            layer.id = want;
            layerIds_.use(want);
        }
        yyjson_val* name = yyjson_obj_get(l, "name");
        layer.name = yyjson_is_str(name) ? str(name) : layer.id;
        if (yyjson_val* c = yyjson_obj_get(l, "color"); c && !parseColor(c, &layer.color))
            warn("bad-color", "layer color isn't usable; red used", path + "/color");
        // Out-of-range values are clamped and reported, so what's written is valid.
        auto num = [&](const char* k, double* out, double lo, double hi) {
            yyjson_val* v = yyjson_obj_get(l, k);
            if (!yyjson_is_num(v)) return;
            const double d = yyjson_get_num(v);
            *out = d < lo ? lo : d > hi ? hi : d;
            if (*out != d)
                warn("out-of-range", std::string(k) + " " + toText(v) + " is out of range; clamped to " +
                                         formatNumberId(*out), path + "/" + k);
        };
        num("fillOpacity", &layer.fillOpacity, 0, 1);
        num("strokeWidth", &layer.strokeWidth, 0, HUGE_VAL);
        num("opacity", &layer.opacity, 0, 1);
        if (yyjson_val* v = yyjson_obj_get(l, "visible"); yyjson_is_bool(v)) layer.visible = yyjson_get_bool(v);
        if (yyjson_val* v = yyjson_obj_get(l, "locked"); yyjson_is_bool(v)) layer.locked = yyjson_get_bool(v);
        if (yyjson_val* v = yyjson_obj_get(l, "type"); yyjson_is_str(v)) layer.type = str(v);
        if (yyjson_val* v = yyjson_obj_get(l, "provenance")) layer.provenance = readProvenance(v, path + "/provenance");
        layer.extra = extras(l, {"id", "name", "color", "fillOpacity", "strokeWidth", "opacity", "visible", "locked",
                                 "type", "provenance", "features"});
        yyjson_val* f = yyjson_obj_get(l, "features");
        std::string fpath = path + "/features";
        if (yyjson_is_obj(f)) {
            f = yyjson_obj_get(f, "features");
            fpath += "/features";
        }
        if (yyjson_is_arr(f)) readFeatures(f, &layer, fpath);
        else if (f) warn("features-skipped", "the layer's features aren't a FeatureCollection or an array", fpath);
        return layer;
    }

    void reserveFeatureIds(yyjson_val* arr) {
        size_t idx, max;
        yyjson_val* f;
        yyjson_arr_foreach(arr, idx, max, f) {
            yyjson_val* id = yyjson_obj_get(f, "id");
            if (yyjson_is_str(id)) ids_.reserve(str(id));
            else if (yyjson_is_num(id)) ids_.reserve(formatNumberId(yyjson_get_num(id)));
        }
    }

    void readFeatures(yyjson_val* arr, Layer* layer, const std::string& path) {
        size_t idx, max;
        yyjson_val* f;
        yyjson_arr_foreach(arr, idx, max, f) readFeature(f, layer, path + "/" + std::to_string(idx));
    }

    void readFeature(yyjson_val* f, Layer* layer, const std::string& path) {
        if (!yyjson_is_obj(f)) {
            warn("feature-skipped", "a feature that isn't an object", path);
            return;
        }
        if (yyjson_val* t = yyjson_obj_get(f, "type"); t && !(yyjson_is_str(t) && str(t) == "Feature")) {
            warn("feature-skipped", "an object whose type isn't Feature", path);
            return;
        }
        Feature feat;
        std::string why;
        if (!readGeometryValue(yyjson_obj_get(f, "geometry"), &feat.geometry, &why)) {
            warn("feature-skipped", "feature skipped: " + why, path + "/geometry");
            return;
        }
        yyjson_val* id = yyjson_obj_get(f, "id");
        std::string want = yyjson_is_str(id) ? str(id) : yyjson_is_num(id) ? formatNumberId(yyjson_get_num(id)) : "";
        if (want.empty()) {
            feat.id = ids_.make(toolName(feat.geometry.type));
        } else if (ids_.used(want)) {
            feat.id = ids_.make(toolName(feat.geometry.type));
            warn("duplicate-id", "feature id " + want + " is used twice; this one is now " + feat.id, path + "/id");
        } else {
            feat.id = want;
            ids_.use(want);
        }
        yyjson_val* props = yyjson_obj_get(f, "properties");
        if (yyjson_is_obj(props)) feat.properties = readProperties(props, feat.geometry, path + "/properties");
        else if (props && !yyjson_is_null(props)) warn("bad-properties", "properties isn't an object; dropped", path + "/properties");
        feat.extra = extras(f, {"type", "id", "geometry", "properties"});
        layer->features.push_back(std::move(feat));
    }

    // A change to one defined property: its new value as JSON, or nothing to drop it.
    struct Change {
        int owner;  // 0 the properties, 1 their classification, 2 their metadata (QuPath)
        const char* key;
        std::optional<std::string> json;
    };

    // model.md, "Values out of range": unknown properties are kept as they are; a defined
    // property whose value doesn't fit its type or range is repaired where it can be and
    // dropped where it can't, and either way reported. Colors always become "#rrggbb".
    std::string readProperties(yyjson_val* props, const Geometry& geom, const std::string& path) {
        std::vector<Change> changes;
        auto repaired = [&](bool inCls, const char* key, yyjson_val* was, std::string now) {
            warn("property-repaired", std::string(key) + " " + toText(was) + " repaired to " + now,
                 path + (inCls ? "/classification/" : "/") + key);
            changes.push_back({inCls, key, std::move(now)});
        };
        auto normalized = [&](bool inCls, const char* key, std::string now) {
            changes.push_back({inCls, key, std::move(now)});
        };
        auto dropped = [&](bool inCls, const char* key, yyjson_val* was, const char* why) {
            warn("property-dropped", std::string(key) + " " + toText(was) + " dropped: " + why,
                 path + (inCls ? "/classification/" : "/") + key);
            changes.push_back({inCls, key, std::nullopt});
        };

        // shape "circle" isn't a hint the model has: a circle is the radius hint. Repaired
        // to radius when the ring is a model circle, to shape "ellipse" when it's a model
        // ellipse; otherwise dropped (a reader would ignore it anyway).
        yyjson_val* shape = yyjson_obj_get(props, "shape");
        const bool circle = yyjson_is_str(shape) && equalsIgnoringCase(str(shape), "circle");
        if (circle) {
            size_t n = 0;
            const double r = roundRing(geom, &n);
            if (yyjson_obj_get(props, "radius")) {
                dropped(false, "shape", shape, "the radius hint already says it's a circle");
            } else if (r > 0 && n == 129) {
                const std::string radius = jsonNumber(r / ellipseScale());
                warn("property-repaired", "shape \"circle\" repaired to radius " + radius, path + "/shape");
                changes.push_back({false, "shape", std::nullopt});
                changes.push_back({false, "radius", radius});
            } else if (ellipseRing(geom)) {
                repaired(false, "shape", shape, "\"ellipse\"");
            } else {
                dropped(false, "shape", shape, "not square, ellipse or spline, and the ring isn't a model circle");
            }
        }

        for (const PropertyRule& rule : kPropertyRules) {
            if (circle && std::strcmp(rule.key, "shape") == 0) continue;
            yyjson_val* v = yyjson_obj_get(props, rule.key);
            if (!v) continue;
            std::string now;
            switch (checkProperty(rule, v, &now)) {
            case Verdict::Valid: break;
            case Verdict::Normalized: normalized(false, rule.key, now); break;
            case Verdict::Repaired: repaired(false, rule.key, v, now); break;
            case Verdict::Invalid: dropped(false, rule.key, v, rule.expect); break;
            }
        }

        // unclosed: which rings are drawn open (model.md, "Shape hints"), numbered across the
        // polygon's parts. What isn't a ring number (not a non-negative integer), repeated or out
        // of order is repaired away; the hint is dropped when none is left. A number the polygon
        // has no ring for is kept, and ignored, like any hint that doesn't fit.
        if (yyjson_val* u = yyjson_obj_get(props, "unclosed")) {
            std::vector<size_t> ok;
            bool clean = yyjson_is_arr(u);
            size_t i, m;
            yyjson_val* e;
            if (yyjson_is_arr(u)) {
                yyjson_arr_foreach(u, i, m, e) {
                    const bool number = yyjson_is_uint(e) || (yyjson_is_sint(e) && yyjson_get_sint(e) >= 0);
                    const size_t n = number ? size_t(yyjson_get_uint(e)) : 0;
                    if (number && (ok.empty() || n > ok.back())) {
                        ok.push_back(n);
                    } else {
                        clean = false;
                        if (number && std::find(ok.begin(), ok.end(), n) == ok.end()) {
                            ok.insert(std::upper_bound(ok.begin(), ok.end(), n), n);
                        }
                    }
                }
            }
            if (ok.empty()) {
                dropped(false, "unclosed", u, "not a list of ring numbers");
            } else if (!clean) {
                std::string list = "[";
                for (size_t n : ok) list += (list.size() > 1 ? "," : "") + std::to_string(n);
                repaired(false, "unclosed", u, list + "]");
            }
        }

        // QuPath 0.3's spelling of objectType (current QuPath still reads it): taken as
        // objectType when it's a value that has, else left as an unknown property.
        if (yyjson_val* old = yyjson_obj_get(props, "object_type"); old && !yyjson_obj_get(props, "objectType")) {
            for (const PropertyRule& rule : kPropertyRules) {
                if (std::strcmp(rule.key, "objectType") != 0) continue;
                std::string now;
                const Verdict v = checkProperty(rule, old, &now);
                if (v == Verdict::Invalid) break;
                normalized(false, "objectType", v == Verdict::Valid ? toText(old) : now);
                changes.push_back({false, "object_type", std::nullopt});
            }
        }

        // classification: {name, color}. A bare string is QuPath's older form of it.
        // Its color is read only to add a class the list doesn't have (model.md, "Classes"),
        // and never kept: the class list holds the one class color.
        yyjson_val* cls = yyjson_obj_get(props, "classification");
        std::string className;
        std::optional<Rgb> classColor;
        if (yyjson_is_str(cls) && yyjson_get_len(cls) > 0) {
            className = str(cls);
            repaired(false, "classification", cls, toText(cls).insert(0, "{\"name\":") + "}");
        } else if (cls) {
            yyjson_val* name = yyjson_is_obj(cls) ? yyjson_obj_get(cls, "name") : nullptr;
            if (!yyjson_is_str(name) || yyjson_get_len(name) == 0) {
                dropped(false, "classification", cls, "not {name, color} with a name");
            } else {
                className = str(name);
                // QuPath 0.3's colorRGB (a packed ARGB integer) is the color when there's none.
                yyjson_val* c = yyjson_obj_get(cls, "color");
                if (yyjson_val* rgb = yyjson_obj_get(cls, "colorRGB"); rgb && !c) c = rgb;
                if (c) {
                    Rgb rgb;
                    if (parseColor(c, &rgb)) classColor = rgb;
                    else dropped(true, "color", c, "not a color");
                }
                for (const char* key : {"color", "colorRGB"})
                    if (yyjson_obj_get(cls, key)) changes.push_back({true, key, std::nullopt});
                if (auto it = listedColor_.find(className); classColor && it != listedColor_.end() && it->second &&
                                                            !(*it->second == *classColor))
                    warn("class-color-differs",
                         "classification color " + hex(*classColor) + " isn't class " + className + "'s " +
                             hex(*it->second) + "; the class's is used",
                         path + "/classification/color");
            }
        }
        if (!className.empty()) featureClasses_.push_back({className, classColor});

        // QuPath keeps an annotation's description and its arrowheads in "metadata"
        // (formats.md, QuPath GeoJSON). The description is the model's description, and an
        // arrowhead on a line makes it type "arrow": ">" at the end (the default), "<" arrowhead
        // "start", "<>" arrowhead "both". Both move out of metadata (the GeoJSON writer puts
        // them back), which goes when nothing else is left in it. Only on QuPath's features (with its
        // objectType, or 0.3's object_type): "metadata" is a name other tools use too.
        const bool qupathFeature = yyjson_obj_get(props, "objectType") || yyjson_obj_get(props, "object_type");
        if (yyjson_val* meta = yyjson_obj_get(props, "metadata"); qupathFeature && yyjson_is_obj(meta)) {
            size_t moved = 0;
            yyjson_val* d = yyjson_obj_get(meta, "ANNOTATION_DESCRIPTION");
            if (yyjson_is_str(d) && !yyjson_obj_get(props, "description")) {
                normalized(false, "description", toText(d));
                changes.push_back({2, "ANNOTATION_DESCRIPTION", std::nullopt});
                ++moved;
            }
            yyjson_val* a = yyjson_obj_get(meta, "arrowhead");
            const std::string symbol = yyjson_is_str(a) ? str(a) : "";
            if ((symbol == ">" || symbol == "<" || symbol == "<>") && geom.type == GeometryType::LineString &&
                !yyjson_obj_get(props, "type") && !yyjson_obj_get(props, "arrowhead")) {
                normalized(false, "type", "\"arrow\"");
                if (symbol != ">") normalized(false, "arrowhead", symbol == "<" ? "\"start\"" : "\"both\"");
                changes.push_back({2, "arrowhead", std::nullopt});
                ++moved;
            }
            if (moved && moved == yyjson_obj_size(meta)) changes.push_back({0, "metadata", std::nullopt});
        }

        if (changes.empty()) return toText(props);
        MutDocPtr m(yyjson_mut_doc_new(nullptr));
        yyjson_mut_val* obj = yyjson_val_mut_copy(m.get(), props);
        yyjson_mut_doc_set_root(m.get(), obj);
        for (const Change& c : changes) {
            yyjson_mut_val* owner = c.owner == 1   ? yyjson_mut_obj_get(obj, "classification")
                                    : c.owner == 2 ? yyjson_mut_obj_get(obj, "metadata")
                                                   : obj;
            if (!owner) continue;
            if (!c.json) {
                yyjson_mut_obj_remove_key(owner, c.key);
                continue;
            }
            DocPtr value = parse(*c.json);
            yyjson_mut_obj_put(owner, yyjson_mut_str(m.get(), c.key),
                                   yyjson_val_mut_copy(m.get(), yyjson_doc_get_root(value.get())));
        }
        size_t len = 0;
        char* s = yyjson_mut_write(m.get(), 0, &len);
        std::string out(s, len);
        std::free(s);
        return out;
    }

    // model.md: a feature can name a class that isn't listed; readers add it to the end of
    // the list, taking the color from the first of its features' classification.color that
    // has one (none: no color, so its features take their layer's).
    void addUnlistedClasses(Document* doc) {
        std::map<std::string, size_t> added;
        for (const auto& [name, color] : featureClasses_) {
            if (auto it = added.find(name); it != added.end()) {
                if (!doc->classes[it->second].color) doc->classes[it->second].color = color;
                continue;
            }
            if (classNames_.count(name)) continue;
            classNames_.insert(name);
            Class k;
            k.name = name;
            k.color = color;
            added[name] = doc->classes.size();
            doc->classes.push_back(std::move(k));
        }
    }

    // model.md, "Codes": {scheme, value, meaning, schemeVersion?, equivalents?}. One that
    // lacks a scheme, value or meaning is dropped; an equivalent's own equivalents too.
    std::optional<Code> readCode(yyjson_val* v, const std::string& path, bool top = true) {
        auto field = [&](const char* k) {
            yyjson_val* f = yyjson_obj_get(v, k);
            return yyjson_is_str(f) ? str(f) : std::string();
        };
        Code c;
        if (yyjson_is_obj(v)) {
            c.scheme = field("scheme");
            c.value = field("value");
            c.meaning = field("meaning");
        }
        if (c.scheme.empty() || c.value.empty() || c.meaning.empty()) {
            warn("property-dropped", "code " + toText(v) + " dropped: not {scheme, value, meaning}", path);
            return std::nullopt;
        }
        if (yyjson_val* sv = yyjson_obj_get(v, "schemeVersion"); yyjson_is_str(sv)) c.schemeVersion = str(sv);
        else if (sv) warn("property-dropped", "schemeVersion " + toText(sv) + " dropped: not a string", path + "/schemeVersion");
        if (yyjson_val* eq = yyjson_obj_get(v, "equivalents")) {
            if (!top) {
                warn("property-dropped", "an equivalent's equivalents dropped: one level only", path + "/equivalents");
            } else if (!yyjson_is_arr(eq)) {
                warn("property-dropped", "equivalents " + toText(eq) + " dropped: not a list of codes", path + "/equivalents");
            } else {
                size_t i, max;
                yyjson_val* e;
                yyjson_arr_foreach(eq, i, max, e) {
                    if (auto q = readCode(e, path + "/equivalents/" + std::to_string(i), false)) c.equivalents.push_back(*q);
                }
            }
        }
        c.extra = extras(v, {"scheme", "value", "meaning", "schemeVersion", "equivalents"});
        return c;
    }

    // model.md, "Provenance": {creator?, method?, algorithm?: {name, version?}}, open for more.
    std::optional<Provenance> readProvenance(yyjson_val* v, const std::string& path) {
        if (!yyjson_is_obj(v)) {
            warn("property-dropped", "provenance " + toText(v) + " dropped: not an object", path);
            return std::nullopt;
        }
        Provenance p;
        if (yyjson_val* c = yyjson_obj_get(v, "creator"); yyjson_is_str(c)) p.creator = str(c);
        else if (c) warn("property-dropped", "creator " + toText(c) + " dropped: not a string", path + "/creator");
        if (yyjson_val* m = yyjson_obj_get(v, "method"); yyjson_is_str(m)) {
            std::string s = str(m);
            for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (s == "manual" || s == "automatic" || s == "semiautomatic") {
                p.method = s;
                if (s != str(m)) warn("property-repaired", "method " + toText(m) + " repaired to \"" + s + "\"", path + "/method");
            } else {
                warn("property-dropped", "method " + toText(m) + " dropped: not manual, automatic or semiautomatic",
                     path + "/method");
            }
        } else if (m) {
            warn("property-dropped", "method " + toText(m) + " dropped: not manual, automatic or semiautomatic", path + "/method");
        }
        if (yyjson_val* a = yyjson_obj_get(v, "algorithm")) {
            yyjson_val* name = yyjson_obj_get(a, "name");
            if (!yyjson_is_obj(a) || !yyjson_is_str(name) || yyjson_get_len(name) == 0) {
                warn("property-dropped", "algorithm " + toText(a) + " dropped: not {name, version} with a name", path + "/algorithm");
            } else {
                p.hasAlgorithm = true;
                p.algorithmName = str(name);
                if (yyjson_val* ver = yyjson_obj_get(a, "version"); yyjson_is_str(ver)) p.algorithmVersion = str(ver);
                else if (ver) warn("property-dropped", "version " + toText(ver) + " dropped: not a string", path + "/algorithm/version");
                p.algorithmExtra = extras(a, {"name", "version"});
            }
        }
        p.extra = extras(v, {"creator", "method", "algorithm"});
        return p;
    }

    ReadOptions opts_;
    IdMaker ids_, layerIds_;
    std::unordered_set<std::string> classNames_;
    std::map<std::string, std::optional<Rgb>> listedColor_;  // the class list's colors
    std::vector<std::pair<std::string, std::optional<Rgb>>> featureClasses_;
    std::vector<Issue> issues_;
};

// ---- writing ------------------------------------------------------------------------------

class Writer {
public:
    Writer() : doc_(yyjson_mut_doc_new(nullptr)) {}

    yyjson_mut_doc* doc() { return doc_.get(); }

    yyjson_mut_val* num(double v) {
        // Integral values as integers, so 100 doesn't come out as 100.0.
        if (std::floor(v) == v && std::abs(v) < 9007199254740992.0) return yyjson_mut_sint(doc(), int64_t(v));
        return yyjson_mut_real(doc(), v);
    }
    yyjson_mut_val* text(const std::string& s) { return yyjson_mut_strncpy(doc(), s.data(), s.size()); }
    void add(yyjson_mut_val* obj, const char* key, yyjson_mut_val* v) { yyjson_mut_obj_add(obj, yyjson_mut_str(doc(), key), v); }

    // Unknown keys come back as values parsed from their saved JSON, so pretty output
    // indents them like everything else.
    yyjson_mut_val* parsed(const std::string& json) {
        DocPtr d = parse(json);
        return yyjson_val_mut_copy(doc(), yyjson_doc_get_root(d.get()));
    }
    void addExtras(yyjson_mut_val* obj, const std::vector<Extra>& ex) {
        for (const Extra& e : ex) yyjson_mut_obj_add(obj, text(e.key), parsed(e.json));
    }

    yyjson_mut_val* position(const geometry::Point& p) {
        yyjson_mut_val* a = yyjson_mut_arr(doc());
        yyjson_mut_arr_append(a, num(p.x));
        yyjson_mut_arr_append(a, num(p.y));
        return a;
    }
    yyjson_mut_val* positions(const std::vector<geometry::Point>& pts) {
        yyjson_mut_val* a = yyjson_mut_arr(doc());
        for (const auto& p : pts) yyjson_mut_arr_append(a, position(p));
        return a;
    }
    yyjson_mut_val* rings(const std::vector<std::vector<geometry::Point>>& rs) {
        yyjson_mut_val* a = yyjson_mut_arr(doc());
        for (const auto& r : rs) yyjson_mut_arr_append(a, positions(r));
        return a;
    }

    yyjson_mut_val* geometry(const Geometry& g) {
        yyjson_mut_val* o = yyjson_mut_obj(doc());
        add(o, "type", yyjson_mut_str(doc(), typeName(g.type)));
        yyjson_mut_val* c = nullptr;
        switch (g.type) {
        case GeometryType::Point: c = position(g.parts.at(0).at(0).at(0)); break;
        case GeometryType::LineString: c = positions(g.parts.at(0).at(0)); break;
        case GeometryType::Polygon: c = rings(g.parts.at(0)); break;
        case GeometryType::MultiPoint:
            c = yyjson_mut_arr(doc());
            for (const auto& part : g.parts) yyjson_mut_arr_append(c, position(part.at(0).at(0)));
            break;
        case GeometryType::MultiLineString:
            c = yyjson_mut_arr(doc());
            for (const auto& part : g.parts) yyjson_mut_arr_append(c, positions(part.at(0)));
            break;
        case GeometryType::MultiPolygon:
            c = yyjson_mut_arr(doc());
            for (const auto& part : g.parts) yyjson_mut_arr_append(c, rings(part));
            break;
        }
        add(o, "coordinates", c);
        return o;
    }

    yyjson_mut_val* feature(const Feature& f) {
        yyjson_mut_val* o = yyjson_mut_obj(doc());
        add(o, "type", yyjson_mut_str(doc(), "Feature"));
        add(o, "id", text(f.id));
        add(o, "geometry", geometry(f.geometry));
        add(o, "properties", parsed(f.properties));
        addExtras(o, f.extra);
        return o;
    }

    yyjson_mut_val* code(const Code& c) {
        yyjson_mut_val* o = yyjson_mut_obj(doc());
        add(o, "scheme", text(c.scheme));
        add(o, "value", text(c.value));
        add(o, "meaning", text(c.meaning));
        if (!c.schemeVersion.empty()) add(o, "schemeVersion", text(c.schemeVersion));
        if (!c.equivalents.empty()) {
            yyjson_mut_val* eq = yyjson_mut_arr(doc());
            for (const Code& e : c.equivalents) yyjson_mut_arr_append(eq, code(e));
            add(o, "equivalents", eq);
        }
        addExtras(o, c.extra);
        return o;
    }

    yyjson_mut_val* layer(const Layer& l) {
        yyjson_mut_val* o = yyjson_mut_obj(doc());
        add(o, "id", text(l.id));
        add(o, "name", text(l.name));
        add(o, "color", text(hex(l.color)));
        add(o, "fillOpacity", num(l.fillOpacity));
        add(o, "strokeWidth", num(l.strokeWidth));
        add(o, "opacity", num(l.opacity));
        add(o, "visible", yyjson_mut_bool(doc(), l.visible));
        if (l.locked) add(o, "locked", yyjson_mut_true(doc()));
        add(o, "type", text(l.type));
        if (l.provenance) {
            const Provenance& p = *l.provenance;
            yyjson_mut_val* po = yyjson_mut_obj(doc());
            if (!p.creator.empty()) add(po, "creator", text(p.creator));
            if (!p.method.empty()) add(po, "method", text(p.method));
            if (p.hasAlgorithm) {
                yyjson_mut_val* a = yyjson_mut_obj(doc());
                add(a, "name", text(p.algorithmName));
                if (!p.algorithmVersion.empty()) add(a, "version", text(p.algorithmVersion));
                addExtras(a, p.algorithmExtra);
                add(po, "algorithm", a);
            }
            addExtras(po, p.extra);
            add(o, "provenance", po);
        }
        addExtras(o, l.extra);
        yyjson_mut_val* fc = yyjson_mut_obj(doc());
        add(fc, "type", yyjson_mut_str(doc(), "FeatureCollection"));
        yyjson_mut_val* arr = yyjson_mut_arr(doc());
        for (const Feature& f : l.features) yyjson_mut_arr_append(arr, feature(f));
        add(fc, "features", arr);
        add(o, "features", fc);
        return o;
    }

    yyjson_mut_val* document(const Document& d) {
        yyjson_mut_val* root = yyjson_mut_obj(doc());
        yyjson_mut_val* block = yyjson_mut_obj(doc());
        add(block, "version", yyjson_mut_str(doc(), kSpecVersion));
        yyjson_mut_val* writer = yyjson_mut_obj(doc());
        add(writer, "name", yyjson_mut_str(doc(), "wsiannotations"));
        add(writer, "version", yyjson_mut_str(doc(), libraryVersion()));
        add(block, "writer", writer);
        addExtras(block, d.wsiAnnotationsExtra);
        add(root, "wsiAnnotations", block);
        if (d.slide) {
            yyjson_mut_val* s = yyjson_mut_obj(doc());
            const Slide& sl = *d.slide;
            auto opt = [&](const char* k, const std::optional<double>& v) {
                if (v) add(s, k, num(*v));
            };
            opt("width", sl.width);
            opt("height", sl.height);
            opt("mppX", sl.mppX);
            opt("mppY", sl.mppY);
            opt("offsetXnm", sl.offsetXnm);
            opt("offsetYnm", sl.offsetYnm);
            addExtras(s, sl.extra);
            add(root, "slide", s);
        }
        if (!d.classes.empty()) {
            yyjson_mut_val* arr = yyjson_mut_arr(doc());
            for (const Class& c : d.classes) {
                yyjson_mut_val* o = yyjson_mut_obj(doc());
                add(o, "name", text(c.name));
                if (c.color) add(o, "color", text(hex(*c.color)));
                if (!c.visible) add(o, "visible", yyjson_mut_false(doc()));
                if (c.category) add(o, "category", code(*c.category));
                if (c.code) add(o, "code", code(*c.code));
                if (!c.modifiers.empty()) {
                    yyjson_mut_val* ms = yyjson_mut_arr(doc());
                    for (const Code& m : c.modifiers) yyjson_mut_arr_append(ms, code(m));
                    add(o, "modifiers", ms);
                }
                addExtras(o, c.extra);
                yyjson_mut_arr_append(arr, o);
            }
            add(root, "classes", arr);
        }
        addExtras(root, d.extra);
        yyjson_mut_val* layers = yyjson_mut_arr(doc());
        for (const Layer& l : d.layers) yyjson_mut_arr_append(layers, layer(l));
        add(root, "layers", layers);
        return root;
    }

    std::string write(yyjson_mut_val* root, bool pretty) {
        yyjson_mut_doc_set_root(doc(), root);
        size_t len = 0;
        yyjson_write_err err{};
        char* s = yyjson_mut_write_opts(doc(), pretty ? YYJSON_WRITE_PRETTY_TWO_SPACES : 0, nullptr, &len, &err);
        if (!s) throw std::runtime_error(std::string("writing JSON failed: ") + err.msg);
        std::string out(s, len);
        std::free(s);
        return out;
    }

private:
    MutDocPtr doc_;
};

}  // namespace

// ---- shared (internal.hpp) ----------------------------------------------------------------

namespace detail {
namespace {

// v's shortest round-trip digits, without leading or trailing zeros ("" for 0), and the
// power of ten of the first: v = ±d.ddd × 10^exp. yyjson finds the digits (shortest, the
// nearest of those when there are several); the layout is ours.
struct Decimal {
    bool negative = false;
    std::string digits;
    int exp = 0;
};

Decimal decimal(double v) {
    Decimal d;
    d.negative = std::signbit(v);
    yyjson_mut_val val;
    yyjson_mut_set_real(&val, std::fabs(v));
    char buf[40];
    const char* end = yyjson_mut_write_number(&val, buf);
    int point = -1, written = 0, exp = 0;
    for (const char* p = buf; p < end; ++p) {
        if (*p == '.') {
            point = written;
        } else if (*p >= '0' && *p <= '9') {
            d.digits += *p;
            ++written;
        } else if (*p == 'e' || *p == 'E') {
            exp = std::atoi(p + 1);
            break;
        }
    }
    if (point < 0) point = written;
    // v = 0.digits × 10^(point + exp)
    int lead = 0;
    while (lead < int(d.digits.size()) && d.digits[size_t(lead)] == '0') ++lead;
    d.digits.erase(0, size_t(lead));
    while (!d.digits.empty() && d.digits.back() == '0') d.digits.pop_back();
    d.exp = point + exp - lead - 1;
    return d;
}

std::string nonFinite(double v) {
    if (std::isnan(v)) return std::signbit(v) ? "-nan" : "nan";
    return v < 0 ? "-inf" : "inf";
}

std::string fixedForm(const Decimal& d) {
    std::string s = d.negative ? "-" : "";
    const int n = int(d.digits.size());
    if (n == 0) return s + "0";
    if (d.exp >= n - 1) {
        s += d.digits;
        s.append(size_t(d.exp - (n - 1)), '0');
    } else if (d.exp >= 0) {
        s.append(d.digits, 0, size_t(d.exp) + 1);
        s += '.';
        s.append(d.digits, size_t(d.exp) + 1, std::string::npos);
    } else {
        s += "0.";
        s.append(size_t(-d.exp - 1), '0');
        s += d.digits;
    }
    return s;
}

}  // namespace

std::string plainDecimal(double v) {
    if (!std::isfinite(v)) return nonFinite(v);
    // From 2^53 every double is an integer, and to_chars writes its exact value, not the
    // shortest digits padded with zeros: the mantissa doubled up to it, in decimal.
    if (std::fabs(v) >= 9007199254740992.0) {
        int e2;
        const double m = std::frexp(std::fabs(v), &e2);  // v = m × 2^e2, m in [0.5, 1)
        std::string digits = std::to_string(uint64_t(std::ldexp(m, 53)));  // least significant last
        for (int i = 53; i < e2; ++i) {
            int carry = 0;
            for (size_t k = digits.size(); k-- > 0;) {
                const int d = (digits[k] - '0') * 2 + carry;
                digits[k] = char('0' + d % 10);
                carry = d / 10;
            }
            if (carry) digits.insert(digits.begin(), char('0' + carry));
        }
        return (std::signbit(v) ? "-" : "") + digits;
    }
    return fixedForm(decimal(v));
}

std::string shortestNumber(double v) {
    if (!std::isfinite(v)) return nonFinite(v);
    const Decimal d = decimal(v);
    if (d.digits.empty()) return fixedForm(d);
    std::string sci = d.negative ? "-" : "";
    sci += d.digits[0];
    if (d.digits.size() > 1) {
        sci += '.';
        sci.append(d.digits, 1, std::string::npos);
    }
    sci += d.exp < 0 ? "e-" : "e+";
    const int e = std::abs(d.exp);
    if (e < 10) sci += '0';
    sci += std::to_string(e);
    // The exact form of a huge number has as many digits as the padded one, give or take
    // one; it's only worked out where it could be the shorter.
    const std::string padded = fixedForm(d);
    if (padded.size() > sci.size() + 1) return sci;
    const std::string fixed = plainDecimal(v);
    return sci.size() < fixed.size() ? sci : fixed;
}

}  // namespace detail

// ---- public -------------------------------------------------------------------------------

geometry::MultiPolygon Geometry::toMultiPolygon() const {
    geometry::MultiPolygon mp;
    if (!isArea()) return mp;
    for (const auto& part : parts) mp.push_back(part);
    return mp;
}

Geometry Geometry::fromShape(const geometry::Shape& s, GeometryType like) {
    Geometry g;
    switch (like) {
    case GeometryType::Point:
    case GeometryType::MultiPoint:
        g.type = s.points.size() == 1 && like == GeometryType::Point ? GeometryType::Point : GeometryType::MultiPoint;
        for (const auto& p : s.points) g.parts.push_back({{p}});
        return g;
    case GeometryType::LineString:
    case GeometryType::MultiLineString:
        g.type = s.lines.size() == 1 && like == GeometryType::LineString ? GeometryType::LineString
                                                                        : GeometryType::MultiLineString;
        for (const auto& l : s.lines) g.parts.push_back({l});
        return g;
    default: return fromMultiPolygon(s.areas);
    }
}

geometry::Shape Geometry::toShape() const {
    geometry::Shape s;
    switch (type) {
    case GeometryType::Point:
    case GeometryType::MultiPoint:
        for (const auto& part : parts) s.points.push_back(part.at(0).at(0));
        break;
    case GeometryType::LineString:
    case GeometryType::MultiLineString:
        for (const auto& part : parts) s.lines.push_back(part.at(0));
        break;
    default: s.areas = toMultiPolygon();
    }
    return s;
}

Geometry Geometry::fromMultiPolygon(const geometry::MultiPolygon& mp) {
    Geometry g;
    g.type = mp.size() == 1 ? GeometryType::Polygon : GeometryType::MultiPolygon;
    g.parts.assign(mp.begin(), mp.end());
    return g;
}

ReadResult readJson(std::string_view text, const ReadOptions& options) { return Reader(options).read(text); }

std::string writeJson(const Document& doc, const WriteOptions& options) {
    Writer w;
    return w.write(w.document(doc), options.pretty);
}

Geometry readGeometry(std::string_view text) {
    DocPtr doc = parse(text);
    Geometry g;
    std::string why;
    if (!readGeometryValue(yyjson_doc_get_root(doc.get()), &g, &why, true)) throw ReadError(why, "bad-geometry");
    return g;
}

std::string writeGeometry(const Geometry& g) {
    Writer w;
    return w.write(w.geometry(g), false);
}

const char* libraryVersion() { return WSIANNOTATIONS_VERSION; }

}  // namespace wsiannotations
