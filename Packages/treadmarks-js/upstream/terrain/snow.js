import { clamp, hash } from './profiles.js'

// Constitutive parameters for the existing column solver. Keep the optional
// fracture data out of other soils and the original lightweight snow bed.
export function snowPack(options, kind) {
  if (options === undefined) return null
  const { cohesion = .54, density = 143, grain = .00043, clumpMaterial, onImpulse } = options ?? {}
  if (!options || typeof options !== 'object' || Array.isArray(options) || kind !== 'snow' ||
      !(cohesion >= 0 && cohesion <= 1 && density > 0 && grain > 0) ||
      !Number.isFinite(cohesion) || !Number.isFinite(density) || !Number.isFinite(grain) ||
      onImpulse !== undefined && typeof onImpulse !== 'function')
    throw RangeError('Expected snow cohesion in [0,1], positive bulk density and grain diameter')
  return {
    cohesion, density, clumpMaterial, onImpulse, shed: null, tick: 0, active: false, settled: 0, snowfall: 0,
    windX: 0, windZ: 0, speed: 0, accumulation: 0, weather: false,
    crest: { x: 0, y: 0, z: 0, height: 0, radius: 0, side: 0 },
    event: { position: [0, 0, 0], direction: [0, 0, 0], mass: 0, grain, looseness: 0 },
  }
}

export function snowWeather(bed, windX, windZ, accumulation) {
  const { pack } = bed
  if (!pack || !Number.isFinite(windX) || !Number.isFinite(windZ) || !Number.isFinite(accumulation) || accumulation < 0)
    throw RangeError('Weather needs a snow pack, finite wind and non-negative accumulation')
  if (windX === pack.windX && windZ === pack.windZ && accumulation === pack.accumulation) return
  pack.speed = Math.min(1, Math.hypot(windX, windZ) / 9)
  pack.windX = windX
  pack.windZ = windZ
  pack.accumulation = accumulation
  pack.weather = !!(pack.speed || accumulation)
  for (let l = 0; l < bed.levels.length; l++) {
    const g = bed.levels[l]
    const scale = .031 / (g.step * (Math.hypot(windX, windZ) || 1))
    g.upX = Math.round(-windX * scale)
    g.upZ = Math.round(-windZ * scale)
    if (pack.weather) for (let t = 0; t < g.trail.length; t++) if (g.trail[t]) {
      g.awake[t] = Math.max(1, g.awake[t])
      pack.active = true
    }
  }
}

// All columns nearest a seed share a failure time and strength. Warping
// the grain boundaries a little keeps the break from looking machine cut.
export function flake(x, z, seed, warp) {
  const u = 27 * x + 8 * z + .18 * warp
  const v = 39 * z - 11 * x + .24 * warp
  let nearest = 8, label = 0
  for (let b = -1; b <= 1; b++) for (let a = -1; a <= 1; a++) {
    const i = Math.floor(u) + a, j = Math.floor(v) + b
    const du = i + .16 + .68 * hash(i, j, seed + 28) - u
    const dv = j + .09 + .82 * hash(i, j, seed + 89) - v
    const d = du * du + dv * dv
    if (d < nearest) {
      nearest = d
      label = Math.floor(256 * hash(i, j, seed + 328))
    }
  }
  return label
}

// Weakly supported pieces of the lifted lip bridge the cut briefly. The
// low byte carries their direction, the high bit records first service.
// A 23-bit deadline comfortably exceeds the maximum tile queue length.
export function loadLip(g, k, row, s, pack) {
  const label = g.fabric[k]
  if (g.offset[k] < .0013 || !g.area[k] || g.split[k] && !s.striding) return
  const dx = g.x + (k % g.w) * g.step - s.ax, dz = g.z + row * g.step - s.az
  const cross = dz * s.dx - dx * s.dz
  const along = dx * s.dx + dz * s.dz
  // A planted heel holds its back wall until the load rolls forward.
  // Aim these pieces into the vacated heel cup. Broken sides keep
  // their original failure time and the shallower radial collapse.
  const heel = s.striding && along < -.68 * s.half && Math.abs(cross) < 1.29 * s.r
  if (heel ? (s.phase > .5 || label > 249 - pack.cohesion * 52) :
    (g.split[k] || label > 215 - pack.cohesion * 96)) return
  const end = heel ? along + .67 * s.half : (along - clamp(along, 0, s.distance)) * (s.r / s.half) ** 2
  const angle = Math.atan2(-s.dx * cross - s.dz * end, s.dz * cross - s.dx * end)
  // Codes 1..128 retain the existing full circle. The unused 127
  // codes store the direction of the steeper break behind the heel.
  const turn = heel ? 129 + Math.round((angle + Math.PI) * (126 / (2 * Math.PI))) :
    1 + (Math.round(angle * (128 / (2 * Math.PI))) & 127)
  const lag = 2 + Math.floor(pack.cohesion * (heel ? 1 + label % 6 : 4 + label % 16))
  g.split[k] = ((pack.tick + lag) & 0x7fffff) << 8 | turn
}

export function releaseLip(g, i, j, k, tick) {
  const code = g.split[k]
  const age = (tick - (code >>> 8)) & 0x7fffff
  if (age >= 0x400000) return -1
  g.split[k] = 0
  if (g.offset[k] < .0008 || !g.area[k]) return 0
  const direction = code & 255, heel = direction > 128
  const turn = heel ? (direction - 129) * (2 * Math.PI / 126) - Math.PI : (direction - 1) * (2 * Math.PI / 128)
  const span = ((heel ? .022 : .019) + .0013 * (g.fabric[k] % 19)) / g.step
  const u = i + Math.round(Math.cos(turn) * span), v = j + Math.round(Math.sin(turn) * span)
  if (u < 0 || v < 0 || u > g.n || v > g.m) return 0
  const q = v * g.w + u
  const drop = g.base[k] + g.offset[k] - g.base[q] - g.offset[q]
  if (drop < .006 || !g.area[q] || g.offset[q] > -.0013) return 0
  // The cut opens progressively. Release a coherent face as load comes
  // off its support, then keep the last redistribution inside exchange().
  if (age < 2) g.split[k] = code | 0x80000000
  if (!(code & 0x80000000) && drop > .011 && g.offset[k] > .0026)
    g.pack.shed?.(g, i, j, u, v, drop, g.fabric[k], heel)
  const moved = Math.min((heel ? .219 : .138) * drop, g.offset[k] * (heel ? .63 : .43)) * Math.min(g.area[k], g.area[q])
  g.offset[k] -= moved / g.area[k]
  g.offset[q] += moved / g.area[q]
  g.damage[k] = Math.max(.39, g.damage[k])
  g.damage[q] = Math.max(.28, g.damage[q])
  return q + 1
}

// Follow the loaded edge in material space. Only crossing a real bond
// can detach a plate. A stationary contact cannot repeatedly launch it.
// The solid tracer and the powder impulse share this measured origin.
export function readCrest(g, s, x, z) {
  const { crest } = g.pack, { w, step, fabric } = g
  if (s.distance >= .36 || s.speed < .28 || s.r < step) return
  const reach = Math.min(.029, s.r)
  const a = Math.round((x - g.x) / step), b = Math.round((z - g.z) / step)
  if (a < 0 || a > g.n || b < 0 || b > g.m) return
  const u = Math.round((x - g.x - s.distance * s.dx) / step)
  const v = Math.round((z - g.z - s.distance * s.dz) / step)
  const label = fabric[a + b * w]
  const split = u >= 0 && u <= g.n && v >= 0 && v <= g.m && fabric[u + v * w] !== label
  const flank = label & 1 ? -1 : 1
  let best = .003
  for (let j = -1; j <= 1; j++) for (let i = -2; i <= 2; i++) {
    const across = i * .51 * s.r, lead = j * .39 * reach
    const px = Math.round((x - g.x + lead * s.dx - across * s.dz) / step)
    const pz = Math.round((z - g.z + lead * s.dz + across * s.dx) / step)
    if (px < 0 || px > g.n || pz < 0 || pz > g.m) continue
    const k = pz * w + px, h = g.offset[k]
    const score = h * (1 + .117 * i * flank)
    if (score <= best || !g.area[k]) continue
    best = score
    crest.x = g.x + px * step
    crest.z = g.z + pz * step
    crest.side = Math.sign(i) || flank
    crest.height = h
  }
  if (split && label < 103 + 82 * g.pack.cohesion && crest.height > .014) {
    crest.radius = Math.min(.47 * crest.height, .61 * reach, .005 + (label % 13) * .00073) *
      clamp(g.pack.cohesion * 3.8) * clamp(s.speed)
  }
}

export function powderImpulse(bed) {
  const { pack, shape: s } = bed
  const { event, crest } = pack
  const { position, direction } = event
  // The contact is under the loaded nose. Launch above the original
  // surface or the lifted crest, including the terrain grade.
  position[0] = crest.x
  position[1] = crest.y
  position[2] = crest.z
  const burst = clamp(crest.radius / .016)
  const lift = (crest.height ? .271 : .46) + .38 * s.impact + .35 * Math.abs(s.slip) + .18 * burst
  const side = .34 * (s.steer + .15 * s.side) + .83 * burst * crest.side
  const scale = 1 / Math.sqrt(1 + side * side + lift * lift)
  direction[0] = (-s.dx - side * s.dz) * scale
  direction[1] = lift * scale
  direction[2] = (-s.dz + side * s.dx) * scale
  event.looseness = clamp(1 - .78 * pack.cohesion + .18 * s.impact + .15 * Math.abs(s.slip))
  // Optical tracer fraction of the displaced bulk, never an extra deposit.
  event.mass = bed.entrained * pack.density * event.looseness * (.019 + .058 * clamp(s.speed / 4) + .026 * burst)
  pack.onImpulse(event)
}

// Settlement of the extra thickness relative to the surrounding blanket.
// The host already accounts for the uniform rise of undisturbed ground.
// Save the signed external contribution separately from internal transfers.
export function bury(g, i, j, k, amount, speed) {
  const h = g.offset[k], stress = g.pressure[k], scar = g.damage[k]
  if (!(h || stress || scar) || !g.area[k]) return 0
  let lee = 0
  if (speed) {
    const u = clamp(i + g.upX, 0, g.n), v = clamp(j + g.upZ, 0, g.m)
    const p = v * g.w + u
    lee = clamp((g.base[p] + g.offset[p] - g.base[k] - h) / .026)
  }
  const cover = amount * (.74 + speed * 2.85 * lee)
  const next = h < 0 ? Math.min(0, h + cover) : Math.max(0, h - amount * (.135 + .118 * speed + .232 * clamp(h / .012)))
  g.offset[k] = next
  const change = g.offset[k] - h
  g.imported[k] += change
  g.pressure[k] = Math.max(0, stress - 24 * cover)
  g.damage[k] = Math.max(0, scar - 32 * cover)
  if (next === 0) g.split[k] = 0
  return Math.abs(change) + (stress - g.pressure[k] + scar - g.damage[k]) * .01
}
