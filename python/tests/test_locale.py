"""The library in a process with a German locale, as an app may set one (Qt does, from the
environment, on Linux and macOS): numbers with a decimal comma in the C library's printf and
strtod, and a single-byte character set in <cctype>. What it reads and writes must be the same
as in the C locale.

On Windows the wheel's library has its own C runtime (linked statically), whose locale
Python's setlocale doesn't reach, so this tests something on Linux and macOS; the corpus
runner's --comma-locale run tests the library itself on every platform."""
import json
import locale
from pathlib import Path

import pytest

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]
NAMES = ["de_DE.ISO-8859-1", "de_DE.ISO8859-1", "de_DE.iso88591", "de_DE", "de_DE@euro", "de-DE",
         "German_Germany.1252"]
# Each format sample with an expected reading (not a .slideviewer folder, nor the screenshots).
SAMPLES = sorted(p for e in (ROOT / "corpus/formats").glob("*/*.expected.json")
                 for p in e.parent.glob(e.name.replace(".expected.json", ".*"))
                 if p.suffix in {".xml", ".ndpa", ".annotations", ".json", ".geojson", ".dcm"}
                 and not p.name.endswith(".expected.json"))
SLIDES = {
    Path(s["name"]).stem: wa.Slide(*[s.get("geometry", {}).get(k) for k in ("width", "height", "mppX", "mppY", "offsetXnm",
                                                                   "offsetYnm")])
    for s in json.loads((ROOT / "corpus" / "slides.json").read_text(encoding="utf-8"))["slides"]}
FORMATS = ["json", "geojson", "qupath", "histomicstk", "aperio", "asap", "ndpa"]


def outputs(path):
    doc = wa.Document.read(path, slide=SLIDES.get(path.name.split(".")[0]), reproducible_ids=True)
    out = {"read": doc.to_json(pretty=True)}
    for f in FORMATS:
        try:
            out[f] = doc.to_format(f)
        except wa.WsiAnnotationsError as e:  # NDPA without the slide's geometry, say
            out[f] = str(e)
    if path.suffix == ".dcm":
        out["dicom"] = doc.to_dicom()[1]
    return out


@pytest.fixture
def comma_locale():
    was = locale.setlocale(locale.LC_ALL)
    for name in NAMES:
        try:
            locale.setlocale(locale.LC_ALL, name)
        except locale.Error:
            continue
        if locale.localeconv()["decimal_point"] == ",":
            break
    else:
        locale.setlocale(locale.LC_ALL, was)
        pytest.skip("no German locale with a decimal comma on this system")
    yield
    locale.setlocale(locale.LC_ALL, was)


@pytest.mark.parametrize("path", SAMPLES, ids=lambda p: f"{p.parent.name}/{p.name}")
def test_a_comma_locale_reads_and_writes_as_the_c_locale_does(path, request):
    want = outputs(path)
    request.getfixturevalue("comma_locale")
    assert outputs(path) == want


def aperio(vertices, mpp="0.499000"):
    rows = "".join(f'<Vertex X="{x}" Y="{y}" Z="0"/>' for x, y in vertices)
    return (f'<Annotations MicronsPerPixel="{mpp}"><Annotation Id="1" Type="4" LineColor="65280">'
            f'<Regions><Region Id="1" Type="0"><Vertices>{rows}</Vertices></Region></Regions>'
            '</Annotation></Annotations>')


def coordinates(doc):
    j = json.loads(doc.to_json())
    return [[tuple(p) for p in f["geometry"]["coordinates"][0]] for f in j["layers"][0]["features"]["features"]]


def test_a_decimal_comma_is_read_as_a_point_and_reported():
    # As an app may write numbers in a German locale.
    doc = wa.Document.from_data(aperio([("1234,5", "20,25"), ("1300", "20"), ("1300,75", "90")], mpp="0,499"))
    assert coordinates(doc) == [[(1234.5, 20.25), (1300, 20), (1300.75, 90), (1234.5, 20.25)]]
    assert json.loads(doc.to_json())["slide"]["mppX"] == 0.499
    assert [(i.code, i.message) for i in doc.issues] == [
        ("decimal-comma", '4 numbers written with a decimal comma ("0,499"), read as decimal points')]


def test_a_value_that_isnt_a_whole_number_is_left_out_and_reported():
    # Before 0.1.1 "1234.5px" was read as 1234.5 and "1,234.5" as 1: what came before the
    # first character that couldn't be part of a number.
    doc = wa.Document.from_data(aperio([(" 10 ", "20"), ("1234.5px", "20"), ("1,234.5", "20"), ("30", "40"),
                                        ("10", "90")]))
    assert coordinates(doc) == [[(10, 20), (30, 40), (10, 90), (10, 20)]]
    assert [(i.code, i.message) for i in doc.issues] == [
        ("not-a-number", '2 values that should be numbers but aren\'t ("1234.5px"); what needed them was left out')]
