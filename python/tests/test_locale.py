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
