import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import {
  buildFieldPlacements,
  cellSeed,
  createFieldPattern,
  createWindCoupler,
  cultivationStyles,
  inSeason,
  patternFor,
  plantSeasons,
  random,
  sampleGustAt,
  scatterFieldPoisson2D,
  seasonalDrying,
  weedsWindSwayGLSL,
  winterFruit,
  winterLeaves,
} from '../web/core.mjs';

const pkgRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

test('package metadata pins upstream WeedsJS commit and includes license', () => {
  const pkg = JSON.parse(fs.readFileSync(path.join(pkgRoot, 'package.json'), 'utf8'));
  assert.equal(pkg.name, 'weeds-js');
  assert.equal(pkg.enabledByDefault, true);
  assert.match(pkg.upstream.commit, /^[0-9a-f]{40}$/);
  assert.ok(fs.existsSync(path.join(pkgRoot, 'Licenses', 'LICENSE.txt')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'LICENSE.txt')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'field.js')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'geometry.js')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'grass.js')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'crops.js')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'vineyard.js')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'rows.js')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'Preview', 'icon.svg')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'Preview', 'artwork.svg')));
});

test('upstream random() and cellSeed() are deterministic and signed-safe', () => {
  const a = random(713);
  const b = random(713);
  for (let i = 0; i < 12; i++) {
    const va = a();
    const vb = b();
    assert.equal(va, vb);
    assert.ok(va >= 0 && va < 1);
  }
  assert.equal(cellSeed(713, 4, -7), cellSeed(713, 4, -7));
  assert.notEqual(cellSeed(713, 1, 2), cellSeed(713, -1, -2));
});

test('upstream seasons module evaluates drying and retention correctly', () => {
  assert.deepEqual([...plantSeasons], ['peak', 'spring', 'summer', 'autumn', 'winter']);
  assert.equal(seasonalDrying('peak'), 0);
  assert.equal(seasonalDrying('autumn'), 0.58);
  assert.equal(seasonalDrying('winter'), 1);
  assert.equal(inSeason({ annual: true }, 'winter'), false);
  assert.equal(inSeason({ spring: true }, 'summer'), false);
  assert.equal(inSeason({ spring: true }, 'spring'), true);
  assert.equal(winterLeaves('reeds', {}), 0.78);
  assert.equal(winterLeaves('stonecrop', {}), 0.88);
  assert.equal(winterFruit('teasel'), 1);
  assert.equal(winterFruit('dandelion'), 0);
});

test('upstream cultivation patterns model tramlines and storm lodging', () => {
  assert.ok(cultivationStyles.tramlines);
  assert.ok(cultivationStyles.storm);

  const tram = patternFor('tramlines', 713, 18, false);
  const wheel = tram.sample(0.86, 0);
  const alley = tram.sample(3.5, 0);
  assert.ok(wheel.wheel > 0.8, 'wheel rut must register on tramline track');
  assert.ok(wheel.density < alley.density, 'wheel rut must thin crop density');

  const storm = createFieldPattern({ ...cultivationStyles.storm, seed: 713, extent: 18 });
  let maxLodging = 0;
  for (let x = -8; x <= 8; x++) {
    maxLodging = Math.max(maxLodging, storm.sample(x * 0.9, 1.5).lodging);
  }
  assert.ok(maxLodging > 0, 'storm pattern must produce lodging');
});

test('wind coupler advances smoothly and samples spatial gust waves', () => {
  const wind = createWindCoupler(0, 0);
  wind.advance(0.25, 2.0, -1.0);
  assert.ok(wind.x > 0.8);
  assert.ok(wind.z < -0.4);
  assert.ok(wind.offsetX > 0);
  assert.ok(wind.offsetZ < 0);

  const g0 = sampleGustAt(0, 0, wind);
  const g1 = sampleGustAt(3.1, 1.9, wind);
  assert.ok(Number.isFinite(g0) && Number.isFinite(g1));
  assert.notEqual(g0, g1);
});

test('buildFieldPlacements respects groundAt, cultivation, and instance cap', () => {
  const rows = buildFieldPlacements({
    seed: 713,
    extent: 4,
    rowSpacing: 0.74,
    spacing: 0.32,
    cultivation: 'tramlines',
    groundAt: (x, z) => 0.1 * x - 0.05 * z,
    maxInstances: 120,
  });
  assert.ok(rows.length > 0 && rows.length <= 120);
  for (const p of rows) {
    assert.ok(Math.abs(p.x) <= 4 && Math.abs(p.z) <= 4);
    assert.ok(Math.abs(p.y - (0.1 * p.x - 0.05 * p.z)) < 1e-9);
    assert.ok(p.heightScale > 0);
  }
});

test('scatterFieldPoisson2D adapts custom Poisson kernel outputs', () => {
  const result = scatterFieldPoisson2D(
    {
      poissonScatter2D: () => new Float32Array([0.5, 1.0, 2.5, 3.0]),
    },
    { width: 5, height: 5, minDist: 1, maxPoints: 10, seed: 42 },
  );
  assert.equal(result.count, 2);
  assert.equal(result.points.length, 4);
});

test('weedsWindSwayGLSL exposes gust front and sway helpers', () => {
  assert.match(weedsWindSwayGLSL, /float\s+weedsGustFront\s*\(/);
  assert.match(weedsWindSwayGLSL, /vec3\s+weedsApplySway\s*\(/);
});
