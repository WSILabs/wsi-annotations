"""Write corpus/written/: files our writers make, for opening in the vendors' viewers.

    python corpus/tools/write_samples.py      # needs the wsiannotations package (or
                                              # WSIANNOTATIONS_LIBRARY and PYTHONPATH=python)

Passing a schema doesn't prove a viewer opens a file (plan.md, "Output schemas"), so each
writer's output is opened in its viewer once, and a screenshot kept beside it. Each file
here is one corpus sample written to another format, so what it should show is known:
the source sample's own screenshot, less what the writer reported dropping (the
.drops.json beside it).
"""

import json
import sys
from pathlib import Path

import wsiannotations as wa

CORPUS = Path(__file__).resolve().parent.parent
OUT = CORPUS / "written"
EXT = {"aperio": ".xml", "ndpa": ".ndpa", "asap": ".xml", "geojson": ".geojson"}

# (source sample, slide it belongs to, formats to write it to). Each target's slide must be the
# one its viewer opens: Aperio, ASAP and GeoJSON (QuPath) files go with CMU-1-Small-Region.svs,
# NDPA with CMU-1.ndpi.
SOURCES = [
    ("formats/halo/CMU-1-Small-Region.one-of-each.annotations", "CMU-1-Small-Region", ["aperio", "asap"]),
    ("formats/asap/CMU-1-Small-Region.one-of-each.xml", "CMU-1-Small-Region", ["aperio"]),
    ("formats/aperio/CMU-1-Small-Region.one-of-each.xml", "CMU-1-Small-Region", ["asap", "geojson"]),
    ("formats/ndpa/CMU-1.one-of-each.ndpa", "CMU-1", ["ndpa"]),
]


def slides():
    out = {}
    for s in json.loads((CORPUS / "slides.json").read_text(encoding="utf-8"))["slides"]:
        g = s.get("geometry", {})
        out[Path(s["name"]).stem] = wa.Slide(*[g.get(k) for k in ("width", "height", "mppX", "mppY", "offsetXnm",
                                                                  "offsetYnm")])
    return out


def main():
    geometry = slides()
    OUT.mkdir(exist_ok=True)
    for src, slide, targets in SOURCES:
        doc = wa.Document.read(CORPUS / src, slide=geometry[slide])
        source_format = Path(src).parts[1]
        case = Path(src).name[len(slide) + 1:].split(".")[0]
        for fmt in targets:
            # <slide>.<source format>-<case>.<target format><ext>; the slide's name first, so
            # the viewer finds it beside the slide.
            name = f"{slide}.{source_format}-{case}-as-{fmt}{EXT[fmt]}"
            text, drops = doc.to_format(fmt)
            (OUT / name).write_text(text if text.endswith("\n") else text + "\n", encoding="utf-8", newline="\n")
            (OUT / (name + ".drops.json")).write_text(json.dumps(drops, indent=2) + "\n", encoding="utf-8",
                                                      newline="\n")
            print(f"wrote written/{name}: {len(drops)} drops")
    return 0


if __name__ == "__main__":
    sys.exit(main())
