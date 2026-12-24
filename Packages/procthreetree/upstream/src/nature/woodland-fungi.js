import { up, polar, shift, shade, mix, colour, turn, pi, tau } from './brush.js'
import { brackets, vessel } from './turned.js'
const { sin, cos, abs, sqrt } = Math

function cup(b, root, a, r, h, nest) {
  const { bead, accent, base, close, rng } = b
  const pale = colour('#f4d4ad')
  vessel(
    b,
    root,
    nest
      ? (k, d) => [r * k ** 0.5 * (0.78 + 0.34 * k ** 2 + 0.02 * cos(14 * d) * k), h * Math.max(0, k - 0.1) ** 1.4 * 1.06]
      : (k, d) => {
          const wavy = 0.05 * sin(3 * d + a) + 0.03 * sin(5 * d - 2 * a)
          return [
            // A short, flat-footed stub that opens into the bowl.
            r * (0.27 * Math.min(1, k * 7.1) + 0.7 * Math.max(0, (k - 0.2) / 0.8) ** 0.95 - 0.05 * k ** 9) * (1 + wavy * k ** 3),
            h * (0.12 * Math.min(1, Math.max(0, k - 0.141) * 7) + 0.82 * Math.max(0, k - 0.1) ** 2.2 * 1.26) * (1 + wavy * k ** 3),
          ]
        },
    r * (nest ? 0.1 : 0.085),
    {
      rows: close ? 32 : 22,
      cols: close ? 60 : nest ? 42 : 34,
      tile: nest ? 0 : 3,
      warp: (pt, k, d, span) => pt.addScaledVector(up, k * 0.08 * span * cos(a + d)),
      paint: (k, d, inner) => {
        const lip = mix(inner ? accent : base, pale, k ** 60 * 0.5)
        return shade(lip, (inner ? 0.74 : 0.7) + 0.32 * k + (nest && inner ? 0.12 * cos(14 * d) : 0))
      },
    },
  )
  if (!nest) return
  // Shaggy hairs on the outer wall and the rim, then the eggs.
  for (let j = 0; j < (close ? 80 : 48); j++) {
    const k = 0.28 + 0.72 * sqrt(rng()),
      d = j * turn
    const at = shift(root, polar(d), r * k ** 0.5 * (0.8 + 0.35 * k ** 2)).addScaledVector(
      up,
      h * (k - 0.1) ** 1.4 * 1.06 + k * 0.08 * r * cos(a + d),
    )
    b.blade(at, d, r * (0.1 + 0.1 * rng()), r * 0.15 * rng(), r * 0.036, b.varied(base), {
      rows: 2,
      cols: 1,
      tile: 0,
      fine: j % 2 === 0,
      minCols: 1,
      minRows: 1,
    })
  }
  for (let j = 0; j < 5; j++) {
    const loc = shift(root, polar(j * turn + a), r * 0.25 * sqrt(j)).addScaledVector(
      up,
      h * (0.56 + 0.05 * rng()),
    )
    bead(loc, r * 0.23, h * 0.075, b.varied(colour('#aba691')), {
      axis: polar(j * turn, 0.37, 0.929).normalize(),
      cols: 9,
      rows: 4,
    })
  }
}
// Repeatedly forking, rounded branches from one shared base.
function antler(b, from, dir, len, r, depth, tint) {
  const { rng, random, accent, close } = b
  const bow = polar(rng() * tau, len * 0.13)
  const last = !depth
  const path = (t) => {
    const s = last ? 1 - (1 - t) ** 2 : t
    return shift(from, dir, len * s).addScaledVector(bow, sin(pi * s))
  }
  b.sweep(path, (t) => r * (last ? 0.98 * sqrt(Math.max(0, 1 - t ** 4)) : 1 - 0.1 * t), tint, {
    rows: last ? 5 : 3,
    cols: close ? 8 : 5,
    minRows: 2,
    minCols: 3,
    tile: 3,
    paint: (t) => shade(mix(tint, accent, (last ? 0.5 : 0.16) * t), 0.84 + 0.05 * (4 - depth) + 0.05 * t),
  })
  if (last) return
  const a = rng() * tau,
    end = path(0.97)
  for (const s of [1, -1]) {
    const next = shift(dir, polar(a), s * (0.42 + 0.2 * rng())).addScaledVector(up, 0.32 + 0.12 * random()).normalize()
    antler(b, end, next, len * (0.68 + 0.22 * rng()), r * 0.84, depth - 1, tint)
  }
}
export function woodlandFungi(b) {
  const {
    blade,
    bead,
    sweep,
    phase,
    rng,
    random,
    base,
    accent,
    close,
    m: { form: f, count, width: w },
  } = b
  if (f === 'sulphur') return brackets(b)
  for (let i = 0; i < count; i++) {
    const a = phase + turn * i,
      q = sqrt(i / count),
      h = (1 - 0.34 * q) * (0.86 + 0.22 * rng()),
      r = w * h
    if (f === 'violet') {
      const dir = polar(a, 0.55 * q, 1).normalize()
      antler(b, polar(a, 0.17 * q), dir, h * 0.3, r * 0.72, 4, b.varied(base))
    } else if (f === 'elfcup' || f === 'nest') {
      const nest = f === 'nest'
      cup(b, polar(a, w * sqrt(i) * 1.19), a, r, h * (nest ? 1 : 0.71), nest)
    } else if (f === 'earthstar') {
      const root = polar(a, q * 1.35)
      const middle = shift(root, up, r * 0.78)
      const lobes = 7 + i
      for (let j = 0; j < lobes; j++) {
        blade(middle, a + (j * tau) / lobes, r * 2.45, -r * 0.74, r * 0.78, base, {
          arch: r * 0.536,
          twist: random() * 0.37,
          rows: 14,
          cols: 6,
          fold: 0.31,
          ripple: 0.065,
          edge: (t) => 1.51 - t,
          paint: (t, x, c) => mix(c, accent, 0.56 * abs(x) ** 4),
        })
      }
      bead(shift(middle, up, r * 0.925), r, r * 0.898, accent, {
        cols: close ? 28 : 18,
        rows: close ? 21 : 14,
        shape: (z) => 1 - 0.16 * z,
        paint: (t, x, c) => shade(c, 0.71 + 0.32 * t + 0.064 * cos(x * 8)),
      })
      const top = shift(middle, up, r * 1.77)
      sweep(
        (t) => shift(top, up, r * t * 0.34),
        (t) => r * (0.374 - 0.213 * t),
        base,
        { rows: 6, cols: 19, tile: 3 },
      )
      bead(shift(top, up, r * 0.345), r * 0.142, r * 0.025, colour('#382b23'))
    } else if (f === 'mane') {
      // One large pom-pom with a few smaller ones against it.
      if (i > 2) continue
      const r = w * [1.32, 0.86, 0.74][i],
        white = mix(accent, colour('#ffffff'), 0.6)
      const centre = polar(a, i ? w * 1.12 : 0, [0.78, 0.55, 0.46][i])
      bead(centre, r * 0.99, r * 0.84, shade(white, 0.82), {
        rows: 12,
        cols: 18,
        shape: (z, x) => 1 + 0.03 * sin(x * 5 + z * 7),
      })
      // Spines start all over the dome, follow its curve and then hang free.
      for (let j = 0; j < 390; j++) {
        const y = 1 - (1.62 * (j + 7)) / 390,
          d = j * turn + 0.2 * random()
        const from = Math.acos(y),
          len = r * (0.5 + 0.34 * rng() + 0.16 * Math.max(0, y))
        const path = (t) => {
          const s = from + (len * t) / r,
            bend = Math.min(s, Math.max(from, pi * 0.5)),
            over = (s - bend) * r,
            out = r * (1 + 0.1 * t * sin(Math.min(bend, pi / 2)))
          return shift(centre, polar(d), out * sin(bend)).addScaledVector(up, 0.84 * out * cos(bend) - over)
        }
        sweep(path, (t) => r * 0.058 * (1.05 - 0.97 * t * t) * Math.min(1, 0.2 + 4 * t), b.varied(white, 0.12), {
          cols: close ? 7 : 4,
          rows: close ? 7 : 4,
          fine: j % 3 === 0,
          tile: 2,
        })
      }
    } else if (f === 'spindle') {
      const root = polar(a, q * 0.31),
        reach = 0.29 * q + 0.18 * rng()
      sweep(
        (t) => shift(root, polar(a + 0.36 * sin(5 * t + i)), t * reach).addScaledVector(up, h * t),
        (t) => r * (0.59 + 0.71 * sin(t * pi * 0.78)) * (1 - 0.984 * t ** 8),
        base,
        {
          rows: close ? 21 : 12,
          cols: close ? 9 : 6,
          minRows: 5,
          tile: 3,
          paint: (t) => mix(base, accent, t),
        },
      )
    } else {
      const root = polar(a, q * 0.71)
      const path = (t) =>
        shift(root, polar(a + 0.32 * sin(t * 3)), q * 0.26 * t).addScaledVector(up, h * 0.82 * t)
      sweep(path, (t) => r * (0.105 + 0.02 * cos(5 * t)), base, { rows: 9, cols: close ? 14 : 9 })
      const tip = path(1),
        dimple = 0.12 + 0.12 * rng()
      // Convex cap with a small dimple, and thick, widely spaced gills below.
      for (const under of [false, true])
        b.patch(
          close ? 14 : 9,
          close ? 72 : 44,
          under ? 2 : 3,
          (u, t) => {
            const d = (under ? 1 - u : u) * tau,
              k = sin((pi / 2) * t)
            const rim = 0.022 * cos(d * 3 + i) + 0.012 * sin(d * 7)
            const at = shift(tip, polar(d), r * (0.008 + 0.93 * k * (1 + rim * k)))
            const top = 0.36 * sqrt(Math.max(0, 1 - 0.96 * k * k)) - dimple * (1 - k * k) ** 5
            at.y += r * (k * rim * 2 - 0.02 + (under ? 0.13 * (1 - k) ** 0.7 * -0.5 + 0.055 : top))
            return [at, shade(under ? base : mix(base, accent, 0.65), under ? 0.8 + 0.4 * k : 1.12 - 0.2 * k ** 6)]
          },
          { wrap: true, minRows: 4, minCols: 12 },
        )
    }
  }
}
