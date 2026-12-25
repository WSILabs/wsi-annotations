"""Reference reader: format samples -> canonical documents (model.md).

It makes the corpus's expected JSON, and spells out the mapping rules in
formats.md as code. It's a specification aid, not the library: plain stdlib
Python (and pydicom for DICOM, the independent check on the library's own DICOM
parser), no geometry library, no error recovery beyond what the rules say.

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
    """openscope's ring: 128 segments from east, clockwise on screen (y down),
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


def number(text):
    """A number in an XML or INI file, as the library reads it: a value with one comma and no
    point has the comma as its decimal point (1234,5), as an app may write in a locale that
    has one."""
    t = text.strip()
    if t.count(",") == 1 and "." not in t:
        t = t.replace(",", ".")
    return float(t)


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


def rgb_hex(rgb):
    """A color as the model writes it: "#rrggbb", lowercase."""
    return "#%02x%02x%02x" % tuple(int(round(c)) for c in rgb[:3])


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
                if f["properties"].get("unclosed"):  # drawn open: the hole's ring number
                    host["properties"].setdefault("unclosed", []).append(len(host["geometry"]["coordinates"]) - 1)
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
        if slide and abs(number(mpp) - slide["mppX"]) > 1e-6 * slide["mppX"]:
            warnings.append(f"MicronsPerPixel {mpp} differs from the slide's {slide['mppX']}")
        geometry.setdefault("mppX", number(mpp))
        geometry.setdefault("mppY", number(mpp))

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
            vertices = [[number(v.get("X")), number(v.get("Y"))] for v in r.find("Vertices")]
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
                if kind == "0" and vertices[0] != vertices[-1]:  # ImageScope draws it open
                    props["unclosed"] = [0]
                geom = ("Polygon", [closed(vertices)])
            for at in (region_attributes if region_attributes is not None else []):
                column = columns.get(at.get("Name"))
                if column == "Description" and at.get("Value"):  # ImageScope's own column
                    props["description"] = at.get("Value")
                elif column == "Class" and at.get("Value"):
                    props["classification"] = {"name": at.get("Value")}
                elif column == "Color" and len(at.get("Value") or "") == 7:
                    props["color"] = rgb_hex(hex_to_rgb(at.get("Value")))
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
            vertices = [[number(v.get("X")), number(v.get("Y"))] for v in r.find("Vertices")]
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
            elif kind == "Polygon" and len(closed(vertices)) >= 4:
                # An area, closed or not: HALO measures the closed polygon (formats.md), and
                # draws one whose last vertex isn't its first open.
                if vertices[0] != vertices[-1]:
                    props["unclosed"] = [0]
                geom = ("Polygon", [closed(vertices)])
            else:
                if kind != "Polygon":
                    warnings.append(f"region {fid} has unknown Type {kind}; read by its vertices")
                # Closed (last vertex the first) is an area; else a line (a 2-point Polygon too).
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
        cs = [(c.get("Order"), [number(c.get("X")), number(c.get("Y"))]) for c in a.iter("Coordinate")]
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
            props["color"] = rgb_hex(hex_to_rgb(a.get("Color") or ASAP_YELLOW))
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
                    props["color"] = rgb_hex(c[0])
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
    # Groups are the file's classes; a class a feature names is listed (model.md, "Classes"),
    # in the order features name them. HistomicsTK gives a group no color.
    groups = []
    for l in layers:
        for f in l["features"]["features"]:
            name = f["properties"].get("classification", {}).get("name")
            if name and name not in groups:
                groups.append(name)
    extra = {"classes": [{"name": g} for g in groups]} if groups else None
    return document(dict(slide or {}), layers, extra), warnings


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
            vertices = [[number(v.get("X")), number(v.get("Y"))] for v in r.iter("Vertex")]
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


# ---- DICOM Microscopy Bulk Simple Annotations ----------------------------------

# The elements the library's DICOM parser names (core/src/dicom.cpp); others are keyed "gggg,eeee".
DICOM_NAMED = [
    0x00080008, 0x00080020, 0x00080030, 0x00080050, 0x00080090, 0x00080119, 0x00081030, 0x00100030,
    0x00100040, 0x00181000, 0x00480006, 0x00480007,
    0x00080005, 0x00080016, 0x00080018, 0x00080023, 0x00080033, 0x00080060, 0x00080070, 0x00080100,
    0x00080102, 0x00080103, 0x00080104, 0x0008103E, 0x00081090, 0x00081115, 0x00081140, 0x0008114A,
    0x00081150, 0x00081155, 0x00081160, 0x00100010, 0x00100020, 0x00181020, 0x0020000D, 0x0020000E,
    0x00200010, 0x00200011, 0x00200013, 0x00240202, 0x00400512, 0x004008EA, 0x0040A043, 0x0040A180,
    0x00480301, 0x0062000D, 0x00660016, 0x00660022, 0x0066002F, 0x00660031, 0x00660032, 0x00660036,
    0x00660040, 0x00660121, 0x00660125, 0x00660132, 0x006A0001, 0x006A0002, 0x006A0003, 0x006A0005,
    0x006A0006, 0x006A0007, 0x006A0008, 0x006A0009, 0x006A000A, 0x006A000B, 0x006A000C, 0x006A000D,
    0x006A000E, 0x006A000F, 0x006A0010, 0x006A0011, 0x00700023, 0x00700080, 0x00700081, 0x00700084,
]
DICOM_STRING_VRS = {"AE", "AS", "CS", "DA", "DS", "DT", "IS", "LO", "LT", "PN", "SH", "ST", "TM", "UC", "UI", "UR",
                    "UT"}
DICOM_NUMBER_FORMATS = {"FL": "f", "OF": "f", "FD": "d", "OD": "d", "OL": "I", "UL": "I", "SL": "i", "OV": "Q",
                        "UV": "Q", "SV": "q", "OW": "H", "US": "H", "SS": "h"}
BULK_SIMPLE_ANNOTATIONS = "1.2.840.10008.5.1.4.1.1.91.1"


def dicom_key(tag):
    from pydicom.datadict import keyword_for_tag
    return keyword_for_tag(tag) if tag in DICOM_NAMED else f"{tag >> 16:04X},{tag & 0xFFFF:04X}"


def float32(x):
    """The shortest decimal that reads back as the same float32 (20.4, not 20.3999996)."""
    import struct
    if not math.isfinite(x):
        return x
    for p in range(6, 10):
        s = f"{x:.{p}g}"
        if struct.unpack("<f", struct.pack("<f", float(s)))[0] == x:
            return float(s)
    return x


def dicom_numbers(vr, raw):
    import struct
    f = DICOM_NUMBER_FORMATS[vr]
    n = len(raw) // struct.calcsize(f)
    values = list(struct.unpack(f"<{n}{f}", raw[:n * struct.calcsize(f)]))
    return [float32(v) for v in values] if f == "f" else values


def dicom_vr(tag, vr):
    """The VR as written; in implicit VR, the library's dictionary's (DICOM_NAMED) or UN."""
    from pydicom.datadict import dictionary_VR
    if vr:
        return vr
    return dictionary_VR(tag) if tag in DICOM_NAMED else "UN"


def dicom_value(ds, tag, utf8):
    """An element's value from its raw bytes: a sequence as a list of objects, a string as
    its text, numbers as a number or a list, anything else as base64."""
    import base64
    elem = ds.get_item(tag)
    vr = dicom_vr(tag, elem.VR)
    if vr == "SQ":
        return [dicom_json(item, utf8) for item in ds[tag].value]
    raw = elem.value or b""
    if not isinstance(raw, (bytes, bytearray)):  # pydicom converts Specific Character Set as it reads
        raw = "\\".join(raw) if isinstance(raw, (list, tuple)) or type(raw).__name__ == "MultiValue" else str(raw)
        raw = raw.encode("utf-8")
    if vr in DICOM_STRING_VRS:
        return raw.rstrip(b" \0").decode("utf-8" if utf8 else "latin-1", errors="replace")
    if vr in DICOM_NUMBER_FORMATS:
        v = [x if math.isfinite(x) else None for x in dicom_numbers(vr, raw)]  # JSON has no NaN
        return v[0] if len(v) == 1 else v
    return base64.b64encode(raw).decode("ascii")


def dicom_json(ds, utf8, skip=()):
    return {dicom_key(t): dicom_value(ds, t, utf8) for t in ds.keys() if t not in skip}


DICOM_BINARY_VRS = {"OB", "OD", "OF", "OL", "OV", "OW", "UN"}


def model_element(ds, tag, utf8):
    """An element in DICOM's JSON model (PS3.18 F.2), as the library keeps what it keeps whole
    (formats.md, "DICOM"): {"vr", "Value"}, person names as {"Alphabetic"}, IS and DS as
    numbers when they're JSON numbers, binary VRs (and any VR that's neither text nor numbers)
    as "InlineBinary"."""
    import base64
    elem = ds.get_item(tag)
    vr = dicom_vr(tag, elem.VR)
    out = {"vr": vr}
    if vr == "SQ":
        items = ds[tag].value
        if items:
            out["Value"] = [model_dataset(item, utf8) for item in items]
        return out
    raw = elem.value or b""
    if not isinstance(raw, (bytes, bytearray)):
        raw = "\\".join(raw) if isinstance(raw, (list, tuple)) or type(raw).__name__ == "MultiValue" else str(raw)
        raw = raw.encode("utf-8")
    if vr in DICOM_BINARY_VRS or (vr not in DICOM_STRING_VRS and vr not in DICOM_NUMBER_FORMATS):
        if raw:
            out["InlineBinary"] = base64.b64encode(raw).decode("ascii")
        return out
    if vr in DICOM_NUMBER_FORMATS:
        v = [x if math.isfinite(x) else None for x in dicom_numbers(vr, raw)]
        if v:
            out["Value"] = v
        return out
    text = raw.rstrip(b" \0").decode("utf-8" if utf8 else "latin-1", errors="replace")
    if not text:
        return out
    values = []
    for part in text.split("\\"):
        if vr not in ("LT", "ST", "UT"):
            part = part.lstrip(" ")
        if vr == "PN":
            values.append({"Alphabetic": part})
            continue
        if vr in ("IS", "DS") and part and set(part) <= set("+-.0123456789eE"):
            try:
                n = json.loads(part)
                if isinstance(n, (int, float)):
                    values.append(n)
                    continue
            except ValueError:
                pass
        values.append(part)
    out["Value"] = values
    return out


def model_dataset(ds, utf8):
    return {f"{t:08X}": model_element(ds, t, utf8) for t in ds.keys()}


def dicom_text(ds, tag, utf8):
    return dicom_value(ds, tag, utf8) if tag in ds else ""


def dicom_nums(ds, tag):
    if tag not in ds:
        return []
    e = ds.get_item(tag)
    return dicom_numbers(dicom_vr(tag, e.VR), e.value or b"")


def lab_to_rgb(lab):
    """DICOM's CIELab (16-bit L*a*b*, D50; PS3.3 C.10.7.1.1) to sRGB, with the coefficients
    DCMTK and highdicom use (linear Bradford D50 to D65, exact sRGB matrix), rounded."""
    l, a, b = lab[0] * 100 / 65535, lab[1] * 255 / 65535 - 128, lab[2] * 255 / 65535 - 128
    fy = (l + 16) / 116
    fx, fz = fy + a / 500, fy - b / 200
    inv = lambda t: t ** 3 if t > 6 / 29 else (116 * t - 16) / (24389 / 27)  # noqa: E731
    xyz = (0.3457 / 0.3585 * inv(fx), inv(fy), (1 - 0.3457 - 0.3585) / 0.3585 * inv(fz))
    bradford = [[0.955473421488075, -0.02309845494876471, 0.06325924320057072],
                [-0.0283697093338637, 1.0099953980813041, 0.021041441191917323],
                [0.012314014864481998, -0.020507649298898964, 1.330365926242124]]
    xyz = [sum(m * v for m, v in zip(row, xyz)) for row in bradford]
    srgb = [[12831 / 3959, -329 / 214, -1974 / 3959], [-851781 / 878810, 1648619 / 878810, 36519 / 878810],
            [705 / 12673, -2585 / 12673, 705 / 667]]
    out = []
    for row in srgb:
        c = sum(m * v for m, v in zip(row, xyz))
        c = 1.055 * c ** (1 / 2.4) - 0.055 if c > 0.0031308 else 12.92 * c
        out.append(min(255, max(0, math.floor(c * 255 + 0.5))))
    return "#%02x%02x%02x" % tuple(out)


def read_dicom(path, slide):
    """formats.md, "DICOM". A layer per annotation group, a feature per annotation."""
    import pydicom
    ds = pydicom.dcmread(path)
    warnings = []
    utf8 = "ISO_IR 192" in dicom_text(ds, 0x00080005, False)
    sop = dicom_text(ds, 0x00080016, utf8)
    if sop != BULK_SIMPLE_ANNOTATIONS:
        warnings.append(f"SOP class {sop} isn't Microscopy Bulk Simple Annotations; read as one")
    kept = {}
    for t in (0x00080005, 0x00080016, 0x00080018, 0x0020000D, 0x0020000E, 0x00080060, 0x00080070, 0x00081090,
              0x00181020, 0x0008103E, 0x00200011, 0x00200013, 0x00700080, 0x00700081, 0x00700084, 0x00080023,
              0x00080033, 0x006A0001, 0x00480301, 0x00400512, 0x00100010, 0x00100020, 0x00200010, 0x00081115,
              0x00081140):
        if t in ds:
            kept[dicom_key(t)] = dicom_value(ds, t, utf8)
    for t in ds.keys():
        if t >> 16 == 0x006A and t not in DICOM_NAMED:
            kept[dicom_key(t)] = dicom_value(ds, t, utf8)
    # The Specimen module and the series' Laterality, whole (formats.md, "DICOM").
    specimen = [t for t in (0x00200060, 0x00400512, 0x00400513, 0x00400515, 0x00400518, 0x0040051A, 0x00400520,
                            0x00400560) if t in ds]
    if specimen:
        kept["specimen"] = {f"{t:08X}": model_element(ds, t, utf8) for t in specimen}
    creator = dicom_text(ds, 0x00700084, utf8)

    def code_of(item, top=True):
        """model.md, "Codes": a code item as {scheme, value, meaning, schemeVersion?,
        equivalents?}, or None when it lacks a value, scheme or meaning."""
        value = (dicom_text(item, 0x00080100, utf8) or dicom_text(item, 0x00080119, utf8)
                 or dicom_text(item, 0x00080120, utf8))
        c = {"scheme": dicom_text(item, 0x00080102, utf8), "value": value,
             "meaning": dicom_text(item, 0x00080104, utf8)}
        if not all(c.values()):
            return None
        if dicom_text(item, 0x00080103, utf8):
            c["schemeVersion"] = dicom_text(item, 0x00080103, utf8)
        if top and 0x00080121 in item:
            eq = [q for q in (code_of(e, False) for e in item[0x00080121].value) if q]
            if eq:
                c["equivalents"] = eq
        return c

    def first_code(g, tag):
        items = g[tag].value if tag in g else []
        return code_of(items[0]) if items else None

    classes = []
    layers = []
    for gi, g in enumerate(ds[0x006A0002].value if 0x006A0002 in ds else [], 1):
        number = dicom_nums(g, 0x0040A180)
        lid = str(int(number[0]) if number else gi)
        label = dicom_text(g, 0x006A0005, utf8)
        lab = dicom_nums(g, 0x0062000D)
        extra = {"group": dicom_json(g, utf8, (0x00660016, 0x00660022, 0x00660040, 0x00660121, 0x006A0007,
                                               0x006A0009, 0x006A000A, 0x006A000B))}
        provenance = {}
        if creator:
            provenance["creator"] = creator
        gen = dicom_text(g, 0x006A0007, utf8).lower()
        if gen in ("manual", "automatic", "semiautomatic"):
            provenance["method"] = gen
        elif gen:
            warnings.append(f"group {lid} has generation type {gen}; left out")
        algo = g[0x006A0008].value if 0x006A0008 in g else []
        if algo and dicom_text(algo[0], 0x00660036, utf8):
            provenance["algorithm"] = {"name": dicom_text(algo[0], 0x00660036, utf8)}
            if dicom_text(algo[0], 0x00660031, utf8):
                provenance["algorithm"]["version"] = dicom_text(algo[0], 0x00660031, utf8)
        type_name = dicom_text(g[0x006A000A].value[0], 0x00080104, utf8) if g.get(0x006A000A) and g[0x006A000A].value else ""
        if type_name:
            k = {"name": type_name}
            for key, tag in (("category", 0x006A0009), ("code", 0x006A000A)):
                c = first_code(g, tag)
                if c:
                    k[key] = c
            mods = [q for q in (code_of(m) for m in (g[0x006A000B].value if 0x006A000B in g else [])) if q]
            if mods:
                k["modifiers"] = mods
            same = next((c for c in classes if c["name"] == type_name), None)
            if same is None:
                classes.append(k)
            elif same != k:
                warnings.append(f"group {lid}'s codes for {type_name} aren't the earlier group's")
        measures = g[0x00660121].value if 0x00660121 in g else []
        if 0x00660121 in g:
            extra["measurements"] = [dicom_json(m, utf8, (0x00660132,)) for m in measures]
        kind = dicom_type = dicom_text(g, 0x00700023, utf8)
        n = int(dicom_nums(g, 0x006A000C)[0]) if 0x006A000C in g else 0
        coords = dicom_nums(g, 0x00660016) if 0x00660016 in g else dicom_nums(g, 0x00660022)
        fixed = {"POINT": 1, "RECTANGLE": 4, "ELLIPSE": 4}.get(dicom_type, 0)
        spans = []
        if fixed:
            spans = [(i * fixed * 2, (i + 1) * fixed * 2) for i in range(n) if (i + 1) * fixed * 2 <= len(coords)]
        elif dicom_type in ("POLYLINE", "POLYGON"):
            idx = dicom_nums(g, 0x00660040)
            base = 0 if idx and idx[0] == 0 else 1
            for i in range(min(n, len(idx))):
                a = idx[i] - base
                b = idx[i + 1] - base if i + 1 < min(n, len(idx)) else len(coords)
                if a < 0 or b > len(coords) or a >= b or a % 2 or (b - a) % 2:
                    warnings.append(f"annotation {i + 1} of group {lid} has a bad point index")
                    spans.append((0, 0))
                else:
                    spans.append((a, b))
        else:
            warnings.append(f"group {lid} has graphic type {dicom_type}; skipped")

        measured = [{} for _ in spans]
        names = []
        for m in measures:
            concept = m[0x0040A043].value if 0x0040A043 in m else []
            name = (dicom_text(concept[0], 0x00080104, utf8) if concept else "") or "measurement"
            unique, k = name, 2
            while unique in names:
                unique, k = f"{name} ({k})", k + 1
            names.append(unique)
            values_seq = m[0x00660132].value if 0x00660132 in m else []
            if not values_seq:
                continue
            values = dicom_nums(values_seq[0], 0x00660125)
            which = dicom_nums(values_seq[0], 0x006A0011) if 0x006A0011 in values_seq[0] else None
            for i, v in enumerate(values):
                k = (which[i] - 1 if i < len(which) else -1) if which is not None else i
                if 0 <= k < len(measured) and math.isfinite(v):
                    measured[k][unique] = v

        type_seq = g[0x006A000A].value if 0x006A000A in g else []
        meaning = dicom_text(type_seq[0], 0x00080104, utf8) if type_seq else ""
        features = []
        for i, (a, b) in enumerate(spans):
            if a == b:
                continue
            pts = [[coords[k], coords[k + 1]] for k in range(a, b - 1, 2)]
            fid = f"dicom_{lid}_{i + 1}"
            if not all(math.isfinite(x) for p in pts for x in p):
                warnings.append(f"{fid} has a coordinate that isn't a number; skipped")
                continue
            props, hint = {}, None
            if kind == "POINT":
                geom = ("Point", pts[0])
            elif kind == "RECTANGLE":
                ring = closed(pts)
                geom = ("Polygon", [ring])
                xs, ys = [p[0] for p in ring], [p[1] for p in ring]
                w, h = max(xs) - min(xs), max(ys) - min(ys)
                size = max(w, h)
                tol = 1e-6 * size
                aligned = size > 0 and all(abs(p[0] - q[0]) <= tol or abs(p[1] - q[1]) <= tol
                                           for p, q in zip(pts, pts[1:] + pts[:1]))
                if aligned and abs(w - h) <= tol and min(w, h) > tol:
                    hint = "square"
            elif kind == "ELLIPSE":
                p0, p1, p2, p3 = pts
                cx, cy = (p0[0] + p1[0]) / 2, (p0[1] + p1[1]) / 2
                major = math.hypot(p1[0] - p0[0], p1[1] - p0[1]) / 2
                minor = math.hypot(p3[0] - p2[0], p3[1] - p2[1]) / 2
                tol = 1e-6 * max(major, minor)
                if abs(p1[1] - p0[1]) <= tol and abs(p3[0] - p2[0]) <= tol:
                    geom, hint = ("Polygon", [ellipse_ring(cx, cy, major, minor)]), "ellipse"
                elif abs(p1[0] - p0[0]) <= tol and abs(p3[1] - p2[1]) <= tol:
                    geom, hint = ("Polygon", [ellipse_ring(cx, cy, minor, major)]), "ellipse"
                else:
                    t = math.atan2(p1[1] - p0[1], p1[0] - p0[0])
                    ct, st = math.cos(t), math.sin(t)
                    geom = ("Polygon", [[[cx + x * ct - y * st, cy + x * st + y * ct]
                                         for x, y in ellipse_ring(0, 0, major, minor)]])
            elif kind == "POLYGON" and len(pts) >= 3:
                geom = ("Polygon", [closed(pts)])
            elif len(pts) >= 2:
                if kind == "POLYGON":
                    warnings.append(f"{fid} is a polygon of {len(pts)} points; read as a line")
                geom = ("LineString", pts)
            else:
                geom = ("Point", pts[0])
            def flat(c):
                return [c] if isinstance(c, (int, float)) else [x for y in c for x in flat(y)]
            if not all(math.isfinite(x) for x in flat(geom[1])):  # an ellipse of huge axes can overflow
                warnings.append(f"{fid} is too large to draw; skipped")
                continue
            if hint:
                props["shape"] = hint
            if meaning:
                props["classification"] = {"name": meaning}
            if measured[i]:
                props["dicom"] = {"measurements": measured[i]}
            features.append(feature(fid, geom[0], geom[1], props))
        layer_extra = {"provenance": provenance} if provenance else {}
        layer_extra["dicom"] = extra
        layers.append(layer(f"dicom_{lid}", label or f"Group {lid}",
                            lab_to_rgb(lab) if len(lab) == 3 else "#ffff00", features, layer_extra))
    doc_extra = {"classes": classes} if classes else {}
    doc_extra["dicom"] = kept
    return document(dict(slide or {}), layers, doc_extra), warnings


# ---- Plain and QuPath GeoJSON ---------------------------------------------------

def read_geojson(path, slide):
    """formats.md, "Plain GeoJSON" and "QuPath GeoJSON": a FeatureCollection in one layer named
    after the file, properties as they are but QuPath 0.3's spellings (object_type,
    classification.colorRGB), and the classes the features name. Ids a feature lacks are
    generated as <tool>_<n>, counting from 0 (the readers' reproducible ids, model.md).
    QuPath's metadata.ANNOTATION_DESCRIPTION becomes description, and its arrowhead on a line
    type "arrow" (">"; "<" with arrowhead "start", "<>" "both"), both moved out of metadata,
    only on QuPath's features (with objectType or object_type): other tools use "metadata" too.
    Plain GeoJSON's features with a "layer" string go to a layer of that name, in the order the
    names first appear, and lose the property; the rest stay in the file's layer, first, which
    goes when it's left empty. A repeated key keeps its last value (as Python's json does),
    which the readers report."""
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    if isinstance(data, list):  # QuPath's plain array of features
        items = data
    else:
        items = data["features"] if data.get("type") == "FeatureCollection" else [data]
    tools = {"Point": "point", "MultiPoint": "point", "LineString": "line", "MultiLineString": "line"}
    features, classes, seen = [], [], set()
    n = 0
    for item in items:
        g = item["geometry"]
        fid = item.get("id")
        if isinstance(fid, (int, float)) and not isinstance(fid, bool):
            fid = f"{fid:.17g}"  # model.md, "id": numeric ids as strings
        if not isinstance(fid, str) or not fid:
            fid = f"{tools.get(g['type'], 'polygon')}_{n}"
            n += 1
        props = dict(item.get("properties") or {})
        if "object_type" in props and "objectType" not in props and \
                str(props["object_type"]).lower() in ("annotation", "detection"):
            props["objectType"] = str(props.pop("object_type")).lower()
        if isinstance(props.get("color"), list):
            props["color"] = rgb_hex(props["color"])
        cls = props.get("classification")
        if isinstance(cls, dict) and cls.get("name"):
            # Its color only adds the class to the list (the first feature's with one); the
            # class list holds the one class color, so it isn't kept on the feature.
            cls = dict(cls)
            color = cls.pop("color", None)
            argb = cls.pop("colorRGB", None)
            if color is None and isinstance(argb, int):
                argb &= 0xFFFFFFFF
                color = [(argb >> 16) & 255, (argb >> 8) & 255, argb & 255]
            props["classification"] = cls
            if cls["name"] not in seen:
                seen.add(cls["name"])
                classes.append({"name": cls["name"]})
            entry = next(c for c in classes if c["name"] == cls["name"])
            if color is not None and "color" not in entry:
                entry["color"] = color.lower() if isinstance(color, str) else rgb_hex(color)  # "#rrggbb" or [r, g, b]
        meta = props.get("metadata")
        if isinstance(meta, dict) and ("objectType" in props or "object_type" in props):
            meta, moved = dict(meta), False
            if isinstance(meta.get("ANNOTATION_DESCRIPTION"), str) and "description" not in props:
                props["description"] = meta.pop("ANNOTATION_DESCRIPTION")
                moved = True
            head = meta.get("arrowhead")
            if head in (">", "<", "<>") and g["type"] == "LineString" and "type" not in props \
                    and "arrowhead" not in props:
                del meta["arrowhead"]
                props["type"] = "arrow"
                if head != ">":
                    props["arrowhead"] = "start" if head == "<" else "both"
                moved = True
            if moved and not meta:
                del props["metadata"]
            else:
                props["metadata"] = meta
        features.append(feature(fid, g["type"], g["coordinates"], props))
    extra = {"classes": classes} if classes else None
    named, kept = {}, []
    for f in features:
        name = f["properties"].get("layer")
        if isinstance(name, str) and name:
            del f["properties"]["layer"]
            named.setdefault(name, []).append(f)
        else:
            kept.append(f)
    layers = [layer("layer_0", Path(path).name, "#ff0000", kept, fill_opacity=0.3)] if kept or not named else []
    layers += [layer(f"layer_{i}", name, "#ff0000", fs, fill_opacity=0.3) for i, (name, fs) in enumerate(named.items(), 1)]
    return document(dict(slide or {}), layers, extra), []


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
        return [(number(xn) - ox) / nx + w / 2, (number(yn) - oy) / ny + h / 2]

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
            props["color"] = rgb_hex(hex_to_rgb(ann.get("color")))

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
            r = number(get("radius"))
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


# ---- 3DHISTECH SlideViewer (MRXS slide object layers) ------------------------------------

SV_FLAGS = "SlideObjectLayer_SlideFlag"
SV_BINARY = 'BinaryAnnotationLayer_UserName="Everyone"_type:{}"'
SV_TMA, SV_TMA_EXT = SV_BINARY.format("BinAnnotTmaMasterLayer"), SV_BINARY.format("BinAnnotTmaExtLayer")
SV_CATS, SV_MARKERS = SV_BINARY.format("BinAnnotMarkerCatLayer"), SV_BINARY.format("BinAnnotMarkerLayer")
SV_SHAPES = {"polygon_data", "MeasureingBookmark"}
SV_LABELS = {"SimpleBookmark", "SimpleBookmark2", "SlideFlag", "TMABookmark"}


def sv_guid(raw):
    import uuid
    return str(uuid.UUID(bytes_le=bytes(raw)))


def sv_fields(b, o, types):
    """A binary record's tagged fields from offset o to the 0 that ends them: a tag byte, then
    a value of the tag's type: i int32, b byte, g GUID, r rectangle (4 int32), c color (RGBA
    bytes), s an int32 byte count and Latin-1 text, w the same in UTF-16LE."""
    import struct
    out = {}
    while b[o] != 0:
        tag, o = b[o], o + 1
        kind = types[tag]
        if kind == "i":
            out[tag], o = struct.unpack_from("<i", b, o)[0], o + 4
        elif kind == "b":
            out[tag], o = b[o], o + 1
        elif kind == "g":
            out[tag], o = sv_guid(b[o:o + 16]), o + 16
        elif kind == "r":
            out[tag], o = list(struct.unpack_from("<4i", b, o)), o + 16
        elif kind == "c":
            out[tag], o = b[o:o + 4], o + 4
        else:
            n = struct.unpack_from("<i", b, o)[0]
            text = b[o + 4:o + 4 + n].decode("utf-16-le" if kind == "w" else "latin-1")
            out[tag], o = text.rstrip("\0"), o + 4 + n
    if o != len(b) - 1:
        raise ValueError(f"binary record: {len(b) - 1 - o} bytes after its fields")
    return out


def sv_record(b, types):
    """A record of a BinaryAnnotationSeqDataStore: int32 length, bounding box (4 int32), GUID,
    version byte, tagged fields."""
    import struct
    if struct.unpack_from("<i", b, 0)[0] != len(b):
        raise ValueError("binary record: length doesn't match")
    return sv_guid(b[20:36]), sv_fields(b, 37, types)


def sv_created(text):
    """descriptor CreationDate, "dd/mm/yyyy hh:mm:ss" in UTC, as the model's created."""
    d, t = text.split(" ")
    day, month, year = d.split("/")
    return f"{year}-{month}-{day}T{t}.000Z"


def read_slideviewer(path, slide):
    """A slide's data folder (Slidedat.ini, Index.dat, DataNNNN.dat) as SlideViewer leaves it.
    Only the records Index.dat lists are current: the data files are append-only, so edited
    and deleted annotations are still in them."""
    import configparser
    import struct
    folder = Path(path)
    ini = configparser.ConfigParser(interpolation=None, strict=False)
    ini.optionxform = str
    ini.read_string((folder / "Slidedat.ini").read_text(encoding="utf-8-sig"))
    level0 = ini["LAYER_0_LEVEL_0_SECTION"]
    mpp_x, mpp_y = number(level0["MICROMETER_PER_PIXEL_X"]), number(level0["MICROMETER_PER_PIXEL_Y"])

    # Index.dat's non-hierarchical records come in Slidedat.ini's order of NONHIER_<n>_VAL_<v>.
    records = []
    hier = ini["HIERARCHICAL"]
    for n in range(int(hier["NONHIER_COUNT"])):
        name = hier[f"NONHIER_{n}_NAME"]
        records += [(name, hier[f"NONHIER_{n}_VAL_{v}"]) for v in range(int(hier[f"NONHIER_{n}_COUNT"]))]
    index = (folder / "Index.dat").read_bytes()
    i32 = lambda o: struct.unpack_from("<i", index, o)[0]
    root = i32(5 + len(ini["GENERAL"]["SLIDE_ID"]) + 4)
    files = {}

    def entries(layer_name, value="BinaryAnnotationSeqDataStore"):
        """The blobs one record lists, by image index: pages of (count, next page), each entry
        five int32s (image index, 0, offset, length, file number)."""
        if (layer_name, value) not in records:
            return []
        p = i32(root + 4 * records.index((layer_name, value)))
        out = []
        if p <= 0:
            return out
        page = i32(p + 4)
        while page:
            count, following = i32(page), i32(page + 4)
            for j in range(count):
                _, _, offset, length, fileno = struct.unpack_from("<5i", index, page + 8 + 20 * j)
                if fileno not in files:
                    files[fileno] = (folder / ini["DATAFILE"][f"FILE_{fileno}"]).read_bytes()
                out.append(files[fileno][offset:offset + length])
            page = following
        return out

    warnings = []
    layers = []

    # Annotations: XML, one <data> per object; entry 0 is the header describing the attributes.
    features = []
    for blob in entries("Slide object layer", SV_FLAGS)[1:]:
        data = ET.fromstring(blob.decode("utf-8"))
        flag_data = data.find("slide_flag_data")
        flag = flag_data.find("slide_flag")
        sv = {"descriptor": dict(data.find("object_privilege/descriptor").attrib),
              "accessors": [dict(a.attrib) for a in data.findall("object_privilege/accessors/accessor")],
              "slide_flag": {k: v for k, v in flag.attrib.items() if k[:2] not in ("br", "ap")}}
        props = {}
        label = next((c for c in flag_data if c.tag in SV_LABELS), None)
        if label is not None:
            if label.get("Caption"):
                props["name"] = label.get("Caption")
            if label.get("Desc"):
                props["description"] = label.get("Desc")
            sv[label.tag] = {k: v for k, v in label.attrib.items() if k not in ("Caption", "Desc")}
        props["color"] = colorref_to_hex(flag.get("LineColor"))
        created = sv["descriptor"].get("CreationDate")
        if created:
            props["created"] = sv_created(created)
        fid = flag.get("ObjectGUID").strip("{}").lower()

        shape = next((c for c in flag_data if c.tag in SV_SHAPES), None)
        if shape is not None:
            sv[shape.tag] = {k: v for k, v in shape.attrib.items()}
            points = [[number(p.get("polypointX")), number(p.get("polypointY"))]
                      for p in shape.iter("polygon_point")]
            if shape.tag == "MeasureingBookmark":
                props["type"] = "measure"
                geom = ("LineString", points)
            elif len(points) >= 4 and points[0] == points[-1]:
                geom = ("Polygon", [points])
                ring = points
                if not sum(x1 * y2 - x2 * y1 for (x1, y1), (x2, y2) in zip(ring, ring[1:])):
                    warnings.append(f"{fid} ({props.get('name', '')}) has no area")
            else:
                geom = ("LineString", points)
        elif label is not None and label.tag == "SlideFlag":
            geom = ("Point", [number(flag.get("apX")), number(flag.get("apY"))])
        else:
            warnings.append(f"{fid} has no shape; skipped")
            continue
        props["slideviewer"] = sv
        features.append(feature(fid, geom[0], geom[1], props))
    if features:
        layers.append(layer("slideviewer", "Annotations", "#0000ff", features))

    # TMA cores: a master record (center, sizes in µm, color) and an extension (name), by GUID.
    names = {}
    for b in entries(SV_TMA_EXT):
        if b[0] != 1 or struct.unpack_from("<i", b, 2)[0] != len(b):
            raise ValueError("TMA extension record: bad framing")
        names[sv_guid(b[6:22])] = sv_fields(b, 22, {6: "s", 7: "s"})
    features = []
    for b in entries(SV_TMA):
        guid, f = sv_record(b, {1: "g", 2: "r", 3: "i", 4: "i", 5: "c"})
        ext = names.get(f.get(1, guid), {})
        cx, cy = f[2][0], f[2][1]
        r = f[3] / 2 / mpp_x
        props = {}
        if ext.get(6):
            props["name"] = ext[6]
        props["color"] = rgb_hex(f[5])
        props["radius"] = round(r, DIGITS)
        props["slideviewer"] = {"guid": guid, "diameterUm": f[3], "field4": f[4],
                                "alpha": f[5][3], "field7": ext.get(7, "")}
        if abs(mpp_x - mpp_y) > 1e-9:
            warnings.append(f"{guid}: pixels aren't square; the core is drawn round in x")
        features.append(feature(guid, "Polygon", [ellipse_ring(cx, cy, r, r)], props))
    if features:
        layers.append(layer("slideviewer_tma", "TMA cores", "#0000ff", features))

    # Markers: points in categories; the categories are the document's classes.
    classes = []
    categories = {}   # GUID -> name
    raw = []          # everything a category holds, kept on the markers layer
    for b in entries(SV_CATS):
        guid, f = sv_record(b, {1: "i", 2: "b", 3: "c", 4: "c", 5: "i", 6: "w"})
        categories[guid] = f[6]
        classes.append({"name": f[6], "color": rgb_hex(f[3])})
        raw.append({"guid": guid, "name": f[6], "field1": f[1], "field2": f[2], "color": rgb_hex(f[3]),
                    "alpha": f[3][3], "color2": rgb_hex(f[4]), "alpha2": f[4][3], "field5": f[5]})
    features = []
    for b in entries(SV_MARKERS):
        guid, f = sv_record(b, {1: "i", 2: "g"})
        x, y = struct.unpack_from("<2i", b, 4)
        props = {}
        if f.get(2) in categories:
            props["classification"] = {"name": categories[f[2]]}
        elif f.get(2):
            warnings.append(f"marker {guid} names category {f[2]}, which isn't listed")
        props["slideviewer"] = {"guid": guid, "category": f.get(2), "field1": f.get(1)}
        features.append(feature(guid, "Point", [float(x), float(y)], props))
    if features or classes:
        layers.append(layer("slideviewer_markers", "Markers", "#0000ff", features,
                            {"slideviewer": {"categories": raw}}))

    return document(slide, layers, {"classes": classes} if classes else None), warnings


def read_slidemaster_xml(path, slide):
    """SlideMaster's annotation export (<annotation_meta_data>): regions as closed polygons and
    TMA cores as circles, in level-0 px. It leaves out rulers, arrows, notes and markers,
    closes open polygons and reverses their point order."""
    root = ET.parse(path).getroot()
    dest = root.find("destination")
    warnings = []
    features = []
    for n, a in enumerate(dest.iter("annotation"), 1):
        bgr = a.get("color_bgr", "0000FF")
        props = {"name": a.get("name")} if a.get("name") else {}
        props["color"] = "#" + (bgr[4:6] + bgr[2:4] + bgr[0:2]).lower()
        kind = a.get("type")
        if kind == "polygon":
            points = [[number(p.get("x")), number(p.get("y"))] for p in a.iter("p")]
            geom = ("Polygon", [closed(points)])
        elif kind == "circle":
            r = number(a.get("r"))
            props["radius"] = r
            geom = ("Polygon", [ellipse_ring(number(a.get("x")), number(a.get("y")), r, r)])
        else:
            warnings.append(f"slidemaster_{n} has unknown type {kind}; skipped")
            continue
        features.append(feature(f"slidemaster_{n}", geom[0], geom[1], props))
    sv = {"source": {"zoom_level": root.find("source").get("zoom_level"),
                     **root.find("source/region_of_interest").attrib},
          "destination": {k: v for k, v in dest.attrib.items()} | dict(dest.find("region_of_interest").attrib)}
    return document(slide, [layer("slidemaster", "SlideMaster export", "#0000ff", features,
                                  {"slidemaster": sv})]), warnings


# ---- wsi-viewer -----------------------------------------------------------------------

def read_wsi_viewer(path, slide):
    """formats.md, "wsi-viewer": its files are canonical documents, read as they are. The
    samples are valid as written, so nothing is repaired; a document without a slide block
    gets the slide's, as every sample on a public slide does. The writer block is the
    reader's own (the comparison ignores wsiAnnotations)."""
    data = json.loads(Path(path).read_text(encoding="utf-8"))
    doc = {"wsiAnnotations": {"version": SPEC_VERSION}}
    if "slide" not in data and slide:
        doc["slide"] = {k: v for k, v in slide.items() if k != "source"}
    for k, v in data.items():
        if k != "wsiAnnotations":
            doc[k] = v
    return doc, []


# ---- driver -------------------------------------------------------------------------

READERS = [("aperio", ".xml", read_aperio), ("ndpa", ".ndpa", read_ndpa), ("halo", ".annotations", read_halo),
           ("asap", ".xml", read_asap), ("histomicstk", ".json", read_histomicstk),
           ("bioimagene", ".xml", read_bioimagene), ("dicom", ".dcm", read_dicom),
           ("geojson", ".geojson", read_geojson), ("qupath", ".geojson", read_geojson),
           ("wsi-viewer", ".json", read_wsi_viewer),
           # A SlideViewer sample is a folder: the files it writes into the slide's data folder.
           ("3dhistech", ".slideviewer", read_slideviewer),
           ("3dhistech", ".xml", read_slidemaster_xml)]
SLIDE_EXTENSIONS = {"svs", "ndpi", "bif", "mrxs"}


def samples():
    slides = {Path(s["name"]).stem: s.get("geometry")
              for s in json.loads((CORPUS / "slides.json").read_text(encoding="utf-8"))["slides"]}
    for fmt, ext, reader in READERS:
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
