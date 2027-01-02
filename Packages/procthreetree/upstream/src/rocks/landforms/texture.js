import { Color } from 'three'
import { random } from '../../random.js'
import { stoneKind } from './catalog.js'

const { abs, floor, max, min, sqrt } = Math
const clamp = (x) => (x < 0 ? 0 : x > 1 ? 1 : x)
const mix = (a, b, t) => a + (b - a) * t
const smooth = (t) => t * t * (3 - 2 * t)
const rgb = (hex) => new Color(hex).convertLinearToSRGB().toArray()

// A square of bare stone that repeats without a seam in both directions. Every noise
// lattice wraps at the edge, and x and y count from 0 to 1 over the square.
function tileNoise(seed) {
  const rng = random(seed + 90481)
  const table = Float32Array.from({ length: 8192 }, () => rng())
  const at = (i, j, salt) => table[(i * 127 + j * 2521 + salt * 733) & 8191]
  const wrap = (i, n) => ((i % n) + n) % n
  function noise(x, y, nx, ny, salt) {
    x *= nx
    y *= ny
    const i = floor(x),
      j = floor(y),
      u = smooth(x - i),
      v = smooth(y - j)
    const a = wrap(i, nx),
      b = wrap(i + 1, nx),
      c = wrap(j, ny),
      d = wrap(j + 1, ny)
    return 2 * mix(mix(at(a, c, salt), at(b, c, salt), u), mix(at(a, d, salt), at(b, d, salt), u), v) - 1
  }
  function fbm(x, y, n, octaves, salt) {
    let sum = 0,
      w = 0.5
    for (let o = 0; o < octaves; o++) {
      sum += w * noise(x, y, n << o, n << o, salt + o)
      w *= 0.55
    }
    return sum
  }
  // Distance to the closest and the next point, and a fixed number for the closest one.
  const found = { near: 0, next: 0, id: 0, slope: 0 }
  function points(x, y, nx, ny, salt) {
    x *= nx
    y *= ny
    const i = floor(x),
      j = floor(y)
    let near = 9,
      next = 9
    for (let a = -1; a <= 1; a++)
      for (let b = -1; b <= 1; b++) {
        const u = wrap(i + a, nx),
          v = wrap(j + b, ny)
        const dx = i + a + at(u, v, salt) - x,
          dy = j + b + at(u, v, salt + 1) - y
        const d = dx * dx + dy * dy
        if (d < near) {
          next = near
          near = d
          found.id = at(u, v, salt + 2)
          found.slope = dx * (at(u, v, salt + 3) - 0.5) + dy * (at(u, v, salt + 4) - 0.5)
        } else if (d < next) next = d
      }
    found.near = sqrt(near)
    found.next = sqrt(next)
    return found
  }
  return { noise, fbm, points }
}

/** Colour, height, occlusion and roughness of the stone. `createMaps` adds the normals. */
export function paintLandform(p, _field, _tint, { n, albedo, orm, height }) {
  const { noise, fbm, points } = tileNoise(p.seed)
  const kind = stoneKind(p)
  const base = rgb(p.matrix),
    pale = rgb(p.mineral)
  const g = Math.max(1, Math.round(p.grain * 2)) / 2
  const k = (f) => Math.max(1, Math.round(f * g))
  const calm = 1 - 0.5 * p.roundness
  for (let j = 0, i = 0; j < n; j++)
    for (let m = 0; m < n; m++, i++) {
      const x = (m + 0.5) / n,
        y = (j + 0.5) / n
      const broad = fbm(x, y, 2, 3, 1),
        mid = fbm(x, y, k(9), 3, 11),
        grit = noise(x, y, k(150), k(150), 21),
        sand = noise(x, y, k(310), k(310), 22)
      let amount = 0.3,
        light = 0,
        h = 0,
        pit = 0,
        crack = 0,
        gloss = 0
      // Hairline cracks run along the borders of uneven cells and fade out in places.
      const c = points(x + 0.03 * mid, y + 0.03 * broad, 4, 4, 31)
      const fade = clamp(0.25 + 1.6 * noise(x, y, 3, 3, 41))
      crack = clamp(1 - (c.next - c.near) * 26) * fade * p.fractures
      const plane = c.slope
      switch (kind) {
        case 'granite': {
          const f = points(x, y, k(70), k(70), 51),
            fleck = f.id
          const speck = clamp((0.62 - f.near) * 3)
          amount = fleck > 0.55 ? 0.95 * speck : fleck > 0.3 ? 0.35 : 0.1
          light = fleck < 0.16 ? -0.45 * speck : 0.05 * grit
          gloss = fleck > 0.85 ? 0.15 : 0
          h = 0.1 * mid + 0.05 * speck * (fleck - 0.4) + 0.03 * grit + 0.12 * plane
          break
        }
        case 'basalt': {
          const f = points(x, y, k(46), k(46), 51)
          const hole = f.id < 0.45 ? clamp(1 - f.near / (0.1 + 0.28 * f.id)) : 0
          pit = hole * (0.25 + p.pores)
          amount = 0.25 + 0.3 * broad + 0.2 * mid
          light = 0.07 * grit + 0.05 * sand
          h = 0.14 * mid + 0.05 * grit + 0.14 * plane
          break
        }
        case 'limestone': {
          const f = points(x + 0.02 * mid, y, k(20), k(26), 51)
          pit =
            clamp(1 - f.near / (0.06 + 0.42 * f.id ** 3)) *
            p.pores *
            (f.id > 0.6 ? 1 : 0) *
            clamp(0.5 + 2 * broad)
          amount = clamp(0.5 + 0.7 * broad + 0.3 * mid)
          light = 0.05 * mid + 0.04 * grit
          h = 0.2 * mid + 0.04 * grit + 0.05 * plane
          break
        }
        case 'slate': {
          // Cleavage shows as long thin flakes that end in small steps.
          const run = noise(x + 0.02 * mid, y, k(26), k(3), 51) + 0.6 * noise(x, y, k(64), k(5), 52)
          const flake = floor((run + 1.6) * 3.2)
          amount = clamp(0.25 + 0.22 * run + 0.5 * broad)
          light = 0.055 * ((flake * 0.37) % 1) - 0.03 + 0.03 * grit
          h = 0.11 * ((run + 1.6) * 3.2 - flake) + 0.06 * flake * 0.3 + 0.06 * mid + 0.02 * grit
          gloss = 0.1
          break
        }
        default: {
          // Sandstone: thin courses that wander, loose grains and small hollows.
          const wander = y + 0.012 * broad + 0.005 * mid
          const course = noise(0.5, wander, 1, k(20), 51) * 0.6 + noise(x, wander, 2, k(52), 52) * 0.5
          const band = noise(x, wander, 1, 6, 53)
          const f = points(x, y, k(26), k(38), 54)
          pit = clamp(1 - f.near / (0.12 + 0.24 * f.id)) * p.pores * (f.id > 0.6 ? 1 : 0)
          amount = clamp(0.42 + p.layers * (0.3 * course + 0.34 * band) + 0.35 * broad)
          light = 0.06 * grit + 0.05 * sand + 0.05 * mid
          h = 0.13 * course * p.layers + 0.13 * mid + 0.05 * grit + 0.03 * sand + 0.09 * plane
        }
      }
      const lichen =
        clamp((fbm(x, y, 7, 4, 61) + 0.18 * grit - 0.2 + 0.25 * (p.lichen - 0.5)) * 7) * p.lichen
      const stain = clamp(0.5 + 1.2 * fbm(x, y, 3, 3, 71)) * 0.16
      const shadow = clamp(0.75 * pit + 0.8 * crack)
      const level = clamp(0.56 + p.relief * calm * (h - 0.2 * pit - 0.16 * crack) + 0.03 * lichen)
      height[i] = level
      const shade = (1 + light + 0.28 * (level - 0.56)) * (1 - 0.5 * shadow)
      for (let q = 0; q < 3; q++) {
        const stone =
          mix(base[q], pale[q], clamp(amount)) *
          (1 - stain * (kind === 'sandstone' ? 0.6 + 0.3 * q : 0.8))
        albedo[i * 4 + q] =
          255 * min(1, mix(stone * shade, [0.56, 0.57, 0.42][q] * (0.9 + 0.25 * grit), 0.55 * lichen))
      }
      albedo[i * 4 + 3] = 255
      orm[i * 4] = 255 * (1 - 0.75 * shadow)
      orm[i * 4 + 1] =
        255 * clamp(max(0.14, p.roughness - gloss + 0.06 * grit + 0.15 * lichen + 0.12 * pit))
      orm[i * 4 + 2] = 0
      orm[i * 4 + 3] = 255 * level
    }
}
