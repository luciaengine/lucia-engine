import assert from 'node:assert/strict';
import test from 'node:test';
import {
  availableKinds,
  checkPlan,
  collectionOf,
  describeObject,
  effectsBetween,
  families,
  familyOf,
  fitBicycle,
  isTool,
  kinds,
  movePlacement,
  placeSet,
  planObject,
  stack,
  toMatrix,
  waterPlane,
} from '../web/index.mjs';

test('catalog exposes all 460 kinds across 3 families and 50 collections', () => {
  assert.equal(kinds.length, 460);
  assert.deepEqual([...families], ['garden', 'market', 'street']);

  const collections = new Set();
  let coreCount = 0;
  for (const kind of kinds) {
    assert.ok(families.includes(familyOf(kind)), `missing family for ${kind}`);
    const slug = collectionOf(kind);
    if (slug) collections.add(slug);
    else coreCount++;
  }
  assert.equal(coreCount, 41);
  assert.equal(collections.size, 50);
  assert.ok(isTool('spade'));
  assert.ok(isTool('rake'));
  assert.equal(isTool('wheelbarrow'), false);
  assert.ok(availableKinds().length === kinds.length);
});

test('planObject and checkPlan round-trip deterministically across all kinds', () => {
  for (const kind of kinds) {
    const a = planObject(kind, { seed: 1981 });
    const b = planObject(kind, { seed: 1981 });
    assert.deepEqual(a, b, `non-deterministic plan for ${kind}`);
    const restored = JSON.parse(JSON.stringify(a));
    assert.doesNotThrow(() => checkPlan(restored), `checkPlan failed for ${kind}`);
  }
});

test('wheelbarrow articulation updates wheel rotation, lift contacts, and track events', () => {
  const plan = planObject('wheelbarrow', { seed: 1981, finish: 'pine' });
  const rest = describeObject(plan, { lift: 0, distance: 0, load: 0 });
  assert.ok(rest.contacts.every((c) => c.active), 'all contacts active at rest');

  const lifted = describeObject(plan, { lift: 0.85, distance: 0.6, load: 0.4 });
  const skids = lifted.contacts.filter((c) => c.id.startsWith('skid.'));
  assert.ok(skids.every((c) => !c.active), 'skids lift off ground when raised');
  assert.ok(lifted.wheelAngle > 0, 'wheel angle advances with distance');
  assert.ok(lifted.cargo.litres > 0 && lifted.cargo.depth > 0, 'cargo volume populates tray');

  const fx = effectsBetween(plan, { lift: 0, distance: 0, load: 0 }, { lift: 0.85, distance: 0.6, load: 0.4 }, { wetness: 0.7 });
  assert.ok(fx.events.some((e) => e.type === 'track'), 'rolling wheel emits track event');
  assert.ok(fx.patches.length > 0, 'active contact emits weather patch');
});

test('foldingChair and stepLadder kinematics keep valid rig frames', () => {
  const chair = planObject('foldingChair', { seed: 42 });
  const openChair = describeObject(chair, { fold: 0 });
  const foldedChair = describeObject(chair, { fold: 1 });
  assert.ok(openChair.surfaces.some((s) => s.id === 'seat'), 'open chair provides seat surface');
  assert.equal(foldedChair.surfaces.some((s) => s.id === 'seat'), false, 'folded chair hides seat surface');

  const ladder = planObject('stepLadder', { seed: 42 });
  const openLadder = describeObject(ladder, { fold: 0 });
  const foldedLadder = describeObject(ladder, { fold: 1 });
  assert.equal(openLadder.surfaces.length, 5, 'open stepLadder exposes 5 rungs');
  assert.equal(foldedLadder.surfaces.length, 0, 'folded stepLadder exposes no rungs');
});

test('wateringCan waterPlane respects tilt and gravity overflow', () => {
  const can = planObject('wateringCan', { seed: 7 });
  const upright = describeObject(can, { tilt: 0, fill: 0.5 });
  assert.ok(Math.abs(upright.water.litres - 5.0) < 0.05, 'half-full 10L can holds ~5L');
  assert.equal(upright.water.overflow, 0);

  const poured = describeObject(can, { tilt: 1.0, fill: 0.9 });
  assert.ok(poured.water.overflow > 0 || poured.water.outletHead > 0, 'tilted full can overflows or builds outlet head');

  const direct = waterPlane(can.measures, 0.5, [0, 1, 0]);
  assert.ok(direct.litres > 4.9 && direct.litres < 5.1);
});

test('placeSet grounds props on sloped yard, respects doors/water, and preserves moved items', () => {
  const site = {
    id: 'courtyard/test',
    bounds: [-4, -3, 4, 4],
    heightAt: (_x, z) => -0.05 * z,
    paths: [[-3.8, -3, -2.6, 4]],
    doors: [{ hinge: [-3.5, -2.0], radius: 0.9 }],
    sockets: [
      { id: 'tap', role: 'water', position: [1.2, 0.85, -1.4] },
      { id: 'peg', role: 'hook', position: [0.0, 1.65, -1.5] },
    ],
  };

  const { placed, rejected } = placeSet(site, {
    seed: 1981,
    items: [
      { id: 'can', kind: 'wateringCan', candidates: [{ at: [1.2, -0.8] }] },
      { id: 'spade', kind: 'spade' },
      { id: 'barrow', kind: 'wheelbarrow' },
    ],
  });
  assert.ok(placed.length >= 2, `expected at least 2 placed items, got ${placed.length} (rejected: ${JSON.stringify(rejected)})`);
  const placedCan = placed.find((r) => r.id === 'can');
  assert.ok(placedCan, 'watering can placed near tap socket');
  assert.equal(placedCan.matrix.length, 16);

  const moved = movePlacement(placedCan, { ...placedCan.local, origin: [1.4, 0.04, -0.8] });
  assert.equal(moved.mode, 'manual');
  const expectedMatrix = toMatrix(moved.local);
  assert.equal(moved.matrix.length, expectedMatrix.length);
  for (let i = 0; i < expectedMatrix.length; ++i) {
    assert.ok(Math.abs(moved.matrix[i] - expectedMatrix[i]) < 1e-12, `matrix[${i}] mismatch`);
  }

  const replanned = placeSet(site, {
    seed: 1981,
    preserve: [moved],
    items: [{ id: 'can', kind: 'wateringCan' }],
  });
  assert.equal(replanned.placed[0].mode, 'manual', 'preserved placement takes precedence');
});

test('stack and fitBicycle enforce physical compatibility rules', () => {
  const c1 = planObject('crate', { id: 'c1', seed: 1, style: { construction: 'riveted' }, state: { bottles: 0 } });
  const c2 = planObject('crate', { id: 'c2', seed: 2, style: { construction: 'riveted' }, state: { bottles: 0 } });
  const rows = stack([c1, c2]);
  assert.equal(rows.length, 2);
  assert.ok(rows[1].matrix[13] > rows[0].matrix[13], 'upper crate rests above lower crate');

  const full = planObject('crate', { id: 'full', seed: 3, style: { construction: 'riveted' }, state: { bottles: 10 } });
  assert.throws(() => stack([full, c2]), /occupied/);

  const rack = planObject('bikeRack', { seed: 5 });
  const okFit = fitBicycle(rack, { slot: 0, radius: 0.34, tyre: 0.042 });
  assert.equal(okFit.ok, true);
  assert.equal(fitBicycle(rack, { slot: 0, occupied: [0] }).reason, 'occupied');
  assert.equal(fitBicycle(rack, { slot: 1, tyre: 0.12 }).reason, 'wheel');
});
