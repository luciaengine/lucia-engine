// Lucia Engine Three.js runtime adapter for the vendored WateryJS package.
// Re-exports core verbatim upstream modules and adds a unified Lucia water-body
// factory for lakes/ponds, river courses, breaking waves, and seasonal ice.

import { bodyAt, maxWaterBodies, patchHeight, waterBodies, waterWeather } from '../upstream/bodies.js';
import { createBuoyancySolver, sampleWaveHeight } from '../upstream/buoyancy.js';
import { columnGLSL } from '../upstream/column.js';
import { depressionStorage, filledDepth, retainedFilm, triangleStorage } from '../upstream/drainage.js';
import { edgeResponse, fractureGraph, ramp, shardPose } from '../upstream/ice/fracture.js';
import { iceColumn, thermalStep, winterGrid, winterWeather } from '../upstream/ice/thermal.js';
import {
  IMPACT_RIPPLE_GLSL,
  MAX_IMPACTS,
  SHORE_WETNESS_GLSL,
  computeShoreWetness,
  createImpactRing,
  createSplashPool,
} from '../upstream/impacts.js';
import { waterOpticsGLSL } from '../upstream/optics.js';
import { WATER_PRESETS, getWaterPreset } from '../upstream/presets.js';
import { solveShoaling } from '../upstream/shoaling.js';
import {
  KELVIN_HALF_ANGLE_RAD,
  KELVIN_TAN_ANGLE,
  KELVIN_WAKE_GLSL,
  MAX_SWE_IMPULSES,
  SWE_STEP_GLSL,
  createSWERippleField,
  createWaterAudioBus,
  createWetnessTracker,
  sampleKelvinWake,
} from '../upstream/sota-water.js';
import {
  airToWater,
  bandSlope,
  extinction,
  lightBend,
  packShades,
  reflectance,
  refract,
  shadeCover,
  sunBend,
  sunEntry,
  sunFocus,
  sunOpen,
  sunRadius,
  waterIndex,
} from '../upstream/transit.js';
import {
  WATER_FRAGMENT_GLSL,
  WATER_VERTEX_GLSL,
  createCourseGeometry,
  createPondGeometry,
  createWaterSurface,
  createWaterUniforms,
  syncWaterUniforms,
} from '../upstream/water-surface.js';
import { angularFrequency, tileLengths, windField } from '../upstream/wind-spectrum.js';

export {
  IMPACT_RIPPLE_GLSL,
  KELVIN_HALF_ANGLE_RAD,
  KELVIN_TAN_ANGLE,
  KELVIN_WAKE_GLSL,
  MAX_IMPACTS,
  MAX_SWE_IMPULSES,
  SHORE_WETNESS_GLSL,
  SWE_STEP_GLSL,
  WATER_FRAGMENT_GLSL,
  WATER_PRESETS,
  WATER_VERTEX_GLSL,
  airToWater,
  angularFrequency,
  bandSlope,
  bodyAt,
  columnGLSL,
  computeShoreWetness,
  createBuoyancySolver,
  createCourseGeometry,
  createImpactRing,
  createPondGeometry,
  createSWERippleField,
  createSplashPool,
  createWaterAudioBus,
  createWaterSurface,
  createWaterUniforms,
  createWetnessTracker,
  depressionStorage,
  edgeResponse,
  extinction,
  filledDepth,
  fractureGraph,
  getWaterPreset,
  iceColumn,
  lightBend,
  maxWaterBodies,
  packShades,
  patchHeight,
  ramp,
  reflectance,
  refract,
  retainedFilm,
  sampleKelvinWake,
  sampleWaveHeight,
  shadeCover,
  shardPose,
  solveShoaling,
  sunBend,
  sunEntry,
  sunFocus,
  sunOpen,
  sunRadius,
  syncWaterUniforms,
  thermalStep,
  tileLengths,
  triangleStorage,
  waterBodies,
  waterIndex,
  waterOpticsGLSL,
  waterWeather,
  windField,
  winterGrid,
  winterWeather,
};

const DEFAULT_RIVER_PATH = Object.freeze([
  { x: -18, y: 0.6, z: -12, width: 4.0 },
  { x: -6, y: 0.4, z: -2, width: 4.8 },
  { x: 6, y: 0.2, z: 3, width: 5.2 },
  { x: 18, y: 0.0, z: 12, width: 6.4 },
]);

const DEFAULT_POND_OUTLINE = Object.freeze(
  Array.from({ length: 16 }, (_, i) => {
    const a = (i / 16) * Math.PI * 2;
    const r = 10 + 1.8 * Math.sin(a * 3) + 0.9 * Math.cos(a * 5);
    return { x: Math.cos(a) * r, z: Math.sin(a) * r };
  }),
);

/**
 * Compute per-channel optical transmittance and Fresnel reflectance across a water column.
 */
export function evaluateWaterOptics({
  incidentCosine = 0.85,
  depth = 2.0,
  turbidity = 0.15,
  sunDir = [0.45, 0.78, 0.42],
  normal = [0, 1, 0],
} = {}) {
  const fresnel = reflectance(incidentCosine, 1.0, waterIndex);
  const sigma = extinction(Math.max(0, turbidity));
  const safeDepth = Math.max(0, depth);
  const transmission = [
    Math.exp(-sigma[0] * safeDepth),
    Math.exp(-sigma[1] * safeDepth),
    Math.exp(-sigma[2] * safeDepth),
  ];
  const bend = sunBend(sunDir, normal[0], normal[1], normal[2], {});
  return {
    fresnel,
    extinction: sigma,
    transmission,
    sunBend: { bx: bend.bx, bz: bend.bz },
  };
}

/**
 * Unified Lucia Engine Three.js adapter factory for WateryJS bodies.
 * Supports `kind: 'lake' | 'pond' | 'river' | 'ocean' | 'glacier' | 'ice'`.
 */
export function createLuciaWaterBody({
  THREE,
  kind = 'lake',
  preset = kind === 'river' ? 'river' : kind === 'ocean' ? 'ocean' : kind === 'ice' || kind === 'glacier' ? 'glacier' : kind === 'pond' ? 'pond' : 'lagoon',
  width = 48,
  depth = 48,
  segments = 64,
  waterLevel = 0,
  riverPath = DEFAULT_RIVER_PATH,
  pondOutline = DEFAULT_POND_OUTLINE,
  riverWidth = 4.5,
  riverStep = 2.0,
  riverAcross = 6,
  pondShelf = 3.0,
  pondRings = 10,
  temperatureC = kind === 'ice' ? -6.0 : 15.0,
  windSpeed = 2.0,
  windDir = [1, 0],
  flowSpeed = kind === 'river' ? 1.2 : 0.0,
  flowDir = kind === 'river' ? [0.8, 0.6] : [0, 0],
  matchScene = false,
  ...rest
} = {}) {
  let geometry = rest.geometry ?? null;
  if (!geometry && kind === 'river') {
    geometry = createCourseGeometry(THREE, riverPath, {
      width: riverWidth,
      step: riverStep,
      across: riverAcross,
    });
  } else if (!geometry && kind === 'pond') {
    geometry = createPondGeometry(THREE, pondOutline, {
      shelf: pondShelf,
      rings: pondRings,
    });
  }

  const surface = createWaterSurface(THREE, {
    ...rest,
    preset,
    width,
    depth,
    segments,
    waterLevel,
    temperatureC,
    windSpeed,
    windDir,
    flowSpeed,
    flowDir,
    matchScene,
    geometry: geometry ?? undefined,
  });

  const impacts = createImpactRing({ maxImpacts: MAX_IMPACTS });
  surface.uniforms.uImpacts.value = impacts.data;
  const buoyancy = createBuoyancySolver({ waterLevel, windSpeed, windDir });
  const wetness = createWetnessTracker();
  const audio = createWaterAudioBus();

  function update(signals, dt = 0) {
    surface.syncSignals(signals, dt);
    return surface.uniforms.uTime.value;
  }

  function addImpact(x, z, strength = 1.0) {
    impacts.addImpact(x, z, surface.uniforms.uTime.value, strength);
  }

  function dispose() {
    audio.clear();
    surface.dispose();
  }

  return {
    kind,
    preset,
    ...surface,
    impacts,
    buoyancy,
    wetness,
    audio,
    addImpact,
    update,
    dispose,
  };
}
