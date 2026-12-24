import { origin, polar, turn, pi, mix, colour, up, shift, shade } from './brush.js'
import { needle, pulp, strand, trumpet } from './organs.js'
const { sin, cos, abs, sqrt, max, min } = Math

// Ball moss. Wiry threads leave the centre in every direction and curl back.
function ballMoss(b) {
  const { m, phase, base, accent, random, rng, stem } = b
  const grey = mix(base, colour('#a3b094'), 0.7)
  for (let i = 0; i < m.count * 3; i++) {
    const n = m.count * 3,
      y = 1 - (1.62 * (i + 0.5)) / n,
      a = phase + i * turn,
      ring = sqrt(max(0, 1 - y * y))
    const dir = polar(a, ring, y),
      long = 0.44 * (0.72 + 0.45 * rng()),
      curl = 0.5 + 0.6 * rng()
    // Tips hook back towards the plant, whichever way the leaf set out.
    const down = shift(polar(a + 1.9 + 0.9 * random(), 1, -0.45), dir, -0.5).normalize()
    strand(
      b,
      (t) => shift(origin, dir, long * (t - 0.42 * curl * t * t)).addScaledVector(down, long * curl * (0.5 * t * t + 0.12 * t ** 3)),
      0.017,
      b.varied(mix(grey, accent, 0.4 * rng()), 0.5),
      { rows: 6, side: polar(a + pi / 2, 1, 0.5 * random()), fine: i % 3 === 0, flutter: true },
    )
  }
  for (let i = 0; i < 9; i++) {
    // Thin upright stalks end in a few small bracts and seed capsules.
    const a = phase + i * turn,
      dir = polar(a, 0.42 * sqrt(i / 9), 1).normalize(),
      tip = shift(origin, dir, 0.47 + 0.08 * random())
    stem(shift(origin, dir, 0.1), tip, 0.0055, 0.0035, mix(grey, colour('#8c7a52'), 0.4), { cols: 4 })
    for (let k = 0; k < 2; k++) pulp(b, tip, shift(dir, polar(a + k * 2.6), 0.35).normalize(), 0.085, 0.0095, 0.0095, mix(accent, colour('#8a6a4a'), 0.5), { rows: 4, cols: 5, keel: 0, neck: 0.7 })
  }
}

// Tillandsia tectorum. Long white hairs give every thin leaf a fuzzy coat.
function snowball(b) {
  const { m, phase, base, random, rng } = b
  const snow = colour('#e9ede4'),
    silver = mix(mix(base, colour('#9db39a'), 0.4), snow, 0.5)
  for (let i = 0; i < m.count; i++) {
    const t = (i + 0.5) / m.count,
      a = phase + i * turn,
      pitch = -0.55 + 3.2 * t ** 1.5
    const dir = polar(a, 1, pitch).normalize(),
      long = 0.5 * (1 - 0.32 * t) * (0.88 + 0.24 * rng()),
      side = polar(a + pi / 2),
      out = side.clone().cross(dir).normalize()
    if (out.y < 0) out.negate()
    // Soft leaves arch over, and each sweeps a little to one side.
    const bend = 0.7 - 0.3 * t,
      sweep = 0.55 * random(),
      path = (s) => shift(origin, dir, long * s).addScaledVector(out, bend * long * (0.9 * s - 1.6 * s * s)).addScaledVector(side, sweep * long * s * s)
    b.patch(7, 2, 3, (u, s) => {
      const x = 2 * u - 1
      return [path(s).addScaledVector(side, x * 0.019 * (1 - s) ** 0.75 + 0.0001).addScaledVector(out, 0.011 * abs(x) * (1 - s)), shade(silver, 0.72 + 0.34 * s + 0.08 * abs(x))]
    }, { minRows: 3, minCols: 2, flutter: true })
    for (let k = 0; k < 46; k++) {
      const s = 0.06 + (0.93 * k) / 46,
        q = (k % 2 ? 1 : -1) * (0.9 + 0.35 * random())
      const hair = shift(side.clone().multiplyScalar(sin(q)), out, cos(q) * 0.8).addScaledVector(dir, 1.25).normalize()
      needle(b, path(s).addScaledVector(side, (k % 2 ? 1 : -1) * 0.015 * (1 - s) ** 0.75), hair, 0.019 * (1 - 0.3 * s) * (0.7 + 0.6 * rng()), 0.0045, snow, { across: dir, fine: k % 2 === 1 })
    }
  }
}
function rosette(b) {
  const { m, phase, base, accent, blade, sweep, bloom, rng, random } = b
  const f = m.form,
    red = f === 'sanguinea',
    striped = f === 'chantinii',
    pendant = f === 'complanata',
    slim = f === 'monostachia'
  const yellow = colour('#ffc40b'),
    white = colour('#fff8dc')
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      t = i / m.count
    const tilt =
      (red ? -0.236 : pendant ? -0.871 : striped ? 0.136 : -0.167) +
      t * (red ? 1.231 : pendant ? 2.394 : 1.512)
    const len = (red ? 0.704 - 0.459 * t : 0.676 - 0.131 * t) * (0.867 + 0.228 * rng())
    const inner = red && t > 0.484
    blade(origin, a, len * cos(tilt), len * sin(tilt), m.width, inner ? accent : base, {
      rows: striped ? 30 : 13,
      cols: 6,
      minRows: striped ? 16 : 5,
      flutter: true,
      arch: 0.179 * (1 - 0.816 * t),
      fold: 0.464,
      power: 0.433,
      twist: random() * 0.267,
      flare: -0.364,
      paint(s, x, c) {
        if (striped) return c.lerp(white, cos(44 * s + x * 0.88) > 0.498 ? 0.517 : 0.014)
        if (red && !inner) return c.lerp(accent, 0.735 * (1 - s) ** 3)
        return c
      },
    })
  }
  if (red) {
    // Tubular flowers sit deep in the cup and rise from its floor.
    for (let i = 0; i < 11; i++) {
      const a = phase + i * turn,
        r = 0.045 * sqrt(i / 11)
      trumpet(b, polar(a, r * 0.5, 0.02), polar(a, 0.16 + r, 1).normalize(), 0.215 - 0.05 * (i / 11), 0.0115, mix(yellow, white, 0.25 * rng()), { lobes: 3, flare: 1.15, cut: 0.3, rows: 4, cols: 6 })
    }
    return
  }
  if (slim) {
    // A neat cylinder of pressed bracts: green with brown stripes, red above.
    const top = (t) => polar(phase, 0.03 * t, t * 0.97),
      brown = colour('#5b2f1e'),
      pale = mix(base, colour('#cfe0a0'), 0.55)
    sweep(top, (t) => (t < 0.5 ? 0.012 : 0.029 * sqrt(max(0.02, 1 - ((t - 0.5) / 0.5) ** 4))), base, { rows: 14, cols: 8, tile: 3 })
    for (let i = 0; i < 9; i++) blade(top(0.12 + 0.045 * i), phase + i * turn, 0.05, 0.1, 0.02, base, { rows: 5, cols: 4, fold: 0.7, arch: -0.01 })
    const n = 78
    for (let j = 0; j < n; j++) {
      const t = j / n,
        a = phase + j * turn,
        fade = sqrt(max(0.05, 1 - t ** 5))
      const tint = t < 0.66 ? pale : mix(accent, colour('#ff7a3a'), 0.3 * rng())
      blade(top(0.5 + 0.47 * t).add(polar(a, 0.024 * fade)), a, 0.0125 * fade, 0.062, 0.0215 * fade + 0.004, tint, {
        axis: up,
        tile: 3,
        rows: 4,
        cols: 6,
        fold: 0.42,
        arch: -0.002,
        power: 0.42,
        flare: -0.4,
        fine: j % 4 === 3,
        paint: (s, x, c) => (t < 0.66 && abs(cos(x * 7)) < 0.45 ? mix(c, brown, 0.72) : shade(c, 1.1)),
      })
      if (t > 0.12 && t < 0.6 && j % 7 === 3) trumpet(b, top(0.53 + 0.47 * t).add(polar(a, 0.03)), polar(a, 1, 0.7).normalize(), 0.05, 0.009, white, { lobes: 3, flare: 1.2, rows: 3, cols: 6 })
    }
    return
  }
  if (pendant) {
    for (let i = 0; i < 10; i++) {
      const a = phase + turn * i,
        h = 0.21 + random() * 0.151
      const path = (t) => polar(a, 0.66 * t, h * t + 0.221 * sin(pi * t) - 0.424 * t * t)
      sweep(path, 0.006, accent, { rows: 10, minRows: 6 })
      for (let k = 0; k < 6; k++) {
        const at = path(0.763 + k * 0.044)
        const tip = blade(at, a + k * turn, 0.053, -0.063, 0.018, accent, { fold: 0.92 })
        if (k % 3 === 0)
          bloom(tip, 0.021, colour('#ac49af'), 3, 1, 0.62, {
            axis: polar(a, 1, -1).normalize(),
            small: true,
          })
      }
    }
    return
  }
  const cone = striped ? 0.074 : 0.133
  const path = (t) => polar(phase, 0.053 * t, t * 0.948)
  sweep(path, 0.016, base)
  for (let i = 0; i < 7; i++) {
    const a = phase + turn * i
    blade(
      path(0.54 + 0.036 * i),
      a,
      0.227,
      striped ? (i < 4 ? -0.159 : 0.079) : 0.114,
      0.047,
      accent,
      { power: 0.648, fold: 0.663 },
    )
  }
  const count = striped ? 28 : 63
  for (let j = 0; j < count; j++) {
    const t = j / count,
      a = phase + j * turn
    const r = cone * (1 - 0.779 * t ** 3)
    const at = path(0.691 + 0.309 * t)
    const tint = mix(accent, yellow, t ** 1.19)
    const tip = blade(at, a, r, 0.069, 0.034, tint, {
      rows: 6,
      fold: 0.768,
      power: 0.567,
    })
    if (striped && j % 3 === 0) blade(tip, a, 0.029, 0.047, 0.018, yellow, { fold: 0.93 })
  }
}
// Rhipsalis. Threads thinner than a pencil lead fork again and again as they
// hang, with small translucent berries along the younger stems.
function mistletoe(b) {
  const { m, phase, base, accent, sweep, bead, random, rng } = b
  const green = mix(base, colour('#86a85c'), 0.4)
  function thread(at, a, long, r, depth) {
    const drift = 0.1 * random(),
      fan = depth === 3 ? 0.17 * rng() : 0.045 * rng()
    const path = (t) =>
      shift(at, polar(a), fan * sin(min(1, t * 1.6) * pi * 0.5))
        .addScaledVector(polar(a + pi / 2), long * drift * sin(3 * t))
        .addScaledVector(up, (depth === 3 ? 0.05 * sin(pi * min(1, t * 1.4)) : 0) - long * t)
    sweep(path, (t) => r * (1 - 0.12 * t), b.varied(green, 0.4), { rows: depth === 3 ? 7 : 4, cols: 3, tile: 3, minRows: 3, minCols: 3, flutter: depth < 2 })
    if (depth < 2)
      for (let k = 0; k < 2; k++)
        if (rng() < 0.3) {
          const q = polar(rng() * 6.28)
          bead(shift(path(0.2 + 0.7 * rng()), q, r * 2), r * 2.1, r * 2.3, mix(accent, colour('#ffffff'), 0.35), { rows: 4, cols: 6, tile: 3, paint: (t, x, c) => shade(c, 1.05) })
        }
    if (!depth) return
    const n = rng() < 0.25 ? 3 : 2
    for (let k = 0; k < n; k++) thread(path(1), a + (k - (n - 1) / 2) * 1.7 + 0.5 * random(), long * (0.55 + 0.45 * rng()), r * 0.86, depth - 1)
  }
  const starts = Math.ceil(m.count * 0.68)
  for (let i = 0; i < starts; i++) thread(polar(phase + i * turn, b.p.mount ? 0 : 0.05 * sqrt(i / starts)), phase + i * turn, 0.27 * (0.6 + 0.6 * rng()), m.width * 0.68, 3)
}
export const epiphyticForms = {
  recurvata: ballMoss,
  tectorum: snowball,
  monostachia: rosette,
  complanata: rosette,
  conifera: rosette,
  sanguinea: rosette,
  chantinii: rosette,
  baccifera: mistletoe,
}
