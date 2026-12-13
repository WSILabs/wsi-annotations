# 3DHISTECH SlideViewer (MRXS slide object layers)

SlideViewer has no annotation sidecar. It saves annotations **into the slide**: new
layers in the MRXS slide's `Slidedat.ini`, records in its `Index.dat`, and new
`DataNNNN.dat` files in the slide's data folder. The sample here is the set of files
SlideViewer added or changed, copied out of that folder. Spec:
[formats.md](../../../formats.md#3dhistech-slideviewer-mrxs-slide-object-layers).

Has:

| File | What |
|------|------|
| `CMU-3.one-of-each.slideviewer/` | `Slidedat.ini`, `Index.dat` and `Data0023.dat`–`Data0028.dat` from SlideViewer 2.9's save: 16 annotations, 7 TMA cores, 63 markers in 3 categories. |
| `CMU-3.one-of-each.slideviewer.jpg` | SlideViewer's snapshot of the annotations (the markers are too small to see). |
| `CMU-3.one-of-each.distances.csv` | SlideViewer's measurement export: the ruler's length, 55171.23 µm. |
| `CMU-3.slidemaster-export.xml` | SlideMaster's XML export of the same annotations. |

The annotations: a rectangle, a circle, an ellipse and an open and a closed polygon; a
fixed-size square and circle and 20x and 40x field-of-view circles; a ruler; an arrow; a
large frame around everything; and a rectangle that collapsed to a line while being drawn
(Annotation 10, kept as a degenerate case). Two have notes.

Each sample has `<…>.expected.json`, the canonical document it reads as
(`python tools/reference_reader.py`; rules in [formats.md](../../../formats.md)). It was
checked against the snapshot, against SlideViewer's measurements (the CSV's ruler length;
an earlier region export gave the 40x circle's area and perimeter, which match within
0.02%), and drawn over the slide: the markers sit on the nuclei they were placed on.

**What's in the files:**

- `Data0023.dat`: annotations as XML. A header record describes every attribute, then
  one `<data>` record per saved version of each annotation. The file is append-only:
  edited and deleted annotations stay in it, and only `Index.dat` says which records are
  current (here, two deleted arrows and older versions of several shapes are still in it).
- `Data0024.dat`: the edit log, 30 changes, each with a user GUID, "Unknown user" and the
  time. Not read.
- `Data0025.dat`, `Data0026.dat`: TMA cores (center, diameter in µm, a second size, color)
  and their names, binary. A deleted core (TMA 8) is still in both.
- `Data0027.dat`, `Data0028.dat`: marker categories (name, colors) and markers (a point
  and its category), binary.

**SlideMaster's XML export (SlideMaster 3.1.0) loses data.** It has regions and TMA
cores only: no ruler, arrow, notes or markers. It closes the open polygon and reverses
every region's point order.

**Slide:** OpenSlide's `Mirax/CMU-3.zip` (CC0), downloaded into `corpus/slides/` by
`python tools/fetch_slides.py CMU-3.zip`; the reader needs only its geometry, from
`slides.json`. To annotate, unzip it here (`CMU-3.mrxs` and the `CMU-3/` data folder, both
git-ignored), open it in SlideViewer and save. Then copy `Slidedat.ini`, `Index.dat` and
the data files SlideViewer added (compare `Slidedat.ini`'s `[DATAFILE]` list with the
original) into a new `CMU-3.<case>.slideviewer/` folder.

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give
each shape a name or text that says what it is, nothing that identifies a person or a
case. See [../../README.md](../../README.md).
