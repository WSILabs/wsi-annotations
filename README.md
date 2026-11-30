# wsi-annotations

One annotation model for whole-slide images, readers and writers for the vendor formats,
and the conformance corpus they're tested against: the shared annotation library for
WSILabs apps (openscope-qt, wsi-viewer and others).

Status: spec and corpus. The library's language (Go or Rust) is decided by the
go-clipper2 spike in [plan.md](plan.md). This work began in wsi-knowledge as
[WSILabs/wsi-knowledge#1](https://github.com/WSILabs/wsi-knowledge/issues/1), and its
history came with it.

## Contents

- [plan.md](plan.md): goals, decisions so far, and the steps (spec, corpus, the
  Go-or-Rust spike, library v1, vendor formats, adoption).
- [model.md](model.md): the canonical model. Features with GeoJSON geometry in level-0
  pixels, an open property bag, layers and a class list.
- [schema/](schema/README.md): the model as a JSON Schema, and `validate.py`, which checks
  documents against it and against the rules a schema can't express.
- [formats.md](formats.md): what each format can and can't represent, how it reads into
  the model, and what writers drop.
- [corpus/](corpus/README.md): the conformance corpus. Samples made in each vendor's
  viewer, the expected JSON they read as, and the reference reader that produces it.
- Vendor format docs:
  - [aperio-annotation-format.md](aperio-annotation-format.md): Aperio ImageScope
    annotation XML, the COM object model and element/attribute schema.
  - [ndpa-annotation-format.md](ndpa-annotation-format.md): NDP.view `<slide>.ndpi.ndpa`
    XML, the `ndpviewstate` wrapper and per-type geometry (freehand, circle, pointer,
    linear measure, pin), with coordinates in nm from the slide center.

## Coordinates

The two vendors differ. **Aperio** stores level-0 image pixels, top-left origin, the
same as the canonical model. **Hamamatsu NDPA** stores nanometers from the slide center,
the origin shared with NDPI tags 65422/65423 (X/Y offset from slide center). Converting
NDPA to pixels needs the slide's MPP, size and center offset (see
[ndpa-annotation-format.md](ndpa-annotation-format.md) and [model.md](model.md#slide-geometry)).

## Related

In [wsi-knowledge](https://github.com/WSILabs/wsi-knowledge):

- The earlier annotation code (2011–2023), the problems it ran into and what's worth
  carrying over: [annotations/prior-art/](https://github.com/WSILabs/wsi-knowledge/blob/master/annotations/prior-art/README.md).
- The NDPA origin is shared with Hamamatsu image metadata:
  [hamamatsu-formats.md](https://github.com/WSILabs/wsi-knowledge/blob/master/file-formats/hamamatsu-formats.md) and
  [ndpi-tag-reference.md](https://github.com/WSILabs/wsi-knowledge/blob/master/file-formats/ndpi-tag-reference.md).
- The Aperio annotation schema pairs with
  [aperio-formats.md](https://github.com/WSILabs/wsi-knowledge/blob/master/file-formats/aperio-formats.md).
