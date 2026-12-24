import { v, origin, up, polar, shift, shade, mix, colour, turn, pi, tau, clamp } from './brush.js'
import { lamina, clefts, heart, heartAxis, petiole, pulp, corolla, trumpet } from './organs.js'
const { sin, cos, abs, sqrt, max, min, floor, round } = Math

// Lobed blades repeat four rows for each lobe: the bottom of a slit, then the
// near edge, middle and far edge of the lobe. The slits stay open at every LOD.
const lobeRows = (n, edges) => (j) => {
  const k = floor(j / 4)
  return min(1, (k + edges[j % 4]) / n)
}

// Monstera lobes part at a hole beside the midrib, meet again and end in a slit.
const holed = (q, k, s) => {
  const hole = max(0, 1 - ((q - 0.27) / 0.12) ** 2) * ((k + (s > 0 ? 1 : 0)) % 3 ? 0.5 : 0.3)
  const slit = clamp((q - (k % 2 ? 0.46 : 0.54)) * 5) * 0.2
  return (1 - hole - slit) * (1 - clamp((q - 0.8) / 0.2) ** 3 * 0.62)
}
// Tree philodendron lobes are narrow, wavy and cut most of the way in.
const wavy = (q, k, s) => (1 - clamp((q - 0.2) * 5) * (0.4 + 0.1 * sin(12 * q + k + s))) * (1 - clamp((q - 0.72) / 0.28) ** 2.4 * 0.8)

// Size of the blade, stalk height and spread, blade pitch at the outside and
// centre of the clump, and the outline of the leaf.
const aroids = {
  ear: { long: 0.5, high: 0.66, wide: 0.44, pitch: [-0.8, 1.3], shape: { lobe: 0.33, width: 0.5, sharp: 0.85, gap: 0.03 }, stalk: 0.02, rows: 26, cols: 10, wave: 0.07, droop: 0.16 },
  taro: { long: 0.52, high: 0.66, wide: 0.42, pitch: [-0.75, 0.5], shape: { lobe: 0.34, width: 0.42, sharp: 0.7, gap: 0.03 }, stalk: 0.021, rows: 26, cols: 10, wave: 0.07, droop: 0.2 },
  caladium: { long: 0.37, high: 0.66, wide: 0.5, pitch: [-0.85, 0.05], shape: { lobe: 0.5, width: 0.54, sharp: 1.5, gap: 0.12, shoulder: 0.02 }, stalk: 0.007, rows: 27, cols: 12, wave: 0.05, droop: 0.12 },
  anthurium: { long: 0.36, high: 0.56, wide: 0.42, pitch: [-0.6, 0.3], shape: { lobe: 0.3, width: 0.36, sharp: 0.9, gap: 0.02 }, stalk: 0.0075, rows: 20, cols: 8, wave: 0.03, droop: 0.16 },
  monstera: { long: 0.5, high: 0.66, wide: 0.5, pitch: [-0.85, 0.2], shape: { lobe: 0.3, width: 0.56, sharp: 0.42, gap: 0.02 }, stalk: 0.013, lobes: 8, bow: 0.1, droop: 0.24 },
  split: { long: 0.5, high: 0.62, wide: 0.52, pitch: [-0.6, 0.5], shape: { lobe: 0.36, width: 0.52, sharp: 0.85, gap: 0.03 }, stalk: 0.0125, lobes: 9, bow: 0.12, droop: 0.24 },
}
export function aroid(b) {
  const { base, accent, phase, rng, random, varied, close, sweep, m } = b
  const { form: f, count: n } = m,
    s = aroids[f]
  const cut = !!s.lobes,
    split = f === 'split',
    white = f === 'caladium',
    count = f === 'monstera' ? n + 3 : f === 'anthurium' ? n + 3 : n
  const paper = mix(accent, colour('#ffffff'), 0.45)
  let crown = 0
  const vein = f === 'anthurium' ? mix(base, colour('#a5c882'), 0.5) : mix(base, accent, 0.65)
  if (split || f === 'ear') {
    // A short trunk marked by old leaf scars.
    crown = split ? 0.2 : 0.12
    sweep((t) => polar(phase, 0.03 * sin(3 * t), crown * t), (t) => (split ? 0.05 : 0.045) * (1.05 - 0.2 * t), colour(split ? '#8b7a5e' : '#7b7350'), {
      rows: 12,
      cols: 14,
      tile: 3,
      paint: (t, a, c) => mix(shade(c, 0.95 + 0.1 * cos(40 * t)), colour('#e0d2ac'), split && cos(3 * a + (floor(t * 6) % 2) * pi) > 0.72 && cos(t * 12 * pi) < 0.1 ? 0.6 : 0),
    })
  }
  const outline = heart(s.shape)
  const blade = (at, dir, size, c, extra = {}) => {
    if (cut)
      return clefts(b, at, dir, size, c, {
        outline,
        axisRow: (t) => max(0, (t - 0.17) / 0.83) ** 1.05,
        lobes: s.lobes,
        open: split ? wavy : holed,
        rows: close ? (split ? 16 : 12) : split ? 12 : 11,
        cols: close ? 4 : 2,
        bow: s.bow,
        droop: s.droop,
        sway: split ? 0.06 : 0.025,
        vein,
        paint: (q, x, col) => mix(col, vein, 0.4 * max(0, 1 - 4 * abs(x)) * (1 - 0.6 * q)),
      })
    lamina(b, at, dir, size, c, {
      rows: close && !white ? round(s.rows * 1.4) : s.rows,
      cols: close ? s.cols + 4 : s.cols,
      outline,
      axisRow: heartAxis,
      // Rows close up around each vein, so the green lines stay thin.
      row: white ? (j) => (j % 3 === 1 ? j - 0.78 : j % 3 === 2 ? j + 0.78 : j) / s.rows : undefined,
      droop: s.droop,
      fold: white ? 0.1 : 0.2,
      tile: white ? 3 : 1,
      wave: s.wave,
      quilt: f === 'ear' ? 0.006 : 0.012,
      minRows: 9,
      minCols: 4,
      vein,
      paint: (t, x, c, j) => {
        const q = abs(x)
        if (white) {
          // White panels between green veins, inside a green margin.
          if (q > 0.96) return shade(base, 0.8)
          if (q < 0.03) return shade(base, 0.8)
          return mix(paper, base, j % 3 === 0 ? 0.95 - 0.25 * q : 0.03)
        }
        return j % 3 ? c : mix(c, vein, (f === 'ear' ? 0.16 : 0.45) * (1 - q))
      },
      ...extra,
    })
  }
  for (let i = 0; i < count; i++) {
    const t = (i + 0.4) / count,
      a = phase + i * turn + 0.12 * random()
    const size = s.long * (1 - 0.3 * t * t) * (0.88 + 0.22 * rng())
    const from = v(0, crown * (0.75 + 0.25 * t), 0).add(polar(a, (crown ? 0.02 : 0.05) * (1 - t)))
    const high = crown + (s.high - crown * 0.5) * (0.42 + 0.58 * t ** 0.8) * (0.92 + 0.14 * rng())
    const at = polar(a, s.wide * (1 - 0.75 * t) * (0.85 + 0.25 * rng()), high)
    petiole(b, from, at, s.stalk * (0.85 + 0.25 * (1 - t)), varied(mix(base, accent, f === 'taro' ? 0.45 : 0.25)), { bow: 0.1 * (1 - t), rows: 7, cols: 6, sheath: 0.7 })
    const pitch = s.pitch[0] + (s.pitch[1] - s.pitch[0]) * t + 0.12 * random()
    const roll = 0.25 * random()
    blade(at, polar(a + roll, 1, pitch).normalize(), size, varied(base, 0.3))
  }
  if (f !== 'anthurium') return
  for (let i = 0; i < 5; i++) {
    const a = phase + 1.2 + i * turn,
      at = polar(a, 0.12 + 0.05 * i, 0.98 - 0.06 * i + 0.05 * random())
    petiole(b, polar(a, 0.02), at, 0.006, mix(base, accent, 0.12), { bow: 0.06, cols: 5, taper: 0.8 })
    const tip = polar(a, 1, -0.55).normalize()
    lamina(b, at, tip, 0.21, accent, {
      outline: heart({ lobe: 0.3, width: 0.46, sharp: 0.62, gap: 0.015, shoulder: 0.1 }),
      axisRow: heartAxis,
      rows: 20,
      cols: 8,
      droop: 0.1,
      fold: 0.24,
      quilt: 0.022,
      tile: 3,
      paint: (t, x, c) => shade(c, 1.12 - 0.14 * abs(x)),
    })
    const axis = shift(polar(a), up, 0.95).normalize()
    sweep((t) => shift(at, axis, 0.13 * t), (t) => 0.0105 * (1 - 0.35 * t) * sqrt(max(0.01, 1 - t ** 10)), colour('#f3d98a'), {
      rows: 8,
      cols: 8,
      tile: 3,
      paint: (t, x, c) => shade(mix(c, colour('#f0f0d2'), t), 0.95 + 0.08 * cos(40 * t + 4 * x)),
    })
  }
}

// A tall stem of wrapped leaf sheaths. The long paddle blades tear along
// their side veins, and every strip hangs a little differently.
export function banana(b) {
  const { base, accent, phase, rng, varied, sweep, bead, close, m } = b
  const height = 0.66,
    trunk = (t) => polar(phase, 0.03 * t * t, height * t)
  const sheath = mix(base, colour('#a9a45a'), 0.55)
  sweep(trunk, (t) => 0.05 * (1 - 0.42 * t) * (1 + 0.18 * (1 - t) ** 6), sheath, {
    rows: 14,
    cols: 14,
    tile: 0,
    minRows: 5,
    paint: (t, a, c) => mix(shade(c, 0.95 + 0.12 * cos(2 * a + 5 * t)), colour('#6d4c30'), clamp(0.75 * cos(3 * a + 7 * t) - 0.15 - 0.5 * t)),
  })
  const strips = 11,
    row = lobeRows(strips, [0, 0.04, 0.5, 0.96])
  for (let i = 0; i < m.count - 2; i++) {
    const n = m.count - 2,
      t = (i + 0.4) / n,
      a = phase + i * turn
    const long = 0.6 * (1 - 0.2 * abs(t - 0.45)) * (0.9 + 0.18 * rng()),
      pitch = 0.42 + 2.6 * t ** 1.5
    const from = trunk(0.84 + 0.16 * t)
    const dir = polar(a, 1, pitch).normalize(),
      at = shift(from, polar(a, 1, pitch + 0.9).normalize(), 0.15 * (1 - 0.3 * t))
    petiole(b, from, at, 0.015, mix(base, accent, 0.55), { bow: 0.05, cols: 6, sheath: 0.5, taper: 0.7 })
    const torn = [-1, 1].map(() => Array.from({ length: strips + 1 }, () => (rng() < 0.62 - 0.3 * t ? 0.12 + 0.5 * rng() : 1)))
    const hang = Array.from({ length: strips * 2 + 2 }, () => rng())
    lamina(b, at, dir, long, varied(mix(base, accent, 0.05 + 0.25 * t), 0.3), {
      rows: strips * 4,
      row,
      cols: close ? 12 : 8,
      outline: (t, s, j) => [t + 0.035 * (1 - t), 0.158 * min(1, t * 9 + 0.12) ** 0.6 * sqrt(max(0, 1 - t ** 9))],
      reach: (j, s) => (j % 4 ? 1 : torn[s > 0 ? 1 : 0][floor(j / 4)]),
      droop: 0.55 - 0.3 * t,
      fold: 0.55,
      quilt: 0,
      lift: (j, s, q, t) => -0.1 * q * q * hang[floor((j - 0.5) / 4) * 2 + (s > 0 ? 1 : 0) + 2] * (0.4 + t) - 0.22 * q * q * 0.16,
      minRows: 16,
      vein: mix(base, colour('#dfe3a0'), 0.5),
      paint: (t, x, c, j) => (abs(x) > 0.95 && torn[x > 0 ? 1 : 0][floor(j / 4)] < 1 ? mix(c, colour('#b39a55'), 0.4) : j % 2 ? c : shade(c, 1.05)),
    })
  }
  // A rolled young leaf stands in the centre.
  sweep((t) => shift(trunk(1), up, 0.34 * t).add(polar(phase, 0.03 * t)), (t) => 0.011 * (1.1 - t), mix(base, accent, 0.6), { rows: 5, cols: 6, tile: 3 })
  // The fruit stalk bends over and carries hands of fruit above the purple bud.
  const a = phase + 0.75
  const stalk = (t) => shift(trunk(0.98), polar(a, 0.2 * sin(min(1, t * 1.25) * pi * 0.5) + 0.015 * t), 1).addScaledVector(up, 0.17 * sin(t * 2.4) - 0.36 * t ** 1.6)
  sweep(stalk, (t) => 0.011 * (1 - 0.35 * t), mix(base, colour('#8d8f4a'), 0.4), { rows: 12, cols: 6, tile: 3 })
  for (let h = 0; h < 5; h++) {
    const at = stalk(0.5 + h * 0.075)
    for (let k = 0; k < 9; k++) {
      const q = a + (k * tau) / 9 + h * 0.35,
        out = polar(q, 1, 0.2).normalize()
      pulp(b, shift(at, out, 0.008), out, 0.075 - 0.006 * h, 0.0105, 0.0105, varied(colour(h < 2 ? '#c9c04a' : '#9fb345')), { bend: 0.38, face: up, rows: 5, cols: 5, keel: 0, neck: 0.5, shape: (t) => min(1, 0.45 + 3 * t) * sqrt(max(0, 1 - t ** 8)), minRows: 2 })
    }
  }
  const bud = stalk(1)
  bead(shift(bud, up, -0.045), 0.026, 0.06, colour('#6e2a45'), { axis: v(0, -1, 0), rows: 7, cols: 10, shape: (z) => 1 - 0.35 * z })
}

// Star of glossy bracts or a spiny pyramid above a funnel of strap leaves.
export function vase(b) {
  const { base, accent, phase, rng, random, blade, stem, m, p } = b
  const silver = m.form === 'vase'
  const n = m.count
  for (let i = 0; i < n; i++) {
    const t = (i + 0.4) / n,
      a = phase + i * turn
    const long = (silver ? 0.66 : 0.8) * (1 - 0.28 * t) * (0.92 + 0.16 * rng())
    const pitch = silver ? 0.35 + 1.75 * t : 0.18 + 1.35 * t
    const d = 1 / sqrt(1 + pitch * pitch)
    blade(polar(a, 0.025), a, long * d, long * d * pitch - long * (silver ? 0.14 : 0.3) * (1 - 0.5 * t), silver ? 0.062 : 0.036, base, {
      flutter: true,
      arch: long * (silver ? 0.14 : 0.24) * (1 - 0.35 * t),
      fold: silver ? 0.75 : 0.5,
      twist: 0.16 * random(),
      curve: 0.06 * random(),
      power: 0.3,
      flare: silver ? 0.1 : -0.3,
      rows: silver ? 20 : 14,
      cols: silver ? 8 : 6,
      minRows: silver ? 12 : 6,
      paint: (u, x, c) =>
        silver
          ? // Powdery silver crossbands with uneven edges.
            mix(shade(c, 0.86), colour('#e4ece6'), 0.72 * clamp(1.5 * cos(u * 31.42 + 0.7 * sin(3 * x + i)) + 0.2))
          : shade(c, 1.06 + 0.1 * u),
    })
  }
  const top = v(0, silver ? 0.46 : 0.36, 0)
  stem(origin, top, 0.016, 0.014, silver ? mix(accent, colour('#ffffff'), 0.3) : mix(base, accent, 0.5))
  if (!silver) {
    const tiers = [
      [9, 0.3, 0.2, 0.0],
      [8, 0.25, 0.62, 0.035],
      [6, 0.17, 1.5, 0.06],
    ]
    tiers.forEach(([k, long, pitch, y], l) => {
      for (let i = 0; i < k; i++) {
        const a = phase + (i * tau) / k + l * 0.4 + 0.1 * random(),
          size = long * (0.92 + 0.16 * rng()),
          d = 1 / sqrt(1 + pitch * pitch)
        blade(v(0, top.y + y - 0.01, 0), a, size * d, size * d * pitch, 0.036 - 0.005 * l, accent, {
          flutter: !!p.mount,
          tile: 3,
          arch: size * 0.12,
          fold: 0.55,
          power: 0.62,
          flare: -0.35,
          rows: 10,
          cols: 6,
          paint: (u, x, c) => shade(mix(accent, colour('#ff7a3c'), 0.22 * (1 - u)), 0.95 + 0.14 * u - 0.06 * abs(x)),
        })
      }
    })
    for (let i = 0; i < 9; i++) {
      const a = i * turn,
        r = 0.03 * sqrt(i / 9)
      pulp(b, polar(a, r, top.y + 0.03), polar(a, 0.22, 1).normalize(), 0.125 - 0.02 * (i / 9), 0.011, 0.011, mix(colour('#f3a934'), colour('#fff6d8'), rng() * 0.7), { face: polar(a), rows: 4, cols: 6, keel: 0, neck: 0.8 })
    }
    return
  }
  // Narrow, toothed pink bracts radiate from a dense cone.
  const pale = mix(accent, colour('#ffd2e4'), 0.4)
  for (let i = 0; i < 84; i++) {
    const t = i / 84,
      a = i * turn,
      pitch = -0.35 + 2.6 * t ** 1.3,
      long = 0.205 * (1 - 0.42 * t),
      d = 1 / sqrt(1 + pitch * pitch)
    blade(v(0, top.y + 0.13 * t, 0), a, long * d, long * d * pitch, 0.018, mix(accent, pale, rng() * 0.8), {
      tile: 3,
      arch: long * 0.1,
      fold: 0.7,
      power: 0.5,
      flare: -0.9,
      rows: 5,
      cols: 4,
      fine: i % 4 === 1,
      paint: (u, x, c) => shade(c, 0.86 + 0.24 * u),
    })
  }
  for (let i = 0; i < 11; i++) {
    const a = phase + i * turn,
      dir = polar(a, 1, 0.35 + 0.14 * i).normalize()
    trumpet(b, shift(v(0, top.y + 0.045 + 0.007 * i, 0), dir, 0.075), dir, 0.055, 0.0085, colour('#6d5bd0'), { flare: 1.3, lobes: 3, rows: 3, cols: 6, tip: colour('#a78be8') })
  }
}

// Stiff paddles on strong stalks. Each flower opens from a level, beaked bract.
export function paradise(b) {
  const { base, accent, phase, rng, random, varied, blade, m } = b
  for (let i = 0; i < m.count; i++) {
    const t = (i + 0.4) / m.count,
      a = phase + i * turn
    const from = polar(a, 0.075 * sqrt(1 - t)),
      high = 0.42 + 0.28 * t * (0.9 + 0.2 * rng())
    const at = polar(a, 0.3 * (1 - 0.7 * t), high)
    petiole(b, from, at, 0.0125, varied(mix(base, accent, 0.03)), { bow: 0.05, cols: 6, taper: 0.7, sheath: 0.4 })
    lamina(b, shift(at, up, -0.014), polar(a + 0.12 * random(), 1, 1.6 + 1.5 * t).normalize(), 0.35 * (0.88 + 0.2 * rng()), varied(mix(base, colour('#86a593'), 0.3)), {
      outline: (y) => [y + 0.05 * (1 - y), 0.2 * sin(pi * min(1, 0.06 + 0.94 * y) ** 0.72) ** 0.72],
      rows: 12,
      cols: 8,
      droop: 0.16,
      fold: 0.42,
      wave: 0.05,
      quilt: 0.006,
      vein: colour('#c9cf9a'),
    })
  }
  for (let i = 0; i < 5; i++) {
    const a = phase + 0.7 + i * turn,
      at = polar(a, 0.16 + 0.03 * i, 0.93 - 0.055 * i + 0.04 * random())
    petiole(b, polar(a, 0.02), at, 0.0105, base, { bow: 0.05, taper: 0.85 })
    const out = polar(a, 1, 0.16).normalize(),
      side = polar(a + pi / 2)
    // A boat-shaped beak, green with a red upper edge.
    b.patch(9, 10, 3, (u, t) => {
      const q = u * tau,
        r = 0.021 * sqrt(max(0, 1 - t)) * (0.75 + 1.1 * t * (1 - t))
      const pt = shift(at, out, 0.2 * t - 0.012).addScaledVector(side, r * 0.62 * cos(q)).addScaledVector(up, r * (sin(q) + 0.25))
      return [pt, mix(shade(mix(base, colour('#6d7f86'), 0.35), 0.95 + 0.12 * sin(q)), colour('#b5443f'), clamp(sin(q) * 1.6 - 0.5 + 0.4 * t))]
    }, { wrap: true, minRows: 4, minCols: 5 })
    for (let k = 0; k < 6; k++) {
      const pitch = 5 - k * 0.72,
        long = 0.17 + 0.012 * (k % 2),
        d = 1 / sqrt(1 + pitch * pitch)
      blade(shift(at, out, 0.03 + 0.012 * k), a + 0.3 * (k % 2 ? 1 : -1), long * d, long * d * pitch, 0.017, varied(accent), { tile: 3, fold: 0.7, power: 0.62, flare: -0.2, arch: 0.012, rows: 7, cols: 4, minRows: 3, paint: (u, x, c) => shade(accent, 0.92 + 0.2 * u) })
    }
    for (let k = 0; k < 2; k++) blade(shift(at, out, 0.045 + 0.03 * k), a, 0.105, 0.085, 0.0125, colour('#2f43c4'), { tile: 3, fold: 1, power: 0.4, flare: 0.9, arch: 0, rows: 6, cols: 4, paint: (u, x, c) => shade(c, 1.15) })
  }
}

// Low peace lily. Glossy lance leaves arch out below hooded white spathes.
export function peace(b) {
  const { base, accent, phase, rng, random, varied, bead, m } = b
  for (let i = 0; i < m.count + 3; i++) {
    const t = (i + 0.4) / (m.count + 3),
      a = phase + i * turn
    const at = polar(a, 0.26 * (1 - 0.65 * t), 0.24 + 0.3 * t + 0.05 * random())
    petiole(b, polar(a, 0.03), at, 0.0065, base, { bow: 0.12, cols: 5, sheath: 0.6 })
    lamina(b, at, polar(a + 0.2 * random(), 1, -0.15 + 1.1 * t).normalize(), 0.42 * (0.88 + 0.22 * rng()), varied(base, 0.4), {
      outline: (y) => [y + 0.07 * (1 - y) * min(1, 4 * y), 0.2 * sin(pi * y ** 0.72) ** 0.85],
      rows: 14,
      cols: 6,
      droop: 0.5,
      fold: 0.34,
      wave: 0.1,
      quilt: 0.01,
      vein: mix(base, colour('#a9c27a'), 0.5),
    })
  }
  const ivory = mix(accent, colour('#ffffff'), 0.5)
  for (let i = 0; i < 6; i++) {
    const a = phase + 0.5 + i * turn,
      at = polar(a, 0.1 + 0.045 * i, 0.93 - 0.045 * i + 0.04 * random())
    petiole(b, polar(a, 0.02), at, 0.005, mix(base, colour('#9fbc78'), 0.5), { bow: 0.05, cols: 5, taper: 0.8 })
    // The hood stands behind the spike and curls forward at its point.
    const face = polar(a, 1, 0.25).normalize()
    lamina(b, at, polar(a, 0.14, 1).normalize(), 0.24 * (0.92 + 0.14 * rng()), ivory, {
      face,
      outline: (y) => [y + 0.02, 0.4 * sin(pi * min(1, 0.05 + 0.95 * y) ** 0.68) ** 0.7 * (1 - 0.25 * y)],
      rows: 12,
      cols: 8,
      tile: 3,
      droop: -0.12,
      fold: 0.5,
      quilt: 0,
      flutter: true,
      paint: (y, x, c) => mix(shade(ivory, 1.3), colour('#a9c97f'), 0.55 * clamp(1 - 6 * y) + (abs(x) < 0.03 ? 0.18 : 0)),
    })
    const root = shift(at, face, 0.022)
    b.stem(at, shift(root, up, 0.012), 0.004, 0.004, ivory)
    bead(shift(root, up, 0.062), 0.0115, 0.056, colour('#efe7b4'), { axis: polar(a, 0.12, 1).normalize(), rows: 10, cols: 9, tile: 3, paint: (t, q, c) => shade(c, 0.92 + 0.2 * (0.5 + 0.5 * cos(5 * q + round(t * 10) * pi))) })
  }
}

// Croton. A dense bush whose stiff leaves age from green and gold to red.
export function croton(b) {
  const { base, accent, phase, rng, random, sweep, blade } = b
  const bark = colour('#85745a')
  const gold = colour('#f2c233'),
    red = colour('#b8202c')
  for (let i = 0; i < 8; i++) {
    const a = phase + i * turn,
      u = sqrt(i / 8)
    const top = polar(a, 0.3 * u, 0.86 - 0.32 * u * u + 0.07 * random())
    const path = (t) => polar(a, 0.045 * u + 0.4 * u * t ** 1.3, top.y * t)
    sweep(path, (t) => 0.0135 * (1 - 0.5 * t), bark, { rows: 7, cols: 6, tile: 3 })
    const n = 19
    for (let j = 0; j < n; j++) {
      const t = j / (n - 1),
        q = j * turn + a,
        young = t ** 1.5
      const at = path(0.3 + 0.7 * t),
        long = 0.27 * (1 - 0.38 * young) * (0.88 + 0.24 * rng())
      const pitch = -0.15 + 1.75 * young + 0.2 * random(),
        d = 1 / sqrt(1 + pitch * pitch)
      const old = clamp(1 - young + 0.35 * random())
      const lamella = mix(mix(base, gold, 0.12), red, old * (0.35 + 0.55 * rng())),
        rib = mix(gold, mix(accent, red, rng() * 0.5), old)
      blade(at, q, long * d, long * d * pitch, 0.041, lamella, {
        flutter: true,
        arch: long * 0.12,
        fold: 0.4,
        twist: 0.25 * random(),
        power: 0.62,
        rows: 9,
        cols: 6,
        paint: (y, x, c) => mix(shade(c, 1.05), rib, clamp(abs(x) < 0.05 ? 0.95 : abs(x) > 0.9 ? 0.55 : 0.75 * max(0, cos((y - 0.16 * abs(x)) * 9 * pi)) ** 2 * (1 - 0.5 * abs(x)))),
      })
    }
  }
}

// Maranta. Oval leaves lie almost flat on short, spreading stems.
export function prayer(b) {
  const { base, accent, phase, rng, random, varied, m } = b
  const red = colour('#d8404a'),
    dark = mix(shade(base, 0.5), colour('#0b4a22'), 0.6),
    pale = mix(base, colour('#7fd06a'), 0.45)
  const n = m.count + 1
  for (let i = 0; i < n; i++) {
    const t = (i + 0.3) / n,
      a = phase + i * turn
    const at = polar(a, 0.86 * sqrt(1 - t) * (0.88 + 0.2 * rng()), 0.24 + 0.5 * t + 0.12 * random())
    petiole(b, polar(a + 0.3, 0.38 * sqrt(1 - t)), at, 0.016, mix(shade(base, 1.2), colour('#a0555a'), 0.15), { bow: 0.12, cols: 5, sheath: 0.4 })
    lamina(b, at, polar(a + 0.35 * random(), 1, -0.06 + 0.55 * t).normalize(), 0.78 * (0.85 + 0.25 * rng()), varied(mix(base, accent, 0.2)), {
      outline: (y) => [y + 0.02 * (1 - y), 0.31 * sin(pi * y ** 0.85) ** 0.55],
      // Veins sweep forward from the midrib. Rows close up around each one.
      axisRow: (y) => y - 0.15 * sin(pi * y) ** 0.8,
      row: (j) => (j % 3 === 1 ? j - 0.72 : j % 3 === 2 ? j + 0.72 : j) / 21,
      rows: 21,
      cols: 8,
      droop: 0.14,
      fold: 0.18,
      quilt: 0.008,
      paint: (y, x, c, j) => {
        const q = abs(x)
        if (q < 0.03) return mix(pale, red, 0.3)
        if (j % 3 === 0 && q < 0.95) return red
        // Dark velvet between the pale centre and the lighter margin.
        if (q < 0.25) return pale
        return q < 0.75 ? dark : mix(c, dark, 0.35)
      },
    })
  }
}

// Torch ginger. Leafy canes with leaves in two rows stand beside bare
// stalks, each with a waxy cone of bracts above a broad skirt.
export function ginger(b) {
  const { base, accent, phase, rng, random, varied, sweep, blade, bead } = b
  for (let i = 0; i < 7; i++) {
    const a = phase + i * turn,
      foot = polar(a, 0.17 * sqrt((i + 0.4) / 7))
    const h = 0.98 - 0.22 * rng() * (i ? 1 : 0),
      lean = 0.1 + 0.2 * sqrt(i / 7)
    const path = (t) => shift(foot, polar(a, lean * t ** 1.8, h * t), 1)
    sweep(path, (t) => 0.0125 * (1 - 0.6 * t), mix(base, colour('#8d8a4d'), 0.3), { rows: 9, cols: 6, tile: 3, minRows: 4 })
    const rank = a + pi / 2 + 0.5 * random()
    for (let j = 0; j < 11; j++) {
      const t = 0.3 + (0.7 * j) / 10.5,
        long = 0.27 * (0.75 + 0.5 * sin(pi * (j + 1) / 13))
      blade(path(t), rank + (j % 2) * pi + 0.12 * random(), long * 0.86, long * (0.3 + 0.75 * t * t), 0.029, varied(base), { flutter: true, arch: long * 0.2, fold: 0.4, power: 0.6, twist: 0.2 * random(), rows: 8, cols: 4, paint: (u, x, c) => (abs(x) < 0.05 ? shade(c, 1.3) : c) })
    }
  }
  const pink = colour('#ffd9d8')
  for (let i = 0; i < 4; i++) {
    const a = phase + 1 + i * 1.62,
      foot = polar(a, 0.14),
      at = polar(a, 0.3 + 0.03 * i, 0.52 + 0.075 * i)
    petiole(b, foot, at, 0.0105, mix(base, accent, 0.18), { bow: 0.03, taper: 0.9 })
    const axis = polar(a, 0.12, 1).normalize()
    const skin = (t, x, c) => shade(mix(c, pink, 0.35 * abs(x) ** 6), 1.02 + 0.08 * t)
    // Two whorls of broad reflexed bracts, then tight scales on the cone.
    corolla(b, at, 0.118, accent, { axis, petals: 7, cup: -0.12, width: 0.36, round: 5, curl: 0.5, throat: shade(accent, 0.72), rows: 6 })
    corolla(b, shift(at, axis, 0.012), 0.094, accent, { axis, petals: 8, cup: 0.22, width: 0.32, round: 5, curl: 0.5, spin: 1, throat: shade(accent, 0.72), rows: 6 })
    const cone = (t) => 0.043 * sqrt(max(0, 1 - (0.96 * t) ** 2.4))
    bead(shift(at, axis, 0.032), 0.037, 0.056, shade(accent, 0.7), { axis, rows: 6, cols: 10 })
    const side = polar(a + pi / 2),
      front = side.clone().cross(axis)
    for (let k = 0; k < 48; k++) {
      const t = (k + 0.5) / 48,
        q = k * turn
      const out = shift(front.clone().multiplyScalar(cos(q)), side, sin(q)),
        root = shift(at, axis, 0.012 + 0.074 * t).addScaledVector(out, cone(t) * 0.86)
      const dir = shift(out.clone().multiplyScalar(0.55 * (1 - t) + 0.12), axis, 0.8 - 0.35 * t).addScaledVector(out, -0.7 * t * t).normalize()
      blade(root, dir, 0.036 * (1 - 0.4 * t), 0, 0.0125 * (1 - 0.25 * t), accent, { axis: out, tile: 3, arch: 0.003, fold: 0.2, power: 0.4, flare: 0.3, rows: 3, cols: 4, minRows: 2, fine: k % 4 === 3, paint: skin })
    }
  }
}

// Screw pine. The trunk forks, every branch ends in a spiral tuft of stiff
// toothed straps, and stilt roots run down into the soil.
export function pandanus(b) {
  const { base, accent, phase, rng, random, varied, sweep, blade, close } = b
  const bark = colour('#9a8567'),
    ring = (t, a, c) => shade(c, 0.93 + 0.11 * cos(70 * t) + 0.05 * cos(4 * a))
  const trunk = (t) => polar(phase, 0.05 * sin(2.4 * t), 0.44 * t)
  sweep(trunk, (t) => 0.036 * (1 - 0.15 * t), bark, { rows: 18, cols: 11, tile: 3, minRows: 5, paint: ring })
  for (let j = 0; j < 13; j++) {
    const a = j * turn,
      from = trunk(0.2 + 0.36 * rng()),
      reach = 0.09 + 0.6 * from.y * (0.8 + 0.4 * rng())
    const path = (t) => polar(a, 0.02 + reach * sin(t * pi * 0.5) ** 0.9, from.y * (1 - t ** 1.35))
    sweep(path, (t) => 0.0125 * (1 - 0.1 * t), mix(bark, colour('#7a6248'), rng() * 0.6), { rows: 7, cols: 6, tile: 3, paint: ring })
  }
  const heads = 5
  for (let k = 0; k < heads; k++) {
    const a = phase + k * turn,
      from = trunk(k ? 0.8 + 0.05 * k : 1),
      top = polar(a, k ? 0.26 + 0.05 * random() : 0.05, k ? 0.66 + 0.06 * random() : 0.8)
    const path = (t) => mix(from, top, t).addScaledVector(polar(a), 0.05 * sin(pi * t))
    sweep(path, (t) => 0.025 - 0.004 * t, bark, { rows: 9, cols: 9, tile: 3, paint: ring })
    const n = close ? 48 : 38
    for (let i = 0; i < n; i++) {
      const t = i / n,
        q = i * 2.02 + k,
        long = 0.36 * (1 - 0.35 * t) * (0.92 + 0.14 * rng())
      const pitch = -0.35 + 3 * t ** 1.35,
        d = 1 / sqrt(1 + pitch * pitch)
      blade(shift(path(1), up, -0.035 * (1 - t)), q, long * d, long * d * pitch - long * 0.2 * (1 - t), 0.0155, varied(mix(base, accent, 0.25 * t)), {
        flutter: true,
        arch: long * 0.16,
        fold: 0.85,
        power: 0.3,
        flare: -1.25,
        rows: 9,
        cols: 4,
        minRows: 4,
        edge: (u, x) => 1 + 0.1 * (round(u * 9) % 2) * (abs(x) > 0.9 ? 1 : 0),
        paint: (u, x, c) => (abs(x) > 0.9 ? mix(c, colour('#c8b277'), 0.35) : c),
      })
    }
  }
}
export const tropicForms = { ear: aroid, taro: aroid, caladium: aroid, anthurium: aroid, monstera: aroid, split: aroid, banana, bromeliad: vase, vase, paradise, peace, croton, prayer, ginger, pandanus }
