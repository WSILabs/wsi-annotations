// The browser build: the API, and the corpus's geometry fixtures (corpus/README.md's runner
// contract; node --test prints one line per case).
import assert from 'node:assert/strict';
import { readFileSync, readdirSync, existsSync } from 'node:fs';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import { test } from 'node:test';

import { load } from '../index.mjs';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const geo = await load();

const square = { type: 'Polygon', coordinates: [[[0, 0], [10, 0], [10, 10], [0, 10], [0, 0]]] };
const shifted = { type: 'Polygon', coordinates: [[[5, 5], [15, 5], [15, 15], [5, 15], [5, 5]]] };

test('union of two overlapping squares', () => {
  const u = geo.union([square, shifted]);
  assert.equal(u.type, 'Polygon');
  assert.equal(geo.area(u), 175);
  const ring = u.coordinates[0];
  assert.deepEqual(ring[0], ring[ring.length - 1], 'rings come back closed');
});

test('union of nothing is an empty MultiPolygon', () => {
  assert.deepEqual(geo.union([]), { type: 'MultiPolygon', coordinates: [] });
});

test('features are accepted; points are not', () => {
  assert.equal(geo.area({ type: 'Feature', geometry: square }), 100);
  assert.throws(() => geo.union([{ type: 'Point', coordinates: [1, 2] }]), TypeError);
});

test('flat rings', () => {
  const r = geo.flat.union([[[new Float64Array([0, 0, 10, 0, 10, 10, 0, 10])]]]);
  assert.ok(r[0][0] instanceof Float64Array);
  assert.equal(geo.flat.area(r, {}), 100);
  assert.throws(() => geo.flat.area([[[0, 0, 1]]], {}), /pairs/);
});

const line = { type: 'LineString', coordinates: [[0, 0], [10, 0]] };

test('operations', () => {
  assert.equal(geo.area(geo.difference(square, shifted)), 75);
  assert.equal(geo.area(geo.intersection(square, shifted)), 25);
  assert.equal(geo.area(geo.symmetricDifference(square, shifted)), 150);
  assert.equal(geo.area(geo.offset(square, 1, { join: 'miter' })), 144);
  assert.equal(geo.area(geo.buffer(line, 1, { end: 'flat' })), 20);
  assert.equal(geo.area(geo.buffer(line, 1, { end: 'square' })), 24);
  assert.deepEqual(geo.simplify(line, 1), line);
  assert.equal(geo.split(square, [{ type: 'LineString', coordinates: [[5, -1], [5, 11]] }]).coordinates.length, 2);
  assert.throws(() => geo.offset(square, 1, { join: 'pointy' }), /join must be/);
  assert.throws(() => geo.buffer(square, 1), TypeError);
});

test('µm units', () => {
  const units = { mppX: 0.5, mppY: 0.25 };
  const band = geo.buffer(line, 1, { end: 'flat', units });
  assert.equal(geo.area(band), 80);
  assert.equal(geo.area(band, { units }), 10);
  assert.equal(geo.length(line, { units }), 5);
  assert.equal(geo.length(square), 40);
  assert.throws(() => geo.offset(square, 1, { units: { mppX: 0, mppY: 1 } }), /positive/);
});

test('the scale is 256 per pixel, as in every target', () => {
  assert.equal(geo.gridScale, 256);
});

function run(op, input, params) {
  const opts = { ...params };
  switch (op) {
    case 'union': return geo.union(input);
    case 'difference': return geo.difference(input[0], input[1]);
    case 'intersection': return geo.intersection(input[0], input[1]);
    case 'symmetric-difference': return geo.symmetricDifference(input[0], input[1]);
    case 'offset': return geo.offset(input[0], params.distance, opts);
    case 'buffer': return geo.buffer(input[0], params.distance, opts);
    case 'simplify': return geo.simplify(input[0], params.tolerance, opts);
    case 'split': return geo.split(input[0], input.slice(1));
    case 'fill-holes': return geo.fillHoles(input[0], params.maxArea ?? Infinity, opts);
    case 'remove-small-pieces': return geo.removeSmallPieces(input[0], params.minArea, opts);
    default: return undefined;
  }
}

const supported = new Set(['union', 'difference', 'intersection', 'symmetric-difference', 'offset', 'buffer', 'simplify',
  'split', 'predicates', 'distance', 'select', 'bounds', 'clip-by-rect', 'centroid', 'point-on-surface',
  'maximum-inscribed-circle', 'convex-hull', 'feret-diameter', 'minimum-width', 'minimum-rotated-rectangle',
  'minimum-bounding-circle', 'overlap', 'hausdorff-distance', 'concave-hull', 'is-valid', 'make-valid',
  'affine-transform', 'fill-holes', 'remove-small-pieces']);
const fixtures = join(root, 'corpus', 'geometry');
for (const op of existsSync(fixtures) ? readdirSync(fixtures).sort() : []) {
  for (const file of readdirSync(join(fixtures, op)).filter((f) => f.endsWith('.json')).sort()) {
    const name = `corpus/geometry/${op}/${file}`;
    const fx = JSON.parse(readFileSync(join(fixtures, op, file), 'utf8'));
    test(name, { skip: !supported.has(fx.operation) && `${fx.operation} not supported` }, () => {
      const want = fx.expect;
      if (fx.operation === 'predicates') {
        for (const [key, value] of Object.entries(want)) assert.equal(geo[key](fx.input[0], fx.input[1]), value, key);
        return;
      }
      if (fx.operation === 'distance') {
        const d = geo.distance(fx.input[0], fx.input[1], fx.params);
        assert.ok(Math.abs(d - want.distance) <= (want.tolerance ?? 1e-9) * Math.max(want.distance, 1), `distance ${d}`);
        return;
      }
      const exactTol = want.tolerance ?? 1e-9;
      const near = (got, w) => Math.abs(got - w) <= exactTol * Math.max(Math.abs(w), 1);
      if (fx.operation === 'bounds') {
        geo.bounds(fx.input[0]).forEach((v, i) => assert.ok(near(v, want.bounds[i]), `bounds ${i}`));
        return;
      }
      if (fx.operation === 'centroid' || fx.operation === 'point-on-surface') {
        const p = (fx.operation === 'centroid' ? geo.centroid : geo.pointOnSurface)(fx.input[0]);
        if (want.point) assert.ok(near(p.coordinates[0], want.point[0]) && near(p.coordinates[1], want.point[1]), 'point');
        if ('within' in want) assert.equal(geo.within(p, fx.input[0]), want.within);
        return;
      }
      const g = fx.input[0];
      if (fx.operation === 'convex-hull') return assert.ok(near(geo.area(geo.convexHull(g)), want.area), 'area');
      if (fx.operation === 'feret-diameter') return assert.ok(near(geo.feretDiameter(g, fx.params).length, want.length), 'length');
      if (fx.operation === 'minimum-width') return assert.ok(near(geo.minimumWidth(g, fx.params), want.length), 'width');
      if (fx.operation === 'minimum-rotated-rectangle') {
        const r = geo.minimumRotatedRectangle(g, fx.params);
        return assert.ok(near(r.length * r.width, want.area), 'area');
      }
      if (fx.operation === 'minimum-bounding-circle') return assert.ok(near(geo.minimumBoundingCircle(g, fx.params).radius, want.radius), 'radius');
      if (fx.operation === 'concave-hull') return assert.ok(near(geo.area(geo.concaveHull(g, fx.params.ratio)), want.area), 'area');
      if (fx.operation === 'is-valid') return assert.equal(geo.isValid(g).valid, want.valid);
      if (fx.operation === 'make-valid') {
        const fixed = geo.makeValid(g);
        assert.ok(geo.isValid(fixed).valid, 'valid');
        return assert.ok(near(geo.area(fixed), want.area), 'area');
      }
      if (fx.operation === 'affine-transform') {
        const t = geo.affineTransform(g, fx.params.matrix);
        geo.bounds(t).forEach((v, i) => assert.ok(near(v, want.bounds[i]), `bounds ${i}`));
        return assert.ok(near(geo.area(t), want.area), 'area');
      }
      if (fx.operation === 'overlap') {
        const o = geo.overlap(fx.input[0], fx.input[1], fx.params);
        for (const k of ['iou', 'dice', 'intersection']) if (k in want) assert.ok(near(o[k], want[k]), k);
        return;
      }
      if (fx.operation === 'hausdorff-distance') {
        return assert.ok(near(geo.hausdorffDistance(fx.input[0], fx.input[1], fx.params), want.distance), 'distance');
      }
      if (fx.operation === 'maximum-inscribed-circle') {
        assert.ok(near(geo.maximumInscribedCircle(fx.input[0]).radius, want.radius), 'radius');
        return;
      }
      if (fx.operation === 'clip-by-rect') {
        const c = geo.clipByRect(fx.input[0], ...fx.params.rect);
        if ('length' in want) return assert.ok(near(geo.length(c), want.length), 'length');
        const polys = c.type === 'Polygon' ? [c.coordinates] : c.coordinates;
        assert.ok(near(polys.length ? geo.area(c) : 0, want.area), 'area');
        assert.equal(polys.length, want.polygons);
        assert.equal(polys.reduce((n, p) => n + p.length - 1, 0), want.holes);
        return;
      }
      if (fx.operation === 'select') {
        const got = geo.select(fx.input.slice(1), fx.params.predicate, fx.input[0], fx.params);
        assert.deepEqual(got, want.indices);
        return;
      }
      const result = run(fx.operation, fx.input, fx.params);
      const tol = want.tolerance ?? 1e-6;
      const isLines = result.type === 'LineString' || result.type === 'MultiLineString';
      if ('area' in want) {
        const area = isLines ? 0 : geo.area(result);
        assert.ok(Math.abs(area - want.area) <= tol * Math.max(Math.abs(want.area), 1), `area ${area}, want ${want.area}`);
      }
      const polys = isLines ? [] : result.type === 'Polygon' ? [result.coordinates] : result.coordinates;
      const lines = !isLines ? [] : result.type === 'LineString' ? [result.coordinates] : result.coordinates;
      if ('polygons' in want) assert.equal(polys.length, want.polygons);
      if ('holes' in want) assert.equal(polys.reduce((n, p) => n + p.length - 1, 0), want.holes);
      if ('vertices' in want) {
        const v = polys.reduce((n, p) => n + p.reduce((k, r) => k + r.length - 1, 0), 0) + lines.reduce((n, l) => n + l.length, 0);
        assert.equal(v, want.vertices);
      }
    });
  }
}
