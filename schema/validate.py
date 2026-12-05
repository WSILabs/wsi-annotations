"""Validate canonical documents: the JSON Schema plus the rules it can't express.

    python schema/validate.py                 # the corpus's documents and the schema's own tests
    python schema/validate.py FILE [FILE...]  # just these documents

Errors (the document is invalid):
  - anything the schema rejects (wsi-annotations-<version>.schema.json, by the file's version);
  - duplicate layer ids, feature ids (across all layers) or class names;
  - a ring that isn't closed (its last position must repeat the first).

Warnings (valid, but a reader will ignore something, or a writer fill something in):
  - a shape hint (radius, shape) that doesn't fit its geometry (model.md, "Shape hints");
  - an unclosed hint naming a ring the polygon doesn't have;
  - a class with a code but no category: DICOM needs both, so its writer uses a local
    category (model.md, "Codes").

Schema tests live in schema/tests/: every file in valid/ must pass, and every file in
invalid/ must fail. A test file's top-level "_expect" names a substring of the error it
must fail with, and "_expectWarning" one of the warnings it must produce.

Needs the jsonschema package (pip install jsonschema).
"""

import json
import math
import sys
from pathlib import Path

try:
    import jsonschema
except ImportError:
    sys.exit("validate.py needs the jsonschema package: pip install jsonschema")

ROOT = Path(__file__).resolve().parent.parent
SCHEMA_DIR = ROOT / "schema"
HINT_TOLERANCE = 1e-6  # relative to the bounding box's larger side


def load_schema(version):
    path = SCHEMA_DIR / f"wsi-annotations-{version}.schema.json"
    if not path.exists():
        return None
    schema = json.loads(path.read_text(encoding="utf-8"))
    jsonschema.Draft202012Validator.check_schema(schema)
    return jsonschema.Draft202012Validator(schema)


# ---- schema errors, made readable -------------------------------------------------

def where(path):
    return "/".join(str(p) for p in path) or "(document)"


def schema_errors(validator, doc):
    out = []
    for e in validator.iter_errors(doc):
        out.extend(explain(e))
    return out


def short(error):
    """The error's message, with a long instance at its start summarized."""
    message, value = error.message, repr(error.instance)
    if len(value) > 80 and message.startswith(value):
        kind = type(error.instance).__name__
        size = f" of {len(error.instance)}" if hasattr(error.instance, "__len__") else ""
        message = f"({kind}{size})" + message[len(value):]
    return message


def explain(error):
    """A geometry's oneOf fails as a whole; report the branch for the geometry's own type."""
    if error.validator == "oneOf" and not isinstance(error.instance, dict):
        return []  # its branches only constrain objects; the type error says what's wrong
    if error.validator == "oneOf" and "type" in error.instance:
        branches = {}
        for sub in error.context:
            branches.setdefault(sub.relative_schema_path[0], []).append(sub)
        matching = [subs for subs in branches.values()
                    if not any(list(s.relative_path) == ["type"] for s in subs)]
        if matching:
            return [f"{where(s.absolute_path)}: {short(s)}" for s in matching[0]]
        return [f"{where(error.absolute_path)}: unsupported geometry type {error.instance['type']!r}"]
    return [f"{where(error.absolute_path)}: {short(error)}"]


# ---- what the schema can't express -------------------------------------------------

def features(doc):
    for li, layer in enumerate(doc.get("layers", [])):
        fc = layer.get("features")
        items = fc.get("features", []) if isinstance(fc, dict) else []
        for fi, f in enumerate(items):
            if isinstance(f, dict):
                yield f"layers/{li}/features/features/{fi}", f


def rings(geometry):
    t, c = geometry.get("type"), geometry.get("coordinates")
    if t == "Polygon":
        yield from enumerate(c)
    elif t == "MultiPolygon":
        for pi, polygon in enumerate(c):
            for ri, ring in enumerate(polygon):
                yield f"{pi}/{ri}", ring


def semantic_errors(doc):
    errors = []

    def unique(kind, items):
        seen = {}
        for path, value in items:
            if value in seen:
                errors.append(f"{path}: duplicate {kind} {value!r} (first at {seen[value]})")
            else:
                seen[value] = path

    unique("layer id", [(f"layers/{i}/id", l.get("id")) for i, l in enumerate(doc.get("layers", []))])
    unique("feature id", [(f"{p}/id", f.get("id")) for p, f in features(doc)])
    unique("class name", [(f"classes/{i}/name", c.get("name")) for i, c in enumerate(doc.get("classes", []))])

    for path, f in features(doc):
        g = f.get("geometry") or {}
        for ri, ring in rings(g):
            if ring and ring[0] != ring[-1]:
                errors.append(f"{path}/geometry/coordinates/{ri}: ring is not closed")
    return errors


def hint_warnings(doc):
    warnings = []
    for path, f in features(doc):
        props = f.get("properties") or {}
        if "unclosed" in props:
            g = f.get("geometry") or {}
            n = sum(1 for _ in rings(g)) if g.get("type") in ("Polygon", "MultiPolygon") else 0
            bad = [i for i in props["unclosed"] if not 0 <= i < n]
            if bad:
                warnings.append(f"{path}: unclosed hint doesn't fit: rings {bad} of {n}")
        hints = [h for h in ("radius", "shape") if h in props]
        if not hints:
            continue
        problem = hint_problem(f.get("geometry") or {}, props)
        if problem:
            warnings.append(f"{path}: {'/'.join(hints)} hint doesn't fit: {problem}")
    return warnings


def class_warnings(doc):
    return [f"/classes/{i}: class {c['name']!r} has a code but no category; DICOM's writer uses a local one"
            for i, c in enumerate(doc.get("classes") or []) if "code" in c and "category" not in c]


def hint_problem(geometry, props):
    if geometry.get("type") != "Polygon" or len(geometry.get("coordinates", [])) != 1:
        return "not a single polygon without holes"
    ring = geometry["coordinates"][0]
    if ring[0] != ring[-1]:
        return "ring not closed"
    xs, ys = [p[0] for p in ring], [p[1] for p in ring]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    side = max(x1 - x0, y1 - y0)
    if side <= 0:
        return "degenerate"
    tol = HINT_TOLERANCE * side
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    n = len(ring)
    shape = props.get("shape")
    if shape == "ellipse":
        if n != 129:
            return f"{n} positions, not 129"
        east, south = ring[0], ring[32]
        if not (abs(east[0] - x1) <= tol and abs(east[1] - cy) <= tol
                and abs(south[0] - cx) <= tol and abs(south[1] - y1) <= tol):
            return "positions 0 and 32 aren't the bounding box's east and south points"
    elif shape == "square":
        if n != 5:
            return f"{n} positions, not 5"
        for a, b in zip(ring, ring[1:]):
            if abs(a[0] - b[0]) > tol and abs(a[1] - b[1]) > tol:
                return "an edge isn't horizontal or vertical"
        if min(x1 - x0, y1 - y0) <= tol:
            return "degenerate"
        if abs((x1 - x0) - (y1 - y0)) > tol:
            return "width and height differ"
    elif shape == "spline":
        pass  # any single ring without holes: the curve runs through its positions
    elif shape is not None:
        return f"unknown shape {shape!r}"
    if "radius" in props:
        if n not in (129, 33):
            return f"{n} positions, not 129 or 33"
        d = [math.hypot(p[0] - cx, p[1] - cy) for p in ring]
        if max(d) - min(d) > tol:
            return "not round"
    return None


# ---- driver --------------------------------------------------------------------------

def check(doc):
    """(errors, warnings) for one document."""
    block = doc.get("wsiAnnotations") if isinstance(doc, dict) else None
    version = block.get("version") if isinstance(block, dict) else None
    validator = load_schema(version) if isinstance(version, str) else None
    if validator is None:
        validator = load_schema("1.0")  # report against the current schema
    errors = schema_errors(validator, doc)
    if isinstance(doc, dict) and not errors:
        errors += semantic_errors(doc)
    warnings = hint_warnings(doc) + class_warnings(doc) if isinstance(doc, dict) and not errors else []
    return errors, warnings


def rel(path):
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)


def run_documents(paths):
    failed = False
    for path in paths:
        errors, warnings = check(json.loads(path.read_text(encoding="utf-8")))
        print(f"{'FAIL' if errors else 'PASS'} {rel(path)}")
        for e in errors:
            print(f"    error: {e}")
        for w in warnings:
            print(f"    warning: {w}")
        failed |= bool(errors)
    return failed


def run_schema_tests():
    failed = False
    for path in sorted((SCHEMA_DIR / "tests" / "valid").glob("*.json")):
        doc = json.loads(path.read_text(encoding="utf-8"))
        errors, warnings = check(doc)
        want = doc.get("_expectWarning")
        ok = not errors and (want is None or any(want in w for w in warnings))
        print(f"{'PASS' if ok else 'FAIL'} {rel(path)}")
        for line in errors + ([f"expected a warning containing {want!r}; got {warnings}"] if want and not ok else []):
            print(f"    {line}")
        failed |= not ok
    for path in sorted((SCHEMA_DIR / "tests" / "invalid").glob("*.json")):
        doc = json.loads(path.read_text(encoding="utf-8"))
        errors, _ = check(doc)
        want = doc.get("_expect", "")
        ok = bool(errors) and any(want in e for e in errors)
        print(f"{'PASS' if ok else 'FAIL'} {rel(path)} (rejected)" if ok else f"FAIL {rel(path)}")
        if not ok:
            print(f"    expected an error containing {want!r}; got {errors or 'none'}")
        failed |= not ok
    return failed


def main(argv):
    if argv:
        return 1 if run_documents([Path(a) for a in argv]) else 0
    corpus = ROOT / "corpus"
    documents = sorted(corpus.glob("formats/*/*.expected.json")) + sorted(corpus.glob("canonical/*.json"))
    failed = run_documents(documents)
    failed |= run_schema_tests()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
