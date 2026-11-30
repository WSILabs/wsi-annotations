// Vendor annotation formats, read into the canonical model (formats.md, "Reading").
//
// Whatever a format has that the model doesn't is kept under a key named after the format
// ("aperio", "ndpa"), on the document, the layer or the feature, so a writer for the same
// format can restore it and every other writer passes it through.
#pragma once

#include <string>
#include <string_view>

#include "wsiannotations/json.hpp"

namespace wsiannotations {

enum class Format { Unknown, Json, Aperio, Ndpa };

// What the data is, from its content: canonical JSON or GeoJSON, Aperio ImageScope XML
// (<Annotations>), or Hamamatsu NDPA (<annotations> of <ndpviewstate>).
Format detectFormat(std::string_view data);
const char* formatName(Format f);  // "json", "aperio", "ndpa", "unknown"

// Reads any supported format, by its content. Throws ReadError for data it can't read at
// all (not a known format, malformed XML, NDPA without the slide geometry it needs).
ReadResult readAnnotations(std::string_view data, const ReadOptions& options = {});

// Aperio ImageScope XML (aperio-annotation-format.md): layers from <Annotation>, features
// from <Region> (freehand and rectangles as polygons, ellipses as 128-segment rings with
// the ellipse hint, rulers and arrows as lines, counter marks as points).
ReadResult readAperio(std::string_view xml, const ReadOptions& options = {});

// Hamamatsu NDP.view NDPA (ndpa-annotation-format.md): coordinates are nm from the slide's
// centre, so options.slide must give width, height, mppX, mppY, offsetXnm and offsetYnm.
ReadResult readNdpa(std::string_view xml, const ReadOptions& options = {});

}  // namespace wsiannotations
