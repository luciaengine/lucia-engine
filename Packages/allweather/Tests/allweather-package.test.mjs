import assert from 'node:assert/strict';
import test from 'node:test';
import { createPrecipitationField } from '../upstream/precipitation-core.js';
import { createLeafRunoff } from '../upstream/runoff.js';
import { rainSkinGLSL } from '../upstream/rain-skin.js';
import { buildSurfaceSamplersFromMeshes } from '../web/core.mjs';

test('precipitation field respects groundAt, roofAt, and wind-coupled slant', () => {
  let roofHits = 0;
  const field = createPrecipitationField({
    quality: 'low',
    seed: 17,
    volume: { radius: 8, above: 8, below: 4 },
    groundAt: (x, z) => 0.1 * Math.sin(x * 0.25) + 0.05 * Math.cos(z * 0.25),
    roofAt: (x, z) => {
      roofHits++;
      return Math.abs(x) < 2 && Math.abs(z) < 2 ? 3.0 : null;
    },
  });
  let totalImpacts = 0;
  let totalIntercepted = 0;
  for (let i = 0; i < 90; i++) {
    const s = field.update(
      { x: 0, y: 1.5, z: 0 },
      { time: (i + 1) * (1 / 30), rain: 1, snow: 0, wetness: 1, windX: 6, windZ: -2, wind: 0.8, season: 'autumn' },
      1 / 30,
    );
    totalImpacts = Math.max(totalImpacts, s.impacts);
    totalIntercepted += s.intercepted;
    // No ground impact should ever sit under the roof footprint.
    for (let j = 0; j < s.impacts; j++) {
      const hit = field.impacts[j];
      assert.ok(!(Math.abs(hit.x) < 1.8 && Math.abs(hit.z) < 1.8), 'impact spawned under roof');
    }
  }
  assert.ok(roofHits > 0, 'roofAt callback must be queried');
  assert.ok(totalIntercepted > 0, 'roof must intercept falling rain');
  assert.ok(totalImpacts > 0, 'exposed ground must collect splash impacts');

  // Verify wind tilts horizontal drop velocity in the shared wind direction.
  let slanted = 0;
  for (let i = 0; i < field.rain.count; i++) {
    const p = field.rain.slots[i];
    if (p.vx > 0 && p.vz < 0) slanted++;
  }
  assert.ok(slanted > 0, 'rain velocity must couple to positive windX and negative windZ');
});

test('runoff collects drops on a tilted surface, drips off the edge, and lands on groundAt', () => {
  const leaf = {
    visibility: 1,
    surface(u, v, out) {
      out.x = (u - 0.5) * 0.08;
      out.y = 1.0 - 0.14 * v;
      out.z = 0.22 * v;
    },
  };
  let landed = 0;
  const sim = createLeafRunoff({
    leaves: [leaf],
    seed: 9,
    capacity: 64,
    groundAt: () => 0.0,
    onImpact: (_drop, idx) => {
      if (idx === -1) landed++;
    },
  });
  for (let i = 0; i < 60; i++) {
    sim.update({ rain: 1, leafWater: 1, windX: 2.0, windZ: 0.5 }, 0.1);
  }
  assert.ok(sim.stats.spawned > 0, 'rain must spawn surface beads');
  assert.ok(sim.stats.dripped > 0, 'drops must slide to the rim and drip off');
  assert.ok(landed > 0 && sim.stats.landed === landed, 'dripped drops must hit groundAt');
});

test('buildSurfaceSamplersFromMeshes separates ground and roof occlusion', () => {
  const { groundAt, roofAt } = buildSurfaceSamplersFromMeshes(
    [
      { min: [-10, -0.2, -10], max: [10, 0.2, 10], isRoof: false },
      { min: [-2, 2.5, -2], max: [2, 2.8, 2], isRoof: true },
    ],
    { defaultGroundY: 0 },
  );
  assert.equal(groundAt(0, 0), 0.2);
  assert.equal(groundAt(20, 20), 0);
  assert.equal(roofAt(0, 0), 2.8);
  assert.equal(roofAt(5, 5), null);
});

test('rainSkinGLSL exposes awRainSkin and awBeadLight', () => {
  assert.match(rainSkinGLSL, /vec3\s+awRainSkin\s*\(/);
  assert.match(rainSkinGLSL, /vec3\s+awBeadLight\s*\(/);
});
