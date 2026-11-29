# annotations

WSI annotation sidecar formats and how to convert between them, plus the plan for one
annotation model and format library shared by all WSILabs apps
([WSILabs/wsi-knowledge#1](https://github.com/WSILabs/wsi-knowledge/issues/1)).

## Unified annotations (draft)

- [plan.md](plan.md): goals, decisions so far, and the steps (spec, corpus, the
  Go-or-Rust spike, library v1, vendor formats, adoption).
- [model.md](model.md): the canonical model. Features with GeoJSON geometry in level-0
  pixels, an open property bag, layers and a class list.
- [formats.md](formats.md): what each format can and can't represent, and what writers
  drop.
- [corpus/](corpus/README.md): layout and rules for the conformance corpus.
- [prior-art/](prior-art/README.md): earlier annotation code (2011–2023), the problems it ran
  into, and what's worth carrying over.

## Coordinates

The two vendors differ. **Aperio** stores level-0 image pixels, top-left origin, the
same as the canonical model. **Hamamatsu NDPA** stores nanometers from the slide center,
the origin shared with NDPI tags 65422/65423 (X/Y offset from slide center). Converting
NDPA to pixels needs the slide's MPP, size and center offset (see
[ndpa-annotation-format.md](ndpa-annotation-format.md) and
[../file-formats/](../file-formats/)).

## Vendor format docs

- [aperio-annotation-format.md](aperio-annotation-format.md) — Aperio ImageScope
  annotation XML: the COM object model and element/attribute schema.
- [ndpa-annotation-format.md](ndpa-annotation-format.md) — NDP.view `<slide>.ndpi.ndpa`
  XML: the `ndpviewstate` wrapper and per-type geometry (freehand, circle, pointer,
  linear measure, pin); coordinates in nm from slide centre.

## Related

The NDPA origin is shared with Hamamatsu image metadata — see
[../file-formats/hamamatsu-formats.md](../file-formats/hamamatsu-formats.md) and
[../file-formats/ndpi-tag-reference.md](../file-formats/ndpi-tag-reference.md).
The Aperio annotation schema pairs with
[../file-formats/aperio-formats.md](../file-formats/aperio-formats.md).
