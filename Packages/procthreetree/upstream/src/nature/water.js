import { origin, up, polar, shift, shade, mix, turn, pi, tau } from './brush.js'
import { ruffle, bladderwrack, giantKelp } from './sheets.js'
const { sqrt, sin, cos, max } = Math
export function water(b) {
  const {
    patch,
    sweep,
    bead,
    blade,
    phase,
    base,
    accent,
    close,
    rng,
    random,
    varied,
    m: { form: f, count, width: w },
  } = b
  if (f === 'waterLettuce') {
    // Overlapping spoon-shaped leaves, pleated from the socket to a scalloped rim.
    for (let i = 0; i < count; i++) {
      const rank = i / count,
        a = phase + turn * i
      const length = (1 - 0.59 * rank) * (0.92 + rng() * 0.15)
      const tilt = 0.13 + 1.32 * rank + 0.06 * random()
      const axis = polar(a, cos(tilt), sin(tilt))
      const normal = polar(a, -sin(tilt), cos(tilt))
      const side = polar(a + pi / 2)
      const tint = varied(mix(base, accent, 0.17 + 0.38 * rank))
      patch(
        close ? 28 : 18,
        close ? 36 : 24,
        1,
        (u, t) => {
          const x = 2 * u - 1,
            rib = cos(6 * pi * x)
          const wide = w * (1.64 - 0.8 * rank) * Math.pow(t, 0.73) * (1.15 - 0.32 * t ** 5)
          const pt = shift(origin, axis, length * t * (1 - (0.185 * x ** 2 + 0.012 * rib) * t ** 3))
            .addScaledVector(side, wide * x)
            .addScaledVector(normal, wide * (0.45 * x * x - 0.38 * t * t + 0.055 * rib))
          return [pt, shade(tint, 0.52 + 0.64 * t + 0.12 * rib)]
        },
        { minRows: 5, minCols: 8 },
      )
    }
    return
  }
  if (f === 'wrack') return bladderwrack(b)
  if (f === 'kelp') return giantKelp(b)
  // Sea lettuce is many thin sheets, so it needs more of them with fewer cells each.
  const sheets = f === 'lettuce' ? Math.round(count * 1.7) : count
  for (let i = 0; i < sheets; i++) {
    const a = phase + i * turn,
      l = 0.66 + 0.34 * rng(),
      foot = polar(a, sqrt(i / count) * 0.31)
    const path = (t) =>
      shift(foot, up, l * t)
        .addScaledVector(polar(a), 0.21 * t * t)
        .addScaledVector(polar(phase), 0.063 * sin(t * 7 + i) * t)
    if (f === 'lettuce') {
      const k = sqrt(i / sheets),
        tint = varied(mix(base, accent, rng() * 0.6))
      ruffle(b, polar(a, 0.16 * k), a + 0.5 * random(), w * (1.8 + 1.2 * rng()) * (0.85 + 0.25 * k), {
        spread: 0.8 + 0.5 * rng(),
        rise: 1.5 - 1.2 * k + 0.25 * random(),
        curl: 0.3 + 0.5 * rng(),
        fold: 0.15,
        waves: 2 + (i % 2),
        seed: i * 2.3 + phase,
        rows: close ? 16 : 10,
        cols: close ? 38 : 26,
        // One or two cells thick: light passes through the free margin.
        paint: (t, x, wave) => shade(mix(tint, accent, 0.55 * t ** 2), 0.5 + 0.72 * t + 0.08 * wave),
      })
    } else if (f === 'eelgrass') {
      blade(foot, a, 0.28, l, w, base, {
        mid: path,
        twist: random() * 2.74,
        fold: 0.26,
        ripple: 0.1,
        rows: close ? 24 : 16,
        cols: 4,
        power: 0.32,
        minRows: 5,
      })
    }
  }
}

export function carnivores(b) {
  const {
    blade,
    stem,
    patch,
    sweep,
    phase,
    base,
    accent,
    rng,
    random,
    close,
    m: { form: f, count, width: w },
  } = b
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn,
      d = polar(a),
      side = polar(a + pi / 2),
      l = 0.65 + 0.35 * rng()
    if (f === 'pitcher') {
      const rank = (i + 0.5) / count
      const tilt = 0.039 + 0.33 * rank
      const path = (t) =>
        polar(a, 0.047 * rank + tilt * t * (1.84 - 0.84 * t), l * t).addScaledVector(
          side,
          0.029 * sin(i + 2.7 * t) * t,
        )
      const radius = (t) => w * (0.21 + 0.46 * t + 0.32 * t ** 13 - 0.081 * sin(t * pi))
      sweep(path, radius, base, {
        rows: close ? 38 : 26,
        cols: close ? 40 : 26,
        minRows: 6,
        minCols: 7,
        paint: (t, q) =>
          mix(base, accent, 0.41 * max(0, sin(q * 9 + sin(12 * t))) ** 6 * t + 0.23 * t ** 9),
      })
      sweep(
        (t) => path(0.79 + 0.21 * t),
        (t) => 0.89 * radius(0.79 + 0.21 * t),
        shade(accent, 0.28),
        { rows: 6, cols: close ? 40 : 26 },
      )
      const top = path(1)
      patch(
        7,
        close ? 40 : 26,
        2,
        (u, t) => [
          shift(top, polar(u * tau), w * (1 + 0.085 * cos(t * tau))).addScaledVector(
            up,
            w * 0.13 * sin(t * tau),
          ),
          mix(base, accent, 0.18 + 0.19 * sin(t * pi)),
        ],
        { wrap: true, minRows: 4, minCols: 7 },
      )
      // Short, unfurling leaves fill the basal rosette between mature tubes.
      blade(origin, a + 0.38, 0.09 + 0.19 * rank, l * (0.43 - 0.29 * rank), 0.38 * w, base, {
        power: 0.63,
        fold: 0.52,
        arch: 0.065,
        twist: 0.34 * sin(a),
      })
      // A leaf wing descends from the mouth. Lift the hood clear of the opening.
      patch(
        19,
        3,
        1,
        (u, t) => [
          shift(path(t), d, radius(t) * (0.93 + u * 0.77 * (1 - t ** 6))),
          shade(base, 0.74 + 0.36 * u),
        ],
        { minRows: 5 },
      )
      patch(
        close ? 26 : 19,
        close ? 24 : 16,
        1,
        (u, t) => {
          const x = u * 2 - 1
          const neck = Math.min(1, t / 0.39)
          const hood = max(0, (t - 0.39) / 0.61)
          const point = shift(top, d, w * (-0.94 + hood * 2.24 * (1 - 0.36 * x * x)))
            .addScaledVector(up, w * (neck + 0.41 * sin(hood * pi) - hood * (0.19 + 0.2 * x * x)))
            .addScaledVector(side, w * x * (0.34 + 0.93 * sin(t * pi) ** 2))
          return [point, mix(base, accent, 0.76 * (1 - t) ** 3 * (1 - x * x))]
        },
        { minRows: 6, minCols: 6 },
      )
      continue
    }
    const tip = blade(origin, d, l, l * (0.39 + 0.63 * random()), w * 0.87, base, {
      arch: 0.14,
      fold: 0.24,
    })
    const angle = 0.29 + rng() * 0.94
    for (const sign of [-1, 1]) {
      const edge = (u, t) =>
        shift(tip, d, w * (1.89 - 1.87 * cos(pi * u)))
          .addScaledVector(side, sign * 1.55 * w * sin(pi * u) * t * cos(angle))
          .addScaledVector(up, 1.55 * w * t * sin(pi * u) * sin(angle))
      patch(6, close ? 20 : 12, 2, (u, t) => [edge(u, t), mix(accent, base, t ** 4)], {
        minRows: 2,
        minCols: 6,
      })
      for (let j = 1; j < 14; j++) {
        const pt = edge(j / 14, 1),
          to = shift(pt, up, w * 0.55).addScaledVector(side, -sign * w * 0.21 * sin(angle))
        stem(pt, to, w * 0.048, w * 0.001, base, { cols: 3, fine: j % 2 === 0 })
      }
    }
  }
}
