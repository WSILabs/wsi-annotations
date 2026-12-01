// libFuzzer target: every reader, through format detection, and every writer on whatever
// it reads. Built with -DWSIANNOTATIONS_FUZZ=ON (clang); CI runs it under ASan and UBSan,
// seeded with the corpus's files (fuzz/README.md).
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "wsiannotations/formats.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    using namespace wsiannotations;
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    ReadOptions o;
    // The NDP.view sample slide's geometry, so NDPA input gets past the slide check.
    Slide s;
    s.width = 51200;
    s.height = 38144;
    s.mppX = 0.4564;
    s.mppY = 0.4551;
    s.offsetXnm = 4876667;
    s.offsetYnm = -2340000;
    o.slide = s;
    o.bestEffortNewerMajor = true;
    try {
        const ReadResult r = readAnnotations(text, o);
        (void)writeJson(r.document);
        (void)writeAperio(r.document);
        (void)writeNdpa(r.document, s);
        (void)writeAsap(r.document);
        (void)writeGeojson(r.document);
        (void)writeHistomicstk(r.document);
        (void)writeDicom(r.document);  // without a slide: a document read from DICOM, else needs-slide
    } catch (const ReadError&) {
        // Unreadable input is reported, not a crash.
    }
    return 0;
}
