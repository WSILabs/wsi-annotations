"""The read option groups_as_classes (formats.md, "Groups as classes"): Aperio and HALO layers
and ASAP groups as classes as well as layers."""
import json
from pathlib import Path

import pytest

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]
FORMATS = ROOT / "corpus" / "formats"
SAMPLES = [FORMATS / "aperio/CMU-1-Small-Region.one-of-each.xml", FORMATS / "halo/CMU-1-Small-Region.one-of-each.annotations",
           FORMATS / "asap/CMU-1-Small-Region.regrouped.xml"]


def read(path, **kw):
    return json.loads(wa.Document.read(path, reproducible_ids=True, **kw).to_json())


def classes_by_layer(doc):
    return {l["name"]: sorted({(f["properties"].get("classification") or {}).get("name") or "" for f in l["features"]["features"]})
            for l in doc["layers"] if l["features"]["features"]}


@pytest.mark.parametrize("path", SAMPLES, ids=lambda p: p.parent.name)
def test_the_layers_and_geometry_are_as_without_the_option(path):
    plain, grouped = read(path), read(path, groups_as_classes=True)
    assert "classes" not in plain or not plain["classes"]
    strip = lambda d: [(l["id"], l["name"], l["color"], [(f["id"], f["geometry"]) for f in l["features"]["features"]])
                       for l in d["layers"]]
    assert strip(grouped) == strip(plain)


def test_aperio_named_layers_are_classes_and_unnamed_ones_arent():
    doc = read(SAMPLES[0], groups_as_classes=True)
    assert doc["classes"] == [{"name": "Report Image"}]  # no color: its features keep their layer's
    by_layer = classes_by_layer(doc)
    assert by_layer["Report Image"] == ["Report Image"]
    assert by_layer["Layer 1"] == [""]  # Name="" in the file: read as "Layer 1", no class


def test_asap_groups_are_classes_but_ungrouped_isnt():
    doc = read(SAMPLES[2], groups_as_classes=True)
    assert [c["name"] for c in doc["classes"]] == ["Annotation Group 0", "pink group", "Annotation Group 2",
                                                    "spline group", "polygon group"]
    assert all("color" not in c for c in doc["classes"])
    by_layer = classes_by_layer(doc)
    assert by_layer["pink group"] == ["pink group"]
    assert by_layer["Ungrouped"] == [""]


def test_halo_layers_are_classes():
    doc = read(SAMPLES[1], groups_as_classes=True)
    assert "green polys" in [c["name"] for c in doc["classes"]]
    assert classes_by_layer(doc)["green polys"] == ["green polys"]


def aperio(layers):
    """Aperio XML with one region per layer: (layer name, the region's Class or None)."""
    out = ['<Annotations MicronsPerPixel="0.5">']
    for i, (name, cls) in enumerate(layers, 1):
        header = '<RegionAttributeHeaders><AttributeHeader Id="1" Name="Class"/></RegionAttributeHeaders>' if cls else ""
        attrs = f'<Attributes><Attribute Name="1" Id="0" Value="{cls}"/></Attributes>' if cls else ""
        out.append(f'<Annotation Id="{i}" Name="{name}" LineColor="{255 * i}"><Regions>{header}'
                   f'<Region Id="1" Type="0">{attrs}<Vertices><Vertex X="0" Y="0"/><Vertex X="10" Y="0"/>'
                   f'<Vertex X="10" Y="10"/></Vertices></Region></Regions></Annotation>')
    return "".join(out) + "</Annotations>"


def test_a_feature_keeps_its_own_class_and_layers_of_one_name_are_one_class():
    doc = json.loads(wa.Document.from_data(aperio([("Tumor", None), ("Tumor", None), ("Region set 2", "Stroma")]),
                                           groups_as_classes=True).to_json())
    assert [c["name"] for c in doc["classes"]] == ["Tumor", "Region set 2"]
    got = [f["properties"]["classification"]["name"] for l in doc["layers"] for f in l["features"]["features"]]
    assert got == ["Tumor", "Tumor", "Stroma"]  # a region's Class column wins over its layer


def test_written_back_asap_is_the_same_and_aperio_gains_its_class_column():
    for path, fmt in [(SAMPLES[2], "asap"), (SAMPLES[0], "aperio")]:
        plain, _ = wa.Document.read(path).to_format(fmt)
        grouped, drops = wa.Document.read(path, groups_as_classes=True).to_format(fmt)
        assert any(d["what"] == "classes" for d in drops)
        if fmt == "asap":
            assert grouped == plain
        else:
            added = set(grouped.splitlines()) - set(plain.splitlines())
            assert all('"Class"' in l or 'Value="Report Image"' in l for l in added) and added


def test_other_formats_ignore_it():
    for path in [FORMATS / "histomicstk/CMU-1-Small-Region.every-element.json", FORMATS / "dicom/sm_image.every-graphic-type.dcm"]:
        assert read(path, groups_as_classes=True) == read(path)
