export type Position = [number, number];
export interface Polygon { type: 'Polygon'; coordinates: Position[][] }
export interface MultiPolygon { type: 'MultiPolygon'; coordinates: Position[][][] }
export interface LineString { type: 'LineString'; coordinates: Position[] }
export interface MultiLineString { type: 'MultiLineString'; coordinates: Position[][] }
export type Area = Polygon | MultiPolygon;
export type Lines = LineString | MultiLineString;
export interface Feature<G> { type: 'Feature'; geometry: G }

/** µm per level-0 pixel: makes distances and measurements µm. */
export interface Units { mppX: number; mppY: number }
export type Join = 'round' | 'miter' | 'square' | 'bevel';
/** round caps; flat at the line's ends; square: flat, extended past them by the distance. */
export type End = 'round' | 'flat' | 'square';

export interface OffsetOptions { join?: Join; miterLimit?: number; units?: Units }
export interface BufferOptions extends OffsetOptions { end?: End }
export interface MeasureOptions { units?: Units }

/** A ring or line as flat coordinates [x0, y0, x1, y1, ...]; a polygon is rings, outer first. */
export type Flat = Float64Array | number[];

export interface Geometry {
  /** Clipper64 units per level-0 pixel (1/256 px), the same in every target. */
  readonly scale: number;
  union(geometries: Array<Area | Feature<Area>>): Area;
  difference(a: Area | Feature<Area>, b: Area | Feature<Area>): Area;
  intersection(a: Area | Feature<Area>, b: Area | Feature<Area>): Area;
  symmetricDifference(a: Area | Feature<Area>, b: Area | Feature<Area>): Area;
  offset(g: Area | Feature<Area>, distance: number, options?: OffsetOptions): Area;
  buffer(g: Lines | Feature<Lines>, distance: number, options?: BufferOptions): Area;
  simplify<G extends Area | Lines>(g: G | Feature<G>, tolerance: number, options?: MeasureOptions): G;
  split(g: Area | Feature<Area>, lines: Array<Lines | Feature<Lines>>): MultiPolygon;
  /** Square pixels, or µm² with units. */
  area(g: Area | Feature<Area>, options?: MeasureOptions): number;
  /** A line's length or polygons' perimeter: pixels, or µm with units. */
  length(g: Area | Lines | Feature<Area | Lines>, options?: MeasureOptions): number;
  /** The WebAssembly module's flat-coordinate functions. */
  readonly flat: {
    union(multipolygons: Flat[][][]): Float64Array[][];
    difference(a: Flat[][], b: Flat[][]): Float64Array[][];
    intersection(a: Flat[][], b: Flat[][]): Float64Array[][];
    symmetricDifference(a: Flat[][], b: Flat[][]): Float64Array[][];
    offset(a: Flat[][], distance: number, options: OffsetOptions): Float64Array[][];
    buffer(lines: Flat[], distance: number, options: BufferOptions): Float64Array[][];
    simplifyAreas(a: Flat[][], tolerance: number, options: MeasureOptions): Float64Array[][];
    simplifyLines(lines: Flat[], tolerance: number, options: MeasureOptions): Float64Array[];
    split(a: Flat[][], lines: Flat[]): Float64Array[][];
    area(a: Flat[][], options: MeasureOptions): number;
    perimeter(a: Flat[][], options: MeasureOptions): number;
    length(lines: Flat[], options: MeasureOptions): number;
  };
}

/** Loads the WebAssembly module (once). */
export function load(options?: object): Promise<Geometry>;
