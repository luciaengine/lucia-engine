import { compound } from './edible.js'
import { flower } from './parts.js'
import { origin, up, polar, shift, shade, mix, colour, turn, pi } from './brush.js'
import { grassTree, saltbush, desertPea, emuBush, doubleFlowers, tulip, lavender } from './bower.js'
const { sin, cos, sqrt, max } = Math
// Round double heads as whorls of ruffled petals from the outside in:
// count, tilt at the base, tilt at the tip, length and width.
const pompom = [
  [12, 1.7, 2.15, 1, 0.23],
  [12, 1.35, 1.75, 1, 0.22],
  [12, 1.02, 1.35, 0.98, 0.21],
  [10, 0.7, 1.05, 0.9, 0.2],
  [8, 0.4, 0.75, 0.82, 0.2],
  [6, 0.12, 0.5, 0.72, 0.2],
]
function marigold(b) {
  const { sweep, base, accent, phase, rng, random, varied, m: { count } } = b
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i,
      h = 0.58 + 0.42 * rng(),
      r = sqrt(i / count)
    const path = (t) => polar(a + 0.15 * sin(6 * t + i), r * (0.23 + 0.25 * t), h * t + 0.037 * sin(t * pi * 2))
    sweep(path, (t) => 0.007 * (1.07 - 0.58 * t), base, { rows: 8, cols: 5 })
    for (let k = 0; k < 9; k++) {
      const t = (k + 0.5) / 9
      compound(b, path(0.13 + 0.852 * t), k * turn + a, 0.078 * (0.8 + 0.35 * rng()) * (1.1 - 0.4 * t), 3, varied(base), {
        rise: 0.45 + 0.3 * random(),
        wide: 0.19,
        tooth: 0,
        rows: 3,
        cols: 2,
        droop: 0.4,
        tip: 1,
      })
    }
    flower(b, path(1), 0.078 * max(0.8, h), varied(accent), pompom, {
      axis: polar(a, 0.3, 0.95).normalize(),
      tip: 0.3,
      cup: 0.2,
      sepals: 5,
      stalk: 0.2,
      turnBy: i,
      petal: { wave: 0.3, waves: 1.5, rows: b.close ? 9 : 5, cols: 2, light: [0.62, 1.08], tile: 2 },
    })
  }
}
const garden = {
  grasstree: grassTree,
  saltbush,
  desertPea,
  emu: emuBush,
  rose: doubleFlowers,
  peony: doubleFlowers,
  marigold,
  dahlia: doubleFlowers,
  tulip,
  lavender,
}
export const herbs = (b) => garden[b.m.form](b)
export function plantations(b) {
  const {
    bead,
    blade,
    bloom,
    stem,
    phase,
    base,
    accent,
    rng,
    random,
    varied,
    m: { form: f, count, width: w },
  } = b
  const tea = f === 'tea',
    tobacco = f === 'tobacco',
    coffee = f === 'coffee',
    cocoa = f === 'cocoa'
  const bark = tobacco ? base : colour('#705342')
  stem(origin, up, cocoa ? 0.043 : 0.022, 0.005, bark, { cols: 12 })
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      t = (i + 0.5) / count
    if (tobacco) {
      blade(
        shift(origin, up, 0.07 + 0.78 * t),
        a,
        0.38 - 0.19 * t,
        0.19 * t - 0.079,
        w * (1 - 0.51 * t),
        base,
        { ripple: 0.16, arch: 0.15, twist: 0.31 * random() },
      )
      if (i < 9) {
        const pt = polar(a, 0.058, 1 + 0.085 * rng())
        stem(up, pt, 0.004, 0.009, base)
        bloom(pt, 0.036, accent, 5, 1, 0.57, { small: true })
      }
      continue
    }
    const start = shift(origin, up, tea ? 0.031 : (cocoa ? 0.38 : 0.126) + t * (cocoa ? 0.54 : 0.722))
    const end = polar(
      a,
      (tea ? 0.57 : 0.486) * (1 - 0.58 * t ** 3),
      tea ? 0.54 + 0.29 * t + 0.18 * rng() : start.y + 0.106 + 0.131 * rng(),
    )
    const sway = random() * 0.069
    const path = (u) =>
      mix(start, end, u)
        .addScaledVector(polar(a + pi / 2), sway * sin(pi * u))
        .addScaledVector(up, (tea ? -0.07 : 0.048) * sin(pi * u))
    b.sweep(path, (u) => 0.003 + (tea ? 0.013 : 0.009) * (1 - u), bark, { rows: 9, cols: 7 })
    const nodes = tea ? 16 : 9
    for (let j = 1; j <= nodes; j++) {
      const u = j / nodes
      const p = path(tea ? 0.19 + 0.81 * u : u)
      for (const sign of coffee ? [1, -1] : [j % 2 ? 1 : -1]) {
        const ang = a + sign * (1.43 - 0.66 * u) + random() * (tea ? 0.89 : 0.36)
        const size = (0.84 + rng() * 0.32) * (1 - 0.23 * u ** 4)
        blade(
          p,
          ang,
          size * w * (cocoa ? 4.2 : tea ? 4.08 : 3.35),
          (tea ? 0.062 : cocoa ? -0.089 : -0.034) + 0.069 * random(),
          w * size * (coffee ? 0.74 : tea ? 1.14 : 1),
          tea ? mix(base, accent, u ** 4 * 0.64) : shade(base, 0.71 + 0.43 * u),
          {
            arch: (0.021 + 0.029 * rng()) * size,
            twist: random() * 0.49,
            curve: random() * w * 0.43,
            ripple: coffee ? 0.139 : 0.073,
            rows: b.close ? 20 : 11,
            cols: b.close ? 10 : 6,
            power: tea ? 0.64 : 0.78,
          },
        )
        if (coffee && j < 8)
          for (let k = 0; k < 3; k++) {
            const berry = shift(p, polar(ang + k), 0.021).addScaledVector(up, 0.011 * random())
            bead(berry, 0.014, 0.016, rng() < 0.74 ? accent : base, { cols: 9, rows: 6 })
          }
      }
    }
    if (cocoa) {
      const pod = polar(a, 0.074, 0.23 + i * 0.056)
      stem(shift(origin, up, pod.y + 0.043), pod, 0.006, 0.005, bark)
      bead(pod, 0.037, 0.082, varied(accent), {
        axis: polar(a, 0.34, -0.94).normalize(),
        cols: 24,
        rows: 11,
        shape: (z, x) => (1 + 0.119 * cos(10 * x)) * (1 + 0.19 * z),
      })
    }
  }
}
export { clipped as landscaping } from './clipped.js'
