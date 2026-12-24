import { v, up, polar, shift, shade, mix, colour, turn, pi, tau, clamp, origin } from './brush.js'
const { sin, cos, abs, floor, hypot, max, min, ceil } = Math
const hash = (a, b, c) => {
  const s = sin(a * 127.1 + b * 311.7 + c * 74.7) * 43758.5453
  return s - floor(s)
}

// Overlapping leaves on a clipped surface, seen from outside. Returns the light and
// height of the topmost leaf, or the dark gap between them.
export function leafCarpet(seed, count, width) {
  return (u, t) => {
    const x = u * count,
      y = t * count,
      ix = floor(x),
      iy = floor(y)
    let best = -1,
      light = 0.42,
      height = 0.2
    for (let j = iy - 1; j <= iy + 1; j++)
      for (let i = ix - 1; i <= ix + 1; i++)
        for (let k = 0; k < 2; k++) {
          const a = (i + count) % count,
            b = (j + count) % count
          const order = hash(a, b, k * 3 + seed)
          if (order < best) continue
          const spin = hash(a, b, k * 5 + 1 + seed) * tau,
            dx = x - i - hash(a, b, k * 7 + 2 + seed),
            dy = y - j - hash(a, b, k * 11 + 4 + seed)
          const along = dx * cos(spin) + dy * sin(spin),
            across = dy * cos(spin) - dx * sin(spin)
          const d = hypot(along / 0.78, across / (0.78 * width))
          if (d > 1) continue
          best = order
          const vein = 1 - min(1, abs(across) / (0.1 * width + 0.02))
          light = 0.62 + 0.36 * order + 0.1 * (across > 0 ? 1 : -1) + 0.08 * vein - 0.2 * d ** 6
          height = 0.3 + 0.5 * order + 0.1 * (1 - d) - 0.05 * vein
        }
    return [light, height]
  }
}

export function clipped(b) {
  const {
    stem,
    patch,
    blade,
    base,
    accent,
    varied,
    rng,
    random,
    phase,
    close,
    m: { form: f, width: w },
  } = b
  // One leaf is six triangles, so the shell can carry thousands of small ones.
  const leaf = (pt, n, length, width, lift) => {
    const a = rng() * tau
    const side = (abs(n.y) > 0.8 ? v(1, 0, 0) : up).clone().cross(n).normalize(),
      other = n.clone().cross(side)
    // The shell under the leaves is slightly uneven, so follow it.
    pt.addScaledVector(n, lump(pt))
    const d = side.multiplyScalar(cos(a)).addScaledVector(other, sin(a)).addScaledVector(n, lift).normalize()
    blade(pt, d, length, 0, width, varied(mix(base, accent, 0.12 + 0.5 * rng()), 0.5), {
      axis: n,
      rows: 3,
      cols: 1,
      tile: 2,
      arch: length * 0.08,
      power: 0.6,
      minRows: 2,
      minCols: 1,
      fine: rng() > 0.3,
      paint: (t, x, c) => shade(c, 1.1),
    })
  }
  const lump = (p) => 0.012 * (sin(p.x * 9 + phase) + sin(p.y * 11 + p.z * 7) + sin(p.z * 13 - p.x * 5))
  // Small panels keep the painted leaves near life size on every form.
  const panel = (n, point, tone) => {
    // Every panel faces outward, which keeps its shadows on the correct side.
    const [p, normal] = point(0.5, 0.5)
    const du = point(0.6, 0.5)[0].sub(p),
      dt = point(0.5, 0.6)[0].sub(p)
    const flip = du.cross(dt).dot(normal) < 0
    patch(
      n,
      n,
      1,
      (u, t) => {
        const [pt, normal] = point(flip ? 1 - u : u, t)
        return [pt.addScaledVector(normal, lump(pt)), shade(mix(base, accent, 0.2), tone(pt))]
      },
      { minRows: 2, minCols: 2 },
    )
  }
  const n = close ? 6 : 3
  if (f === 'lawn') return lawn(b)
  if (f === 'hedge') {
    const half = v(w, 0.48, 0.33),
      round = 0.055
    const surface = (axis, sign, x, y) => {
      const p = axis === 0 ? v(sign * half.x, y, x) : axis === 1 ? v(x, sign * half.y, y) : v(x, y, sign * half.z)
      const inner = v(
        max(round - half.x, min(half.x - round, p.x)),
        max(round - half.y, min(half.y - round, p.y)),
        max(round - half.z, min(half.z - round, p.z)),
      )
      const normal = p.sub(inner).normalize()
      return [inner.addScaledVector(normal, round).add(v(0, half.y, 0)), normal]
    }
    const faces = [
      [2, 1, half.x, half.y],
      [2, -1, half.x, half.y],
      [1, 1, half.x, half.z],
      [0, 1, half.z, half.y],
      [0, -1, half.z, half.y],
    ]
    let area = 0
    for (const [, , x, y] of faces) area += x * y
    for (const [axis, sign, x, y] of faces) {
      const nx = max(1, Math.round((2 * x) / 0.42)),
        ny = max(1, Math.round((2 * y) / 0.42))
      for (let i = 0; i < nx; i++)
        for (let j = 0; j < ny; j++)
          panel(
            n + 1,
            (u, t) => surface(axis, sign, x * ((2 * (i + u)) / nx - 1), y * ((2 * (j + t)) / ny - 1)),
            (p) => 0.72 + 0.34 * clamp(p.y / 0.96),
          )
      const leaves = Math.round(((close ? 4200 : 2350) * x * y) / area)
      for (let k = 0; k < leaves; k++) {
        const [pt, normal] = surface(axis, sign, x * random(), y * random())
        leaf(pt, normal, 0.034 + 0.016 * rng(), 0.0125, 0.2 + 0.5 * rng())
      }
    }
    return
  }
  const ball = f === 'ball'
  stem(origin, v(0, ball ? 0.64 : 0.93, 0), 0.036, ball ? 0.026 : 0.014, colour('#654734'), { cols: 9 })
  if (ball) {
    const centre = v(0, 0.66, 0)
    const cube = [v(1, 0, 0), v(-1, 0, 0), v(0, 1, 0), v(0, -1, 0), v(0, 0, 1), v(0, 0, -1)]
    for (const axis of cube) {
      const side = (axis.y ? v(1, 0, 0) : up).clone(),
        other = axis.clone().cross(side)
      for (let i = 0; i < 4; i++)
        panel(
          n + 2,
          (u, t) => {
            const d = axis
              .clone()
              .addScaledVector(side, Math.tan((((i % 2) + u - 1) * pi) / 4))
              .addScaledVector(other, Math.tan(((floor(i / 2) + t - 1) * pi) / 4))
              .normalize()
            return [shift(centre, d, w), d]
          },
          (p) => 0.7 + 0.36 * clamp((p.y - 0.3) / 0.7),
        )
    }
    const leaves = close ? 3300 : 1950
    for (let j = 0; j < leaves; j++) {
      const y = 1 - (2 * (j + 0.5)) / leaves,
        d = polar(j * turn, Math.sqrt(1 - y * y), y)
      leaf(shift(centre, d, w * 0.995), d, 0.03 + 0.012 * rng(), 0.0115, 0.2 + 0.5 * rng())
    }
    return
  }
  // A ribbon of clipped yew that winds up the stem and thins toward the top.
  const turns = 3.35
  const place = (t, a) => {
    const spin = phase + tau * turns * t,
      out = polar(spin)
    const r = (0.115 - 0.055 * t) * min(1, (t + 0.004) * 26) ** 0.5 * min(1, (1.004 - t) * 26) ** 0.5
    const n = out.multiplyScalar(cos(a)).addScaledVector(up, sin(a))
    return [shift(polar(spin, w * (1 - 0.86 * t), 0.15 + 0.79 * t), n, r), n]
  }
  // Even spacing along the ribbon, although each turn is shorter than the last.
  const along = (s) => (1 - Math.sqrt(1 - s * (1 - 0.14 ** 2))) / 0.86
  const steps = 13
  for (let i = 0; i < steps; i++)
    for (let j = 0; j < 2; j++)
      panel(
        n + 5,
        (u, t) => place(along((i + t) / steps), (j + u) * pi),
        (p) => 0.98 + 0.4 * clamp(p.y),
      )
  const leaves = close ? 3200 : 2250
  for (let j = 0; j < leaves; j++) {
    const [pt, normal] = place(along((j + rng()) / leaves), rng() * tau)
    leaf(pt, normal, 0.02 + 0.01 * rng(), 0.0036, 0.25 + 0.55 * rng())
  }
}

function lawn(b) {
  const {
    patch,
    blade,
    base,
    accent,
    varied,
    rng,
    random,
    close,
    m: { width: w },
  } = b
  // A cut turf: a layer of soil, a mat of grass and mown stripes that lean both ways.
  const stripes = 4,
    soil = 0.36,
    soilColour = colour('#5b4433')
  const stripe = (x) => floor(clamp((x / w + 1) / 2) * stripes * 0.9999) % 2
  const edge = (x) => 0.05 * sin(x * 3.1) + 0.03 * sin(x * 7.7)
  for (let i = 0; i < 4; i++)
    for (let j = 0; j < 4; j++)
      patch(
        2,
        2,
        1,
        (u, t) => {
          const x = w * ((i + u) / 2 - 1),
            z = w * ((j + t) / 2 - 1)
          return [
            v(x, soil + 0.1, z),
            shade(mix(base, accent, 0.16 + 0.24 * (i % 2)), 0.86),
          ]
        },
        { minRows: 1, minCols: 1 },
      )
  for (let side = 0; side < 4; side++)
    patch(
      2,
      close ? 32 : 20,
      3,
      (u, t) => {
        const s = w * (2 * u - 1),
          out = w + (t < 1 ? edge(s + side * 9) * (1 - t) - 0.06 : 0)
        const p = [v(s, 0, out), v(out, 0, -s), v(-s, 0, -out), v(-out, 0, s)][side]
        p.y = t * (soil + 0.1)
        return [p, shade(t === 1 ? base : soilColour, 0.8 + 0.2 * t)]
      },
      { minRows: 1, minCols: 4 },
    )
  const rows = close ? 92 : 68
  for (let i = 0; i < rows; i++)
    for (let j = 0; j < rows; j++) {
      const x = w * ((2 * (i + rng())) / rows - 1),
        z = w * ((2 * (j + rng())) / rows - 1)
      const lit = stripe(x)
      blade(
        v(x, soil + 0.08, z),
        (lit ? pi / 2 : -pi / 2) + random() * 0.9,
        0.2 + 0.12 * rng(),
        0.34 + 0.16 * rng(),
        0.034,
        varied(mix(base, accent, (lit ? 0.42 : 0.17) + 0.2 * rng()), 0.35),
        { cols: 1, rows: 2, tile: 2, arch: 0.05, power: 0.4, flare: -1, fine: (i + j) % 3 !== 0, minRows: 1, minCols: 1 },
      )
    }
}
