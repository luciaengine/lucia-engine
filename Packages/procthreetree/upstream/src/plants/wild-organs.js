import { CatmullRomCurve3, Color, Vector3 } from 'three'
import { frame } from './surfaces.js'
import { nativeLeaf } from './native-leaves.js'

const { PI, abs, cos, sin, max, min, sqrt } = Math
const up = new Vector3(0, 1, 0)
export const turn = PI * (3 - sqrt(5))
export const ray = (a) => new Vector3(cos(a), 0, sin(a))
export const offset = (p, d, l) => p.clone().addScaledVector(d, l)
export const tint = (c, v) => c.clone().multiplyScalar(v)

// Half-width along a blade, from the base at 0 to the tip at 1.
const profiles = {
  lance: (t) => sin(PI * t ** 0.78) ** 0.95,
  oval: (t) => sin(PI * t ** 0.9) ** 0.62,
  strap: (t) => min(1, 0.45 + 3 * t) * sqrt(1 - t ** 4),
  linear: (t) => min(1, 0.6 + 4 * t) * (1 - t * t) ** 0.8,
  spoon: (t) => (t < 0.72 ? 0.2 + 0.8 * sin(PI * 0.5 * max(0, (t - 0.25) / 0.47)) ** 1.6
    : sqrt(max(0, 1 - ((t - 0.72) / 0.28) ** 2.4))),
  wedge: (t) => (0.1 + 0.9 * t ** 0.8) * sqrt(max(0, 1 - t ** 9)),
  // Blunt blade whose toothed end is cut by `fringe`.
  fan: (t) => 0.1 + 0.9 * t ** 0.8,
  heart: (t) => (0.1 + 0.9 * t ** 0.7) * max(0, 1 - t ** 12) ** 0.4,
  round: (t) => sqrt(max(0, 1 - (2 * t - 1) ** 2)) ** 0.8,
  obovate: (t) => (0.13 + 0.87 * sin(PI * 0.5 * min(1, t / 0.68))) * (t < 0.68 ? 1 : sqrt(max(0, 1 - ((t - 0.68) / 0.32) ** 2.2))),
  tepal: (t) => (0.35 + 0.65 * sin(PI * 0.5 * min(1, t / 0.45))) * (t < 0.45 ? 1 : cos(((t - 0.45) / 0.55) * PI * 0.5) ** 0.7),
  ray: (t) => min(1, 0.35 + 2.4 * t) * sqrt(max(0, 1 - t ** 7)),
}

// Half-outlines run from the notch behind the petiole round to the tip.
// They are mirrored, and every point is visible from the petiole.
export const outlines = {
  heart: [[0, -0.02], [0.1, -0.16], [0.24, -0.2], [0.38, -0.13], [0.47, 0.03], [0.47, 0.22], [0.4, 0.42], [0.27, 0.62], [0.12, 0.83], [0, 1]],
  // Reniform blade with a deep sinus, about as wide as long.
  kidney: [[0, -0.02], [0.12, -0.27], [0.32, -0.33], [0.5, -0.2], [0.58, 0.04], [0.54, 0.28], [0.39, 0.48], [0.2, 0.59], [0, 0.62]],
  arrow: [[0, 0.05], [0.05, -0.02], [0.16, -0.28], [0.25, -0.62], [0.27, -0.3], [0.25, -0.02], [0.23, 0.16], [0.18, 0.38], [0.1, 0.65], [0, 1]],
  sorrel: [[0, 0.02], [0.03, -0.02], [0.1, -0.13], [0.15, -0.21], [0.13, -0.05], [0.13, 0.12], [0.13, 0.4], [0.09, 0.72], [0, 1]],
  // Three rounded or pointed lobes over a shallow heart base.
  hepatica: [[0, -0.02], [0.12, -0.24], [0.3, -0.26], [0.5, -0.1], [0.58, 0.14], [0.53, 0.35], [0.36, 0.36], [0.24, 0.34], [0.26, 0.5], [0.2, 0.7], [0.1, 0.81], [0, 0.85]],
  hepaticaSharp: [[0, -0.02], [0.12, -0.22], [0.3, -0.2], [0.52, 0.02], [0.69, 0.34], [0.46, 0.34], [0.23, 0.28], [0.25, 0.5], [0.16, 0.76], [0, 1]],
}

// Palmate outline in polar form. `depth` is how far the sinuses cut towards
// the petiole; `point` above 1 narrows the lobes.
export function palm(lobes, depth, { arc = 2.6, point = 1, teeth = 0, back = 0.75, steps = 6 } = {}) {
  const half = (lobes - 1) / 2,
    pitch = arc / (half + 0.5),
    points = [[0, -0.01, 0]]
  const n = Math.round((half + 0.5) * steps)
  for (let i = 0; i <= n; i++) {
    const a = arc * (1 - i / n)
    const k = Math.round(a / pitch)
    const f = min(1, abs(a / pitch - k) * 2)
    const r = (1 - (1 - back) * (k / max(1, half)) ** 1.5) *
      (1 - depth * f ** point) * (teeth && i % 2 ? 1 - teeth : 1)
    points.push([sin(a) * r, cos(a) * r, 1 - f])
  }
  return points
}

export function organs(batch, p, scale, line = 0) {
  const squash = nativeLeaf(p)?.herb ? 0.025 : 1
  function vertex(pos, panel, u, v, colour) {
    // Drooping leaves come to rest on the soil instead of growing through it.
    if (pos.y < 0) pos.y *= 0.04
    batch.vertex(pos.multiplyScalar(scale), up,
      0.5 + 0.25 * ((panel % 2) + 0.055 + 0.89 * u),
      0.5 + 0.25 * ((panel >> 1) + 0.055 + 0.89 * v * (panel ? 1 : squash)), colour)
  }
  function grid(rows, cols, panel, sample) {
    for (let j = 0; j <= rows; j++)
      for (let i = 0; i <= cols; i++) {
        const [pos, colour, u = i / cols, v = j / rows] = sample(j / rows, i / cols, j, i)
        vertex(pos, panel, u, v, colour)
        const k = batch.count - 1
        if (i && j) batch.quad(k - cols - 2, k - cols - 1, k, k - 1)
      }
  }
  // One smooth tube. Rings are shared, so bends and joints shade as one stem.
  function curve(points, r0, r1, colour, { sides = 5, steps = points.length > 2 ? 7 : 1, end = colour } = {}) {
    const path = points.length > 2 && new CatmullRomCurve3(points)
    const at = (t) => (path ? path.getPoint(t) : points[0].clone().lerp(points[1], t))
    let u
    const rings = Array.from({ length: steps + 1 }, (_, j) => {
      const t = j / steps
      const dir = at(min(1, t + 0.02)).sub(at(max(0, t - 0.02))).normalize()
      u ??= frame(dir)(0)
      u = u.clone().addScaledVector(dir, -u.dot(dir)).normalize()
      return [at(t), u, dir.clone().cross(u)]
    })
    grid(steps, sides, 0, (t, x, j) => {
      const [centre, a, b] = rings[j],
        r = max(line, r0 + (r1 - r0) * t)
      return [centre.clone().addScaledVector(a, r * cos(x * 2 * PI)).addScaledVector(b, r * sin(x * 2 * PI)),
        colour.clone().lerp(end, t), x, 0.01 + 0.02 * t]
    })
    return at(1)
  }
  // A curved leaf plane. The midrib leaves `base` at an elevation of `pitch`
  // over the plane normal to `axis`, and falls by `droop` radians over `length`.
  function plane(base, dir, axis, length, pitch, droop, roll = 0) {
    const across = dir.clone().cross(axis).normalize(),
      k = droop / length
    return (x, y, lift = 0) => {
      const e = pitch - k * y
      const out = abs(droop) < 1e-3 ? y * cos(pitch) : (sin(pitch) - sin(e)) / k
      const rise = abs(droop) < 1e-3 ? y * sin(pitch) : (cos(e) - cos(pitch)) / k
      const normal = dir.clone().multiplyScalar(-sin(e)).addScaledVector(axis, cos(e))
      return offset(offset(offset(base, dir, out), axis, rise), across, x * cos(roll) - lift * sin(roll))
        .addScaledVector(normal, lift * cos(roll) + x * sin(roll))
    }
  }
  // Strap, lance, spoon and pinnately lobed blades.
  function strip(base, dir, length, width, colour, { axis = up, pitch = 0.5, droop = 0.6, roll = 0,
    shape = 'lance', rows = 7, cols = 2, fold = 0.16, lobes = 0, depth = 0.6, sweep = 0.6, teeth = 0,
    panel = 0, ripple = 0, edge, thick = 0, notch = 0, fringe = 0, shade } = {}) {
    const at = plane(base, dir, axis, length, pitch, droop, roll)
    const profile = profiles[shape]
    if (lobes) rows = lobes * 4
    if (thick) {
      // Succulent, three-angled leaf: flat above with a keel below.
      grid(rows, 6, panel, (t, x, j) => {
        const w = width * (j === rows ? 0.12 : max(0.1, profile(t)))
        const [px, pz] = [[-1, 0], [0, 0.12], [1, 0], [0.55, -0.62], [0, -1.15], [-0.55, -0.62], [-1, 0]][Math.round(x * 6)]
        const c = tint(colour, 0.82 + 0.24 * t + (pz ? 0 : 0.08))
        if (edge) c.lerp(edge, 0.8 * max(0, 3.4 * t - 2.4))
        return [at(px * w, length * t, pz * w * thick), c, 0.15 + 0.1 * x, 0.06 * t]
      })
      return
    }
    grid(rows, cols, panel, (t, u, j, i) => {
      const x = 2 * u - 1
      let w = width * max(j === rows ? 0.02 : 0.06, profile(t))
      if (shape === 'fan' && j === rows) w *= 0.94
      if (lobes) w *= 1 - depth * (0.5 + 0.5 * cos((j * PI) / 2)) * min(1, 6 * t)
      else if (teeth && j % 2) w *= 1 - teeth
      let y = length * t + (lobes ? sweep * abs(x) * w * (t < 0.98 ? 1 : 0) : 0)
      if (notch) y -= length * notch * t ** 5 * (1 - abs(x)) ** 1.4
      if (shape === 'fan') y -= length * 0.13 * t * x * x
      if (fringe && i % 2) y -= length * fringe * t ** 8
      const lift = w * (fold * x * x * 2 + ripple * sin(9 * t + 5 * x))
      const c = tint(colour, 0.8 + 0.24 * t + (abs(x) < 0.05 && !panel ? 0.1 : 0))
      if (shade) shade(c, t, x)
      return [at(x * w, y, lift), c, u, 0.04 + 0.92 * t]
    })
  }
  // Any outline that is visible from the petiole: heart, arrow, palmate, lobed.
  function plate(base, dir, length, points, colour, { axis = up, pitch = 0.2, droop = 0.5, roll = 0, rings = 3,
    cup = 0.12, nerve = 0, palmate = false, width = 1, teeth = 0, panel = 0, wave = 0, shade } = {}) {
    const at = plane(base, dir, axis, length, pitch, droop, roll)
    const line = [...points, ...points.slice(0, -1).reverse().map(([x, y, n]) => [-x, y, n])]
    const wide = max(...points.map((q) => q[0])),
      low = min(...points.map((q) => q[1])),
      high = max(...points.map((q) => q[1])) - low
    grid(rings, line.length - 1, panel, (t, u, j, i) => {
      const [px, py, n = 0] = line[i]
      const s = t * (teeth && j === rings && i % 2 ? 1 - teeth : 1)
      const x = px * s * width,
        y = py * s
      const c = tint(colour, 0.88 + 0.16 * t + nerve * n)
      if (shade) shade(c, t, x, y)
      const lift = cup * (x * x) * 1.6 + wave * t * t * sin(i * 1.7)
      return [at(x * length, y * length, lift * length), c,
        palmate ? u : 0.5 + (0.46 * px * s) / wide, palmate ? 0.45 + 0.02 * t : (py * s - low) / high]
    })
  }
  // Smooth body of revolution. Rows are [distance along axis, radius].
  function lathe(base, axis, rows, colour, { sides = 8, lobes = 0, flute = 0, panel = 1, shade } = {}) {
    const around = frame(axis)
    grid(rows.length - 1, sides, panel, (t, u, j, i) => {
      const [y, r] = rows[j]
      const f = lobes ? 1 + flute * cos(lobes * u * 2 * PI) * t : 1
      const c = colour.clone()
      if (shade) shade(c, t, u, i)
      return [offset(offset(base, axis, y), around(u * 2 * PI), r * f), c, u, 0.1 + 0.8 * t]
    })
    return offset(base, axis, rows.at(-1)[0])
  }
  const ball = (centre, axis, w, h, colour, sides = 6, rows = 4, panel = 1) =>
    lathe(centre, axis, Array.from({ length: rows + 1 }, (_, j) => {
      const a = PI * (j / rows - 0.5)
      return [h * sin(a), max(w * 0.02, w * cos(a))]
    }), colour, { sides, panel, shade: (c, t) => c.multiplyScalar(0.8 + 0.3 * t) })

  return { grid, curve, plane, strip, plate, lathe, ball }
}

// Colour ramp helpers shared by the species plans.
export const eye = (hex, reach, soft = 0.12) => {
  const c = new Color(hex)
  return (col, t) => col.lerp(c, min(1, max(0, (reach + soft - t) / soft)))
}
