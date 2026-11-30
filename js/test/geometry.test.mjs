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
  assert.equal(geo.flat.area(r), 100);
  assert.throws(() => geo.flat.area([[[0, 0, 1]]]), /pairs/);
});

test('the scale is 256 per pixel, as in every target', () => {
  assert.equal(geo.scale, 256);
});

const fixtures = join(root, 'corpus', 'geometry');
for (const op of existsSync(fixtures) ? readdirSync(fixtures) : []) {
  for (const file of readdirSync(join(fixtures, op)).filter((f) => f.endsWith('.json')).sort()) {
    const name = `corpus/geometry/${op}/${file}`;
    const fx = JSON.parse(readFileSync(join(fixtures, op, file), 'utf8'));
    test(name, { skip: fx.operation !== 'union' && `${fx.operation} not supported yet` }, () => {
      const result = geo.union(fx.input);
      const want = fx.expect;
      const tol = want.tolerance ?? 1e-6;
      const area = geo.area(result);
      assert.ok(Math.abs(area - want.area) <= tol * Math.max(Math.abs(want.area), 1), `area ${area}, want ${want.area}`);
      const polys = result.type === 'Polygon' ? [result.coordinates] : result.coordinates;
      if ('polygons' in want) assert.equal(polys.length, want.polygons);
      if ('holes' in want) assert.equal(polys.reduce((n, p) => n + p.length - 1, 0), want.holes);
    });
  }
}
