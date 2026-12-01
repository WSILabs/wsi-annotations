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

enum class Format { Unknown, Json, Aperio, Ndpa, Halo, Asap, Histomicstk, Bioimagene, Dicom };

// What the data is, from its content: canonical JSON or GeoJSON, Aperio ImageScope XML
// (<Annotations> with <Vertex> vertices), BioImagene XML (the same, with rt… region types or
// its <SlideAnnotation> and <GridMap>), HALO XML (<Annotations> with <V> vertices), or
// Hamamatsu NDPA (<annotations> of <ndpviewstate>), ASAP XML (<ASAP_Annotations>), or
// HistomicsTK / DSA JSON (annotations with "elements", bare or in Girder records, one or a list).
Format detectFormat(std::string_view data);
const char* formatName(Format f);  // "json", "aperio", "ndpa", "halo", "asap", "histomicstk",
                                   // "bioimagene", "unknown"

// Reads any supported format, by its content. Throws ReadError for data it can't read at
// all (not a known format, malformed XML, NDPA without the slide geometry it needs).
ReadResult readAnnotations(std::string_view data, const ReadOptions& options = {});

// Aperio ImageScope XML (aperio-annotation-format.md): layers from <Annotation>, features
// from <Region> (freehand and rectangles as polygons, ellipses as 128-segment rings with
// the ellipse hint, rulers and arrows as lines, counter marks as points).
ReadResult readAperio(std::string_view xml, const ReadOptions& options = {});

// Indica Labs HALO XML (formats.md, "HALO XML"): layers from <Annotation>, features from
// <Region> by Type (Polygon, Rectangle, Ellipse, Ruler, Pin). A Polygon whose last vertex
// isn't its first is an open line, as HALO draws it. Negative regions become holes as in
// Aperio.
ReadResult readHalo(std::string_view xml, const ReadOptions& options = {});

// ASAP XML (formats.md, "ASAP XML"), also CAMELYON16/17's: a layer per group, in the root
// group's color as ASAP draws it, and one for annotations in no group, each in its own
// color. Dot a point, PointSet a multipoint, Polygon and Rectangle a polygon, Spline a
// polygon with the spline hint, Measurement a line from its first point to its last.
ReadResult readAsap(std::string_view xml, const ReadOptions& options = {});

// HistomicsTK / Digital Slide Archive annotation JSON (formats.md, "HistomicsTK"): a layer
// per annotation, a feature per vector element (point, polyline, rectangle, ellipse, circle,
// arrow, text, rectanglegrid); group as the class, label as the name, lineColor as the color.
// Raster elements (heatmap, griddata, image, pixelmap) are kept on the layer, not read.
ReadResult readHistomicstk(std::string_view json, const ReadOptions& options = {});

// BioImagene / VENTANA Image Viewer 3.x XML (formats.md, "BioImagene"): Aperio's structure
// with region types by name (rtPolyline, rtNegativePen, rtRuler) and text and areas as
// child elements. Negative regions become holes as in Aperio.
ReadResult readBioimagene(std::string_view xml, const ReadOptions& options = {});

// DICOM Microscopy Bulk Simple Annotations (formats.md, "DICOM"): a Part 10 file, explicit or
// implicit VR little endian. A layer per annotation group, a feature per annotation; codes,
// measurements and attributes not read are kept under "dicom".
ReadResult readDicom(std::string_view bytes, const ReadOptions& options = {});

// Hamamatsu NDP.view NDPA (ndpa-annotation-format.md): coordinates are nm from the slide's
// center, so options.slide must give width, height, mppX, mppY, offsetXnm and offsetYnm.
ReadResult readNdpa(std::string_view xml, const ReadOptions& options = {});

// ---- writing ----------------------------------------------------------------------------

// Something a writer couldn't put in its format, so reading the file back won't have it.
struct Drop {
    std::string where;  // a feature's or layer's id, or "document"
    std::string what;   // stable: "classes", "holes", "multipart", "properties", "layers", ...
    std::string detail; // for people
};

struct FormatWriteResult {
    std::string text;
    std::vector<Drop> drops;
};

// Aperio ImageScope XML (formats.md, Aperio "Writing"): a layer per <Annotation>; polygons
// as freehand, rectangles or ellipses, holes as negative regions; points as counter marks;
// arrows and rulers as two-point regions; a feature's class and color as region attributes
// (the "Class" and "Color" columns). What the reader kept under "aperio" is restored.
FormatWriteResult writeAperio(const Document& doc);

// Hamamatsu NDPA (formats.md, NDPA "Writing"): one annotation per feature (per part), in nm
// from the slide's center, so the slide's geometry is needed: `slide`, or the document's slide
// block (all six values). What the reader kept under "ndpa" is restored.
FormatWriteResult writeNdpa(const Document& doc, const std::optional<Slide>& slide = std::nullopt);

// ASAP XML (formats.md, ASAP "Writing"): a <Group> per layer (but the reader's "Ungrouped"
// layer, whose annotations are in no group), annotations in their original order.
FormatWriteResult writeAsap(const Document& doc);

// DICOM Microscopy Bulk Simple Annotations (formats.md, DICOM "Writing"): a Part 10 file
// (text holds its bytes) on the slide's full-resolution image. The slide's identity (study,
// patient, the image's UIDs) comes from `slide`, the slide's DICOM file (any instance of its
// full-resolution image; its first megabytes will do: the pixel data isn't read), or else
// from what the reader kept of a DICOM document. An annotation group per layer, class and
// graphic type.
struct DicomWriteOptions {
    std::string slide;
    std::string sopInstanceUid, seriesInstanceUid;  // new 2.25 UIDs when empty
    std::string contentDate, contentTime;           // now (UTC) when empty: YYYYMMDD, HHMMSS
};
FormatWriteResult writeDicom(const Document& doc, const DicomWriteOptions& options = {});

// Plain and QuPath GeoJSON (formats.md, "Plain GeoJSON"): a FeatureCollection of every
// layer's features in order, properties as they are, with objectType "annotation" added
// when missing and the layer's color when a feature has neither a color nor a class. What
// GeoJSON has no place for (layers, the class list, the slide block) is reported.
FormatWriteResult writeGeojson(const Document& doc, bool pretty = false);

// HistomicsTK / DSA JSON (formats.md, HistomicsTK "Writing"): a list with an annotation per
// layer (its Girder record when the reader kept one), an element per feature (per part).
// An element read from a file is written back as it was when it still fits the feature.
FormatWriteResult writeHistomicstk(const Document& doc);

}  // namespace wsiannotations
