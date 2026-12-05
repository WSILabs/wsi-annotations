// Export for machine learning (formats.md, "COCO and masks"): COCO JSON and label masks,
// with a small PNG encoder for the masks.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "internal.hpp"
#include "wsiannotations/formats.hpp"
#include "yyjson.h"

namespace wsiannotations {

namespace {

using geometry::Point;
using geometry::Ring;

std::string str(yyjson_val* v) { return yyjson_is_str(v) ? std::string(yyjson_get_str(v), yyjson_get_len(v)) : ""; }

std::string className(const Feature& f) {
    std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> d(yyjson_read(f.properties.data(), f.properties.size(), 0),
                                                         yyjson_doc_free);
    yyjson_val* root = d ? yyjson_doc_get_root(d.get()) : nullptr;
    yyjson_val* c = yyjson_is_obj(root) ? yyjson_obj_get(root, "classification") : nullptr;
    return yyjson_is_obj(c) ? str(yyjson_obj_get(c, "name")) : "";
}

// Each feature's label value (0: left out, with a drop), and the label names.
struct Labeling {
    std::vector<std::vector<uint32_t>> value;  // [layer][feature]
    std::vector<std::string> names;
};

Labeling label(const Document& doc, const LabelOptions& o, std::vector<Drop>& drops) {
    Labeling L;
    std::map<std::string, uint32_t> index;
    auto add = [&](const std::string& n) {
        if (!index.count(n)) {
            L.names.push_back(n);
            index[n] = uint32_t(L.names.size());
        }
    };
    const bool fixed = !o.names.empty();
    for (const std::string& n : o.names) add(n);
    if (!fixed && (o.by == LabelBy::Auto || o.by == LabelBy::Class))
        for (const Class& c : doc.classes) add(c.name);
    for (const Layer& l : doc.layers) {
        L.value.emplace_back();
        for (const Feature& f : l.features) {
            std::string name;
            if (o.by == LabelBy::Feature) name = f.id;
            else if (o.by == LabelBy::Layer) name = l.name;
            else {
                name = className(f);
                if (name.empty() && o.by == LabelBy::Auto) name = l.name;
            }
            uint32_t v = 0;
            if (name.empty()) {
                drops.push_back({f.id, "unlabeled", "the feature has no class"});
            } else if (fixed && !index.count(name)) {
                drops.push_back({f.id, "unlabeled", "label \"" + name + "\" isn't in the label list"});
            } else {
                if (o.by == LabelBy::Feature && index.count(name)) {
                    // Ids are unique within a document; a repeat gets its own value anyway.
                    L.names.push_back(name);
                    v = uint32_t(L.names.size());
                } else {
                    add(name);
                    v = index[name];
                }
            }
            L.value.back().push_back(v);
        }
    }
    return L;
}

// The level-0 region: the option, else the slide, else 0,0 to the features' far corner.
geometry::Bounds regionOf(const Document& doc, const std::optional<geometry::Bounds>& r) {
    if (r) {
        if (!(r->x1 > r->x0 && r->y1 > r->y0) || !std::isfinite(r->x0) || !std::isfinite(r->y0) ||
            !std::isfinite(r->x1) || !std::isfinite(r->y1))
            throw std::invalid_argument("the region is empty");
        return *r;
    }
    if (doc.slide && doc.slide->width && doc.slide->height && *doc.slide->width > 0 && *doc.slide->height > 0)
        return {0, 0, *doc.slide->width, *doc.slide->height};
    geometry::Bounds b{0, 0, 0, 0};
    for (const Layer& l : doc.layers)
        for (const Feature& f : l.features)
            for (const auto& part : f.geometry.parts)
                for (const auto& list : part)
                    for (const Point& p : list) {
                        b.x1 = std::max(b.x1, p.x);
                        b.y1 = std::max(b.y1, p.y);
                    }
    if (!(b.x1 > 0 && b.y1 > 0)) throw std::invalid_argument("the region is empty: no slide size and no features");
    return b;
}

void checkScale(double downsample) {
    if (!(downsample > 0) || !std::isfinite(downsample)) throw std::invalid_argument("downsample must be positive");
}

double signedArea(const Ring& r) {
    double a = 0;
    for (size_t i = 0; i + 1 < r.size(); ++i) a += r[i].x * r[i + 1].y - r[i + 1].x * r[i].y;
    return a / 2;
}

Ring open(Ring r) {
    if (r.size() > 1 && r.front() == r.back()) r.pop_back();
    return r;
}

}  // namespace

// ---- holes as cuts ----------------------------------------------------------------------

namespace detail {

// One open ring for a polygon with holes: each hole joined to the outline by a cut, a segment
// walked in and back out, from the hole's leftmost position to the nearest position on the
// ring so far. A segment walked twice adds nothing to the fill under either rule, so the
// holes stay holes whatever the cut crosses; holes run against the outline, for nonzero fill.
Ring keyhole(const geometry::Polygon& poly) {
    if (poly.empty()) return {};
    Ring merged = open(poly[0]);
    const double outer = signedArea(poly[0]);
    std::vector<Ring> holes;
    for (size_t i = 1; i < poly.size(); ++i) {
        Ring h = open(poly[i]);
        if (h.size() < 3) continue;
        Ring closed = h;
        closed.push_back(h.front());
        if ((signedArea(closed) > 0) == (outer > 0)) std::reverse(h.begin(), h.end());
        holes.push_back(std::move(h));
    }
    auto leftmost = [](const Ring& h) {
        return size_t(std::min_element(h.begin(), h.end(), [](const Point& a, const Point& b) {
                          return a.x < b.x || (a.x == b.x && a.y < b.y);
                      }) - h.begin());
    };
    std::sort(holes.begin(), holes.end(),
              [&](const Ring& a, const Ring& b) { return a[leftmost(a)].x < b[leftmost(b)].x; });
    for (const Ring& h : holes) {
        const size_t j = leftmost(h);
        size_t best = 0;
        double bestD = INFINITY;
        for (size_t i = 0; i < merged.size(); ++i) {
            const double dx = merged[i].x - h[j].x, dy = merged[i].y - h[j].y, d = dx * dx + dy * dy;
            if (d < bestD) bestD = d, best = i;
        }
        Ring out(merged.begin(), merged.begin() + std::ptrdiff_t(best) + 1);
        for (size_t k = 0; k <= h.size(); ++k) out.push_back(h[(j + k) % h.size()]);
        out.insert(out.end(), merged.begin() + std::ptrdiff_t(best), merged.end());
        merged = std::move(out);
    }
    return merged;
}

}  // namespace detail

// ---- COCO ------------------------------------------------------------------------------

FormatWriteResult writeCoco(const Document& doc, const CocoOptions& o) {
    checkScale(o.downsample);
    if (o.labels.by == LabelBy::Feature) throw std::invalid_argument("COCO labels by class or layer, not feature");
    if (o.tileSize < 0 || !std::isfinite(o.tileSize)) throw std::invalid_argument("tile size must not be negative");
    if (o.tileSize > 0 && !(o.tileOverlap >= 0 && o.tileOverlap < o.tileSize))
        throw std::invalid_argument("tile overlap must be at least 0 and less than the tile size");
    if (o.decimals < 0 || o.decimals > 12) throw std::invalid_argument("decimals must be 0 to 12");
    FormatWriteResult out;
    const geometry::Bounds region = regionOf(doc, o.region);
    const Labeling L = label(doc, o.labels, out.drops);
    const double ds = o.downsample;
    const double W = std::ceil((region.x1 - region.x0) / ds), H = std::ceil((region.y1 - region.y0) / ds);
    const double q = std::pow(10.0, o.decimals);
    auto round = [&](double v) { return std::round(v * q) / q; };

    // The tiles (output px from the region's corner), row by row.
    struct Tile {
        double x, y, w, h;
    };
    std::vector<Tile> tiles;
    double stepX = W, stepY = H, tw = W, th = H;
    if (o.tileSize > 0) {
        tw = th = o.tileSize;
        stepX = stepY = o.tileSize - o.tileOverlap;
    }
    size_t cols = 1, rows = 1;
    if (o.tileSize > 0) {
        cols = W <= tw ? 1 : size_t(std::ceil((W - tw) / stepX)) + 1;
        rows = H <= th ? 1 : size_t(std::ceil((H - th) / stepY)) + 1;
        if (double(cols) * double(rows) > 1e8) throw std::invalid_argument("too many tiles");
    }
    for (size_t r = 0; r < rows; ++r)
        for (size_t c = 0; c < cols; ++c) tiles.push_back({double(c) * stepX, double(r) * stepY, tw, th});

    // Which features reach which tiles, by their bounds.
    struct Item {
        size_t layer, feature;
    };
    std::vector<std::vector<Item>> perTile(tiles.size());
    std::vector<std::vector<geometry::MultiPolygon>> valid;
    for (const Layer& l : doc.layers) valid.emplace_back(l.features.size());
    for (size_t li = 0; li < doc.layers.size(); ++li)
        for (size_t fi = 0; fi < doc.layers[li].features.size(); ++fi) {
            const Feature& f = doc.layers[li].features[fi];
            if (!f.geometry.isArea()) {
                const bool point = f.geometry.type == GeometryType::Point || f.geometry.type == GeometryType::MultiPoint;
                out.drops.push_back({f.id, point ? "point" : "line", point ? "COCO has no points" : "COCO has no lines"});
                continue;
            }
            if (!L.value[li][fi]) continue;
            try {
                valid[li][fi] = geometry::makeValid(f.geometry.toMultiPolygon());
            } catch (const std::invalid_argument&) {
                out.drops.push_back({f.id, "out of range", "a coordinate is beyond what the geometry can hold"});
                continue;
            }
            geometry::Shape vs;
            vs.areas = valid[li][fi];
            const geometry::Bounds b = geometry::bounds(vs);
            if (b.empty()) continue;
            // Output px from the region's corner.
            const double bx0 = (b.x0 - region.x0) / ds, by0 = (b.y0 - region.y0) / ds;
            const double bx1 = (b.x1 - region.x0) / ds, by1 = (b.y1 - region.y0) / ds;
            if (bx1 < 0 || by1 < 0 || bx0 > W || by0 > H) continue;
            auto span = [](double lo, double hi, double step, double size, size_t n) {
                // Tiles k with k*step <= hi and k*step + size >= lo.
                const double a = std::max(0.0, std::ceil((lo - size) / step));
                const double z = std::floor(hi / step);
                return std::pair<size_t, size_t>(size_t(a), size_t(std::min(z, double(n) - 1)));
            };
            const auto [c0, c1] = span(bx0, bx1, stepX, tw, cols);
            const auto [r0, r1] = span(by0, by1, stepY, th, rows);
            for (size_t r = r0; r <= r1 && r < rows; ++r)
                for (size_t c = c0; c <= c1 && c < cols; ++c) perTile[r * cols + c].push_back({li, fi});
        }

    std::unique_ptr<yyjson_mut_doc, void (*)(yyjson_mut_doc*)> m(yyjson_mut_doc_new(nullptr), yyjson_mut_doc_free);
    yyjson_mut_doc* md = m.get();
    yyjson_mut_val* root = yyjson_mut_obj(md);
    yyjson_mut_doc_set_root(md, root);
    yyjson_mut_val* info = yyjson_mut_obj(md);
    yyjson_mut_obj_add_str(md, info, "description", "Exported by wsi-annotations");
    yyjson_mut_obj_add_val(md, root, "info", info);
    yyjson_mut_obj_add_val(md, root, "licenses", yyjson_mut_arr(md));
    yyjson_mut_val* images = yyjson_mut_arr(md);
    yyjson_mut_val* annotations = yyjson_mut_arr(md);

    std::string stem = o.imageName, ext;
    if (const size_t dot = stem.rfind('.'); dot != std::string::npos && stem.find('/', dot) == std::string::npos)
        ext = stem.substr(dot), stem.resize(dot);
    auto level0 = [&](double v, double origin) { return origin + v * ds; };

    int64_t imageId = 0, annotationId = 0;
    for (size_t t = 0; t < tiles.size(); ++t) {
        const Tile& tile = tiles[t];
        if (perTile[t].empty() && !o.emptyTiles && o.tileSize > 0) continue;
        // The tile in level-0 px; the annotations are cut to the part of it in the region (an
        // edge tile reaches past it, as padding).
        const geometry::Bounds rect{level0(tile.x, region.x0), level0(tile.y, region.y0),
                                    level0(tile.x + tile.w, region.x0), level0(tile.y + tile.h, region.y0)};
        const geometry::Bounds cut{rect.x0, rect.y0, std::min(rect.x1, region.x1), std::min(rect.y1, region.y1)};
        std::vector<yyjson_mut_val*> made;
        const int64_t id = imageId + 1;
        for (const Item& it : perTile[t]) {
            const Feature& f = doc.layers[it.layer].features[it.feature];
            // As every operation reads areas (and as the mask fills them): each polygon's rings
            // even-odd, the parts merged. A self-crossing outline's area is then what's filled.
            geometry::Shape s;
            s.areas = valid[it.layer][it.feature];
            s = geometry::clipToRect(s, cut);
            if (s.areas.empty()) continue;
            for (auto& poly : s.areas)
                for (auto& ring : poly)
                    for (Point& p : ring) p = {(p.x - rect.x0) / ds, (p.y - rect.y0) / ds};
            const double area = geometry::area(s.areas);
            if (!(area > 0)) continue;
            yyjson_mut_val* seg = yyjson_mut_arr(md);
            for (const auto& poly : s.areas) {
                const Ring r = detail::keyhole(poly);
                if (r.size() < 3) continue;
                yyjson_mut_val* flat = yyjson_mut_arr(md);
                for (const Point& p : r) {
                    yyjson_mut_arr_add_real(md, flat, round(p.x));
                    yyjson_mut_arr_add_real(md, flat, round(p.y));
                }
                yyjson_mut_arr_append(seg, flat);
            }
            if (!yyjson_mut_arr_size(seg)) continue;
            const geometry::Bounds b = geometry::bounds(s);
            yyjson_mut_val* a = yyjson_mut_obj(md);
            yyjson_mut_obj_add_int(md, a, "id", ++annotationId);
            yyjson_mut_obj_add_int(md, a, "image_id", id);
            yyjson_mut_obj_add_int(md, a, "category_id", L.value[it.layer][it.feature]);
            yyjson_mut_obj_add_val(md, a, "segmentation", seg);
            yyjson_mut_obj_add_real(md, a, "area", round(area));
            yyjson_mut_val* box = yyjson_mut_arr(md);
            for (double v : {b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0}) yyjson_mut_arr_add_real(md, box, round(v));
            yyjson_mut_obj_add_val(md, a, "bbox", box);
            yyjson_mut_obj_add_int(md, a, "iscrowd", 0);
            yyjson_mut_obj_add_strncpy(md, a, "feature_id", f.id.data(), f.id.size());
            made.push_back(a);
        }
        if (made.empty() && !o.emptyTiles && o.tileSize > 0) continue;
        ++imageId;
        yyjson_mut_val* img = yyjson_mut_obj(md);
        yyjson_mut_obj_add_int(md, img, "id", imageId);
        std::string name = o.imageName;
        if (o.tileSize > 0)
            name = stem + "_" + std::to_string(int64_t(std::floor(rect.x0))) + "_" +
                   std::to_string(int64_t(std::floor(rect.y0))) + ext;
        yyjson_mut_obj_add_strncpy(md, img, "file_name", name.data(), name.size());
        yyjson_mut_obj_add_int(md, img, "width", int64_t(tile.w));
        yyjson_mut_obj_add_int(md, img, "height", int64_t(tile.h));
        // Where the image is on the slide, to cut it out: level-0 px, and the downsample.
        yyjson_mut_obj_add_real(md, img, "x", round(rect.x0));
        yyjson_mut_obj_add_real(md, img, "y", round(rect.y0));
        yyjson_mut_obj_add_real(md, img, "downsample", ds);
        yyjson_mut_arr_append(images, img);
        for (yyjson_mut_val* a : made) yyjson_mut_arr_append(annotations, a);
    }
    yyjson_mut_obj_add_val(md, root, "images", images);
    yyjson_mut_obj_add_val(md, root, "annotations", annotations);
    yyjson_mut_val* cats = yyjson_mut_arr(md);
    for (size_t i = 0; i < L.names.size(); ++i) {
        yyjson_mut_val* c = yyjson_mut_obj(md);
        yyjson_mut_obj_add_int(md, c, "id", int64_t(i + 1));
        yyjson_mut_obj_add_strncpy(md, c, "name", L.names[i].data(), L.names[i].size());
        yyjson_mut_obj_add_str(md, c, "supercategory", "");
        yyjson_mut_arr_append(cats, c);
    }
    yyjson_mut_obj_add_val(md, root, "categories", cats);
    size_t len = 0;
    char* s = yyjson_mut_write(md, 0, &len);
    if (!s) throw std::runtime_error("writing COCO failed");
    out.text.assign(s, len);
    std::free(s);
    return out;
}

// ---- masks -----------------------------------------------------------------------------

namespace {

struct Edge {
    double x0, y0, x1, y1;  // y0 < y1
};

// Sets every pixel whose center is inside the rings (even-odd) to value.
void fill(const std::vector<Ring>& rings, uint32_t value, Mask& mask, const geometry::Bounds& region, double ds) {
    std::vector<Edge> edges;
    double ymin = INFINITY, ymax = -INFINITY;
    for (const Ring& r : rings)
        for (size_t i = 0; i < r.size(); ++i) {  // closed or not: the closing edge of a closed ring is empty
            const Point& a = r[i];
            const Point& b = r[(i + 1) % r.size()];
            Edge e{(a.x - region.x0) / ds, (a.y - region.y0) / ds, (b.x - region.x0) / ds, (b.y - region.y0) / ds};
            if (e.y0 == e.y1 || !std::isfinite(e.x0 + e.y0 + e.x1 + e.y1)) continue;
            if (e.y0 > e.y1) std::swap(e.x0, e.x1), std::swap(e.y0, e.y1);
            edges.push_back(e);
            ymin = std::min(ymin, e.y0);
            ymax = std::max(ymax, e.y1);
        }
    if (edges.empty()) return;
    // Rows whose centers (j + 0.5) are in [ymin, ymax).
    const double H = double(mask.height), W = double(mask.width);
    const double jStart = std::max(0.0, std::ceil(ymin - 0.5)), jEnd = std::min(H, std::ceil(ymax - 0.5));
    if (jStart >= jEnd) return;
    std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) { return a.y0 < b.y0; });
    std::vector<const Edge*> active;
    std::vector<double> xs;
    size_t next = 0;
    const int bpp = mask.bytesPerPixel;
    for (double j = jStart; j < jEnd; ++j) {
        const double yc = j + 0.5;
        while (next < edges.size() && edges[next].y0 <= yc) active.push_back(&edges[next++]);
        active.erase(std::remove_if(active.begin(), active.end(), [&](const Edge* e) { return e->y1 <= yc; }),
                     active.end());
        xs.clear();
        for (const Edge* e : active) xs.push_back(e->x0 + (yc - e->y0) * (e->x1 - e->x0) / (e->y1 - e->y0));
        std::sort(xs.begin(), xs.end());
        uint8_t* row = mask.pixels.data() + size_t(j) * mask.width * size_t(bpp);
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const double i0 = std::max(0.0, std::ceil(xs[k] - 0.5)), i1 = std::min(W, std::ceil(xs[k + 1] - 0.5));
            for (double i = i0; i < i1; ++i) {
                uint8_t* p = row + size_t(i) * size_t(bpp);
                for (int b = 0; b < bpp; ++b) p[b] = uint8_t(value >> (8 * b));
            }
        }
    }
}

}  // namespace

Mask rasterize(const Document& doc, const MaskOptions& o) {
    checkScale(o.downsample);
    if (!(o.lineWidth >= 0) || !std::isfinite(o.lineWidth)) throw std::invalid_argument("line width must not be negative");
    Mask mask;
    const geometry::Bounds region = regionOf(doc, o.region);
    const Labeling L = label(doc, o.labels, mask.drops);
    mask.labels = L.names;
    const double ds = o.downsample;
    const double W = std::ceil((region.x1 - region.x0) / ds), H = std::ceil((region.y1 - region.y0) / ds);
    const size_t n = L.names.size();
    mask.bytesPerPixel = n <= 0xFF ? 1 : n <= 0xFFFF ? 2 : 4;
    if (!(W >= 1 && H >= 1)) throw std::invalid_argument("the mask would be empty");
    if (W * H * mask.bytesPerPixel > 4294967296.0) throw std::invalid_argument("the mask would be over 4 GiB: downsample, or cut a region");
    mask.width = size_t(W);
    mask.height = size_t(H);
    mask.pixels.assign(mask.width * mask.height * size_t(mask.bytesPerPixel), 0);

    for (size_t li = 0; li < doc.layers.size(); ++li)
        for (size_t fi = 0; fi < doc.layers[li].features.size(); ++fi) {
            const Feature& f = doc.layers[li].features[fi];
            const uint32_t v = L.value[li][fi];
            const GeometryType t = f.geometry.type;
            if (t == GeometryType::Point || t == GeometryType::MultiPoint) {
                mask.drops.push_back({f.id, "point", "points have no area to fill"});
                continue;
            }
            if (!v) continue;
            if (f.geometry.isArea()) {
                for (const auto& part : f.geometry.parts) fill(part, v, mask, region, ds);
            } else if (o.lineWidth > 0) {
                for (const auto& part : f.geometry.parts)
                    for (const auto& line : part) {
                        if (line.size() < 2) continue;
                        geometry::MultiPolygon wide;
                        try {
                            wide = geometry::buffer(line, o.lineWidth * ds / 2);
                        } catch (const std::invalid_argument&) {
                            mask.drops.push_back({f.id, "out of range", "a coordinate is beyond what the geometry can hold"});
                            continue;
                        }
                        for (const auto& poly : wide) fill(poly, v, mask, region, ds);
                    }
            } else {
                mask.drops.push_back({f.id, "line", "lines are left out unless given a width"});
            }
        }
    return mask;
}

// ---- PNG -------------------------------------------------------------------------------

namespace {

uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0) {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
        return t;
    }();
    c = ~c;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

// Deflate with the fixed Huffman codes and only matches at distance 1 and the row above
// (filter Up makes repeated rows zeros): enough for masks, which are long runs.
class Deflater {
public:
    std::string out;
    void bits(uint32_t v, int n) {  // LSB first
        acc_ |= uint64_t(v) << nacc_;
        nacc_ += n;
        while (nacc_ >= 8) {
            out.push_back(char(acc_ & 0xFF));
            acc_ >>= 8;
            nacc_ -= 8;
        }
    }
    void huff(uint32_t code, int n) {  // Huffman codes go MSB first
        uint32_t r = 0;
        for (int i = 0; i < n; ++i) r |= ((code >> i) & 1) << (n - 1 - i);
        bits(r, n);
    }
    void literal(int v) {
        if (v < 144) huff(0x30 + v, 8);
        else huff(0x190 + (v - 144), 9);
    }
    void symbol(int s) {  // 256..287
        if (s < 280) huff(s - 256, 7);
        else huff(0xC0 + (s - 280), 8);
    }
    void length(int len) {  // 3..258
        static const int base[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const int extra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        int k = 28;
        while (base[k] > len) --k;
        symbol(257 + k);
        if (extra[k]) bits(uint32_t(len - base[k]), extra[k]);
    }
    void distance(uint32_t d) {  // 1..32768
        static const uint32_t base[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        static const int extra[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        int k = 29;
        while (base[k] > d) --k;
        huff(uint32_t(k), 5);
        if (extra[k]) bits(d - base[k], extra[k]);
    }
    void finish() {
        if (nacc_) out.push_back(char(acc_ & 0xFF));
        acc_ = 0;
        nacc_ = 0;
    }

private:
    uint64_t acc_ = 0;
    int nacc_ = 0;
};

std::string zlib(const std::vector<uint8_t>& data, size_t rowBytes) {
    Deflater z;
    z.out = std::string("\x78\x01", 2);
    z.bits(1, 1);  // final block
    z.bits(1, 2);  // fixed Huffman
    const size_t n = data.size();
    size_t i = 0;
    while (i < n) {
        // The longer of a run of the previous byte and a copy of the row above.
        size_t best = 0, dist = 0;
        if (i >= 1) {
            size_t k = 0;
            while (i + k < n && k < 258 && data[i + k] == data[i - 1 + k]) ++k;
            if (k >= 3) best = k, dist = 1;
        }
        if (rowBytes <= 32768 && i >= rowBytes) {
            size_t k = 0;
            while (i + k < n && k < 258 && data[i + k] == data[i - rowBytes + k]) ++k;
            if (k >= 3 && k > best) best = k, dist = rowBytes;
        }
        if (best) {
            z.length(int(best));
            z.distance(uint32_t(dist));
            i += best;
        } else {
            z.literal(data[i++]);
        }
    }
    z.symbol(256);
    z.finish();
    uint32_t a = 1, b = 0;
    for (size_t k = 0; k < n;) {
        const size_t stop = std::min(n, k + 5552);
        for (; k < stop; ++k) a += data[k], b += a;
        a %= 65521;
        b %= 65521;
    }
    const uint32_t adler = (b << 16) | a;
    for (int s = 24; s >= 0; s -= 8) z.out.push_back(char((adler >> s) & 0xFF));
    return z.out;
}

void chunk(std::string& png, const char* type, const std::string& data) {
    const uint32_t n = uint32_t(data.size());
    for (int s = 24; s >= 0; s -= 8) png.push_back(char((n >> s) & 0xFF));
    std::string body = std::string(type, 4) + data;
    png += body;
    const uint32_t c = crc32(reinterpret_cast<const uint8_t*>(body.data()), body.size());
    for (int s = 24; s >= 0; s -= 8) png.push_back(char((c >> s) & 0xFF));
}

}  // namespace

std::string encodePng(const Mask& mask) {
    if (mask.bytesPerPixel != 1 && mask.bytesPerPixel != 2)
        throw std::invalid_argument("PNG holds 8- or 16-bit masks; this one needs 32 bits");
    if (!mask.width || !mask.height || mask.width > 0x7FFFFFFF || mask.height > 0x7FFFFFFF)
        throw std::invalid_argument("the mask is empty or too large for PNG");
    const size_t bpp = size_t(mask.bytesPerPixel), rowBytes = mask.width * bpp;
    // Each row: filter Up (2), then the row minus the row above, big-endian samples.
    std::vector<uint8_t> raw((rowBytes + 1) * mask.height);
    std::vector<uint8_t> prev(rowBytes, 0), cur(rowBytes);
    for (size_t y = 0; y < mask.height; ++y) {
        const uint8_t* src = mask.pixels.data() + y * rowBytes;
        for (size_t x = 0; x < mask.width; ++x)
            for (size_t b = 0; b < bpp; ++b) cur[x * bpp + b] = src[x * bpp + (bpp - 1 - b)];
        uint8_t* dst = raw.data() + y * (rowBytes + 1);
        dst[0] = 2;
        for (size_t k = 0; k < rowBytes; ++k) dst[1 + k] = uint8_t(cur[k] - prev[k]);
        std::swap(prev, cur);
    }
    std::string png("\x89PNG\r\n\x1a\n", 8);
    std::string ihdr;
    for (uint32_t v : {uint32_t(mask.width), uint32_t(mask.height)})
        for (int s = 24; s >= 0; s -= 8) ihdr.push_back(char((v >> s) & 0xFF));
    ihdr += char(bpp * 8);
    ihdr += std::string("\0\0\0\0", 4);  // grayscale, deflate, adaptive filters, no interlace
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", zlib(raw, rowBytes + 1));
    chunk(png, "IEND", "");
    return png;
}

// ---- options from JSON (the C API) -----------------------------------------------------

namespace {

struct JsonDoc {
    std::unique_ptr<yyjson_doc, void (*)(yyjson_doc*)> d{nullptr, yyjson_doc_free};
    yyjson_val* root = nullptr;
    explicit JsonDoc(const std::string& text) {
        if (text.empty()) return;
        d.reset(yyjson_read(text.data(), text.size(), 0));
        root = d ? yyjson_doc_get_root(d.get()) : nullptr;
        if (!yyjson_is_obj(root)) throw std::invalid_argument("options must be a JSON object");
    }
};

double number(yyjson_val* v, const char* key) {
    if (!yyjson_is_num(v)) throw std::invalid_argument(std::string("option ") + key + " must be a number");
    return yyjson_get_num(v);
}

bool common(const char* key, yyjson_val* v, LabelOptions& labels, double& downsample,
            std::optional<geometry::Bounds>& region) {
    const std::string k = key;
    if (k == "label_by") {
        const std::string s = str(v);
        if (s == "auto") labels.by = LabelBy::Auto;
        else if (s == "class") labels.by = LabelBy::Class;
        else if (s == "layer") labels.by = LabelBy::Layer;
        else if (s == "feature") labels.by = LabelBy::Feature;
        else throw std::invalid_argument("label_by must be auto, class, layer or feature");
    } else if (k == "labels") {
        if (!yyjson_is_arr(v)) throw std::invalid_argument("labels must be a list of names");
        size_t i, n;
        yyjson_val* e;
        yyjson_arr_foreach(v, i, n, e) {
            if (!yyjson_is_str(e)) throw std::invalid_argument("labels must be a list of names");
            labels.names.push_back(str(e));
        }
    } else if (k == "downsample") {
        downsample = number(v, key);
    } else if (k == "region") {
        if (yyjson_is_null(v)) return true;
        if (!yyjson_is_arr(v) || yyjson_arr_size(v) != 4)
            throw std::invalid_argument("region must be [x, y, width, height] in level-0 px");
        double r[4];
        for (size_t i = 0; i < 4; ++i) r[i] = number(yyjson_arr_get(v, i), key);
        region = geometry::Bounds{r[0], r[1], r[0] + r[2], r[1] + r[3]};
    } else {
        return false;
    }
    return true;
}

}  // namespace

CocoOptions cocoOptionsFromJson(const std::string& json) {
    CocoOptions o;
    JsonDoc j(json);
    if (!j.root) return o;
    size_t i, n;
    yyjson_val *k, *v;
    yyjson_obj_foreach(j.root, i, n, k, v) {
        const char* key = yyjson_get_str(k);
        const std::string s = key;
        if (common(key, v, o.labels, o.downsample, o.region)) continue;
        if (s == "tile_size") o.tileSize = number(v, key);
        else if (s == "tile_overlap") o.tileOverlap = number(v, key);
        else if (s == "empty_tiles") {
            if (!yyjson_is_bool(v)) throw std::invalid_argument("empty_tiles must be true or false");
            o.emptyTiles = yyjson_get_bool(v);
        } else if (s == "image_name") {
            if (!yyjson_is_str(v)) throw std::invalid_argument("image_name must be a string");
            o.imageName = str(v);
        } else if (s == "decimals") o.decimals = int(number(v, key));
        else throw std::invalid_argument("unknown COCO option " + s);
    }
    return o;
}

MaskOptions maskOptionsFromJson(const std::string& json, bool* png) {
    MaskOptions o;
    JsonDoc j(json);
    if (!j.root) return o;
    size_t i, n;
    yyjson_val *k, *v;
    yyjson_obj_foreach(j.root, i, n, k, v) {
        const char* key = yyjson_get_str(k);
        if (common(key, v, o.labels, o.downsample, o.region)) continue;
        if (std::string(key) == "line_width") o.lineWidth = number(v, key);
        else if (png && std::string(key) == "png") {
            if (!yyjson_is_bool(v)) throw std::invalid_argument("png must be true or false");
            *png = yyjson_get_bool(v);
        } else throw std::invalid_argument(std::string("unknown mask option ") + key);
    }
    return o;
}

}  // namespace wsiannotations
