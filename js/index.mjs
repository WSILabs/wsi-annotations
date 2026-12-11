// @wsilabs/wsiannotations-geometry: the library's geometry (Clipper2 3.0.0, as openscope-qt
// and the server use) in the browser, on GeoJSON geometries in level-0 pixels.
//
//   import { load } from '@wsilabs/wsiannotations-geometry';
//   const geo = await load();
//   const merged = geo.union([polygonA, polygonB]);              // GeoJSON in, GeoJSON out
//   const band = geo.buffer(line, 200, { end: 'flat', units: { mppX: 0.25, mppY: 0.25 } });
//   geo.area(band, { units: { mppX: 0.25, mppY: 0.25 } });       // µm²
//
// Distances and measurements are in pixels unless options.units gives µm per pixel. No
// readers: the browser speaks canonical GeoJSON and never parses vendor files.
import createGeometryModule from './dist/wsiannotations-geometry.mjs';

let loading = null;

/** Loads the WebAssembly module once; resolves to the geometry API. */
export function load(options = {}) {
  if (!loading) loading = createGeometryModule(options).then(api);
  return loading;
}

function api(m) {
  const areas = (g) => toFlatAreas(g);
  return {
    /** Clipper64 units per level-0 pixel (1/256 px), the same in every target. */
    gridScale: m.scale,

    /** The union of Polygon and MultiPolygon geometries. */
    union: (geometries) => toGeoJSON(m.union(geometries.map(areas))),
    /** a minus b. */
    difference: (a, b) => toGeoJSON(m.difference(areas(a), areas(b))),
    /** What a and b share. */
    intersection: (a, b) => toGeoJSON(m.intersection(areas(a), areas(b))),
    /** What's in exactly one of a and b. */
    symmetricDifference: (a, b) => toGeoJSON(m.symmetricDifference(areas(a), areas(b))),

    /** Grows (distance > 0) or shrinks (< 0) polygons, merged first. options: join, miterLimit, units. */
    offset: (g, distance, options = {}) => toGeoJSON(m.offset(areas(g), distance, options)),
    /** The area within distance of a LineString or MultiLineString, both sides.
     * options: join, end ('round' | 'flat' | 'square'), miterLimit, units. */
    buffer: (g, distance, options = {}) => toGeoJSON(m.buffer(toFlatLines(g), distance, options)),
    /** Fewer vertices, each within tolerance; areas stay valid. options: units. The input's type comes back. */
    simplify(g, tolerance, options = {}) {
      const geom = unwrap(g);
      if (geom && (geom.type === 'LineString' || geom.type === 'MultiLineString')) {
        const lines = m.simplifyLines(toFlatLines(geom), tolerance, options).map(fromFlat);
        return geom.type === 'LineString'
          ? { type: 'LineString', coordinates: lines[0] }
          : { type: 'MultiLineString', coordinates: lines };
      }
      return toGeoJSON(m.simplifyAreas(areas(geom), tolerance, options));
    },
    /** Cuts polygons along lines (as openscope-qt does); the pieces as a MultiPolygon. */
    split: (g, lines) => toGeoJSON(m.split(areas(g), lines.flatMap(toFlatLines)), true),

    /** Outer rings minus holes: square pixels, or µm² with options.units. */
    area: (g, options = {}) => m.area(areas(g), options),
    /** A line's length, or polygons' perimeter: pixels, or µm with options.units. */
    length(g, options = {}) {
      const geom = unwrap(g);
      return geom && (geom.type === 'LineString' || geom.type === 'MultiLineString')
        ? m.length(toFlatLines(geom), options)
        : m.perimeter(areas(geom), options);
    },

    // ---- predicates and distance: any GeoJSON geometries, with shapely's meanings ----
    intersects: (a, b) => m.holds(toShape(a), 'intersects', toShape(b), 0, {}),
    disjoint: (a, b) => m.holds(toShape(a), 'disjoint', toShape(b), 0, {}),
    /** They meet only on their boundaries. */
    touches: (a, b) => m.holds(toShape(a), 'touches', toShape(b), 0, {}),
    /** a is inside b: a point on the boundary of b is coveredBy b, but not within it. */
    within: (a, b) => m.holds(toShape(a), 'within', toShape(b), 0, {}),
    coveredBy: (a, b) => m.holds(toShape(a), 'coveredBy', toShape(b), 0, {}),
    contains: (a, b) => m.holds(toShape(a), 'contains', toShape(b), 0, {}),
    covers: (a, b) => m.holds(toShape(a), 'covers', toShape(b), 0, {}),
    equals: (a, b) => m.holds(toShape(a), 'equals', toShape(b), 0, {}),
    /** Within distance of each other: pixels, or µm with options.units. */
    dwithin: (a, b, distance, options = {}) => m.holds(toShape(a), 'dwithin', toShape(b), distance, options),
    /** The shortest distance between them; 0 when they intersect. */
    distance: (a, b, options = {}) => m.distance(toShape(a), toShape(b), options),
    /** The closest pair of points, one on each: [[ax, ay], [bx, by]]. */
    nearestPoints(a, b) {
      const r = m.nearestPoints(toShape(a), toShape(b), {});
      return [[r[0], r[1]], [r[2], r[3]]];
    },
    /** The indices of the items for which "item <predicate> region" holds, e.g.
     * select(cells, 'within', tumor) or select(cells, 'dwithin', tumor, { distance: 100, units }). */
    select: (items, predicate, region, options = {}) =>
      Array.from(m.select(items.map(toShape), predicate, toShape(region), options.distance ?? 0, options)),
    /** select for points as a flat Float64Array [x0, y0, x1, y1, ...]; a Uint32Array of indices. */
    selectPoints: (xy, predicate, region, options = {}) =>
      m.selectPoints(xy, predicate, toShape(region), options.distance ?? 0, options),

    // ---- bounds, clipping to a rectangle, representative points ----
    /** [x0, y0, x1, y1]: the bounding box. */
    bounds: (g) => Array.from(m.bounds(toShape(g))),
    /** The bounding box as a Polygon. */
    envelope(g) {
      const [x0, y0, x1, y1] = m.bounds(toShape(g));
      return { type: 'Polygon', coordinates: [[[x0, y0], [x1, y0], [x1, y1], [x0, y1], [x0, y0]]] };
    },
    /** The part inside the rectangle (edges included), fast: for cutting annotations into
     * tiles. The result has the input's kind. */
    clipByRect(g, x0, y0, x1, y1) {
      const geom = unwrap(g);
      return fromShape(m.clipByRect(toShape(geom), x0, y0, x1, y1), geom.type);
    },
    /** The center of mass, as a Point; it may lie outside a concave shape. */
    centroid: (g) => ({ type: 'Point', coordinates: Array.from(m.centroid(toShape(g))) }),
    /** A Point on the geometry, for a label: inside areas, as far from their edges as possible. */
    pointOnSurface: (g) => ({ type: 'Point', coordinates: Array.from(m.pointOnSurface(toShape(g))) }),
    /** The largest circle inside areas: { center: [x, y], radius }. */
    maximumInscribedCircle(g, precision = 0) {
      const r = m.maximumInscribedCircle(toFlatAreas(g), precision);
      return { center: [r[0], r[1]], radius: r[2] };
    },

    // ---- convex hull and size (pixels, or µm with options.units) ----
    /** The smallest convex polygon around the geometry. */
    convexHull(g) {
      const pts = fromFlat(m.convexHull(toShape(g)));
      if (pts.length === 1) return { type: 'Point', coordinates: pts[0] };
      if (pts.length === 2) return { type: 'LineString', coordinates: pts };
      return { type: 'Polygon', coordinates: [pts] };
    },
    /** The largest dimension (maximum Feret diameter): { length, line } (line in pixels). */
    feretDiameter(g, options = {}) {
      const r = m.feretDiameter(toShape(g), options);
      return { length: r[4], line: { type: 'LineString', coordinates: [[r[0], r[1]], [r[2], r[3]]] } };
    },
    /** The smallest-area rectangle at any angle: { polygon, length, width }, length >= width. */
    minimumRotatedRectangle(g, options = {}) {
      const r = m.minimumRotatedRectangle(toShape(g), options);
      return { polygon: { type: 'Polygon', coordinates: [fromFlat(r.corners)] }, length: r.length, width: r.width };
    },
    /** The narrowest the geometry is at any angle. */
    minimumWidth: (g, options = {}) => m.minimumWidth(toShape(g), options),
    /** The smallest circle around the geometry: { center: [x, y], radius }. */
    minimumBoundingCircle(g, options = {}) {
      const r = m.minimumBoundingCircle(toShape(g), options);
      return { center: [r[0], r[1]], radius: r[2] };
    },

    // ---- agreement: two annotators, or a model and ground truth ----
    /** How much two areas overlap, each merged first: { intersection, union, areaA, areaB,
     * iou, dice } (areas in pixels², or µm² with options.units). */
    overlap: (a, b, options = {}) => m.overlap(toFlatAreas(a), toFlatAreas(b), options),
    iou: (a, b) => m.overlap(toFlatAreas(a), toFlatAreas(b), {}).iou,
    dice: (a, b) => m.overlap(toFlatAreas(a), toFlatAreas(b), {}).dice,
    /** As shapely: the farthest any vertex of one lies from the other's edges, both ways. */
    hausdorffDistance: (a, b, options = {}) => m.hausdorffDistance(toShape(a), toShape(b), options.densify ?? 0, options),

    // ---- concave hull, validity, affine transforms ----
    /** A tighter outline than the convex hull (GEOS's method): ratio 1 is convex, 0 tightest. */
    concaveHull(g, ratio = 0) {
      const pts = fromFlat(m.concaveHull(toShape(g), ratio));
      if (pts.length === 1) return { type: 'Point', coordinates: pts[0] };
      if (pts.length === 2) return { type: 'LineString', coordinates: pts };
      return { type: 'Polygon', coordinates: [pts] };
    },
    /** { valid, reason, where }: whether areas are valid by the OGC rules, and if not why. */
    isValid(g) {
      const geom = unwrap(g);
      if (!geom || (geom.type !== 'Polygon' && geom.type !== 'MultiPolygon')) return { valid: true, reason: '', where: [0, 0] };
      return m.isValid(toFlatAreas(geom));
    },
    /** Valid areas covering what g encloses (a bow tie becomes two triangles). */
    makeValid: (g) => toGeoJSON(m.makeValid(toFlatAreas(g))),
    /** Areas with their holes filled: those of at most maxArea (px², or µm² with options.units;
     * Infinity, the default, for all). An island in a filled hole merges into its surroundings. */
    fillHoles: (g, maxArea = Infinity, options = {}) => toGeoJSON(m.fillHoles(toFlatAreas(g), maxArea, options)),
    /** Areas without their parts smaller than minArea (holes subtracted; px², or µm² with options.units). */
    removeSmallPieces: (g, minArea, options = {}) => toGeoJSON(m.removeSmallPieces(toFlatAreas(g), minArea, options)),
    /** x' = a x + b y + xoff, y' = d x + e y + yoff; matrix [a, b, d, e, xoff, yoff] (shapely's order). */
    affineTransform(g, [a, b, d, e, xoff, yoff]) {
      const geom = unwrap(g);
      return fromShape(m.affineTransform(toShape(geom), a, b, d, e, xoff, yoff), geom.type);
    },
    translate(g, xoff = 0, yoff = 0) {
      return this.affineTransform(g, [1, 0, 0, 1, xoff, yoff]);
    },
    /** About origin: 'center' (of the bounds, the default, as shapely), 'centroid', or [x, y]. */
    scale(g, xfact = 1, yfact = 1, origin = 'center') {
      const [x0, y0] = this._origin(g, origin);
      return this.affineTransform(g, [xfact, 0, 0, yfact, x0 - xfact * x0, y0 - yfact * y0]);
    },
    /** Degrees, as shapely: positive is counter-clockwise with y up (clockwise on screen). */
    rotate(g, angle, origin = 'center') {
      const r = (angle * Math.PI) / 180, c = Math.cos(r), s = Math.sin(r);
      const [x0, y0] = this._origin(g, origin);
      return this.affineTransform(g, [c, -s, s, c, x0 - c * x0 + s * y0, y0 - s * x0 - c * y0]);
    },
    skew(g, xs = 0, ys = 0, origin = 'center') {
      const tx = Math.tan((xs * Math.PI) / 180), ty = Math.tan((ys * Math.PI) / 180);
      const [x0, y0] = this._origin(g, origin);
      return this.affineTransform(g, [1, tx, ty, 1, -y0 * tx, -x0 * ty]);
    },
    _origin(g, origin) {
      if (origin === 'center') {
        const [x0, y0, x1, y1] = m.bounds(toShape(g));
        return [(x0 + x1) / 2, (y0 + y1) / 2];
      }
      if (origin === 'centroid') return Array.from(m.centroid(toShape(g)));
      return origin;
    },

    /** The same operations on flat coordinates, without GeoJSON conversion: a
     * multipolygon is an array of polygons, a polygon an array of rings, and a ring or line
     * a Float64Array [x0, y0, x1, y1, ...]. */
    flat: m,
  };
}

function unwrap(g) {
  return g && g.type === 'Feature' ? g.geometry : g;
}

function flatRing(points) {
  const out = new Float64Array(points.length * 2);
  for (let i = 0; i < points.length; i++) {
    out[2 * i] = points[i][0];
    out[2 * i + 1] = points[i][1];
  }
  return out;
}

function fromFlat(flat) {
  const pts = [];
  for (let i = 0; i < flat.length; i += 2) pts.push([flat[i], flat[i + 1]]);
  return pts;
}

// Back from { points, lines, areas } to GeoJSON of the kind `type` names.
function fromShape(s, type) {
  if (type === 'Point' || type === 'MultiPoint') {
    const pts = fromFlat(s.points);
    return pts.length === 1 && type === 'Point' ? { type: 'Point', coordinates: pts[0] } : { type: 'MultiPoint', coordinates: pts };
  }
  if (type === 'LineString' || type === 'MultiLineString') {
    const lines = s.lines.map(fromFlat);
    return lines.length === 1 && type === 'LineString'
      ? { type: 'LineString', coordinates: lines[0] }
      : { type: 'MultiLineString', coordinates: lines };
  }
  return toGeoJSON(s.areas);
}

// Any geometry as { points, lines, areas } of flat coordinates, for the predicates.
function toShape(geometry) {
  const g = unwrap(geometry);
  switch (g && g.type) {
    case 'Point': return { points: new Float64Array(g.coordinates.slice(0, 2)) };
    case 'MultiPoint': return { points: flatRing(g.coordinates) };
    case 'LineString':
    case 'MultiLineString': return { lines: toFlatLines(g) };
    case 'Polygon':
    case 'MultiPolygon': return { areas: toFlatAreas(g) };
    default: throw new TypeError('expected a GeoJSON geometry');
  }
}

function toFlatAreas(geometry) {
  const g = unwrap(geometry);
  if (!g || (g.type !== 'Polygon' && g.type !== 'MultiPolygon'))
    throw new TypeError('expected a Polygon or MultiPolygon geometry');
  const polygons = g.type === 'Polygon' ? [g.coordinates] : g.coordinates;
  return polygons.map((rings) => rings.map(flatRing));
}

function toFlatLines(geometry) {
  const g = unwrap(geometry);
  if (!g || (g.type !== 'LineString' && g.type !== 'MultiLineString'))
    throw new TypeError('expected a LineString or MultiLineString geometry');
  return (g.type === 'LineString' ? [g.coordinates] : g.coordinates).map(flatRing);
}

// A Polygon, or a MultiPolygon for several pieces or none (always a MultiPolygon if multi).
function toGeoJSON(multipolygon, multi = false) {
  const coords = multipolygon.map((rings) => rings.map(fromFlat));
  return coords.length === 1 && !multi
    ? { type: 'Polygon', coordinates: coords[0] }
    : { type: 'MultiPolygon', coordinates: coords };
}
