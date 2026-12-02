export type Position = [number, number];
export interface Polygon { type: 'Polygon'; coordinates: Position[][] }
export interface MultiPolygon { type: 'MultiPolygon'; coordinates: Position[][][] }
export interface LineString { type: 'LineString'; coordinates: Position[] }
export interface MultiLineString { type: 'MultiLineString'; coordinates: Position[][] }
export type Area = Polygon | MultiPolygon;
export interface Point { type: 'Point'; coordinates: Position }
export interface MultiPoint { type: 'MultiPoint'; coordinates: Position[] }
export type AnyGeometry = Point | MultiPoint | LineString | MultiLineString | Area | Feature<any>;
export type Predicate = 'intersects' | 'disjoint' | 'touches' | 'within' | 'coveredBy' | 'contains' | 'covers' | 'equals' | 'dwithin';
export interface SelectOptions { distance?: number; units?: Units }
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
  readonly gridScale: number;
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
  intersects(a: AnyGeometry, b: AnyGeometry): boolean;
  disjoint(a: AnyGeometry, b: AnyGeometry): boolean;
  /** They meet only on their boundaries. */
  touches(a: AnyGeometry, b: AnyGeometry): boolean;
  /** a is inside b: a point on the boundary of b is coveredBy b, but not within it. */
  within(a: AnyGeometry, b: AnyGeometry): boolean;
  coveredBy(a: AnyGeometry, b: AnyGeometry): boolean;
  contains(a: AnyGeometry, b: AnyGeometry): boolean;
  covers(a: AnyGeometry, b: AnyGeometry): boolean;
  equals(a: AnyGeometry, b: AnyGeometry): boolean;
  dwithin(a: AnyGeometry, b: AnyGeometry, distance: number, options?: MeasureOptions): boolean;
  distance(a: AnyGeometry, b: AnyGeometry, options?: MeasureOptions): number;
  nearestPoints(a: AnyGeometry, b: AnyGeometry): [Position, Position];
  /** Indices of the items for which "item <predicate> region" holds. */
  select(items: AnyGeometry[], predicate: Predicate, region: AnyGeometry, options?: SelectOptions): number[];
  /** select for points as flat [x0, y0, x1, y1, ...]. */
  selectPoints(xy: Flat, predicate: Predicate, region: AnyGeometry, options?: SelectOptions): Uint32Array;
  /** [x0, y0, x1, y1]. */
  bounds(g: AnyGeometry): [number, number, number, number];
  envelope(g: AnyGeometry): Polygon;
  /** The part inside the rectangle (edges included), fast, for tiles; the input's kind. */
  clipByRect<G extends AnyGeometry>(g: G, x0: number, y0: number, x1: number, y1: number): G;
  centroid(g: AnyGeometry): Point;
  /** A point on the geometry, for a label: inside areas, far from their edges. */
  pointOnSurface(g: AnyGeometry): Point;
  maximumInscribedCircle(g: Area | Feature<Area>, precision?: number): { center: Position; radius: number };
  convexHull(g: AnyGeometry): Polygon | LineString | Point;
  /** The largest dimension (maximum Feret diameter). */
  feretDiameter(g: AnyGeometry, options?: MeasureOptions): { length: number; line: LineString };
  minimumRotatedRectangle(g: AnyGeometry, options?: MeasureOptions): { polygon: Polygon; length: number; width: number };
  minimumWidth(g: AnyGeometry, options?: MeasureOptions): number;
  minimumBoundingCircle(g: AnyGeometry, options?: MeasureOptions): { center: Position; radius: number };
  overlap(a: Area | Feature<Area>, b: Area | Feature<Area>, options?: MeasureOptions): {
    intersection: number; union: number; areaA: number; areaB: number; iou: number; dice: number };
  iou(a: Area | Feature<Area>, b: Area | Feature<Area>): number;
  dice(a: Area | Feature<Area>, b: Area | Feature<Area>): number;
  hausdorffDistance(a: AnyGeometry, b: AnyGeometry, options?: MeasureOptions & { densify?: number }): number;
  concaveHull(g: AnyGeometry, ratio?: number): Polygon | LineString | Point;
  isValid(g: AnyGeometry): { valid: boolean; reason: string; where: Position };
  makeValid(g: Area | Feature<Area>): Area;
  /** Holes of at most maxArea filled (all by default); px², or µm² with units. */
  fillHoles(g: Area | Feature<Area>, maxArea?: number, options?: MeasureOptions): Area;
  /** Parts smaller than minArea removed (holes subtracted); px², or µm² with units. */
  removeSmallPieces(g: Area | Feature<Area>, minArea: number, options?: MeasureOptions): Area;
  affineTransform<G extends AnyGeometry>(g: G, matrix: [number, number, number, number, number, number]): G;
  translate<G extends AnyGeometry>(g: G, xoff?: number, yoff?: number): G;
  scale<G extends AnyGeometry>(g: G, xfact?: number, yfact?: number, origin?: 'center' | 'centroid' | Position): G;
  rotate<G extends AnyGeometry>(g: G, angle: number, origin?: 'center' | 'centroid' | Position): G;
  skew<G extends AnyGeometry>(g: G, xs?: number, ys?: number, origin?: 'center' | 'centroid' | Position): G;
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
