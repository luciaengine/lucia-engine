import { random } from '../../rules.js'
import { stoneField, clamp } from '../field.js'
const { sin, cos, sqrt, hypot, PI, floor, max, min, abs, atan2 } = Math
export const golden = 2.399963

// The painted pages are laid out as three columns by two rows. The first row
// holds crystal faces, crystal tips and a second mineral, the last row the host.
export const page = { side: 0, tip: 1, second: 2, host: 3 }

// Host stone: an angular block from the shared rock field, squashed to a base.
export function hostField(p, squash = 0.5) {
  const { sample, noise } = stoneField(p)
  const s = {}
  return {
    noise,
    at(d, out) {
      sample(d, s)
      const k = min(1.25, s.radius) * (1 + 0.05 * noise(d.x * 3, d.y * 3, d.z * 3, 3))
      out.set(d.x * k, (d.y < 0 ? -0.34 * Math.tanh((-d.y * k) / 0.34) : d.y * k) * squash, d.z * k)
      return s
    },
  }
}

// Rounded aggregates share one field between the mesh and its painted maps.
export function moundField(p, count, [low, high]) {
  const rng = random(p.seed + 401)
  const knobs = Array.from({ length: count }, (_, i) => {
    const y = 1 - (2 * (i + 0.5)) / count,
      r = sqrt(1 - y * y),
      a = i * golden + 0.7 * rng()
    return [cos(a) * r, y + 0.1 * (rng() - 0.5), sin(a) * r, low + (high - low) * rng() ** 1.6, rng()]
  })
  return (x, y, z, out) => {
    let best = 0,
      next = 0
    out.id = 0
    for (const [a, b, c, size, id] of knobs) {
      const q = 1 - ((x - a) ** 2 + (y - b) ** 2 + (z - c) ** 2) / (size * size)
      if (q <= 0) continue
      const h = size * sqrt(q) * 0.72
      if (h > best) {
        next = best
        best = h
        out.id = id
        out.q = q
        out.x = (x - a) / size
        out.y = (y - b) / size
        out.z = (z - c) / size
      } else if (h > next) next = h
    }
    out.height = best
    // Zero in the crease between two knobs and one on their domes.
    out.crease = best ? clamp((best - next) / (0.16 * high)) : 0
    return best
  }
}

// Water-worn metal: hollows and lumps without any sharp edge.
export function nuggetField(p) {
  const { noise } = stoneField(p)
  return (x, y, z, out) => {
    const big = noise(x, y, z, 1.25),
      mid = noise(x + 3, y, z, 2.7),
      small = noise(x, y + 5, z, 6)
    const dent = clamp(-mid * 2.4 - 0.35)
    out.height = big * 0.3 + mid * 0.1 + small * 0.035 - 0.09 * dent
    out.crease = clamp(1 - 0.75 * dent + small * 0.5)
    return out.height
  }
}

// The outline of a nodule or geode around its cut face.
export function outline(p, amount = 1) {
  const rng = random(p.seed + 87)
  const waves = Array.from({ length: 5 }, (_, i) => [(0.075 * amount) / (1 + 0.7 * i), i + 2, rng() * 2 * PI])
  return (a) => waves.reduce((r, [k, f, phase]) => r + k * sin(f * a + phase), 1)
}
// Map a square to a disc so that its border lands on the rim.
export function disc(u, v, out) {
  if (!u && !v) return ((out.r = 0), (out.a = 0), out)
  if (abs(u) > abs(v)) {
    out.r = abs(u)
    out.a = (PI / 4) * (v / u) + (u < 0 ? PI : 0)
  } else {
    out.r = abs(v)
    out.a = PI / 2 - (PI / 4) * (u / v) + (v < 0 ? PI : 0)
  }
  return out
}
export { random, clamp, sin, cos, sqrt, hypot, PI, floor, max, min, abs, atan2 }
