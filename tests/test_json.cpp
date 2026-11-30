// The reader's leniency and the writer's form, rule by rule from model.md.
#include <string>

#include "doctest.h"
#include "wsiannotations/json.hpp"

using namespace wsiannotations;

namespace {

ReadResult read(const std::string& s, ReadOptions o = {}) { return readJson(s, o); }

const Feature& onlyFeature(const ReadResult& r) {
    REQUIRE(r.document.layers.size() == 1);
    REQUIRE(r.document.layers[0].features.size() == 1);
    return r.document.layers[0].features[0];
}

bool hasIssue(const ReadResult& r, const std::string& code) {
    for (const Issue& i : r.issues)
        if (i.code == code) return true;
    return false;
}

std::string doc(const std::string& features) {
    return R"({"wsiAnnotations":{"version":"1.0"},"layers":[{"id":"l","features":[)" + features + "]}]}";
}

const char* square = R"({"type":"Polygon","coordinates":[[[0,0],[10,0],[10,10],[0,10],[0,0]]]})";

std::string feature(const std::string& id, const std::string& props = "{}", const std::string& geom = square) {
    std::string s = R"({"type":"Feature",)";
    if (!id.empty()) s += R"("id":)" + id + ",";
    return s + R"("geometry":)" + geom + R"(,"properties":)" + props + "}";
}

}  // namespace

TEST_CASE("open rings are closed") {
    auto r = read(doc(feature(R"("a")", "{}", R"({"type":"Polygon","coordinates":[[[0,0],[10,0],[10,10]]]})")));
    const auto& ring = onlyFeature(r).geometry.parts[0][0];
    CHECK(ring.size() == 4);
    CHECK(ring.front() == ring.back());
}

TEST_CASE("a third coordinate is ignored") {
    auto r = read(doc(feature(R"("a")", "{}", R"({"type":"Point","coordinates":[1,2,3]})")));
    CHECK(onlyFeature(r).geometry.parts[0][0][0] == geometry::Point{1, 2});
}

TEST_CASE("numeric ids become strings") {
    CHECK(onlyFeature(read(doc(feature("17")))).id == "17");
    CHECK(onlyFeature(read(doc(feature("1.5")))).id == "1.5");
}

TEST_CASE("missing ids are generated in wsi-viewer's style") {
    const std::string id = onlyFeature(read(doc(feature("")))).id;
    CHECK(id.rfind("polygon_", 0) == 0);
    CHECK(id.size() > 8);
}

TEST_CASE("duplicate ids: the first keeps it, the later one is re-id'd and reported") {
    auto r = read(doc(feature(R"("a")") + "," + feature(R"("a")")));
    const auto& fs = r.document.layers[0].features;
    REQUIRE(fs.size() == 2);
    CHECK(fs[0].id == "a");
    CHECK(fs[1].id != "a");
    CHECK(hasIssue(r, "duplicate-id"));
}

TEST_CASE("ids are unique across layers") {
    auto r = read(R"({"layers":[{"id":"l1","features":[)" + feature(R"("a")") + R"(]},{"id":"l2","features":[)" +
                  feature(R"("a")") + "]}]}");
    CHECK(r.document.layers[1].features[0].id != "a");
}

TEST_CASE("features without usable geometry are skipped and reported") {
    auto r = read(doc(feature(R"("gc")", "{}", R"({"type":"GeometryCollection","geometries":[]})") + "," +
                      feature(R"("null")", "{}", "null") + "," +
                      feature(R"("short")", "{}", R"({"type":"LineString","coordinates":[[0,0]]})") + "," +
                      feature(R"("ok")")));
    CHECK(r.document.layers[0].features.size() == 1);
    CHECK(r.document.layers[0].features[0].id == "ok");
    CHECK(r.issues.size() == 3);
}

TEST_CASE("feature colors become [r, g, b]") {
    auto props = [](const std::string& color) {
        return onlyFeature(read(doc(feature(R"("a")", R"({"color":)" + color + "}")))).properties;
    };
    CHECK(props(R"("#c83232")") == R"({"color":[200,50,50]})");
    CHECK(props("[200,50,50,255]") == R"({"color":[200,50,50]})");
    CHECK(props("-65536") == R"({"color":[255,0,0]})");  // QuPath's packed ARGB
    CHECK(props("[1,2,3]") == R"({"color":[1,2,3]})");
}

TEST_CASE("a class named by a feature but not listed is added to the end of the list") {
    auto r = read(R"({"classes":[{"name":"A","color":"#010203"}],"layers":[{"id":"l","features":[)" +
                  feature(R"("f")", R"({"classification":{"name":"B","color":[4,5,6]}})") + "]}]}");
    REQUIRE(r.document.classes.size() == 2);
    CHECK(r.document.classes[1].name == "B");
    CHECK(r.document.classes[1].color == Rgb{4, 5, 6});
}

TEST_CASE("GeoJSON inputs go in one layer named after the file") {
    ReadOptions o;
    o.name = "slide.geojson";
    auto fc = read(R"({"type":"FeatureCollection","features":[)" + feature(R"("a")") + "]}", o);
    CHECK(fc.document.layers.size() == 1);
    CHECK(fc.document.layers[0].name == "slide.geojson");
    CHECK(read("[" + feature(R"("a")") + "]").document.layers[0].features.size() == 1);
    CHECK(read(feature(R"("a")")).document.layers[0].features.size() == 1);
}

TEST_CASE("versions") {
    CHECK(read(R"({"layers":[]})").document.version == "1.0");
    CHECK(read(R"({"wsiAnnotations":{"version":"1.3"},"layers":[]})").document.version == "1.3");
    const std::string two = R"({"wsiAnnotations":{"version":"2.0"},"layers":[]})";
    CHECK_THROWS_AS(read(two), ReadError);
    ReadOptions best;
    best.bestEffortNewerMajor = true;
    CHECK(hasIssue(read(two, best), "newer-version"));
}

TEST_CASE("out-of-range layer and slide values are clamped or dropped, and reported") {
    auto r = read(R"({"slide":{"width":0,"height":100},"layers":[{"id":"l","fillOpacity":1.5,"opacity":-1,"features":[]}]})");
    CHECK(r.document.layers[0].fillOpacity == 1);
    CHECK(r.document.layers[0].opacity == 0);
    CHECK(!r.document.slide->width);
    CHECK(*r.document.slide->height == 100);
    CHECK(r.issues.size() == 3);
}

TEST_CASE("not JSON, or not a document") {
    CHECK_THROWS_AS(read("{"), ReadError);
    CHECK_THROWS_AS(read("42"), ReadError);
    CHECK_THROWS_AS(read(R"({"hello":1})"), ReadError);
}

TEST_CASE("unknown keys survive a round trip") {
    const std::string in = R"({"wsiAnnotations":{"version":"1.0","future":1},"app":{"x":[1,2]},"layers":[)"
                           R"({"id":"l","mine":"yes","features":[{"type":"Feature","id":"f","bbox":[0,0,1,1],)"
                           R"("geometry":{"type":"Point","coordinates":[1,2]},"properties":{"u":{"v":[true,null]}}}]}]})";
    const std::string out = writeJson(read(in).document);
    for (const char* piece : {R"("future":1)", R"("app":{"x":[1,2]})", R"("mine":"yes")", R"("bbox":[0,0,1,1])",
                              R"("properties":{"u":{"v":[true,null]}})"})
        CHECK_MESSAGE(out.find(piece) != std::string::npos, piece);
}

TEST_CASE("the writer's form") {
    Document d;
    Layer l;
    l.id = "l";
    l.name = "L";
    Feature f;
    f.id = "f";
    f.geometry = readGeometry(square);
    l.features.push_back(f);
    d.layers.push_back(l);
    Class c;
    c.name = "C";
    c.color = {1, 2, 3};
    d.classes.push_back(c);
    const std::string out = writeJson(d);
    CHECK(out.find(R"("wsiAnnotations":{"version":"1.0","writer":{"name":"wsiannotations")") == 1);
    CHECK(out.find(R"("color":"#ff0000","fillOpacity":0.3,"strokeWidth":2,"opacity":1,"visible":true,"type":"canvas")") !=
          std::string::npos);
    CHECK(out.find(R"("locked")") == std::string::npos);  // only when true
    CHECK(out.find(R"({"name":"C","color":"#010203"})") != std::string::npos);  // visible only when false
    CHECK(out.find(R"("features":{"type":"FeatureCollection","features":[)") != std::string::npos);
    CHECK(out.find("[[[0,0],[10,0],[10,10],[0,10],[0,0]]]") != std::string::npos);  // integers stay integers
}

TEST_CASE("geometry text round trip, every type") {
    for (const char* g : {
             R"({"type":"Point","coordinates":[1.5,-2]})",
             R"({"type":"LineString","coordinates":[[0,0],[1,1]]})",
             R"({"type":"Polygon","coordinates":[[[0,0],[1,0],[1,1],[0,0]]]})",
             R"({"type":"MultiPoint","coordinates":[[0,0],[1,1]]})",
             R"({"type":"MultiLineString","coordinates":[[[0,0],[1,1]],[[2,2],[3,3]]]})",
             R"({"type":"MultiPolygon","coordinates":[[[[0,0],[1,0],[1,1],[0,0]]],[[[5,5],[6,5],[6,6],[5,5]]]]})",
         })
        CHECK(writeGeometry(readGeometry(g)) == g);
}
