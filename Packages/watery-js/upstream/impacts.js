/**
 * Real-time water impact ripples, wake rings, zero-alloc splash/spray particle pool,
 * and shoreline wetness helpers for WateryJS.
 */

export const MAX_IMPACTS = 16

export const IMPACT_RIPPLE_GLSL = /* glsl */ `
uniform vec4 uImpacts[16];

// Evaluates expanding damped ring waves + impact foam from uImpacts[16].
// Returns vec3(gradX, gradZ, impactFoam).
vec3 sampleImpactRipples(vec2 xz, float time) {
  vec2 grad = vec2(0.0);
  float foam = 0.0;
  for (int i = 0; i < 16; i++) {
    vec4 imp = uImpacts[i];
    float strength = imp.w;
    if (strength <= 0.001) continue;
    float age = time - imp.z;
    if (age < 0.0 || age > 4.0) continue;

    vec2 delta = xz - imp.xy;
    float dist = length(delta);
    float radius = age * 2.6;
    float ringDist = dist - radius;
    float env = exp(-age * 1.15) * exp(-abs(ringDist) * 3.2);
    float wave = sin(ringDist * 14.0) * env * strength;
    vec2 dir = dist > 0.0001 ? delta / dist : vec2(0.0);

    grad += dir * (wave * 0.45);
    float ringFoam = exp(-abs(ringDist) * 4.5) * exp(-age * 1.6) * strength;
    float centerFoam = exp(-dist * 2.5) * exp(-age * 2.4) * strength * 0.65;
    foam += ringFoam + centerFoam;
  }
  return vec3(grad, clamp(foam, 0.0, 1.0));
}
`

export const SHORE_WETNESS_GLSL = /* glsl */ `
// Returns shoreline wetness in [0.0, 1.0] for wet rock/sand/character darkening.
float computeShoreWetness(float worldY, float waterLevel, float waveHeight, float bandHeight) {
  float span = max(waveHeight + bandHeight, 0.0001);
  float t = clamp((worldY - waterLevel) / span, 0.0, 1.0);
  return 1.0 - (t * t * (3.0 - 2.0 * t));
}
`

/**
 * Create a zero-allocation ring buffer of water impact ripples (`[x, z, startTime, strength]` per slot).
 *
 * @param {object} [options]
 * @param {number} [options.maxImpacts=16] At most MAX_IMPACTS, the size of uImpacts.
 * @param {number} [options.decaySeconds=3.5] Kept on the ring for the host.
 *   IMPACT_RIPPLE_GLSL has its own fixed decay.
 */
export function createImpactRing({ maxImpacts = MAX_IMPACTS, decaySeconds = 3.5 } = {}) {
  // The shader reads MAX_IMPACTS slots. A later one would never be drawn.
  const capacity = Math.min(MAX_IMPACTS, Math.max(1, Math.floor(maxImpacts)))
  const buffer = new Float32Array(capacity * 4)
  let cursor = 0
  let written = 0

  function addImpact(x, z, time, strength = 1.0) {
    const offset = cursor * 4
    buffer[offset] = Number.isFinite(x) ? x : 0
    buffer[offset + 1] = Number.isFinite(z) ? z : 0
    buffer[offset + 2] = Number.isFinite(time) ? time : 0
    buffer[offset + 3] = Number.isFinite(strength) ? Math.max(0, strength) : 0
    cursor = (cursor + 1) % capacity
    if (written < capacity) written++
  }

  function addWake(x, z, speed, time) {
    const safeSpeed = Number.isFinite(speed) ? Math.max(0, speed) : 0
    const strength = Math.min(1.5, safeSpeed * 0.25)
    if (strength <= 0.001) return
    addImpact(x, z, time, strength)
  }

  function clear() {
    buffer.fill(0)
    cursor = 0
    written = 0
  }

  return {
    maxImpacts: capacity,
    decaySeconds,
    addImpact,
    addWake,
    clear,
    get data() {
      return buffer
    },
    get count() {
      return written
    },
  }
}

/**
 * Create a zero-allocation Structure-of-Arrays (SoA) splash & wave-spray particle pool.
 *
 * @param {object} [options]
 * @param {number} [options.maxParticles=256]
 * @param {number} [options.gravity=-9.81]
 */
export function createSplashPool({ maxParticles = 256, gravity = -9.81 } = {}) {
  const capacity = Math.max(1, Math.floor(maxParticles))
  const positions = new Float32Array(capacity * 3)
  const velocities = new Float32Array(capacity * 3)
  const ages = new Float32Array(capacity)
  const lifetimes = new Float32Array(capacity)
  const scales = new Float32Array(capacity)
  const alphas = new Float32Array(capacity)

  let active = 0
  let rngState = 0x9e3779b9

  function nextRand() {
    rngState = (rngState * 1664525 + 1013904223) >>> 0
    return rngState / 4294967296
  }

  function emitSplash(x, y, z, strength = 1.0, count = 16) {
    const s = Number.isFinite(strength) ? Math.max(0.05, strength) : 1.0
    const n = Math.min(Math.max(0, Math.floor(count)), capacity - active)
    for (let k = 0; k < n; k++) {
      const i = active
      const i3 = i * 3
      const angle = (k / Math.max(1, n)) * Math.PI * 2 + (nextRand() - 0.5) * 0.35
      const radialSpeed = (1.2 + nextRand() * 2.2) * s
      const upwardSpeed = (2.4 + nextRand() * 3.1) * s

      positions[i3] = x
      positions[i3 + 1] = y
      positions[i3 + 2] = z

      velocities[i3] = Math.cos(angle) * radialSpeed
      velocities[i3 + 1] = upwardSpeed
      velocities[i3 + 2] = Math.sin(angle) * radialSpeed

      ages[i] = 0
      lifetimes[i] = 0.45 + nextRand() * 0.55 * Math.min(2.0, s)
      scales[i] = (0.12 + nextRand() * 0.18) * Math.min(2.0, 0.6 + s * 0.4)
      alphas[i] = 1.0
      active++
    }
    return n
  }

  function emitWaveSpray(x, y, z, dirX, dirZ, strength = 1.0, count = 12) {
    const s = Number.isFinite(strength) ? Math.max(0.05, strength) : 1.0
    const len = Math.hypot(dirX, dirZ)
    const nx = len > 1e-6 ? dirX / len : 1.0
    const nz = len > 1e-6 ? dirZ / len : 0.0
    const px = -nz
    const pz = nx

    const n = Math.min(Math.max(0, Math.floor(count)), capacity - active)
    for (let k = 0; k < n; k++) {
      const i = active
      const i3 = i * 3
      const forward = (1.6 + nextRand() * 2.8) * s
      const spread = (nextRand() - 0.5) * 1.6 * s
      const loft = (1.8 + nextRand() * 2.6) * s

      positions[i3] = x + (nextRand() - 0.5) * 0.15
      positions[i3 + 1] = y
      positions[i3 + 2] = z + (nextRand() - 0.5) * 0.15

      velocities[i3] = nx * forward + px * spread
      velocities[i3 + 1] = loft
      velocities[i3 + 2] = nz * forward + pz * spread

      ages[i] = 0
      lifetimes[i] = 0.55 + nextRand() * 0.65 * Math.min(2.0, s)
      scales[i] = (0.18 + nextRand() * 0.25) * Math.min(2.2, 0.7 + s * 0.4)
      alphas[i] = 0.9
      active++
    }
    return n
  }

  function step(dt) {
    if (!Number.isFinite(dt) || dt <= 0 || active === 0) return
    const drag = Math.exp(-0.85 * dt)
    let i = 0
    while (i < active) {
      const newAge = ages[i] + dt
      if (newAge >= lifetimes[i]) {
        // O(1) swap-remove with last active particle
        active--
        if (i < active) {
          const i3 = i * 3
          const last3 = active * 3
          positions[i3] = positions[last3]
          positions[i3 + 1] = positions[last3 + 1]
          positions[i3 + 2] = positions[last3 + 2]

          velocities[i3] = velocities[last3]
          velocities[i3 + 1] = velocities[last3 + 1]
          velocities[i3 + 2] = velocities[last3 + 2]

          ages[i] = ages[active]
          lifetimes[i] = lifetimes[active]
          scales[i] = scales[active]
          alphas[i] = alphas[active]
        }
        continue
      }

      const i3 = i * 3
      velocities[i3] *= drag
      velocities[i3 + 1] = (velocities[i3 + 1] + gravity * dt) * drag
      velocities[i3 + 2] *= drag

      positions[i3] += velocities[i3] * dt
      positions[i3 + 1] += velocities[i3 + 1] * dt
      positions[i3 + 2] += velocities[i3 + 2] * dt

      ages[i] = newAge
      alphas[i] = Math.max(0, 1.0 - newAge / lifetimes[i])
      i++
    }
  }

  function clear() {
    active = 0
  }

  return {
    maxParticles: capacity,
    positions,
    velocities,
    ages,
    lifetimes,
    scales,
    alphas,
    emitSplash,
    emitWaveSpray,
    step,
    clear,
    get activeCount() {
      return active
    },
  }
}

/**
 * Compute shoreline wetness in [0, 1] for wet rock/sand/character darkening.
 *
 * @param {number} worldY
 * @param {number} waterLevel
 * @param {number} [waveHeight=0.25]
 * @param {number} [bandHeight=0.6]
 * @returns {number}
 */
export function computeShoreWetness(worldY, waterLevel, waveHeight = 0.25, bandHeight = 0.6) {
  const span = Math.max(waveHeight + bandHeight, 1e-6)
  const raw = (worldY - waterLevel) / span
  const t = Math.min(1, Math.max(0, raw))
  return 1 - t * t * (3 - 2 * t)
}
