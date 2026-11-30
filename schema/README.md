# JSON Schema

[`wsi-annotations-1.0.schema.json`](wsi-annotations-1.0.schema.json) is the
[canonical model](../model.md) as a JSON Schema (draft 2020-12): **a document as writers
write it.** Readers accept more than this (open rings, numeric ids, `"#rrggbb"` or packed
ARGB feature colors, a bare array of features, files with no `wsiAnnotations` block), as
model.md describes; that leniency is reader behavior, not part of a valid document.

```
python schema/validate.py                 # the corpus's documents and the tests below
python schema/validate.py FILE [FILE...]  # just these documents
```

It needs the `jsonschema` package (`pip install jsonschema`).

## What a valid 1.0 document is

- `wsiAnnotations.version` is `"1.0"`, and `layers` is present (it may be empty).
- Ids are strings. Layer and class colors are `"#rrggbb"`; feature colors
  (`color`, `classification.color`) are `[r, g, b]`, integers 0–255.
- Positions are 2D. Rings have at least 4 positions, closed. Lines have at least 2.
  `GeometryCollection` and null geometry aren't allowed.
- Every property in model.md has its type and range checked (`fillOpacity` 0–1,
  `arrowSize` 4–30, `created` as UTC with milliseconds, the `type`, `shape` and
  `markerShape` values, …).
- Everything else is open: unknown document, layer and feature keys are allowed, and so
  are the format properties (`aperio`, `ndpa`, …).

## What `validate.py` adds

JSON Schema can't compare values across a document, so `validate.py` checks the rest:

| Check | Result |
|-------|--------|
| Layer ids, feature ids (across all layers) and class names are unique | error |
| Every ring is closed: its last position repeats the first | error |
| Shape hints (`radius`, `shape`) fit their geometry, by model.md's rules | warning: a reader will ignore the hint |

## Versions

One schema per spec version, named `wsi-annotations-<major>.<minor>.schema.json`.
`validate.py` picks the schema by the document's `wsiAnnotations.version`, so a 1.1
document is checked against the 1.1 schema once it exists. A minor version only adds
optional keys and values, so it starts as a copy of the previous schema.

## Tests

- [`tests/valid/`](tests/valid/) must pass:
  - `every-key.json`: every document, layer and feature key in the model, every geometry
    type (with holes and multi-part shapes), hints that hold, a class that features use
    but the list doesn't have, and unknown properties of every JSON type.
  - `minimal.json`: the smallest valid document.
  - `hint-does-not-fit.json`: valid, with the warning named in its `_expectWarning`.
- [`tests/invalid/`](tests/invalid/) must fail, each with the error named in its top-level
  `_expect`, so a file can't pass by failing for some other reason. Each breaks one rule:
  a missing or wrong version, a numeric id, an open or short ring, a 3D position, a
  one-position line, `GeometryCollection`, null geometry, wrong color forms, a bare
  feature array, out-of-range values, an unknown hint, and duplicate ids and names.
