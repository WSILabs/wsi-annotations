"""Predicates and distance against shapely (GEOS), on random shapes.

Coordinates are whole pixels in a small range, so shapes often share edges, corners and
vertices: the cases where predicates are hard. Whole pixels are exact on the library's
1/256 px grid, so the answers must match GEOS's exactly.
"""

import random

import pytest

import wsiannotations as wa

shapely = pytest.importorskip("shapely")
from shapely.geometry import LineString, MultiPolygon, Point, Polygon, box, mapping  # noqa: E402

SPAN = 12
PREDICATES = ["intersects", "disjoint", "touches", "within", "covered_by", "contains", "covers", "equals"]


def random_shape(rng):
    kind = rng.choice(["point", "line", "line", "box", "box", "polygon", "donut", "multi"])
    r = lambda: rng.randint(0, SPAN)  # noqa: E731
    if kind == "point":
        return Point(r(), r())
    if kind == "line":
        pts = [(r(), r()) for _ in range(rng.randint(2, 4))]
        return LineString(pts) if LineString(pts).length > 0 else Point(pts[0])
    if kind == "box":
        x0, y0 = rng.randint(0, SPAN - 1), rng.randint(0, SPAN - 1)
        return box(x0, y0, rng.randint(x0 + 1, SPAN), rng.randint(y0 + 1, SPAN))
    if kind == "polygon":  # a random simple polygon: the convex hull of a few points
        hull = shapely.MultiPoint([(r(), r()) for _ in range(rng.randint(3, 6))]).convex_hull
        return hull if hull.geom_type == "Polygon" else box(0, 0, 1, 1)
    if kind == "donut":
        x0, y0 = rng.randint(0, SPAN - 4), rng.randint(0, SPAN - 4)
        x1, y1 = rng.randint(x0 + 4, SPAN), rng.randint(y0 + 4, SPAN)
        hx, hy = rng.randint(x0 + 1, x1 - 2), rng.randint(y0 + 1, y1 - 2)
        return Polygon(box(x0, y0, x1, y1).exterior.coords,
                       [box(hx, hy, rng.randint(hx + 1, x1 - 1), rng.randint(hy + 1, y1 - 1)).exterior.coords])
    parts = shapely.union_all([random_shape_box(rng) for _ in range(2)])
    return parts


def random_shape_box(rng):
    x0, y0 = rng.randint(0, SPAN - 1), rng.randint(0, SPAN - 1)
    return box(x0, y0, rng.randint(x0 + 1, SPAN), rng.randint(y0 + 1, SPAN))


def geojson(g):
    return mapping(g)


def cases(n, seed):
    rng = random.Random(seed)
    out = []
    while len(out) < n:
        a, b = random_shape(rng), random_shape(rng)
        if a.is_valid and b.is_valid and not a.is_empty and not b.is_empty:
            out.append((a, b))
    return out


@pytest.mark.parametrize("seed", range(8))
def test_predicates_match_shapely(seed):
    mismatches = []
    for a, b in cases(400, seed):
        ga, gb = geojson(a), geojson(b)
        for name in PREDICATES:
            ours = getattr(wa, name)(ga, gb)
            theirs = getattr(shapely, name)(a, b)
            if ours != bool(theirs):
                mismatches.append(f"{name}({a.wkt}, {b.wkt}): ours {ours}, shapely {theirs}")
    assert not mismatches, f"{len(mismatches)} mismatches, e.g.\n" + "\n".join(mismatches[:15])


@pytest.mark.parametrize("seed", range(4))
def test_distance_matches_shapely(seed):
    bad = []
    for a, b in cases(300, 100 + seed):
        ours, theirs = wa.distance(geojson(a), geojson(b)), a.distance(b)
        if abs(ours - theirs) > 1e-9:
            bad.append(f"distance({a.wkt}, {b.wkt}): ours {ours}, shapely {theirs}")
        d = rng_d = (seed + 1) * 1.5
        if wa.dwithin(geojson(a), geojson(b), rng_d) != shapely.dwithin(a, b, d):
            bad.append(f"dwithin({a.wkt}, {b.wkt}, {d})")
    assert not bad, f"{len(bad)} mismatches, e.g.\n" + "\n".join(bad[:15])


def test_select_matches_one_by_one():
    rng = random.Random(7)
    region = shapely.union_all([random_shape_box(rng) for _ in range(3)])
    items = [random_shape(rng) for _ in range(300)]
    items = [g for g in items if g.is_valid and not g.is_empty]
    for name in PREDICATES:
        want = [i for i, g in enumerate(items) if getattr(shapely, name)(g, region)]
        assert wa.select([geojson(g) for g in items], name, geojson(region)) == want, name
    want = [i for i, g in enumerate(items) if shapely.dwithin(g, region, 2.5)]
    assert wa.select([geojson(g) for g in items], "dwithin", geojson(region), 2.5) == want
    # Points anywhere (not on whole pixels): the library decides on the 1/256 px grid, so a
    # point within one grid unit of the boundary may round onto it (touching, not within).
    # Everywhere else the answer must be shapely's.
    pts = [(rng.uniform(-2, SPAN + 2), rng.uniform(-2, SPAN + 2)) for _ in range(20000)]
    ours = set(wa.select_points(pts, "within", geojson(region)))
    near = {i for i, p in enumerate(pts) if region.boundary.distance(Point(p)) <= 1 / 256}
    for i, p in enumerate(pts):
        if i not in near:
            assert (i in ours) == shapely.within(Point(p), region), p
    assert len(near) < 0.01 * len(pts)


@pytest.mark.parametrize("seed", range(3))
def test_bounds_centroid_and_clipping_match_shapely(seed):
    rng = random.Random(500 + seed)
    for a, _ in cases(200, 500 + seed):
        g = geojson(a)
        assert wa.bounds(g) == pytest.approx(a.bounds)
        c = wa.centroid(g).__geo_interface__["coordinates"]
        assert c == pytest.approx((a.centroid.x, a.centroid.y), abs=1e-9)
        if a.geom_type in ("Polygon", "MultiPolygon"):
            assert wa.within(wa.point_on_surface(g), g)
            x0, y0 = rng.randint(-2, SPAN), rng.randint(-2, SPAN)
            rect = (x0, y0, x0 + rng.randint(1, 8), y0 + rng.randint(1, 8))
            # Where a slanted edge crosses the tile's edge, the cut point lands on the 1/256 px
            # grid: the area may differ by at most the tile's perimeter times a grid unit.
            grid = 2 * ((rect[2] - rect[0]) + (rect[3] - rect[1])) / 256
            assert wa.clip_by_rect(g, *rect).area == pytest.approx(shapely.clip_by_rect(a, *rect).area, abs=grid)


@pytest.mark.parametrize("seed", range(3))
def test_size_matches_shapely(seed):
    import itertools
    import math
    for a, _ in cases(150, 900 + seed):
        g = geojson(a)
        hull = a.convex_hull
        if hull.geom_type != "Polygon":
            continue
        assert wa.convex_hull(g).area == pytest.approx(hull.area, abs=1e-9)
        pts = list(hull.exterior.coords)
        feret = max(math.dist(p, q) for p, q in itertools.combinations(pts, 2))
        assert wa.feret_diameter(g) == pytest.approx(feret, abs=1e-9)
        assert wa.minimum_width(g) == pytest.approx(shapely.minimum_width(a).length, abs=1e-9)
        length, width = wa.rectangle_sides(g)
        assert length * width == pytest.approx(shapely.minimum_rotated_rectangle(a).area, abs=1e-9)
        assert wa.minimum_bounding_circle(g)[1] == pytest.approx(shapely.minimum_bounding_radius(a), abs=1e-9)


@pytest.mark.parametrize("seed", range(3))
def test_agreement_matches_shapely(seed):
    for a, b in cases(150, 1300 + seed):
        ga, gb = geojson(a), geojson(b)
        assert wa.hausdorff_distance(ga, gb) == pytest.approx(shapely.hausdorff_distance(a, b), abs=1e-9)
        assert wa.hausdorff_distance(ga, gb, 0.25) == pytest.approx(shapely.hausdorff_distance(a, b, densify=0.25), abs=1e-9)
        if a.geom_type in ("Polygon", "MultiPolygon") and b.geom_type in ("Polygon", "MultiPolygon"):
            # Where slanted edges cross, the intersection points land on the 1/256 px grid:
            # the areas may differ by up to the outlines' length times a grid unit.
            grid = (a.length + b.length) / 256
            o = wa.overlap(ga, gb)
            inter, union = a.intersection(b).area, a.union(b).area
            assert o.intersection == pytest.approx(inter, abs=grid)
            assert o.iou == pytest.approx(inter / union, abs=2 * grid / union)


def random_rings(rng, n):
    """Polygons from random point sequences: many cross themselves, touch, or fold back."""
    out = []
    for _ in range(n):
        pts = [(rng.randint(0, SPAN), rng.randint(0, SPAN)) for _ in range(rng.randint(3, 7))]
        holes = []
        if rng.random() < 0.3:
            holes = [[(rng.randint(0, SPAN), rng.randint(0, SPAN)) for _ in range(rng.randint(3, 5))]]
        out.append(Polygon(pts, holes))
    return out


@pytest.mark.parametrize("seed", range(4))
def test_validity_matches_shapely(seed):
    rng = random.Random(2000 + seed)
    polys = random_rings(rng, 400)
    polys += [shapely.MultiPolygon([random_shape_box(rng), random_shape_box(rng)]) for _ in range(100)]
    bad = []
    for p in polys:
        ours, theirs = wa.is_valid(mapping(p)), shapely.is_valid(p)
        if ours != theirs:
            bad.append(f"{p.wkt}: ours {ours} ({wa.is_valid_reason(mapping(p))}), shapely {shapely.is_valid_reason(p)}")
    assert not bad, f"{len(bad)} of {len(polys)} differ, e.g.\n" + "\n".join(bad[:12])
    for p in polys:
        fixed = wa.make_valid(mapping(p))
        assert wa.is_valid(fixed)


@pytest.mark.parametrize("seed", range(2))
def test_concave_hull_against_shapely(seed):
    rng = random.Random(3000 + seed)
    for _ in range(40):
        pts = shapely.MultiPoint([(rng.uniform(0, 100), rng.uniform(0, 100)) for _ in range(rng.randint(10, 200))])
        g = mapping(pts)
        convex = wa.concave_hull(g, 1)
        grid = pts.convex_hull.length / 256  # the hull is merged triangles, on the 1/256 px grid
        assert convex.area == pytest.approx(pts.convex_hull.area, abs=grid)
        for ratio in (0.0, 0.3):
            ours = wa.concave_hull(g, ratio)
            assert wa.is_valid(ours)
            assert all(wa.covered_by(mapping(q), ours) for q in pts.geoms)
            theirs = shapely.concave_hull(pts, ratio)
            # Same method; ties in edge length may resolve differently, so compare areas loosely.
            assert ours.area == pytest.approx(theirs.area, rel=0.05, abs=grid)


def test_affine_matches_shapely():
    import shapely.affinity as af
    rng = random.Random(4000)
    for a, _ in cases(100, 4000):
        g = mapping(a)
        for ours, theirs in [
            (wa.translate(g, 3, -2), af.translate(a, 3, -2)),
            (wa.scale(g, 2, 0.5), af.scale(a, 2, 0.5)),
            (wa.scale(g, 1.5, 1.5, origin="centroid"), af.scale(a, 1.5, 1.5, origin="centroid")),
            (wa.rotate(g, 30), af.rotate(a, 30)),
            (wa.rotate(g, 90, origin=(0, 0)), af.rotate(a, 90, origin=(0, 0))),
            (wa.skew(g, 15, 5), af.skew(a, 15, 5)),
        ]:
            o = shapely.geometry.shape(ours.__geo_interface__)
            assert shapely.equals_exact(shapely.normalize(o), shapely.normalize(theirs), tolerance=1e-9), (a.wkt, o.wkt, theirs.wkt)
