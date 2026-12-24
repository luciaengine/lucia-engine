import { v, up, polar, shift, shade, mix, colour, turn, pi, tau, clamp } from './brush.js'
const { sin, cos, abs, sqrt, min, sign } = Math

// A closed wall turned around a foot. The profile gives [radius, height] from the
// foot to the rim. The inner face is offset along its normal, so the wall keeps an
// even thickness and closes with a rounded lip instead of two crossing sheets.
export function vessel(b, foot, profile, wall, { rows, cols, tile = 3, innerTile = tile, warp, paint, minRows = 5, minCols = 14 }) {
  for (const inner of [false, true]) b.patch(
    rows >> 1,
    cols,
    inner ? innerTile : tile,
    (u, t) => {
      const a = (inner ? u : 1 - u) * tau,
        k = sin((pi / 2) * t)
      const [r, y] = profile(k, a)
      const [r0, y0] = profile(Math.max(0, k - 0.02), a),
        [r1, y1] = profile(min(1, k + 0.02), a)
      const len = Math.hypot(r1 - r0, y1 - y0) || 1
      const thick = wall * (inner ? 1 : -1) * 0.5 * sqrt(min(1, (1 - k) / 0.05))
      const radius = Math.max(0.0005, r - (thick * (y1 - y0)) / len),
        height = y + (thick * (r1 - r0)) / len
      const pt = shift(foot, polar(a), radius).addScaledVector(up, height)
      if (warp) warp(pt, k, a, radius)
      return [pt, paint(k, a, inner)]
    },
    { wrap: true, minRows, minCols },
  )
}

// A weathered piece of wood that carries bracket fungi. The bark uses the leaf tile.
export function deadwood(b, from, to, radius, { broken = 0.1, foot = false, bark = colour('#7d6a56') } = {}) {
  const axis = to.clone().sub(from),
    length = axis.length()
  axis.normalize()
  const side = (abs(axis.y) > 0.9 ? v(1, 0, 0) : up).clone().cross(axis).normalize(),
    other = axis.clone().cross(side)
  const wood = colour('#b8976a'),
    seed = b.phase
  const ring = (a, t, s) => {
    const r =
      radius * s * (1 + 0.05 * sin(3 * a + seed) + 0.025 * sin(7 * a + 3 * t) + 0.03 * sin(5 * t + 2 * a))
    const torn =
      foot
        ? t < 0.5
          ? 0
          : 0.62 * sin(a + seed) + 0.16 * sin(3 * a - seed) + 0.1 * sin(5 * a)
        : 0.3 * sin(2 * a + seed) + 0.2 * sin(5 * a) + 0.14 * sin(9 * a + seed)
    return shift(from, axis, length * t + broken * radius * torn * s * (2 * t - 1) * abs(2 * t - 1) ** 5)
      .addScaledVector(side, cos(a) * r)
      .addScaledVector(other, sin(a) * r)
  }
  const cols = b.close ? 44 : 26
  b.patch(
    b.close ? 16 : 9,
    cols,
    1,
    (u, t) => [ring(u * tau, t, 1), shade(bark, 0.92 + 0.14 * sin(3 * u * tau + 4 * t))],
    { wrap: true, minRows: 2, minCols: 10 },
  )
  for (const end of [0, 1])
    b.patch(
      3,
      cols,
      0,
      (u, t) => [
        ring((end ? 1 - u : u) * tau, end, 0.01 + 0.99 * t),
        shade(mix(wood, bark, t ** 6), 0.8 + 0.12 * cos(9 * t)),
      ],
      { wrap: true, minRows: 1, minCols: 10 },
    )
}

// One solid bracket: a domed top and a paler underside that meet in a rounded margin.
// `reach` shapes the outline from the point of attachment, `arch` the top surface.
export function bracket(b, root, facing, size, options) {
  const {
    thick,
    round = 0.6,
    wave = 0.03,
    waves = 7,
    lift = 0.2,
    droop = 0.2,
    neck = 0,
    rows,
    cols,
    topTile = 3,
    underTile = 2,
    top,
    under,
    tilt = 0,
    phase = 0,
  } = options
  const span = pi * 0.98
  const level = (k, x) =>
    lift * k - droop * k * k * k + wave * 1.3 * sin(waves * x + phase) * k ** 4 - neck * (1 - k) ** 2.4
  for (const face of [1, -1])
    b.patch(
      face > 0 ? rows : Math.max(4, Math.round(rows * 0.6)),
      cols,
      face > 0 ? topTile : underTile,
      (u, t) => {
        const x = (u - 0.5) * span * face,
          a = facing + x,
          k = sin((pi / 2) * t)
        const outline =
          Math.max(0.0001, cos(x)) ** round * (1 + wave * sin(waves * x + phase) + wave * 0.4 * sin(waves * 1.9 * x - phase))
        const pt = shift(root, polar(a), size * (0.02 + k * outline))
        // Turn the thin ends into the wood and thicken the flesh toward it.
        pt.y +=
          size *
          (level(k, x) +
            tilt * sin(x) * k +
            face * thick * cos((pi / 2) * t) * (0.55 + 0.45 * cos(x)))
        return [pt, face > 0 ? top(k, x) : under(k, x)]
      },
      { minRows: 3, minCols: 8 },
    )
}

export function brackets(b) {
  const {
    base,
    accent,
    phase,
    rng,
    random,
    close,
    m: { form: f, count, width: w },
  } = b
  const pick = (a, c) => (close ? a : c)
  if (f === 'shelf') {
    // Tiered rosettes along both flanks of a fallen branch.
    const r = 0.26,
      half = 0.92
    deadwood(b, v(-half, r, 0.05), v(half, r * 0.94, -0.05), r, { broken: 0.4 })
    for (let i = 0; i < count * 3; i++) {
      const front = i % 3 !== 2
      const high = 0.02 + 0.92 * ((i * 0.618) % 1),
        lean = high * 1.12
      const x = half * 0.88 * (2 * ((i + 0.5) / (count * 3)) - 1) + 0.07 * random()
      const size = w * (0.34 + 0.24 * rng()) * (1 - 0.25 * high)
      const facing = (front ? pi / 2 : -pi / 2) + 0.35 * random()
      const root = v(x, r + r * 0.9 * sin(lean), (front ? 1 : -1) * r * 0.88 * cos(lean))
      const tint = b.varied(accent, 0.5),
        grey = mix(tint, colour('#5f6a78'), 0.55 * rng())
      bracket(b, root, facing, size, {
        thick: 0.055,
        round: 0.34,
        wave: 0.035,
        waves: 6,
        lift: 0.12 + 0.2 * rng(),
        droop: 0.12,
        phase: i,
        rows: pick(9, 6),
        cols: pick(32, 18),
        underTile: 3,
        top: (k) => mix(shade(grey, 1.45), base, clamp((k - 0.9) * 14)),
        under: (k) => shade(base, 0.72 + 0.3 * k),
      })
    }
    return
  }
  const sulphur = f === 'sulphur'
  const r = sulphur ? 0.23 : 0.2
  deadwood(b, v(0, 0, 0), v(0.05, 1, 0.02), r, { broken: 0.42, foot: true })
  for (let i = 0; i < count; i++) {
    // Imbricate groups: each large cap has neighbours tucked beneath its edge.
    const tier = Math.floor(i / 3),
      tiers = Math.ceil(count / 3)
    const a = phase + tier * 2.24 + ((i % 3) - 1) * (sulphur ? 0.62 : 0.85),
      y = 0.17 + (0.66 * (tier + 0.36 * (i % 3) + 0.1 * rng())) / tiers
    const size = (sulphur ? w * 0.86 : w * 1.36) * (0.82 + 0.32 * rng()) * (i % 3 === 1 ? 1 : 0.82)
    const root = polar(a, r * 0.8, y)
    const tint = b.varied(accent, 0.3),
      body = b.varied(base, 0.2)
    bracket(b, root, a + 0.15 * random(), size, {
      thick: sulphur ? 0.13 : 0.085,
      round: sulphur ? 0.42 : 0.62,
      wave: sulphur ? 0.06 : 0.032,
      waves: sulphur ? 5 : 4,
      lift: sulphur ? 0.24 : 0.42,
      droop: sulphur ? 0.16 : 0.34,
      neck: sulphur ? 0 : 0.18,
      tilt: 0.09 * random(),
      phase: i * 2.1,
      rows: pick(16, 9),
      cols: pick(44, sulphur ? 32 : 24),
      top: sulphur
        ? (k, x) => shade(mix(body, tint, clamp((k - 0.62) * 2.6 + 0.08 * sin(9 * x))), 0.86 + 0.24 * k)
        : (k) => shade(mix(tint, base, 0.12 + 0.35 * k ** 8), 1.02 + 0.12 * k),
      under: sulphur ? (k) => shade(tint, 0.78 + 0.24 * k) : (k) => shade(base, 0.94 + 0.2 * k),
    })
  }
}

// Honeycomb pits of a morel. The same field drives the relief and the texture.
export function morelPits(seed) {
  const columns = 9,
    rows = 9,
    jitter = (i, j, k) => {
      const s = sin((((i + columns) % columns) * 12.9898 + j * 78.233 + k * 37.719 + seed) * 1.7) * 43758.5453
      return s - Math.floor(s)
    }
  return (u, t) => {
    const x = u * columns,
      y = t * rows,
      ix = Math.floor(x),
      iy = Math.floor(y)
    let near = 9,
      next = 9
    for (let j = iy - 1; j <= iy + 1; j++)
      for (let i = ix - 1; i <= ix + 1; i++) {
        const dx = i + 0.5 + (j % 2 ? 0.25 : -0.25) + 0.5 * (jitter(i, j, 1) - 0.5) - x,
          dy = j + 0.5 + 0.5 * (jitter(i, j, 2) - 0.5) - y
        const d = Math.hypot(dx, dy * 0.8)
        if (d < near) {
          next = near
          near = d
        } else if (d < next) next = d
      }
    return clamp((next - near) * 1.7)
  }
}
