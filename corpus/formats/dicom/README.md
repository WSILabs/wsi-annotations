# DICOM Microscopy Bulk Simple Annotations

DICOM Supplement 222 (Microscopy Bulk Simple Annotations Storage, modality `ANN`), now in
PS3.3 A.87 and C.37. All but `sm_image.implicit-vr.dcm` are explicit VR little endian;
none is compressed. Each has `<…>.expected.json`, made by
`python tools/reference_reader.py` (with pydicom); rules in
[formats.md](../../../formats.md#dicom-microscopy-bulk-simple-annotations).

| File | From | What's in it |
|------|------|--------------|
| `sm_image.highdicom-points.dcm` | highdicom's test files (`data/test_files/sm_annotations.dcm`), made by highdicom 0.20.0 | One group, `POINT`, 2 nuclei, coordinates as doubles (`OD`), an area per point. Synthetic patient (`Test^Patient`). Refers to highdicom's `sm_image.dcm`. |
| `TCGA-AA-3712-01Z-00-DX1.nuclei.dcm` | IDC, Pan-Cancer-Nuclei-Seg-DICOM (TCGA-COAD), converted by IDC | One group, `POLYGON`, 235 automatically detected nuclei, with an index list (`OL`), floats (`OF`), an algorithm and an area per nucleus. Undefined-length sequences. |
| `SCC_04_1.regions.dcm` | IDC, CATCH (canine cutaneous tumors), converted by IDC from the original annotations | Four groups of hand-drawn `POLYGON` regions (epidermis, dermis, SCC, inflammation/necrosis), colors as CIELab. Undefined-length sequences. |
| `70EFDF2EC9B086079795C442636B55FB_1_bm.cell-boxes.dcm` | IDC, BoneMarrowWSI-PediatricLeukemia (Erlangen and Fraunhofer MEVIS) | 37 groups of hand-drawn `RECTANGLE` cell boxes, each group a cell type with a coded type and a CIELab color, with cell and region identifiers per box. |
| `sm_image.every-graphic-type.dcm` | Ours: `python tools/make_dicom_samples.py` (pydicom) | Synthetic: lines (doubles, a measurement for one of two), ellipses (across, down, turned), a square, a rectangle and a turned square, points with no color and two elements no standard defines yet (as Supplement 255's will be), polygons (one of 2 points). |
| `sm_image.implicit-vr.dcm` | Ours, the same script | The same in implicit VR little endian, without the undefined elements. |

Names are `<slide>.<case>.dcm`, the slide being the container (slide) identifier of the
image the file refers to. The research identifiers in the files (TCGA barcodes, CATCH and
BoneMarrowWSI IDs) are public, de-identified ones and are kept as they are.

The slides are in IDC as DICOM WSI (not yet in `slides.json`), so these are read without
slide geometry for now; coordinates are level-0 pixels of the slide's total pixel matrix
(`PixelOriginInterpretation` `VOLUME`).

**Wanted:** `ANN` files written by other tools. The WG-26 connectathons (2024 on) had
annotation creators write Supplement 222 objects for one another's viewers; the objects
are to be made public, but aren't posted yet (plan.md, "Waiting on the maintainer").

Sources, terms and changes: [../../SOURCES.md](../../SOURCES.md).
