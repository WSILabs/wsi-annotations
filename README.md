# annotations

WSI annotation sidecar formats and how to convert between them.

## Shared model

Both documented vendors store annotation geometry in **physical units measured from
the slide centre** — the same origin used by the image metadata (for Hamamatsu, the
nm origin shared with NDPI tags 65422/65423 X/Y-offset-from-slide-centre). Converting
an annotation to pixel space therefore means combining the annotation coordinates
with the slide's MPP and centre offset from the corresponding format doc in
[../file-formats/](../file-formats/).

## Docs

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
