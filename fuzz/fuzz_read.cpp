// libFuzzer target: every reader, through format detection, and every writer on whatever
// it reads. Built with -DWSIANNOTATIONS_FUZZ=ON (clang); CI runs it under ASan and UBSan,
// seeded with the corpus's files (fuzz/README.md).
#include <cstddef>
#include <cstdint>
#include <stdexcept>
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
    // The same bytes as WKB: what comes back must write back.
    try {
        (void)writeWkb(readWkb(text));
    } catch (const ReadError&) {
    }
    // And as WKT: what comes back must write back, and read back the same.
    try {
        const Geometry g = readWkt(text);
        if (!(readWkt(writeWkt(g)).parts == g.parts)) __builtin_trap();
    } catch (const ReadError&) {
    }
    try {
        const ReadResult r = readAnnotations(text, o);
        (void)writeJson(r.document);
        (void)writeAperio(r.document);
        (void)writeNdpa(r.document, s);
        (void)writeAsap(r.document);
        (void)writeGeojson(r.document);
        (void)writeQupath(r.document);
        (void)writeHistomicstk(r.document);
        try {
            CocoOptions c;
            (void)writeCoco(r.document, c);
            c.tileSize = 4096;
            c.tileOverlap = 256;
            (void)writeCoco(r.document, c);
            MaskOptions m;  // a small region: the slide at full size would be 2 GB
            m.region = geometry::Bounds{0, 0, 256, 256};
            m.lineWidth = 3;
            (void)encodePng(rasterize(r.document, m));
            m.labels.by = LabelBy::Feature;
            (void)rasterize(r.document, m);
        } catch (const std::invalid_argument&) {
            // A 32-bit instance mask has no PNG; options a document can't take are refused.
        }
        (void)writeDicom(r.document);  // without a slide: a document read from DICOM, else needs-slide
    } catch (const ReadError&) {
        // Unreadable input is reported, not a crash.
    }
    return 0;
}
