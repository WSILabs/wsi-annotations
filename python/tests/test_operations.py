import pytest

import wsiannotations as wa

SQUARE = {"type": "Polygon", "coordinates": [[[0, 0], [10, 0], [10, 10], [0, 10], [0, 0]]]}
SHIFTED = {"type": "Polygon", "coordinates": [[[5, 5], [15, 5], [15, 15], [5, 15], [5, 5]]]}
LINE = {"type": "LineString", "coordinates": [[0, 0], [10, 0]]}


def test_booleans():
    assert wa.difference(SQUARE, SHIFTED).area == 75
    assert wa.intersection(SQUARE, SHIFTED).area == 25
    assert wa.symmetric_difference(SQUARE, SHIFTED).area == 150


def test_offset():
    assert wa.offset(SQUARE, 1, join="miter").area == 144
    assert wa.offset(SQUARE, -2).area == 36
    assert wa.offset(SQUARE, 1).area == pytest.approx(143.14, rel=0.005)
    with pytest.raises(ValueError, match="join must be one of"):
        wa.offset(SQUARE, 1, join="pointy")


def test_buffer_ends():
    assert wa.buffer(LINE, 1, end="flat").area == 20
    assert wa.buffer(LINE, 1, end="square").area == 24
    assert wa.buffer(LINE, 1).area == pytest.approx(23.14, rel=0.005)
    with pytest.raises(wa.WsiAnnotationsError) as e:
        wa.buffer(SQUARE, 1)
    assert e.value.kind == "geometry error"


def test_simplify_and_split():
    wobbly = {"type": "LineString", "coordinates": [[0, 0], [3, 0.2], [6, -0.2], [10, 0]]}
    assert wa.simplify(wobbly, 0.5).__geo_interface__["coordinates"] == [[0, 0], [10, 0]]
    pieces = wa.split(SQUARE, [{"type": "LineString", "coordinates": [[5, -1], [5, 11]]}])
    assert pieces.type == "MultiPolygon"
    assert len(pieces.__geo_interface__["coordinates"]) == 2


def test_measures_and_units():
    assert wa.length(LINE) == 10
    assert wa.length(SQUARE) == 40
    um = wa.microns(0.5, 0.25)
    band = wa.buffer(LINE, 1, end="flat", units=um)
    assert band.area == 80                  # 4 px up and down
    assert wa.area(band, units=um) == 10    # 5 µm long, 2 µm wide
    assert wa.length(LINE, units=um) == 5
    assert wa.microns(0.5) == wa.Units(0.5, 0.5)
    with pytest.raises(wa.WsiAnnotationsError) as e:
        wa.offset(SQUARE, 1, units=wa.Units(0, 1))
    assert e.value.kind == "invalid argument"


def test_document_units():
    doc = wa.Document.from_json('{"slide":{"mppX":0.25,"mppY":0.5},"layers":[]}')
    assert doc.units == wa.Units(0.25, 0.5)
    with pytest.raises(wa.WsiAnnotationsError, match="no slide block"):
        wa.Document.from_json('{"layers":[]}').units
