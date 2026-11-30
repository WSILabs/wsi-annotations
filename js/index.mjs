// @wsilabs/wsiannotations-geometry: the library's geometry (Clipper2 2.0.1, as openscope-qt
// and the server use) in the browser, on GeoJSON geometries in level-0 pixels.
//
//   import { load } from '@wsilabs/wsiannotations-geometry';
//   const geo = await load();
//   const merged = geo.union([polygonA, polygonB]);   // GeoJSON in, GeoJSON out
//   geo.area(merged);
//
// No readers: the browser speaks canonical GeoJSON and never parses vendor files.
import createGeometryModule from './dist/wsiannotations-geometry.mjs';

let loading = null;

/** Loads the WebAssembly module once; resolves to the geometry API. */
export function load(options = {}) {
  if (!loading) loading = createGeometryModule(options).then(api);
  return loading;
}

function api(m) {
  return {
    /** Clipper64 units per level-0 pixel (1/256 px), the same in every target. */
    scale: m.scale,

    /** The union of Polygon and MultiPolygon geometries. A Polygon, or a MultiPolygon when
     * there are several pieces or none. Ring orientation doesn't matter. */
    union(geometries) {
      return toGeoJSON(m.union(geometries.map(toFlat)));
    },

    /** Area in square level-0 pixels: outer rings minus holes. */
    area(geometry) {
      return m.area(toFlat(geometry));
    },

    /** The same operations on flat rings, without GeoJSON conversion: a multipolygon is
     * an array of polygons, a polygon an array of rings, a ring a Float64Array
     * [x0, y0, x1, y1, ...]. */
    flat: {
      union: (multipolygons) => m.union(multipolygons),
      area: (multipolygon) => m.area(multipolygon),
    },
  };
}

function flatRing(ring) {
  const out = new Float64Array(ring.length * 2);
  for (let i = 0; i < ring.length; i++) {
    out[2 * i] = ring[i][0];
    out[2 * i + 1] = ring[i][1];
  }
  return out;
}

function toFlat(geometry) {
  const g = geometry && geometry.type === 'Feature' ? geometry.geometry : geometry;
  if (!g || (g.type !== 'Polygon' && g.type !== 'MultiPolygon'))
    throw new TypeError('expected a Polygon or MultiPolygon geometry');
  const polygons = g.type === 'Polygon' ? [g.coordinates] : g.coordinates;
  return polygons.map((rings) => rings.map(flatRing));
}

function toGeoJSON(multipolygon) {
  const coords = multipolygon.map((rings) =>
    rings.map((flat) => {
      const ring = [];
      for (let i = 0; i < flat.length; i += 2) ring.push([flat[i], flat[i + 1]]);
      return ring;
    }),
  );
  return coords.length === 1
    ? { type: 'Polygon', coordinates: coords[0] }
    : { type: 'MultiPolygon', coordinates: coords };
}
