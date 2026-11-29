# HistomicsTK / Digital Slide Archive JSON

Kitware's annotation schema. Made in HistomicsUI on a Digital Slide Archive server (the DSA docker setup works locally): upload the slide, annotate, then download each annotation's JSON, named `CMU-1-Small-Region.<case>.json`.

**Slide:** `CMU-1-Small-Region.svs`, linked into this folder by `python tools/fetch_slides.py` (never committed).

Name files `<slide>.<case>.<ext>`, with the slide's name minus its extension, and give each shape a name or text that says what it is, nothing that identifies a person or a case. See [../../README.md](../../README.md).

No files yet.
