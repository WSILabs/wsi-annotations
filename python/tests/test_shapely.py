import pytest

import wsiannotations as wa

shapely = pytest.importorskip("shapely")


def _shapes(shapely):
    """One of each type, with coordinates that aren't short in binary (0.1, 1/3)."""
    return [shapely.Point(1.5, -2), shapely.LineString([(0, 0), (1, 1), (2, 0.1)]),
            shapely.Polygon([(0, 0), (10, 0), (10, 10), (0, 1 / 3)], [[(2, 2), (4, 2), (4, 4), (2, 4)]]),
            shapely.MultiPolygon([shapely.box(0, 0, 1, 1), shapely.box(2, 2, 3, 3)]),
            shapely.MultiLineString([[(0, 0), (1, 1)], [(2, 2), (3, 3)]]), shapely.MultiPoint([(0, 0), (1e-7, 123456.789)])]


def test_shapely_both_ways():
    from shapely.geometry import box, shape

    u = wa.union([box(0, 0, 10, 10), box(5, 5, 15, 15)])  # __geo_interface__ in
    s = shape(u)                                         # __geo_interface__ out
    assert s.area == 175
    assert s.equals(box(0, 0, 10, 10).union(box(5, 5, 15, 15)))


def test_wkb_round_trips_with_shapely():
    """WKB both ways: shapely's bytes read here, ours read by shapely, the same geometry."""
    shapely = pytest.importorskip("shapely")
    from shapely import wkb as swkb
    for s in _shapes(shapely):
        for big in (False, True):
            g = wa.Geometry.from_wkb(swkb.dumps(s, big_endian=big))
            assert shapely.equals_exact(shapely.geometry.shape(g.__geo_interface__), s, 0)
        back = shapely.from_wkb(wa.Geometry.from_geojson(s.__geo_interface__).to_wkb())
        assert shapely.equals_exact(back, s, 0)
    # With Z: dropped.
    assert wa.Geometry.from_wkb(shapely.Point(1, 2, 3).wkb).__geo_interface__["coordinates"] == [1, 2]
    with pytest.raises(wa.WsiAnnotationsError):
        wa.Geometry.from_wkb(shapely.GeometryCollection([shapely.Point(0, 0)]).wkb)
    # Shapely objects cross as WKB in every operation.
    assert wa.area(shapely.box(0, 0, 3, 4)) == 12


def test_fill_holes_and_remove_small_pieces_against_shapely():
    shapely = pytest.importorskip("shapely")
    holed = shapely.Polygon([(0, 0), (10, 0), (10, 10), (0, 10)],
                            [[(2, 2), (4, 2), (4, 4), (2, 4)], [(6, 6), (9, 6), (9, 9), (6, 9)]])
    assert wa.fill_holes(holed).area == 100
    assert wa.fill_holes(holed, 5).area == pytest.approx(holed.area + 4)
    assert wa.fill_holes(holed, 1.5, units=wa.microns(0.5)).area == pytest.approx(91)
    pieces = shapely.MultiPolygon([shapely.box(0, 0, 10, 10), shapely.box(20, 20, 21, 21), shapely.box(30, 30, 32, 32)])
    kept = shapely.geometry.shape(wa.remove_small_pieces(pieces, 2).__geo_interface__)
    assert kept.area == 104 and len(kept.geoms) == 2
    with pytest.raises(wa.WsiAnnotationsError):
        wa.fill_holes(holed, -1)


def test_wkt_round_trips_with_shapely():
    """WKT both ways: shapely's text read here, ours read by shapely, the same geometry."""
    shapely = pytest.importorskip("shapely")
    for s in _shapes(shapely):
        assert wa.Geometry.from_wkt(s.wkt).__geo_interface__ == wa.Geometry.from_geojson(s.__geo_interface__).__geo_interface__
        assert shapely.from_wkt(wa.Geometry.from_geojson(s.__geo_interface__).to_wkt()).equals_exact(s, 0)
    assert wa.Geometry.from_wkt(shapely.Point(1, 2, 3).wkt).__geo_interface__["coordinates"] == [1, 2]
    assert wa.Geometry.from_wkt("POINT (0.1 0.2)").wkt == shapely.Point(0.1, 0.2).wkt
    with pytest.raises(wa.WsiAnnotationsError):
        wa.Geometry.from_wkt(shapely.GeometryCollection([shapely.Point(0, 0)]).wkt)


def test_ragged_arrays_match_shapely_both_ways():
    """to_ragged_array gives shapely's arrays; from_ragged_array takes them back; shapely
    builds the same geometries from ours."""
    np = pytest.importorskip("numpy")
    shapes = _shapes(shapely)
    families = {"points": [s for s in shapes if "Point" in s.geom_type],
                "lines": [s for s in shapes if "LineString" in s.geom_type],
                "polygons": [s for s in shapes if "Polygon" in s.geom_type]}
    for family, group in families.items():
        for geoms in (group, group[:1]):  # with and without a Multi
            t, coords, offsets = wa.to_ragged_array(geoms)
            st, scoords, soffsets = shapely.to_ragged_array(geoms)
            assert t == int(st)
            assert np.array_equal(coords, scoords)
            assert len(offsets) == len(soffsets)
            assert all(np.array_equal(a, b) for a, b in zip(offsets, soffsets))
            back = shapely.from_ragged_array(t, coords, offsets)
            # Promoted to the Multi type when the group has one (as shapely): the same positions.
            assert all(np.array_equal(shapely.get_coordinates(a), shapely.get_coordinates(b)) for a, b in zip(back, geoms))
            ours = wa.from_ragged_array(st, scoords, soffsets)
            assert [g.to_wkt() for g in ours] == [wa.Geometry.from_wkb(s.wkb).to_wkt() for s in
                                                    shapely.from_ragged_array(st, scoords, soffsets)]
    # Mixed families: say which; the index says which geometries were taken.
    with pytest.raises(wa.WsiAnnotationsError, match="more than one family"):
        wa.to_ragged_array(shapes)
    t, coords, offsets, index = wa.to_ragged_array(shapes, family="lines", return_index=True)
    assert t == 5 and list(index) == [1, 4]
    # include_z: the third column is dropped.
    t, coords, offsets = shapely.to_ragged_array([shapely.Point(1, 2, 3)], include_z=True)
    assert wa.from_ragged_array(t, coords, offsets)[0].__geo_interface__["coordinates"] == [1, 2]
    # Offsets that don't fit, and what the model wouldn't load.
    with pytest.raises(wa.WsiAnnotationsError, match="ends at"):
        wa.from_ragged_array(1, np.zeros((3, 2)), (np.array([0, 2]),))
    with pytest.raises(wa.WsiAnnotationsError, match="fewer than 2"):
        wa.from_ragged_array(1, np.zeros((3, 2)), (np.array([0, 1, 3]),))
    with pytest.raises(wa.WsiAnnotationsError, match="finite"):
        wa.from_ragged_array(0, np.array([[np.nan, np.nan]]), ())
    with pytest.raises(ValueError):
        wa.to_ragged_array(shapes, family="areas")
    assert wa.to_ragged_array([])[1].shape == (0, 2)


def test_document_ragged_arrays_are_its_features():
    np = pytest.importorskip("numpy")
    from pathlib import Path
    root = Path(__file__).resolve().parents[2]
    doc = wa.Document.read(root / "corpus" / "formats" / "qupath" / "CMU-1-Small-Region.one-of-each.geojson")
    features = [f for layer in doc.layers for f in layer.features]
    with pytest.raises(wa.WsiAnnotationsError, match="more than one family"):
        doc.to_ragged_array()
    taken = 0
    for family, kinds in (("points", "Point"), ("lines", "LineString"), ("polygons", "Polygon")):
        t, coords, offsets, index = doc.to_ragged_array(family=family)
        want = [i for i, f in enumerate(features) if kinds in f.geometry.type]
        assert list(index) == want
        for g, i in zip(shapely.from_ragged_array(t, coords, offsets), index):
            # Promoted to the Multi type when the family has one (as shapely): the same positions.
            assert np.array_equal(shapely.get_coordinates(g), shapely.get_coordinates(shapely.geometry.shape(features[i].geometry)))
        taken += len(index)
    assert taken == len(features)
    t, coords, offsets, index = doc.to_ragged_array(family="polygons", layer=0)
    assert len(index) == len([f for f in doc.layers[0].features if "Polygon" in f.geometry.type])
