import json

import pytest

import wsiannotations as wa

SQUARE = {"type": "Polygon", "coordinates": [[[0, 0], [10, 0], [10, 10], [0, 10], [0, 0]]]}
SHIFTED = {"type": "Polygon", "coordinates": [[[5, 5], [15, 5], [15, 15], [5, 15], [5, 5]]]}


def test_versions():
    assert wa.spec_version == "1.0"
    assert wa.__version__


def test_read_inspect_write():
    doc = wa.Document.from_json(json.dumps({
        "layers": [{"id": "l", "features": [
            {"type": "Feature", "id": 7, "geometry": SQUARE, "properties": {"name": "sq", "color": "#ff8000"}},
            {"type": "Feature", "id": "bad", "geometry": None},
        ]}]}))
    (layer,) = doc.layers
    (f,) = layer.features
    assert f.id == "7"
    assert f.properties == {"name": "sq", "color": [255, 128, 0]}
    assert f.geometry.area == 100
    assert f.geometry.is_area
    assert [(i.code, i.path) for i in doc.issues] == [("feature-skipped", "/layers/0/features/1/geometry")]
    out = json.loads(doc.to_json())
    assert out["wsiAnnotations"]["version"] == "1.0"
    assert out["wsiAnnotations"]["writer"]["name"] == "wsiannotations"


def test_geojson_goes_in_one_layer_named_after_the_file(tmp_path):
    p = tmp_path / "slide.geojson"
    p.write_text(json.dumps({"type": "FeatureCollection", "features": [
        {"type": "Feature", "geometry": SQUARE, "properties": {}}]}))
    doc = wa.Document.read(p)
    assert len(doc.layers) == 1
    assert json.loads(doc.to_json())["layers"][0]["name"] == "slide.geojson"


def test_errors():
    with pytest.raises(wa.WsiAnnotationsError, match="not JSON") as e:
        wa.Document.from_json("{")
    assert e.value.kind == "parse error"
    v2 = '{"wsiAnnotations":{"version":"2.0"},"layers":[]}'
    with pytest.raises(wa.WsiAnnotationsError) as e:
        wa.Document.from_json(v2)
    assert e.value.kind == "unsupported version"
    assert [i.code for i in wa.Document.from_json(v2, best_effort=True).issues] == ["newer-version"]


def test_union():
    u = wa.union([SQUARE, json.dumps(SHIFTED)])
    assert u.area == 175
    assert u.type == "Polygon"
    assert wa.union([]).area == 0
    with pytest.raises(wa.WsiAnnotationsError) as e:
        wa.union([SQUARE, {"type": "Point", "coordinates": [1, 2]}])
    assert e.value.kind == "geometry error"


def test_round_trip_to_a_file(tmp_path):
    doc = wa.Document.from_json(json.dumps({"layers": [{"id": "l", "features": [
        {"type": "Feature", "id": "a", "geometry": SQUARE, "properties": {"keep": {"me": [1, None]}}}]}]}))
    p = tmp_path / "out.json"
    doc.write(p)
    again = wa.Document.read(p)
    assert again.layers[0].features[0].properties == {"keep": {"me": [1, None]}}


shapely = pytest.importorskip("shapely")


def test_shapely_both_ways():
    from shapely.geometry import box, shape

    u = wa.union([box(0, 0, 10, 10), box(5, 5, 15, 15)])  # __geo_interface__ in
    s = shape(u)                                         # __geo_interface__ out
    assert s.area == 175
    assert s.equals(box(0, 0, 10, 10).union(box(5, 5, 15, 15)))
