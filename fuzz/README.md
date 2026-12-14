# Fuzzing

Every reader is fuzzed from the first one on (plan.md, step 4): `fuzz_read` feeds input to
`readAnnotations` (format detection, then every reader that takes one file) and writes back
whatever it reads. It also feeds the same bytes to the SlideViewer reader as both an MRXS
slide's `Index.dat` and its one data file, under a fixed `Slidedat.ini`. CI runs it for a while on every pull request, under ASan and
UBSan, seeded with the corpus's files.

```
CC=clang CXX=clang++ cmake -S . -B build-fuzz -DWSIANNOTATIONS_FUZZ=ON -DWSIANNOTATIONS_SANITIZE=ON
cmake --build build-fuzz --target fuzz_read
mkdir -p fuzz-corpus
# each under its path, since samples for the same slide share file names
for f in corpus/formats/*/*.xml corpus/formats/*/*.ndpa corpus/formats/*/*.annotations corpus/formats/histomicstk/*.json corpus/formats/dicom/*.dcm corpus/formats/*/*.geojson \
         corpus/formats/*/*.expected.json schema/tests/*/*.json; do
  cp "$f" "fuzz-corpus/$(echo "$f" | tr / _)"
done
build-fuzz/fuzz/fuzz_read fuzz-corpus -max_total_time=60
```

A crash leaves `crash-<hash>` with the input; add it to `fuzz/regressions/` once fixed, so
the regression run keeps it fixed.

`fuzz/regressions/slideviewer-seed` is a seed, not a crash: an `Index.dat` and data file in
one buffer, laid out for that fixed `Slidedat.ini`, holding the corpus sample's current
records (six annotations, the TMA cores, six markers). The corpus's own files can't seed
it: SlideViewer's index and records live in separate files.
