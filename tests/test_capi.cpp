// The C API: ownership, errors and the union, as a C caller sees them.
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "doctest.h"
#include "wsiannotations.h"

namespace {

wsiannotations_geometry* geom(const char* geojson) {
    wsiannotations_geometry* g = nullptr;
    REQUIRE(wsiannotations_geometry_from_geojson(geojson, std::strlen(geojson), &g) == WSIANNOTATIONS_OK);
    return g;
}

double areaOf(const wsiannotations_geometry* g, const wsiannotations_units* u = nullptr) {
    double a = -1;
    REQUIRE(wsiannotations_geometry_area(g, u, &a) == WSIANNOTATIONS_OK);
    return a;
}

}  // namespace

TEST_CASE("C API: versions") {
    CHECK(std::string(wsiannotations_spec_version()) == "1.0");
    CHECK(std::strlen(wsiannotations_version()) > 0);
}

TEST_CASE("C API: read, inspect and write a document") {
    const char* in = R"({"layers":[{"id":"l","features":[)"
                     R"({"type":"Feature","id":7,"geometry":{"type":"Point","coordinates":[1,2]},"properties":{"name":"p"}},)"
                     R"({"type":"Feature","id":"bad","geometry":null}]}]})";
    wsiannotations_document* doc = nullptr;
    REQUIRE(wsiannotations_document_read_json(in, std::strlen(in), nullptr, 0, &doc) == WSIANNOTATIONS_OK);
    CHECK(wsiannotations_document_layer_count(doc) == 1);
    CHECK(wsiannotations_layer_feature_count(doc, 0) == 1);
    CHECK(wsiannotations_layer_feature_count(doc, 5) == 0);

    const char* id = nullptr;
    REQUIRE(wsiannotations_feature_id(doc, 0, 0, &id) == WSIANNOTATIONS_OK);
    CHECK(std::string(id) == "7");

    char* props = nullptr;
    REQUIRE(wsiannotations_feature_properties_json(doc, 0, 0, &props, nullptr) == WSIANNOTATIONS_OK);
    CHECK(std::string(props) == R"({"name":"p"})");
    wsiannotations_free(props);

    REQUIRE(wsiannotations_document_issue_count(doc) == 1);
    wsiannotations_severity sev;
    const char *code = nullptr, *message = nullptr, *path = nullptr;
    REQUIRE(wsiannotations_document_issue(doc, 0, &sev, &code, &message, &path) == WSIANNOTATIONS_OK);
    CHECK(sev == WSIANNOTATIONS_WARNING);
    CHECK(std::string(code) == "feature-skipped");
    CHECK(std::string(path) == "/layers/0/features/1/geometry");

    char* out = nullptr;
    size_t size = 0;
    REQUIRE(wsiannotations_document_write_json(doc, 0, &out, &size) == WSIANNOTATIONS_OK);
    CHECK(std::strlen(out) == size);
    CHECK(std::string(out).find(R"("id":"7")") != std::string::npos);
    wsiannotations_free(out);
    wsiannotations_document_free(doc);
}

TEST_CASE("C API: errors are statuses with a message, not crashes") {
    wsiannotations_document* doc = nullptr;
    CHECK(wsiannotations_document_read_json("{", 1, nullptr, 0, &doc) == WSIANNOTATIONS_ERROR_PARSE);
    CHECK(doc == nullptr);
    CHECK(std::string(wsiannotations_last_error()).find("not JSON") == 0);

    const char* v2 = R"({"wsiAnnotations":{"version":"2.0"},"layers":[]})";
    CHECK(wsiannotations_document_read_json(v2, std::strlen(v2), nullptr, 0, &doc) ==
          WSIANNOTATIONS_ERROR_UNSUPPORTED_VERSION);
    REQUIRE(wsiannotations_document_read_json(v2, std::strlen(v2), nullptr, WSIANNOTATIONS_READ_BEST_EFFORT, &doc) ==
            WSIANNOTATIONS_OK);
    wsiannotations_document_free(doc);

    CHECK(wsiannotations_document_read_json(nullptr, 3, nullptr, 0, &doc) == WSIANNOTATIONS_ERROR_INVALID_ARGUMENT);
    CHECK(wsiannotations_feature_id(nullptr, 0, 0, nullptr) == WSIANNOTATIONS_ERROR_INVALID_ARGUMENT);
    wsiannotations_document_free(nullptr);
    wsiannotations_geometry_free(nullptr);
    wsiannotations_free(nullptr);
}

TEST_CASE("C API: SlideViewer, from a folder and from memory") {
    const std::string folder = std::string(WSIANNOTATIONS_SOURCE_DIR) + "/corpus/formats/3dhistech/CMU-3.one-of-each.slideviewer";
    wsiannotations_document* doc = nullptr;
    const char* format = nullptr;
    REQUIRE(wsiannotations_document_read_file(folder.c_str(), nullptr, nullptr, 0, &doc, &format) == WSIANNOTATIONS_OK);
    CHECK(std::string(format) == "slideviewer");
    REQUIRE(wsiannotations_document_layer_count(doc) == 3);
    CHECK(wsiannotations_layer_feature_count(doc, 2) == 63);
    char* fromFolder = nullptr;
    REQUIRE(wsiannotations_document_write_json(doc, 0, &fromFolder, nullptr) == WSIANNOTATIONS_OK);
    wsiannotations_document_free(doc);

    const auto read = [&](const std::string& name) {
        std::ifstream in(folder + "/" + name, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    std::vector<std::string> names{"Slidedat.ini", "Index.dat"}, bytes{read("Slidedat.ini"), read("Index.dat")};
    char* list = nullptr;
    REQUIRE(wsiannotations_slideviewer_data_files(bytes[0].data(), bytes[0].size(), bytes[1].data(), bytes[1].size(), &list) ==
            WSIANNOTATIONS_OK);
    CHECK(std::string(list) == R"(["Data0023.dat","Data0025.dat","Data0026.dat","Data0027.dat","Data0028.dat"])");
    wsiannotations_free(list);
    for (const char* n : {"Data0023.dat", "Data0025.dat", "Data0026.dat", "Data0027.dat", "Data0028.dat"}) {
        names.push_back(n);
        bytes.push_back(read(n));
    }
    std::vector<const char*> n, d;
    std::vector<size_t> sizes;
    for (size_t i = 0; i < names.size(); ++i) {
        n.push_back(names[i].c_str());
        d.push_back(bytes[i].data());
        sizes.push_back(bytes[i].size());
    }
    REQUIRE(wsiannotations_document_read_slideviewer(n.data(), d.data(), sizes.data(), n.size(), nullptr, 0, &doc) ==
            WSIANNOTATIONS_OK);
    char* fromMemory = nullptr;
    REQUIRE(wsiannotations_document_write_json(doc, 0, &fromMemory, nullptr) == WSIANNOTATIONS_OK);
    CHECK(std::string(fromMemory) == std::string(fromFolder));
    wsiannotations_free(fromMemory);
    wsiannotations_free(fromFolder);
    wsiannotations_document_free(doc);

    // A data file missing, or a folder that isn't there, is a file error.
    CHECK(wsiannotations_document_read_slideviewer(n.data(), d.data(), sizes.data(), n.size() - 1, nullptr, 0, &doc) ==
          WSIANNOTATIONS_ERROR_FILE);
    CHECK(std::string(wsiannotations_last_error()).find("Data0028.dat") != std::string::npos);
    CHECK(wsiannotations_document_read_file((folder + "-missing.mrxs").c_str(), nullptr, nullptr, 0, &doc, nullptr) ==
          WSIANNOTATIONS_ERROR_FILE);
    CHECK(doc == nullptr);
    CHECK(wsiannotations_document_read_file(nullptr, nullptr, nullptr, 0, &doc, nullptr) == WSIANNOTATIONS_ERROR_INVALID_ARGUMENT);
}

TEST_CASE("C API: union") {
    wsiannotations_geometry* a = geom(R"({"type":"Polygon","coordinates":[[[0,0],[10,0],[10,10],[0,10],[0,0]]]})");
    wsiannotations_geometry* b = geom(R"({"type":"Polygon","coordinates":[[[5,5],[15,5],[15,15],[5,15],[5,5]]]})");
    const wsiannotations_geometry* in[] = {a, b};
    wsiannotations_geometry* u = nullptr;
    REQUIRE(wsiannotations_union(in, 2, &u) == WSIANNOTATIONS_OK);
    CHECK(areaOf(u) == 175);
    char* text = nullptr;
    REQUIRE(wsiannotations_geometry_to_geojson(u, &text, nullptr) == WSIANNOTATIONS_OK);
    CHECK(std::string(text).rfind(R"({"type":"Polygon")", 0) == 0);
    wsiannotations_free(text);

    wsiannotations_geometry* p = geom(R"({"type":"Point","coordinates":[1,2]})");
    const wsiannotations_geometry* bad[] = {a, p};
    wsiannotations_geometry* none = nullptr;
    CHECK(wsiannotations_union(bad, 2, &none) == WSIANNOTATIONS_ERROR_GEOMETRY);
    CHECK(none == nullptr);

    wsiannotations_geometry* empty = nullptr;
    REQUIRE(wsiannotations_union(nullptr, 0, &empty) == WSIANNOTATIONS_OK);
    CHECK(areaOf(empty) == 0);

    for (wsiannotations_geometry* g : {a, b, u, p, empty}) wsiannotations_geometry_free(g);
}

TEST_CASE("C API: booleans, offset, buffer, simplify, split, with units") {
    wsiannotations_geometry* a = geom(R"({"type":"Polygon","coordinates":[[[0,0],[10,0],[10,10],[0,10],[0,0]]]})");
    wsiannotations_geometry* b = geom(R"({"type":"Polygon","coordinates":[[[5,5],[15,5],[15,15],[5,15],[5,5]]]})");
    wsiannotations_geometry* line = geom(R"({"type":"LineString","coordinates":[[0,0],[10,0]]})");
    wsiannotations_geometry* cut = geom(R"({"type":"LineString","coordinates":[[5,-1],[5,11]]})");
    wsiannotations_geometry* r = nullptr;

    REQUIRE(wsiannotations_difference(a, b, &r) == WSIANNOTATIONS_OK);
    CHECK(areaOf(r) == 75);
    wsiannotations_geometry_free(r);
    REQUIRE(wsiannotations_intersection(a, b, &r) == WSIANNOTATIONS_OK);
    CHECK(areaOf(r) == 25);
    wsiannotations_geometry_free(r);
    REQUIRE(wsiannotations_symmetric_difference(a, b, &r) == WSIANNOTATIONS_OK);
    CHECK(areaOf(r) == 150);
    wsiannotations_geometry_free(r);

    REQUIRE(wsiannotations_offset(a, 1, WSIANNOTATIONS_JOIN_MITER, 2, nullptr, &r) == WSIANNOTATIONS_OK);
    CHECK(areaOf(r) == 144);
    wsiannotations_geometry_free(r);

    REQUIRE(wsiannotations_buffer(line, 1, WSIANNOTATIONS_JOIN_ROUND, WSIANNOTATIONS_END_FLAT, 2, nullptr, &r) ==
            WSIANNOTATIONS_OK);
    CHECK(areaOf(r) == 20);
    wsiannotations_geometry_free(r);
    const wsiannotations_units um{0.5, 0.25};
    REQUIRE(wsiannotations_buffer(line, 1, WSIANNOTATIONS_JOIN_ROUND, WSIANNOTATIONS_END_FLAT, 2, &um, &r) ==
            WSIANNOTATIONS_OK);
    CHECK(areaOf(r) == 80);       // 4 px up and down
    CHECK(areaOf(r, &um) == 10);  // 5 µm by 2 µm
    double len = 0;
    REQUIRE(wsiannotations_geometry_length(line, &um, &len) == WSIANNOTATIONS_OK);
    CHECK(len == 5);
    wsiannotations_geometry_free(r);

    REQUIRE(wsiannotations_split(a, &cut, 1, &r) == WSIANNOTATIONS_OK);
    char* text = nullptr;
    REQUIRE(wsiannotations_geometry_to_geojson(r, &text, nullptr) == WSIANNOTATIONS_OK);
    CHECK(std::string(text).rfind(R"({"type":"MultiPolygon")", 0) == 0);
    wsiannotations_free(text);
    wsiannotations_geometry_free(r);

    REQUIRE(wsiannotations_simplify(line, 1, nullptr, &r) == WSIANNOTATIONS_OK);
    REQUIRE(wsiannotations_geometry_to_geojson(r, &text, nullptr) == WSIANNOTATIONS_OK);
    CHECK(std::string(text) == R"({"type":"LineString","coordinates":[[0,0],[10,0]]})");
    wsiannotations_free(text);
    wsiannotations_geometry_free(r);

    // the wrong kind of geometry, and bad arguments
    CHECK(wsiannotations_buffer(a, 1, WSIANNOTATIONS_JOIN_ROUND, WSIANNOTATIONS_END_ROUND, 2, nullptr, &r) ==
          WSIANNOTATIONS_ERROR_GEOMETRY);
    CHECK(wsiannotations_offset(line, 1, WSIANNOTATIONS_JOIN_ROUND, 2, nullptr, &r) == WSIANNOTATIONS_ERROR_GEOMETRY);
    const wsiannotations_units bad{0, 1};
    CHECK(wsiannotations_offset(a, 1, WSIANNOTATIONS_JOIN_ROUND, 2, &bad, &r) == WSIANNOTATIONS_ERROR_INVALID_ARGUMENT);
    CHECK(r == nullptr);

    for (wsiannotations_geometry* g : {a, b, line, cut}) wsiannotations_geometry_free(g);
}

TEST_CASE("C API: units from the document's slide block") {
    const char* with = R"({"slide":{"mppX":0.25,"mppY":0.5},"layers":[]})";
    const char* without = R"({"layers":[]})";
    wsiannotations_document* doc = nullptr;
    wsiannotations_units u{};
    REQUIRE(wsiannotations_document_read_json(with, std::strlen(with), nullptr, 0, &doc) == WSIANNOTATIONS_OK);
    REQUIRE(wsiannotations_document_units(doc, &u) == WSIANNOTATIONS_OK);
    CHECK(u.mpp_x == 0.25);
    CHECK(u.mpp_y == 0.5);
    wsiannotations_document_free(doc);
    REQUIRE(wsiannotations_document_read_json(without, std::strlen(without), nullptr, 0, &doc) == WSIANNOTATIONS_OK);
    CHECK(wsiannotations_document_units(doc, &u) == WSIANNOTATIONS_ERROR_INVALID_ARGUMENT);
    CHECK(std::string(wsiannotations_last_error()).find("no slide block") != std::string::npos);
    wsiannotations_document_free(doc);
}

TEST_CASE("C API: predicates, distance, select") {
    wsiannotations_geometry* sq = geom(R"({"type":"Polygon","coordinates":[[[0,0],[10,0],[10,10],[0,10],[0,0]]]})");
    wsiannotations_geometry* edge = geom(R"({"type":"Point","coordinates":[10,5]})");
    wsiannotations_geometry* far = geom(R"({"type":"Point","coordinates":[15,5]})");
    int yes = -1;
    REQUIRE(wsiannotations_holds(edge, WSIANNOTATIONS_TOUCHES, sq, 0, nullptr, &yes) == WSIANNOTATIONS_OK);
    CHECK(yes == 1);
    REQUIRE(wsiannotations_holds(edge, WSIANNOTATIONS_WITHIN, sq, 0, nullptr, &yes) == WSIANNOTATIONS_OK);
    CHECK(yes == 0);
    REQUIRE(wsiannotations_holds(edge, WSIANNOTATIONS_COVERED_BY, sq, 0, nullptr, &yes) == WSIANNOTATIONS_OK);
    CHECK(yes == 1);
    const wsiannotations_units um{0.5, 0.5};
    REQUIRE(wsiannotations_holds(far, WSIANNOTATIONS_DWITHIN, sq, 2.5, &um, &yes) == WSIANNOTATIONS_OK);
    CHECK(yes == 1);  // 5 px = 2.5 µm
    double d = -1, pts[4] = {};
    REQUIRE(wsiannotations_distance(far, sq, nullptr, &d) == WSIANNOTATIONS_OK);
    CHECK(d == 5);
    REQUIRE(wsiannotations_nearest_points(far, sq, nullptr, pts, &d) == WSIANNOTATIONS_OK);
    CHECK(pts[0] == 15);
    CHECK(pts[2] == 10);
    CHECK(pts[3] == 5);

    const wsiannotations_geometry* items[] = {edge, far, sq};
    size_t idx[3] = {}, n = 0;
    REQUIRE(wsiannotations_select(items, 3, WSIANNOTATIONS_INTERSECTS, sq, 0, nullptr, idx, &n) == WSIANNOTATIONS_OK);
    CHECK(n == 2);
    CHECK(idx[0] == 0);
    CHECK(idx[1] == 2);
    const double xy[] = {5, 5, 10, 5, 15, 5};
    REQUIRE(wsiannotations_select_points(xy, 3, WSIANNOTATIONS_WITHIN, sq, 0, nullptr, idx, &n) == WSIANNOTATIONS_OK);
    CHECK(n == 1);
    CHECK(idx[0] == 0);
    CHECK(wsiannotations_holds(sq, static_cast<wsiannotations_predicate>(42), sq, 0, nullptr, &yes) ==
          WSIANNOTATIONS_ERROR_INVALID_ARGUMENT);
    for (wsiannotations_geometry* g : {sq, edge, far}) wsiannotations_geometry_free(g);
}

TEST_CASE("C API: COCO and masks, options as JSON") {
    const char* in = R"({"slide":{"width":8,"height":4},"layers":[{"id":"l","name":"L","features":[)"
                     R"({"type":"Feature","id":"a","properties":{},"geometry":{"type":"Polygon","coordinates":)"
                     R"([[[0,0],[4,0],[4,4],[0,4],[0,0]]]}}]}]})";
    wsiannotations_document* doc = nullptr;
    REQUIRE(wsiannotations_document_read_json(in, std::strlen(in), nullptr, 0, &doc) == WSIANNOTATIONS_OK);

    char *out = nullptr, *drops = nullptr;
    size_t size = 0;
    REQUIRE(wsiannotations_document_write_coco(doc, R"({"tile_size": 4})", &out, &size, &drops) == WSIANNOTATIONS_OK);
    CHECK(std::string(out).find(R"("file_name":"slide_0_0.png")") != std::string::npos);
    CHECK(std::string(drops) == "[]");
    wsiannotations_free(out);
    wsiannotations_free(drops);
    CHECK(wsiannotations_document_write_coco(doc, R"({"tiles": 4})", &out, &size, nullptr) ==
          WSIANNOTATIONS_ERROR_INVALID_ARGUMENT);
    CHECK(std::string(wsiannotations_last_error()).find("tiles") != std::string::npos);

    unsigned char* pixels = nullptr;
    char* info = nullptr;
    REQUIRE(wsiannotations_document_mask(doc, nullptr, &pixels, &size, &info) == WSIANNOTATIONS_OK);
    CHECK(size == 32);
    CHECK(pixels[0] == 1);
    CHECK(pixels[4] == 0);
    CHECK(std::string(info) == R"({"width":8,"height":4,"bytes_per_pixel":1,"labels":["L"],"drops":[]})");
    wsiannotations_free(pixels);
    wsiannotations_free(info);
    REQUIRE(wsiannotations_document_mask(doc, R"({"png": true, "downsample": 2})", &pixels, &size, nullptr) ==
            WSIANNOTATIONS_OK);
    CHECK(std::memcmp(pixels, "\x89PNG", 4) == 0);
    wsiannotations_free(pixels);
    wsiannotations_document_free(doc);
}
