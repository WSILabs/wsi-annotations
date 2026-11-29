# Roche / VENTANA

## VENTANA Image Viewer 3.x (2012)

From the *VENTANA Image Viewer Reference Guide*, version 3.1.4 (part PL-000112 Rev. E,
2012). The guide is Roche's copyrighted manual, so it's kept locally only (git-ignored).

- **Annotations export to a portable file.** Save Annotation and Export Annotation both
  write "an XML file; the original image is not altered". Export asks for a file name and
  location.
- **Tools:** rectangle, ellipse, arrow, pen (freehand), negative pen, and a linear
  measurement. Each annotation can have a text comment (shown as a tooltip) and a color.
  Areas can be shown in pixels or microns.
- **Counters:** each has a unique name, a unique color and a circle diameter; clicking
  marks circles and the counter tallies them. Count annotations export, import and merge
  as XML.
- **Z-stacks:** volume scans have focal layers (0, 1, -1, …), viewed one at a time.
- The guide doesn't show the XML. The tool set (negative pen, ruler, counters, per-region
  text) matches the BioImagene XML in [../bioimagene/](../bioimagene/README.md), the
  viewer it grew out of, so it's very likely the same format. To confirm with a file
  saved from 3.x.

## Current software (uPath, navify)

**Unknown so far:** whether Roche's current software can export annotations to a portable
file at all, and in what format, or whether annotations live only in the server's
database.

**Slide:** `Ventana-1.bif`, linked into this folder by `python tools/fetch_slides.py`
(never committed). If a viewer writes annotations into the BIF itself, delete the link
and put a real copy here first: the link is the same file as `slides/Ventana-1.bif`.

No files yet.
