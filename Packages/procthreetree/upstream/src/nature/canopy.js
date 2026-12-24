import { random as seeded } from '../random.js'
import { v, up, polar, shift, shade, mix, colour, turn, pi } from './brush.js'
import { tropicForms } from './tropics.js'
const { sin, cos, sqrt, max, round } = Math
export function bamboo(b) {
  const {
    sweep,
    blade,
    stem,
    base,
    accent,
    rng,
    random,
    close,
    varied,
    phase,
    m: { form: f }, p, patch,
  } = b
  const cane = f === 'cane',
    fountain = f === 'fountain'
  const count = p.stemCount ?? b.m.count
  const w = cane ? b.m.width : Math.min(0.025, p.stemThickness / (2 * p.height))
  const bladeLength = f === 'giant' ? 0.39 : fountain ? 0.092 : b.m.height > 12 ? 0.193 : 0.158
  const leaf = cane ? 0 : Math.min(0.06, bladeLength / p.height) * p.bladeScale
  const structure = seeded(p.seed + 741)
  const white = colour('#ffffff')
  function spray(at, angle, rise, span, parent) {
    if (p.branchCards !== 'off') {
      const yaw = angle + (parent - angle) * p.cardAlignment
      const length = (span + leaf) * (1 + p.cardVariation * random())
      const axis = polar(yaw, 1, rise - p.cardDroop).normalize()
      const right = polar(yaw + pi / 2)
      const roll = rng() * pi
      for (let i = 0; i < (p.branchCards === 'crossed' ? 2 : 1); i++) {
        const side = right.clone().applyAxisAngle(axis, roll + i * pi / 2)
        patch(2, 2, 2 + i, (u, t) => [
          shift(at, axis, length * t).addScaledVector(side, (u - 0.5) * length * 0.84)
            .addScaledVector(up, -length * 0.15 * t * t), white,
        ], { flutter: true })
      }
      return
    }
    const end = shift(at, polar(angle, 1, rise), span)
    stem(at, end, w * 0.088, w * 0.022, base, { cols: 3, rows: 2 })
    for (let q = 0; q < p.bladeCount; q++) {
      const t = (q + 1) / p.bladeCount
      const len = leaf * (0.72 + 0.55 * rng())
      blade(mix(at, end, t), angle + (q % 2 ? -1 : 1) * (1 - t * 0.72 + 0.24 * random()),
        len, len * (rise * 0.6 - 0.55 * t + 0.25 * random()), len * 0.106, varied(accent),
        { arch: len * 0.22, fold: 0.24, curve: random() * len * 0.17,
          rows: close ? 5 : 3, cols: close ? 2 : 1, minRows: 2, minCols: 1, flutter: true, fine: q % 2 === 1 })
    }
  }
  for (let j = 0; j < count; j++) {
    const a = phase + j * turn,
      h = j ? 0.72 + 0.31 * (cane ? rng() : structure()) : 1,
      r = w * (0.88 + 0.21 * (cane ? rng() : structure())),
      n = cane ? round(h * 12) : Math.min(76, max(12, round(p.height * h / (f === 'giant' ? 0.46 : 0.29))))
    const start = polar(a, sqrt(j / count) * (fountain ? 0.11 : cane ? 0.16 : 0.094))
    const arc = (fountain ? 0.32 : cane ? 0.095 : 0.06) * sqrt(j / count) * (0.5 + (cane ? rng() : structure()))
    const path = (t) =>
      shift(start, up, h * t)
        .addScaledVector(polar(a), arc * t ** 2 + 0.011 * sin(pi * t))
        .addScaledVector(polar(a + pi / 2), 0.009 * sin(t * 5))
    const c = varied(base)
    const radius = (t) => r * (1 - (cane ? 0.49 : 0.91) * t * t)
    // Buddha belly joints swell like bottles, widest just above each node.
    const swell = (t) => 0.85 + 1.75 * sin(pi * ((t * n + 1e-6) % 1) ** 0.72) ** 1.2 * (1 - 0.8 * t)
    sweep(path, (t) => radius(t) * (f === 'belly' ? swell(t) : 1), c, {
      rows: n * (close ? 5 : f === 'belly' ? 4 : 3),
      cols: close ? 12 : 8,
      minRows: Math.min(n, 63),
      minCols: 4,
      paint: (t, x) =>
        shade(
          f === 'striped' && cos(4 * x) > 0.7 ? accent : c,
          0.86 + 0.15 * t + 0.09 * cos(3 * x + 2 * t),
        ),
    })
    for (let k = 1; k < n; k++) {
      const t = k / n,
        at = path(t),
        ratio = radius(t)
      stem(
        path(t - (cane ? 0.004 : 0.035 / n)),
        path(t + (cane ? 0.003 : 0.029 / n)),
        ratio * 1.18,
        ratio * 1.07,
        mix(c, colour('#e9d69a'), 0.43),
        { cols: close ? 12 : 7 },
      )
    }
    if (!cane) {
      const branches = seeded(p.seed + 501 + j * 351)
      const start = fountain ? 0.16 : (f === 'giant' || f === 'moso' || f === 'belly' ? 0.44 : 0.27) + 0.09 * (2 * branches() - 1)
      for (let k = 0; k < p.branchCount; k++) {
        const t = round(n * (start + (0.99 - start) * k / p.branchCount)) / n
        const at = path(t), dir = a + k * turn + 0.3 * (2 * branches() - 1)
        const reach = (0.08 + 0.11 * branches()) * (1.26 - 0.95 * t)
        const tip = shift(at, polar(dir, 1, 0.28 + 0.62 * branches()), reach)
        stem(at, tip, radius(t) * 0.27, w * 0.04, c, { cols: 4 })
        for (let q = 0; q <= p.subBranches; q++) {
          const u = (q + 1) / (p.subBranches + 1)
          const angle = dir + (q % 2 ? -1 : 1) * (1.18 - u + random() * 0.28)
          const distribution = p.branchCards === 'off' ? 0 : p.cardDistribution
          spray(mix(at, tip, u + distribution * (1 - u)), angle, random() * 0.55 + 0.27,
            reach * (0.29 + 0.38 * rng()), dir)
        }
      }
      spray(path(1), a, 1.5, 0.024, a)
      continue
    }
    const nLeaves = 15
    for (let i = 0; i < nLeaves; i++) {
      const t = i / nLeaves,
        len = (0.105 + 0.054 * rng()) * 2
      blade(
        path(0.86 + t * 0.14),
        i * turn + a,
        len * (1 - 0.81 * t),
        len * (t * 1.47 - 0.46),
        0.015,
        accent,
        { arch: len * 0.47, twist: 0.74 * random(), power: 0.57, flare: -0.54 },
      )
    }
  }
}
export function tropical(b) {
  const make = tropicForms[b.m.form]
  if (make) return make(b)
  // Cordyline. Spiral leaves near the top of a ringed cane.
  const { blade, sweep, base, accent, rng, random, phase, close, varied, m: { count, width: w } } = b
  const stemHeight = 0.64
  sweep(
    (t) => v(0.046 * t * t, stemHeight * t, 0),
    (t) => 0.021 * (1.28 - 0.49 * t),
    mix(base, colour('#8a7458'), 0.7),
    { rows: 32, tile: 3, paint: (t, a, c) => shade(c, 0.93 + 0.12 * sin(73 * t + 3 * a)) },
  )
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      t = (i + 0.37) / count
    const l = (0.89 + rng() * 0.21) * (1 - 0.3 * t ** 5)
    const len = l * 0.47
    blade(
      v(0.069 * stemHeight, stemHeight * (0.77 + 0.23 * t), 0),
      polar(a),
      len * (1 - 0.64 * t),
      len * (1.52 * t - 0.48),
      w * l,
      varied(mix(base, accent, 0.6 * rng())),
      { arch: len * 0.235, twist: random() * 0.39, fold: 0.33, curve: random() * 0.082, flare: 0.035, ripple: 0.074, rows: close ? 30 : 16, cols: close ? 14 : 8 },
    )
  }
}
export { vines as climbers } from './bower.js'
