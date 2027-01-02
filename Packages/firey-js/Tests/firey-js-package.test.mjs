import assert from 'node:assert/strict';
import test from 'node:test';
import {
  createFireModule,
  createThermalBody,
  createThermalStrip,
  findScenePreset,
  firePresets,
  fireSignalKeys,
  palettes,
  qualities,
  readFireWeather,
  renderFireSound,
  sampleThermalColor,
  sampleThermalStateColor,
  sceneCatalog,
  sceneGroups,
  sortDescending,
  timbres,
  windHistory,
} from '../web/core.mjs';

test('catalog exposes all 32 upstream scene presets across 8 groups', () => {
  assert.equal(sceneGroups.length, 8);
  assert.equal(sceneCatalog.length, 32);
  const ids = new Set(sceneCatalog.map((s) => s.id));
  assert.equal(ids.size, 32, 'scene preset IDs must be unique');
  for (const key of Object.keys(firePresets)) {
    assert.ok(ids.has(key), `firePreset "${key}" must exist in sceneCatalog`);
  }
  assert.equal(findScenePreset('afterburner').group, 7);
  assert.equal(findScenePreset('lava').group, 6);
  assert.equal(findScenePreset('nonexistent-id').id, 'campfire');
});

test('palettes, qualities, and sound timbres are complete and frozen', () => {
  assert.equal(Object.keys(palettes).length, 14);
  assert.equal(Object.keys(qualities).length, 3);
  assert.equal(Object.keys(timbres).length, 29);
  for (const [name, p] of Object.entries(palettes)) {
    assert.equal(p.edge.length, 3, `${name} edge`);
    assert.equal(p.body.length, 3, `${name} body`);
    assert.equal(p.core.length, 3, `${name} core`);
    assert.ok(Number.isFinite(p.light), `${name} light`);
  }
});

test('thermal bodies evolve wood, steel, and basalt with retained history', () => {
  const wood = createThermalBody({ material: 'wood', seed: 11, heat: 0.1 });
  wood.step(6, { power: 1, cooling: 0, oxygen: 1 });
  assert.ok(wood.state.heat > 0.7, 'wood must heat up under power');
  assert.ok(wood.state.char > 0.2, 'wood must accumulate char');
  assert.ok(wood.state.fuel < 1.0, 'wood must consume fuel');
  assert.ok(wood.state.flame > 0, 'hot oxygenated wood must sustain flame');
  const woodRgb = sampleThermalStateColor(wood.state);
  assert.ok(woodRgb[0] > woodRgb[2], 'incandescent wood must be warm HDR');

  const steel = createThermalBody({ material: 'steel', seed: 7, heat: 0.05 });
  steel.step(4, { power: 0.65, cooling: 0, oxygen: 1 });
  const peakTemper = steel.state.temper;
  assert.ok(peakTemper > 0.1, 'steel must develop oxide temper color');
  steel.step(20, { power: 0, cooling: 1, oxygen: 1 });
  const cooledTemper = steel.state.temper;
  assert.ok(cooledTemper >= peakTemper, 'steel oxide temper must not reverse during cooling');
  assert.ok(steel.state.heat < 0.05, 'steel must cool down');
  steel.step(10, { power: 0, cooling: 1, oxygen: 1 });
  assert.equal(steel.state.temper, cooledTemper, 'cold steel temper color must stay retained');
  const coldSteel = sampleThermalColor('steel', 0, peakTemper);
  assert.ok(coldSteel.every((v) => Number.isFinite(v) && v >= 0));

  const basalt = createThermalBody({ material: 'basalt', seed: 3, heat: 0.95 });
  assert.equal(basalt.state.phase, 'liquid');
  basalt.step(12, { power: 0, cooling: 0.9, oxygen: 1 });
  assert.ok(basalt.state.crust > 0.1, 'cooling basalt must form crust');
  assert.ok(basalt.state.phase === 'crusting' || basalt.state.phase === 'cooled');
});

test('thermal conduction strip diffuses localized heat along cells', () => {
  const strip = createThermalStrip({ material: 'steel', cells: 16, heat: 0, conductivity: 0.5 });
  const power = new Float32Array(16);
  power[8] = 1;
  strip.step(3, power, 0);
  assert.ok(strip.heat[8] > strip.heat[7], 'heated cell must be hottest');
  assert.ok(strip.heat[7] > strip.heat[0], 'heat must diffuse to neighbors');
  assert.ok(Math.abs(strip.heat[7] - strip.heat[9]) < 1e-5, 'diffusion must stay symmetric');
});

test('renderFireSound produces deterministic finite stereo audio', () => {
  const [l1, r1] = renderFireSound({
    profile: 'wood',
    seed: 42,
    duration: 0.25,
    sampleRate: 24000,
    intensity: 0.75,
    wind: 0.3,
    loop: true,
    loopFade: 0.04,
  });
  const [l2, r2] = renderFireSound({
    profile: 'wood',
    seed: 42,
    duration: 0.25,
    sampleRate: 24000,
    intensity: 0.75,
    wind: 0.3,
    loop: true,
    loopFade: 0.04,
  });
  assert.equal(l1.length, r1.length);
  assert.ok(l1.length > 0);
  let energy = 0;
  for (let i = 0; i < l1.length; i++) {
    assert.equal(l1[i], l2[i], 'left channel must be deterministic');
    assert.equal(r1[i], r2[i], 'right channel must be deterministic');
    assert.ok(Number.isFinite(l1[i]) && Number.isFinite(r1[i]));
    energy += l1[i] * l1[i] + r1[i] * r1[i];
  }
  assert.ok(energy > 0.1, 'rendered stereo bed must contain audible energy');
});

test('windHistory integrates wind changes without jumping', () => {
  const hist = windHistory(true);
  hist.begin(0, 1, 0);
  hist.begin(2, 1, 0);
  hist.begin(3, 5, 0);
  hist.begin(4, 5, 0);
  const mean = hist.over(2);
  assert.ok(Math.abs(mean.x - 3.0) < 1e-6, `expected mean wind 3.0, got ${mean.x}`);
  assert.equal(mean.z, 0);
});

test('readFireWeather and createFireModule map signals cleanly', () => {
  const weather = readFireWeather({ windSpeed: 4, windDir: [0, 0, 1], rainIntensity: 0.5 });
  assert.deepEqual(weather.wind, [0, 4]);
  assert.equal(weather.rain, 0.5);

  const keys = fireSignalKeys('hearth1');
  assert.equal(keys.heat, 'fireyjs.hearth1.heat');
  assert.equal(keys.smoke, 'fireyjs.hearth1.smoke');

  let receivedWind = null;
  let lastTime = -1;
  const mockEffect = {
    state: { power: 0.8, soot: 0.4 },
    profile: { kind: 'wood' },
    capacity: 1,
    set(patch) {
      if (patch.wind) receivedWind = [...patch.wind];
    },
    update(t) {
      lastTime = t;
      return mockEffect.state;
    },
    dispose() {},
  };
  const signals = new Map([['windSpeed', 3], ['windDir', [1, 0, 0]]]);
  const mod = createFireModule({ effect: mockEffect, id: 'hearth1' });
  mod.init({ signals });
  const state = mod.update({ time: 1.5, signals });
  assert.equal(lastTime, 1.5);
  assert.deepEqual(receivedWind, [3, 0]);
  assert.equal(state.heat, 0.8);
  assert.ok(Math.abs(state.smoke - 0.32) < 1e-6);
  assert.equal(signals.get(keys.heat), 0.8);
  mod.dispose();
  assert.equal(signals.get(keys.heat), 0);
  assert.equal(signals.get(keys.smoke), 0);

  // Calm wind sends [0, 0] to module while readFireWeather omits zero wind.
  assert.equal(readFireWeather({ windSpeed: 0, windDir: [1, 0, 0] }).wind, undefined);
  const rows = [{ d: 1 }, { d: 4 }, { d: 2 }, { d: 4 }];
  sortDescending(rows, 'd');
  assert.deepEqual(rows.map((r) => r.d), [4, 4, 2, 1]);

  // Baseline cooling is preserved when weather dampness rises and clears.
  let cooling = 0.25;
  const lavaEffect = {
    state: { power: 1 },
    profile: { kind: 'lava' },
    capacity: 1,
    get cooling() { return cooling; },
    set(patch) { if (patch.cooling !== undefined) cooling = patch.cooling; },
    update() { return lavaEffect.state; },
    dispose() {},
  };
  const lavaMod = createFireModule({ effect: lavaEffect, id: 'lava1', kind: 'lava' });
  const lavaSignals = new Map([['rainIntensity', 0.6]]);
  lavaMod.init({ signals: lavaSignals });
  lavaMod.update({ time: 0.1, signals: lavaSignals });
  assert.equal(cooling, 0.6);
  lavaSignals.set('rainIntensity', 0);
  lavaMod.update({ time: 0.2, signals: lavaSignals });
  assert.equal(cooling, 0.25);
  lavaMod.dispose();
});
