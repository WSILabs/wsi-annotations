"""Writes the synthetic DICOM bulk annotation samples in formats/dicom/ with pydicom:
every graphic type, in explicit VR (sm_image.every-graphic-type.dcm) and implicit VR
(sm_image.implicit-vr.dcm). Fixed UIDs, so the files are the same each time.

    python tools/make_dicom_samples.py

The slide is highdicom's sm_image.dcm, as for sm_image.highdicom-points.dcm. Group 4 has an
element (006A,0FF1) that no standard defines yet, standing in for Supplement 255's
(whose tags aren't assigned): readers keep it. The implicit VR file has only elements in
the library's DICOM dictionary (core/src/dicom.cpp), since implicit VR doesn't say what an
element is.
"""
import struct
from pathlib import Path

from pydicom.dataset import Dataset, FileMetaDataset
from pydicom.sequence import Sequence
from pydicom.uid import ExplicitVRLittleEndian, ImplicitVRLittleEndian

CORPUS = Path(__file__).resolve().parent.parent
OUT = CORPUS / "formats" / "dicom"
ROOT = "1.2.826.0.1.3680043.10.1385."  # a test UID root; these files are synthetic
SOP_CLASS = "1.2.840.10008.5.1.4.1.1.91.1"
SLIDE_IMAGE = "1.2.826.0.1.3680043.9.7433.3.12857516184849951143044513877282227"  # highdicom's sm_image.dcm


def code(value, scheme, meaning):
    c = Dataset()
    c.CodeValue, c.CodingSchemeDesignator, c.CodeMeaning = value, scheme, meaning
    return c


def doubles(values):
    return struct.pack(f"<{len(values)}d", *values)


def floats(values):
    return struct.pack(f"<{len(values)}f", *values)


def longs(values):
    return struct.pack(f"<{len(values)}I", *values)


def group(number, label, graphic, coords, *, index=None, lab=None, kind=("91723000", "SCT", "Anatomical structure"),
          double=False, measure=None, extra=()):
    g = Dataset()
    g.AnnotationGroupNumber = number
    if lab:
        g.RecommendedDisplayCIELabValue = list(lab)
    if double:
        g.add_new(0x00660022, "OD", doubles(coords))
    else:
        g.add_new(0x00660016, "OF", floats(coords))
    if index is not None:
        g.add_new(0x00660040, "OL", longs(index))
    if measure:
        name, unit, values, which = measure
        m = Dataset()
        m.ConceptNameCodeSequence = Sequence([code(*name)])
        m.MeasurementUnitsCodeSequence = Sequence([code(*unit)])
        v = Dataset()
        v.add_new(0x00660125, "OF", floats(values))
        if which is not None:
            v.add_new(0x006A0011, "OL", longs(which))
        m.MeasurementValuesSequence = Sequence([v])
        g.MeasurementsSequence = Sequence([m])
    g.AnnotationGroupUID = f"{ROOT}2.{number}"
    g.AnnotationGroupLabel = label
    g.AnnotationGroupGenerationType = "MANUAL"
    g.AnnotationPropertyCategoryCodeSequence = Sequence([code("91723000", "SCT", "Anatomical structure")])
    g.AnnotationPropertyTypeCodeSequence = Sequence([code(*kind)])
    g.NumberOfAnnotations = {"POINT": len(coords) // 2, "RECTANGLE": len(coords) // 8,
                             "ELLIPSE": len(coords) // 8}.get(graphic, len(index or []))
    g.AnnotationAppliesToAllOpticalPaths = "YES"
    for tag, vr, value in extra:
        g.add_new(tag, vr, value)
    g.GraphicType = graphic
    return g


def dataset(implicit):
    ds = Dataset()
    ds.SpecificCharacterSet = "ISO_IR 192"
    ds.SOPClassUID = SOP_CLASS
    ds.SOPInstanceUID = f"{ROOT}1.{2 if implicit else 1}"
    ds.Modality = "ANN"
    ds.Manufacturer = "wsi-annotations"  # the library's name when the samples were made (now wsiannotations)
    ds.ManufacturerModelName = "make_dicom_samples.py"
    ref = Dataset()
    ref.ReferencedSOPClassUID = "1.2.840.10008.5.1.4.1.1.77.1.6"
    ref.ReferencedSOPInstanceUID = SLIDE_IMAGE
    ds.ReferencedImageSequence = Sequence([ref])
    ds.PatientName = "Synthetic^Sample"
    ds.PatientID = "synthetic"
    ds.StudyInstanceUID = f"{ROOT}3"
    ds.SeriesInstanceUID = f"{ROOT}4.{2 if implicit else 1}"
    ds.SeriesNumber = 1
    ds.InstanceNumber = 1
    ds.ContainerIdentifier = "S19-1_A_1_1"
    ds.PixelOriginInterpretation = "VOLUME"
    ds.AnnotationCoordinateType = "2D"
    groups = [
        # Two lines, by a 1-based index into the values; a length for the second only.
        group(1, "lines", "POLYLINE", [10, 10, 40, 10, 40, 30, 60, 60, 80, 70], index=[1, 7], double=True,
              lab=(32000, 50000, 40000), kind=("369705002", "SCT", "Boundary"),
              measure=(("410668003", "SCT", "Length"), ("um", "UCUM", "micrometer"), [12.5], [2])),
        # Ellipses: major axis across, major axis down, and turned 30 degrees.
        group(2, "ellipses", "ELLIPSE", [100, 50, 140, 50, 120, 40, 120, 60,
                                         200, 30, 200, 90, 190, 60, 210, 60,
                                         300 - 34.64101615137755, 50 - 20, 300 + 34.64101615137755, 50 + 20,
                                         300 - 10, 50 + 17.320508075688775, 300 + 10, 50 - 17.320508075688775],
              double=True, lab=(50000, 20000, 30000), kind=("84640000", "SCT", "Nucleus"),
              measure=(("42798000", "SCT", "Area"), ("um2", "UCUM", "square micrometer"), [314.25, 471.5, 628.0], None)),
        # A square, a rectangle, a turned square.
        group(3, "boxes", "RECTANGLE", [10, 100, 30, 100, 30, 120, 10, 120,
                                        50, 100, 90, 100, 90, 120, 50, 120,
                                        120, 100, 130, 110, 120, 120, 110, 110],
              lab=(60000, 32896, 50000), kind=("47973001", "SCT", "Artifact")),
        # Points with no color, and an element no standard defines yet.
        group(4, "", "POINT", [5.5, 6.25, 7.75, 8.5], kind=("15433008", "SCT", "Lymphoblast"),
              extra=() if implicit else ((0x006A0FF1, "UI", f"{ROOT}5"), (0x006A0FF3, "OL", longs([2, 1])))),
        # A polygon, and a polygon of 2 points (read as a line).
        group(5, "regions", "POLYGON", [0, 200, 100, 200, 100, 300, 0, 300, 150, 200, 160, 210],
              index=[1, 9], lab=(40000, 45000, 20000), kind=("55988001", "SCT", "Epidermis")),
    ]
    ds.AnnotationGroupSequence = Sequence(groups)
    ds.ContentLabel = "SAMPLE"
    ds.ContentDescription = "Every graphic type, made by make_dicom_samples.py"
    meta = FileMetaDataset()
    meta.MediaStorageSOPClassUID = SOP_CLASS
    meta.MediaStorageSOPInstanceUID = ds.SOPInstanceUID
    meta.TransferSyntaxUID = ImplicitVRLittleEndian if implicit else ExplicitVRLittleEndian
    meta.ImplementationClassUID = f"{ROOT}9"
    ds.file_meta = meta
    ds.preamble = b"\0" * 128
    return ds


def main():
    for implicit, name in ((False, "sm_image.every-graphic-type.dcm"), (True, "sm_image.implicit-vr.dcm")):
        ds = dataset(implicit)
        ds.save_as(OUT / name, implicit_vr=implicit, little_endian=True, enforce_file_format=True)
        print(f"wrote formats/dicom/{name}")


if __name__ == "__main__":
    main()
