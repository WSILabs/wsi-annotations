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
    o.groupsAsClasses = size % 2 == 1;  // both ways, by the input's length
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
    // SlideViewer: the same bytes as Index.dat and as the one data file, under a Slidedat.ini
    // declaring every layer it reads, so the index walk and both kinds of record get them.
    try {
        static const char* const ini =
            "[GENERAL]\nSLIDE_ID = X\n[HIERARCHICAL]\nNONHIER_COUNT = 5\n"
            "NONHIER_0_NAME = Slide object layer\nNONHIER_0_COUNT = 1\nNONHIER_0_VAL_0 = SlideObjectLayer_SlideFlag\n"
            "NONHIER_1_NAME = BinaryAnnotationLayer_UserName=\"Everyone\"_type:BinAnnotTmaMasterLayer\"\nNONHIER_1_COUNT = 1\n"
            "NONHIER_1_VAL_0 = BinaryAnnotationSeqDataStore\n"
            "NONHIER_2_NAME = BinaryAnnotationLayer_UserName=\"Everyone\"_type:BinAnnotTmaExtLayer\"\nNONHIER_2_COUNT = 1\n"
            "NONHIER_2_VAL_0 = BinaryAnnotationSeqDataStore\n"
            "NONHIER_3_NAME = BinaryAnnotationLayer_UserName=\"Everyone\"_type:BinAnnotMarkerCatLayer\"\nNONHIER_3_COUNT = 1\n"
            "NONHIER_3_VAL_0 = BinaryAnnotationSeqDataStore\n"
            "NONHIER_4_NAME = BinaryAnnotationLayer_UserName=\"Everyone\"_type:BinAnnotMarkerLayer\"\nNONHIER_4_COUNT = 1\n"
            "NONHIER_4_VAL_0 = BinaryAnnotationSeqDataStore\n"
            "[DATAFILE]\nFILE_COUNT = 1\nFILE_0 = Data0000.dat\n"
            "[LAYER_0_LEVEL_0_SECTION]\nMICROMETER_PER_PIXEL_X = 0.25\nMICROMETER_PER_PIXEL_Y = 0.25\n";
        (void)slideviewerDataFiles(ini, text);
        const ReadResult r = readSlideviewer({{"Slidedat.ini", ini}, {"Index.dat", text}, {"Data0000.dat", text}});
        (void)writeJson(r.document);
    } catch (const ReadError&) {
    }
    return 0;
}
