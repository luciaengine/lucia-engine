// Dependency-free helpers and verbatim upstream re-exports for WeedsJS.
// Safe to import in Node.js, Web Workers, or browser builds without Three.js.
import { cellSeed, finite, positive, random, unit } from '../upstream/seed.js';
import {
  inSeason,
  plantSeasons,
  seasonName,
  seasonalDrying,
  undergroundEnabled,
  winterFruit,
  winterLeaves,
} from '../upstream/seasons.js';
import {
  createFieldPattern,
  cultivationStyles,
  patternFor,
} from '../upstream/cultivation.js';
import { scatterFieldPoisson2D } from '../upstream/poisson-scatter.js';

export {
  cellSeed,
  createFieldPattern,
  cultivationStyles,
  finite,
  inSeason,
  patternFor,
  plantSeasons,
  positive,
  random,
  scatterFieldPoisson2D,
  seasonName,
  seasonalDrying,
  undergroundEnabled,
  unit,
  winterFruit,
  winterLeaves,
};

/**
 * Compute normalized wind state matching WeedsJS createGrassWind() response
 * without requiring Three.js. Advance once per frame.
 */
export function createWindCoupler(initialX = 0, initialZ = 0) {
  const state = {
    x: finite(initialX, 'wind.x'),
    z: finite(initialZ, 'wind.z'),
    offsetX: 0,
    offsetZ: 0,
    gusts: 1,
    advance(deltaSeconds, targetX = state.x, targetZ = state.z) {
      if (finite(deltaSeconds, 'deltaSeconds') < 0) {
        throw new RangeError('deltaSeconds must be nonnegative');
      }
      finite(targetX, 'targetX');
      finite(targetZ, 'targetZ');
      if (deltaSeconds === 0) return state;
      const response = 4.8;
      const alpha = -Math.expm1(-response * deltaSeconds);
      const dx = (targetX - state.x) * alpha;
      const dz = (targetZ - state.z) * alpha;
      state.offsetX += 2 * (targetX * deltaSeconds - dx / response);
      state.offsetZ += 2 * (targetZ * deltaSeconds - dz / response);
      state.x += dx;
      state.z += dz;
      if (!targetX && !targetZ && Math.hypot(state.x, state.z) < 0.0005) {
        state.offsetX += (2 * state.x) / response;
        state.offsetZ += (2 * state.z) / response;
        state.x = 0;
        state.z = 0;
      }
      return state;
    },
  };
  return state;
}

/**
 * Sample the traveling gust front at world position (x, z), matching
 * upstream gustNode() in foliage.js.
 */
export function sampleGustAt(x, z, wind, lag = 0, ripple = 1) {
  const ox = wind?.offsetX ?? 0;
  const oz = wind?.offsetZ ?? 0;
  const vx = wind?.x ?? 0;
  const vz = wind?.z ?? 0;
  const gustScale = wind?.gusts ?? 1;
  const wx = x - ox + 2 * vx * lag;
  const wz = z - oz + 2 * vz * lag;
  const eddy = Math.sin(wz * 1.39 - wx * 0.28);
  const front = Math.sin(wx * 1.29 + wz * 0.52 + eddy * 1.26);
  const breeze = Math.sin(wz * 2.43 - wx * 1.82 + eddy * 0.84);
  return (front * 0.315 + breeze * (0.145 * ripple)) * gustScale + 0.51;
}

/**
 * Build deterministic plant instance placements on a row or broadcast grid
 * using upstream cellSeed() and createFieldPattern().
 */
export function buildFieldPlacements({
  seed = 713,
  extent = 10,
  rowSpacing = 0.74,
  spacing = 0.32,
  jitter = 0.18,
  cultivation = null,
  groundAt = () => 0,
  maxInstances = 4096,
} = {}) {
  finite(seed, 'seed');
  positive(extent, 'extent');
  positive(rowSpacing, 'rowSpacing');
  positive(spacing, 'spacing');
  unit(jitter, 'jitter');

  const pattern = patternFor(cultivation, seed, extent, false);
  const out = [];
  const halfRows = Math.floor(extent / rowSpacing);
  const halfSteps = Math.floor(extent / spacing);
  const sample = {};

  for (let r = -halfRows; r <= halfRows && out.length < maxInstances; r++) {
    for (let s = -halfSteps; s <= halfSteps && out.length < maxInstances; s++) {
      const h = cellSeed(seed, r, s) >>> 0;
      const u1 = ((h & 0xffff) + 0.5) / 65536;
      const u2 = ((h >>> 16) + 0.5) / 65536;
      const h2 = cellSeed(seed ^ 0x51a7, r, s) >>> 0;
      const u3 = ((h2 & 0xffff) + 0.5) / 65536;
      const u4 = ((h2 >>> 16) + 0.5) / 65536;

      let x = r * rowSpacing + (u1 - 0.5) * rowSpacing * jitter * 2;
      let z = s * spacing + (u2 - 0.5) * spacing * jitter * 2;
      if (pattern?.sowing === 'broadcast') {
        x += (u3 - 0.5) * rowSpacing * 0.75;
        z += (u4 - 0.5) * spacing * 0.75;
      }
      if (Math.abs(x) > extent || Math.abs(z) > extent) continue;

      let heightScale = 0.85 + 0.3 * u3;
      let maturityOffset = 0;
      let lodging = 0;
      if (pattern) {
        pattern.sample(x, z, sample);
        if (u4 > sample.density) continue;
        heightScale *= sample.height;
        maturityOffset = sample.maturityOffset;
        lodging = sample.lodging;
      }
      out.push({
        x,
        y: groundAt(x, z),
        z,
        yaw: u4 * Math.PI * 2,
        heightScale,
        maturityOffset,
        lodging,
      });
    }
  }
  return out;
}

/**
 * Shared GLSL snippet implementing WeedsJS gust front and blade sway for
 * custom WebGL/Three.js material patches.
 */
export const weedsWindSwayGLSL = /* glsl */ `
float weedsGustFront(vec3 rootWorld, vec2 flowOffset, vec2 windVel, float gustScale, float lag, float ripple) {
  float wx = rootWorld.x - flowOffset.x + windVel.x * 2.0 * lag;
  float wz = rootWorld.z - flowOffset.y + windVel.y * 2.0 * lag;
  float eddy = sin(wz * 1.39 - wx * 0.28);
  float front = sin(wx * 1.29 + wz * 0.52 + eddy * 1.26);
  float breeze = sin(wz * 2.43 - wx * 1.82 + eddy * 0.84);
  return (front * 0.315 + breeze * (0.145 * ripple)) * gustScale + 0.51;
}

vec3 weedsApplySway(vec3 localPos, vec3 rootWorld, float heightNorm, vec2 windDir, float windStrength, vec2 flowOffset, float gustScale, float flex) {
  float g = weedsGustFront(rootWorld, flowOffset, windDir * windStrength, gustScale, 0.14, 1.0);
  float bend = heightNorm * heightNorm * flex * windStrength * g;
  float droop = bend * bend * 0.28;
  return localPos + vec3(windDir.x * bend, -droop, windDir.y * bend);
}
`;
