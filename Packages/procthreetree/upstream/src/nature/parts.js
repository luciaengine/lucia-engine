import { up, polar, shift, mix, shade, pi, tau, turn } from './brush.js'
import { frame } from '../plants/surfaces.js'
const { sin, cos, abs, sqrt, min, max } = Math

// A petal or leaf bends along a circular arc. The tilt runs from the axis:
// 0 stands along it, pi / 2 lies flat and more than that hangs back down.
// back sweeps the basal corners behind the stalk for heart and arrow shapes.
export function sheet(b, at, dir, length, width, c, opts = {}) {
  const {
    axis = up,
    from = 0.9,
    to = from + 0.4,
    widest = 0.55,
    narrow = 0.2,
    tip = 0.6,
    cup = 0.2,
    fold = 0,
    back = 0,
    corner = 1.4,
    wave = 0,
    waves = 3,
    tooth = 0,
    bite = 4,
    lobes,
    twist = 0,
    curve = 0,
    tile = 1,
    cols = 4,
    rows = b.close ? 10 : 7,
    light = [0.8, 1.06],
    rib = tile === 1 ? 0.16 : 0,
    paint,
    fine = false,
    minRows = 2,
    minCols = 2,
    flutter = false,
    relief,
  } = opts
  const d = typeof dir === 'number' ? polar(dir) : dir
  const side = d.clone().cross(axis).normalize()
  const tint = b.varied(c, 0.2)
  const bend = abs(to - from) < 0.01 ? 0.01 : to - from
  const phase = wave ? b.rng() * tau : 0
  // Close the sample spacing towards a round tip so that it stays round.
  const ease = tip < 0.8 ? 1.4 : 1.15
  function point(x, t) {
    const s = 1 - (1 - t) ** ease
    const q = max(0, (s - widest) / (1 - widest))
    let w = s < widest ? narrow + (1 - narrow) * sin((pi / 2) * (s / widest)) : (1 - q * q) ** tip
    const edge = abs(x)
    if (lobes) w *= lobes(s)
    // Every second row bites into the margin, so the teeth need no extra rows.
    if (tooth && Math.round(t * rows) % 2) w *= 1 - tooth * edge ** bite
    w = max(0.012, w) * width
    const a = from + bend * s
    const run = (cos(from) - cos(a)) / bend,
      rise = (sin(a) - sin(from)) / bend
    const roll = twist * s
    const lift =
      w * (cup * x * x + fold * edge + x * sin(roll)) +
      wave * width * edge * edge * sin(waves * tau * s + phase + x) +
      (relief ? relief(t, x) * width : 0)
    const along = -back * length * edge ** corner * (1 - s) ** 3
    return shift(at, d, length * run + along * sin(from) - lift * cos(a))
      .addScaledVector(axis, length * rise + along * cos(from) + lift * sin(a))
      .addScaledVector(side, x * w * cos(roll) + curve * length * s * s)
  }
  b.patch(
    rows,
    cols,
    tile,
    (u, t) => {
      const x = 2 * u - 1,
        glow = light[0] + (light[1] - light[0]) * sqrt(t) + rib * ((1 - abs(x)) ** 6 - 0.2)
      const col = shade(tint, glow)
      return [point(x, t), paint ? paint(t, x, col) : col]
    },
    { fine, minRows, minCols, flutter },
  )
  return (x, t) => point(x, t)
}

// One narrow ribbon of a few triangles for hairs, filaments and needles.
export function hair(b, path, width, c, opts = {}) {
  const { rows = 2, tilt = 0, taper = 0.9, tile = 0, flutter = false } = opts
  const end = path(1),
    side = end.clone().sub(path(0)).cross(up)
  if (side.lengthSq() < 1e-9) side.set(1, 0, 0)
  side.normalize()
  if (tilt) side.applyAxisAngle(end.sub(path(0)).normalize(), tilt)
  b.patch(
    rows,
    1,
    tile,
    (u, t) => [shift(path(t), side, (u - 0.5) * width * (1 - taper * t * t)), shade(c, 0.86 + 0.2 * t)],
    { wisp: true, flutter },
  )
}

// Slender stamens stand inside the petals. The anther is a wider second half.
export function stamens(b, at, axis, n, r, h, c, opts = {}) {
  const { anther = c, spread = 0.9, width = 0.05 * r, inner = 0.2 } = opts
  const ring = frame(axis)
  for (let i = 0; i < n; i++) {
    const q = sqrt((i + 0.5) / n),
      a = i * turn
    const out = ring(a),
      side = ring(a + pi / 2)
    const root = shift(at, out, r * inner * q),
      top = shift(at, out, r * (inner + (spread - inner) * q) * (0.92 + 0.16 * b.rng())).addScaledVector(
        axis,
        h * (1 - 0.35 * q * q) * (0.9 + 0.2 * b.rng()),
      )
    b.patch(
      2,
      1,
      2,
      (u, t) => {
        const w = width * (t === 0.5 ? 0.45 : t ? 1.15 : 0.6)
        const pt = mix(root, top, t === 0.5 ? 0.7 : t).addScaledVector(side, (u - 0.5) * 2 * w)
        return [pt, t < 0.6 ? c : anther]
      },
      { wisp: true },
    )
  }
}

// A flower opens from a small receptacle. Whorls run from the outside in as
// [count, tilt at the base, tilt at the tip, length, width, optional colour].
export function flower(b, at, r, c, whorls, opts = {}) {
  const {
    axis = up,
    tip = 0.6,
    cup = 0.3,
    sepals = 0,
    calyx = b.base,
    stalk = 0.12,
    turnBy = b.phase,
  } = opts
  const ring = frame(axis)
  if (stalk)
    b.bead(shift(at, axis, -0.35 * stalk * r), r * stalk, r * stalk, calyx, {
      axis,
      rows: 3,
      cols: 6,
      tile: 0,
    })
  for (let i = 0; i < sepals; i++)
    sheet(b, at, ring(turnBy + ((i + 0.5) * tau) / sepals), r * 0.8, r * (opts.sepal ?? 0.18), calyx, {
      axis,
      from: whorls[0][1] + 0.12,
      to: whorls[0][2] + 0.15,
      tip: 1,
      rows: 4,
      cols: 2,
      tile: 0,
    })
  whorls.forEach(([n, from, to, length, width, tone], k) => {
    for (let i = 0; i < n; i++) {
      const a = turnBy + ((i + (k % 2 ? 0.5 : 0)) * tau) / n + 0.05 * b.random()
      sheet(
        b,
        shift(at, axis, 0.012 * r * k).addScaledVector(ring(a), r * 0.02),
        ring(a),
        r * length * (0.96 + 0.08 * b.rng()),
        r * width,
        tone ?? c,
        {
          axis,
          tile: 2,
          from,
          to: to + 0.07 * b.random(),
          tip,
          cup,
          narrow: 0.34,
          widest: 0.58,
          cols: 4,
          rows: b.close ? 9 : 6,
          light: [0.9, 1.05],
          ...opts.petal,
          fine: k > 2,
        },
      )
    }
  })
}

// A fused funnel with a gently pleated rim, as in bindweeds.
export function funnel(b, at, axis, length, r, c, opts = {}) {
  const { throat = c, star = c, folds = 5 } = opts
  const ring = frame(axis)
  b.patch(
    b.close ? 11 : 8,
    folds * 4,
    2,
    (u, t) => {
      const a = u * tau,
        star5 = max(0, cos(folds * a)) ** 3
      const flare = 0.09 + 0.2 * t + 0.71 * t ** 3.2
      const pt = shift(at, ring(a), r * flare * (1 + 0.035 * t ** 4 * cos(folds * a))).addScaledVector(
        axis,
        length * (t ** 0.86 - 0.1 * t ** 6),
      )
      const col = mix(throat, c, min(1, max(0, (t - 0.2) * 2.4)))
      return [pt, shade(col.lerp(star, 0.75 * star5 * t), 0.93 + 0.09 * t)]
    },
    { wrap: true, minRows: 4, minCols: 8 },
  )
}

// A small open star or saucer in one patch. It stays cheap in flower spikes.
export function floret(b, at, axis, r, c, opts = {}) {
  const { points = 5, cup = 0.3, heart = c, depth = 0.45, fine = false, angle = 0 } = opts
  const ring = frame(axis)
  b.patch(
    2,
    points * 2,
    2,
    (u, t, j, i) => {
      const reach = r * (t ? (j === 1 ? 0.5 : i % 2 ? 1 - depth : 1) : 0.03)
      const pt = shift(at, ring(angle + u * tau), reach).addScaledVector(axis, r * cup * t * t)
      return [pt, j === 0 ? heart : j === 1 ? mix(heart, c, 0.72) : shade(c, 1.05)]
    },
    { wrap: true, fine, minRows: 1, minCols: points },
  )
}

// The cheapest flower: one ring around a sunk centre, for umbels and mist.
export function speck(b, at, axis, r, c, opts = {}) {
  const ring = frame(axis)
  b.patch(
    1,
    5,
    2,
    (u, t) => [
      shift(at, ring(-u * tau + (opts.angle ?? 0)), r * (t || 0.02)).addScaledVector(axis, r * 0.35 * t),
      t ? c : (opts.heart ?? shade(c, 0.8)),
    ],
    { wrap: true, minCols: 3, wisp: true },
  )
}

// A lobed palmate blade that fans out from the end of its stalk. Lobes are
// rounded, teeth ripple the edge and the pleats follow the main veins.
export function fan(b, at, dir, r, c, opts = {}) {
  const {
    lobes = 5,
    depth = 0.35,
    teeth = 3,
    tooth = 0.06,
    span = 2.6,
    tilt = 1.25,
    droop = 0.25,
    pleat = 0.05,
    rows = 5,
    basal = 0.62,
    fine = false,
    flutter = false,
    light = [0.82, 1.05],
    round = 0.7,
    seg = b.close ? 8 : 6,
  } = opts
  const d = polar(dir),
    side = polar(dir + pi / 2),
    tint = b.varied(c, 0.2)
  // Even samples in each lobe keep its tip, both shoulders and the sinus.
  const cols = lobes * seg
  const lean = polar(dir, sin(tilt), cos(tilt)),
    normal = polar(dir, -cos(tilt), sin(tilt))
  b.patch(
    rows,
    cols,
    1,
    (u, t) => {
      const x = 2 * u - 1,
        a = x * span
      const wave = abs(cos((x * lobes * pi) / 2 + (lobes % 2 ? 0 : pi / 2)))
      const shape =
        (1 - depth * (1 - wave ** round)) *
        (1 - (1 - basal) * abs(x) ** 1.6) *
        (1 - tooth * (0.5 + 0.5 * cos(x * lobes * teeth * pi)))
      const s = r * t * (1 - (1 - shape) * t ** 0.7)
      const pt = shift(at, lean, s * cos(a))
        .addScaledVector(side, s * sin(a))
        .addScaledVector(normal, r * (t * t * (pleat * 2 * (wave - 0.5)) - droop * t * t + 0.12 * t))
      const vein = wave > 0.97 ? 0.09 : 0
      return [pt, shade(tint, light[0] + (light[1] - light[0]) * t + vein * (1 - t))]
    },
    { fine, minRows: 2, minCols: lobes * 2, flutter },
  )
}

// Cover a gently domed carpet and return its height at each radius.
export function mound(b, r, h, c, opts = {}) {
  const { bumps = 0.07, rows = 12, cols = 30, edge = 0.05 } = opts
  const p = b.phase
  const surface = (a, q) => {
    const rough =
      sin(5.3 * q * cos(a) + p) * cos(4.1 * q * sin(a) + 2 * p) + 0.5 * sin(9.7 * q * cos(a - 1) + 3 * p)
    const reach = r * (1 + edge * sin(3 * a + p) + 0.6 * edge * cos(5 * a + 2 * p))
    return polar(a, q * reach, h * (max(0, 1 - q ** 3.2) ** 0.8 * (1 + bumps * 3 * rough)))
  }
  b.patch(rows, cols, 3, (u, t) => [surface(u * tau, 1 - t), shade(c, 0.6 + 0.4 * t)], {
    wrap: true,
    minRows: 5,
    minCols: 12,
  })
  return surface
}

// Radii that cover a mound evenly. A plain spiral is even from above and leaves
// the steep rim bare, so space the shoots by the area of the slope instead.
export function cover(n, r, h) {
  const steps = 64,
    area = [0],
    rise = (q) => h * max(0, 1 - q ** 3.2) ** 0.8
  for (let i = 0; i < steps; i++) {
    const a = i / steps,
      b = (i + 1) / steps
    area.push(area[i] + (a + b) * sqrt((r * (b - a)) ** 2 + (rise(a) - rise(b)) ** 2))
  }
  return (i) => {
    const goal = ((i + 0.4) / n) * area[steps]
    let k = 1
    while (area[k] < goal) k++
    return (k - 1 + (goal - area[k - 1]) / (area[k] - area[k - 1])) / steps
  }
}
