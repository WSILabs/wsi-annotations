"""The DICOM writer (formats.md, DICOM "Writing"): what it writes reads back the same, joins the
slide it's given, and refuses a slide it can't put annotations on."""
import io
import json
import math
from pathlib import Path

import pytest

import wsiannotations as wa

pydicom = pytest.importorskip("pydicom")

ROOT = Path(__file__).resolve().parents[2]
SAMPLES = sorted((ROOT / "corpus/formats/dicom").glob("*.dcm"))
APERIO = ROOT / "corpus/formats/aperio/CMU-1-Small-Region.one-of-each.xml"
WSI_CLASS = "1.2.840.10008.5.1.4.1.1.77.1.6"


def close(a, b):
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return math.isclose(a, b, rel_tol=1e-6, abs_tol=1e-6)
    if isinstance(a, list) and isinstance(b, list):
        return len(a) == len(b) and all(close(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return a.keys() == b.keys() and all(close(a[k], b[k]) for k in a)
    return a == b


def features(doc):
    return [f for layer in json.loads(doc.to_json())["layers"] for f in layer["features"]["features"]]


def code(value, scheme, meaning):
    from pydicom.dataset import Dataset
    c = Dataset()
    c.CodeValue, c.CodingSchemeDesignator, c.CodeMeaning = value, scheme, meaning
    return c


def slide_header(columns=2220, rows=2967, sop_class=WSI_CLASS, image_type=("ORIGINAL", "PRIMARY", "VOLUME", "NONE")):
    """A whole-slide image's header, no pixel data: what the writer reads of a slide. Its
    specimen is a colon sample, described in Latin-1."""
    from pydicom.dataset import Dataset, FileMetaDataset
    from pydicom.uid import ExplicitVRLittleEndian
    ds = Dataset()
    ds.SpecificCharacterSet = "ISO_IR 100"
    ds.ContainerIdentifier = "S1-A1"
    ds.IssuerOfTheContainerIdentifierSequence = []
    ds.ContainerTypeCodeSequence = [code("433466003", "SCT", "Microscope slide")]
    specimen = Dataset()
    specimen.SpecimenIdentifier = "S1-A"
    specimen.SpecimenUID = "1.2.826.0.1.3680043.10.1385.7.4"
    specimen.IssuerOfTheSpecimenIdentifierSequence = []
    specimen.SpecimenPreparationSequence = []
    specimen.SpecimenShortDescription = "Côlon, résection"
    specimen.PrimaryAnatomicStructureSequence = [code("71854001", "SCT", "Colon")]
    ds.SpecimenDescriptionSequence = [specimen]
    ds.SOPClassUID = sop_class
    ds.SOPInstanceUID = "1.2.826.0.1.3680043.10.1385.7.1"
    ds.ImageType = list(image_type)
    ds.StudyInstanceUID = "1.2.826.0.1.3680043.10.1385.7.2"
    ds.SeriesInstanceUID = "1.2.826.0.1.3680043.10.1385.7.3"
    ds.StudyDate, ds.StudyTime, ds.StudyID, ds.AccessionNumber = "20261201", "120000", "S1", "A1"
    ds.PatientName, ds.PatientID, ds.PatientBirthDate, ds.PatientSex = "Synthetic^Slide", "P1", "", "O"
    ds.TotalPixelMatrixColumns, ds.TotalPixelMatrixRows = columns, rows
    ds.Modality = "SM"
    meta = FileMetaDataset()
    meta.MediaStorageSOPClassUID = sop_class
    meta.MediaStorageSOPInstanceUID = ds.SOPInstanceUID
    meta.TransferSyntaxUID = ExplicitVRLittleEndian
    ds.file_meta = meta
    ds.preamble = b"\0" * 128
    out = io.BytesIO()
    ds.save_as(out, enforce_file_format=True)
    return out.getvalue()


@pytest.mark.parametrize("path", SAMPLES, ids=lambda p: p.name)
def test_a_dicom_sample_written_back_reads_the_same(path):
    doc = wa.Document.read(path)
    data, drops = doc.to_dicom()  # its own identity, kept by the reader
    assert drops == []
    back = wa.Document.from_data(data, name="back.dcm")
    a, b = features(doc), features(back)
    assert len(a) == len(b)
    for x, y in zip(a, b):
        assert close(x["geometry"], y["geometry"]), x["id"]
        assert close(x["properties"], y["properties"]), x["id"]
    ds = pydicom.dcmread(io.BytesIO(data))
    source = pydicom.dcmread(path)
    assert ds.Modality == "ANN" and ds.StudyInstanceUID == source.StudyInstanceUID
    # The specimen comes back as it was (kept whole by the reader, formats.md "DICOM").
    for k in ("ContainerIdentifier", "IssuerOfTheContainerIdentifierSequence", "ContainerTypeCodeSequence",
              "SpecimenDescriptionSequence"):
        assert (k in ds) == (k in source), k
        if k in source:
            assert ds[k].value == source[k].value, k
    hd = pytest.importorskip("highdicom")
    assert len(hd.ann.MicroscopyBulkSimpleAnnotations.from_dataset(ds).get_annotation_groups()) == len(
        json.loads(back.to_json())["layers"])


def test_aperio_written_on_a_slide_joins_its_study_and_refers_to_its_image():
    doc = wa.Document.read(APERIO, slide=wa.Slide(2220, 2967, 0.499, 0.499))
    data, drops = doc.to_dicom(slide_header())
    ds = pydicom.dcmread(io.BytesIO(data))
    assert ds.StudyInstanceUID == "1.2.826.0.1.3680043.10.1385.7.2"
    assert ds.PatientID == "P1" and str(ds.PatientName) == "Synthetic^Slide"
    assert ds.ReferencedImageSequence[0].ReferencedSOPInstanceUID == "1.2.826.0.1.3680043.10.1385.7.1"
    assert ds.ReferencedSeriesSequence[0].SeriesInstanceUID == "1.2.826.0.1.3680043.10.1385.7.3"
    assert ds.SeriesInstanceUID != ds.ReferencedSeriesSequence[0].SeriesInstanceUID  # a series of its own
    # The slide's specimen, copied, its Latin-1 text now UTF-8 like the rest of the file.
    assert ds.ContainerIdentifier == "S1-A1"
    assert ds.ContainerTypeCodeSequence[0].CodeMeaning == "Microscope slide"
    specimen = ds.SpecimenDescriptionSequence[0]
    assert specimen.SpecimenUID == "1.2.826.0.1.3680043.10.1385.7.4"
    assert specimen.SpecimenShortDescription == "Côlon, résection"
    assert specimen.PrimaryAnatomicStructureSequence[0].CodeMeaning == "Colon"
    # Its local codes' scheme is named (PS3.3 C.12.1.1.4).
    assert [s.CodingSchemeDesignator for s in ds.CodingSchemeIdentificationSequence] == ["99WSIANN"]
    # Annotation Applies to All Z Planes is only for 3D coordinates (PS3.3 C.37.1.2).
    assert ds.AnnotationCoordinateType == "2D"
    assert all("AnnotationAppliesToAllZPlanes" not in g for g in ds.AnnotationGroupSequence)
    what = {d["what"] for d in drops}
    assert {"names", "type", "negative"} <= what  # region text, arrows and rulers, a negative region
    back = wa.Document.from_data(data, name="back.dcm")
    # Every feature part comes back, outer rings for polygons.
    parts = sum(len(f["geometry"]["coordinates"]) if f["geometry"]["type"].startswith("Multi") else 1
                for f in features(doc))
    assert len(features(back)) == parts
    hd = pytest.importorskip("highdicom")
    hd.ann.MicroscopyBulkSimpleAnnotations.from_dataset(ds)


def test_a_document_not_from_dicom_needs_the_slide():
    doc = wa.Document.read(APERIO)
    with pytest.raises(wa.WsiAnnotationsError, match="slide"):
        doc.to_dicom()


@pytest.mark.parametrize("header, why", [
    (dict(columns=1110, rows=1483), "full-resolution"),
    (dict(image_type=("DERIVED", "PRIMARY", "LABEL", "NONE")), "volume image"),
    (dict(sop_class="1.2.840.10008.5.1.4.1.1.7"), "whole-slide"),
])
def test_a_slide_it_cant_annotate_is_refused(header, why):
    doc = wa.Document.read(APERIO, slide=wa.Slide(2220, 2967, 0.499, 0.499))
    with pytest.raises(wa.WsiAnnotationsError, match=why):
        doc.to_dicom(slide_header(**header))


def test_write_picks_dicom_from_the_name(tmp_path):
    doc = wa.Document.read(SAMPLES[0])
    out = tmp_path / "out.dcm"
    assert doc.write(out) == []
    assert wa.Document.read(out).format == "dicom"


@pytest.mark.parametrize("element, kept", [
    ({"vr": "LO", "Value": ["S1"]}, True),
    ({"vr": "US", "Value": [7]}, True),
    ({"vr": "US", "Value": [70000]}, False),  # out of range for US
    ({"vr": "US", "Value": [1.5]}, False),
    ({"vr": "XX", "Value": ["S1"]}, False),  # no such VR
    ({"vr": "OB", "Value": ["S1"]}, False),  # binary takes InlineBinary
    ({"vr": "LO"}, True),  # empty
])
def test_a_kept_specimen_is_written_only_when_its_in_dicoms_json_model(element, kept):
    doc = json.loads(wa.Document.read(SAMPLES[0]).to_json())
    doc["dicom"]["specimen"] = {"00400512": element}
    data, drops = wa.Document.from_data(json.dumps(doc).encode(), name="doc.json").to_dicom()
    ds = pydicom.dcmread(io.BytesIO(data))
    assert ("ContainerIdentifier" in ds) == kept
    assert any(d["what"] == "specimen" for d in drops) == (not kept)
