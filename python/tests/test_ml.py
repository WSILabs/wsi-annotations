"""COCO and mask export (formats.md, "COCO and masks"), checked against a plain point-in-polygon
fill written here: the mask's pixels, the PNG's, and COCO's polygons (holes joined by cuts)
filled the same way."""
import json
import struct
import zlib
from pathlib import Path

import pytest

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]
APERIO = ROOT / "corpus/formats/aperio/CMU-1-Small-Region.one-of-each.xml"
SLIDE = wa.Slide(width=2220, height=2967, mpp_x=0.499, mpp_y=0.499)
DS = 8


def doc():
    return wa.Document.read(APERIO, slide=SLIDE)


def holes_doc():
    """A polygon with two holes (one touching nothing, one near the edge), a two-part
    MultiPolygon with a hole, and a bow tie, on a 400 x 300 slide."""
    def ring(x0, y0, x1, y1):
        return [[x0, y0], [x1, y0], [x1, y1], [x0, y1], [x0, y0]]
    circle = [[200 + 60 * __import__("math").cos(k / 20), 150 + 60 * __import__("math").sin(k / 20)]
              for k in range(126)]
    circle.append(circle[0])
    feats = [
        {"type": "Feature", "id": "two-holes", "properties": {"classification": {"name": "tumor"}},
         "geometry": {"type": "Polygon", "coordinates": [ring(10, 10, 150, 120), ring(30, 30, 60, 60),
                                                         ring(100, 20, 140, 110)]}},
        {"type": "Feature", "id": "parts", "properties": {"classification": {"name": "stroma"}},
         "geometry": {"type": "MultiPolygon", "coordinates": [[circle[::-1], ring(180, 130, 220, 170)],
                                                              [ring(300, 200, 390, 290)]]}},
        {"type": "Feature", "id": "bow-tie", "properties": {},
         "geometry": {"type": "Polygon", "coordinates": [[[20, 200], [120, 290], [120, 200], [20, 290], [20, 200]]]}},
    ]
    return wa.Document.from_json(json.dumps({
        "wsiAnnotations": {"version": "1.0"}, "slide": {"width": 400, "height": 300},
        "layers": [{"id": "l", "name": "L", "features": {"type": "FeatureCollection", "features": feats}}]}))


def features(d):
    for layer in json.loads(d.to_json())["layers"]:
        for f in layer["features"]["features"]:
            yield layer, f


def inside(x, y, rings, nonzero=False):
    """Whether (x, y) is inside the rings, by even-odd (or nonzero) crossing."""
    n = 0
    for ring in rings:
        for (ax, ay), (bx, by) in zip(ring, ring[1:] + ring[:1]):
            if (ay <= y) != (by <= y):
                cx = ax + (y - ay) * (bx - ax) / (by - ay)
                if cx > x:
                    n += 1 if by > ay else -1
                    if not nonzero:
                        n = n & 1 if n >= 0 else 1
    return n % 2 == 1 if not nonzero else n != 0


def fill(rings, width, height, scale, nonzero=False):
    """The pixels whose centers are inside, as a set of (x, y); rings in level-0 px."""
    pts = [[(x / scale, y / scale) for x, y in r] for r in rings]
    xs = [p[0] for r in pts for p in r]
    ys = [p[1] for r in pts for p in r]
    out = set()
    for j in range(max(0, int(min(ys)) - 1), min(height, int(max(ys)) + 2)):
        for i in range(max(0, int(min(xs)) - 1), min(width, int(max(xs)) + 2)):
            if inside(i + 0.5, j + 0.5, pts, nonzero):
                out.add((i, j))
    return out


def reference_mask(d, width, height):
    """Label by class, else layer name (every feature, so values don't depend on what's drawn);
    later on top; points and lines not drawn."""
    labels = [c["name"] for c in json.loads(d.to_json()).get("classes", [])]
    pixels = {}
    for layer, f in features(d):
        g = f["geometry"]
        name = (f.get("properties", {}).get("classification") or {}).get("name") or layer["name"]
        if name not in labels:
            labels.append(name)
        v = labels.index(name) + 1
        if g["type"] not in ("Polygon", "MultiPolygon"):
            continue
        for poly in ([g["coordinates"]] if g["type"] == "Polygon" else g["coordinates"]):
            for p in fill([[tuple(q) for q in r[:-1]] for r in poly], width, height, DS):
                pixels[p] = v
    return labels, pixels


def test_mask_matches_a_plain_fill():
    d = doc()
    m = d.to_mask(downsample=DS)
    assert (m.width, m.height) == (278, 371)
    labels, pixels = reference_mask(d, m.width, m.height)
    assert m.labels == labels
    got = {(x, y): m[x, y] for y in range(m.height) for x in range(m.width) if m[x, y]}
    assert got == pixels
    assert {d["what"] for d in m.drops} == {"line", "point"}


def test_png_holds_the_mask(tmp_path):
    d = doc()
    m = d.to_mask(downsample=DS)
    info = d.write_mask(tmp_path / "m.png", downsample=DS)
    assert info.labels == m.labels and info.data == b""
    png = (tmp_path / "m.png").read_bytes()
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    at, idat, header = 8, b"", None
    while at < len(png):
        n, kind = struct.unpack(">I4s", png[at:at + 8])
        body = png[at + 8:at + 8 + n]
        assert struct.unpack(">I", png[at + 8 + n:at + 12 + n])[0] == zlib.crc32(kind + body)
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        at += 12 + n
    assert header == (m.width, m.height, 8, 0, 0, 0, 0)
    raw = zlib.decompress(idat)
    prev, rows = bytes(m.width), []
    for y in range(m.height):
        line = raw[y * (m.width + 1):(y + 1) * (m.width + 1)]
        assert line[0] == 2
        row = bytes((a + b) & 255 for a, b in zip(line[1:], prev))
        rows.append(row)
        prev = row
    assert b"".join(rows) == m.data


def test_sixteen_bit_png(tmp_path):
    # Over 255 labels: an instance mask of 300 squares.
    feats = [{"type": "Feature", "id": f"s{i}", "properties": {}, "geometry": {"type": "Polygon", "coordinates": [
        [[i * 3, 0], [i * 3 + 2, 0], [i * 3 + 2, 2], [i * 3, 2], [i * 3, 0]]]}} for i in range(300)]
    d = wa.Document.from_json(json.dumps({"type": "FeatureCollection", "features": feats}))
    m = d.to_mask(label_by="feature")
    assert m.bytes_per_pixel == 2 and len(m.labels) == 300
    assert m[3 * 299, 0] == 300
    d.write_mask(tmp_path / "m.png", label_by="feature")
    png = (tmp_path / "m.png").read_bytes()
    assert png[24] == 16
    np = pytest.importorskip("numpy")
    a = m.to_numpy()
    assert a.dtype == np.uint16 and a.shape == (m.height, m.width) and a[1, 3 * 299 + 1] == 300


@pytest.mark.parametrize("which", ["aperio", "holes"])
def test_coco_polygons_fill_like_the_features(which):
    d, ds, size = (doc(), DS, (278, 371)) if which == "aperio" else (holes_doc(), 1, (400, 300))
    text, drops = d.to_coco(downsample=ds)
    coco = json.loads(text)
    assert [i["file_name"] for i in coco["images"]] == ["slide.png"]
    assert (coco["images"][0]["width"], coco["images"][0]["height"]) == size
    names = {c["id"]: c["name"] for c in coco["categories"]}
    labels, _ = reference_mask(d, *size)
    assert list(names.values()) == labels
    byid = {f["id"]: (layer, f) for layer, f in features(d)}
    # Every area feature on the slide (one in the Aperio sample lies wholly above it).
    areas = [f for _, f in byid.values() if f["geometry"]["type"] in ("Polygon", "MultiPolygon")
             and wa.bounds(f["geometry"])[3] > 0]
    assert len(areas) == (6 if which == "aperio" else 3)
    assert sorted(a["feature_id"] for a in coco["annotations"]) == sorted(f["id"] for f in areas)
    holes = 0
    for a in coco["annotations"]:
        layer, f = byid[a["feature_id"]]
        g = f["geometry"]
        polys = [g["coordinates"]] if g["type"] == "Polygon" else g["coordinates"]
        holes += sum(len(p) - 1 for p in polys)
        want = set()
        for poly in polys:
            want |= fill([[tuple(q) for q in r[:-1]] for r in poly], *size, ds)
        assert a["area"] == pytest.approx(len(want), rel=0.03, abs=30)  # pixels vs the exact area: edges
        for nonzero in (False, True):
            got = set()
            for flat in a["segmentation"]:
                ring = [(flat[k] * ds, flat[k + 1] * ds) for k in range(0, len(flat), 2)]
                got |= fill([ring], *size, ds, nonzero)
            # Coordinates are rounded to 0.01 output px: a pixel center that close to an edge may flip.
            assert len(got ^ want) <= max(2, len(want) // 500), (a["feature_id"], nonzero)
        x, y, w, h = a["bbox"]
        assert w > 0 and h > 0 and a["area"] > 0
    if which == "holes":
        assert holes == 3
        assert not drops
    else:
        assert {d["what"] for d in drops} == {"line", "point"}


def test_pycocotools_reads_it_and_fills_the_holes():
    """pycocotools (COCO's own API) loads the file, and its masks of our polygons match the
    features: holes empty, parts all there."""
    coco_api = pytest.importorskip("pycocotools.coco")
    np = pytest.importorskip("numpy")
    d = holes_doc()
    data = json.loads(d.to_coco()[0])
    api = coco_api.COCO()
    api.dataset = data
    api.createIndex()
    byid = {f["id"]: f for _, f in features(d)}
    for ann in api.loadAnns(api.getAnnIds()):
        got = api.annToMask(ann).astype(bool)
        g = byid[ann["feature_id"]]["geometry"]
        want = np.zeros_like(got)
        for poly in ([g["coordinates"]] if g["type"] == "Polygon" else g["coordinates"]):
            for x, y in fill([[tuple(q) for q in r[:-1]] for r in poly], 400, 300, 1):
                want[y, x] = True
        # pycocotools draws edges a little differently: compare insides, not outlines.
        assert (got ^ want).sum() <= 0.05 * want.sum(), ann["feature_id"]
        assert got.sum() == pytest.approx(ann["area"], rel=0.05)
    # The holes in particular: their insides are empty.
    m = api.annToMask(api.loadAnns(api.getAnnIds())[0])
    assert m[45, 45] == 0 and m[65, 120] == 0 and m[15, 15] == 1


def test_coco_tiles():
    d = doc()
    text, _ = d.to_coco(tile_size=512, tile_overlap=64, image_name="cmu.jpg")
    coco = json.loads(text)
    for img in coco["images"]:
        assert img["width"] == img["height"] == 512
        assert img["file_name"] == f"cmu_{int(img['x'])}_{int(img['y'])}.jpg"
        assert (img["x"] / 448).is_integer() and (img["y"] / 448).is_integer()
    ids = {i["id"] for i in coco["images"]}
    for a in coco["annotations"]:
        assert a["image_id"] in ids
        x, y, w, h = a["bbox"]
        assert -0.01 <= x and x + w <= 512.01 and -0.01 <= y and y + h <= 512.01
    whole, _ = d.to_coco()
    total = {}
    for a in json.loads(whole)["annotations"]:
        total[a["feature_id"]] = a["area"]
    # Without overlap, a feature's pieces add up to the whole.
    pieces = {}
    for a in json.loads(d.to_coco(tile_size=500)[0])["annotations"]:
        pieces[a["feature_id"]] = pieces.get(a["feature_id"], 0) + a["area"]
    assert pieces.keys() == total.keys()
    for k in total:
        assert pieces[k] == pytest.approx(total[k], rel=1e-4, abs=0.1)


def test_fixed_labels_and_bad_options():
    d = doc()
    m = d.to_mask(downsample=DS, labels=["nothing"])
    assert m.labels == ["nothing"] and not any(m.data)
    assert {x["what"] for x in m.drops} >= {"unlabeled"}
    with pytest.raises(wa.WsiAnnotationsError):
        d.to_coco(label_by="feature")
    with pytest.raises(wa.WsiAnnotationsError):
        d.to_mask(downsample=0)
    with pytest.raises(wa.WsiAnnotationsError):
        d.to_coco(tile_size=100, tile_overlap=100)
