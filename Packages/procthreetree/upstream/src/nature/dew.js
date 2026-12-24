import { up, polar, shift, mix, shade, colour, turn, pi, tau } from './brush.js'
import { sheet, hair } from './parts.js'
const { sin, cos, sqrt, max, min, abs } = Math

// A spoon-shaped trap. Glandular hairs cover the whole upper face, short in
// the middle and long at the margin, and each ends in a clear drop.
function spoon(b, from, dir, petiole, len, wide, tilt, opts = {}) {
  const { rng, random, base, accent, bead } = b
  const { n = 46, tip = 0.5 } = opts
  const red = mix(accent, colour('#8c1e2c'), 0.25),
    dewy = mix(accent, colour('#ffd9cf'), 0.35)
  const lift = polar(dir, sin(tilt), cos(tilt))
  const path = (t) => shift(from, lift, petiole * t).addScaledVector(up, -petiole * 0.18 * sin(pi * t))
  b.sweep(path, (t) => wide * (0.17 - 0.04 * t), mix(base, red, 0.72), { rows: 4, cols: 4, tile: 1 })
  // Fine white hairs on the stalk soften its outline.
  for (let k = 0; k < 7; k++) {
    const at = path(0.2 + 0.11 * k),
      d = polar(k * turn, 1, 0.3)
    hair(b, (t) => shift(at, d, wide * 0.42 * t), wide * 0.035, mix(red, colour('#ffffff'), 0.35), {
      rows: 1,
    })
  }
  const point = sheet(b, path(1), dir, len, wide, base, {
    from: tilt,
    to: tilt + 0.35,
    narrow: opts.narrow ?? 0.3,
    widest: opts.widest ?? 0.56,
    tip,
    cup: 0.3,
    rows: 7,
    cols: 6,
    rib: 0,
    flutter: true,
    paint: (t, x, c) => mix(c, red, 0.24 + 0.56 * max(abs(x) ** 3, t ** 5)),
  })
  const middle = point(0, 0.5)
  for (let k = 0; k < n; k++) {
    const edge = k < n * 0.45
    // The marginal tentacles follow the rim. The rest fill the face evenly.
    let x, t
    if (edge) {
      const a = -2.5 + (5 * (k + 0.5)) / (n * 0.45)
      x = sin(a) * 0.97
      t = 0.5 + 0.49 * cos(a)
    } else {
      const j = k - n * 0.45,
        r = 0.78 * sqrt((j + 0.5) / (n * 0.55))
      x = r * cos(j * turn)
      t = 0.52 + 0.46 * r * sin(j * turn)
    }
    const root = point(x, t),
      out = root
        .clone()
        .sub(middle)
        .multiplyScalar((edge ? 1.5 : 0.7) / max(1e-6, len * 0.5))
    const normal = polar(dir, -cos(tilt), sin(tilt))
    const d = normal
      .multiplyScalar(edge ? 0.45 : 1)
      .add(out)
      .normalize()
    const long = wide * (edge ? 0.85 : 0.42) * (0.85 + 0.3 * rng())
    const top = (s) => shift(root, d, long * s).addScaledVector(up, long * (edge ? 0.16 : 0) * s * s)
    const fine = k % 3 === 1
    hair(b, top, wide * 0.062, red, { rows: 1, taper: 0.35, tilt: random() })
    bead(top(1), wide * 0.062, wide * 0.07, dewy, {
      rows: 3,
      cols: 5,
      fine,
      paint: (s, a, c) => shade(c, 0.85 + 0.3 * s),
    })
  }
}

function sundew(b) {
  const { phase, rng, random, m } = b
  for (let i = 0; i < m.count; i++) {
    const q = (i + 0.5) / m.count,
      a = phase + i * turn
    // Old leaves lie on the moss and young ones rise in the middle.
    spoon(
      b,
      polar(a, 0.04, 0.05),
      a + 0.15 * random(),
      0.62 - 0.24 * q + 0.08 * rng(),
      0.27,
      0.125,
      1.54 - 0.72 * q ** 1.7,
      { n: 40, narrow: 0.42, widest: 0.5 },
    )
  }
}

function islandSundew(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const stem = (t) => polar(phase + 3 * t, 0.018 * sin(4 * t), 0.86 * t)
  sweep(stem, (t) => 0.014 - 0.005 * t, mix(base, mix(accent, colour('#8c1e2c'), 0.4), 0.78), {
    rows: 10,
    cols: 6,
  })
  for (let i = 0; i < m.count; i++) {
    const q = i / (m.count - 1),
      a = phase + i * turn
    spoon(
      b,
      stem(0.12 + 0.88 * q ** 0.85),
      a,
      0.185 * (1 - 0.3 * q ** 3) + 0.035 * rng(),
      0.15,
      0.041,
      1.75 - 1.2 * q ** 2.2 + 0.12 * random(),
      {
        n: 30,
        narrow: 0.2,
        widest: 0.62,
      },
    )
  }
}

// Nepenthes: strap leaves run out into tendrils that hang, turn up and swell
// into covered pitchers. The lowest rest on the ground.
function pitchers(b) {
  const { sweep, patch, base, accent, phase, rng, random, close, m } = b
  const red = m.form === 'redPitcher'
  const lime = colour(red ? '#a8a84c' : '#aebb35'),
    flush = red ? mix(accent, colour('#8a1a1a'), 0.88) : colour('#b8442c')
  const lipColour = red ? colour('#7d1a1c') : mix(accent, colour('#8fae32'), 0.5)
  const crown = red ? 0.52 : 0.72
  const stem = (t) => polar(phase + 2 * t, 0.03 * t, crown * t)
  sweep(stem, (t) => 0.019 - 0.007 * t, mix(base, colour('#7a5a35'), 0.3), { rows: 7, cols: 7 })
  const h = red ? 0.235 : 0.285,
    w = m.width * (red ? 0.82 : 0.95)
  const leaves = m.count + 5
  for (let i = 0; i < leaves; i++) {
    const q = (i + 0.5) / leaves,
      a = phase + i * turn,
      bare = i >= m.count
    const start = stem(0.4 + 0.6 * q)
    const len = (0.4 - 0.1 * q) * (0.92 + 0.16 * rng())
    const point = sheet(b, start, a, len, 0.053, b.varied(base, 0.4), {
      from: 1.05 - 0.75 * q ** 2,
      to: 1.85 - 0.75 * q ** 2,
      narrow: 0.28,
      widest: 0.56,
      tip: 0.85,
      cup: 0.1,
      fold: 0.18,
      rows: 11,
      cols: 4,
      flutter: true,
      rib: 0.3,
    })
    if (bare) continue
    const tip = point(0, 1)
    // The tendril drops below the pitcher before it curves up into its base.
    const foot = shift(tip, polar(a, 0.07 + 0.05 * rng()), 1)
    foot.y = max(0.02, tip.y - h - 0.05 - 0.09 * rng())
    const sag = 0.045
    const cord = (t) => {
      const s = 1 - t
      return tip
        .clone()
        .multiplyScalar(s * s * s)
        .addScaledVector(shift(tip, polar(a, 0.08, -0.05), 1), 3 * s * s * t)
        .addScaledVector(shift(foot, polar(a, -0.075, -0.012), 1), 3 * s * t * t)
        .addScaledVector(foot, t * t * t)
        .addScaledVector(up, -sag * sin(pi * t) ** 2 * (foot.y > 0.08 ? 1 : 0))
    }
    sweep(cord, (t) => 0.0042 + 0.005 * t ** 5, mix(base, lime, 0.5), { rows: 12, cols: 5, minRows: 6 })
    const lean = red ? 0.012 : 0.03
    const mid = (t) => shift(foot, polar(a, lean * sin(1.6 * t) + (red ? 0 : 0.012 * t), h * t), 1)
    const radius = red
      ? (t) =>
          w *
          (0.14 +
            0.72 * sin(pi * min(1, t * 1.28 + 0.03)) ** 0.9 * (t < 0.62 ? 1 : 0) +
            (t >= 0.62
              ? 0.72 * sin(pi * min(1, 0.62 * 1.28 + 0.03)) ** 0.9 + 0.32 * ((t - 0.62) / 0.38) ** 1.3
              : 0))
      : (t) => w * (0.13 + 0.34 * min(1, t * 2.4) ** 1.2 + 0.36 * t ** 2.4)
    // The mouth slopes up towards the back, where the lid is hinged.
    const tilt = (pt, c, t) => shift(pt, up, -0.34 * pt.clone().sub(c).dot(polar(a)) * t ** 5)
    sweep(mid, radius, lime, {
      rows: 16,
      cols: 16,
      minRows: 9,
      minCols: 10,
      tile: 2,
      sculpt: tilt,
      paint: (t, x, c) => {
        const blotch = max(0, sin(5 * x + 9 * t + i) * sin(17 * t - 3 * x + 2 * i))
        return shade(
          mix(c, flush, red ? 0.84 + 0.14 * t * (1 - 0.4 * blotch) : 0.6 * blotch ** 3 * t + 0.12 * t),
          0.9 + 0.12 * t,
        )
      },
    })
    // Seen from above, the throat is pale and darkens downwards.
    sweep(
      (t) => mid(0.78 + 0.22 * t),
      (t) => 0.93 * radius(0.78 + 0.22 * t),
      lime,
      {
        rows: 4,
        cols: 14,
        tile: 2,
        minCols: 8,
        sculpt: (pt, c, t) => tilt(pt, c, 0.78 + 0.22 * t),
        paint: (t) => shade(lime, 0.2 + 0.65 * t),
      },
    )
    // Two fringed wings run down the front.
    for (const s of [-0.45, 0.45])
      patch(
        12,
        1,
        2,
        (u, t, j) => {
          const y = 0.1 + 0.84 * t,
            d = polar(a + s),
            pt = shift(
              mid(y),
              d,
              radius(y) * (0.97 + u * (0.17 + (j % 2 ? 0.12 : 0)) * sin(pi * t) ** 0.5),
            )
          return [tilt(pt, mid(y), y), mix(lime, flush, 0.35 + 0.4 * u)]
        },
        { minRows: 6 },
      )
    const mouth = mid(1),
      r = radius(1)
    patch(
      6,
      close ? 40 : 28,
      2,
      (u, t, j, k) => {
        const d = polar(tau * u)
        const pt = shift(mouth, d, r * (1.02 + 0.17 * cos(t * tau - 0.5)))
        pt.y += r * 0.13 * sin(t * tau - 0.5)
        return [tilt(pt, mouth, 1), shade(lipColour, k % 2 ? 1.22 : 0.74)]
      },
      { minRows: 4, minCols: 14, wrap: true },
    )
    // A broad domed lid shelters the mouth without touching it.
    const back = shift(mouth, polar(a, -r * 1.02, r * 0.46), 1)
    hair(b, (t) => mix(shift(mouth, polar(a, -r, r * 0.3), 1), back, t), r * 0.3, lime, {
      rows: 1,
      taper: 0.1,
    })
    sheet(b, back, a, r * 2.15, r * 1.02, mix(lime, flush, red ? 0.86 : 0.22), {
      from: 1 + 0.12 * random(),
      to: 1.75,
      narrow: 0.5,
      widest: 0.5,
      tip: 0.5,
      cup: -0.18,
      back: 0.08,
      rows: 9,
      cols: 6,
      tile: 2,
      flutter: true,
    })
  }
}

export const dewForms = { sundew, islandSundew, yellowPitcher: pitchers, redPitcher: pitchers }
