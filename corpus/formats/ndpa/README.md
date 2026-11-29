# Hamamatsu NDPA

Made in NDP.view 2: open the slide from this folder and annotate. NDP.view saves `CMU-1.ndpi.ndpa` beside the slide. That working file is git-ignored so NDP.view can keep editing it; commit a copy named `CMU-1.<case>.ndpa`. Spec: [ndpa-annotation-format.md](../../../ndpa-annotation-format.md).

Has:

| File | Annotations | Covers |
|------|------------:|--------|
| `CMU-1.ndp-view-shapes.ndpa` | 8 | A closed freehand region, a rectangle, an open freehand line, a circle, a ruler and three pins (thumbtack, flag, marker), in five colors; one with details text. |
| `CMU-1.one-of-each.ndpa` | 11 | A closed freehand region, two rectangles (one with area and perimeter display on), three circles (one showing area and radius with its title hidden), three pins (marker, pin, flag), a ruler and an open freehand line; titles and details on most. |

Neither has an arrow (`pointer`): NDP.view 2 has no tool that draws one, though the format defines it.

Each sample has `<…>.expected.json`, the canonical document it reads as
(`python tools/reference_reader.py`; rules in [formats.md](../../../formats.md#reading-1)).
`CMU-1.one-of-each.ndpview2.png` is NDP.view's own rendering of that set. The expected
JSON matches the lengths, areas, perimeters and radius NDP.view displays there.

NDPA needs the slide's offsets from the slide center, which come from the raw NDPI tags
until opentile-go reports them (WSILabs/opentile-go#142).

**Slide:** `CMU-1.ndpi`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).
