import { polar, turn, pi } from './brush.js'
import { heliconia, dumbcane, velvetLeaf, heartLeaf, nerve, spiralFlag } from './jungle.js'
const { sin, cos, abs, sqrt } = Math

// Place the veins in leaf coordinates so they follow the folds and the
// backwards sweep of each heart lobe even on a drooping blade.
function patterned({ m, phase, random, rng, stem, blade, base, accent, close }) {
  const { count, width } = m
  const rings = 8,
    reach = 0.55,
    length = 0.501
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase + random() * 0.16,
      t = (i + rng()) / count
    const at = polar(a, 0.094 * sqrt(1 - t))
    const root = at
      .clone()
      .add(
        polar(a, reach * (1 - 0.71 * t), 0.31 + t * 0.47 + random() * 0.083),
      )
    stem(at, root, 0.011, 0.006, base)
    const scale = 0.88 + rng() * 0.22
    const long = length * scale * (1 - 0.39 * t),
      down = -0.103 + 0.432 * t
    blade(root, a, long, down, width * scale, base, {
      rows: close ? 40 : 24,
      cols: close ? 20 : 12,
      minRows: 14,
      minCols: 10,
      flutter: true,
      arch: 0.087,
      twist: random() * 0.21,
      power: 0.719,
      flare: -0.18,
      fold: 0.236,
      mid(t) {
        return root
          .clone()
          .add(polar(a, long * t, down * t + 0.083 * sin(pi * t)))
      },
      ripple: 0.04,
      paint(t, x, c) {
        const u = abs(x),
          rib = cos((t - 0.15 * u) * rings * 2 * pi),
          centre = u < 0.04
        const amount = centre
          ? 0.91
          : u > 0.83 && u < 0.99
            ? 0.84
            : u < 0.41 + 0.227 * rib
              ? 0.654
              : 0.019
        return c.lerp(accent, amount)
      },
    })
  }
}

export const understoryForms = {
  seguine: dumbcane,
  veitchiana: patterned,
  mamei: heartLeaf,
  pastazanum: heartLeaf,
  verrucosum: velvetLeaf,
  albivenis: nerve,
  chartacea: heliconia,
  hirsuta: heliconia,
  rostrata: heliconia,
  scaber: spiralFlag,
}
