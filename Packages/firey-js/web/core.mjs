// Pure-JS core exports for the vendored FireyJS package (no Three.js required).
export { firePresets, palettes, qualities } from '../upstream/presets.js';
export {
  TAU,
  clamp,
  mix,
  smooth,
  sampleRandom,
  random,
  periodic,
  gust,
  windHistory,
  sortDescending,
} from '../upstream/math.js';
export {
  createThermalBody,
  createThermalStrip,
  sampleThermalColor,
  sampleThermalStateColor,
} from '../upstream/thermal.js';
export {
  timbres,
  pole,
  dice,
  resonance,
  crack,
  synthesis,
} from '../upstream/acoustics.js';
export { renderFireSound } from '../upstream/sound.js';
export {
  createFireModule,
  readFireWeather,
  fireSignalKeys,
} from '../upstream/host.js';

// Complete 32-scene catalog mirroring upstream demo/catalog.js (MIT, FireyJS).
export const sceneGroups = Object.freeze([
  'Hearth',
  'Small flames',
  'Burners',
  'Large fires',
  'Fantasy',
  'Metalwork',
  'Volcanic',
  'Propulsion',
]);

function sceneEntry(id, group, name, stage, time = 3.19) {
  return Object.freeze({ id, group, name, stage, time });
}

export const sceneCatalog = Object.freeze([
  sceneEntry('campfire', 0, 'Campfire', 'lake', 2.92),
  sceneEntry('embers', 0, 'Ember bed', 'lake', 3.7),
  sceneEntry('brazier', 0, 'Fire bowl', 'lake', 4.83),
  sceneEntry('barrel', 0, 'Burn barrel', 'yard', 3.73),
  sceneEntry('torch', 0, 'Hand torch', 'yard', 2.12),
  sceneEntry('sconce', 0, 'Wall torch', 'wall', 6.82),
  sceneEntry('stove', 0, 'Wood stove', 'wall', 5.86),
  sceneEntry('spark', 1, 'Ignition spark', 'bench', 0.114),
  sceneEntry('match', 1, 'Matchstick', 'desk', 4.84),
  sceneEntry('lighter', 1, 'Pocket lighter', 'desk', 1.6),
  sceneEntry('candle', 1, 'Candle', 'desk', 2.72),
  sceneEntry('lamp', 1, 'Oil lantern', 'desk', 1.55),
  sceneEntry('gas', 2, 'Gas ring', 'bench', 4.42),
  sceneEntry('balloon', 2, 'Balloon burner', 'air', 2.13),
  sceneEntry('wall', 3, 'Wall of fire', 'yard', 5.59),
  sceneEntry('forest', 3, 'Forest fire', 'forest', 4.38),
  sceneEntry('city', 3, 'City fire', 'city', 4.14),
  sceneEntry('dragon', 4, 'Dragon breath', 'myth', 3.5),
  sceneEntry('magic', 4, 'Witchfire', 'myth', 3.82),
  sceneEntry('forge', 5, 'Coal forge', 'shop', 4.6),
  sceneEntry('forging', 5, 'Hammer & anvil', 'shop', 2.28),
  sceneEntry('temper', 5, 'Temper colors', 'shop', 4.38),
  sceneEntry('weld', 5, 'Arc welding', 'shop', 1.93),
  sceneEntry('melt', 5, 'Melting metal', 'shop', 4.33),
  sceneEntry('cast', 5, 'Metal casting', 'shop', 3.72),
  sceneEntry('lava', 6, 'Lava flow', 'volcano', 3.82),
  sceneEntry('magma', 6, 'Magma chamber', 'volcano', 2.15),
  sceneEntry('ash', 6, 'Pyroclastic flow', 'volcano', 5.64),
  sceneEntry('afterburner', 7, 'Afterburner', 'flight', 1.7),
  sceneEntry('methalox', 7, 'Methalox engine', 'flight', 3.08),
  sceneEntry('vacuum', 7, 'Vacuum nozzle', 'flight', 2.82),
  sceneEntry('hall', 7, 'Hall thruster', 'flight', 3.51),
]);

export function findScenePreset(id) {
  return sceneCatalog.find((entry) => entry.id === id) ?? sceneCatalog[0];
}
