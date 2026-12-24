import { clamp } from './field.js'
const { sin, cos, abs, sqrt, floor, PI, exp, min, max, atan2, hypot } = Math
const hash = (i) => {
  const s = sin(i * 127.1 + 11.7) * 43758.5453
  return s - floor(s)
}
const smooth = (t) => t * t * (3 - 2 * t)
// Formations map each chart straight onto their final shape. The same function
// drives the mesh and the painted stone, so bedding stays level and grain never
// stretches along a bent or tapered body.
export function chart(face, u, v, out) {
  switch (face) {
    case 0:
      return out.set(1, v, -u)
    case 1:
      return out.set(-1, v, u)
    case 2:
      return out.set(u, 1, -v)
    case 3:
      return out.set(u, -1, v)
    case 4:
      return out.set(u, v, 1)
    default:
      return out.set(-u, v, -1)
  }
}
const joints = (x, seed) => {
  // Uneven vertical joints between buttresses, narrow against the blocks.
  const q = x * 3.7 + 0.75 * sin(3.1 * x + seed) + 0.3 * sin(7.3 * x)
  const i = floor(q),
    f = q - i
  const step = clamp(f * 3.2)
  const here = hash(i + seed),
    before = hash(i - 1 + seed)
  return { block: before + (here - before) * step, gap: exp(-((min(f, 1 - f) * 9) ** 2)) * (0.25 + 0.75 * hash(floor(q + 0.5) + 5 + seed)) }
}
// Hard and soft beds stand out and weather back at the same level everywhere.
export const beds = (y, seed) => {
  const q = y * 9 + 0.35 * sin(y * 7 + seed),
    i = floor(q),
    f = q - i
  const a = hash(i * 3 + seed),
    b = hash(i * 3 + 3 + seed)
  return a + (b - a) * smooth(clamp((f - 0.72) * 3.6))
}

export function wall(c, seed, out) {
  const x = c.x * 1.1
  const j = joints(x, seed)
  // The rim steps down from block to block, more toward the ends.
  const crest = 1 - 0.2 * j.block - 0.16 * abs(c.x) ** 3 - 0.05 * j.gap
  const y = ((c.y + 1) / 2) * crest
  const bed = beds(y, seed)
  const front = c.z > 0 ? c.z : c.z * 0.35
  const foot = exp(-y * 7)
  const relief = 0.2 * j.block + 0.1 * (bed - 0.5) - 0.11 * j.gap * (1 - 0.4 * foot) + 0.13 * foot - 0.12 * y
  out.set(
    x * (1 + 0.03 * (bed - 0.5) * abs(c.x) ** 4),
    y,
    front * (0.24 + relief + 0.03 * sin(9 * x + 5 * y) + 0.02 * sin(23 * x - 11 * y)),
  )
  out.gap = j.gap * (c.z > 0 ? 1 : 0)
  return out
}

export function span(c, seed, out) {
  // Angle runs from one abutment over the opening to the other.
  // The square section is rounded, more at the free top than at the ground.
  const round = 0.62 - 0.22 * c.x ** 4,
    across = c.z * sqrt(1 - round * c.y * c.y * 0.5)
  const t = (c.x * PI) / 2,
    y = (c.y * sqrt(1 - round * c.z * c.z * 0.5) + 1) / 2
  const inner =
    (0.6 + 0.05 * sin(2.2 * t + seed) + 0.03 * sin(5 * t + 1.7 * seed)) * (1 - 0.13 * smooth(clamp(abs(t) - 0.75)))
  const n = 3.4
  const outer =
    ((1.02 + 0.09 * sin(1.1 * t + 0.6) + 0.035 * sin(6 * t + seed)) *
      (1 + 0.16 * smooth(clamp(abs(t) - 0.5)))) /
    (abs(sin(t)) ** n + abs(cos(t)) ** n) ** (1 / n)
  const r = inner + (outer - inner) * y
  const py = max(0, cos(t) * r)
  // Both feet spread into an uneven, buttressed toe.
  const toe = exp(-py * 6),
    lump = 0.5 + 0.5 * sin(3.1 * c.y + 4.3 * c.z + 2 * sin(t) + seed)
  const px = sin(t) * r * (1 + toe * (0.13 * lump * (y > 0.5 ? 1 : -0.6) * abs(2 * y - 1)))
  const bed = beds(py * 1.05, seed)
  const ledge = 1 + 0.13 * (bed - 0.5)
  out.set(
    px * (1 + 0.05 * (bed - 0.5)),
    py,
    across * (0.27 + 0.1 * abs(sin(t)) ** 2 + toe * (0.05 + 0.13 * lump)) * ledge * (1 + 0.1 * sin(3 * px + seed) + 0.05 * sin(9 * px + 6 * py)),
  )
  out.gap = 0
  return out
}

// Calcite column with a flared foot, drip rings and a blunt tip.
export function drip(c, seed, out, hanging) {
  const cap = c.y >= 1,
    base = c.y <= -1
  const edge = cap || base ? min(1, max(abs(c.x), abs(c.z))) : 1
  const a = atan2(c.z, c.x)
  const y = cap ? 0.95 + 0.05 * sqrt(max(0, 1 - edge * edge)) : base ? 0 : ((c.y + 1) / 2) ** 0.9 * 0.95
  const taper = hanging ? 0.1 + 0.62 * (1 - y) ** 1.25 : 0.24 + 0.4 * (1 - y) ** 0.8
  const r =
    (taper + (hanging ? 0.5 : 0.42) * exp(-y * 11)) *
    (1 + 0.07 * sin(21 * y + seed + 0.6 * sin(2 * a)) + 0.05 * sin(3 * a + 5 * y + seed) + 0.03 * sin(7 * a - seed)) *
    (cap ? 1 : 1 - 0.16 * clamp((y - 0.86) * 11) ** 2) *
    edge *
    (cap ? 0.84 : 1)
  out.set(cos(a) * r, y, sin(a) * r)
  out.gap = 0
  return out
}

export function ceiling(c, seed, out) {
  const x = c.x,
    z = c.z
  const shrink = 1 - 0.07 * sin(5 * atan2(z, x) + seed) - 0.12 * (hypot(x, z) > 1 ? hypot(x, z) - 1 : 0)
  out.set(
    x * shrink,
    c.y * (0.5 + 0.14 * sin(4 * x + seed) + 0.12 * sin(5 * z - seed) + 0.06 * sin(11 * x + 9 * z)),
    z * shrink,
  )
  return out
}
