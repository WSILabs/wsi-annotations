# Sources

Where each committed corpus file came from, under what terms, and anything changed
from the original. Slides are listed in [slides.json](slides.json).

| File | Source | Terms | Changes |
|------|--------|-------|---------|
| `formats/ndpa/CMU-1.ndp-view-shapes.ndpa` | Made by Toby C. Cornish in NDP.view 2 on CMU-1.ndpi (public test slide) | Ours | None. Renamed from `CMU-1.ndpi.ndpa`. |
| `formats/ndpa/CMU-1.one-of-each.ndpa` | Made by Toby C. Cornish in NDP.view 2 on CMU-1.ndpi, 2026-11-29 | Ours | None. A copy of NDP.view's working `CMU-1.ndpi.ndpa`. |
| `formats/aperio/CMU-1-Small-Region.one-of-each.xml` | Made by Toby C. Cornish in ImageScope on CMU-1-Small-Region.svs (public test slide), 2026-11-29 | Ours | None. A copy of ImageScope's working `CMU-1-Small-Region.xml`. |
| `formats/dicom/sm_image.every-graphic-type.dcm`, `sm_image.implicit-vr.dcm` | Made by `corpus/tools/make_dicom_samples.py` (pydicom), 2026-12-01 | Ours | Synthetic. |
| `formats/dicom/sm_image.highdicom-points.dcm` | highdicom's test files, `data/test_files/sm_annotations.dcm` (github.com/ImagingDataCommons/highdicom) | MIT | None. Renamed. |
| `formats/dicom/TCGA-AA-3712-01Z-00-DX1.nuclei.dcm` | NCI Imaging Data Commons v25, Pan-Cancer-Nuclei-Seg-DICOM, series 1.2.826.0.1.3680043.10.511.3.49384210931220954157157896600084561 (doi:10.5281/zenodo.11099004) | CC BY 4.0 | None. Renamed. |
| `formats/dicom/SCC_04_1.regions.dcm` | NCI Imaging Data Commons v25, CATCH, series 1.2.826.0.1.3680043.10.511.3.60275720826189666771627109818577762 (doi:10.5281/zenodo.18526942) | CC BY 4.0 | None. Renamed. |
| `formats/dicom/70EFDF2EC9B086079795C442636B55FB_1_bm.cell-boxes.dcm` | NCI Imaging Data Commons v25, BoneMarrowWSI-PediatricLeukemia, series 1.2.826.0.1.3680043.10.511.3.41362782761212853974570470951794314 (doi:10.5281/zenodo.14933087) | CC BY 4.0 | None. Renamed. |
| `formats/halo/CMU-1-Small-Region.one-of-each.annotations`, `.halo.jpg` | Made by Toby C. Cornish in HALO 4.2.6399.90 on CMU-1-Small-Region.svs (public test slide), and a screenshot of HALO showing it, 2026-11-30 | Ours | None. |
| `formats/asap/CMU-1-Small-Region.one-of-each.xml`, `.regrouped.xml`, `.regrouped.mask.tif`, `.one-of-each.asap.png` | Made by Toby C. Cornish in ASAP 2.2 on CMU-1-Small-Region.svs: two annotation files, ASAP's mask export of one, and a screenshot, 2026-11-30 | Ours | None. |
| `formats/qupath/CMU-1-Small-Region.one-of-each.geojson`, `.one-of-each-featurecollection.geojson`, `.one-of-each-pretty-no-measurements.geojson`, `.one-of-each.qpdata`, `.one-of-each.qupath.jpg` | Made by Toby C. Cornish in QuPath 0.7.0 on CMU-1-Small-Region.svs: File > Export objects as GeoJSON (default; as a FeatureCollection; FeatureCollection, pretty, excluding measurements), the image's project data, and a snapshot, 2026-12-01 | Ours | None. Renamed from `CMU-1-Small-Region.geojson`, `CMU-1-Small-Region - as featurecollection.geojson`, `CMU-1-Small-Region - as featurecollection - pretty json - exclude measurements.geojson`, `CMU-1-Small-Region.qpdata` and `snapshot.jpg`. |
| `formats/qupath/CMU-1-Small-Region.halo-one-of-each.geojson`, `.halo-warning.png` | Exported by Toby C. Cornish from HALO 4.2.6399.90 (the HALO sample as GeoJSON), and a screenshot of HALO's warning on export, 2026-12-01 | Ours | None. Renamed from `CMU-1-Small-Region.geojson` and `geojson_export_warning.png`; moved from `formats/geojson/` (it's QuPath 0.3's form). |
| `formats/wsi-viewer/CMU-1-Small-Region.one-of-each.json`, `.qupath-import.json`, `.one-of-each.wsi-viewer.png`, `.qupath-import.wsi-viewer.png` | Made in wsi-viewer 0.2.0 on CMU-1-Small-Region.svs (its demo page, the shapes drawn with scripted mouse events and the QuPath sample imported through its import handler), exported and screenshot, 2026-12-05 | Ours | None. `qupath-import` contains `formats/qupath/CMU-1-Small-Region.one-of-each.geojson`'s shapes. |
| `formats/bioimagene/jp2-slide.freehand-40.xml` | Made by Toby C. Cornish in BioImagene's viewer, 2011 | Ours | The `file` attribute's local image path replaced by `slide.jp2`. Renamed from `bioimagene_gurda.xml`. |
