export type Position = [number, number];
export interface Polygon { type: 'Polygon'; coordinates: Position[][] }
export interface MultiPolygon { type: 'MultiPolygon'; coordinates: Position[][][] }
export type Area = Polygon | MultiPolygon;
export interface Feature { type: 'Feature'; geometry: Area }

/** A ring as flat coordinates [x0, y0, x1, y1, ...]; a polygon is rings, outer first. */
export type FlatRing = Float64Array | number[];
export type FlatPolygon = FlatRing[];
export type FlatMultiPolygon = FlatPolygon[];

export interface Geometry {
  /** Clipper64 units per level-0 pixel (1/256 px), the same in every target. */
  readonly scale: number;
  /** The union of polygons and multipolygons: a Polygon, or a MultiPolygon for several pieces or none. */
  union(geometries: Array<Area | Feature>): Area;
  /** Square level-0 pixels: outer rings minus holes. */
  area(geometry: Area | Feature): number;
  readonly flat: {
    union(multipolygons: FlatMultiPolygon[]): Float64Array[][];
    area(multipolygon: FlatMultiPolygon): number;
  };
}

/** Loads the WebAssembly module (once). */
export function load(options?: object): Promise<Geometry>;
