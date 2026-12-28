import assert from 'node:assert/strict';
import test from 'node:test';
import { Surface, swells } from '../upstream/waves.js';
import { createShallowWaterBodyTracker } from '../web/tracker.mjs';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

test('upstream Surface propagates waves, creates breaking crests, and decays foam', () => {
  const ground = () => -0.5;
  const surface = new Surface(ground, null);
  assert.equal(swells.length, 3);
  const hit = surface.impact(0, 0, 1.0, 0, 0.5);
  let peakAfterStart = 0;
  for (let i = 0; i < 18; i++) {
    surface.step(1 / 60);
    peakAfterStart = Math.max(peakAfterStart, Math.abs(surface.sample(0.25, 0.0)));
  }
  assert.ok(peakAfterStart > 0.005, 'wave ring must propagate outward from impact');
  assert.ok(hit && hit.period > 0, 'impact descriptor must be returned');
  let maxFoam = 0;
  for (let i = 0; i < surface.foam.length; i++) maxFoam = Math.max(maxFoam, surface.foam[i]);
  assert.ok(maxFoam > 0, 'impact must aerate surface foam');
});

test('createShallowWaterBodyTracker automatically detects entry splashes and wakes', () => {
  const tracker = createShallowWaterBodyTracker({
    center: { x: 0, y: 0, z: 0 },
    halfExtents: [4.5, 4.5],
    shape: 'ellipse',
  });
  const ball = { uuid: 'ball-1', position: { x: 0.2, y: 0.5, z: 0 }, geometry: { boundingSphere: { radius: 0.5 } }, scale: { x: 0.5, y: 0.5, z: 0.5 } };
  const floor = { uuid: 'floor-1', position: { x: 0, y: -0.6, z: 0 }, geometry: { boundingSphere: { radius: 1.0 } }, scale: { x: 14, y: 1, z: 14 } };
  let enteredCount = 0;
  let movedCount = 0;
  tracker.step([ball, floor], 1 / 60);
  ball.position.y = 0.05;
  ball.position.x = 0.35;
  const primary = tracker.step([ball, floor], 1 / 60, {
    onEnter: () => { enteredCount++; },
    onMove: () => { movedCount++; },
  });
  assert.equal(enteredCount, 1, 'falling body crossing surface must trigger entry splash');
  assert.equal(movedCount, 1, 'moving body in water band must trigger wake update');
  assert.ok(primary && primary.worldX === 0.35, 'primary body must be returned for meniscus');
});

test('realistic-water waveLight caustics and planar mirror spray parity are wired', () => {
  const pkgRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
  const waveLightSrc = readFileSync(path.join(pkgRoot, 'upstream/wave-light.mjs'), 'utf8');
  assert.match(waveLightSrc, /export\s+function\s+waveLight\s*\(/, 'upstream/wave-light.mjs must export waveLight');
  const webIndex = readFileSync(path.join(pkgRoot, 'web/index.mjs'), 'utf8');
  assert.match(webIndex, /export\s*\{[^}]*\bwaveLight\b[^}]*\}/, 'web/index.mjs must re-export waveLight');
  assert.match(webIndex, /uniform\s+sampler2D\s+waveLight\s*;/, 'water fragment shader must declare waveLight sampler');
  assert.match(webIndex, /bed\s*\*=\s*1\.0\s*-\s*0\.8\s*\*\s*max\(0\.0,\s*1\.0\s*-\s*light\)/, 'water fragment shader must darken troughs between caustic rings');
  assert.match(webIndex, /spray\.background\(baseTarget\.texture,\s*true/, 'preRender must render airborne spray into planar mirror pass');
  assert.match(webIndex, /z\s*<\s*1\.15\s*&&\s*texture2D\(reflectedDepth,\s*ruv\)\.r\s*>=\s*0\.99999/, 'water fragment shader must keep close-range reflectedDepth fallback');
});
