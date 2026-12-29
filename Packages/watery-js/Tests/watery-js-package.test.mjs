import assert from 'node:assert/strict';
import test from 'node:test';
import {
  KELVIN_HALF_ANGLE_RAD,
  MAX_IMPACTS,
  WATER_PRESETS,
  airToWater,
  bodyAt,
  columnGLSL,
  computeShoreWetness,
  createBuoyancySolver,
  createCourseGeometry,
  createImpactRing,
  createLuciaWaterBody,
  createPondGeometry,
  createSWERippleField,
  createSplashPool,
  createWaterAudioBus,
  createWaterUniforms,
  createWetnessTracker,
  depressionStorage,
  edgeResponse,
  evaluateWaterOptics,
  extinction,
  filledDepth,
  fractureGraph,
  getWaterPreset,
  iceColumn,
  reflectance,
  refract,
  sampleKelvinWake,
  sampleWaveHeight,
  shardPose,
  solveShoaling,
  sunBend,
  sunEntry,
  sunFocus,
  syncWaterUniforms,
  thermalStep,
  triangleStorage,
  waterBodies,
  waterIndex,
  waterOpticsGLSL,
  winterGrid,
} from '../web/index.mjs';

function makeMockTHREE() {
  class Vector2 {
    constructor(x = 0, y = 0) { this.x = x; this.y = y; }
  }
  class Vector3 {
    constructor(x = 0, y = 0, z = 0) { this.x = x; this.y = y; this.z = z; }
  }
  class Color {
    constructor(hex = 0xffffff) {
      this.r = ((hex >> 16) & 255) / 255;
      this.g = ((hex >> 8) & 255) / 255;
      this.b = (hex & 255) / 255;
    }
  }
  class Float32BufferAttribute {
    constructor(array, itemSize) {
      this.array = array instanceof Float32Array ? array : new Float32Array(array);
      this.itemSize = itemSize;
    }
  }
  class BufferGeometry {
    constructor() { this.attributes = {}; this.index = null; this.disposed = false; }
    setAttribute(name, attr) { this.attributes[name] = attr; return this; }
    setIndex(idx) { this.index = idx; return this; }
    dispose() { this.disposed = true; }
  }
  class PlaneGeometry extends BufferGeometry {
    constructor(w, d, sx, sz) {
      super();
      this.width = w;
      this.depth = d;
      this.segmentsX = sx;
      this.segmentsZ = sz;
    }
    rotateX() {}
  }
  class ShaderMaterial {
    constructor(params) { Object.assign(this, params); this.disposed = false; }
    dispose() { this.disposed = true; }
  }
  class Mesh {
    constructor(geometry, material) {
      this.geometry = geometry;
      this.material = material;
      this.position = { x: 0, y: 0, z: 0 };
      this.name = '';
    }
  }
  return {
    Vector2,
    Vector3,
    Color,
    Float32BufferAttribute,
    BufferGeometry,
    PlaneGeometry,
    ShaderMaterial,
    Mesh,
    DoubleSide: 2,
    UniformsUtils: { clone: (o) => ({ ...o }) },
    UniformsLib: { fog: {} },
  };
}

test('presets expose all six tuned water appearances and reject unknown names', () => {
  const expected = ['lagoon', 'river', 'pond', 'ocean', 'moor', 'glacier'];
  assert.deepEqual(Object.keys(WATER_PRESETS), expected);
  for (const name of expected) {
    const p = getWaterPreset(name);
    assert.ok(p.clarity > 0 && p.clarity <= 1);
    assert.ok(p.waterDepth > 0);
    assert.ok(p.ior >= 1.3 && p.ior <= 1.4);
  }
  assert.throws(() => getWaterPreset('nonexistent'), RangeError);
});

test('sampleWaveHeight damps displacement below freezing and produces unit normals', () => {
  const warm = sampleWaveHeight(3.2, -1.7, 2.5, { windSpeed: 5.0, temperatureC: 18 });
  const frozen = sampleWaveHeight(3.2, -1.7, 2.5, { windSpeed: 5.0, temperatureC: -8 });
  const nLen = Math.hypot(warm.nx, warm.ny, warm.nz);
  assert.ok(Math.abs(nLen - 1.0) < 1e-5, 'normal must be unit length');
  assert.ok(warm.ny > 0, 'normal must point upward');
  assert.ok(Math.abs(frozen.height) < Math.abs(warm.height) * 0.25, 'freezing must strongly damp waves');
});

test('createBuoyancySolver settles a floating hull toward the wave surface', () => {
  const solver = createBuoyancySolver({ waterLevel: 2.0, windSpeed: 1.5 });
  const body = { x: 0, z: 0, y: 0.0, vy: 0, draft: 0.2, points: [[-1, -1], [1, -1], [-1, 1], [1, 1]] };
  for (let i = 0; i < 60; i++) {
    solver.stepBody(body, 1 / 60, i / 60);
  }
  assert.ok(body.y > 1.2 && body.y < 2.5, `hull settled to unexpected height ${body.y}`);
});

test('optics compute Fresnel, Snell refraction, TIR, extinction, sunBend, and sunEntry', () => {
  assert.ok(Math.abs(reflectance(1.0) - 0.02037) < 0.002);
  assert.equal(reflectance(0.2, waterIndex, 1.0), 1.0, 'total internal reflection beyond critical angle');

  const out = {};
  assert.equal(refract(0, -1, 0, 0, 1, 0, airToWater, out), true);
  assert.ok(Math.abs(out.y + 1) < 1e-6);

  const ext = extinction(0.2);
  assert.ok(ext[0] > ext[1] && ext[1] > ext[2], 'red must attenuate faster than green and blue');

  const bend = sunBend([0.4, 0.85, 0.2], 0, 1, 0, {});
  assert.ok(Number.isFinite(bend.bx) && Number.isFinite(bend.bz));

  const flatBend = (_x, _z, o) => { o.bx = bend.bx; o.bz = bend.bz; };
  const entry = sunEntry(1.0, -2.0, 0.5, 0.0, flatBend, {});
  assert.equal(entry.converged, true);
  assert.ok(Math.abs(entry.det - 1.0) < 1e-4);
  assert.ok(sunFocus(1.0) > 0 && sunFocus(0.0) <= 4.5);

  const optics = evaluateWaterOptics({ incidentCosine: 0.9, depth: 3.0, turbidity: 0.1 });
  assert.ok(optics.transmission[2] > optics.transmission[0], 'blue transmits further than red');
});

test('solveShoaling matches deep-water limit and steepens wave number in shallow water', () => {
  const deep = solveShoaling(100, 1.0);
  assert.ok(Math.abs(deep.k - 1.0) < 1e-5);
  assert.ok(Math.abs(deep.gain - 1.0) < 1e-5);
  const shallow = solveShoaling(0.5, 0.4);
  assert.ok(shallow.k > 0.4, 'shallow water shortens wavelength');
  assert.ok(shallow.gain > 1.0, 'shallow water increases shoaling gain');
});

test('depressionStorage finds ponded depth and retainedFilm tapers during drying', () => {
  const grid = new Float64Array([
    1, 1, 1,
    1, 0.2, 1,
    1, 1, 1,
  ]);
  const spill = depressionStorage(grid, 3);
  assert.ok(Math.abs(spill[4] - 0.8) < 1e-6);
  assert.equal(spill[0], 0);
  assert.ok(triangleStorage(0.8, 0, 0, 0.2, 1.0, 1.0, 0.5, 0.25, 0.25) >= 0);
  assert.ok(filledDepth(0.01, 0.95, true) > filledDepth(0.01, 0.25, true));
});

test('impact ring, splash pool, SWE ripple field, Kelvin wake, wetness, and audio bus run cleanly', () => {
  const ring = createImpactRing({ maxImpacts: MAX_IMPACTS });
  ring.addImpact(1, 2, 0.5, 0.9);
  assert.equal(ring.count, 1);
  assert.equal(ring.data[0], 1);
  assert.equal(ring.data[1], 2);

  const pool = createSplashPool({ maxParticles: 32 });
  assert.equal(pool.emitSplash(0, 0, 0, 1.0, 10), 10);
  pool.step(0.1);
  assert.equal(pool.activeCount, 10);

  const swe = createSWERippleField({ size: 64, worldExtent: 32 });
  swe.updateCenter(4, -2);
  assert.equal(swe.addImpulse(4, -2, 0.7, 1.0), true);
  assert.equal(swe.getImpulseBuffer().count, 1);
  assert.equal(swe.consumeImpulses(), 1);

  assert.ok(Math.abs(KELVIN_HALF_ANGLE_RAD - Math.asin(1 / 3)) < 1e-9);
  const wakeAhead = sampleKelvinWake(5, 0, 0, 0, 4, 0, 1.5, {});
  const wakeBehind = sampleKelvinWake(-6, 2.1, 0, 0, 4, 0, 1.5, {});
  assert.equal(wakeAhead.height, 0);
  assert.ok(wakeBehind.foam > 0);

  const wetness = createWetnessTracker({ dryRate: 0.2 });
  wetness.wet(1.0);
  assert.ok(Math.abs(wetness.update(1.0, false) - 0.8) < 1e-6);

  const bus = createWaterAudioBus();
  let heard = 0;
  const off = bus.on('splash', (ev) => { heard += ev.impulse; });
  bus.emit('splash', 1, 0, 2, 0.75, 0.5);
  off();
  bus.emit('splash', 1, 0, 2, 0.75, 0.5);
  assert.equal(heard, 0.75);

  assert.equal(computeShoreWetness(0, 0), 1);
  assert.equal(computeShoreWetness(10, 0), 0);
});

test('waterBodies resolves overlapping patches and ice fracture/thermal models progress sensibly', () => {
  const bodies = waterBodies([
    { id: 'basin', minX: -10, minZ: -10, maxX: 10, maxZ: 10, offset: 0.5, shape: 'ellipse' },
  ]);
  assert.equal(bodyAt(bodies, 0, 0, 1.0), 1.5);
  assert.equal(bodyAt(bodies, 20, 0, 1.0), -Infinity);

  const before = edgeResponse(0.1, { force: 1.0, thickness: 0.016 });
  const after = edgeResponse(2.0, { force: 1.0, thickness: 0.016 });
  assert.ok(after.stress > before.stress);
  const graph = fractureGraph(6138);
  assert.ok(graph.pieces.length >= 10);
  const pose = shardPose(graph.pieces[2], after);
  assert.ok(Number.isFinite(pose.x) && Number.isFinite(pose.rx));

  const col = iceColumn(1.0, 0.0);
  for (let i = 0; i < 20; i++) thermalStep(col, { air: -10, sun: 0, snowfall: 0.01 }, 0.25);
  assert.ok(col.ice > 0 && col.covered === true);
  const wg = winterGrid(8, 6);
  const field = wg.sample(5.0);
  assert.equal(field.length, 8 * 6 * 4);
});

test('createCourseGeometry, createPondGeometry, and createLuciaWaterBody build valid Three.js geometry', () => {
  const THREE = makeMockTHREE();
  const river = createCourseGeometry(THREE, [
    { x: 0, y: 0.5, z: 0, width: 3 },
    { x: 10, y: 0.2, z: 4, width: 4 },
    { x: 20, y: 0.0, z: 2, width: 5 },
  ], { step: 2, across: 4 });
  assert.ok(river.attributes.course.array.length > 0);
  assert.ok(river.attributes.shore.array.length > 0);
  assert.ok(river.index.length > 0);

  const pond = createPondGeometry(THREE, [
    { x: -5, z: -5 }, { x: 5, z: -5 }, { x: 6, z: 4 }, { x: -4, z: 6 },
  ], { shelf: 2, rings: 4 });
  assert.ok(pond.attributes.shore.array.length > 0);
  assert.ok(pond.index.length > 0);

  const body = createLuciaWaterBody({ THREE, kind: 'river', waterLevel: 1.5 });
  assert.equal(body.mesh.position.y, 1.5);
  const uniforms = createWaterUniforms({ preset: 'lagoon' }, THREE);
  syncWaterUniforms(uniforms, { windSpeed: 4.5, waterLevel: 3.2 }, 0.25, body.mesh);
  assert.equal(uniforms.uWindSpeed.value, 4.5);
  assert.equal(body.mesh.position.y, 3.2);
  body.addImpact(1, 2, 0.8);
  assert.equal(body.impacts.count, 1);
  assert.match(columnGLSL, /waterFresnel/);
  assert.match(waterOpticsGLSL, /waterBelow/);
  body.dispose();
  assert.equal(body.geometry.disposed, true);
});
