// Predicates and distance, with shapely's (OGC) meanings, case by case.
#include <cmath>

#include "doctest.h"
#include "wsiannotations/geometry.hpp"

using namespace wsiannotations::geometry;

namespace {

Shape area(double x0, double y0, double x1, double y1) {
    Shape s;
    s.areas = {{{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}}}};
    return s;
}
Shape donut() {
    Shape s = area(0, 0, 30, 30);
    s.areas[0].push_back({{10, 10}, {20, 10}, {20, 20}, {10, 20}, {10, 10}});
    return s;
}
Shape point(double x, double y) {
    Shape s;
    s.points = {{x, y}};
    return s;
}
Shape line(std::initializer_list<Point> pts) {
    Shape s;
    s.lines = {Line(pts)};
    return s;
}

}  // namespace

TEST_CASE("point and area") {
    const Shape sq = area(0, 0, 10, 10);
    CHECK(intersects(point(5, 5), sq));
    CHECK(within(point(5, 5), sq));
    CHECK(contains(sq, point(5, 5)));
    CHECK(!touches(point(5, 5), sq));
    // on the boundary: intersects and touches, covered by but not within
    CHECK(intersects(point(10, 5), sq));
    CHECK(touches(point(10, 5), sq));
    CHECK(!within(point(10, 5), sq));
    CHECK(coveredBy(point(10, 5), sq));
    CHECK(touches(point(0, 0), sq));  // a corner
    CHECK(disjoint(point(11, 5), sq));
    // a hole is outside
    CHECK(disjoint(point(15, 15), donut()));
    CHECK(within(point(5, 5), donut()));
    CHECK(touches(point(10, 15), donut()));  // on the hole's edge
}

TEST_CASE("area and area") {
    const Shape sq = area(0, 0, 10, 10);
    CHECK(intersects(sq, area(5, 5, 15, 15)));
    CHECK(!touches(sq, area(5, 5, 15, 15)));
    CHECK(!within(sq, area(5, 5, 15, 15)));
    CHECK(touches(sq, area(10, 0, 20, 10)));   // sharing an edge
    CHECK(touches(sq, area(10, 10, 20, 20)));  // sharing a corner
    CHECK(disjoint(sq, area(11, 0, 20, 10)));
    CHECK(within(area(2, 2, 8, 8), sq));
    CHECK(within(area(0, 0, 5, 5), sq));  // inside, touching the boundary from within
    CHECK(contains(sq, area(0, 0, 5, 5)));
    CHECK(covers(sq, sq));
    CHECK(equals(sq, area(0, 0, 10, 10)));
    CHECK(!equals(sq, area(0, 0, 10, 11)));
    // in the hole: disjoint from the donut, though inside its outer ring
    CHECK(disjoint(area(12, 12, 18, 18), donut()));
    CHECK(touches(area(10, 10, 20, 20), donut()));  // filling the hole exactly
    // an island in the hole is a part of its own
    Shape island = donut();
    island.areas.push_back({{{12, 12}, {18, 12}, {18, 18}, {12, 18}, {12, 12}}});
    CHECK(within(area(13, 13, 14, 14), island));
}

TEST_CASE("line and area") {
    const Shape sq = area(0, 0, 10, 10);
    CHECK(within(line({{2, 2}, {8, 8}}), sq));
    CHECK(intersects(line({{-5, 5}, {15, 5}}), sq));  // crosses, no vertex inside
    CHECK(!within(line({{-5, 5}, {15, 5}}), sq));
    CHECK(touches(line({{0, -5}, {0, 15}}), sq));  // along the left edge
    CHECK(coveredBy(line({{0, 2}, {0, 8}}), sq));  // on the edge: covered, not within
    CHECK(!within(line({{0, 2}, {0, 8}}), sq));
    CHECK(touches(line({{10, 5}, {20, 5}}), sq));  // starts on the boundary, goes out
    CHECK(disjoint(line({{11, 0}, {11, 10}}), sq));
    CHECK(intersects(line({{-5, -5}, {15, 15}}), sq));  // through two corners
    CHECK(!within(line({{5, 5}, {15, 15}}), sq));
}

TEST_CASE("line and line, point and line") {
    const Shape h = line({{0, 0}, {10, 0}});
    CHECK(intersects(h, line({{5, -5}, {5, 5}})));
    CHECK(!touches(h, line({{5, -5}, {5, 5}})));  // a crossing meets their interiors
    CHECK(touches(h, line({{10, 0}, {10, 5}})));  // end to end
    CHECK(touches(h, line({{5, 0}, {5, 5}})));    // one's end on the other's middle
    CHECK(!touches(h, line({{2, 0}, {8, 0}})));   // overlapping
    CHECK(within(line({{2, 0}, {8, 0}}), h));
    CHECK(disjoint(h, line({{0, 1}, {10, 1}})));
    CHECK(within(point(5, 0), h));
    CHECK(touches(point(0, 0), h));  // a line's end is its boundary
    CHECK(disjoint(point(5, 1), h));
    CHECK(equals(point(1, 2), point(1, 2)));
    CHECK(disjoint(point(1, 2), point(1, 3)));
}

TEST_CASE("distance and nearest points") {
    const Shape sq = area(0, 0, 10, 10);
    CHECK(distance(point(15, 5), sq) == 5);
    CHECK(distance(point(13, 14), sq) == 5);  // to the corner (10, 10)
    CHECK(distance(point(5, 5), sq) == 0);
    CHECK(distance(point(15, 15), donut()) == 5);  // the hole is outside: 5 px to its edge
    CHECK(distance(area(20, 0, 30, 10), sq) == 10);
    CHECK(distance(line({{12, -5}, {12, 15}}), sq) == 2);
    NearestPoints n = nearestPoints(point(15, 5), sq);
    CHECK(n.a == Point{15, 5});
    CHECK(n.b == Point{10, 5});
    CHECK(n.distance == 5);
    n = nearestPoints(point(5, 5), sq);
    CHECK(n.distance == 0);
    CHECK(n.a == n.b);
}

TEST_CASE("distance in µm, with non-square pixels") {
    const Units u = Units::microns(0.5, 0.25);
    CHECK(distance(point(20, 0), point(0, 0), u) == 10);  // 20 px wide = 10 µm
    CHECK(distance(point(0, 20), point(0, 0), u) == 5);   // 20 px tall = 5 µm
    CHECK(dwithin(point(0, 20), point(0, 0), 5, u));
    CHECK(!dwithin(point(20, 0), point(0, 0), 5, u));
}

TEST_CASE("select: many items against one region") {
    const Shape sq = area(0, 0, 10, 10);
    const std::vector<Shape> items{point(5, 5),  point(10, 5), point(15, 5), line({{-5, 5}, {15, 5}}),
                                   area(2, 2, 3, 3), area(20, 20, 30, 30)};
    CHECK(select(items, Predicate::Within, sq) == std::vector<size_t>{0, 4});
    CHECK(select(items, Predicate::CoveredBy, sq) == std::vector<size_t>{0, 1, 4});
    CHECK(select(items, Predicate::Intersects, sq) == std::vector<size_t>{0, 1, 3, 4});
    CHECK(select(items, Predicate::Disjoint, sq) == std::vector<size_t>{2, 5});
    CHECK(select(items, Predicate::Touches, sq) == std::vector<size_t>{1});
    CHECK(select(items, Predicate::DWithin, sq, 5) == std::vector<size_t>{0, 1, 2, 3, 4});
    CHECK(select(items, Predicate::DWithin, sq, 4.9) == std::vector<size_t>{0, 1, 3, 4});
    CHECK(select(items, Predicate::DWithin, sq, 14.2) == std::vector<size_t>{0, 1, 2, 3, 4, 5});  // 10√2 = 14.14
    CHECK(select(items, Predicate::DWithin, sq, 14.1) == std::vector<size_t>{0, 1, 2, 3, 4});
}

TEST_CASE("select: many points against a detailed region") {
    // A 4096-vertex circle of radius 1000, and 99,856 points on a 7 px grid around it.
    const double pi = 3.14159265358979323846;
    Shape circle;
    Ring r;
    for (int i = 0; i <= 4096; ++i)
        r.push_back({1000 * std::cos(2 * pi * (i % 4096) / 4096), 1000 * std::sin(2 * pi * (i % 4096) / 4096)});
    circle.areas = {{r}};
    std::vector<Shape> pts;
    for (int i = 0; i < 316 * 316; ++i) pts.push_back(point(-1100 + (i % 316) * 7, -1100 + (i / 316) * 7));
    const auto inside = select(pts, Predicate::Within, circle);
    CHECK(double(inside.size()) == doctest::Approx(pi * 1000 * 1000 / 49).epsilon(0.01));
    const auto near = select(pts, Predicate::DWithin, circle, 50);
    CHECK(double(near.size()) == doctest::Approx(pi * 1050 * 1050 / 49).epsilon(0.01));
}

// ---- bounds, clipping to a rectangle, representative points ----

TEST_CASE("bounds") {
    Bounds b = bounds(donut());
    CHECK(b.x0 == 0);
    CHECK(b.y1 == 30);
    CHECK(bounds(Shape{}).empty());
    Shape mixed = line({{-5, 2}, {3, 40}});
    mixed.points = {{50, -1}};
    b = bounds(mixed);
    CHECK(b.x0 == -5);
    CHECK(b.y0 == -1);
    CHECK(b.x1 == 50);
    CHECK(b.y1 == 40);
}

TEST_CASE("clip to a rectangle: areas keep their holes, lines are cut, points filtered") {
    const Bounds tile{5, 5, 25, 25};
    Shape c = clipToRect(donut(), tile);
    REQUIRE(c.areas.size() == 1);
    CHECK(c.areas[0].size() == 2);                 // the hole is still a hole
    CHECK(area(c.areas) == doctest::Approx(400 - 100));
    CHECK(clipToRect(donut(), Bounds{12, 12, 18, 18}).areas.empty());  // a tile in the hole
    CHECK(area(clipToRect(donut(), Bounds{-5, -5, 2, 2}).areas) == 4);
    Shape cut = clipToRect(line({{0, 10}, {30, 10}}), tile);
    REQUIRE(cut.lines.size() == 1);
    CHECK(length(cut.lines[0]) == 20);
    Shape pts;
    pts.points = {{5, 5}, {25, 10}, {26, 10}, {0, 0}};
    CHECK(clipToRect(pts, tile).points.size() == 2);  // edges included
}

TEST_CASE("centroid") {
    CHECK(centroid(area(0, 0, 10, 20)) == Point{5, 10});
    Point c = centroid(donut());
    CHECK(c.x == doctest::Approx(15));
    CHECK(c.y == doctest::Approx(15));
    // An L: the centroid of two rectangles weighted by area.
    Shape l;
    l.areas = {{{{0, 0}, {30, 0}, {30, 10}, {10, 10}, {10, 30}, {0, 30}, {0, 0}}}};
    c = centroid(l);
    CHECK(c.x == doctest::Approx((300 * 15 + 200 * 5) / 500.0));
    CHECK(c.y == doctest::Approx((300 * 5 + 200 * 20) / 500.0));
    CHECK(centroid(line({{0, 0}, {10, 0}, {10, 10}})) == Point{7.5, 2.5});
    CHECK_THROWS(centroid(Shape{}));
}

TEST_CASE("point on surface: inside, even where the centroid isn't") {
    Shape l;  // an L: its centroid (11, 11) is outside it
    l.areas = {{{{0, 0}, {30, 0}, {30, 10}, {10, 10}, {10, 30}, {0, 30}, {0, 0}}}};
    CHECK(!within(Shape{{centroid(l)}, {}, {}}, l));
    const Point p = pointOnSurface(l);
    CHECK(within(Shape{{p}, {}, {}}, l));
    // A donut: its centroid is in the hole; the point isn't.
    const Point q = pointOnSurface(donut());
    CHECK(within(Shape{{q}, {}, {}}, donut()));
    // A sliver thinner than a pixel.
    const Point r = pointOnSurface(area(0, 0, 1000, 0.01));
    CHECK(within(Shape{{r}, {}, {}}, area(0, 0, 1000, 0.01)));
    // Lines: an interior vertex; points: the one nearest their centroid.
    CHECK(pointOnSurface(line({{0, 0}, {10, 0}, {10, 10}})) == Point{10, 0});
    Shape pts;
    pts.points = {{0, 0}, {4, 4}, {10, 10}};
    CHECK(pointOnSurface(pts) == Point{4, 4});
}

TEST_CASE("maximum inscribed circle") {
    Circle c = maximumInscribedCircle(area(0, 0, 10, 20).areas);
    CHECK(c.radius == doctest::Approx(5).epsilon(1e-3));
    CHECK(c.center.x == doctest::Approx(5).epsilon(1e-3));
    // In the donut's corner the circle touches the two outer edges and the hole's corner:
    // center (r, r) with r = √2 (10 - r), so r = 10√2 / (1 + √2).
    c = maximumInscribedCircle(donut().areas);
    CHECK(c.radius == doctest::Approx(10 * std::sqrt(2.0) / (1 + std::sqrt(2.0))).epsilon(1e-3));
}

// ---- convex hull and size ----

TEST_CASE("convex hull") {
    Shape l;  // an L: its hull fills in the notch
    l.areas = {{{{0, 0}, {30, 0}, {30, 10}, {10, 10}, {10, 30}, {0, 30}, {0, 0}}}};
    const Ring h = convexHull(l);
    CHECK(h.front() == h.back());
    CHECK(std::abs(ringArea(h)) == 900 - 200);  // the notch's triangle, 20 x 20 / 2
    CHECK(convexHull(point(1, 2)).size() == 1);
}

TEST_CASE("size of a 10 x 20 rectangle") {
    const Shape r = area(0, 0, 10, 20);
    const Segment f = feretDiameter(r);
    CHECK(f.length == doctest::Approx(std::sqrt(500.0)));
    const RotatedRectangle m = minimumRotatedRectangle(r);
    CHECK(m.length == doctest::Approx(20));
    CHECK(m.width == doctest::Approx(10));
    CHECK(minimumWidth(r) == doctest::Approx(10));
    const Circle c = minimumBoundingCircle(r);
    CHECK(c.radius == doctest::Approx(std::sqrt(125.0)));
    CHECK(c.center.x == doctest::Approx(5));
    CHECK(c.center.y == doctest::Approx(10));
}

TEST_CASE("size in µm with non-square pixels") {
    const Units u = Units::microns(0.5, 0.25);  // a 10 x 10 px square is 5 x 2.5 µm
    const Shape sq = area(0, 0, 10, 10);
    CHECK(feretDiameter(sq, u).length == doctest::Approx(std::sqrt(25 + 6.25)));
    CHECK(minimumWidth(sq, u) == doctest::Approx(2.5));
    const RotatedRectangle m = minimumRotatedRectangle(sq, u);
    CHECK(m.length == doctest::Approx(5));
    CHECK(m.width == doctest::Approx(2.5));
    CHECK(minimumBoundingCircle(sq, u).radius == doctest::Approx(std::sqrt(25 + 6.25) / 2));
}

TEST_CASE("size of a circle and of a tilted rectangle") {
    Shape c;
    Ring r;
    const double pi = 3.14159265358979323846;
    for (int i = 0; i <= 128; ++i) r.push_back({10 * std::cos(2 * pi * (i % 128) / 128), 10 * std::sin(2 * pi * (i % 128) / 128)});
    c.areas = {{r}};
    CHECK(feretDiameter(c).length == doctest::Approx(20));
    CHECK(minimumBoundingCircle(c).radius == doctest::Approx(10));
    CHECK(minimumWidth(c) == doctest::Approx(20).epsilon(0.001));
    // A 4 x 12 rectangle at 30°: the minimum rotated rectangle finds it again.
    const double a = pi / 6, ca = std::cos(a), sa = std::sin(a);
    Shape t;
    t.areas = {{{{0, 0}, {12 * ca, 12 * sa}, {12 * ca - 4 * sa, 12 * sa + 4 * ca}, {-4 * sa, 4 * ca}, {0, 0}}}};
    const RotatedRectangle m = minimumRotatedRectangle(t);
    CHECK(m.length == doctest::Approx(12));
    CHECK(m.width == doctest::Approx(4));
    CHECK(feretDiameter(t).length == doctest::Approx(std::sqrt(144.0 + 16)));
}

// ---- agreement ----

TEST_CASE("overlap: IoU and Dice") {
    const Overlap o = overlap(area(0, 0, 10, 10).areas, area(5, 0, 15, 10).areas);
    CHECK(o.intersection == 50);
    CHECK(o.unionArea == 150);
    CHECK(o.iou == doctest::Approx(1.0 / 3));
    CHECK(o.dice == doctest::Approx(0.5));
    CHECK(overlap(area(0, 0, 10, 10).areas, area(0, 0, 10, 10).areas).iou == 1);
    CHECK(overlap(area(0, 0, 10, 10).areas, area(20, 0, 30, 10).areas).dice == 0);
    // An annotation drawn as two overlapping parts isn't counted twice.
    Shape twice = area(0, 0, 10, 10);
    twice.areas.push_back(area(0, 0, 10, 10).areas[0]);
    CHECK(overlap(twice.areas, area(0, 0, 10, 10).areas).iou == 1);
    CHECK(std::isnan(overlap({}, {}).iou));
    // µm²: a 10 x 10 px square at 0.5 µm per pixel is 25 µm².
    CHECK(overlap(area(0, 0, 10, 10).areas, area(0, 0, 10, 10).areas, Units::microns(0.5, 0.5)).areaA == 25);
}

TEST_CASE("Hausdorff distance, as GEOS: vertices to the other's edges") {
    CHECK(hausdorffDistance(area(0, 0, 10, 10), area(1, 0, 11, 10)) == 1);
    CHECK(hausdorffDistance(area(4, 4, 6, 6), area(0, 0, 10, 10)) == doctest::Approx(std::sqrt(32.0)));
    // A polygon counts as its rings: the center point is 5 from the square's edges.
    Shape pts;
    pts.points = {{0, 0}, {10, 0}, {10, 10}, {0, 10}, {5, 5}};
    CHECK(hausdorffDistance(pts, area(0, 0, 10, 10)) == 5);
    CHECK(hausdorffDistance(line({{0, 0}, {10, 0}}), line({{0, 1}, {5, 3}, {10, 1}})) == 3);
    CHECK(hausdorffDistance(line({{0, 0}, {10, 0}}), line({{0, 1}, {5, 3}, {10, 1}}), 0.25) == 3);
    CHECK(hausdorffDistance(area(0, 0, 10, 10), area(1, 0, 11, 10), 0, Units::microns(0.5, 0.5)) == 0.5);
}

// ---- concave hull, validity, affine ----

TEST_CASE("concave hull: a C of points") {
    // Points filling a C shape: 30 x 30 with the middle of the right side missing.
    Shape c;
    for (int x = 0; x <= 30; x += 2)
        for (int y = 0; y <= 30; y += 2)
            if (!(x > 10 && y > 10 && y < 20)) c.points.push_back({double(x), double(y)});
    const Ring convex = concaveHull(c, 1);
    CHECK(std::abs(ringArea(convex)) == doctest::Approx(900));
    const Ring tight = concaveHull(c, 0);
    CHECK(std::abs(ringArea(tight)) < 900 - 150);  // the notch is cut out
    // Every point is still inside or on it.
    Shape hull;
    hull.areas = {{tight}};
    for (const Point& p : c.points) CHECK(coveredBy(Shape{{p}, {}, {}}, hull));
}

TEST_CASE("validity, with reasons") {
    CHECK(validity(area(0, 0, 10, 10).areas).valid);
    CHECK(validity(donut().areas).valid);
    const MultiPolygon bowtie{{{{0, 0}, {10, 10}, {10, 0}, {0, 10}, {0, 0}}}};
    CHECK(validity(bowtie).reason == "Ring self-intersection");
    const MultiPolygon tiny{{{{0, 0}, {1, 1}, {0, 0}}}};
    CHECK(validity(tiny).reason == "Too few points");
    MultiPolygon holeOut = area(0, 0, 10, 10).areas;
    holeOut[0].push_back({{20, 20}, {25, 20}, {25, 25}, {20, 25}, {20, 20}});
    CHECK(validity(holeOut).reason == "Hole lies outside shell");
    MultiPolygon crossing = area(0, 0, 10, 10).areas;
    crossing[0].push_back({{5, 5}, {15, 5}, {15, 8}, {5, 8}, {5, 5}});
    CHECK(validity(crossing).reason == "Self-intersection");
    MultiPolygon overlapping = area(0, 0, 10, 10).areas;
    overlapping.push_back(area(5, 5, 15, 15).areas[0]);
    CHECK(validity(overlapping).reason == "Self-intersection");
    MultiPolygon nested = area(0, 0, 10, 10).areas;
    nested.push_back(area(2, 2, 4, 4).areas[0]);
    CHECK(validity(nested).reason == "Nested shells");
    MultiPolygon touching = area(0, 0, 10, 10).areas;  // parts touching at a corner are fine
    touching.push_back(area(10, 10, 20, 20).areas[0]);
    CHECK(validity(touching).valid);
    // make_valid: the bow tie becomes two triangles, the overlap one shape.
    CHECK(validity(makeValid(bowtie)).valid);
    CHECK(area(makeValid(bowtie)) == 50);
    CHECK(makeValid(overlapping).size() == 1);
}

TEST_CASE("validity: large rings, with long straight runs (issue 82)") {
    // A square 1,000 px wide with 50,000 points along each side: every point of a side lies on
    // one line, and the check stays quick.
    const int per = 50000;
    Ring square;
    const std::vector<Point> corners{{0, 0}, {1000, 0}, {1000, 1000}, {0, 1000}};
    for (size_t c = 0; c < corners.size(); ++c) {
        const Point& a = corners[c];
        const Point& b = corners[(c + 1) % corners.size()];
        for (int k = 0; k < per; ++k) square.push_back({a.x + (b.x - a.x) * k / per, a.y + (b.y - a.y) * k / per});
    }
    square.push_back(square.front());
    CHECK(validity({{square}}).valid);
    // A point of the right side pulled across the left one.
    Ring crossed = square;
    crossed[size_t(per + per / 2)] = {-10, 500};
    CHECK(validity({{crossed}}).reason == "Ring self-intersection");
    // A point of the top folded back over its neighbor: a spike along the side.
    Ring spike = square;
    spike[size_t(2 * per + 10)] = spike[size_t(2 * per + 8)];
    CHECK(validity({{spike}}).reason == "Ring self-intersection");
    // A large circle.
    const double kPi = std::acos(-1.0);
    Ring circle;
    for (int k = 0; k < 200000; ++k) circle.push_back({5000 + 4000 * std::cos(k * 2 * kPi / 200000), 5000 + 4000 * std::sin(k * 2 * kPi / 200000)});
    circle.push_back(circle.front());
    CHECK(validity({{circle}}).valid);
}

TEST_CASE("affine transforms") {
    const Shape sq = area(0, 0, 10, 10);
    Shape moved = affineTransform(sq, Affine{1, 0, 0, 1, 5, -2});
    CHECK(bounds(moved).x0 == 5);
    CHECK(bounds(moved).y0 == -2);
    Shape scaled = affineTransform(sq, Affine{2, 0, 0, 3, 0, 0});
    CHECK(area(scaled.areas) == 600);
    const double pi = 3.14159265358979323846;
    Shape turned = affineTransform(sq, Affine{std::cos(pi / 2), -std::sin(pi / 2), std::sin(pi / 2), std::cos(pi / 2), 0, 0});
    CHECK(area(turned.areas) == doctest::Approx(100));
    CHECK(bounds(turned).x0 == doctest::Approx(-10));
}
