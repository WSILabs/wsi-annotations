"""The conformance corpus through the Python binding (corpus/README.md's runner contract;
pytest prints one line per case with -v).

- Every canonical document and expected.json reads, and writing it back is stable.
- Whatever the reader is given, valid or not, what the writer writes is a valid document
  by schema/validate.py (the schema plus the checks it can't express), except a newer
  major version, which must be refused.
- Geometry fixtures: area, polygon and hole counts.
"""

import json
import sys
from pathlib import Path

import pytest

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]


def _cases(*globs):
    out = []
    for g in globs:
        out += sorted(ROOT.glob(g))
    return out


def _id(p):
    return p.relative_to(ROOT).as_posix()


DOCUMENTS = _cases("schema/tests/valid/*.json", "corpus/canonical/*.json", "corpus/formats/*/*.expected.json")
INVALID = _cases("schema/tests/invalid/*.json")
FIXTURES = _cases("corpus/geometry/*/*.json")


@pytest.fixture(scope="module")
def validate():
    pytest.importorskip("jsonschema")
    sys.path.insert(0, str(ROOT / "schema"))
    try:
        import validate as v
    finally:
        sys.path.pop(0)
    return v


@pytest.mark.parametrize("path", DOCUMENTS, ids=_id)
def test_document_round_trip(path, validate):
    out = wa.Document.read(path).to_json()
    assert wa.Document.from_json(out).to_json() == out, "writing isn't stable"
    errors, _ = validate.check(json.loads(out))
    assert not errors


@pytest.mark.parametrize("path", INVALID, ids=_id)
def test_any_input_writes_a_valid_document(path, validate):
    text = path.read_text(encoding="utf-8")
    if json.loads(text).get("wsiAnnotations", {}).get("version", "1.0").startswith("2."):
        with pytest.raises(wa.WsiAnnotationsError):
            wa.Document.from_json(text)
        return
    errors, _ = validate.check(json.loads(wa.Document.from_json(text).to_json()))
    assert not errors


@pytest.mark.parametrize("path", FIXTURES, ids=_id)
def test_geometry_fixture(path):
    fx = json.loads(path.read_text(encoding="utf-8"))
    if fx["operation"] != "union":
        pytest.skip(f"{fx['operation']} not supported yet")
    result = wa.union(fx["input"])
    want = fx["expect"]
    tol = want.get("tolerance", 1e-6)
    assert abs(result.area - want["area"]) <= tol * max(abs(want["area"]), 1)
    gi = result.__geo_interface__
    polys = [gi["coordinates"]] if gi["type"] == "Polygon" else gi["coordinates"]
    if "polygons" in want:
        assert len(polys) == want["polygons"]
    if "holes" in want:
        assert sum(len(p) - 1 for p in polys) == want["holes"]
