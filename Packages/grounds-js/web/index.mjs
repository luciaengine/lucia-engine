// Lucia Engine Three.js runtime adapter for the vendored GroundsJS package.
// Apache-2.0 license (see ../Licenses/LICENSE.txt and ../Licenses/NOTICE.txt).
// Exposes the complete 58-surface GroundsJS catalog, heightfield path/rut builder,
// CPU-only reactive deformation solver (snow, mud, sand, wetSand), and dynamic
// loader for the Three.js reactive mesh renderer.

import { createDeformation } from '../upstream/reactive/field.js';
import { soils } from '../upstream/reactive/terrain.js';
import { createGrounds } from '../upstream/height.js';
import { QUALITY, qualitySettings, triangleLimit } from '../upstream/quality.js';
import { corridor, ellipse, polygon, union } from '../upstream/shapes.js';
import { transition } from '../upstream/transition.js';

export {
  createDeformation,
  createGrounds,
  corridor,
  ellipse,
  polygon,
  QUALITY,
  qualitySettings,
  soils,
  transition,
  triangleLimit,
  union,
};

export const REACTIVE_MATERIALS = Object.freeze(['snow', 'mud', 'sand', 'wetSand']);

/**
 * Full 58-surface catalog matching GroundsJS v0.3.0 (src/surfaces/index.js).
 * All colors are approximate linear sRGB base albedos for native/web fallback shading.
 */
export const GROUND_SURFACES = Object.freeze([
  // Core 15 standalone surfaces
  { name: 'gravel', title: 'Gravel', family: 'loose', stepKind: 'gravel', stepMaterial: 'earth', hard: false, relief: 0.015, swell: 0.008, color: [0.42, 0.39, 0.35], roughness: 0.92, pores: 0.55, stones: true, blades: false, clods: false, reactive: 'sand' },
  { name: 'cartTrack', title: 'Wheel tracks', family: 'loose', stepKind: 'mud', stepMaterial: 'mud', hard: false, relief: 0.032, swell: 0.055, color: [0.24, 0.19, 0.14], roughness: 0.86, pores: 0.85, stones: true, blades: false, clods: false, reactive: 'mud' },
  { name: 'lawn', title: 'Lawn', family: 'living', stepKind: 'grass', stepMaterial: 'grass', hard: false, relief: 0.010, swell: 0.006, color: [0.16, 0.28, 0.09], roughness: 0.95, pores: 0.35, stones: false, blades: true, clods: false, reactive: 'mud' },
  { name: 'bed', title: 'Flower bed', family: 'living', stepKind: 'soil', stepMaterial: 'earth', hard: false, relief: 0.018, swell: 0.014, color: [0.18, 0.12, 0.08], roughness: 0.96, pores: 0.90, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'slabs', title: 'Stone slabs', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.014, swell: 0.004, color: [0.46, 0.44, 0.40], roughness: 0.78, pores: 0.42, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'cobbles', title: 'Cobblestones', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.022, swell: 0.008, color: [0.34, 0.33, 0.32], roughness: 0.76, pores: 0.45, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'planks', title: 'Planks', family: 'wood', stepKind: 'wood', stepMaterial: 'stone', hard: true, relief: 0.012, swell: 0.003, color: [0.36, 0.25, 0.16], roughness: 0.80, pores: 0.60, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'floorboards', title: 'Floorboards', family: 'wood', stepKind: 'wood', stepMaterial: 'stone', hard: true, relief: 0.005, swell: 0.001, color: [0.32, 0.21, 0.13], roughness: 0.52, pores: 0.45, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'parquet', title: 'Parquet', family: 'wood', stepKind: 'wood', stepMaterial: 'stone', hard: true, relief: 0.004, swell: 0.001, color: [0.42, 0.28, 0.15], roughness: 0.44, pores: 0.38, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'treadPlate', title: 'Tread plate', family: 'metal', stepKind: 'metal', stepMaterial: 'stone', hard: true, relief: 0.006, swell: 0.001, color: [0.38, 0.40, 0.42], roughness: 0.42, pores: 0.05, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'asphalt', title: 'Poured asphalt', family: 'paved', stepKind: 'asphalt', stepMaterial: 'asphalt', hard: true, relief: 0.006, swell: 0.002, color: [0.16, 0.16, 0.17], roughness: 0.88, pores: 0.38, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'rammedEarth', title: 'Rammed earth', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.015, swell: 0.018, color: [0.41, 0.32, 0.23], roughness: 0.94, pores: 0.78, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'sand', title: 'Sand', family: 'loose', stepKind: 'sand', stepMaterial: 'earth', hard: false, relief: 0.030, swell: 0.032, color: [0.64, 0.54, 0.38], roughness: 0.92, pores: 0.65, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'tilth', title: 'Dug soil', family: 'loose', stepKind: 'soil', stepMaterial: 'earth', hard: false, relief: 0.030, swell: 0.028, color: [0.22, 0.16, 0.12], roughness: 0.96, pores: 0.92, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'snow', title: 'Snow', family: 'loose', stepKind: 'snow', stepMaterial: 'snow', hard: false, relief: 0.045, swell: 0.060, color: [0.82, 0.85, 0.89], roughness: 0.68, pores: 0.25, stones: false, blades: false, clods: false, reactive: 'snow' },

  // Masonry & paved (10)
  { name: 'wildCobbles', title: 'Wild cobbles', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.029, swell: 0.016, color: [0.43, 0.40, 0.37], roughness: 0.82, pores: 0.48, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'aggregate', title: 'Exposed aggregate', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.012, swell: 0.004, color: [0.44, 0.41, 0.37], roughness: 0.88, pores: 0.44, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'oldConcrete', title: 'Stained concrete', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.007, swell: 0.012, color: [0.42, 0.42, 0.40], roughness: 0.86, pores: 0.50, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'roadSlabs', title: 'Settled road slabs', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.026, swell: 0.018, color: [0.44, 0.44, 0.42], roughness: 0.84, pores: 0.46, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'pavers', title: 'Interlocking pavers', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.011, swell: 0.006, color: [0.32, 0.31, 0.29], roughness: 0.82, pores: 0.48, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'clinker', title: 'Fired clinker', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.008, swell: 0.005, color: [0.41, 0.23, 0.17], roughness: 0.79, pores: 0.52, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'polygonSlabs', title: 'Polygonal slabs', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.014, swell: 0.012, color: [0.35, 0.33, 0.30], roughness: 0.89, pores: 0.45, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'terrazzo', title: 'Fine terrazzo', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.001, swell: 0.001, color: [0.58, 0.54, 0.49], roughness: 0.58, pores: 0.20, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'largeTerrazzo', title: 'Large chip terrazzo', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.001, swell: 0.001, color: [0.52, 0.48, 0.43], roughness: 0.21, pores: 0.14, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'roadAsphalt', title: 'Repaired asphalt', family: 'paved', stepKind: 'asphalt', stepMaterial: 'asphalt', hard: true, relief: 0.007, swell: 0.003, color: [0.14, 0.14, 0.13], roughness: 0.88, pores: 0.38, stones: false, blades: false, clods: false, reactive: 'wetSand' },

  // Country & wild ground (11)
  { name: 'ballast', title: 'Crushed ballast', family: 'loose', stepKind: 'gravel', stepMaterial: 'earth', hard: false, relief: 0.019, swell: 0.016, color: [0.28, 0.27, 0.26], roughness: 0.96, pores: 0.55, stones: false, blades: false, clods: true, reactive: 'sand' },
  { name: 'pebbles', title: 'River pebbles', family: 'loose', stepKind: 'gravel', stepMaterial: 'earth', hard: false, relief: 0.019, swell: 0.012, color: [0.38, 0.35, 0.33], roughness: 0.74, pores: 0.35, stones: false, blades: false, clods: true, reactive: 'wetSand' },
  { name: 'desert', title: 'Desert pavement', family: 'loose', stepKind: 'gravel', stepMaterial: 'earth', hard: false, relief: 0.019, swell: 0.015, color: [0.38, 0.20, 0.15], roughness: 0.96, pores: 0.62, stones: false, blades: false, clods: true, reactive: 'sand' },
  { name: 'volcanic', title: 'Volcanic gravel', family: 'loose', stepKind: 'gravel', stepMaterial: 'earth', hard: false, relief: 0.026, swell: 0.055, color: [0.15, 0.13, 0.13], roughness: 0.93, pores: 0.60, stones: false, blades: false, clods: true, reactive: 'sand' },
  { name: 'forestFloor', title: 'Forest floor', family: 'living', stepKind: 'soil', stepMaterial: 'earth', hard: false, relief: 0.022, swell: 0.018, color: [0.20, 0.15, 0.09], roughness: 0.95, pores: 0.85, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'forestTrack', title: 'Forest track', family: 'loose', stepKind: 'mud', stepMaterial: 'earth', hard: false, relief: 0.028, swell: 0.045, color: [0.24, 0.19, 0.14], roughness: 0.92, pores: 0.82, stones: false, blades: true, clods: true, reactive: 'mud' },
  { name: 'ploughed', title: 'Ploughed field', family: 'loose', stepKind: 'soil', stepMaterial: 'earth', hard: false, relief: 0.012, swell: 0.036, color: [0.25, 0.19, 0.15], roughness: 0.96, pores: 0.90, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'sown', title: 'Seed drills', family: 'loose', stepKind: 'soil', stepMaterial: 'earth', hard: false, relief: 0.012, swell: 0.014, color: [0.19, 0.15, 0.12], roughness: 0.95, pores: 0.88, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'crackedClay', title: 'Cracked clay', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.018, swell: 0.012, color: [0.34, 0.24, 0.15], roughness: 0.94, pores: 0.86, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'slush', title: 'Slush', family: 'loose', stepKind: 'snow', stepMaterial: 'snow', hard: false, relief: 0.020, swell: 0.024, color: [0.54, 0.56, 0.58], roughness: 0.69, pores: 0.30, stones: false, blades: false, clods: false, reactive: 'snow' },
  { name: 'ruttedIce', title: 'Rutted ice', family: 'loose', stepKind: 'snow', stepMaterial: 'snow', hard: false, relief: 0.018, swell: 0.032, color: [0.68, 0.72, 0.75], roughness: 0.40, pores: 0.15, stones: false, blades: false, clods: true, reactive: 'snow' },

  // Earth studies (16)
  { name: 'curledMud', title: 'Curled mud', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.022, swell: 0.018, color: [0.27, 0.19, 0.13], roughness: 0.92, pores: 0.88, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'washedSilt', title: 'Washed silt', family: 'loose', stepKind: 'mud', stepMaterial: 'mud', hard: false, relief: 0.012, swell: 0.032, color: [0.46, 0.38, 0.29], roughness: 0.64, pores: 0.93, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'ironMud', title: 'Iron mud', family: 'loose', stepKind: 'mud', stepMaterial: 'mud', hard: false, relief: 0.018, swell: 0.038, color: [0.33, 0.18, 0.12], roughness: 0.72, pores: 0.94, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'churnedLoam', title: 'Churned loam', family: 'loose', stepKind: 'mud', stepMaterial: 'mud', hard: false, relief: 0.026, swell: 0.044, color: [0.22, 0.16, 0.11], roughness: 0.89, pores: 0.92, stones: false, blades: false, clods: true, reactive: 'mud' },
  { name: 'duneTrail', title: 'Wind ripples and prints', family: 'loose', stepKind: 'sand', stepMaterial: 'earth', hard: false, relief: 0.024, swell: 0.038, color: [0.68, 0.56, 0.39], roughness: 0.91, pores: 0.62, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'slateScree', title: 'Slate scree', family: 'loose', stepKind: 'gravel', stepMaterial: 'earth', hard: false, relief: 0.024, swell: 0.030, color: [0.24, 0.25, 0.27], roughness: 0.87, pores: 0.45, stones: false, blades: false, clods: true, reactive: 'sand' },
  { name: 'windCrust', title: 'Wind-cut crust', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.016, swell: 0.024, color: [0.55, 0.45, 0.33], roughness: 0.90, pores: 0.70, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'honeycombRock', title: 'Honeycomb rock', family: 'loose', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.028, swell: 0.022, color: [0.47, 0.39, 0.29], roughness: 0.88, pores: 0.56, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'rainPits', title: 'Rain craters', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.014, swell: 0.012, color: [0.42, 0.34, 0.25], roughness: 0.85, pores: 0.80, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'lavaRafts', title: 'Fractured lava', family: 'loose', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.032, swell: 0.042, color: [0.12, 0.11, 0.11], roughness: 0.91, pores: 0.48, stones: false, blades: false, clods: true, reactive: 'sand' },
  { name: 'ashStripes', title: 'Sorted black sand', family: 'loose', stepKind: 'sand', stepMaterial: 'earth', hard: false, relief: 0.018, swell: 0.026, color: [0.16, 0.15, 0.15], roughness: 0.89, pores: 0.58, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'saltPan', title: 'Salt crust', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.012, swell: 0.010, color: [0.76, 0.73, 0.68], roughness: 0.84, pores: 0.50, stones: false, blades: false, clods: false, reactive: 'sand' },
  { name: 'wadiGravel', title: 'Wadi pavement', family: 'loose', stepKind: 'gravel', stepMaterial: 'earth', hard: false, relief: 0.020, swell: 0.022, color: [0.51, 0.42, 0.32], roughness: 0.93, pores: 0.60, stones: false, blades: false, clods: true, reactive: 'sand' },
  { name: 'clayRills', title: 'Eroded clay', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.024, swell: 0.036, color: [0.46, 0.27, 0.18], roughness: 0.91, pores: 0.84, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'hotEarth', title: 'Hot earth', family: 'loose', stepKind: 'earth', stepMaterial: 'earth', hard: false, relief: 0.018, swell: 0.016, color: [0.39, 0.20, 0.12], roughness: 0.90, pores: 0.82, stones: false, blades: false, clods: false, reactive: 'mud' },
  { name: 'dryingPool', title: 'Drying red clay', family: 'loose', stepKind: 'mud', stepMaterial: 'mud', hard: false, relief: 0.020, swell: 0.028, color: [0.49, 0.21, 0.11], roughness: 0.62, pores: 0.93, stones: false, blades: false, clods: false, reactive: 'mud' },

  // Ice terrace (1)
  { name: 'puddleIce', title: 'Terraced puddle ice', family: 'paved', stepKind: 'snow', stepMaterial: 'snow', hard: true, relief: 0.012, swell: 0.016, color: [0.64, 0.70, 0.75], roughness: 0.18, pores: 0.12, stones: false, blades: false, clods: false, reactive: 'snow' },

  // Streets (3)
  { name: 'zebraCrossing', title: 'Worn crossing', family: 'paved', stepKind: 'asphalt', stepMaterial: 'asphalt', hard: true, relief: 0.012, swell: 0.042, color: [0.17, 0.16, 0.16], roughness: 0.90, pores: 0.38, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'tramJunction', title: 'Tram junction', family: 'paved', stepKind: 'asphalt', stepMaterial: 'asphalt', hard: true, relief: 0.012, swell: 0.039, color: [0.18, 0.17, 0.16], roughness: 0.88, pores: 0.38, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'brokenAsphalt', title: 'Failed gutter', family: 'paved', stepKind: 'asphalt', stepMaterial: 'asphalt', hard: true, relief: 0.012, swell: 0.035, color: [0.16, 0.15, 0.15], roughness: 0.90, pores: 0.42, stones: false, blades: false, clods: false, reactive: 'mud' },

  // Inlays (2)
  { name: 'encaustic', title: 'Encaustic carpet', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.004, swell: 0.002, color: [0.50, 0.34, 0.24], roughness: 0.47, pores: 0.25, stones: false, blades: false, clods: false, reactive: 'wetSand' },
  { name: 'romanMosaic', title: 'Roman roundel', family: 'paved', stepKind: 'stone', stepMaterial: 'stone', hard: true, relief: 0.004, swell: 0.012, color: [0.46, 0.38, 0.28], roughness: 0.50, pores: 0.28, stones: false, blades: false, clods: false, reactive: 'sand' },
]);

const surfaceMap = new Map(GROUND_SURFACES.map((entry) => [entry.name, Object.freeze(entry)]));

export const GROUND_SURFACE_NAMES = Object.freeze(GROUND_SURFACES.map((entry) => entry.name));

export function getGroundSurface(name) {
  const entry = surfaceMap.get(name);
  if (!entry) throw new RangeError(`Unknown GroundsJS surface "${name}"`);
  return entry;
}

/**
 * Dynamically load the Three.js reactive mesh factory (requires `three` peer dependency).
 */
export async function loadThreeReactiveGround() {
  const mod = await import('../upstream/reactive/index.js');
  return mod.createReactiveGround;
}

/**
 * Unified Lucia CPU runtime factory for GroundsJS. Returns both the catalog metadata
 * for the chosen surface and a live deformation field (snow/mud/sand/wetSand) plus
 * an optional heightfield path/rut generator.
 */
export function createLuciaGrounds({
  surface = 'snow',
  reactive,
  size = 12,
  resolution = 128,
  depth,
  relief = 1,
  seed = 815,
  center = [0, 0],
  snowfall = 0,
  wind = 0,
  paths = [],
  areas = [],
  walks = [],
} = {}) {
  const descriptor = getGroundSurface(surface);
  const material = reactive ?? descriptor.reactive;
  if (!REACTIVE_MATERIALS.includes(material)) {
    throw new RangeError(`Unknown reactive material "${material}"`);
  }
  const hasHeightFeatures = paths.length > 0 || areas.length > 0 || walks.length > 0;
  const heightfield = hasHeightFeatures ? createGrounds({ paths, areas, walks, seed }) : null;
  const deformation = createDeformation({
    material,
    size,
    resolution,
    depth: depth ?? soils[material].depth,
    relief,
    seed,
    centre: center,
    snowfall,
    wind,
    height: heightfield ? (x, z) => heightfield.at(x, z) : () => 0,
  });

  return {
    surface: descriptor,
    material,
    heightfield,
    deformation,
    at: (x, z) => deformation.at(x, z),
    surfaceAt: (x, z, out = {}) => deformation.surfaceAt(x, z, out),
    stamp: (mark) => deformation.stamp(mark),
    step: (dt) => deformation.step(dt),
    move: (x, z) => deformation.move(x, z),
    setWeather: (opts) => deformation.setWeather(opts),
    clear: () => deformation.clear(),
    dispose: () => deformation.dispose(),
  };
}
