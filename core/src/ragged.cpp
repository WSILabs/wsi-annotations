// Ragged arrays (shapely's to_ragged_array and from_ragged_array, GeoArrow's layout): many
// geometries of one family as one coordinate array and offset arrays, so they cross into
// numpy without a call, or a parse, per geometry.
#include <cmath>
#include <stdexcept>
#include <string>

#include "wsiannotations/json.hpp"

namespace wsiannotations {

namespace {

RaggedFamily familyOf(GeometryType t) {
    switch (t) {
    case GeometryType::Point:
    case GeometryType::MultiPoint: return RaggedFamily::Points;
    case GeometryType::LineString:
    case GeometryType::MultiLineString: return RaggedFamily::Lines;
    default: return RaggedFamily::Polygons;
    }
}

bool isMulti(GeometryType t) {
    return t == GeometryType::MultiPoint || t == GeometryType::MultiLineString || t == GeometryType::MultiPolygon;
}

const char* familyName(RaggedFamily f) {
    return f == RaggedFamily::Points ? "points" : f == RaggedFamily::Lines ? "lines" : "polygons";
}

void put(RaggedArrays& r, const std::vector<geometry::Point>& pts) {
    for (const auto& p : pts) {
        r.coords.push_back(p.x);
        r.coords.push_back(p.y);
    }
}
int64_t points(const RaggedArrays& r) { return int64_t(r.coords.size() / 2); }

[[noreturn]] void bad(const std::string& why) { throw std::invalid_argument("ragged arrays: " + why); }

}  // namespace

RaggedArrays toRagged(const std::vector<const Geometry*>& geoms, RaggedFamily family) {
    RaggedArrays r;
    // The family, if not given: the one every geometry is in.
    if (family == RaggedFamily::Any) {
        for (const Geometry* g : geoms) {
            const RaggedFamily f = familyOf(g->type);
            if (family == RaggedFamily::Any) family = f;
            else if (f != family)
                bad(std::string("geometries of more than one family (") + familyName(family) + " and " + familyName(f) +
                    "): say which");
        }
        if (family == RaggedFamily::Any) family = RaggedFamily::Polygons;  // nothing given
    }
    // One of each geometry, in order; the Multi type when any of them is one (as shapely).
    std::vector<const Geometry*> picked;
    bool multi = false;
    for (size_t i = 0; i < geoms.size(); ++i) {
        if (familyOf(geoms[i]->type) != family) continue;
        picked.push_back(geoms[i]);
        r.index.push_back(int64_t(i));
        multi = multi || isMulti(geoms[i]->type);
    }
    switch (family) {
    case RaggedFamily::Points:
        r.type = multi ? 4 : 0;
        if (multi) r.offsets.resize(1, {0});
        for (const Geometry* g : picked) {
            for (const auto& part : g->parts) put(r, part.at(0));
            if (multi) r.offsets[0].push_back(points(r));
        }
        break;
    case RaggedFamily::Lines:
        r.type = multi ? 5 : 1;
        r.offsets.resize(multi ? 2 : 1, {0});
        for (const Geometry* g : picked) {
            for (const auto& part : g->parts) {
                put(r, part.at(0));
                r.offsets[0].push_back(points(r));
            }
            if (multi) r.offsets[1].push_back(int64_t(r.offsets[0].size() - 1));
        }
        break;
    default:
        r.type = multi ? 6 : 3;
        r.offsets.resize(multi ? 3 : 2, {0});
        for (const Geometry* g : picked) {
            for (const auto& part : g->parts) {
                for (const auto& ring : part) {
                    put(r, ring);
                    r.offsets[0].push_back(points(r));
                }
                r.offsets[1].push_back(int64_t(r.offsets[0].size() - 1));
            }
            if (multi) r.offsets[2].push_back(int64_t(r.offsets[1].size() - 1));
        }
    }
    return r;
}

std::vector<Geometry> fromRagged(int type, const double* coords, size_t pointCount,
                                 const std::vector<std::pair<const int64_t*, size_t>>& offsets) {
    size_t want;
    GeometryType single;
    switch (type) {
    case 0: want = 0, single = GeometryType::Point; break;
    case 1: want = 1, single = GeometryType::LineString; break;
    case 3: want = 2, single = GeometryType::Polygon; break;
    case 4: want = 1, single = GeometryType::Point; break;
    case 5: want = 2, single = GeometryType::LineString; break;
    case 6: want = 3, single = GeometryType::Polygon; break;
    default: bad("geometry type " + std::to_string(type) + " isn't 0, 1, 3, 4, 5 or 6 (shapely's GeometryType)");
    }
    if (offsets.size() != want)
        bad("geometry type " + std::to_string(type) + " takes " + std::to_string(want) + " offset arrays, not " +
            std::to_string(offsets.size()));
    if (pointCount && !coords) bad("no coordinates");
    // Each offset array indexes the level below it (the first, the coordinates); each must
    // start at 0, never go down, and end at that level's length.
    size_t below = pointCount;
    for (size_t k = 0; k < offsets.size(); ++k) {
        const auto& [o, n] = offsets[k];
        if (n == 0 || !o) bad("offset array " + std::to_string(k) + " is empty (it starts with 0)");
        if (o[0] != 0) bad("offset array " + std::to_string(k) + " doesn't start at 0");
        for (size_t i = 1; i < n; ++i)
            if (o[i] < o[i - 1]) bad("offset array " + std::to_string(k) + " goes down at " + std::to_string(i));
        if (uint64_t(o[n - 1]) != below)
            bad("offset array " + std::to_string(k) + " ends at " + std::to_string(o[n - 1]) + ", not " +
                std::to_string(below));
        below = n - 1;
    }
    auto at = [&](int64_t i) {
        const geometry::Point p{coords[2 * i], coords[2 * i + 1]};
        if (!std::isfinite(p.x) || !std::isfinite(p.y))
            bad("a coordinate that isn't a finite number (an empty point?) at " + std::to_string(i));
        return p;
    };
    auto line = [&](int64_t from, int64_t to, bool ring) {
        std::vector<geometry::Point> pts;
        pts.reserve(size_t(to - from) + 1);
        for (int64_t i = from; i < to; ++i) pts.push_back(at(i));
        if (ring) {
            if (!pts.empty() && !(pts.front() == pts.back())) pts.push_back(pts.front());  // closed, as on read
            if (pts.size() < 4) bad("a ring has fewer than 3 distinct positions");
        } else if (pts.size() < 2) {
            bad("a line has fewer than 2 positions");
        }
        return pts;
    };
    auto polygon = [&](const int64_t* rings, int64_t p) {
        const int64_t* ro = offsets[0].first;
        std::vector<std::vector<geometry::Point>> part;
        if (rings[p + 1] == rings[p]) bad("a polygon has no rings (an empty polygon?)");
        for (int64_t k = rings[p]; k < rings[p + 1]; ++k) part.push_back(line(ro[k], ro[k + 1], true));
        return part;
    };

    std::vector<Geometry> out;
    const size_t count = want == 0 ? pointCount : offsets.back().second - 1;
    out.reserve(count);
    for (size_t gi = 0; gi < count; ++gi) {
        Geometry g;
        g.type = type >= 4 ? GeometryType(int(single) + 3) : single;
        switch (type) {
        case 0: g.parts = {{{at(int64_t(gi))}}}; break;
        case 1: g.parts = {{line(offsets[0].first[gi], offsets[0].first[gi + 1], false)}}; break;
        case 3: g.parts = {polygon(offsets[1].first, int64_t(gi))}; break;
        case 4:
            for (int64_t i = offsets[0].first[gi]; i < offsets[0].first[gi + 1]; ++i) g.parts.push_back({{at(i)}});
            break;
        case 5:
            for (int64_t l = offsets[1].first[gi]; l < offsets[1].first[gi + 1]; ++l)
                g.parts.push_back({line(offsets[0].first[l], offsets[0].first[l + 1], false)});
            break;
        default:
            for (int64_t p = offsets[2].first[gi]; p < offsets[2].first[gi + 1]; ++p)
                g.parts.push_back(polygon(offsets[1].first, p));
        }
        out.push_back(std::move(g));
    }
    return out;
}

}  // namespace wsiannotations
