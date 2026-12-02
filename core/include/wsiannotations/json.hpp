// Canonical JSON: reading (with model.md's leniency) and writing.
#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "wsiannotations/document.hpp"

namespace wsiannotations {

// Not JSON, or not something the model can read (the message says which).
class ReadError : public std::runtime_error {
public:
    explicit ReadError(const std::string& what, std::string code = "parse")
        : std::runtime_error(what), code_(std::move(code)) {}
    const std::string& code() const { return code_; }

private:
    std::string code_;
};

struct ReadOptions {
    // The layer name for inputs that aren't documents (a FeatureCollection, a Feature, a
    // bare array of features): normally the file's name.
    std::string name = "Annotations";
    // A newer major version: false stops with a ReadError, true reads best effort and
    // reports it.
    bool bestEffortNewerMajor = false;
    // The slide's geometry, from the slide itself (opentile-go can fill it in). Formats in
    // physical units need it (NDPA); where a file also says (a document's slide block,
    // Aperio's MicronsPerPixel), the slide wins and a mismatch is reported (model.md).
    std::optional<Slide> slide;
    // Where generated ids (<tool>_<epoch ms>, model.md) count from: now when unset. Tests
    // set it (0) so a file without ids reads the same every time.
    std::optional<long long> idClock;
};

struct ReadResult {
    Document document;
    std::vector<Issue> issues;
};

// Reads a canonical document, or plain/QuPath GeoJSON (FeatureCollection, Feature, bare
// array of features). Throws ReadError when the input can't be read at all; anything
// smaller (a feature with bad geometry, a duplicate id) is fixed or skipped and reported.
ReadResult readJson(std::string_view text, const ReadOptions& options = {});

struct WriteOptions {
    bool pretty = false;  // two-space indent
};

// Writes a valid spec 1.0 document (schema/wsi-annotations-1.0.schema.json).
std::string writeJson(const Document& doc, const WriteOptions& options = {});

// One geometry as a GeoJSON geometry object, and back. readGeometry throws ReadError for
// anything the model wouldn't load (a GeometryCollection, too few positions, ...); unlike a
// feature's geometry, an empty Multi* (an empty result) is allowed.
Geometry readGeometry(std::string_view text);
std::string writeGeometry(const Geometry& g);

// The same as well-known binary (WKB, as shapely, GEOS, PostGIS and GDAL exchange it).
// readWkb takes either byte order, ISO or PostGIS (extended) types, and Z or M values,
// which it drops (the model is 2D); it loads what readGeometry would, and throws ReadError
// for anything else (a GeometryCollection, an empty point, data cut short). writeWkb writes
// little-endian ISO WKB, 2D.
Geometry readWkb(std::string_view data);
std::string writeWkb(const Geometry& g);

// And as well-known text (WKT, as shapely, GEOS, PostGIS and QGIS print it). readWkt takes
// any case, Z, M and ZM (separate or glued on, as POINTZ), PostGIS's "SRID=n;" prefix, and
// both forms of MULTIPOINT; it drops Z and M and loads what readGeometry would (EMPTY only
// for the Multi* types). writeWkt writes shapely's form, 2D, each number the shortest that
// reads back the same.
Geometry readWkt(std::string_view text);
std::string writeWkt(const Geometry& g);

// The library's version, written as the document's writer.
const char* libraryVersion();

}  // namespace wsiannotations
