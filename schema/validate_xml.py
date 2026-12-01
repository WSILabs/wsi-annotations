"""Check Aperio and NDPA files against our schemas of what the vendors' viewers write.

    python schema/validate_xml.py                 # the corpus's vendor samples
    python schema/validate_xml.py FILE [FILE...]  # these files (.xml Aperio, .ndpa NDPA)

The schemas (aperio.xsd, ndpa.xsd) record what ImageScope and NDP.view write, so they
check this library's writers. Every corpus sample, written by the viewers themselves,
must pass too: that's what keeps the schemas honest. Readers never use them (plan.md,
"Output schemas").

Needs the xmlschema package (pip install xmlschema).
"""

import sys
from pathlib import Path

try:
    import xmlschema
except ImportError:
    sys.exit("validate_xml.py needs the xmlschema package: pip install xmlschema")

ROOT = Path(__file__).resolve().parent.parent
SCHEMAS = {".xml": "aperio.xsd", ".ndpa": "ndpa.xsd"}
_loaded = {}


def schema_for(name):
    """The schema for a file name, by its extension (None if neither)."""
    ext = Path(name).suffix.lower()
    if ext not in SCHEMAS:
        return None
    if ext not in _loaded:
        _loaded[ext] = xmlschema.XMLSchema10(str(ROOT / "schema" / SCHEMAS[ext]))
    return _loaded[ext]


def errors(source, name):
    """The schema's complaints about a file (a path, or its text with a name for the
    extension), at most five."""
    schema = schema_for(name)
    if schema is None:
        return [f"{name}: not .xml or .ndpa"]
    out = []
    for e in schema.iter_errors(source):
        out.append(f"{e.path}: {e.reason}")
        if len(out) == 5:
            break
    return out


def corpus_samples():
    """The vendor samples: formats/aperio/*.xml and formats/ndpa/*.ndpa, viewers' working
    sidecars included (the viewers wrote those too)."""
    return sorted((ROOT / "corpus" / "formats" / "aperio").glob("*.xml")) + sorted(
        (ROOT / "corpus" / "formats" / "ndpa").glob("*.ndpa"))


def main(argv):
    files = [Path(a) for a in argv] or corpus_samples()
    failed = 0
    for f in files:
        problems = errors(str(f), f.name)
        print(f"{'FAIL' if problems else 'PASS'} {f}")
        for p in problems:
            print(f"    {p}")
        failed += bool(problems)
    print(f"{failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
