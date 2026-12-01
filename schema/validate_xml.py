"""Check Aperio, NDPA and ASAP files against our schemas of what the viewers write.

    python schema/validate_xml.py                 # the corpus's vendor samples
    python schema/validate_xml.py FILE [FILE...]  # these files (format from the content)

The schemas (aperio.xsd, ndpa.xsd, asap.xsd) record what ImageScope, NDP.view and ASAP
write, so they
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
SCHEMAS = {"aperio": "aperio.xsd", "ndpa": "ndpa.xsd", "asap": "asap.xsd"}
ROOTS = {"Annotations": "aperio", "annotations": "ndpa", "ASAP_Annotations": "asap"}
_loaded = {}


def format_of(source):
    """The format of a file (a path, or its text), by its root element; None if unknown."""
    text = source if source.lstrip().startswith("<") else Path(source).read_text(encoding="utf-8", errors="replace")
    i = 0
    while True:
        i = text.find("<", i)
        if i < 0 or i + 1 >= len(text):
            return None
        if text[i + 1] in "?!":
            i += 1
            continue
        j = i + 1
        while j < len(text) and (text[j].isalnum() or text[j] in "_:"):
            j += 1
        return ROOTS.get(text[i + 1:j])


def schema_for(fmt):
    if fmt not in SCHEMAS:
        return None
    if fmt not in _loaded:
        _loaded[fmt] = xmlschema.XMLSchema10(str(ROOT / "schema" / SCHEMAS[fmt]))
    return _loaded[fmt]


def errors(source, fmt=None):
    """The schema's complaints about a file (a path, or its text), at most five. The format
    ("aperio", "ndpa", "asap") is found from the root element unless given."""
    fmt = fmt or format_of(source)
    schema = schema_for(fmt)
    if schema is None:
        return ["not Aperio, NDPA or ASAP XML"]
    out = []
    for e in schema.iter_errors(source):
        out.append(f"{e.path}: {e.reason}")
        if len(out) == 5:
            break
    return out


def corpus_samples():
    """The vendor samples the schemas cover, viewers' working sidecars included (the viewers
    wrote those too)."""
    formats = ROOT / "corpus" / "formats"
    return (sorted((formats / "aperio").glob("*.xml")) + sorted((formats / "ndpa").glob("*.ndpa"))
            + sorted((formats / "asap").glob("*.xml")))


def main(argv):
    files = [Path(a) for a in argv] or corpus_samples()
    failed = 0
    for f in files:
        problems = errors(str(f))
        print(f"{'FAIL' if problems else 'PASS'} {f}")
        for p in problems:
            print(f"    {p}")
        failed += bool(problems)
    print(f"{failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
