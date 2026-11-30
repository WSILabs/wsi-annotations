// The canonical annotation model (model.md, spec 1.0).
//
// Known keys are typed; everything else (unknown document, layer and feature keys, and
// the whole properties bag) is kept as raw JSON text, so it survives a round trip.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "wsiannotations/geometry.hpp"

namespace wsiannotations {

inline constexpr const char* kSpecVersion = "1.0";

struct Rgb {
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
};

// A key the model doesn't define, with its value as JSON text, in file order.
struct Extra {
    std::string key;
    std::string json;
};

enum class GeometryType { Point, LineString, Polygon, MultiPoint, MultiLineString, MultiPolygon };

// GeoJSON geometry in level-0 pixels. One shape for every type: parts, each a list of
// point lists. Point: one part with one list of one point. LineString: one part with one
// list. Polygon: one part whose lists are rings (outer first, then holes). The Multi*
// types: one part per member. Rings are stored closed.
struct Geometry {
    GeometryType type = GeometryType::Point;
    std::vector<std::vector<std::vector<geometry::Point>>> parts;

    bool isArea() const { return type == GeometryType::Polygon || type == GeometryType::MultiPolygon; }
    // Polygon and MultiPolygon as the geometry module's type; empty for other types.
    geometry::MultiPolygon toMultiPolygon() const;
    // A Polygon when there's one part, else a MultiPolygon.
    static Geometry fromMultiPolygon(const geometry::MultiPolygon& mp);
    // Any type as the geometry module's Shape (points, lines, areas), for predicates.
    geometry::Shape toShape() const;
    // Back from a Shape, as `like`'s kind: one part as the single type, else the Multi type
    // (an empty Multi when nothing is left).
    static Geometry fromShape(const geometry::Shape& s, GeometryType like);
};

struct Feature {
    std::string id;
    Geometry geometry;
    std::string properties = "{}";  // a JSON object
    std::vector<Extra> extra;
};

struct Class {
    std::string name;
    Rgb color;
    bool visible = true;
    std::vector<Extra> extra;
};

struct Layer {
    std::string id;
    std::string name;
    Rgb color{255, 0, 0};
    double fillOpacity = 0.3;
    double strokeWidth = 2;
    double opacity = 1;
    bool visible = true;
    bool locked = false;
    std::string type = "canvas";
    std::vector<Feature> features;
    std::vector<Extra> extra;
};

struct Slide {
    std::optional<double> width, height, mppX, mppY, offsetXnm, offsetYnm;
    std::vector<Extra> extra;
};

struct Document {
    std::string version = kSpecVersion;       // the version the file said it follows
    std::vector<Extra> wsiAnnotationsExtra;   // other keys in the wsiAnnotations block
    std::optional<Slide> slide;
    std::vector<Class> classes;
    std::vector<Layer> layers;
    std::vector<Extra> extra;
};

// Something a reader changed, skipped or couldn't use.
struct Issue {
    enum class Severity { Warning, Error };
    Severity severity = Severity::Warning;
    std::string code;     // stable, e.g. "feature-skipped", "duplicate-id"
    std::string message;  // for people
    std::string path;     // where, as a JSON pointer, e.g. /layers/0/features/3
};

}  // namespace wsiannotations
