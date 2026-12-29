import assert from 'node:assert/strict';
import test from 'node:test';
import {
  GROUND_SURFACE_NAMES,
  GROUND_SURFACES,
  REACTIVE_MATERIALS,
  createDeformation,
  createGrounds,
  createLuciaGrounds,
  getGroundSurface,
  soils,
} from '../web/index.mjs';

test('catalog exposes all 58 GroundsJS surfaces with valid metadata', () => {
  assert.equal(GROUND_SURFACES.length, 58);
  assert.equal(new Set(GROUND_SURFACE_NAMES).size, 58);
  for (const name of GROUND_SURFACE_NAMES) {
    const s = getGroundSurface(name);
    assert.ok(s.title.length > 0, `surface ${name} must have a title`);
    assert.ok(['loose', 'paved', 'wood', 'metal', 'living'].includes(s.family), `invalid family on ${name}`);
    assert.ok(typeof s.hard === 'boolean', `invalid hard flag on ${name}`);
    assert.equal(s.color.length, 3);
    assert.ok(s.roughness >= 0 && s.roughness <= 1);
    assert.ok(REACTIVE_MATERIALS.includes(s.reactive), `invalid reactive fallback on ${name}`);
  }
  assert.throws(() => getGroundSurface('notARealSurface'), RangeError);
});

test('reactive deformation sinks footprints, raises rims, and refills under snowfall', () => {
  const field = createDeformation({
    material: 'snow',
    resolution: 128,
    size: 8,
    relief: 0,
    seed: 815,
  });
  const before = field.surfaceAt(0, 0);
  assert.equal(before.height, 0);
  assert.equal(before.sinkDepth, 0);

  const changed = field.stamp({ x: 0, z: 0, dx: 0, dz: -1, kind: 'foot', side: 1, pressure: 0.95 });
  assert.equal(changed, true);

  const inside = field.surfaceAt(0, 0);
  assert.ok(inside.sinkDepth > 0.05, `expected footprint sink depth > 0.05, got ${inside.sinkDepth}`);
  assert.ok(inside.compaction > 0.3, `expected compaction > 0.3, got ${inside.compaction}`);
  assert.ok(inside.cover < 1.0, 'depressed snow cover should decrease');

  // Check that displaced rim material rose around the footprint perimeter.
  let maxRise = 0;
  for (let i = -8; i <= 8; i++) {
    for (let j = -8; j <= 8; j++) {
      maxRise = Math.max(maxRise, field.at(i * 0.04, j * 0.04));
    }
  }
  assert.ok(maxRise > 0.001, `expected positive displaced rim, got ${maxRise}`);

  // Step with snowfall and verify the footprint refills toward 0.
  field.setWeather({ snowfall: 0.05, wind: 0.2 });
  field.step(2.0);
  const afterRefill = field.surfaceAt(0, 0);
  assert.ok(afterRefill.sinkDepth < inside.sinkDepth, 'snowfall must refill footprints');

  field.clear();
  assert.equal(field.surfaceAt(0, 0).sinkDepth, 0);
  assert.equal(field.stats.active, 0);
  field.dispose();
});

test('mud seepage film forms inside prints without raising support height', () => {
  const mud = createDeformation({
    material: 'mud',
    resolution: 128,
    size: 8,
    relief: 0,
    seed: 42,
  });
  assert.equal(mud.stamp({ x: 0, z: 0, kind: 'foot', pressure: 1.0 }), true);
  const immediate = mud.surfaceAt(0, 0);
  mud.step(2.0);
  const settled = mud.surfaceAt(0, 0);
  assert.ok(settled.waterDepth > immediate.waterDepth, 'mud seepage film must pool in depressions');
  assert.ok(settled.waterDepth <= 0.0361, 'mud seepage film must stay capped at 36 mm');
  assert.equal(settled.height, immediate.height, 'seepage film must not lift support height');
  mud.dispose();
});

test('swept tyre stamp carves continuous ruts in sand and history survives window move', () => {
  const sand = createDeformation({
    material: 'sand',
    resolution: 128,
    size: 8,
    relief: 0,
    seed: 17,
  });
  const ok = sand.stamp({ x: 0, z: -1.5, fromX: 0, fromZ: 1.5, dx: 0, dz: -1, kind: 'tyre', pressure: 0.9, travel: 3.0 });
  assert.equal(ok, true);
  for (const z of [-1.0, -0.5, 0.0, 0.5, 1.0]) {
    assert.ok(sand.surfaceAt(0, z).sinkDepth > 0.02, `expected tyre rut at z=${z}`);
  }
  const beforeMove = sand.surfaceAt(0, 0).sinkDepth;
  sand.move(2.5, 0);
  sand.move(0, 0);
  const afterReturn = sand.surfaceAt(0, 0).sinkDepth;
  assert.ok(afterReturn > beforeMove * 0.95, 'returning over window should preserve rut history');
  sand.dispose();
});

test('createLuciaGrounds integrates heightfield paths with reactive soil simulation', () => {
  const ground = createLuciaGrounds({
    surface: 'cartTrack',
    size: 10,
    resolution: 128,
    relief: 0,
    paths: [{ points: [[0, -4], [0, 4]], width: 3.2, gauge: 1.4, rutDepth: 0.08 }],
  });
  assert.equal(ground.surface.name, 'cartTrack');
  assert.equal(ground.material, 'mud');
  assert.ok(ground.heightfield !== null);
  const rut = ground.at(0.7, 0);
  const crown = ground.at(0, 0);
  assert.ok(rut < crown, `expected wheel rut (${rut}) below center crown (${crown})`);
  assert.equal(ground.stamp({ x: 0, z: 0, kind: 'foot', pressure: 0.9 }), true);
  assert.ok(ground.surfaceAt(0, 0).sinkDepth > 0);
  ground.dispose();
});

test('all four reactive soils match upstream depth and parameter contracts', () => {
  assert.deepEqual(Object.keys(soils), ['snow', 'mud', 'sand', 'wetSand']);
  assert.equal(soils.snow.depth, 0.46);
  assert.equal(soils.mud.depth, 0.155);
  assert.equal(soils.sand.depth, 0.124);
  assert.equal(soils.wetSand.depth, 0.074);
});
