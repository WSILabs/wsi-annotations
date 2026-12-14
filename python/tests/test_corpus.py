"""The conformance corpus through the Python binding (corpus/README.md's runner contract;
pytest prints one line per case with -v).

- Every canonical document and expected.json reads, and writing it back is stable.
- Whatever the reader is given, valid or not, what the writer writes is a valid document
  by schema/validate.py (the schema plus the checks it can't express), except a newer
  major version, which must be refused.
- Geometry fixtures: area, polygon and hole counts.
"""

import json
import re
import sys
from pathlib import Path

import pytest

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]


def _cases(*globs):
    # Skips a viewer's working sidecar beside its slide (CMU-1.ndpi.ndpa, git-ignored), as
    # corpus_runner does: it's a copy made for a viewer check, not a sample.
    out = []
    for g in globs:
        out += [p for p in sorted(ROOT.glob(g)) if p.name.split(".")[-2:-1] not in (["svs"], ["ndpi"], ["bif"])]
    return out


def _id(p):
    return p.relative_to(ROOT).as_posix()


DOCUMENTS = _cases("schema/tests/valid/*.json", "corpus/canonical/*.json", "corpus/formats/*/*.expected.json")
INVALID = _cases("schema/tests/invalid/*.json")
FIXTURES = _cases("corpus/geometry/*/*.json")


SLIDES = {
    Path(s["name"]).stem: wa.Slide(*[s.get("geometry", {}).get(k) for k in ("width", "height", "mppX", "mppY", "offsetXnm",
                                                                   "offsetYnm")])
    for s in json.loads((ROOT / "corpus" / "slides.json").read_text(encoding="utf-8"))["slides"]}


def _format_samples():
    """formats/<format>/<slide>.<case>.<ext> with an expected.json; not the viewers' sidecars."""
    out = []
    # A .slideviewer sample is a folder: the files SlideViewer wrote into the slide's.
    for ext in (".xml", ".ndpa", ".annotations", ".json", ".dcm", ".geojson", ".slideviewer"):
        for p in sorted(ROOT.glob(f"corpus/formats/*/*{ext}")):
            # The slide it's on; a slide that isn't public (not in slides.json) has no geometry.
            stem = next((s for s in SLIDES if p.name.startswith(s + ".")), p.name.split(".")[0])
            case = p.name[len(stem) + 1:-len(ext)]
            if case and "." not in case and case not in ("svs", "ndpi", "bif"):
                if (p.parent / f"{stem}.{case}.expected.json").exists():
                    out.append((p, stem, case))
    return out


def _same(a, b, tol, path=""):
    """corpus/README.md's comparison: key order ignored, numbers within tol."""
    if isinstance(a, (int, float)) and isinstance(b, (int, float)) and not isinstance(a, bool):
        assert abs(a - b) <= tol, f"{path}: {a} != {b}"
    elif isinstance(a, dict):
        assert isinstance(b, dict) and set(a) == set(b), f"{path}: keys {sorted(set(a) ^ set(b))}"
        for k in a:
            _same(a[k], b[k], tol, f"{path}/{k}")
    elif isinstance(a, list):
        assert isinstance(b, list) and len(a) == len(b), f"{path}: lengths differ"
        for i, (x, y) in enumerate(zip(a, b)):
            _same(x, y, tol, f"{path}/{i}")
    else:
        assert a == b, f"{path}: {a!r} != {b!r}"


@pytest.mark.parametrize("sample", _format_samples(), ids=lambda s: s[0].relative_to(ROOT).as_posix())
def test_format_sample_reads_as_expected(sample):
    path, stem, case = sample
    doc = wa.Document.read(path, slide=SLIDES.get(stem), reproducible_ids=True)
    # wsi-viewer's files are canonical JSON, 3DHISTECH's two formats share a folder; the
    # folder names the rest.
    expected_format = {"wsi-viewer": "json", "3dhistech": "slidemaster" if path.suffix == ".xml" else "slideviewer"}
    assert doc.format == expected_format.get(path.parent.name, path.parent.name)
    ours = json.loads(doc.to_json())
    expected = json.loads((path.parent / f"{stem}.{case}.expected.json").read_text(encoding="utf-8"))
    ours.pop("wsiAnnotations"), expected.pop("wsiAnnotations")  # the writer is ours
    _same(expected, ours, 1e-3 if doc.format == "ndpa" else 1e-6)


@pytest.mark.parametrize("sample", _format_samples(), ids=lambda s: s[0].relative_to(ROOT).as_posix())
def test_format_sample_writes_back(sample, tmp_path):
    """Written back to its own format: drops.json's drops (for a vendor's sample, none), and
    it reads the same, but for Aperio's stored measurements, which are recomputed (within 1%)."""
    path, stem, case = sample
    if path.parent.name not in ("aperio", "ndpa", "asap", "histomicstk"):
        pytest.skip("no writer for this format yet")
    doc = wa.Document.read(path, slide=SLIDES.get(stem))
    out = tmp_path / path.name
    drops = doc.write(out, format=path.parent.name)
    assert drops == json.loads((path.parent / f"{stem}.{case}.drops.json").read_text(encoding="utf-8"))
    first = json.loads(doc.to_json())
    again = json.loads(wa.Document.read(out, slide=SLIDES.get(stem)).to_json())

    def measured(a, b, p=""):
        if isinstance(a, dict):
            for k in a:
                if k in ("Length", "Area", "LengthMicrons", "AreaMicrons") and "/aperio" in p:
                    assert abs(float(a[k]) - float(b[k])) <= 0.01 * max(abs(float(a[k])), 1), f"{p}/{k}"
                    a[k] = b[k]
                else:
                    measured(a[k], b.get(k), f"{p}/{k}")
        elif isinstance(a, list):
            for x, y in zip(a, b):
                measured(x, y, p)

    measured(first, again)
    _same(first, again, 1e-3 if doc.format == "ndpa" else 1e-6)


def test_writing_reports_drops():
    doc = wa.Document.read(ROOT / "schema" / "tests" / "valid" / "every-key.json")
    _, drops = doc.to_format("aperio")
    assert {"where": "document", "what": "classes"} in [{k: d[k] for k in ("where", "what")} for d in drops]
    _, drops = doc.to_format("ndpa")  # its slide block has all six values NDPA needs
    assert any(d["what"] == "layers" for d in drops)
    with pytest.raises(wa.WsiAnnotationsError) as e:
        wa.Document.from_json('{"layers":[]}').to_format("ndpa")  # no slide geometry anywhere
    assert e.value.kind == "needs slide geometry"


def test_ndpa_needs_the_slide():
    path = next(p for p, _, _ in _format_samples() if p.suffix == ".ndpa")
    with pytest.raises(wa.WsiAnnotationsError) as e:
        wa.Document.read(path)
    assert e.value.kind == "needs slide geometry"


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


def _run(op, inp, params):
    units = wa.Units(params["units"]["mppX"], params["units"]["mppY"]) if "units" in params else None
    opts = {k: params[k] for k in ("join", "miter_limit") if k in params}
    if "miterLimit" in params:
        opts["miter_limit"] = params["miterLimit"]
    if op == "union":
        return wa.union(inp)
    if op == "difference":
        return wa.difference(*inp)
    if op == "intersection":
        return wa.intersection(*inp)
    if op == "symmetric-difference":
        return wa.symmetric_difference(*inp)
    if op == "offset":
        return wa.offset(inp[0], params["distance"], units=units, **opts)
    if op == "buffer":
        return wa.buffer(inp[0], params["distance"], end=params.get("end", "round"), units=units, **opts)
    if op == "simplify":
        return wa.simplify(inp[0], params["tolerance"], units=units)
    if op == "split":
        return wa.split(inp[0], inp[1:])
    if op == "fill-holes":
        return wa.fill_holes(inp[0], params.get("maxArea"), units=units)
    if op == "remove-small-pieces":
        return wa.remove_small_pieces(inp[0], params["minArea"], units=units)
    pytest.skip(f"{op} not supported")


PREDICATE_NAMES = {"intersects": "intersects", "disjoint": "disjoint", "touches": "touches", "within": "within",
                   "coveredBy": "covered_by", "contains": "contains", "covers": "covers", "equals": "equals",
                   "dwithin": "dwithin"}


@pytest.mark.parametrize("path", FIXTURES, ids=_id)
def test_geometry_fixture(path):
    fx = json.loads(path.read_text(encoding="utf-8"))
    op, inp, params, want = fx["operation"], fx["input"], fx["params"], fx["expect"]
    units = wa.Units(params["units"]["mppX"], params["units"]["mppY"]) if "units" in params else None
    if op == "predicates":
        for key, value in want.items():
            assert getattr(wa, PREDICATE_NAMES[key])(inp[0], inp[1]) == value, key
        return
    if op == "distance":
        assert abs(wa.distance(inp[0], inp[1], units=units) - want["distance"]) <= want.get("tolerance", 1e-9) * max(
            want["distance"], 1)
        return
    tol = want.get("tolerance", 1e-9)

    def near(got, expected):
        return abs(got - expected) <= tol * max(abs(expected), 1)

    if op == "bounds":
        assert all(near(g, w) for g, w in zip(wa.bounds(inp[0]), want["bounds"]))
        return
    if op in ("centroid", "point-on-surface"):
        p = (wa.centroid if op == "centroid" else wa.point_on_surface)(inp[0])
        x, y = p.__geo_interface__["coordinates"]
        if "point" in want:
            assert near(x, want["point"][0]) and near(y, want["point"][1])
        if "within" in want:
            assert wa.within(p, inp[0]) == want["within"]
        return
    if op == "convex-hull":
        assert near(wa.convex_hull(inp[0]).area, want["area"])
        return
    if op == "feret-diameter":
        assert near(wa.feret_diameter(inp[0], units=units), want["length"])
        return
    if op == "minimum-width":
        assert near(wa.minimum_width(inp[0], units=units), want["length"])
        return
    if op == "minimum-rotated-rectangle":
        length, width = wa.rectangle_sides(inp[0], units=units)
        assert near(length * width, want["area"])
        return
    if op == "minimum-bounding-circle":
        assert near(wa.minimum_bounding_circle(inp[0], units=units)[1], want["radius"])
        return
    if op == "overlap":
        o = wa.overlap(inp[0], inp[1], units=units)
        for key in ("iou", "dice", "intersection"):
            if key in want:
                assert near(getattr(o, key), want[key]), key
        return
    if op == "hausdorff-distance":
        assert near(wa.hausdorff_distance(inp[0], inp[1], params.get("densify", 0), units=units), want["distance"])
        return
    if op == "concave-hull":
        assert near(wa.concave_hull(inp[0], params["ratio"]).area, want["area"])
        return
    if op == "is-valid":
        assert wa.is_valid(inp[0]) == want["valid"]
        return
    if op == "make-valid":
        fixed = wa.make_valid(inp[0])
        assert wa.is_valid(fixed)
        assert near(fixed.area, want["area"])
        return
    if op == "affine-transform":
        t = wa.affine_transform(inp[0], params["matrix"])
        assert all(near(g, w) for g, w in zip(wa.bounds(t), want["bounds"]))
        assert near(t.area, want["area"])
        return
    if op == "maximum-inscribed-circle":
        assert near(wa.maximum_inscribed_circle(inp[0])[1], want["radius"])
        return
    if op == "clip-by-rect":
        c = wa.clip_by_rect(inp[0], *params["rect"])
        if "length" in want:
            assert near(wa.length(c), want["length"])
            return
        gi = c.__geo_interface__
        polys = [gi["coordinates"]] if gi["type"] == "Polygon" else gi["coordinates"]
        assert near(c.area, want["area"])
        assert len(polys) == want["polygons"]
        assert sum(len(p) - 1 for p in polys) == want["holes"]
        return
    if op == "select":
        got = wa.select(inp[1:], PREDICATE_NAMES[params["predicate"]], inp[0], params.get("distance", 0), units)
        assert got == want["indices"]
        return
    result = _run(op, inp, params)
    tol = want.get("tolerance", 1e-6)
    if "area" in want:
        assert abs(result.area - want["area"]) <= tol * max(abs(want["area"]), 1)
    gi = result.__geo_interface__
    t = gi["type"]
    if t in ("LineString", "MultiLineString"):
        lines = [gi["coordinates"]] if t == "LineString" else gi["coordinates"]
        polys, vertices = [], sum(len(l) for l in lines)
    else:
        polys = [gi["coordinates"]] if t == "Polygon" else gi["coordinates"]
        vertices = sum(len(r) - 1 for p in polys for r in p)
    if "polygons" in want:
        assert len(polys) == want["polygons"]
    if "holes" in want:
        assert sum(len(p) - 1 for p in polys) == want["holes"]
    if "vertices" in want:
        assert vertices == want["vertices"]


# ---- written vendor files fit our schemas of what the viewers write (schema/*.xsd) ----

WRITER_INPUTS = DOCUMENTS + _cases("corpus/formats/aperio/*.one-of-each.xml", "corpus/formats/ndpa/*.ndpa",
                                   "corpus/formats/halo/*.one-of-each.annotations", "corpus/formats/asap/*.*.xml",
                                   "corpus/formats/histomicstk/*.every-element.json")


def _slide_for(path):
    for stem, slide in SLIDES.items():
        if path.name.startswith(stem + "."):
            return slide
    return None


@pytest.mark.parametrize("path", WRITER_INPUTS, ids=_id)
@pytest.mark.parametrize("fmt", ["aperio", "ndpa", "asap"])
def test_written_files_fit_the_vendor_schemas(path, fmt):
    pytest.importorskip("xmlschema")
    sys.path.insert(0, str(ROOT / "schema"))
    import validate_xml

    doc = wa.Document.read(path, slide=_slide_for(path))
    try:
        text, _ = doc.to_format(fmt)
    except wa.WsiAnnotationsError as e:
        if e.kind != "needs slide geometry":
            raise
        text, _ = doc.to_format(fmt, slide=SLIDES["CMU-1"])  # any slide will do for the shape of the file
    assert validate_xml.errors(text, fmt) == []


def test_viewers_own_files_fit_the_vendor_schemas():
    pytest.importorskip("xmlschema")
    sys.path.insert(0, str(ROOT / "schema"))
    import validate_xml

    for f in validate_xml.corpus_samples():
        assert validate_xml.errors(str(f)) == [], f.name


_NUMBER = re.compile(r"-?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?")


def _same_text(a, b):
    """The same text, numbers within 1e-9 (relative): ellipse rings come from each platform's
    cos and sin, which can differ in the last digit."""
    if _NUMBER.sub("#", a) != _NUMBER.sub("#", b):
        return False
    return all(abs(float(x) - float(y)) <= 1e-9 * max(1.0, abs(float(x)))
               for x, y in zip(_NUMBER.findall(a), _NUMBER.findall(b)))


def test_written_samples_are_current():
    """corpus/written/ is what corpus/tools/write_samples.py makes now."""
    sys.path.insert(0, str(ROOT / "corpus" / "tools"))
    import write_samples

    geometry = write_samples.slides()
    for src, slide, targets in write_samples.SOURCES:
        doc = wa.Document.read(ROOT / "corpus" / src, slide=geometry[slide])
        source_format = Path(src).parts[1]
        case = Path(src).name[len(slide) + 1:].split(".")[0]
        for fmt in targets:
            name = f"{slide}.{source_format}-{case}-as-{fmt}{write_samples.EXT[fmt]}"
            text, drops = doc.to_format(fmt)
            path = ROOT / "corpus" / "written" / name
            want = text if text.endswith("\n") else text + "\n"
            assert _same_text(path.read_text(encoding="utf-8"), want), name
            assert json.loads((path.parent / (name + ".drops.json")).read_text(encoding="utf-8")) == drops, name


def test_asap_writes_holes_as_polygons_or_skips_negatives():
    """formats.md, ASAP "Negative polygons": by default each hole is a polygon of its own;
    skip_negative leaves holes and negative features out. HALO's sample has both."""
    doc = wa.Document.read(ROOT / "corpus/formats/halo/CMU-1-Small-Region.one-of-each.annotations")
    holes = sum(len(g["coordinates"]) - 1 for l in doc.layers for f in l.features
                for g in [f.geometry.__geo_interface__] if g["type"] == "Polygon")
    negatives = sum(1 for l in doc.layers for f in l.features if f.properties.get("negative"))
    assert holes and negatives
    every, _ = doc.to_format("asap")
    skipped, drops = doc.to_format("asap", skip_negative=True)
    assert every.count("<Annotation ") - skipped.count("<Annotation ") == holes + negatives
    assert any("left out" in d["detail"] for d in drops)
