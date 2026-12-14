// Vendor annotation formats, read into the canonical model (formats.md, "Reading").
//
// Whatever a format has that the model doesn't is kept under a key named after the format
// ("aperio", "ndpa"), on the document, the layer or the feature, so a writer for the same
// format can restore it and every other writer passes it through.
#pragma once

#include <map>
#include <string>
#include <string_view>

#include "wsiannotations/json.hpp"

namespace wsiannotations {

enum class Format { Unknown, Json, Geojson, Qupath, Aperio, Ndpa, Halo, Asap, Histomicstk, Bioimagene, Dicom, Slidemaster,
                    Slideviewer };

// What the data is, from its content: canonical JSON (a document with "layers"), QuPath
// GeoJSON (features with QuPath's objectType, or 0.3's object_type), other GeoJSON, Aperio ImageScope XML
// (<Annotations> with <Vertex> vertices), BioImagene XML (the same, with rt… region types or
// its <SlideAnnotation> and <GridMap>), HALO XML (<Annotations> with <V> vertices), or
// Hamamatsu NDPA (<annotations> of <ndpviewstate>), ASAP XML (<ASAP_Annotations>), or
// HistomicsTK / DSA JSON (annotations with "elements", bare or in Girder records, one or a list),
// or 3DHISTECH SlideMaster's XML export (<annotation_meta_data>). Never Slideviewer: that's a
// folder, not one file (readAnnotationsFile).
Format detectFormat(std::string_view data);
const char* formatName(Format f);  // "json", "geojson", "qupath", "aperio", "ndpa", "halo", "asap",
                                   // "histomicstk", "bioimagene", "dicom", "slidemaster",
                                   // "slideviewer", "unknown"

// Reads any supported format, by its content. Throws ReadError for data it can't read at
// all (not a known format, malformed XML, NDPA without the slide geometry it needs).
ReadResult readAnnotations(std::string_view data, const ReadOptions& options = {});

// Reads a file as readAnnotations does, or an MRXS slide's SlideViewer annotations: given its
// .mrxs file or its data folder (readSlideviewerFolder). path is UTF-8. *format (if not null)
// gets what was read. Throws ReadError when the file can't be read ("missing-file").
ReadResult readAnnotationsFile(const std::string& path, const ReadOptions& options = {}, Format* format = nullptr);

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

// 3DHISTECH SlideViewer (formats.md, "3DHISTECH SlideViewer"): annotations saved into an MRXS
// slide's own files. `files` maps a file's name to its bytes: "Slidedat.ini", "Index.dat" and
// the data files slideviewerDataFiles names (names match ignoring case). Three layers:
// "Annotations" (regions, rulers as measure lines, arrows as points at their tip), "TMA cores"
// (circles) and "Markers" (points, their categories the document's classes). What the model
// has no place for is kept under "slideviewer". Only the records Index.dat lists are read:
// the data files also hold deleted and older versions. Throws ReadError for a slide without
// the files or the structure it needs.
using SlideFiles = std::map<std::string, std::string_view>;
ReadResult readSlideviewer(const SlideFiles& files, const ReadOptions& options = {});

// The data files (as Slidedat.ini's [DATAFILE] names them) that hold a slide's annotations,
// from its Slidedat.ini and Index.dat: the rest of the slide (its image tiles, gigabytes)
// needn't be loaded.
std::vector<std::string> slideviewerDataFiles(std::string_view slidedatIni, std::string_view indexDat);

// readSlideviewer on a slide on disk: its .mrxs file (the data folder beside it, of the same
// name) or the data folder itself. path is UTF-8.
ReadResult readSlideviewerFolder(const std::string& path, const ReadOptions& options = {});

// 3DHISTECH SlideMaster's XML export (formats.md, "SlideMaster's XML export"): regions as
// polygons and TMA cores as circles, in one layer. The export leaves out rulers, arrows,
// notes and markers.
ReadResult readSlidemaster(std::string_view xml, const ReadOptions& options = {});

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
// block (all six values). What the reader kept under "ndpa" is restored. NDPA has no holes or
// exclusions: each hole is written as a polygon of its own and a negative feature as an
// ordinary one, or with skipNegative both are left out (formats.md, "Negative polygons").
FormatWriteResult writeNdpa(const Document& doc, const std::optional<Slide>& slide = std::nullopt,
                            bool skipNegative = false);

// ASAP XML (formats.md, ASAP "Writing"): a <Group> per layer (but the reader's "Ungrouped"
// layer, whose annotations are in no group), annotations in their original order. Holes and
// negative features as writeNdpa, skipNegative too.
FormatWriteResult writeAsap(const Document& doc, bool skipNegative = false);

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

// Plain GeoJSON (formats.md, "Plain GeoJSON"): a FeatureCollection of every layer's features
// in order, properties as the model has them, and the layer's color when a feature has
// neither a color nor a class. What GeoJSON has no place for (layers, the class list, the
// slide block) is reported.
FormatWriteResult writeGeojson(const Document& doc, bool pretty = false);

// QuPath GeoJSON (formats.md, "QuPath GeoJSON"): writeGeojson's collection in QuPath's
// form: objectType "annotation" added when missing, and the description and an arrow's
// heads in QuPath's metadata, where QuPath reads them.
FormatWriteResult writeQupath(const Document& doc, bool pretty = false);

// HistomicsTK / DSA JSON (formats.md, HistomicsTK "Writing"): a list with an annotation per
// layer (its Girder record when the reader kept one), an element per feature (per part).
// An element read from a file is written back as it was when it still fits the feature.
FormatWriteResult writeHistomicstk(const Document& doc);

// ---- Export for machine learning: COCO and label masks (formats.md, "COCO and masks") ----

// What a feature is labeled by. Auto: its class (properties.classification.name) when it
// has one, else its layer's name. Feature (masks only): each feature its own value, an
// instance mask.
enum class LabelBy { Auto, Class, Layer, Feature };

struct LabelOptions {
    LabelBy by = LabelBy::Auto;
    // The labels, in order: values (mask) and category ids (COCO) are 1, 2, ... in this
    // order, the same on every slide. Features whose label isn't listed are left out. When
    // empty: the document's classes, then other labels as they appear (Feature: the
    // features in order).
    std::vector<std::string> names;
};

struct CocoOptions {
    LabelOptions labels;
    double downsample = 1;                    // output pixels are this many level-0 pixels wide
    std::optional<geometry::Bounds> region;   // level-0 px; default the slide (else 0,0 to the features' far corner)
    double tileSize = 0;                      // output px; 0: one image, the whole region
    double tileOverlap = 0;                   // output px, between neighboring tiles
    bool emptyTiles = false;                  // keep tiles with no annotation
    std::string imageName = "slide.png";      // file_name; a tile's is <stem>_<x>_<y><ext>, x and y in level-0 px
    int decimals = 2;                         // coordinates, area and boxes rounded to this many
};
// COCO object detection / instance segmentation JSON: an image per tile (or one for the
// whole region), a category per label, and an annotation per area feature (per tile it
// reaches, clipped to it) with its polygons, holes joined to the outline by a cut so they
// stay holes. Areas are read as every operation reads them (makeValid), so a self-crossing
// outline's polygons and area are what's filled, as in the mask. Lines and points have no place and are reported, as is anything unlabeled.
FormatWriteResult writeCoco(const Document& doc, const CocoOptions& options = {});

struct MaskOptions {
    LabelOptions labels;
    double downsample = 1;
    std::optional<geometry::Bounds> region;   // as CocoOptions
    double lineWidth = 0;                     // output px; lines are drawn this wide, or left out when 0
};
// A label mask: row-major, one value per pixel (0 background), little-endian when wider
// than a byte. A pixel takes a feature's value when its center is inside the feature
// (holes excluded); later features paint over earlier ones.
struct Mask {
    size_t width = 0, height = 0;
    int bytesPerPixel = 1;           // 1, 2 or 4: the fewest that hold every value
    std::vector<uint8_t> pixels;
    std::vector<std::string> labels;  // value i + 1 is labels[i]
    std::vector<Drop> drops;
};
// Throws std::invalid_argument for an empty region or a mask over 4 GiB.
Mask rasterize(const Document& doc, const MaskOptions& options = {});
// A grayscale PNG (8- or 16-bit) of a mask; std::invalid_argument for a 4-byte one.
std::string encodePng(const Mask& mask);

// The options as JSON objects (the C API's form; keys in formats.md); std::invalid_argument
// for a key or value it doesn't know.
CocoOptions cocoOptionsFromJson(const std::string& json);
// With png, also takes "png": true or false (the C API's choice of output) into *png.
MaskOptions maskOptionsFromJson(const std::string& json, bool* png = nullptr);

}  // namespace wsiannotations
