# Roche / VENTANA (current)

Annotations from Roche's current digital pathology software (VENTANA Image Viewer,
uPath, navify). **Unknown so far:** whether any of it can export annotations to a
portable file at all, and if so in what format; or whether annotations live only in
the server's database or inside the BIF.

Until someone with access finds out, this folder only holds the slide. For the old
BioImagene viewer's XML, see [../bioimagene/](../bioimagene/README.md).

**Slide:** `Ventana-1.bif`, linked into this folder by `python tools/fetch_slides.py`
(never committed). If a viewer writes annotations into the BIF itself, delete the link
and put a real copy here first: the link is the same file as `slides/Ventana-1.bif`.

No files yet.
