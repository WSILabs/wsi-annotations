// The reader's leniency and the writer's form, rule by rule from model.md.
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <string>

#include "doctest.h"
#include "wsiannotations/formats.hpp"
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

TEST_CASE("feature colors become #rrggbb") {
    auto props = [](const std::string& color) {
        return onlyFeature(read(doc(feature(R"("a")", R"({"color":)" + color + "}")))).properties;
    };
    CHECK(props(R"("#c83232")") == R"({"color":"#c83232"})");
    CHECK(props(R"("#C83232")") == R"({"color":"#c83232"})");
    CHECK(props("[200,50,50,255]") == R"({"color":"#c83232"})");
    CHECK(props("-65536") == R"({"color":"#ff0000"})");  // QuPath's packed ARGB
    CHECK(props("[1,2,3]") == R"({"color":"#010203"})");
}

TEST_CASE("defined properties out of type or range are repaired or dropped, and reported") {
    auto check = [](const std::string& in, const std::string& want, const char* code) {
        auto r = read(doc(feature(R"("a")", in)));
        CHECK_MESSAGE(onlyFeature(r).properties == want, in);
        if (code) {
            REQUIRE_MESSAGE(r.issues.size() == 1, in);
            CHECK(r.issues[0].code == code);
            CHECK(r.issues[0].path.find("/layers/0/features/0/properties/") == 0);
        } else {
            CHECK_MESSAGE(r.issues.empty(), in);
        }
    };
    // timestamps: to UTC with milliseconds
    check(R"({"created":"2026-11-29T15:04:05Z"})", R"({"created":"2026-11-29T15:04:05.000Z"})", "property-repaired");
    check(R"({"created":"2026-11-29T15:04:05.123456Z"})", R"({"created":"2026-11-29T15:04:05.123Z"})", "property-repaired");
    check(R"({"created":"2026-11-29T23:30:00+02:00"})", R"({"created":"2026-11-29T21:30:00.000Z"})", "property-repaired");
    check(R"({"created":"2026-01-01T01:00:00.5+0300"})", R"({"created":"2025-12-31T22:00:00.500Z"})", "property-repaired");
    check(R"({"created":"2026-11-29"})", R"({"created":"2026-11-29T00:00:00.000Z"})", "property-repaired");
    check(R"({"created":"2026-11-29 15:04"})", R"({"created":"2026-11-29T15:04:00.000Z"})", "property-repaired");
    check(R"({"created":"2026-11-29T15:04:05.123Z"})", R"({"created":"2026-11-29T15:04:05.123Z"})", nullptr);
    check(R"({"created":"2026-02-30T00:00:00Z"})", "{}", "property-dropped");
    check(R"({"created":"yesterday"})", "{}", "property-dropped");
    // numbers: clamped to their range; a number written as a string is read
    check(R"({"arrowSize":50})", R"({"arrowSize":30})", "property-repaired");
    check(R"({"markerSize":1})", R"({"markerSize":4})", "property-repaired");
    check(R"({"fillOpacity":"0.5"})", R"({"fillOpacity":0.5})", "property-repaired");
    check(R"({"strokeWidth":-2})", R"({"strokeWidth":0})", "property-repaired");
    check(R"({"radius":0})", "{}", "property-dropped");
    check(R"({"arrowSize":"big"})", "{}", "property-dropped");
    // enums: the right case, else dropped
    check(R"({"shape":"Ellipse"})", R"({"shape":"ellipse"})", "property-repaired");
    check(R"({"shape":"circle"})", "{}", "property-dropped");
    check(R"({"objectType":"cell"})", "{}", "property-dropped");
    // strings and booleans
    check(R"({"name":42})", R"({"name":"42"})", "property-repaired");
    check(R"({"name":{"x":1}})", "{}", "property-dropped");
    check(R"({"isLocked":"true"})", R"({"isLocked":true})", "property-repaired");
    check(R"({"isLocked":0})", R"({"isLocked":false})", "property-repaired");
    // classification
    check(R"({"classification":"Tumor"})", R"({"classification":{"name":"Tumor"}})", "property-repaired");
    check(R"({"classification":{"color":[1,2,3]}})", "{}", "property-dropped");
    check(R"({"classification":{"name":"T","color":"nope"}})", R"({"classification":{"name":"T"}})", "property-dropped");
    // colors in an accepted form are rewritten quietly; others dropped
    check(R"({"color":[10,11,12]})", R"({"color":"#0a0b0c"})", nullptr);
    check(R"({"color":"#0a0b0c"})", R"({"color":"#0a0b0c"})", nullptr);
    // a classification's color goes to the class list (a class added), not kept on the feature
    check(R"({"classification":{"name":"T","color":[1,2,3]}})", R"({"classification":{"name":"T"}})", nullptr);
    check(R"({"color":[300,0,0]})", "{}", "property-dropped");
    // unknown properties are never touched
    check(R"({"created2":"whenever","shape_":"circle"})", R"({"created2":"whenever","shape_":"circle"})", nullptr);
}

namespace {

// A ring as openscope-qt draws circles and ellipses: 128 segments, with the true shape's area.
std::string ellipseGeometry(double cx, double cy, double rx, double ry) {
    const double pi = 3.14159265358979323846;
    const double k = std::sqrt(2 * pi / (128 * std::sin(2 * pi / 128)));
    std::string s = R"({"type":"Polygon","coordinates":[[)";
    for (int i = 0; i <= 128; ++i) {
        const double t = 2 * pi * (i % 128) / 128;
        if (i) s += ",";
        s += "[" + std::to_string(cx + std::cos(t) * rx * k) + "," + std::to_string(cy + std::sin(t) * ry * k) + "]";
    }
    return s + "]]}";
}

}  // namespace

TEST_CASE("shape \"circle\" becomes the radius hint, or an ellipse, when the ring fits") {
    auto props = [](const std::string& geom, const std::string& p) {
        auto r = read(doc(feature(R"("a")", p, geom)));
        REQUIRE(r.issues.size() == 1);
        return std::make_pair(onlyFeature(r).properties, r.issues[0].code);
    };
    auto [circle, code1] = props(ellipseGeometry(500, 500, 50, 50), R"({"shape":"circle"})");
    CHECK(code1 == "property-repaired");
    REQUIRE(circle.rfind(R"({"radius":)", 0) == 0);
    CHECK(std::stod(circle.substr(10)) == doctest::Approx(50).epsilon(1e-6));

    auto [ellipse, code2] = props(ellipseGeometry(500, 500, 80, 40), R"({"shape":"Circle"})");
    CHECK(code2 == "property-repaired");
    CHECK(ellipse == R"({"shape":"ellipse"})");

    auto [notRound, code3] = props(square, R"({"shape":"circle"})");
    CHECK(code3 == "property-dropped");
    CHECK(notRound == "{}");

    auto [both, code4] = props(ellipseGeometry(0, 0, 10, 10), R"({"shape":"circle","radius":10})");
    CHECK(code4 == "property-dropped");
    CHECK(both == R"({"radius":10})");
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

TEST_CASE("Aperio: a LineColor out of range is reported, not undefined (found by fuzzing)") {
    const std::string xml = R"(<Annotations><Annotation Id="1" LineColor="677777777777777777777777777777777777777777777777777"><Regions/></Annotation></Annotations>)";
    const ReadResult r = readAperio(xml);
    REQUIRE(r.document.layers.size() == 1);
    CHECK(r.document.layers[0].color == Rgb{255, 0, 0});
    CHECK(r.issues.size() == 1);
    CHECK(r.issues[0].code == "bad-color");
}

// ---- vendor writers ----

namespace {

std::string slurpFile(const char* path) {
    std::ifstream f(path, std::ios::binary);
    REQUIRE(f.good());
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

std::set<std::string> dropKinds(const FormatWriteResult& w) {
    std::set<std::string> out;
    for (const Drop& d : w.drops) out.insert(d.where + ":" + d.what);
    return out;
}

}  // namespace

TEST_CASE("Aperio: holes go out as negative regions and come back as holes; class and color as columns") {
    const std::string in = R"({"layers":[{"id":"l","features":[{"type":"Feature","id":"donut",)"
                           R"("geometry":{"type":"Polygon","coordinates":[[[0,0],[30,0],[30,30],[0,30],[0,0]],[[10,10],[20,10],[20,20],[10,20],[10,10]]]},)"
                           R"("properties":{"name":"tumor","classification":{"name":"Tumor"},"color":[200,50,50]}}]}]})";
    const Document doc = readJson(in).document;
    const FormatWriteResult w = writeAperio(doc);
    CHECK(w.text.find("NegativeROA=\"1\"") != std::string::npos);
    CHECK(w.text.find("Name=\"Class\"") != std::string::npos);
    const ReadResult back = readAperio(w.text);
    REQUIRE(back.document.layers.size() == 1);
    REQUIRE(back.document.layers[0].features.size() == 1);
    const Feature& f = back.document.layers[0].features[0];
    CHECK(f.geometry.parts[0].size() == 2);  // the hole is back
    CHECK(f.properties.find(R"("classification":{"name":"Tumor"})") != std::string::npos);
    CHECK(f.properties.find(R"("color":"#c83232")") != std::string::npos);
    CHECK(f.properties.find(R"("name":"tumor")") != std::string::npos);
}

TEST_CASE("Writers report what each format can't hold: the every-key document") {
    const Document doc = readJson(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/schema/tests/valid/every-key.json")).document;
    const std::set<std::string> aperio = dropKinds(writeAperio(doc));
    CHECK(aperio.count("document:classes"));
    CHECK(aperio.count("document:properties"));  // the "openscope" key
    CHECK(aperio.count("polygon_1:properties"));  // description, created, isLocked, ...
    CHECK(aperio.count("square_1:shape hint"));
    CHECK(aperio.count("circle_1:shape hint"));
    CHECK(aperio.count("layer_1:provenance"));
    for (const auto& d : aperio) MESSAGE(d);
    const std::set<std::string> ndpa = dropKinds(writeNdpa(doc));
    CHECK(ndpa.count("document:classes"));
    CHECK(ndpa.count("document:layers"));
    CHECK(ndpa.count("polygon_1:holes"));
    CHECK(ndpa.count("layer_1:provenance"));
    for (const auto& d : ndpa) MESSAGE(d);
}

TEST_CASE("NDPA writing needs the slide's geometry") {
    Document d;
    d.layers.push_back(Layer{});
    CHECK_THROWS_AS(writeNdpa(d), ReadError);
}

TEST_CASE("HALO and Aperio XML share <Annotations>; their vertices tell them apart") {
    CHECK(detectFormat("<Annotations><Annotation><Regions><Region><Vertices><V X=\"1\" Y=\"2\"/>") == Format::Halo);
    CHECK(detectFormat("<Annotations><Annotation><Regions><Region><Vertices><Vertex X=\"1\" Y=\"2\"/>") ==
          Format::Aperio);
    CHECK(detectFormat("<Annotations MicronsPerPixel=\"0.5\"/>") == Format::Aperio);
    CHECK(std::string(formatName(Format::Halo)) == "halo");
}

TEST_CASE("HALO: a Polygon is an area, closed or not; 2 vertices a line; numbered ids") {
    const std::string xml = R"(<Annotations>
  <Annotation Name="" Visible="False" LineColor="65280"><Regions>
    <Region Type="Polygon" HasEndcaps="0" NegativeROA="0"><Vertices>
      <V X="0" Y="0"/><V X="10" Y="0"/><V X="10" Y="10"/><V X="0" Y="0"/></Vertices></Region>
    <Region Type="Polygon" HasEndcaps="0" NegativeROA="0"><Vertices>
      <V X="0" Y="0"/><V X="10" Y="0"/><V X="10" Y="10"/></Vertices></Region>
    <Region Type="Pin" HasEndcaps="0" NegativeROA="0"><Vertices><V X="3" Y="4"/></Vertices></Region>
    <Region Type="Polygon" HasEndcaps="0" NegativeROA="0"><Vertices><V X="0" Y="0"/><V X="5" Y="5"/></Vertices></Region>
  </Regions></Annotation></Annotations>)";
    const ReadResult r = readAnnotations(xml);
    REQUIRE(r.document.layers.size() == 1);
    const Layer& l = r.document.layers[0];
    CHECK(l.id == "halo_1");
    CHECK(l.name == "Layer 1");
    CHECK_FALSE(l.visible);
    CHECK(l.color.g == 255);
    REQUIRE(l.features.size() == 4);
    CHECK(l.features[0].geometry.type == GeometryType::Polygon);
    CHECK(l.features[1].geometry.type == GeometryType::Polygon);  // unclosed: HALO measures it closed
    CHECK(l.features[1].geometry.parts[0][0].size() == 4);         // the reader closes it
    CHECK(l.features[2].geometry.type == GeometryType::Point);
    CHECK(l.features[2].id == "halo_1_3");
    CHECK(l.features[3].geometry.type == GeometryType::LineString);
}

TEST_CASE("Writers write coordinates as plain decimals, never with an exponent") {
    const Document doc = readJson(R"({"layers":[{"id":"l","features":[{"type":"Feature","id":"p",)"
                                  R"("geometry":{"type":"LineString","coordinates":[[1e-7,2.5e20],[3,4]]},"properties":{}}]}]})")
                             .document;
    const std::string xml = writeAperio(doc).text;
    CHECK(xml.find("X=\"0.0000001\"") != std::string::npos);
    CHECK(xml.find("Y=\"250000000000000000000\"") != std::string::npos);
    CHECK(xml.find("e-") == std::string::npos);
    CHECK(xml.find("e+") == std::string::npos);
}

TEST_CASE("Aperio: freehand rings repeat their first vertex, since ImageScope doesn't join them") {
    // A triangle with a triangular hole, from GeoJSON (no unclosed hint): both closed.
    const Document doc = readJson(R"({"layers":[{"id":"l","features":[{"type":"Feature","id":"p",)"
                                  R"("geometry":{"type":"Polygon","coordinates":[[[0,0],[100,0],[0,100],[0,0]],)"
                                  R"([[10,10],[40,10],[10,40],[10,10]]]},"properties":{}}]}]})")
                             .document;
    const std::string xml = writeAperio(doc).text;
    auto count = [&](const std::string& s) {
        size_t n = 0;
        for (size_t at = xml.find(s); at != std::string::npos; at = xml.find(s, at + 1)) ++n;
        return n;
    };
    CHECK(count("<Vertex X=\"0\" Y=\"0\"") == 2);
    CHECK(count("<Vertex X=\"10\" Y=\"10\"") == 2);
    // Read back, it's the same polygon: the reader takes a repeated vertex as the ring's closure.
    const Document back = readAperio(xml).document;
    CHECK(back.layers[0].features[0].geometry.parts[0][0].size() == 4);
    CHECK(back.layers[0].features[0].geometry.parts[0][1].size() == 4);
    CHECK(back.layers[0].features[0].properties.find("unclosed") == std::string::npos);
}

TEST_CASE("Aperio: ImageScope's Description column is the feature's description, both ways") {
    const std::string xml = R"(<Annotations MicronsPerPixel="0.5"><Annotation Id="1"><Regions><RegionAttributeHeaders>)"
                            R"(<AttributeHeader Id="9998" Name="Text"/><AttributeHeader Id="1" Name="Description"/>)"
                            R"(</RegionAttributeHeaders><Region Id="1" Type="5" Text="a pin"><Attributes>)"
                            R"(<Attribute Name="1" Id="0" Value="what it marks"/></Attributes>)"
                            R"(<Vertices><Vertex X="1" Y="2"/></Vertices></Region></Regions></Annotation></Annotations>)";
    const ReadResult r = readAperio(xml);
    CHECK(r.document.layers[0].features[0].properties.find(R"("description":"what it marks")") != std::string::npos);
    // From GeoJSON: written in the Description column, and read back.
    const Document doc = readJson(R"({"layers":[{"id":"l","features":[{"type":"Feature","id":"p",)"
                                  R"("geometry":{"type":"Point","coordinates":[1,2]},"properties":{"description":"note"}}]}]})")
                             .document;
    const FormatWriteResult w = writeAperio(doc);
    CHECK(w.text.find(R"(Name="1" Id="0" Value="note")") != std::string::npos);
    CHECK(readAperio(w.text).document.layers[0].features[0].properties.find(R"("description":"note")") != std::string::npos);
}

TEST_CASE("unclosed: areas drawn open are read as such, and written back open") {
    // ImageScope: an open pen region, a closed one, and an open negative region inside the
    // closed one (a hole, ring 1).
    const std::string xml = R"(<Annotations MicronsPerPixel="0.5"><Annotation Id="1"><Regions>)"
                            R"(<Region Id="1" Type="0" NegativeROA="0"><Vertices><Vertex X="0" Y="0"/><Vertex X="100" Y="0"/>)"
                            R"(<Vertex X="100" Y="100"/></Vertices></Region>)"
                            R"(<Region Id="2" Type="0" NegativeROA="0"><Vertices><Vertex X="200" Y="0"/><Vertex X="400" Y="0"/>)"
                            R"(<Vertex X="400" Y="200"/><Vertex X="200" Y="0"/></Vertices></Region>)"
                            R"(<Region Id="3" Type="0" NegativeROA="1"><Vertices><Vertex X="300" Y="20"/><Vertex X="380" Y="20"/>)"
                            R"(<Vertex X="380" Y="100"/></Vertices></Region>)"
                            R"(</Regions></Annotation></Annotations>)";
    const ReadResult r = readAperio(xml);
    REQUIRE(r.document.layers[0].features.size() == 2);
    CHECK(r.document.layers[0].features[0].properties.find(R"("unclosed":[0])") != std::string::npos);
    CHECK(r.document.layers[0].features[1].properties.find(R"("unclosed":[1])") != std::string::npos);
    // Written back, each ring as it was drawn: 3, 4 and 3 vertices.
    const std::string out = writeAperio(r.document).text;
    size_t at = 0;
    std::vector<size_t> counts;
    while ((at = out.find("<Vertices>", at)) != std::string::npos) {
        const size_t end = out.find("</Vertices>", at);
        size_t n = 0;
        for (size_t v = out.find("<Vertex ", at); v != std::string::npos && v < end; v = out.find("<Vertex ", v + 1)) ++n;
        counts.push_back(n);
        at = end;
    }
    CHECK(counts == std::vector<size_t>{3, 4, 3});

    // HALO: a polygon drawn open and one drawn closed.
    const std::string halo = R"(<Annotations><Annotation Name="a" LineColor="255" Visible="True"><Regions>)"
                             R"(<Region Type="Polygon" NegativeROA="0"><Vertices><V X="0" Y="0"/><V X="100" Y="0"/><V X="100" Y="100"/></Vertices></Region>)"
                             R"(<Region Type="Polygon" NegativeROA="0"><Vertices><V X="200" Y="0"/><V X="300" Y="0"/><V X="300" Y="100"/><V X="200" Y="0"/></Vertices></Region>)"
                             R"(</Regions></Annotation></Annotations>)";
    const ReadResult h = readHalo(halo);
    CHECK(h.document.layers[0].features[0].properties.find(R"("unclosed":[0])") != std::string::npos);
    CHECK(h.document.layers[0].features[1].properties.find("unclosed") == std::string::npos);
    // Formats with no open areas write it closed, and say so.
    CHECK(dropKinds(writeAsap(h.document)).count("halo_1_1:shape hint"));
    CHECK(!dropKinds(writeAsap(h.document)).count("halo_1_2:shape hint"));
}

TEST_CASE("unclosed: what isn't a ring number is repaired away; a ring the polygon lacks is kept") {
    auto read = [](const std::string& geometry, const std::string& hint) {
        return readJson(R"({"layers":[{"id":"l","features":[{"type":"Feature","id":"p","geometry":)" + geometry +
                        R"(,"properties":{"unclosed":)" + hint + "}}]}]}");
    };
    const std::string box = R"({"type":"Polygon","coordinates":[[[0,0],[9,0],[9,9],[0,9],[0,0]],[[1,1],[2,1],[2,2],[1,1]]]})";
    ReadResult r = read(box, "[1,0]");
    CHECK(r.document.layers[0].features[0].properties == R"({"unclosed":[0,1]})");
    REQUIRE(r.issues.size() == 1);
    CHECK(r.issues[0].code == "property-repaired");
    r = read(box, R"([0,0,5,"x",-1])");
    CHECK(r.document.layers[0].features[0].properties == R"({"unclosed":[0,5]})");
    r = read(box, "[1]");
    CHECK(r.document.layers[0].features[0].properties == R"({"unclosed":[1]})");
    CHECK(r.issues.empty());
    // Like other hints, one that doesn't fit is kept and ignored: writers close every ring.
    r = read(R"({"type":"LineString","coordinates":[[0,0],[1,1]]})", "[0]");
    CHECK(r.document.layers[0].features[0].properties == R"({"unclosed":[0]})");
    CHECK(r.issues.empty());
    r = read(box, "true");
    CHECK(r.document.layers[0].features[0].properties == "{}");
    REQUIRE(r.issues.size() == 1);
    CHECK(r.issues[0].code == "property-dropped");
}

TEST_CASE("QuPath GeoJSON: an invalid polygon is written as makeValid reads it; plain GeoJSON keeps it") {
    // A bow tie (crosses itself), drawn open in ImageScope.
    const Document doc = readJson(R"({"layers":[{"id":"l","features":[{"type":"Feature","id":"b",)"
                                  R"("geometry":{"type":"Polygon","coordinates":[[[0,0],[10,10],[10,0],[0,10],[0,0]]]},)"
                                  R"("properties":{"unclosed":[0]}}]}]})")
                             .document;
    const FormatWriteResult q = writeQupath(doc);
    CHECK(q.text.find("\"MultiPolygon\"") != std::string::npos);
    CHECK(q.text.find("unclosed") == std::string::npos);
    CHECK(dropKinds(q).count("b:geometry"));
    const FormatWriteResult g = writeGeojson(doc);
    CHECK(g.text.find("\"MultiPolygon\"") == std::string::npos);
    CHECK(!dropKinds(g).count("b:geometry"));
    // Past the geometry's range it can't be checked: written as drawn, without throwing.
    const Document huge = readJson(R"({"layers":[{"id":"l","features":[{"type":"Feature","id":"h",)"
                                   R"("geometry":{"type":"Polygon","coordinates":[[[0,0],[1e300,1e300],[1e300,0],[0,1e300],[0,0]]]},)"
                                   R"("properties":{}}]}]})")
                              .document;
    CHECK_NOTHROW(writeQupath(huge));
}

TEST_CASE("ASAP and NDPA: holes become polygons of their own, or with skipNegative are left out") {
    // A square with a hole, named and colored, and a negative feature beside it.
    const Document doc = readJson(R"({"layers":[{"id":"l","features":[)"
                                  R"({"type":"Feature","id":"p","geometry":{"type":"Polygon","coordinates":[[[0,0],[90,0],[90,90],[0,90],[0,0]],)"
                                  R"([[10,10],[20,10],[20,20],[10,20],[10,10]]]},"properties":{"name":"sq","color":[1,2,3]}},)"
                                  R"({"type":"Feature","id":"n","geometry":{"type":"Polygon","coordinates":[[[100,0],[120,0],[120,20],[100,0]]]},)"
                                  R"("properties":{"negative":true}}]}]})")
                             .document;
    auto count = [](const std::string& text, const std::string& s) {
        size_t n = 0;
        for (size_t at = text.find(s); at != std::string::npos; at = text.find(s, at + 1)) ++n;
        return n;
    };
    FormatWriteResult w = writeAsap(doc);
    CHECK(count(w.text, "<Annotation ") == 3);  // the square, its hole, the negative feature
    CHECK(w.text.find(R"x(Name="sq (hole)")x") != std::string::npos);
    CHECK(dropKinds(w).count("p:holes"));
    CHECK(dropKinds(w).count("n:negative"));
    w = writeAsap(doc, true);
    CHECK(count(w.text, "<Annotation ") == 1);
    CHECK(dropKinds(w).count("p:holes"));
    CHECK(dropKinds(w).count("n:negative"));

    Document onSlide = doc;
    Slide s;
    s.width = s.height = 1000;
    s.mppX = s.mppY = 0.5;
    s.offsetXnm = s.offsetYnm = 0;
    onSlide.slide = s;
    CHECK(count(writeNdpa(onSlide).text, "<ndpviewstate") == 3);
    CHECK(count(writeNdpa(onSlide, std::nullopt, true).text, "<ndpviewstate") == 1);
}

TEST_CASE("ASAP: nested groups draw in the root group's color; an undefined group is ungrouped") {
    const std::string xml = R"(<?xml version="1.0"?>
<ASAP_Annotations>
  <Annotations>
    <Annotation Name="in child" Type="Spline" PartOfGroup="child" Color="#123456">
      <Coordinates><Coordinate Order="2" X="10" Y="10"/><Coordinate Order="0" X="0" Y="0"/><Coordinate Order="1" X="10" Y="0"/></Coordinates>
    </Annotation>
    <Annotation Name="lost" Type="Dot" PartOfGroup="nowhere" Color="#00ff00">
      <Coordinates><Coordinate Order="0" X="5" Y="5"/></Coordinates>
    </Annotation>
  </Annotations>
  <AnnotationGroups>
    <Group Name="child" PartOfGroup="parent" Color="#0000ff"><Attributes/></Group>
    <Group Name="parent" PartOfGroup="None" Color="#ff0000"><Attributes/></Group>
  </AnnotationGroups>
</ASAP_Annotations>)";
    CHECK(detectFormat(xml) == Format::Asap);
    const ReadResult r = readAnnotations(xml);
    REQUIRE(r.document.layers.size() == 3);  // child, parent, ungrouped
    const Layer& child = r.document.layers[0];
    CHECK(child.name == "child");
    CHECK((child.color.r == 255 && child.color.g == 0 && child.color.b == 0));  // the root group's red
    REQUIRE(child.features.size() == 1);
    const Feature& spline = child.features[0];
    CHECK(spline.geometry.type == GeometryType::Polygon);
    CHECK(spline.geometry.parts[0][0][1].x == 10);  // by Order, not document order
    CHECK(spline.geometry.parts[0][0][1].y == 0);
    CHECK(spline.properties.find(R"("shape":"spline")") != std::string::npos);
    CHECK(spline.properties.find(R"("color")") == std::string::npos);  // drawn in the group's color
    const Layer& ungrouped = r.document.layers[2];
    CHECK(ungrouped.id == "asap_ungrouped");
    REQUIRE(ungrouped.features.size() == 1);
    CHECK(ungrouped.features[0].properties.find(R"("color":"#00ff00")") != std::string::npos);
    bool warned = false;
    for (const Issue& i : r.issues) warned = warned || i.code == "unknown-group";
    CHECK(warned);
}

TEST_CASE("ASAP: writing reports what ASAP can't hold") {
    const std::string in = R"({"classes":[{"name":"Tumor","color":"#ff0000"}],"layers":[
      {"id":"a","name":"None","color":"#00ff00","features":[
        {"type":"Feature","id":"donut","geometry":{"type":"Polygon","coordinates":[[[0,0],[30,0],[30,30],[0,30],[0,0]],[[10,10],[20,10],[20,20],[10,20],[10,10]]]},"properties":{"color":[1,2,3]}},
        {"type":"Feature","id":"path","geometry":{"type":"LineString","coordinates":[[0,0],[5,5],[9,1]]},"properties":{}}]},
      {"id":"b","name":"None","color":"#0000ff","features":[]}]})";
    const FormatWriteResult w = writeAsap(readJson(in).document);
    std::set<std::string> kinds;
    for (const Drop& d : w.drops) kinds.insert(d.where + ":" + d.what);
    CHECK(kinds.count("document:classes"));
    CHECK(kinds.count("donut:holes"));
    CHECK(kinds.count("donut:color"));  // in a group, ASAP draws the group's color
    CHECK(kinds.count("path:open line"));
    CHECK(kinds.count("a:layer name"));  // "None" is ASAP's word for no group
    CHECK(kinds.count("b:layer name"));
    CHECK(w.text.find("Name=\"None (2)\"") != std::string::npos);
    CHECK(w.text.find("Name=\"None (3)\"") != std::string::npos);
    // and it reads back: two groups, the hole gone
    const ReadResult back = readAnnotations(w.text);
    REQUIRE(back.document.layers.size() == 2);
    CHECK(back.document.layers[0].features[0].geometry.parts[0].size() == 1);
}

TEST_CASE("HistomicsTK: detected in every shape DSA uses; colors in every form") {
    const std::string bare = R"({"name":"a","elements":[{"type":"point","center":[1,2,0],"lineColor":"#f80"}]})";
    const std::string record = R"({"_id":"x","annotation":)" + bare + "}";
    CHECK(detectFormat(bare) == Format::Histomicstk);
    CHECK(detectFormat(record) == Format::Histomicstk);
    CHECK(detectFormat("[" + record + "]") == Format::Histomicstk);
    CHECK(detectFormat(R"({"layers":[]})") == Format::Json);
    CHECK(detectFormat(R"({"type":"FeatureCollection","features":[]})") == Format::Geojson);
    CHECK(detectFormat(R"([{"type":"Feature","geometry":null,"properties":{"objectType":"annotation"}}])") ==
          Format::Qupath);
    CHECK(detectFormat(R"({"type":"Feature","geometry":null,"properties":{"object_type":"annotation"}})") ==
          Format::Qupath);
    CHECK(detectFormat(R"({"layers":[{"features":[{"properties":{"objectType":"annotation"}}]}]})") == Format::Json);
    CHECK(std::string(formatName(Format::Histomicstk)) == "histomicstk");

    const std::string colors = R"j({"elements":[
      {"type":"point","center":[0,0,0],"lineColor":"#f80"},
      {"type":"point","center":[0,0,0],"lineColor":"#ff8800cc","fillColor":"rgba(1, 2, 3, .5)"},
      {"type":"point","center":[0,0,0],"lineColor":"rgb(10,20,30)","fillColor":"#0000"},
      {"type":"point","center":[0,0,0],"lineColor":"red"}]})j";
    const ReadResult r = readAnnotations(colors);
    REQUIRE(r.document.layers.size() == 1);
    const auto& fs = r.document.layers[0].features;
    REQUIRE(fs.size() == 4);
    CHECK(fs[0].properties.find(R"("color":"#ff8800")") != std::string::npos);
    CHECK(fs[1].properties.find(R"("color":"#ff8800")") != std::string::npos);
    CHECK(fs[1].properties.find(R"("fillOpacity":0.5)") != std::string::npos);
    CHECK(fs[2].properties.find(R"("color":"#0a141e")") != std::string::npos);
    CHECK(fs[2].properties.find(R"("fillOpacity":0)") != std::string::npos);
    CHECK(fs[3].properties.find(R"("color")") == std::string::npos);  // named colors aren't DSA's
    bool warned = false;
    for (const Issue& i : r.issues) warned = warned || i.code == "bad-color";
    CHECK(warned);
}

TEST_CASE("HistomicsTK: a rotated rectangle turns as large_image turns it (y down)") {
    const std::string in = R"({"elements":[{"type":"rectangle","center":[0,0,0],"width":2,"height":2,"rotation":1.5707963267948966}]})";
    const ReadResult r = readAnnotations(in);
    const auto& ring = r.document.layers[0].features[0].geometry.parts[0][0];
    // The top-left corner (-1, -1) turned +90 degrees: x' = -y, y' = x, so (1, -1).
    CHECK(ring[0].x == doctest::Approx(1));
    CHECK(ring[0].y == doctest::Approx(-1));
    CHECK(r.document.layers[0].features[0].properties.find("shape") == std::string::npos);  // not axis-aligned
}

TEST_CASE("BioImagene: detected apart from Aperio; a negative pen inside a region is its hole; rulers measure") {
    const std::string xml = R"(<?xml version="1.0"?>
<Annotations file="slide.jp2">
  <SlideAnnotation Text="" Voice=""></SlideAnnotation>
  <Annotation LineColor="255"><Regions>
    <Region Type="rtPolyline" regSelected="FALSE"><Text Value="outer"/><Voice Path=""/><Area Value="900"/><Area Microns="1"/>
      <Vertices><Vertex X="0" Y="0"/><Vertex X="30" Y="0"/><Vertex X="30" Y="30"/><Vertex X="0" Y="30"/></Vertices></Region>
    <Region Type="rtNegativePen" regSelected="FALSE"><Text Value="hole"/><Voice Path=""/>
      <Vertices><Vertex X="10" Y="10"/><Vertex X="20" Y="10"/><Vertex X="20" Y="20"/></Vertices></Region>
    <Region Type="rtRuler" regSelected="FALSE"><Text Value=""/><Voice Path=""/>
      <Vertices><Vertex X="0" Y="40"/><Vertex X="50" Y="40"/></Vertices></Region>
  </Regions></Annotation>
</Annotations>)";
    CHECK(detectFormat(xml) == Format::Bioimagene);
    const ReadResult r = readAnnotations(xml);
    REQUIRE(r.document.layers.size() == 1);
    const auto& fs = r.document.layers[0].features;
    REQUIRE(fs.size() == 2);
    CHECK(fs[0].geometry.parts[0].size() == 2);  // the hole
    CHECK(fs[0].properties.find(R"("name":"outer")") != std::string::npos);
    CHECK(fs[0].properties.find(R"("Area":{"Value":"900","Microns":"1"})") != std::string::npos);
    CHECK(fs[1].geometry.type == GeometryType::LineString);
    CHECK(fs[1].properties.find(R"("type":"measure")") != std::string::npos);
}

TEST_CASE("negative: a stand-alone negative region is marked, written back as one, and reported where it can't be") {
    const std::string xml = R"(<?xml version="1.0"?>
<Annotations MicronsPerPixel="0.5">
  <Annotation Id="1" LineColor="255"><Regions>
    <Region Id="1" Type="0" NegativeROA="0"><Vertices><Vertex X="0" Y="0"/><Vertex X="30" Y="0"/><Vertex X="30" Y="30"/><Vertex X="0" Y="30"/></Vertices></Region>
    <Region Id="2" Type="0" NegativeROA="1"><Vertices><Vertex X="20" Y="20"/><Vertex X="50" Y="20"/><Vertex X="50" Y="50"/></Vertices></Region>
  </Regions></Annotation>
</Annotations>)";
    const ReadResult r = readAnnotations(xml);
    const auto& fs = r.document.layers[0].features;
    REQUIRE(fs.size() == 2);  // crosses the polygon's edge: not a hole
    CHECK(fs[0].properties.find("negative") == std::string::npos);
    CHECK(fs[1].properties.find(R"("negative":true)") != std::string::npos);

    // Written from the model's property, not the kept attribute.
    Document doc = r.document;
    const std::string strip = R"("NegativeROA":"1")";
    std::string& p = doc.layers[0].features[1].properties;
    p.replace(p.find(strip), strip.size(), R"("NegativeROA":"0")");
    const std::string out = writeAperio(doc).text;
    CHECK(out.find(R"(NegativeROA="1")") != std::string::npos);

    bool reported = false;
    for (const auto& d : writeAsap(doc).drops) reported = reported || d.what == "negative";
    CHECK(reported);

    const ReadResult bad = readAnnotations(R"({"layers":[{"id":"a","name":"a","color":"#ff0000","features":[
      {"id":"f","geometry":{"type":"Point","coordinates":[0,0]},"properties":{"negative":"yes"}}]}]})");
    CHECK(bad.document.layers[0].features[0].properties.find("negative") == std::string::npos);
}

namespace {

// A minimal Part 10 file: preamble, DICM, a transfer syntax, then `body` (explicit VR LE elements).
std::string dicomFile(const std::string& transferSyntax, const std::string& body) {
    auto el = [](uint16_t g, uint16_t e, const char* vr, std::string v) {
        if (v.size() % 2) v += '\0';
        std::string out;
        for (uint16_t x : {g, e}) out += {char(x & 0xFF), char(x >> 8)};
        out += vr;
        out += {char(v.size() & 0xFF), char(v.size() >> 8)};
        return out + v;
    };
    return std::string(128, '\0') + "DICM" + el(0x0002, 0x0010, "UI", transferSyntax) + body;
}

std::string explicitString(uint16_t g, uint16_t e, const char* vr, std::string v) {
    if (v.size() % 2) v += ' ';
    std::string out;
    for (uint16_t x : {g, e}) out += {char(x & 0xFF), char(x >> 8)};
    out += vr;
    out += {char(v.size() & 0xFF), char(v.size() >> 8)};
    return out + v;
}

}  // namespace

TEST_CASE("DICOM: detected by DICM; not-annotations, deflate and 3D are reported, not misread") {
    const std::string sm = dicomFile("1.2.840.10008.1.2.1", explicitString(0x0008, 0x0016, "UI", "1.2.840.10008.5.1.4.1.1.77.1.6") +
                                                                  explicitString(0x0008, 0x0060, "CS", "SM"));
    CHECK(detectFormat(sm) == Format::Dicom);
    CHECK(std::string(formatName(Format::Dicom)) == "dicom");
    try {
        readAnnotations(sm);
        CHECK(false);
    } catch (const ReadError& e) {
        CHECK(e.code() == "not-a-document");
    }
    try {
        readAnnotations(dicomFile("1.2.840.10008.1.2.1.99", ""));
        CHECK(false);
    } catch (const ReadError& e) {
        CHECK(e.code() == "unsupported");
    }
    const std::string ann3d = dicomFile("1.2.840.10008.1.2.1", explicitString(0x0008, 0x0016, "UI", "1.2.840.10008.5.1.4.1.1.91.1") +
                                                                     explicitString(0x006A, 0x0001, "CS", "3D"));
    try {
        readAnnotations(ann3d);
        CHECK(false);
    } catch (const ReadError& e) {
        CHECK(e.code() == "unsupported");
    }
}

TEST_CASE("DICOM: every truncation of a sample is read or refused, never misread past its end") {
    const std::string full = slurpFile(WSIANNOTATIONS_SOURCE_DIR "/corpus/formats/dicom/sm_image.every-graphic-type.dcm");
    REQUIRE(full.size() > 1000);
    size_t refused = 0;
    for (size_t n = 132; n < full.size(); n += 7) {
        // Its own buffer of exactly n bytes, so ASan sees any read past the end.
        const std::unique_ptr<char[]> part(new char[n]);
        std::memcpy(part.get(), full.data(), n);
        try {
            readAnnotations(std::string_view(part.get(), n));
        } catch (const ReadError&) {
            ++refused;
        }
    }
    CHECK(refused > 0);
    CHECK(readAnnotations(full).document.layers.size() == 5);
}

TEST_CASE("DICOM: NaN, infinite and overflowing values are skipped or nulled, and the document writes") {
    const ReadResult r = readAnnotations(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/fuzz/regressions/dicom-nan-and-overflow.dcm"));
    size_t skipped = 0;
    for (const Issue& i : r.issues) skipped += i.code == "feature-skipped";
    CHECK(skipped == 2);  // the line with a NaN, the ellipse too large to draw
    const std::string json = writeJson(r.document);
    for (const char* bad : {":nan", ",nan", "[nan", ":inf", ",inf", "[inf", "-inf"})
        CHECK_MESSAGE(json.find(bad) == std::string::npos, bad);
}

TEST_CASE("DICOM: a rectangle whose last corner is its first is read without reading past it") {
    const ReadResult r = readAnnotations(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/fuzz/regressions/dicom-rectangle-closed.dcm"));
    REQUIRE(r.document.layers.size() == 5);
    CHECK(r.document.layers[2].features.size() == 3);
    CHECK(r.document.layers[2].features[0].properties.find("square") == std::string::npos);
}

TEST_CASE("QuPath writer: every layer's features in one collection, objectType and color added, the rest reported") {
    const Document doc = readJson(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/schema/tests/valid/every-key.json")).document;
    const FormatWriteResult w = writeQupath(doc);
    CHECK(detectFormat(w.text) == Format::Qupath);
    std::set<std::string> what;
    for (const Drop& d : w.drops) what.insert(d.what);
    CHECK(what.count("layers") == 1);
    CHECK(what.count("classes") == 1);
    ReadOptions o;
    o.name = "back";
    const ReadResult back = readJson(w.text, o);
    REQUIRE(back.document.layers.size() == 1);
    size_t n = 0;
    for (const Layer& l : doc.layers) n += l.features.size();
    REQUIRE(back.document.layers[0].features.size() == n);
    size_t k = 0;
    for (const Layer& l : doc.layers)
        for (const Feature& f : l.features) {
            const Feature& g = back.document.layers[0].features[k++];
            CHECK(g.id == f.id);
            CHECK(g.geometry.parts == f.geometry.parts);
            CHECK(g.properties.find("\"objectType\"") != std::string::npos);
            const bool hadLook = f.properties.find("\"color\"") != std::string::npos ||
                                 f.properties.find("\"classification\"") != std::string::npos;
            CHECK((hadLook || g.properties.find("\"color\"") != std::string::npos));
        }
}

TEST_CASE("HistomicsTK writer: shapes from the geometry, back the same; holes kept; what's lost reported") {
    const Document doc = readJson(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/schema/tests/valid/every-key.json")).document;
    const FormatWriteResult w = writeHistomicstk(doc);
    CHECK(detectFormat(w.text) == Format::Histomicstk);
    const ReadResult back = readAnnotations(w.text);
    REQUIRE(back.document.layers.size() == doc.layers.size());
    for (size_t li = 0; li < doc.layers.size(); ++li) {
        // Each part an element: compare the parts in order.
        std::vector<std::vector<geometry::Ring>> before, after;
        for (const Feature& f : doc.layers[li].features)
            for (const auto& p : f.geometry.parts) before.push_back(p);
        for (const Feature& f : back.document.layers[li].features)
            for (const auto& p : f.geometry.parts) after.push_back(p);
        REQUIRE(after.size() == before.size());
        for (size_t k = 0; k < before.size(); ++k) {
            REQUIRE(after[k].size() == before[k].size());  // holes kept
            for (size_t r = 0; r < before[k].size(); ++r) {
                REQUIRE(after[k][r].size() == before[k][r].size());
                for (size_t i = 0; i < before[k][r].size(); ++i) {
                    CHECK(after[k][r][i].x == doctest::Approx(before[k][r][i].x));
                    CHECK(after[k][r][i].y == doctest::Approx(before[k][r][i].y));
                }
            }
        }
    }
    std::set<std::string> what;
    for (const Drop& d : w.drops) what.insert(d.what);
    CHECK(what.count("classes") == 1);
    CHECK(what.count("multipart") == 1);
}

TEST_CASE("DICOM writer: a DICOM document written back reads the same; others need the slide") {
    const ReadResult r = readAnnotations(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/corpus/formats/dicom/SCC_04_1.regions.dcm"));
    DicomWriteOptions o;
    o.sopInstanceUid = "2.25.1";
    o.seriesInstanceUid = "2.25.2";
    o.contentDate = "20261201";
    o.contentTime = "120000";
    const FormatWriteResult w = writeDicom(r.document, o);
    CHECK(w.drops.empty());
    CHECK(detectFormat(w.text) == Format::Dicom);
    CHECK(writeDicom(r.document, o).text == w.text);  // the same given the same UIDs and time
    const ReadResult back = readAnnotations(w.text);
    REQUIRE(back.document.layers.size() == r.document.layers.size());
    for (size_t i = 0; i < r.document.layers.size(); ++i) {
        CHECK(back.document.layers[i].name == r.document.layers[i].name);
        CHECK(back.document.layers[i].color == r.document.layers[i].color);
        REQUIRE(back.document.layers[i].features.size() == r.document.layers[i].features.size());
        for (size_t k = 0; k < r.document.layers[i].features.size(); ++k)
            CHECK(back.document.layers[i].features[k].geometry.parts == r.document.layers[i].features[k].geometry.parts);
    }
    const Document aperio = readAnnotations(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/corpus/formats/aperio/CMU-1-Small-Region.one-of-each.xml")).document;
    try {
        writeDicom(aperio);
        CHECK(false);
    } catch (const ReadError& e) {
        CHECK(e.code() == "needs-slide");
    }
}

TEST_CASE("DICOM: codes become the class's and provenance the layer's, and are written back") {
    ReadResult r = readAnnotations(slurpFile(WSIANNOTATIONS_SOURCE_DIR "/corpus/formats/dicom/TCGA-AA-3712-01Z-00-DX1.nuclei.dcm"));
    REQUIRE(r.document.classes.size() == 1);
    const Class& nucleus = r.document.classes[0];
    CHECK(nucleus.name == "Nucleus");
    REQUIRE(nucleus.code);
    CHECK((nucleus.code->scheme == "SCT" && nucleus.code->value == "84640000"));
    REQUIRE(nucleus.category);
    CHECK(nucleus.category->value == "91723000");
    CHECK(!nucleus.color);  // the group's color is the layer's
    REQUIRE(r.document.layers[0].provenance);
    const Provenance& p = *r.document.layers[0].provenance;
    CHECK(p.method == "automatic");
    CHECK((p.algorithmName == "Pan-Cancer-Nuclei-Seg" && p.algorithmVersion == "1.0"));

    // Changed: a version, a modifier with an equivalent, a creator. Written, they come back.
    Document d = r.document;
    Class& k = d.classes[0];
    k.code->equivalents.push_back(Code{"NCIt", "C13197", "Cell Nucleus", "", {}, {}});
    k.modifiers.push_back(Code{"SCT", "7771000", "Left", "", {Code{"NCIt", "C25229", "Left", "", {}, {}}}, {}});
    d.layers[0].provenance->algorithmVersion = "2.0";
    d.layers[0].provenance->creator = "Doe^Jane";
    DicomWriteOptions o;
    o.sopInstanceUid = "2.25.1";
    o.seriesInstanceUid = "2.25.2";
    const FormatWriteResult w = writeDicom(d, o);
    CHECK(w.drops.empty());
    const ReadResult back = readAnnotations(w.text);
    REQUIRE(back.document.classes.size() == 1);
    CHECK(back.document.classes[0].code == k.code);
    CHECK(back.document.classes[0].category == k.category);
    CHECK(back.document.classes[0].modifiers == k.modifiers);
    REQUIRE(back.document.layers[0].provenance);
    CHECK(back.document.layers[0].provenance->method == "automatic");
    CHECK(back.document.layers[0].provenance->algorithmVersion == "2.0");
    CHECK(back.document.layers[0].provenance->creator == "Doe^Jane");

    // A class with no codes: the local category and a type from its name.
    d.classes[0].code.reset();
    d.classes[0].category.reset();
    d.classes[0].modifiers.clear();
    const ReadResult local = readAnnotations(writeDicom(d, o).text);
    REQUIRE(local.document.classes.size() == 1);
    CHECK((local.document.classes[0].category->scheme == "99WSIANN" && local.document.classes[0].category->meaning == "Annotation"));
    CHECK(local.document.classes[0].code->meaning == "Nucleus");
}

TEST_CASE("codes and provenance: read, repaired where they can be, and written back") {
    const std::string in = R"({"classes":[
        {"name":"T","category":{"scheme":"SCT","value":"49755003","meaning":"Morphologically abnormal structure"},
         "code":{"scheme":"SCT","value":"108369006","meaning":"Neoplasm","schemeVersion":"2025-09","x":1,
                 "equivalents":[{"scheme":"NCIt","value":"C3262","meaning":"Neoplasm","equivalents":[]},{"scheme":"NCIt"}]},
         "modifiers":[{"scheme":"SCT","value":"7771000","meaning":"Left"},"no"]},
        {"name":"U","code":{"value":"1"}}],
      "layers":[{"id":"l","provenance":{"creator":"A","method":"Automatic","algorithm":{"name":"seg","version":"1"},"kit":"k"},"features":[]},
                {"id":"m","provenance":{"method":"AI","algorithm":{"version":"1"}},"features":[]}]})";
    const ReadResult r = read(in);
    const Class& t = r.document.classes[0];
    REQUIRE(t.code);
    CHECK(t.code->schemeVersion == "2025-09");
    REQUIRE(t.code->equivalents.size() == 1);  // the second has no value or meaning
    CHECK(t.code->equivalents[0].equivalents.empty());  // one level only
    CHECK(t.code->extra.size() == 1);  // "x", kept
    CHECK(t.modifiers.size() == 1);
    CHECK(!r.document.classes[1].code);
    CHECK(!r.document.classes[0].color);  // none given: none made up
    const Provenance& p = *r.document.layers[0].provenance;
    CHECK((p.creator == "A" && p.method == "automatic" && p.algorithmName == "seg" && p.algorithmVersion == "1"));
    CHECK(p.extra.size() == 1);  // "kit", kept for a later version
    const Provenance& q = *r.document.layers[1].provenance;
    CHECK((q.method.empty() && !q.hasAlgorithm));
    size_t dropped = 0, repaired = 0;
    for (const Issue& i : r.issues) {
        dropped += i.code == "property-dropped";
        repaired += i.code == "property-repaired";
    }
    CHECK(dropped == 6);  // the bad equivalent, its nested equivalents, "no", U's code, "AI", the nameless algorithm
    CHECK(repaired == 1);  // "Automatic"
    const std::string out = writeJson(r.document);
    CHECK(out.find(R"("code":{"scheme":"SCT","value":"108369006","meaning":"Neoplasm","schemeVersion":"2025-09",)"
                   R"("equivalents":[{"scheme":"NCIt","value":"C3262","meaning":"Neoplasm"}],"x":1})") != std::string::npos);
    CHECK(out.find(R"("provenance":{"creator":"A","method":"automatic","algorithm":{"name":"seg","version":"1"},"kit":"k"})") !=
          std::string::npos);
    CHECK(writeJson(read(out).document) == out);
}

TEST_CASE("class colors: the list's is the one; a feature's only adds a class, and a different one is reported") {
    const ReadResult r = read(R"({"classes":[{"name":"A","color":"#010203"},{"name":"N"}],"layers":[{"id":"l","features":[)" +
                              feature(R"("f")", R"({"classification":{"name":"A","color":"#ffffff"}})") + "," +
                              feature(R"("g")", R"({"classification":{"name":"B"}})") + "," +
                              feature(R"("h")", R"({"classification":{"name":"B","color":[4,5,6]}})") + "]}]}");
    CHECK(r.document.classes[0].color == Rgb{1, 2, 3});
    CHECK(!r.document.classes[1].color);
    REQUIRE(r.document.classes.size() == 3);
    CHECK(r.document.classes[2].color == Rgb{4, 5, 6});  // the first of B's features with a color
    CHECK(hasIssue(r, "class-color-differs"));
    for (const Feature& f : r.document.layers[0].features) CHECK(f.properties.find("color") == std::string::npos);
    const std::string out = writeJson(r.document);
    CHECK(out.find(R"({"name":"N"})") != std::string::npos);  // no color written

    // QuPath has no class list: each feature carries its class's color, as [r, g, b].
    const std::string qp = writeQupath(r.document, false).text;
    CHECK(qp.find(R"("classification":{"name":"A","color":[1,2,3]})") != std::string::npos);
    const std::string plain = writeGeojson(r.document, false).text;
    CHECK(plain.find(R"("classification":{"name":"A","color":"#010203"})") != std::string::npos);
    CHECK(plain.find(R"("classification":{"name":"B","color":"#040506"})") != std::string::npos);
}

TEST_CASE("Vendor writers draw a feature in its own color, else its class's, else its layer's") {
    auto count = [](const std::string& text, const std::string& s) {
        size_t c = 0;
        for (size_t at = text.find(s); at != std::string::npos; at = text.find(s, at + 1)) ++c;
        return c;
    };
    // One blue layer: t is Tumor (red), s Stroma (no color), o Tumor with its own green, n no class.
    Document doc = read(R"({"classes":[{"name":"Tumor","color":"#ff0000"},{"name":"Stroma"}],)"
                        R"("layers":[{"id":"l","color":"#0000ff","features":[)" +
                        feature(R"("t")", R"({"classification":{"name":"Tumor"}})") + "," +
                        feature(R"("s")", R"({"classification":{"name":"Stroma"}})") + "," +
                        feature(R"("o")", R"({"classification":{"name":"Tumor"},"color":"#00ff00"})") + "," +
                        feature(R"("n")") + "]}]}")
                       .document;
    Slide s;
    s.width = s.height = 1000;
    s.mppX = s.mppY = 0.5;
    s.offsetXnm = s.offsetYnm = 0;
    doc.slide = s;

    // NDPA and HistomicsTK: a color per annotation or element.
    const std::string ndpa = writeNdpa(doc).text;
    CHECK(count(ndpa, R"(color="#ff0000")") == 1);
    CHECK(count(ndpa, R"(color="#00ff00")") == 1);
    CHECK(count(ndpa, R"(color="#0000ff")") == 2);
    const FormatWriteResult htk = writeHistomicstk(doc);
    CHECK(count(htk.text, "rgb(255, 0, 0)") == 1);
    CHECK(count(htk.text, "rgb(0, 255, 0)") == 1);
    CHECK(count(htk.text, "rgb(0, 0, 255)") == 2);
    CHECK(!dropKinds(htk).count("document:classes"));  // Tumor's color is on its elements

    // Aperio draws the layer's color; the class's goes in the Color column with a feature's own.
    const std::string aperio = writeAperio(doc).text;
    CHECK(count(aperio, "#ff0000") == 1);
    CHECK(count(aperio, "#00ff00") == 1);

    // ASAP draws a grouped annotation in its group's color: a class color that differs is reported.
    const FormatWriteResult asap = writeAsap(doc);
    CHECK(dropKinds(asap).count("t:color"));
    CHECK(dropKinds(asap).count("o:color"));
    CHECK(!dropKinds(asap).count("s:color"));
    CHECK(count(asap.text, R"(Color="#ff0000")") == 1);

    // A class whose color no element takes (every Tumor feature has its own) is reported.
    Document own = doc;
    own.layers[0].features.erase(own.layers[0].features.begin());
    CHECK(dropKinds(writeHistomicstk(own)).count("document:classes"));
}

TEST_CASE("QuPath 0.3's spellings: object_type and classification.colorRGB read as objectType and color") {
    const std::string in = R"({"type":"FeatureCollection","features":[
      {"type":"Feature","geometry":{"type":"Point","coordinates":[1,2]},
       "properties":{"object_type":"annotation","classification":{"name":"Tumor","colorRGB":-2219}}},
      {"type":"Feature","geometry":{"type":"Point","coordinates":[3,4]},
       "properties":{"object_type":"cell","objectType":"detection"}}]})";
    ReadOptions o;
    o.idClock = 0;
    const ReadResult r = readJson(in, o);
    const auto& fs = r.document.layers[0].features;
    CHECK(fs[0].id == "point_0");
    CHECK(fs[1].id == "point_1");
    CHECK(fs[0].properties.find(R"("objectType":"annotation")") != std::string::npos);
    CHECK(fs[0].properties.find("object_type") == std::string::npos);
    CHECK(fs[0].properties.find(R"("classification":{"name":"Tumor"})") != std::string::npos);  // the color is the class's
    CHECK(fs[0].properties.find("colorRGB") == std::string::npos);
    CHECK(fs[1].properties.find(R"("object_type":"cell")") != std::string::npos);  // objectType given: left alone
    REQUIRE(r.document.classes.size() == 1);
    CHECK(r.document.classes[0].color == Rgb{255, 247, 85});
    CHECK(r.issues.empty());
}

TEST_CASE("Repeated keys: the last value is kept, in the first one's place, and reported") {
    const ReadResult r = read(R"([{"type":"Feature","id":"a","geometry":{"type":"Point","coordinates":[1,2]},)"
                              R"("properties":{"metadata":{"x":1},"name":"n","metadata":{"x":2}}}])");
    const Feature& f = onlyFeature(r);
    CHECK(f.properties == R"({"metadata":{"x":2},"name":"n"})");
    REQUIRE(r.issues.size() == 1);
    CHECK(r.issues[0].code == "duplicate-key");
    CHECK(r.issues[0].path == "/0/properties/metadata");
}

TEST_CASE("QuPath metadata: the description and arrowheads move to the model's keys, and back on write") {
    const ReadResult r = read(
        R"([{"type":"Feature","id":"a","geometry":{"type":"LineString","coordinates":[[0,0],[5,5]]},)"
        R"("properties":{"objectType":"annotation","metadata":{"ANNOTATION_DESCRIPTION":"text","arrowhead":">"}}},)"
        R"({"type":"Feature","id":"b","geometry":{"type":"LineString","coordinates":[[0,0],[5,5]]},)"
        R"("properties":{"objectType":"annotation","metadata":{"arrowhead":"<>"}}},)"
        R"({"type":"Feature","id":"c","geometry":{"type":"Polygon","coordinates":[[[0,0],[5,0],[5,5],[0,0]]]},)"
        R"("properties":{"objectType":"annotation","metadata":{"arrowhead":">","other":1}}},)"
        R"({"type":"Feature","id":"d","geometry":{"type":"LineString","coordinates":[[0,0],[5,5]]},)"
        R"("properties":{"metadata":{"ANNOTATION_DESCRIPTION":"text","arrowhead":">"}}}])");
    REQUIRE(r.document.layers.size() == 1);
    const auto& fs = r.document.layers[0].features;
    CHECK(fs[0].properties == R"({"objectType":"annotation","description":"text","type":"arrow"})");
    CHECK(fs[1].properties == R"({"objectType":"annotation","type":"arrow","arrowhead":"both"})");
    CHECK(fs[2].properties == R"({"objectType":"annotation","metadata":{"arrowhead":">","other":1}})");  // not a line
    // Not QuPath's (no objectType): "metadata" is someone else's, left alone.
    CHECK(fs[3].properties == R"({"metadata":{"ANNOTATION_DESCRIPTION":"text","arrowhead":">"}})");
    const FormatWriteResult w = writeQupath(r.document);
    CHECK(w.text.find(R"("metadata":{"ANNOTATION_DESCRIPTION":"text","arrowhead":">"})") != std::string::npos);
    CHECK(w.text.find(R"("metadata":{"arrowhead":"<>"})") != std::string::npos);
    const ReadResult back = read(w.text);
    CHECK(back.document.layers[0].features[0].properties.find(R"("description":"text")") != std::string::npos);
    CHECK(back.document.layers[0].features[0].properties.find(R"("type":"arrow")") != std::string::npos);
}

TEST_CASE("arrowhead: one-headed formats reverse a start arrow and report the second head of a both") {
    const ReadResult r = read(
        R"([{"type":"Feature","id":"s","geometry":{"type":"LineString","coordinates":[[0,0],[10,0]]},)"
        R"("properties":{"type":"arrow","arrowhead":"start"}},)"
        R"({"type":"Feature","id":"b","geometry":{"type":"LineString","coordinates":[[0,5],[10,5]]},)"
        R"("properties":{"type":"arrow","arrowhead":"both"}},)"
        R"({"type":"Feature","id":"x","geometry":{"type":"LineString","coordinates":[[0,9],[10,9]]},)"
        R"("properties":{"type":"arrow","arrowhead":"sideways"}}])");
    CHECK(hasIssue(r, "property-dropped"));  // "sideways"
    const FormatWriteResult w = writeHistomicstk(r.document);
    ReadOptions o;
    const ReadResult back = readAnnotations(w.text, o);
    REQUIRE(back.document.layers.size() == 1);
    const auto& fs = back.document.layers[0].features;
    REQUIRE(fs.size() == 3);
    // The start arrow comes back reversed: its head (the end now) where the start was.
    CHECK(fs[0].geometry.parts[0][0].back() == geometry::Point{0, 0});
    CHECK(fs[0].properties.find("arrowhead") == std::string::npos);
    CHECK(fs[1].geometry.parts[0][0].back() == geometry::Point{10, 5});
    size_t both = 0;
    for (const Drop& d : w.drops) both += d.where == "b" && d.what == "arrowhead";
    CHECK(both == 1);
    // The document itself isn't changed.
    CHECK(r.document.layers[0].features[0].properties.find("\"arrowhead\":\"start\"") != std::string::npos);
}

TEST_CASE("Plain GeoJSON writer: properties as the model has them, nothing of QuPath's added") {
    const ReadResult r = read(
        R"({"layers":[{"id":"l","color":"#00ff00","features":[)"
        R"({"type":"Feature","id":"a","geometry":{"type":"LineString","coordinates":[[0,0],[5,5]]},)"
        R"("properties":{"description":"text","type":"arrow","arrowhead":"start"}}]}]})");
    const FormatWriteResult w = writeGeojson(r.document);
    CHECK(detectFormat(w.text) == Format::Geojson);
    CHECK(w.text.find("objectType") == std::string::npos);
    CHECK(w.text.find("metadata") == std::string::npos);
    CHECK(w.text.find(R"("description":"text","type":"arrow","arrowhead":"start")") != std::string::npos);
    CHECK(w.text.find(R"("color":"#00ff00")") != std::string::npos);  // the layer's look
    const ReadResult back = read(w.text);
    CHECK(back.document.layers[0].features[0].properties ==
          R"({"description":"text","type":"arrow","arrowhead":"start","color":"#00ff00"})");
}

TEST_CASE("WKB: written little-endian ISO and read back; big-endian, Z, M and PostGIS's SRID read; the rest refused") {
    const Geometry g = readGeometry(R"({"type":"MultiPolygon","coordinates":[[[[0,0],[10,0],[10,10],[0,0]],)"
                                    R"([[1,1],[2,1],[2,2],[1,1]]],[[[20,20],[30,20],[30,30],[20,20]]]]})");
    const std::string w = writeWkb(g);
    CHECK(w[0] == 1);
    CHECK(readWkb(w).parts == g.parts);
    CHECK(readWkb(w).type == GeometryType::MultiPolygon);
    for (const char* text : {R"({"type":"Point","coordinates":[1.5,-2]})", R"({"type":"LineString","coordinates":[[0,0],[1,1]]})",
                             R"({"type":"MultiPoint","coordinates":[[0,0],[1,1]]})",
                             R"({"type":"MultiLineString","coordinates":[[[0,0],[1,1]],[[2,2],[3,3]]]})"}) {
        const Geometry h = readGeometry(text);
        CHECK(writeGeometry(readWkb(writeWkb(h))) == writeGeometry(h));
    }
    // Big-endian POINT (1 2).
    const std::string be("\x00\x00\x00\x00\x01\x3f\xf0\x00\x00\x00\x00\x00\x00\x40\x00\x00\x00\x00\x00\x00\x00", 21);
    CHECK(writeGeometry(readWkb(be)) == R"({"type":"Point","coordinates":[1,2]})");
    // ISO POINT Z (1 2 3): type 1001; the Z is dropped.
    std::string z("\x01\xe9\x03\x00\x00", 5);
    for (double v : {1.0, 2.0, 3.0}) z.append(reinterpret_cast<const char*>(&v), 8);
    CHECK(writeGeometry(readWkb(z)) == R"({"type":"Point","coordinates":[1,2]})");
    // PostGIS: POINT with an SRID (flag 0x20000000), then the SRID.
    std::string e("\x01\x01\x00\x00\x20\xe6\x10\x00\x00", 9);
    for (double v : {1.0, 2.0}) e.append(reinterpret_cast<const char*>(&v), 8);
    CHECK(writeGeometry(readWkb(e)) == R"({"type":"Point","coordinates":[1,2]})");
    // Refused: cut short, bytes left over, a GeometryCollection, an empty point, a huge count.
    CHECK_THROWS_AS(readWkb(w.substr(0, w.size() - 1)), ReadError);
    CHECK_THROWS_AS(readWkb(w + "x"), ReadError);
    CHECK_THROWS_AS(readWkb(std::string("\x01\x07\x00\x00\x00\x00\x00\x00\x00", 9)), ReadError);
    std::string empty("\x01\x01\x00\x00\x00", 5);
    for (int i = 0; i < 2; ++i) {
        const double nan = std::nan("");
        empty.append(reinterpret_cast<const char*>(&nan), 8);
    }
    CHECK_THROWS_AS(readWkb(empty), ReadError);
    CHECK_THROWS_AS(readWkb(std::string("\x01\x02\x00\x00\x00\xff\xff\xff\xff", 9)), ReadError);
    CHECK_THROWS_AS(readWkb(""), ReadError);
}

TEST_CASE("Plain GeoJSON: each feature's layer in a \"layer\" property, and layers rebuilt from it on read") {
    const ReadResult r = read(
        R"({"layers":[{"id":"a","name":"Tumor","features":[)"
        R"({"type":"Feature","id":"f1","geometry":{"type":"Point","coordinates":[1,2]},"properties":{}},)"
        R"({"type":"Feature","id":"f2","geometry":{"type":"Point","coordinates":[3,4]},"properties":{"x":1}}]},)"
        R"({"id":"b","name":"Stroma","features":[)"
        R"({"type":"Feature","id":"f3","geometry":{"type":"Point","coordinates":[5,6]},"properties":{}}]},)"
        R"({"id":"c","name":"","features":[)"
        R"({"type":"Feature","id":"f4","geometry":{"type":"Point","coordinates":[7,8]},"properties":{}}]}]})");
    const FormatWriteResult w = writeGeojson(r.document);
    CHECK(w.text.find(R"("properties":{"x":1,"layer":"Tumor")") != std::string::npos);
    CHECK(w.text.find(R"("layer":"Stroma")") != std::string::npos);
    CHECK(w.text.find(R"("layer":"c")") != std::string::npos);  // no name: the id
    CHECK(writeQupath(r.document).text.find(R"("layer")") == std::string::npos);  // QuPath has no layers
    const ReadResult back = read(w.text);
    REQUIRE(back.document.layers.size() == 3);
    CHECK(back.document.layers[0].name == "Tumor");
    CHECK(back.document.layers[0].features.size() == 2);
    CHECK(back.document.layers[0].features[1].properties == R"({"x":1,"color":"#ff0000"})");
    CHECK(back.document.layers[1].name == "Stroma");
    CHECK(back.document.layers[2].name == "c");
    // Features without one stay in the file's layer, first.
    const ReadResult mixed = read(
        R"({"type":"FeatureCollection","features":[)"
        R"({"type":"Feature","geometry":{"type":"Point","coordinates":[1,2]},"properties":{"layer":"L"}},)"
        R"({"type":"Feature","geometry":{"type":"Point","coordinates":[1,2]},"properties":{"layer":7}}]})");
    REQUIRE(mixed.document.layers.size() == 2);
    CHECK(mixed.document.layers[0].features[0].properties == R"({"layer":7})");  // not a name: left alone
    CHECK(mixed.document.layers[1].name == "L");
    // Two layers with one name: ids, so they stay two.
    const ReadResult twins = read(
        R"({"layers":[{"id":"a","name":"T","features":[{"type":"Feature","geometry":{"type":"Point","coordinates":[1,2]},"properties":{}}]},)"
        R"({"id":"b","name":"T","features":[{"type":"Feature","geometry":{"type":"Point","coordinates":[1,2]},"properties":{}}]}]})");
    CHECK(read(writeGeojson(twins.document).text).document.layers.size() == 2);
}

TEST_CASE("WKT: shapely's form written and read back; case, Z, M, SRID and both MULTIPOINT forms read; the rest refused") {
    const Geometry mp = readGeometry(
        R"({"type":"MultiPolygon","coordinates":[[[[0,0],[10,0],[10,10],[0,0]],[[1,1],[2,1],[2,2],[1,1]]],[[[20,20],[30,20],[30,30],[20,20]]]]})");
    CHECK(writeWkt(mp) == "MULTIPOLYGON (((0 0, 10 0, 10 10, 0 0), (1 1, 2 1, 2 2, 1 1)), ((20 20, 30 20, 30 30, 20 20)))");
    CHECK(readWkt(writeWkt(mp)).parts == mp.parts);
    for (const char* gj : {R"({"type":"Point","coordinates":[1.5,-2.25]})", R"({"type":"LineString","coordinates":[[0,0],[0.1,0.2]]})",
                           R"({"type":"Polygon","coordinates":[[[0,0],[5,0],[5,5],[0,0]]]})",
                           R"({"type":"MultiPoint","coordinates":[[1,2],[3,4]]})",
                           R"({"type":"MultiLineString","coordinates":[[[0,0],[1,1]],[[2,2],[3,3]]]})",
                           R"({"type":"MultiPolygon","coordinates":[]})"}) {
        const Geometry g = readGeometry(gj);
        CHECK(writeGeometry(readWkt(writeWkt(g))) == writeGeometry(g));
    }
    CHECK(writeWkt(readGeometry(R"({"type":"MultiPoint","coordinates":[[1,2],[3,4]]})")) == "MULTIPOINT ((1 2), (3 4))");
    CHECK(writeWkt(readGeometry(R"({"type":"Point","coordinates":[0.1,1e20]})")) == "POINT (0.1 1e+20)");
    CHECK(writeGeometry(readWkt("point(1 2)")) == R"({"type":"Point","coordinates":[1,2]})");
    CHECK(writeGeometry(readWkt("  POINT Z (1 2 3) ")) == R"({"type":"Point","coordinates":[1,2]})");
    CHECK(writeGeometry(readWkt("POINTZM(1 2 3 4)")) == R"({"type":"Point","coordinates":[1,2]})");
    CHECK(writeGeometry(readWkt("POINT (1 2 3)")) == R"({"type":"Point","coordinates":[1,2]})");
    CHECK(writeGeometry(readWkt("SRID=4326;POINT(+1. .5)")) == R"({"type":"Point","coordinates":[1,0.5]})");
    CHECK(writeGeometry(readWkt("MULTIPOINT (1 2, 3 4)")) == R"({"type":"MultiPoint","coordinates":[[1,2],[3,4]]})");
    CHECK(writeGeometry(readWkt("MULTIPOLYGON EMPTY")) == R"({"type":"MultiPolygon","coordinates":[]})");
    CHECK(writeWkt(readWkt("POLYGON ((0 0, 1 0, 1 1))")) == "POLYGON ((0 0, 1 0, 1 1, 0 0))");  // closed, as GeoJSON's are
    CHECK(writeGeometry(readWkt("MULTIPOLYGON Z EMPTY")) == R"({"type":"MultiPolygon","coordinates":[]})");
    for (const char* bad : {"", "POINT EMPTY", "POLYGON EMPTY", "GEOMETRYCOLLECTION (POINT (1 2))", "POINT (1)", "POINT (1 2",
                            "POINT (1 2) x", "POINT (nan 1)", "POINT (inf 1)", "POINT (1e 2)", "CIRCLE (1 2)", "POINT (1 2, 3 4)",
                            "LINESTRING (1 2)", "SRID=1 POINT (1 2)", "POINT ZQ (1 2)"})
        CHECK_THROWS_AS(readWkt(bad), ReadError);
}

TEST_CASE("Ragged arrays: one family in GeoArrow's layout, and back") {
    const Geometry a = readGeometry(R"({"type":"Polygon","coordinates":[[[0,0],[4,0],[4,4],[0,0]],[[1,1],[2,1],[2,2],[1,1]]]})");
    const Geometry b = readGeometry(R"({"type":"MultiPolygon","coordinates":[[[[5,5],[6,5],[6,6],[5,5]]]]})");
    const Geometry p = readGeometry(R"({"type":"Point","coordinates":[1,2]})");
    const RaggedArrays r = toRagged({&a, &p, &b}, RaggedFamily::Polygons);
    CHECK(r.type == 6);
    CHECK(r.index == std::vector<int64_t>{0, 2});
    CHECK(r.coords.size() == 2 * 12);
    REQUIRE(r.offsets.size() == 3);
    CHECK(r.offsets[0] == std::vector<int64_t>{0, 4, 8, 12});
    CHECK(r.offsets[1] == std::vector<int64_t>{0, 2, 3});
    CHECK(r.offsets[2] == std::vector<int64_t>{0, 1, 2});
    CHECK_THROWS_AS(toRagged({&a, &p}), std::invalid_argument);
    std::vector<std::pair<const int64_t*, size_t>> o;
    for (const auto& v : r.offsets) o.emplace_back(v.data(), v.size());
    const std::vector<Geometry> back = fromRagged(r.type, r.coords.data(), r.coords.size() / 2, o);
    REQUIRE(back.size() == 2);
    CHECK(back[0].type == GeometryType::MultiPolygon);
    CHECK(back[0].parts == a.parts);
    CHECK(back[1].parts == b.parts);
    const RaggedArrays pts = toRagged({&p});
    CHECK(pts.type == 0);
    CHECK(pts.offsets.empty());
    CHECK(fromRagged(0, pts.coords.data(), 1, {})[0].parts == p.parts);
    CHECK_THROWS_AS(fromRagged(2, pts.coords.data(), 1, {}), std::invalid_argument);  // a LinearRing
    CHECK_THROWS_AS(fromRagged(1, pts.coords.data(), 1, {}), std::invalid_argument);  // no offsets
    const int64_t down[] = {0, 1, 0, 1};
    CHECK_THROWS_AS(fromRagged(1, r.coords.data(), 1, {{down, 4}}), std::invalid_argument);
}
