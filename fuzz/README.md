# Fuzzing

Every reader is fuzzed from the first one on (plan.md, step 4): `fuzz_read` feeds input to
`readAnnotations` (format detection, then the canonical JSON, Aperio and NDPA readers) and
writes back whatever it reads. CI runs it for a while on every pull request, under ASan and
UBSan, seeded with the corpus's files.

```
CC=clang CXX=clang++ cmake -S . -B build-fuzz -DWSIANNOTATIONS_FUZZ=ON -DWSIANNOTATIONS_SANITIZE=ON
cmake --build build-fuzz --target fuzz_read
mkdir -p fuzz-corpus
# each under its path, since samples for the same slide share file names
for f in corpus/formats/*/*.xml corpus/formats/*/*.ndpa corpus/formats/*/*.annotations corpus/formats/histomicstk/*.json corpus/formats/dicom/*.dcm corpus/formats/geojson/*.geojson \
         corpus/formats/*/*.expected.json schema/tests/*/*.json; do
  cp "$f" "fuzz-corpus/$(echo "$f" | tr / _)"
done
build-fuzz/fuzz/fuzz_read fuzz-corpus -max_total_time=60
```

A crash leaves `crash-<hash>` with the input; add it to `fuzz/regressions/` once fixed, so
the regression run keeps it fixed.
