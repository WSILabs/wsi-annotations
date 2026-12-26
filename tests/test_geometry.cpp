#include "doctest.h"
#include "wsiannotations/geometry.hpp"

#include <chrono>
#include <cmath>
#include <stdexcept>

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

TEST_CASE("unite: many holes each go to the outline that holds them") {
    // 40 frames side by side, each with a 10 x 10 grid of holes and, in the first hole, an
    // island with a hole of its own: every hole has one outline it belongs to among 80.
    MultiPolygon in;
    for (int k = 0; k < 40; ++k) {
        const double x = k * 300.0;
        Polygon frame{rect(x, 0, x + 210, 210)};
        for (int i = 0; i < 10; ++i)
            for (int j = 0; j < 10; ++j) frame.push_back(rect(x + 10 + i * 20, 10 + j * 20, x + 20 + i * 20, 20 + j * 20));
        in.push_back(frame);
        in.push_back({rect(x + 12, 12, x + 18, 18), rect(x + 14, 14, x + 16, 16)});
    }
    const MultiPolygon r = unite({in});
    CHECK(r.size() == 80);
    size_t frames = 0, islands = 0;
    for (const Polygon& poly : r) {
        if (poly.size() == 101) {
            ++frames;
            CHECK(area({poly}) == 210 * 210 - 100 * 100);
        } else if (poly.size() == 2) {
            ++islands;
            CHECK(area({poly}) == 36 - 4);
        }
    }
    CHECK(frames == 40);
    CHECK(islands == 40);
}

TEST_CASE("unite: thousands of holes in a large outline stay fast") {
    // A 200,000-vertex circle with 8,000 square holes (issue 52). About 0.2 s; it took 40 s
    // while turning Clipper2's result into polygons compared every vertex, edge and hole of a
    // ring with every other. The limit is loose enough for a sanitizer build on a busy
    // runner and far below that.
    const int n = 200000, side = 90;
    const double radius = 40000, pi = 3.14159265358979323846;
    Polygon poly(1);
    for (int i = 0; i <= n; ++i)
        poly[0].push_back({radius * std::cos(2 * pi * (i % n) / n), radius * std::sin(2 * pi * (i % n) / n)});
    const double cell = radius * 1.3 / side, half = cell * 0.25;
    int made = 0;
    for (int i = 0; i < side * side && made < 8000; ++i, ++made) {
        const double cx = (i % side - side / 2.0 + 0.5) * cell, cy = (i / side - side / 2.0 + 0.5) * cell;
        poly.push_back(rect(cx - half, cy - half, cx + half, cy + half));
    }
    const auto start = std::chrono::steady_clock::now();
    const MultiPolygon r = unite({{poly}});
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(r.size() == 1);
    CHECK(holes(r) == 8000);
    CHECK(seconds < 15);
}

TEST_CASE("unite: a ring with a vertex on its own edge is split there") {
    // A notch from the top edge down to (5, 0), on the bottom edge: two pieces touching at a
    // point, which OGC calls two polygons, not one ring touching itself.
    const Ring notched{{0, 0}, {10, 0}, {10, 10}, {6, 10}, {5, 0}, {4, 10}, {0, 10}, {0, 0}};
    const MultiPolygon r = unite({{{notched}}});
    CHECK(r.size() == 2);
    CHECK(holes(r) == 0);
    CHECK(area(r) == 90);
    CHECK(validity(r).valid);
}

TEST_CASE("unite: a large ring touching itself is split there, on an edge or at a vertex") {
    // The notched square, 1,000 px wide, with points along its edges: few (checked vertex by
    // edge) and thousands (in cells). With 7 segments a side the touch at (500, 0) is on an
    // edge of the bottom; with 8 it's one of its points.
    const std::vector<Point> corners{{0, 0}, {1000, 0}, {1000, 1000}, {600, 1000}, {500, 0}, {400, 1000}, {0, 1000}};
    for (int per : {1, 7, 8, 700, 800}) {
        Ring ring;
        for (size_t c = 0; c < corners.size(); ++c) {
            const Point& a = corners[c];
            const Point& b = corners[(c + 1) % corners.size()];
            for (int k = 0; k < per; ++k) ring.push_back({a.x + (b.x - a.x) * k / per, a.y + (b.y - a.y) * k / per});
        }
        ring.push_back(ring.front());
        CAPTURE(per);
        const MultiPolygon r = unite({{{ring}}});
        CHECK(r.size() == 2);
        CHECK(holes(r) == 0);
        CHECK(area(r) == doctest::Approx(900000));
        CHECK(validity(r).valid);
    }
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

// ---- booleans ----

TEST_CASE("difference, intersection, symmetric difference") {
    const MultiPolygon a{{rect(0, 0, 10, 10)}}, b{{rect(5, 5, 15, 15)}};
    CHECK(area(difference(a, b)) == 75);
    CHECK(area(intersection(a, b)) == 25);
    CHECK(area(symmetricDifference(a, b)) == 150);
    CHECK(difference(a, a).empty());
    CHECK(intersection(a, {{rect(20, 20, 30, 30)}}).empty());
    MultiPolygon punched = difference({{rect(0, 0, 30, 30)}}, {{rect(10, 10, 20, 20)}});
    CHECK(punched.size() == 1);
    CHECK(holes(punched) == 1);
    CHECK(area(punched) == 800);
}

// ---- offset and buffer ----

TEST_CASE("offset grows and shrinks, by corner style") {
    const MultiPolygon sq{{rect(0, 0, 10, 10)}};
    OffsetOptions miter;
    miter.join = Join::Miter;
    CHECK(area(offset(sq, 1, miter)) == 144);
    CHECK(area(offset(sq, 1)) == doctest::Approx(100 + 40 + 3.14159).epsilon(0.005));  // round corners
    OffsetOptions bevel;
    bevel.join = Join::Bevel;
    CHECK(area(offset(sq, 1, bevel)) == doctest::Approx(144 - 2).epsilon(0.001));  // corners cut by 1/2 each
    CHECK(area(offset(sq, -2)) == 36);
    CHECK(offset(sq, -6).empty());
    CHECK(area(offset(sq, 0)) == 100);
}

TEST_CASE("offset merges overlapping polygons first") {
    MultiPolygon r = offset({{rect(0, 0, 10, 10)}, {rect(5, 0, 15, 10)}}, 1, OffsetOptions{Join::Miter, 2, {}});
    CHECK(r.size() == 1);
    CHECK(area(r) == 17 * 12);
}

TEST_CASE("offset and buffer refuse a distance or a result past the coordinate range") {
    const MultiPolygon sq{{rect(0, 0, 10, 10)}};
    CHECK_NOTHROW(offset(sq, 1e15));
    CHECK_THROWS_AS(offset(sq, 1e16), std::invalid_argument);
    CHECK_THROWS_AS(offset(sq, -1e16), std::invalid_argument);
    CHECK_THROWS_AS(buffer(Line{{0, 0}, {10, 0}}, 1e16), std::invalid_argument);
    // The distance is in range, but a miter this sharp reaches 50 times as far.
    const MultiPolygon spike{{{{0, 0}, {1000, 20}, {0, 40}, {0, 0}}}};
    CHECK_THROWS_AS(offset(spike, 1e15, OffsetOptions{Join::Miter, 100, {}}), std::invalid_argument);
    CHECK_NOTHROW(offset(spike, 1e15, OffsetOptions{Join::Miter, 2, {}}));
}

TEST_CASE("buffer a line: round, flat or square ends") {
    const Line l{{0, 0}, {10, 0}};
    BufferOptions o;
    CHECK(area(buffer(l, 1, o)) == doctest::Approx(20 + 3.14159).epsilon(0.005));
    o.end = End::Flat;
    CHECK(area(buffer(l, 1, o)) == 20);
    o.end = End::Square;
    CHECK(area(buffer(l, 1, o)) == 24);
    CHECK(buffer(l, 0, o).empty());
    CHECK(buffer(Line{{0, 0}}, 1, o).empty());
}

TEST_CASE("buffer: slivers Clipper2's offset puts at a hole's level stay filled (issue 78)") {
    // A band's outline, overlapping itself, buffered again: Clipper2's tree has tiny rings at
    // a hole's level that turn the way outlines do. Clipper2 fills them (NonZero winding 2),
    // so they aren't holes; they were, turning the way their outline does. Every hole turns
    // the other way. Some of the holes are slivers Clipper2 rounds into crossing themselves
    // (issue 83); they're untangled, so the result is valid.
    Line stroke;
    for (int i = 0; i <= 200; ++i) stroke.push_back({1000 + i * 7.3, 2000 + 120 * std::sin(i * 0.11) + 0.37 * i});
    const Line outline = buffer(stroke, 20)[0][0];
    for (Join join : {Join::Round, Join::Miter, Join::Square}) {
        BufferOptions o;
        o.join = join;
        const MultiPolygon r = buffer(outline, 20, o);
        size_t backwards = 0;
        for (const Polygon& p : r)
            for (size_t k = 1; k < p.size(); ++k) backwards += (ringArea(p[k]) > 0) == (ringArea(p[0]) > 0);
        CHECK(backwards == 0);
        CHECK(validity(r).valid);
    }
}

// ---- simplify and split ----

TEST_CASE("simplify drops vertices within the tolerance") {
    // A square with a slight bump in the middle of each side.
    Ring bumpy{{0, 0}, {5, 0.1}, {10, 0}, {9.9, 5}, {10, 10}, {5, 9.9}, {0, 10}, {0.1, 5}, {0, 0}};
    MultiPolygon s = simplify(MultiPolygon{{bumpy}}, 0.5);
    REQUIRE(s.size() == 1);
    CHECK(s[0][0].size() == 5);  // 4 corners, closed
    CHECK(area(s) == 100);
    CHECK(simplify(MultiPolygon{{bumpy}}, 0.01)[0][0].size() == 9);
    Line wobbly{{0, 0}, {3, 0.2}, {6, -0.2}, {10, 0}};
    CHECK(simplify(wobbly, 0.5).size() == 2);
    CHECK(simplify(wobbly, 0.1).size() == 4);
    Line three{{0, 0}, {5, 0.2}, {10, 0}};
    CHECK(simplify(three, 0.5).size() == 3);  // Clipper2 leaves paths under 4 points as they are
}

TEST_CASE("split along a line, as openscope cuts") {
    const MultiPolygon sq{{rect(0, 0, 10, 10)}};
    MultiPolygon two = splitByLines(sq, {Line{{5, -1}, {5, 11}}});
    CHECK(two.size() == 2);
    CHECK(area(two) == doctest::Approx(100 - kCutWidth * 10).epsilon(1e-3));
    CHECK(splitByLines(sq, {Line{{5, -1}, {5, 11}}, Line{{-1, 5}, {11, 5}}}).size() == 4);
    CHECK(splitByLines(sq, {Line{{20, 0}, {30, 0}}}).size() == 1);  // misses
    CHECK(splitByLines(sq, {Line{{5, 2}, {5, 8}}}).size() == 1);    // doesn't cross
}

// ---- measures and units ----

TEST_CASE("length and perimeter") {
    CHECK(length(Line{{0, 0}, {3, 4}, {3, 10}}) == 11);
    CHECK(perimeter({{rect(0, 0, 30, 30), rect(10, 10, 20, 20)}}) == 160);
}

TEST_CASE("µm units: measures") {
    const Units square = Units::microns(0.5, 0.5);
    CHECK(area({{rect(0, 0, 10, 10)}}, square) == 25);
    CHECK(length(Line{{0, 0}, {10, 0}}, square) == 5);
    const Units tall = Units::microns(0.5, 0.25);
    CHECK(area({{rect(0, 0, 10, 10)}}, tall) == 12.5);
    CHECK(length(Line{{0, 0}, {0, 10}}, tall) == 2.5);
    CHECK_THROWS(Units::microns(0, 1));
}

TEST_CASE("µm units: square pixels give the pixel result, scaled") {
    const Units u = Units::microns(0.5, 0.5);
    BufferOptions o;
    o.end = End::Flat;
    o.units = u;
    MultiPolygon b = buffer(Line{{0, 0}, {10, 0}}, 1, o);  // 1 µm = 2 px each side
    CHECK(area(b) == 40);
    CHECK(area(b, u) == 10);  // 5 µm long, 2 µm wide
    OffsetOptions m;
    m.join = Join::Miter;
    m.units = u;
    CHECK(area(offset({{rect(0, 0, 10, 10)}}, 1, m)) == 14 * 14);
}

TEST_CASE("µm units: non-square pixels buffer round in µm") {
    const Units u = Units::microns(0.5, 0.25);  // a pixel is twice as wide as it is tall
    BufferOptions o;
    o.end = End::Flat;
    o.units = u;
    // 1 µm each side of a horizontal line: 4 px up and down.
    MultiPolygon h = buffer(Line{{0, 0}, {10, 0}}, 1, o);
    CHECK(area(h) == 80);
    CHECK(area(h, u) == 10);
    // ... and of a vertical one: 2 px left and right.
    MultiPolygon v = buffer(Line{{0, 0}, {0, 20}}, 1, o);
    CHECK(area(v) == 80);
    CHECK(area(v, u) == 10);
    // Round ends are round in µm: a point-like line buffers to a 1 µm circle.
    BufferOptions round;
    round.units = u;
    CHECK(area(buffer(Line{{0, 0}, {0.001, 0}}, 1, round), u) == doctest::Approx(3.14159).epsilon(0.01));
}
