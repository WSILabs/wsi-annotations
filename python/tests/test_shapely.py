import pytest

import wsiannotations as wa

shapely = pytest.importorskip("shapely")


def test_shapely_both_ways():
    from shapely.geometry import box, shape

    u = wa.union([box(0, 0, 10, 10), box(5, 5, 15, 15)])  # __geo_interface__ in
    s = shape(u)                                         # __geo_interface__ out
    assert s.area == 175
    assert s.equals(box(0, 0, 10, 10).union(box(5, 5, 15, 15)))
