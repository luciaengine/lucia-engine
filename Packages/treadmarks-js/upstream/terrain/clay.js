import { DataTexture, LinearFilter, LinearMipmapLinearFilter, RepeatWrapping, Vector4 } from 'three'
import { clamp, hash, smooth } from './profiles.js'
import { complete } from './stages.js'

// Repeatable warped clay plates. Cracks are cut into the same height
// that supplies the tangent slopes, the pore colour and the fissure mask.
export const clayCrust = seed => complete(crustStages(seed))

export function * crustStages(seed) {
  const size = 512, mask = size - 1
  const pixels = new Uint8Array(size * size * 4)
  const relief = new Float32Array(size * size)
  function noise(x, z, period, salt) {
    const i = Math.floor(x), j = Math.floor(z)
    const u = smooth(0, 1, x - i), v = smooth(0, 1, z - j)
    const x0 = i & (period - 1), x1 = i + 1 & (period - 1)
    const z0 = j & (period - 1), z1 = j + 1 & (period - 1)
    return (hash(x0, z0, salt) * (1 - u) + hash(x1, z0, salt) * u) * (1 - v) +
      (hash(x0, z1, salt) * (1 - u) + hash(x1, z1, salt) * u) * v - .5
  }
  function plates(j) {
    for (let i = 0, k = j * size; i < size; i++, k++) {
      const u = i / size, v = j / size
      const pore = hash(i, j, seed) - .5
      const bed = noise(u * 8, v * 8, 8, seed + 1)
      const grit = noise(u * 128, v * 128, 128, seed + 6)
      const x = u * 16 + .53 * bed + .158 * noise(u * 64, v * 64, 64, seed + 2) + .049 * grit
      const z = v * 16 + .37 * noise(u * 16, v * 16, 16, seed + 4) + .096 * noise(u * 128, v * 128, 128, seed + 5)
      let first = 5, second = 5, mineral = 0
      for (let b = -1; b <= 1; b++) for (let a = -1; a <= 1; a++) {
        const col = Math.floor(x) + a, row = Math.floor(z) + b
        const dx = x - col - .12 - .76 * hash(col & 15, row & 15, seed + 23)
        const dz = z - row - .12 - .76 * hash(col & 15, row & 15, seed + 29)
        const d = dx * dx + dz * dz
        if (d < first) {
          second = first
          first = d
          mineral = hash(col & 15, row & 15, seed + 41)
        } else second = Math.min(second, d)
      }
      const distance = Math.sqrt(second) - Math.sqrt(first)
      const trace = smooth(.077, .003, distance) * smooth(-.24, .17, bed + .51 * (mineral - .5))
      const silt = .38 * pore + .324 * grit + .234 * (mineral - .5) + .306 * bed
      relief[k] = .42 * silt - .451 * trace + .081 * smooth(.18, .05, distance)
      pixels[k * 4 + 2] = 255 * clamp(.5 + silt)
      pixels[k * 4 + 3] = 255 * (1 - trace)
    }
  }
  for (let j = 0; j < size; j++) { plates(j); if (j % 8 === 7) yield }
  for (let j = 0, k = 0; j < size; j++) for (let i = 0; i < size; i++, k++) {
    const dx = relief[j * size + (i - 1 & mask)] - relief[j * size + (i + 1 & mask)]
    const dz = relief[(j - 1 & mask) * size + i] - relief[(j + 1 & mask) * size + i]
    pixels[k * 4] = clamp(.5 + dx) * 255
    pixels[k * 4 + 1] = clamp(.5 + dz) * 255
  }
  const map = new DataTexture(pixels, size, size)
  map.name = 'Treadmarks aggregate'
  map.wrapS = map.wrapT = RepeatWrapping
  map.generateMipmaps = true
  map.minFilter = LinearMipmapLinearFilter
  map.magFilter = LinearFilter
  // The ground is nearly always seen at a flat angle. An isotropic mip
  // averages along the short axis too and leaves only horizontal streaks.
  map.anisotropy = 8
  map.needsUpdate = true
  return map
}

// Four contact slots can each have two outward-travelling rings.
// Keep the older ring at the release point as the next lug lifts.
// No water is added to the column solver by this optical effect.
export function wakes(origin) {
  const interval = .168, duration = 2 * interval
  const waves = Array.from({ length: 8 }, () => new Vector4(0, 0, 1, 0))
  return {
    waves, duration, impactDuration: .98, active: false,
    strike(s, slot) {
      const hit = s.type === 'body' && s.impact > 0
      const rolling = s.type === 'tyre' || s.type === 'body' && s.distance > 0
      if (!s.load || !hit && (!rolling || s.speed < .04)) return
      const w = waves[slot & 3]
      if (w.z < interval && !hit) return
      this.active = true
      waves[4 + (slot & 3)].copy(w)
      // Negative strength selects the longer-lived impact envelope. Keep
      // the original eight vectors and the original wheel pulse shape.
      if (hit) w.set(s.x - origin.x, s.z - origin.z, 0, -3.7 * clamp(s.impact * s.load))
      else w.set(s.x - origin.x - s.dx * s.half, s.z - origin.z - s.dz * s.half, 0,
        clamp((.18 * s.speed + .43 * Math.abs(s.slip)) * s.load))
    },
    // Two pairs of short pulses for rain. Leave slots 2/3 and their
    // histories alone: they carry the longer stone impact through the spray.
    rain(x, z, radius) {
      const i = waves[0].z >= waves[1].z ? 0 : 1
      if (waves[i].z < .096) return
      waves[i + 4].copy(waves[i])
      waves[i].set(x - origin.x, z - origin.z, 0, clamp(220 * radius, .24, .95))
      this.active = true
    },
    shift(dx, dz) {
      for (let i = 0; i < waves.length; i++) {
        waves[i].x += dx
        waves[i].y += dz
      }
    },
    advance(dt) {
      this.active = false
      for (let i = 0; i < waves.length; i++) {
        waves[i].z = Math.min(1, waves[i].z + dt)
        if (waves[i].z < 1) this.active = true
      }
    },
    reset() {
      this.active = false
      for (let i = 0; i < waves.length; i++) waves[i].set(0, 0, 1, 0)
    },
  }
}
