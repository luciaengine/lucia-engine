/**
 * Zero-allocation CPU wave height/normal sampler & multi-point buoyancy solver.
 *
 * Mirrors the 4-wave Gerstner displacement stack in `WATER_VERTEX_GLSL` so
 * floating hulls, buoys, and characters align with the rendered water surface.
 */

const TWO_PI = 6.28318530718
const GRAVITY = 9.81

function clamp(v, min, max) {
  return v < min ? min : v > max ? max : v
}

function smoothstep(edge0, edge1, x) {
  const t = clamp((x - edge0) / (edge1 - edge0), 0, 1)
  return t * t * (3 - 2 * t)
}

// The stack of WATER_VERTEX_GLSL: direction along and across the wind,
// wavelength (m), speed factor, steepness.
const WAVES = [
  [1, 0, 14.0, 1.0, 0.16],
  [0.85, 0.52, 8.5, 1.15, 0.12],
  [0.72, -0.69, 4.8, 1.3, 0.09],
  [-0.35, 0.93, 2.6, 1.45, 0.06],
]
// Displacement, tangent and binormal of one rest point. Reused between calls.
const wave = { dx: 0, dy: 0, dz: 0, tx: 1, ty: 0, tz: 0, bx: 0, by: 0, bz: 1 }

function gerstner(x, z, time, windX, windZ, amplitude) {
  wave.dx = wave.dy = wave.dz = wave.ty = wave.tz = wave.bx = wave.by = 0
  wave.tx = wave.bz = 1
  for (let i = 0; i < WAVES.length; i++) {
    const w = WAVES[i]
    const rx = windX * w[0] - windZ * w[1]
    const ry = windZ * w[0] + windX * w[1]
    const rl = Math.hypot(rx, ry) || 1.0
    const dx = rx / rl
    const dy = ry / rl
    const k = TWO_PI / w[2]
    const c = Math.sqrt(GRAVITY / k) * w[3]
    const s = w[4] * amplitude
    const f = k * (dx * x + dy * z - c * time)
    const a = s / k
    const cosF = Math.cos(f)
    const sinF = Math.sin(f)
    const sSin = s * sinF
    const sCos = s * cosF
    wave.tx += -dx * dx * sSin
    wave.ty += dx * sCos
    wave.tz += -dx * dy * sSin
    wave.bx += -dx * dy * sSin
    wave.by += dy * sCos
    wave.bz += -dy * dy * sSin
    wave.dx += dx * (a * cosF)
    wave.dy += a * sinF
    wave.dz += dy * (a * cosF)
  }
}

/**
 * Sample the 4-wave Gerstner height and analytical surface normal at (x, z, time).
 *
 * Writes `{ height, nx, ny, nz }` into `out` when provided (zero allocations),
 * or returns a new object if `out` is omitted.
 *
 * @param {number} x
 * @param {number} z
 * @param {number} time
 * @param {object} [options]
 * @param {number} [options.windSpeed=2.0]
 * @param {number[]|{x:number,y?:number,z?:number}} [options.windDir=[1, 0]]
 * @param {number} [options.waterLevel=0]
 * @param {number} [options.temperatureC=15]
 * @param {number[]|{x:number,y?:number,z?:number}} [options.flowDir]
 * @param {number} [options.flowSpeed=0]
 * @param {{ height: number, nx: number, ny: number, nz: number }|null} [out=null]
 * @returns {{ height: number, nx: number, ny: number, nz: number }}
 */
export function sampleWaveHeight(
  x,
  z,
  time,
  { windSpeed = 2.0, windDir = [1, 0], waterLevel = 0, temperatureC = 15, flowDir = null, flowSpeed = 0 } = {},
  out = null
) {
  const target = out ?? { height: 0, nx: 0, ny: 1, nz: 0 }

  // Dampen wave motion as water freezes below 0 C (mirrors WATER_VERTEX_GLSL)
  const iceFactor = smoothstep(0.0, -4.0, temperatureC)
  const liquidFactor = 1.0 - iceFactor * 0.92
  const windAmp = clamp(0.15 + Math.max(0, windSpeed) * 0.08, 0.12, 1.4) * liquidFactor

  let rawWx = 1.0
  let rawWy = 0.0
  if (Array.isArray(windDir)) {
    rawWx = Number.isFinite(windDir[0]) ? windDir[0] : 1.0
    rawWy = Number.isFinite(windDir[1]) ? windDir[1] : 0.0
  } else if (windDir && typeof windDir === 'object') {
    rawWx = Number.isFinite(windDir.x) ? windDir.x : 1.0
    // A Vector3 carries the horizontal second axis in z, a Vector2 in y.
    const wy = windDir.z ?? windDir.y
    rawWy = Number.isFinite(wy) ? wy : 0.0
  }
  const wLen = Math.hypot(rawWx, rawWy)
  const wDirX = wLen > 0.0001 ? rawWx / wLen : 1.0
  const wDirY = wLen > 0.0001 ? rawWy / wLen : 0.0

  let flowX = 0
  let flowZ = 0
  if (flowDir && flowSpeed) {
    const fx = Array.isArray(flowDir) ? (flowDir[0] ?? 0) : (flowDir.x ?? 0)
    const fy = Array.isArray(flowDir) ? (flowDir[1] ?? 0) : (flowDir.z ?? flowDir.y ?? 0)
    flowX = fx * flowSpeed * time
    flowZ = fy * flowSpeed * time
  }

  // The waves also move points sideways. Find the point of the rest plane
  // that ends up above (x, z), then read height and slope there.
  let sourceX = x
  let sourceZ = z
  for (let i = 0; i < 4; i++) {
    gerstner(sourceX - flowX, sourceZ - flowZ, time, wDirX, wDirY, windAmp)
    sourceX = x - wave.dx
    sourceZ = z - wave.dz
  }
  gerstner(sourceX - flowX, sourceZ - flowZ, time, wDirX, wDirY, windAmp)
  const { tx, ty, tz, bx, by, bz } = wave
  const dispY = wave.dy

  // Normal = normalize(cross(binormal, tangent))
  const cx = by * tz - bz * ty
  const cy = bz * tx - bx * tz
  const cz = bx * ty - by * tx
  const nLen = Math.hypot(cx, cy, cz)

  target.height = waterLevel + dispY
  if (nLen > 0.000001) {
    target.nx = cx / nLen
    target.ny = cy / nLen
    target.nz = cz / nLen
  } else {
    target.nx = 0
    target.ny = 1
    target.nz = 0
  }

  return target
}

/**
 * Create a zero-allocation buoyancy solver for floating bodies.
 *
 * Supports multi-point hull sampling (`body.points`) or center sampling,
 * updating `body.y`, `body.vy`, `body.pitch`, and `body.roll` in place.
 *
 * @param {object} [options]
 * @param {number} [options.waterLevel=0]
 * @param {number} [options.windSpeed=2.0]
 * @param {number[]} [options.windDir=[1, 0]]
 * @param {number} [options.damping=0.92]
 */
export function createBuoyancySolver({
  waterLevel = 0,
  windSpeed = 2.0,
  windDir = [1, 0],
  damping = 0.92,
} = {}) {
  const waveOpts = { waterLevel, windSpeed, windDir }
  const sample = { height: 0, nx: 0, ny: 1, nz: 0 }

  return {
    /**
     * Step a floating body forward by `dt` seconds at wave clock `time`.
     *
     * @param {object} body
     * @param {number} dt
     * @param {number} time
     */
    stepBody(body, dt, time) {
      if (!body) return body
      const safeDt = Number.isFinite(dt) && dt > 0 ? Math.min(dt, 0.1) : 0
      const bx = Number.isFinite(body.x) ? body.x : 0
      const bz = Number.isFinite(body.z) ? body.z : 0
      const draft = Number.isFinite(body.draft) ? body.draft : 0
      const stiffness = Number.isFinite(body.stiffness) ? body.stiffness : 18.0

      let targetY = waveOpts.waterLevel
      let nx = 0
      let ny = 1
      let nz = 0

      const points = body.points
      if (Array.isArray(points) && points.length > 0) {
        let sumH = 0
        let sumNx = 0
        let sumNy = 0
        let sumNz = 0
        const count = points.length
        for (let i = 0; i < count; i++) {
          const pt = points[i]
          const px = Array.isArray(pt) ? (pt[0] ?? 0) : (pt?.x ?? 0)
          const pz = Array.isArray(pt) ? (pt[1] ?? 0) : (pt?.z ?? pt?.y ?? 0)
          sampleWaveHeight(bx + px, bz + pz, time, waveOpts, sample)
          sumH += sample.height
          sumNx += sample.nx
          sumNy += sample.ny
          sumNz += sample.nz
        }
        targetY = sumH / count - draft
        const nLen = Math.hypot(sumNx, sumNy, sumNz)
        if (nLen > 0.000001) {
          nx = sumNx / nLen
          ny = sumNy / nLen
          nz = sumNz / nLen
        }
      } else {
        sampleWaveHeight(bx, bz, time, waveOpts, sample)
        targetY = sample.height - draft
        nx = sample.nx
        ny = sample.ny
        nz = sample.nz
      }

      let by = Number.isFinite(body.y) ? body.y : targetY
      let vy = Number.isFinite(body.vy) ? body.vy : 0

      if (safeDt > 0) {
        const accel = (targetY - by) * stiffness
        const dampFactor = Math.pow(clamp(damping, 0.01, 0.9999), safeDt * 60)
        vy = (vy + accel * safeDt) * dampFactor
        by += vy * safeDt

        const targetPitch = Math.atan2(nz, ny)
        const targetRoll = Math.atan2(-nx, ny)
        const alignRate = Math.min(1, safeDt * 8.0)
        const curPitch = Number.isFinite(body.pitch) ? body.pitch : 0
        const curRoll = Number.isFinite(body.roll) ? body.roll : 0
        body.pitch = curPitch + (targetPitch - curPitch) * alignRate
        body.roll = curRoll + (targetRoll - curRoll) * alignRate
      }

      body.y = by
      body.vy = vy
      return body
    },
  }
}
