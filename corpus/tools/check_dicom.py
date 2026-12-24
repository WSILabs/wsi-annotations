"""Checks the DICOM writer with dciodvfy (dicom3tools), the standard's validator: every corpus
sample written as DICOM Microscopy Bulk Simple Annotations, each DICOM sample written back and
every other format's sample on a synthetic slide, must have no errors but those it can't help:

- dciodvfy's own false positive below, and
- for a DICOM sample written back, the errors its input has (what the writer keeps of a file
  it didn't make, such as a highdicom sample's incomplete specimen description).

Warnings are listed, not failed: dciodvfy warns about any coding scheme outside its list,
including our local 99WSIANN (named in the files' Coding Scheme Identification Sequence).

Needs the wsiannotations package, pydicom, and dciodvfy (Debian and Ubuntu: dicom3tools).

    python corpus/tools/check_dicom.py [--dciodvfy PATH] [--keep DIR]
"""
import argparse
import io
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import pydicom
from pydicom.dataset import Dataset, FileMetaDataset
from pydicom.uid import ExplicitVRLittleEndian

import wsiannotations as wa

ROOT = Path(__file__).resolve().parents[2]
WSI_CLASS = "1.2.840.10008.5.1.4.1.1.77.1.6"

# dciodvfy (dicom3tools 1.00, 2024) reports Common Z Coordinate Value as "only valid for 3D"
# on every 2D annotation group, present or not; the files have none (PS3.3 C.37.1.2: it's
# required only with 3D coordinates). highdicom's and IDC's files get the same error.
FALSE_POSITIVES = {
    "Error - Only valid for AnnotationCoordinateType of 3D - attribute <CommonZCoordinateValue> = <>",
}


def code(value, scheme, meaning):
    c = Dataset()
    c.CodeValue, c.CodingSchemeDesignator, c.CodeMeaning = value, scheme, meaning
    return c


def slide_header(columns, rows):
    """A whole-slide image's header, no pixel data, with a specimen: what the writer reads of
    a slide."""
    ds = Dataset()
    ds.SpecificCharacterSet = "ISO_IR 192"
    ds.SOPClassUID = WSI_CLASS
    ds.SOPInstanceUID = "1.2.826.0.1.3680043.10.1385.8.1"
    ds.ImageType = ["ORIGINAL", "PRIMARY", "VOLUME", "NONE"]
    ds.StudyInstanceUID = "1.2.826.0.1.3680043.10.1385.8.2"
    ds.SeriesInstanceUID = "1.2.826.0.1.3680043.10.1385.8.3"
    ds.StudyDate, ds.StudyTime, ds.StudyID, ds.AccessionNumber = "20261201", "120000", "S1", "A1"
    ds.PatientName, ds.PatientID, ds.PatientBirthDate, ds.PatientSex = "Synthetic^Slide", "P1", "", "O"
    ds.TotalPixelMatrixColumns, ds.TotalPixelMatrixRows = columns, rows
    ds.Modality = "SM"
    ds.ContainerIdentifier = "S1-A1"
    ds.IssuerOfTheContainerIdentifierSequence = []
    ds.ContainerTypeCodeSequence = [code("433466003", "SCT", "Microscope slide")]
    specimen = Dataset()
    specimen.SpecimenIdentifier = "S1-A"
    specimen.SpecimenUID = "1.2.826.0.1.3680043.10.1385.8.4"
    specimen.IssuerOfTheSpecimenIdentifierSequence = []
    specimen.SpecimenPreparationSequence = []
    specimen.PrimaryAnatomicStructureSequence = [code("71854001", "SCT", "Colon")]
    ds.SpecimenDescriptionSequence = [specimen]
    meta = FileMetaDataset()
    meta.MediaStorageSOPClassUID = WSI_CLASS
    meta.MediaStorageSOPInstanceUID = ds.SOPInstanceUID
    meta.TransferSyntaxUID = ExplicitVRLittleEndian
    ds.file_meta = meta
    ds.preamble = b"\0" * 128
    out = io.BytesIO()
    ds.save_as(out, enforce_file_format=True)
    return out.getvalue()


def size(doc):
    """The slide's size from the document's slide block, else from its coordinates."""
    j = json.loads(doc.to_json())
    slide = j.get("slide") or {}
    if slide.get("width") and slide.get("height"):
        return int(slide["width"]), int(slide["height"])
    xs, ys = [1000], [1000]

    def walk(c):
        if isinstance(c, list) and c and isinstance(c[0], (int, float)):
            xs.append(c[0])
            ys.append(c[1])
        elif isinstance(c, list):
            for k in c:
                walk(k)
    for layer in j["layers"]:
        for f in layer["features"]["features"]:
            walk(f["geometry"]["coordinates"])
    return int(max(xs)) + 100, int(max(ys)) + 100


def messages(dciodvfy, path):
    """dciodvfy's errors and warnings, each once, with item numbers taken out."""
    run = subprocess.run([dciodvfy, str(path)], capture_output=True, text=True, errors="replace")
    lines = (run.stdout + run.stderr).splitlines()
    found = {re.sub(r"\[\d+\]", "[n]", line.strip()) for line in lines if line.startswith(("Error", "Warning"))}
    return {m for m in found if m.startswith("Error")}, {m for m in found if m.startswith("Warning")}


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--dciodvfy", default=shutil.which("dciodvfy") or "dciodvfy")
    p.add_argument("--keep", type=Path, help="write the files here, and keep them")
    args = p.parse_args(argv)
    out = args.keep or Path(tempfile.mkdtemp())
    out.mkdir(parents=True, exist_ok=True)

    cases = []  # (name, our file, the input it was written back from or None)
    for path in sorted((ROOT / "corpus/formats/dicom").glob("*.dcm")):
        data, _ = wa.Document.read(path).to_dicom()
        ours = out / f"dicom-{path.name}"
        ours.write_bytes(data)
        cases.append((f"dicom/{path.name} written back", ours, path))
    for path in sorted((ROOT / "corpus/formats").glob("*/*.expected.json")):
        if path.parent.name == "dicom":
            continue
        doc = wa.Document.read(path)
        data, _ = doc.to_dicom(slide_header(*size(doc)))
        ours = out / f"{path.parent.name}-{path.name.replace('.expected.json', '')}.dcm"
        ours.write_bytes(data)
        cases.append((f"{path.parent.name}/{path.name.replace('.expected.json', '')}", ours, None))

    failed = 0
    warned = {}
    for name, ours, source in cases:
        errors, warnings = messages(args.dciodvfy, ours)
        for w in warnings:
            warned[w] = warned.get(w, 0) + 1
        allowed = set(FALSE_POSITIVES)
        if source:
            allowed |= messages(args.dciodvfy, source)[0]
        unexplained = sorted(errors - allowed)
        if unexplained:
            failed += 1
            print(f"FAIL {name}")
            for e in unexplained:
                print(f"     {e}")
        else:
            print(f"PASS {name}" + (f" ({len(errors)} known)" if errors else ""))
    print("\nWarnings (files):")
    for w, n in sorted(warned.items(), key=lambda kv: -kv[1]):
        print(f"  {n:3d}  {w}")
    print(f"\n{len(cases)} files, {failed} with errors of their own")
    if not args.keep:
        shutil.rmtree(out, ignore_errors=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
