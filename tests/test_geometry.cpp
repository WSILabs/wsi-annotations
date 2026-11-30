#include "doctest.h"
#include "wsiannotations/geometry.hpp"

using namespace wsiannotations::geometry;

namespace {

Ring rect(double x0, double y0, double x1, double y1) {
    return {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}};
}

Ring reversed(Ring r) { return Ring(r.rbegin(), r.rend()); }

size_t holes(const MultiPolygon& mp) {
    size_t n = 0;
    for (const Polygon& p : mp) n += p.size() - 1;
    return n;
}

}  // namespace

TEST_CASE("area: outers minus holes, whatever the orientation") {
    CHECK(area({{rect(0, 0, 10, 10)}}) == 100);
    CHECK(area({{reversed(rect(0, 0, 10, 10))}}) == 100);
    CHECK(area({{rect(0, 0, 30, 30), rect(10, 10, 20, 20)}}) == 800);
    CHECK(area({{rect(0, 0, 30, 30), reversed(rect(10, 10, 20, 20))}}) == 800);
}

TEST_CASE("unite: overlapping squares merge") {
    MultiPolygon r = unite({{{rect(0, 0, 10, 10)}}, {{rect(5, 5, 15, 15)}}});
    CHECK(r.size() == 1);
    CHECK(holes(r) == 0);
    CHECK(area(r) == 175);
}

TEST_CASE("unite: orientation doesn't matter") {
    MultiPolygon r = unite({{{rect(0, 0, 10, 10)}}, {{reversed(rect(5, 5, 15, 15))}}});
    CHECK(r.size() == 1);
    CHECK(area(r) == 175);
}

TEST_CASE("unite: a hole stays a hole, and filling it removes it") {
    Polygon donut{rect(0, 0, 30, 30), rect(10, 10, 20, 20)};
    MultiPolygon alone = unite({{donut}});
    CHECK(alone.size() == 1);
    CHECK(holes(alone) == 1);
    CHECK(area(alone) == 800);
    MultiPolygon filled = unite({{donut}, {{rect(10, 10, 20, 20)}}});
    CHECK(holes(filled) == 0);
    CHECK(area(filled) == 900);
}

TEST_CASE("unite: an island inside a hole is a polygon of its own") {
    MultiPolygon r = unite({{{rect(0, 0, 50, 50), rect(10, 10, 40, 40)}}, {{rect(20, 20, 30, 30)}}});
    CHECK(r.size() == 2);
    CHECK(holes(r) == 1);
    CHECK(area(r) == 2500 - 900 + 100);
}

TEST_CASE("unite: results are closed rings; open input is fine") {
    Ring open{{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    MultiPolygon r = unite({{{open}}});
    REQUIRE(r.size() == 1);
    CHECK(r[0][0].front() == r[0][0].back());
    CHECK(area(r) == 100);
}

TEST_CASE("unite: coordinates are kept to 1/256 px") {
    MultiPolygon r = unite({{{rect(0.5, 0.5, 10.25, 10.25)}}});
    CHECK(area(r) == 9.75 * 9.75);  // exact: 0.5 and 10.25 are whole multiples of 1/256
}
