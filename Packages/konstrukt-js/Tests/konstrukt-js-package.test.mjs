import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import {
  KONSTRUKT_UPSTREAM_COMMIT,
  STRUCTURE_CATALOG,
  STRUCTURE_FAMILIES,
  STRUCTURE_KINDS,
  getStructurePreset,
  listStructuresByFamily,
  solveTerrainFit,
} from '../web/catalog.mjs';

const pkgRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

function extractUpstreamKinds() {
  const structureSrc = fs.readFileSync(path.join(pkgRoot, 'upstream', 'structure.js'), 'utf8');
  const workshopSrc = fs.readFileSync(path.join(pkgRoot, 'upstream', 'workshop', 'index.js'), 'utf8');
  const workshopMatch = workshopSrc.match(/const constructors = \{([^}]+)\}/);
  assert.ok(workshopMatch, 'workshop constructors block must exist');
  const workshopKinds = workshopMatch[1]
    .split(',')
    .map((entry) => entry.trim().split(':')[0].trim())
    .filter(Boolean);
  const factoriesBlock = structureSrc.slice(
    structureSrc.indexOf('const factories'),
    structureSrc.indexOf('export const kinds'),
  );
  const otherKinds = [...factoriesBlock.matchAll(/'([a-zA-Z-]+)'/g)].map((m) => m[1]);
  return [...workshopKinds, ...otherKinds];
}

test('package metadata pins upstream KonstruktJS commit and license files exist', () => {
  const manifest = JSON.parse(fs.readFileSync(path.join(pkgRoot, 'package.json'), 'utf8'));
  assert.equal(manifest.name, 'konstrukt-js');
  assert.equal(manifest.enabledByDefault, true);
  assert.equal(manifest.upstream.commit, KONSTRUKT_UPSTREAM_COMMIT);
  assert.match(manifest.upstream.commit, /^[0-9a-f]{40}$/);
  assert.ok(fs.existsSync(path.join(pkgRoot, 'Licenses', 'LICENSE.txt')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'Licenses', 'SPLIT-RAIL-LICENSE.txt')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'LICENSE.txt')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'upstream', 'SPLIT-RAIL-LICENSE.txt')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'Preview', 'icon.svg')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'Preview', 'artwork.svg')));
  assert.ok(fs.existsSync(path.join(pkgRoot, 'UPSTREAM.md')));
});

test('catalog matches all 108 upstream KonstruktJS structure kinds verbatim', () => {
  const upstreamKinds = extractUpstreamKinds();
  assert.equal(upstreamKinds.length, 108);
  assert.equal(STRUCTURE_CATALOG.length, 108);
  assert.deepEqual(STRUCTURE_KINDS, upstreamKinds);
  assert.equal(new Set(STRUCTURE_KINDS).size, 108);

  for (const entry of STRUCTURE_CATALOG) {
    assert.ok(STRUCTURE_FAMILIES.includes(entry.family), `invalid family for ${entry.kind}`);
    assert.ok(entry.defaultLength >= 0.5, `invalid defaultLength for ${entry.kind}`);
    assert.ok(entry.defaultWidth > 0, `invalid defaultWidth for ${entry.kind}`);
    assert.ok(entry.defaultHeight > 0, `invalid defaultHeight for ${entry.kind}`);
    assert.ok(entry.defaultBay > 0, `invalid defaultBay for ${entry.kind}`);
    assert.equal(getStructurePreset(entry.kind), entry);
  }
  assert.ok(listStructuresByFamily('fence').length >= 15);
  assert.ok(listStructuresByFamily('bridge').length >= 6);
  assert.ok(listStructuresByFamily('timber').length >= 10);
  assert.ok(listStructuresByFamily('pool').length >= 3);
  assert.ok(listStructuresByFamily('playground').length >= 6);
});

test('solveTerrainFit keeps bridges above water freeboard and embeds footings on slopes', () => {
  const pathPts = [
    { x: -4, z: 0 },
    { x: -2, z: 0 },
    { x: 0, z: 0 },
    { x: 2, z: 0 },
    { x: 4, z: 0 },
  ];
  const fit = solveTerrainFit(pathPts, {
    bridge: true,
    deckRise: 0.2,
    freeboard: 0.45,
    deckThickness: 0.16,
    groundAt: (x) => (Math.abs(x) < 2.5 ? -1.2 : 0.2 + 0.08 * x),
    waterAt: (x) => (Math.abs(x) < 2.5 ? 0.35 : null),
  });
  assert.equal(fit.totalLength, 8);
  assert.ok(fit.lift > 0, 'bridge must lift to clear elevated river water');
  for (const s of fit.stations) {
    if (s.waterY !== null) {
      assert.ok(
        s.clearanceAboveWater >= 0.45 + 0.16 - 1e-6,
        `expected clearance >= freeboard+thickness, got ${s.clearanceAboveWater}`,
      );
    }
    assert.ok(s.footingDepth >= 0.18);
  }
});

test('solveTerrainFit tracks ground elevation for non-bridge fence runs', () => {
  const pathPts = [
    { x: 0, z: 0 },
    { x: 3, z: 0 },
    { x: 6, z: 0 },
  ];
  const fit = solveTerrainFit(pathPts, {
    bridge: false,
    groundAt: (x) => 0.15 * x,
  });
  assert.equal(fit.lift, 0);
  assert.equal(fit.stations[0].deckY, 0);
  assert.ok(Math.abs(fit.stations[1].deckY - 0.45) < 1e-9);
  assert.ok(Math.abs(fit.stations[2].deckY - 0.9) < 1e-9);
});

test('upstream runtime entry points exist for all re-exports in web/index.mjs', () => {
  const requiredFiles = [
    'upstream/index.js',
    'upstream/structure.js',
    'upstream/finishes.js',
    'upstream/placement.js',
    'upstream/snapping.js',
    'upstream/motionRig.js',
    'upstream/assemblyRig.js',
    'upstream/coverRig.js',
    'upstream/terrain/site.js',
    'upstream/terrain/mesh.js',
    'upstream/terrain/walk.js',
    'upstream/terrain/wetness.js',
    'upstream/fences/index.js',
    'upstream/timber/index.js',
    'upstream/crossings/index.js',
    'upstream/workshop/index.js',
    'upstream/workshop/pool.js',
    'upstream/workshop/play-frame.js',
  ];
  for (const rel of requiredFiles) {
    assert.ok(fs.existsSync(path.join(pkgRoot, rel)), `missing ${rel}`);
  }
});
