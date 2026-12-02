// COCO and mask export (formats.md, "COCO and masks").
#include <cmath>
#include <cstring>
#include <memory>
#include <set>
#include <string>

#include "doctest.h"
#include "internal.hpp"
#include "wsiannotations/formats.hpp"
#include "wsiannotations/json.hpp"
#include "yyjson.h"

using namespace wsiannotations;

namespace {

std::string square(const char* id, double x0, double y0, double x1, double y1, const char* cls,
                   const char* hole = nullptr) {
    std::string ring = "[[" + std::to_string(x0) + "," + std::to_string(y0) + "],[" + std::to_string(x1) + "," +
                       std::to_string(y0) + "],[" + std::to_string(x1) + "," + std::to_string(y1) + "],[" +
                       std::to_string(x0) + "," + std::to_string(y1) + "],[" + std::to_string(x0) + "," +
                       std::to_string(y0) + "]]";
    std::string props = cls ? std::string("{\"classification\":{\"name\":\"") + cls + "\"}}" : "{}";
    return std::string("{\"type\":\"Feature\",\"id\":\"") + id + "\",\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[" +
           ring + (hole ? std::string(",") + hole : "") + "]},\"properties\":" + props + "}";
}

// A 10 x 10 slide with the features in one layer named "L".
Document slide10(const std::string& features) {
    const std::string text =
        "{\"wsiAnnotations\":{\"version\":\"1.0\"},\"slide\":{\"width\":10,\"height\":10},\"layers\":[{\"id\":\"l\","
        "\"name\":\"L\",\"features\":{\"type\":\"FeatureCollection\",\"features\":[" +
        features + "]}}]}";
    const ReadResult r = readJson(text);
    REQUIRE(r.document.layers.size() == 1);
    return r.document;
}

const char* kHole = "[[3,3],[5,3],[5,5],[3,5],[3,3]]";

uint32_t at(const Mask& m, size_t x, size_t y) {
    uint32_t v = 0;
    for (int b = 0; b < m.bytesPerPixel; ++b) v |= uint32_t(m.pixels[(y * m.width + x) * size_t(m.bytesPerPixel) + size_t(b)]) << (8 * b);
    return v;
}

size_t count(const Mask& m, uint32_t value) {
    size_t n = 0;
    for (size_t y = 0; y < m.height; ++y)
        for (size_t x = 0; x < m.width; ++x) n += at(m, x, y) == value;
    return n;
}

struct Json {
    std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> d{nullptr, yyjson_doc_free};
    yyjson_val* root = nullptr;
    explicit Json(const std::string& s) {
        d.reset(yyjson_read(s.data(), s.size(), 0));
        REQUIRE(d);
        root = yyjson_doc_get_root(d.get());
    }
    yyjson_val* get(const char* k) const { return yyjson_obj_get(root, k); }
};

}  // namespace

TEST_CASE("Mask: pixels whose centers are inside, holes left out, at the slide's size") {
    const Mask m = rasterize(slide10(square("a", 2, 2, 6, 6, "tumor", kHole)));
    CHECK(m.width == 10);
    CHECK(m.height == 10);
    CHECK(m.bytesPerPixel == 1);
    REQUIRE(m.labels == std::vector<std::string>{"tumor"});
    CHECK(count(m, 1) == 12);  // 4 x 4 less the 2 x 2 hole
    CHECK(at(m, 2, 2) == 1);
    CHECK(at(m, 5, 5) == 1);
    CHECK(at(m, 3, 3) == 0);
    CHECK(at(m, 6, 6) == 0);
}

TEST_CASE("Mask: later features paint over earlier; a hole shows what's underneath") {
    const Mask m = rasterize(slide10(square("a", 0, 0, 8, 8, "a") + "," + square("b", 2, 2, 6, 6, "b", kHole)));
    REQUIRE(m.labels == std::vector<std::string>{"a", "b"});
    CHECK(at(m, 0, 0) == 1);
    CHECK(at(m, 2, 2) == 2);
    CHECK(at(m, 3, 3) == 1);  // b's hole
    CHECK(count(m, 2) == 12);
}

TEST_CASE("Mask: downsample and region") {
    MaskOptions o;
    o.downsample = 2;
    Mask m = rasterize(slide10(square("a", 0, 0, 4, 4, "a")), o);
    CHECK(m.width == 5);
    CHECK(count(m, 1) == 4);
    o.downsample = 1;
    o.region = geometry::Bounds{2, 2, 5, 5};
    m = rasterize(slide10(square("a", 0, 0, 4, 4, "a")), o);
    CHECK(m.width == 3);
    CHECK(m.height == 3);
    CHECK(count(m, 1) == 4);
    CHECK(at(m, 0, 0) == 1);
    CHECK(at(m, 2, 0) == 0);
}

TEST_CASE("Mask: labels by layer, by feature (instances), and from a fixed list") {
    const Document doc = slide10(square("a", 0, 0, 2, 2, "x") + "," + square("b", 4, 4, 6, 6, nullptr) + "," +
                                 square("c", 7, 7, 9, 9, "y"));
    MaskOptions o;
    Mask m = rasterize(doc, o);  // auto: classes, else the layer; the document's classes first
    CHECK(m.labels == std::vector<std::string>{"x", "y", "L"});
    o.labels.by = LabelBy::Layer;
    CHECK(rasterize(doc, o).labels == std::vector<std::string>{"L"});
    o.labels.by = LabelBy::Feature;
    m = rasterize(doc, o);
    CHECK(m.labels == std::vector<std::string>{"a", "b", "c"});
    CHECK(at(m, 8, 8) == 3);
    o.labels.by = LabelBy::Class;
    o.labels.names = {"y", "x"};
    m = rasterize(doc, o);
    CHECK(m.labels == std::vector<std::string>{"y", "x"});
    CHECK(at(m, 0, 0) == 2);
    CHECK(at(m, 8, 8) == 1);
    CHECK(at(m, 5, 5) == 0);
    REQUIRE(m.drops.size() == 1);
    CHECK(m.drops[0].where == "b");
    CHECK(m.drops[0].what == "unlabeled");
}

TEST_CASE("Mask: lines drawn when given a width, else reported; points reported; too large refused") {
    const std::string line = "{\"type\":\"Feature\",\"id\":\"l1\",\"geometry\":{\"type\":\"LineString\",\"coordinates\":"
                             "[[0,5],[10,5]]},\"properties\":{}}";
    const std::string point = "{\"type\":\"Feature\",\"id\":\"p1\",\"geometry\":{\"type\":\"Point\",\"coordinates\":"
                              "[1,1]},\"properties\":{}}";
    const Document doc = slide10(line + "," + point);
    Mask m = rasterize(doc);
    CHECK(count(m, 1) == 0);
    std::set<std::string> what;
    for (const Drop& d : m.drops) what.insert(d.what);
    CHECK(what == std::set<std::string>{"line", "point"});
    MaskOptions o;
    o.lineWidth = 2;
    m = rasterize(doc, o);
    CHECK(count(m, 1) == 20);  // rows 4 and 5, all 10 columns
    o.region = geometry::Bounds{0, 0, 1e6, 1e6};
    o.downsample = 0.01;
    CHECK_THROWS_AS(rasterize(doc, o), std::invalid_argument);
}

TEST_CASE("PNG: the signature, header and chunks; 32-bit masks refused") {
    Mask m = rasterize(slide10(square("a", 2, 2, 6, 6, "tumor", kHole)));
    const std::string png = encodePng(m);
    CHECK(png.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) == 0);
    CHECK(png.compare(12, 4, "IHDR") == 0);
    CHECK(png[24] == 8);  // bit depth
    CHECK(png.compare(png.size() - 8, 4, "IEND") == 0);
    m.bytesPerPixel = 4;
    CHECK_THROWS_AS(encodePng(m), std::invalid_argument);
}

TEST_CASE("Keyhole: holes joined by cuts keep the polygon's area, under either fill rule") {
    const geometry::Polygon p = {{{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}},
                                 {{2, 2}, {4, 2}, {4, 4}, {2, 4}, {2, 2}},
                                 {{6, 6}, {6, 8}, {8, 8}, {8, 6}, {6, 6}}};
    geometry::Ring r = detail::keyhole(p);
    CHECK(r.size() == 4 + 2 * 6);  // the outline, and per hole its 4 corners, back to the start, and the cut back
    r.push_back(r.front());
    CHECK(std::fabs(geometry::ringArea(r)) == doctest::Approx(100 - 4 - 4));
}

TEST_CASE("COCO: one image, categories, the annotation's polygon, area and box") {
    const Document doc = slide10(square("a", 2, 2, 6, 6, "tumor", kHole));
    const FormatWriteResult w = writeCoco(doc);
    CHECK(w.drops.empty());
    Json j(w.text);
    REQUIRE(yyjson_arr_size(j.get("images")) == 1);
    yyjson_val* img = yyjson_arr_get(j.get("images"), 0);
    CHECK(yyjson_get_int(yyjson_obj_get(img, "width")) == 10);
    CHECK(std::string(yyjson_get_str(yyjson_obj_get(img, "file_name"))) == "slide.png");
    REQUIRE(yyjson_arr_size(j.get("categories")) == 1);
    CHECK(std::string(yyjson_get_str(yyjson_obj_get(yyjson_arr_get(j.get("categories"), 0), "name"))) == "tumor");
    REQUIRE(yyjson_arr_size(j.get("annotations")) == 1);
    yyjson_val* a = yyjson_arr_get(j.get("annotations"), 0);
    CHECK(yyjson_get_num(yyjson_obj_get(a, "area")) == 12);
    yyjson_val* box = yyjson_obj_get(a, "bbox");
    CHECK(yyjson_get_num(yyjson_arr_get(box, 0)) == 2);
    CHECK(yyjson_get_num(yyjson_arr_get(box, 2)) == 4);
    yyjson_val* seg = yyjson_obj_get(a, "segmentation");
    REQUIRE(yyjson_arr_size(seg) == 1);
    CHECK(yyjson_arr_size(yyjson_arr_get(seg, 0)) == 2 * (4 + 6));
    CHECK(std::string(yyjson_get_str(yyjson_obj_get(a, "feature_id"))) == "a");
}

TEST_CASE("COCO: tiles cut the annotations, skip empty tiles, and name themselves by position") {
    const Document doc = slide10(square("a", 1, 1, 4, 4, "t") + "," + square("b", 3, 3, 7, 4, "t"));
    CocoOptions o;
    o.tileSize = 5;
    o.imageName = "s.png";
    FormatWriteResult w = writeCoco(doc, o);
    Json j(w.text);
    REQUIRE(yyjson_arr_size(j.get("images")) == 2);  // the bottom tiles are empty
    CHECK(std::string(yyjson_get_str(yyjson_obj_get(yyjson_arr_get(j.get("images"), 1), "file_name"))) == "s_5_0.png");
    double total = 0;
    size_t i, n;
    yyjson_val* a;
    yyjson_arr_foreach(j.get("annotations"), i, n, a) total += yyjson_get_num(yyjson_obj_get(a, "area"));
    CHECK(total == doctest::Approx(9 + 4));
    CHECK(yyjson_arr_size(j.get("annotations")) == 3);
    o.emptyTiles = true;
    w = writeCoco(doc, o);
    Json k(w.text);
    CHECK(yyjson_arr_size(k.get("images")) == 4);
    o.tileOverlap = 5;
    CHECK_THROWS_AS(writeCoco(doc, o), std::invalid_argument);
}

TEST_CASE("COCO: lines and points reported; options from JSON") {
    const std::string line = "{\"type\":\"Feature\",\"id\":\"l1\",\"geometry\":{\"type\":\"LineString\",\"coordinates\":"
                             "[[0,5],[10,5]]},\"properties\":{}}";
    const FormatWriteResult w = writeCoco(slide10(line));
    REQUIRE(w.drops.size() == 1);
    CHECK(w.drops[0].what == "line");
    const CocoOptions o = cocoOptionsFromJson(R"({"tile_size": 512, "label_by": "layer", "labels": ["a"], "region": [1, 2, 3, 4]})");
    CHECK(o.tileSize == 512);
    CHECK(o.labels.by == LabelBy::Layer);
    CHECK(o.labels.names == std::vector<std::string>{"a"});
    REQUIRE(o.region);
    CHECK(o.region->x1 == 4);
    CHECK_THROWS_AS(cocoOptionsFromJson(R"({"tile": 512})"), std::invalid_argument);
    bool png = false;
    CHECK(maskOptionsFromJson(R"({"png": true, "line_width": 3})", &png).lineWidth == 3);
    CHECK(png);
    CHECK_THROWS_AS(maskOptionsFromJson(R"({"png": true})"), std::invalid_argument);
}

TEST_CASE("COCO and masks: a coordinate beyond the geometry's range is reported, not wrapped") {
    const std::string far = "{\"type\":\"Feature\",\"id\":\"far\",\"geometry\":{\"type\":\"Polygon\",\"coordinates\":"
                            "[[[0,0],[1e300,0],[0,5],[0,0]]]},\"properties\":{}}";
    const std::string line = "{\"type\":\"Feature\",\"id\":\"farline\",\"geometry\":{\"type\":\"LineString\","
                             "\"coordinates\":[[0,5],[-1e300,5]]},\"properties\":{}}";
    const Document doc = slide10(far + "," + line + "," + square("ok", 2, 2, 6, 6, "t"));
    const FormatWriteResult w = writeCoco(doc);
    REQUIRE(w.drops.size() == 2);
    CHECK(w.drops[0].where == "far");
    CHECK(w.drops[0].what == "out of range");
    Json j(w.text);
    CHECK(yyjson_arr_size(j.get("annotations")) == 1);
    MaskOptions o;
    o.lineWidth = 2;
    const Mask m = rasterize(doc, o);  // the polygon is still filled (scanlines need no geometry), under L
    CHECK(count(m, 1) == 16);  // "t", a declared class, then "L"
    CHECK(count(m, 2) > 0);
    bool lineDropped = false;
    for (const Drop& d : m.drops) lineDropped |= d.where == "farline" && d.what == "out of range";
    CHECK(lineDropped);
}
