"""Reference reader: format samples -> canonical documents (model.md).

It makes the corpus's expected JSON, and spells out the mapping rules in
formats.md as code. It's a specification aid, not the library: plain stdlib
Python, no geometry library, no error recovery beyond what the rules say.

    python tools/reference_reader.py           # write every <slide>.<case>.expected.json
    python tools/reference_reader.py --check   # compare instead; exit 1 on a difference

Samples are found as formats/<format>/<slide>.<case>.<ext>, with <slide> a slide in
slides.json (whose 'geometry' is the slide block). Viewers' working sidecars
(<slide>.xml, <slide>.ndpi.ndpa) are skipped.
"""

import json
import math
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

CORPUS = Path(__file__).resolve().parent.parent
SPEC_VERSION = "1.0"
ELLIPSE_SEGMENTS = 128
DIGITS = 6  # coordinates are rounded to 1e-6 px, well inside the comparison tolerances


# ---- shared helpers -------------------------------------------------------------

def ellipse_ring(cx, cy, rx, ry):
    """openscope-qt's ring: 128 segments from east, clockwise on screen (y down),
    scaled so the polygon's area equals the true ellipse's, closed."""
    n = ELLIPSE_SEGMENTS
    k = math.sqrt(2 * math.pi / (n * math.sin(2 * math.pi / n)))
    ring = []
    for i in range(n + 1):
        t = 2 * math.pi * (i % n) / n
        ring.append([cx + math.cos(t) * rx * k, cy + math.sin(t) * ry * k])
    return ring


def closed(ring):
    return ring if ring[0] == ring[-1] else ring + [ring[0]]


def rounded(coords):
    if isinstance(coords[0], (int, float)):
        return [round(c, DIGITS) + 0.0 for c in coords]
    return [rounded(c) for c in coords]


def feature(fid, geometry_type, coordinates, properties):
    return {
        "type": "Feature",
        "id": fid,
        "geometry": {"type": geometry_type, "coordinates": rounded(coordinates)},
        "properties": properties,
    }


def colorref_to_hex(value):
    v = int(value)
    return f"#{v & 0xFF:02x}{(v >> 8) & 0xFF:02x}{(v >> 16) & 0xFF:02x}"


def hex_to_rgb(text):
    s = text.lstrip("#")
    return [int(s[i:i + 2], 16) for i in (0, 2, 4)]


def layer(lid, name, color, features, extra=None, *, visible=True, locked=False, fill_opacity=0.0):
    out = {
        "id": lid,
        "name": name,
        "color": color,
        "fillOpacity": fill_opacity,
        "strokeWidth": 2,
        "opacity": 1,
        "visible": visible,
    }
    if locked:
        out["locked"] = True
    out["type"] = "canvas"
    if extra:
        out.update(extra)
    out["features"] = {"type": "FeatureCollection", "features": features}
    return out


def document(slide, layers, extra=None):
    doc = {"wsiAnnotations": {"version": SPEC_VERSION}}
    if slide:
        doc["slide"] = {k: v for k, v in slide.items() if k != "source"}
    if extra:
        doc.update(extra)
    doc["layers"] = layers
    return doc


def inside(point, ring):
    """Even-odd point in ring (the ring's own vertices count as inside)."""
    x, y = point
    if point in ring:
        return True
    hit = False
    for (x1, y1), (x2, y2) in zip(ring, ring[1:] + ring[:1]):
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            hit = not hit
    return hit


def absorb_negatives(features, key):
    """A negative region wholly inside a positive polygon of its layer (every vertex) is a
    hole of the smallest such polygon; its own details go with it, under "holes". The rest
    are marked "negative": true, after name and shape."""
    def is_negative(f):
        return f["properties"][key]["attributes"].get("NegativeROA") == "1"

    def ring_area(ring):
        return abs(sum(x1 * y2 - x2 * y1 for (x1, y1), (x2, y2) in zip(ring, ring[1:] + ring[:1]))) / 2

    kept = []
    for f in features:
        g = f["geometry"]
        if is_negative(f) and g["type"] == "Polygon":
            ring = g["coordinates"][0]
            hosts = [h for h in features if h is not f and not is_negative(h) and h["geometry"]["type"] == "Polygon"
                     and not h.get("_absorbed")
                     and all(inside(v, h["geometry"]["coordinates"][0]) for v in ring)]
            if hosts:
                host = min(hosts, key=lambda h: ring_area(h["geometry"]["coordinates"][0]))
                host["geometry"]["coordinates"].append(ring)
                hole = dict(f["properties"][key])
                if f["properties"].get("name"):
                    hole["name"] = f["properties"]["name"]
                if f["properties"].get("shape"):
                    hole["shape"] = f["properties"]["shape"]
                host["properties"][key].setdefault("holes", []).append(hole)
                f["_absorbed"] = True
                continue
        if is_negative(f):
            p = f["properties"]
            front = {k: p[k] for k in ("name", "shape") if k in p}
            f["properties"] = {**front, "negative": True, **p}
        kept.append(f)
    return kept


def scalar_children(element, skip=()):
    """An element's leaf children as {tag: text}; a repeated tag becomes a list."""
    out = {}
    for child in element:
        if len(child) or child.tag in skip:
            continue
        text = child.text or ""
        if child.tag in out:
            prev = out[child.tag]
            out[child.tag] = (prev if isinstance(prev, list) else [prev]) + [text]
        else:
            out[child.tag] = text
    return out


# ---- Aperio ImageScope XML ----------------------------------------------------

def read_aperio(path, slide):
    root = ET.parse(path).getroot()
    warnings = []
    mpp = root.get("MicronsPerPixel")
    geometry = dict(slide or {})
    if mpp:
        if slide and abs(float(mpp) - slide["mppX"]) > 1e-6 * slide["mppX"]:
            warnings.append(f"MicronsPerPixel {mpp} differs from the slide's {slide['mppX']}")
        geometry.setdefault("mppX", float(mpp))
        geometry.setdefault("mppY", float(mpp))

    layers = []
    for a in root.findall("Annotation"):
        lid = a.get("Id")
        regions = a.find("Regions")
        aperio = {"attributes": dict(a.attrib)}
        attributes = a.find("Attributes")
        if attributes is not None and len(attributes):
            aperio["Attributes"] = [dict(x.attrib) for x in attributes]
        headers = regions.find("RegionAttributeHeaders") if regions is not None else None
        if headers is not None and len(headers):
            aperio["RegionAttributeHeaders"] = [dict(h.attrib) for h in headers]
        aperio.update(scalar_children(a, skip=("Attributes", "Regions", "Plots")))

        # Columns this library writes (formats.md, Aperio "Writing"): a feature's class and color.
        columns = {h.get("Id"): h.get("Name") for h in (headers if headers is not None else [])}

        features = []
        for r in (regions.findall("Region") if regions is not None else []):
            rid = r.get("Id")
            fid = f"aperio_{lid}_{rid}"
            vertices = [[float(v.get("X")), float(v.get("Y"))] for v in r.find("Vertices")]
            props = {}
            if r.get("Text"):
                props["name"] = r.get("Text")
            region_props = {"attributes": dict(r.attrib)}
            region_attributes = r.find("Attributes")
            if region_attributes is not None and len(region_attributes):
                region_props["Attributes"] = [dict(x.attrib) for x in region_attributes]
            kind = r.get("Type")
            if not vertices:
                warnings.append(f"region {fid} has no vertices; skipped")
                continue
            if kind == "2" and len(vertices) >= 2:          # ellipse: two box corners
                (x0, y0), (x1, y1) = vertices[0], vertices[1]
                props["shape"] = "ellipse"
                geom = ("Polygon", [ellipse_ring((x0 + x1) / 2, (y0 + y1) / 2, abs(x1 - x0) / 2, abs(y1 - y0) / 2)])
            elif kind == "3" and len(vertices) >= 2:        # arrow: head at the first vertex
                props["type"] = "arrow"
                geom = ("LineString", vertices[::-1])
            elif kind == "4" and len(vertices) >= 2:        # ruler
                props["type"] = "measure"
                geom = ("LineString", vertices)
            elif kind == "5" or len(vertices) == 1:         # counter mark
                geom = ("Point", vertices[0])
            elif len(vertices) == 2:
                geom = ("LineString", vertices)
            else:                                           # 0 freehand, 1 rectangle
                if kind not in ("0", "1"):
                    warnings.append(f"region {fid} has unknown Type {kind}; read as a polygon")
                geom = ("Polygon", [closed(vertices)])
            for at in (region_attributes if region_attributes is not None else []):
                column = columns.get(at.get("Name"))
                if column == "Class" and at.get("Value"):
                    props["classification"] = {"name": at.get("Value")}
                elif column == "Color" and len(at.get("Value") or "") == 7:
                    props["color"] = hex_to_rgb(at.get("Value"))
            props["aperio"] = region_props
            features.append(feature(fid, geom[0], geom[1], props))

        features = absorb_negatives(features, "aperio")

        layers.append(layer(
            f"aperio_{lid}",
            a.get("Name") or f"Layer {lid}",
            colorref_to_hex(a.get("LineColor", "255")),
            features,
            {"aperio": aperio},
            visible=a.get("Visible", "1") != "0",
            locked=a.get("ReadOnly") == "1",
        ))
    return document(geometry, layers, {"aperio": {"attributes": dict(root.attrib)}}), warnings


# ---- HALO XML ------------------------------------------------------------------

def read_halo(path, slide):
    """formats.md, "HALO XML". Layers and regions have no ids: numbered from 1."""
    root = ET.parse(path).getroot()
    warnings = []
    layers = []
    for li, a in enumerate(root.findall("Annotation"), 1):
        features = []
        regions = a.find("Regions")
        for ri, r in enumerate(regions.findall("Region") if regions is not None else [], 1):
            fid = f"halo_{li}_{ri}"
            vertices = [[float(v.get("X")), float(v.get("Y"))] for v in r.find("Vertices")]
            if not vertices:
                warnings.append(f"region {fid} has no vertices; skipped")
                continue
            props = {}
            kind = r.get("Type")
            if kind == "Ellipse" and len(vertices) >= 2:     # two corners of its box
                (x0, y0), (x1, y1) = vertices[0], vertices[1]
                props["shape"] = "ellipse"
                geom = ("Polygon", [ellipse_ring((x0 + x1) / 2, (y0 + y1) / 2, abs(x1 - x0) / 2, abs(y1 - y0) / 2)])
            elif kind == "Ruler" and len(vertices) >= 2:
                props["type"] = "measure"
                geom = ("LineString", vertices)
            elif kind == "Pin" or len(vertices) == 1:
                geom = ("Point", vertices[0])
            elif kind == "Rectangle" and len(vertices) >= 3:
                geom = ("Polygon", [closed(vertices)])
            else:
                if kind != "Polygon":
                    warnings.append(f"region {fid} has unknown Type {kind}; read by its vertices")
                # Closed (last vertex the first) is an area; open is a line, as HALO draws it.
                if len(vertices) >= 4 and vertices[0] == vertices[-1]:
                    geom = ("Polygon", [vertices])
                else:
                    geom = ("LineString", vertices)
            props["halo"] = {"attributes": dict(r.attrib)}
            features.append(feature(fid, geom[0], geom[1], props))
        features = absorb_negatives(features, "halo")
        visible = a.get("Visible", "True")
        layers.append(layer(
            f"halo_{li}",
            a.get("Name") or f"Layer {li}",
            colorref_to_hex(a.get("LineColor", "255")),
            features,
            {"halo": {"attributes": dict(a.attrib)}},
            visible=visible not in ("False", "false", "0"),
        ))
    extra = {"halo": {"attributes": dict(root.attrib)}} if root.attrib else None
    return document(dict(slide or {}), layers, extra), warnings


# ---- ASAP XML ------------------------------------------------------------------

ASAP_YELLOW = "#f4fa58"  # ASAP's color for anything without one


def read_asap(path, slide):
    """formats.md, "ASAP XML". A layer per group, in its root group's color (ASAP draws a
    group's members so); annotations in no group go in a last layer, each in its own color."""
    root = ET.parse(path).getroot()
    warnings = []
    groups = {}   # name -> {"parent", "color", "layer"}
    layers = []
    for gi, g in enumerate(root.iter("Group"), 1):
        name = g.get("Name")
        if name in groups:
            warnings.append(f"group {name} is defined twice; the first is used")
            continue
        asap = {"attributes": dict(g.attrib)}
        attributes = g.find("Attributes")
        if attributes is not None and len(attributes):
            asap["Attributes"] = [dict(x.attrib) for x in attributes]
        groups[name] = {"parent": g.get("PartOfGroup", "None"), "color": (g.get("Color") or ASAP_YELLOW).lower(),
                        "layer": len(layers)}
        layers.append(layer(f"asap_group_{gi}", name, None, [], {"asap": asap}))
    for name, info in groups.items():
        color, up, seen = info["color"], info["parent"], {name}
        while up != "None" and up in groups and up not in seen:
            seen.add(up)
            color, up = groups[up]["color"], groups[up]["parent"]
        layers[info["layer"]]["color"] = color

    ungrouped = []
    for ai, a in enumerate(root.iter("Annotation"), 1):
        fid = f"asap_{ai}"
        cs = [(c.get("Order"), [float(c.get("X")), float(c.get("Y"))]) for c in a.iter("Coordinate")]
        orders = [int(o) if o is not None and o.lstrip("-").isdigit() else -1 for o, _ in cs]
        if sorted(orders) == list(range(len(cs))):
            v = [p for _, p in sorted(zip(orders, [p for _, p in cs]))]
        else:
            warnings.append(f"annotation {fid}'s Order values aren't 0 to n-1; read in document order")
            v = [p for _, p in cs]
        if not v:
            warnings.append(f"annotation {fid} has no coordinates; skipped")
            continue
        props = {}
        if a.get("Name"):
            props["name"] = a.get("Name")
        kind = a.get("Type")
        if kind == "Dot":
            geom = ("Point", v[0])
        elif kind == "PointSet":
            geom = ("MultiPoint", v)
        elif kind == "Measurement" and len(v) >= 2:      # ASAP measures first to last
            props["type"] = "measure"
            geom = ("LineString", [v[0], v[-1]])
        elif kind in ("Polygon", "Rectangle", "Spline") and len(v) >= 3:
            if kind == "Spline":
                props["shape"] = "spline"
            geom = ("Polygon", [closed(v)])
        else:
            warnings.append(f"annotation {fid} (Type {kind}, {len(v)} coordinates) read by its coordinates")
            geom = ("Point", v[0]) if len(v) == 1 else ("LineString", v) if len(v) == 2 else ("Polygon", [closed(v)])
        group = a.get("PartOfGroup", "None")
        if group != "None" and group not in groups:
            warnings.append(f"annotation {fid} is in group {group}, which isn't defined; read as ungrouped")
        if group == "None" or group not in groups:
            props["color"] = hex_to_rgb(a.get("Color") or ASAP_YELLOW)
            props["asap"] = {"attributes": dict(a.attrib)}
            ungrouped.append(feature(fid, geom[0], geom[1], props))
        else:
            props["asap"] = {"attributes": dict(a.attrib)}
            layers[groups[group]["layer"]]["features"]["features"].append(feature(fid, geom[0], geom[1], props))
    if ungrouped:
        layers.append(layer("asap_ungrouped", "Ungrouped", ASAP_YELLOW, ungrouped))
    return document(dict(slide or {}), layers), warnings


# ---- HistomicsTK / Digital Slide Archive JSON ----------------------------------------

RASTER = ("heatmap", "griddata", "image", "pixelmap")


def dsa_color(text):
    """large_image's color strings -> ([r, g, b], alpha), or None."""
    import re
    m = re.fullmatch(r"#([0-9a-fA-F]+)", text)
    if m:
        h = m.group(1)
        if len(h) in (3, 4):
            h = "".join(c * 2 for c in h)
        if len(h) not in (6, 8):
            return None
        rgb = [int(h[i:i + 2], 16) for i in (0, 2, 4)]
        return rgb, (int(h[6:8], 16) / 255 if len(h) == 8 else 1.0)
    m = re.fullmatch(r"(rgba?)\((.*)\)", text)
    if not m:
        return None
    try:
        v = [float(x) for x in m.group(2).split(",")]
    except ValueError:
        return None
    if len(v) != (4 if m.group(1) == "rgba" else 3):
        return None
    rgb = [int(round(min(255.0, max(0.0, x)))) for x in v[:3]]
    return rgb, (min(1.0, max(0.0, v[3])) if len(v) == 4 else 1.0)


def rotated(ring, cx, cy, rotation):
    """large_image's rotation about the center, in pixel coordinates (y down)."""
    if rotation == 0:
        return ring
    c, s = math.cos(rotation), math.sin(rotation)
    return [[(x - cx) * c - (y - cy) * s + cx, (x - cx) * s + (y - cy) * c + cy] for x, y in ring]


def read_histomicstk(path, slide):
    """formats.md, "HistomicsTK". A layer per annotation, a feature per vector element."""
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    warnings = []
    items = data if isinstance(data, list) else [data]
    pairs = [(x["annotation"], x) if isinstance(x.get("annotation"), dict) else (x, None)
             for x in items if isinstance(x, dict)]
    layers = []
    for li, (ann, record) in enumerate(pairs, 1):
        features, not_drawn = [], []
        for ei, e in enumerate(ann.get("elements", []), 1):
            t = e.get("type")
            fid = "histomicstk_" + (e["id"] if e.get("id") else f"{li}_{ei}")
            props = {}
            label = (e.get("label") or {}).get("value") or (e.get("text") if t == "text" else None)
            if label:
                props["name"] = label
            if e.get("group"):
                props["classification"] = {"name": e["group"]}
            center = e.get("center", [0, 0])[:2]
            rotation = e.get("rotation", 0)
            geom = None
            if t in ("point", "text") and "center" in e:
                geom = ("Point", center)
            elif t == "arrow" and len(e.get("points", [])) >= 2:
                props["type"] = "arrow"
                geom = ("LineString", [p[:2] for p in e["points"]][::-1])
            elif t == "circle" and e.get("radius", -1) > 0:
                r = e["radius"]
                geom = ("Polygon", [ellipse_ring(center[0], center[1], r, r)])
                props["radius"] = r
            elif t in ("rectangle", "rectanglegrid") and e.get("width", -1) > 0 and e.get("height", -1) > 0:
                w, h = e["width"], e["height"]
                x0, x1, y0, y1 = center[0] - w / 2, center[0] + w / 2, center[1] - h / 2, center[1] + h / 2
                geom = ("Polygon", [rotated([[x0, y0], [x1, y0], [x1, y1], [x0, y1], [x0, y0]], center[0], center[1],
                                            rotation)])
                if rotation == 0 and w == h and t == "rectangle":
                    props["shape"] = "square"
            elif t == "ellipse" and e.get("width", -1) > 0 and e.get("height", -1) > 0:
                ring = ellipse_ring(center[0], center[1], e["width"] / 2, e["height"] / 2)
                geom = ("Polygon", [rotated(ring, center[0], center[1], rotation)])
                if rotation == 0:
                    props["shape"] = "ellipse"
            elif t == "polyline" and e.get("points"):
                pts = [p[:2] for p in e["points"]]
                ring = closed(pts)
                if e.get("closed") and len(ring) >= 4:
                    rings = [ring]
                    for hole in e.get("holes", []):
                        hr = closed([p[:2] for p in hole])
                        if len(hr) >= 4:
                            rings.append(hr)
                        else:
                            warnings.append(f"a hole of {fid} has fewer than 3 points; skipped")
                    geom = ("Polygon", rings)
                else:
                    geom = ("Point", pts[0]) if len(pts) == 1 else ("LineString", pts)
            if geom is None:
                not_drawn.append(e)
                warnings.append(f"element {ei} ({t}) kept on the layer, not read")
                continue
            if isinstance(e.get("lineColor"), str):
                c = dsa_color(e["lineColor"])
                if c:
                    props["color"] = c[0]
                else:
                    warnings.append(f"{fid} has an unreadable lineColor")
            if isinstance(e.get("fillColor"), str):
                c = dsa_color(e["fillColor"])
                if c:
                    props["fillOpacity"] = c[1]
            if isinstance(e.get("lineWidth"), (int, float)) and e["lineWidth"] >= 0:
                props["strokeWidth"] = e["lineWidth"]
            props["histomicstk"] = {k: v for k, v in e.items() if k not in ("points", "holes")}
            features.append(feature(fid, geom[0], geom[1], props))
        extra = {}
        kept = {k: v for k, v in ann.items() if k not in ("name", "elements")}
        if kept:
            extra["annotation"] = kept
        if record is not None:
            kept = {k: v for k, v in record.items() if k != "annotation"}
            if kept:
                extra["record"] = kept
        if not_drawn:
            extra["elements"] = not_drawn
        layers.append(layer(f"histomicstk_{li}", ann.get("name") or f"Annotation {li}", "#000000", features,
                            {"histomicstk": extra} if extra else None))
    return document(dict(slide or {}), layers), warnings


# ---- BioImagene / VENTANA Image Viewer 3.x XML ----------------------------------

def child_attributes(element, skip=()):
    """An element's children but `skip`, as {tag: {attribute: value}}, same-tag merged."""
    out = {}
    for c in element:
        if c.tag not in skip:
            out.setdefault(c.tag, {}).update(c.attrib)
    return out


def read_bioimagene(path, slide):
    """formats.md, "BioImagene". Aperio's structure, region types by name."""
    root = ET.parse(path).getroot()
    warnings = []
    kept = {"attributes": dict(root.attrib)}
    children = child_attributes(root, ("Annotation", "GridMap"))
    if children:
        kept["children"] = children
    if root.find("GridMap") is not None:
        kept["GridMap"] = [m.get("Factor", "") for m in root.find("GridMap").findall("Mag")]
    layers = []
    for li, a in enumerate(root.findall("Annotation"), 1):
        features = []
        regions = a.find("Regions")
        for ri, r in enumerate(regions.findall("Region") if regions is not None else [], 1):
            fid = f"bioimagene_{li}_{ri}"
            vertices = [[float(v.get("X")), float(v.get("Y"))] for v in r.iter("Vertex")]
            if not vertices:
                warnings.append(f"region {fid} has no vertices; skipped")
                continue
            props = {}
            text = r.find("Text")
            if text is not None and text.get("Value"):
                props["name"] = text.get("Value")
            kind = r.get("Type")
            if kind == "rtRuler" and len(vertices) >= 2:
                props["type"] = "measure"
                geom = ("LineString", [vertices[0], vertices[-1]])
            elif kind in ("rtPolyline", "rtNegativePen") and len(vertices) >= 3:
                geom = ("Polygon", [closed(vertices)])
            else:
                warnings.append(f"region {fid} (Type {kind}) read by its vertices")
                geom = ("Point", vertices[0]) if len(vertices) == 1 else ("LineString", vertices) \
                    if len(vertices) == 2 else ("Polygon", [closed(vertices)])
            attrs = dict(r.attrib)
            if kind == "rtNegativePen":  # absorb_negatives looks for Aperio's flag
                attrs_for_rule = dict(attrs, NegativeROA="1")
            else:
                attrs_for_rule = attrs
            props["bioimagene"] = {"attributes": attrs_for_rule, "children": child_attributes(r, ("Vertices",))}
            features.append(feature(fid, geom[0], geom[1], props))
        features = absorb_negatives(features, "bioimagene")
        for f in features:  # the stand-in flag back off
            for target in [f["properties"]["bioimagene"]] + f["properties"]["bioimagene"].get("holes", []):
                if target["attributes"].get("Type") == "rtNegativePen":
                    target["attributes"].pop("NegativeROA", None)
        layers.append(layer(f"bioimagene_{li}", f"Layer {li}", colorref_to_hex(a.get("LineColor", "255")), features,
                            {"bioimagene": {"attributes": dict(a.attrib)}}))
    return document(dict(slide or {}), layers, {"bioimagene": kept}), warnings


# ---- Hamamatsu NDPA ---------------------------------------------------------------

SHAPE_ELEMENTS = {"pointlist", "x", "y", "x1", "y1", "x2", "y2", "radius"}


def read_ndpa(path, slide):
    need = ("width", "height", "mppX", "mppY", "offsetXnm", "offsetYnm")
    missing = [k for k in need if not slide or k not in slide]
    if missing:
        raise ValueError(f"NDPA needs the slide geometry; missing {', '.join(missing)}")
    w, h = slide["width"], slide["height"]
    nx, ny = slide["mppX"] * 1000, slide["mppY"] * 1000   # nm per px
    ox, oy = slide["offsetXnm"], slide["offsetYnm"]

    def px(xn, yn):
        return [(float(xn) - ox) / nx + w / 2, (float(yn) - oy) / ny + h / 2]

    root = ET.parse(path).getroot()
    warnings = []
    features = []
    for vs in root.findall("ndpviewstate"):
        vid = vs.get("id")
        fid = f"ndpa_{vid}"
        ann = vs.find("annotation")
        if ann is None:
            warnings.append(f"{fid} has no annotation; skipped")
            continue
        ndpa = {"attributes": dict(vs.attrib)}
        ndpa.update(scalar_children(vs, skip=("annotation",)))
        ndpa["annotation"] = {"attributes": dict(ann.attrib)}
        ndpa["annotation"].update(scalar_children(ann, skip=SHAPE_ELEMENTS))

        props = {}
        title = (vs.findtext("title") or "").strip()
        details = (vs.findtext("details") or "").strip()
        if title:
            props["name"] = title
        if details:
            props["description"] = details
        if ann.get("color"):
            props["color"] = hex_to_rgb(ann.get("color"))

        kind = ann.get("type")
        get = lambda tag: ann.findtext(tag)
        if kind == "freehand":
            points = [px(p.findtext("x"), p.findtext("y")) for p in ann.find("pointlist")]
            if get("closed") == "1" and len(points) >= 3:
                geom = ("Polygon", [closed(points)])
            else:
                geom = ("LineString", points)
        elif kind == "circle":
            cx, cy = px(get("x"), get("y"))
            r = float(get("radius"))
            rx, ry = r / nx, r / ny
            if abs(rx - ry) <= 1e-6 * max(rx, ry):
                props["radius"] = round(rx, DIGITS)
            else:   # round in nm, not quite in px when the pixels aren't square
                props["shape"] = "ellipse"
            geom = ("Polygon", [ellipse_ring(cx, cy, rx, ry)])
        elif kind in ("pointer", "linearmeasure"):
            props["type"] = "arrow" if kind == "pointer" else "measure"
            geom = ("LineString", [px(get("x1"), get("y1")), px(get("x2"), get("y2"))])
        elif kind == "pin":
            geom = ("Point", px(get("x"), get("y")))
        else:
            warnings.append(f"{fid} has unknown type {kind}; skipped")
            continue
        props["ndpa"] = ndpa
        features.append(feature(fid, geom[0], geom[1], props))

    return document(slide, [layer("ndpa", "NDP.view", "#ff0000", features)]), warnings


# ---- driver -------------------------------------------------------------------------

READERS = {"aperio": (".xml", read_aperio), "ndpa": (".ndpa", read_ndpa), "halo": (".annotations", read_halo),
           "asap": (".xml", read_asap), "histomicstk": (".json", read_histomicstk),
           "bioimagene": (".xml", read_bioimagene)}
SLIDE_EXTENSIONS = {"svs", "ndpi", "bif"}


def samples():
    slides = {Path(s["name"]).stem: s.get("geometry")
              for s in json.loads((CORPUS / "slides.json").read_text(encoding="utf-8"))["slides"]}
    for fmt, (ext, reader) in READERS.items():
        for path in sorted((CORPUS / "formats" / fmt).glob(f"*{ext}")):
            # The slide it's on; a slide that isn't public (not in slides.json) has no geometry.
            stem = next((s for s in slides if path.name.startswith(s + ".")), path.name.split(".")[0])
            case = path.name[len(stem) + 1:-len(ext)]
            if case and case not in SLIDE_EXTENSIONS and "." not in case:
                yield path, reader, slides.get(stem)


def main(argv):
    check = "--check" in argv
    failed = False
    for path, reader, geometry in samples():
        doc, warnings = reader(path, geometry)
        for w in warnings:
            print(f"  warning: {path.name}: {w}")
        text = json.dumps(doc, indent=2, ensure_ascii=False) + "\n"
        out = path.with_name(path.name[: -len(path.suffix)] + ".expected.json")
        rel = out.relative_to(CORPUS).as_posix()
        if check:
            same = out.exists() and json.loads(out.read_text(encoding="utf-8")) == json.loads(text)
            print(f"{'PASS' if same else 'FAIL'} {rel}")
            failed |= not same
        else:
            out.write_text(text, encoding="utf-8", newline="\n")
            n = sum(len(l["features"]["features"]) for l in doc["layers"])
            print(f"wrote {rel}: {len(doc['layers'])} layers, {n} features")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
