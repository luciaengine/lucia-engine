import { origin, up, polar, shift, mix, shade, colour, turn, pi, tau, clamp } from './brush.js'
import { sheet, hair, stamens, flower, floret } from './parts.js'
const { sin, cos, sqrt, max, min, abs } = Math
const gold = colour('#f4bd2c')

// Whorls run from the outside in: count, base tilt, tip tilt, length, width.
const waterLily = [
  [8, 1.08, 1.45, 1, 0.23],
  [8, 0.8, 1.08, 0.95, 0.22],
  [8, 0.55, 0.72, 0.8, 0.17],
]
const starLily = [
  [8, 0.95, 1.3, 1, 0.13],
  [8, 0.7, 0.95, 0.98, 0.13],
  [7, 0.46, 0.62, 0.88, 0.11],
]
const lotus = [
  [6, 1.25, 1.5, 0.96, 0.3],
  [5, 1.02, 1.02, 1, 0.33],
  [5, 0.86, 0.5, 0.86, 0.3],
]

function lilyFlower(b, at, r, c, form) {
  const star = form === 'nouchali',
    cup = form === 'lotus'
  const fade = cup
    ? mix(c, colour('#fff6ea'), 0.62)
    : star
      ? mix(c, colour('#ffffff'), 0.4)
      : mix(c, colour('#ffffff'), 0.7)
  flower(b, at, r, cup || star ? c : fade, cup ? lotus : star ? starLily : waterLily, {
    tip: star ? 1.05 : 0.8,
    cup: cup ? 0.42 : 0.3,
    sepals: cup ? 0 : 4,
    sepal: star ? 0.12 : 0.17,
    stalk: 0.1,
    petal: {
      flutter: true,
      narrow: cup ? 0.4 : 0.34,
      paint: (t, x, col) => mix(col, shade(fade, 0.97), max(0, 0.9 - 1.25 * t)),
    },
  })
  if (cup) {
    // The flat-topped seed cone stands in the ring of stamens.
    const yellow = colour('#d6c447')
    b.sweep(
      (t) => shift(at, up, r * 0.3 * min(1, t * 1.2)),
      (t) => r * (t > 0.84 ? 1.3 * (1 - t) + 0.004 : 0.07 + 0.15 * t),
      yellow,
      { rows: 6, cols: 12, tile: 1, minCols: 7 },
    )
    for (let k = 0; k < 9; k++)
      b.bead(
        shift(at, polar(k * turn, r * 0.052 * sqrt(k), r * 0.302), 1),
        r * 0.015,
        r * 0.012,
        colour('#7d8a35'),
        {
          rows: 2,
          cols: 4,
          fine: true,
        },
      )
  }
  stamens(
    b,
    shift(at, up, 0.02 * r),
    up,
    cup ? 58 : 46,
    r * (cup ? 0.36 : 0.44),
    r * (cup ? 0.32 : 0.5),
    gold,
    {
      anther: star ? mix(gold, c, 0.35) : colour('#f8cf4a'),
      inner: cup ? 0.24 : 0.12,
      width: 0.026 * r,
      spread: cup ? 1.05 : 0.92,
    },
  )
}

function lilies(b) {
  const { patch, stem, sweep, phase, base, accent, close, rng, varied, m } = b
  const { form: f, count, width: w } = m
  const star = f === 'nouchali',
    white = f === 'whiteLotus',
    floating = f !== 'lotus'
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      r = w * (0.78 + 0.29 * rng())
    const centre = polar(
      a,
      sqrt(i + (floating ? 0.55 : 0)) * w * (star || white ? 1.17 : 1.34),
      floating ? 0.012 + 0.012 * rng() : 0.29 + 0.43 * rng(),
    )
    const c = varied(base)
    if (!floating) {
      const foot = polar(a, sqrt(i) * w * 0.9)
      sweep(
        (t) => mix(foot, centre, t).addScaledVector(polar(a), -0.03 * sin(pi * t)),
        (t) => 0.0085 - 0.003 * t,
        base,
        { rows: 6, cols: 6 },
      )
    }
    // Radial veins meet above the stalk. The notch runs in to the same point.
    patch(
      close ? 16 : 9,
      white || close ? 72 : 48,
      1,
      (u, t) => {
        const theta = (floating ? tau - 0.3 : tau) * u + a + (floating ? 0.15 : 0)
        const lip = floating ? 1 - 0.1 * max(0, 1 - 9 * min(u, 1 - u)) ** 2 : 1
        const toothed = white ? 0.028 * sin(24 * theta) * t ** 8 : 0
        const pt = shift(
          centre,
          polar(theta),
          r * (0.006 + 0.994 * t) * lip * (1 + 0.018 * sin(5 * theta) + toothed),
        )
        pt.y +=
          r *
          (floating
            ? 0.016 * t * t * (1 + sin(3 * theta)) + 0.012 * t * sin(7 * theta)
            : 0.27 * t ** 1.6 + (0.035 * sin(5 * theta) + 0.02 * sin(theta * 11)) * t * t)
        const veins = abs(cos(11 * (theta - a))) ** 14 * (1 - 0.6 * t)
        return [pt, shade(c, 0.92 + 0.13 * t + 0.13 * veins)]
      },
      { wrap: !floating, minCols: 24, minRows: 3 },
    )
  }
  const r = w * 0.72
  const head = (at, size) => lilyFlower(b, at, r * size, accent, f)
  if (!floating) {
    const at = polar(phase + 0.7, 0.03, 0.8)
    sweep(
      (t) => polar(phase + 0.7, 0.03 + 0.03 * sin(pi * t), 0.8 * t),
      (t) => 0.012 - 0.003 * t,
      base,
      {
        rows: 6,
        cols: 7,
      },
    )
    head(at, 1.02)
    // One closed bud waits on a lower stalk.
    const bud = polar(phase + 3.4, 0.15, 0.62)
    stem(polar(phase + 3.4, 0.06), bud, 0.009, 0.007, base)
    for (let k = 0; k < 6; k++)
      sheet(
        b,
        bud,
        polar(phase + (k * tau) / 3 + (k > 2 ? 1 : 0)),
        0.155,
        0.062,
        mix(accent, base, k > 2 ? 0.4 : 0),
        {
          from: 0.62,
          to: -0.55,
          cup: 0.75,
          tip: 0.9,
          tile: 2,
          rows: 6,
        },
      )
    return
  }
  if (star) {
    const at = polar(phase, 0.03, 0.3)
    sweep(
      (t) => polar(phase, 0.03 * t, 0.3 * t),
      (t) => w * (0.05 - 0.02 * t),
      mix(base, colour('#7a5a3c'), 0.35),
      {
        rows: 5,
        cols: 7,
      },
    )
    head(at, 1.05)
  } else head(shift(origin, up, 0.05), white ? 1.2 : 1.02)
}

function duckweed(b) {
  const { patch, phase, base, accent, rng, random, m } = b
  // Two to four fronds bud from one another. The clusters drift together.
  for (let i = 0; i < m.count; i++) {
    const spot = polar(i * turn + phase, sqrt(i + rng() * 1.5) * m.width * 1.32)
    spot.x += 0.22 * random()
    spot.z += 0.22 * random()
    const n = 2 + Math.floor(rng() * 2.6),
      facing = rng() * tau
    for (let k = 0; k < n; k++) {
      const d = facing + (k * tau) / max(3, n) + 0.3 * random()
      const r = m.width * (0.98 - 0.13 * k) * (0.9 + 0.2 * rng())
      const at = shift(spot, polar(d), r * 0.86)
      const c = mix(base, accent, 0.12 + 0.5 * rng())
      const level = 0.04 * rng()
      patch(
        2,
        12,
        1,
        (u, t) => {
          const q = u * tau
          const pt = shift(at, polar(d), r * t * cos(q)).addScaledVector(
            polar(d + pi / 2),
            r * t * (0.7 + 0.07 * cos(q)) * sin(q),
          )
          pt.y = level + m.width * 0.16 * (1 - t * t)
          return [pt, shade(c, 1.04 - 0.16 * t)]
        },
        { wrap: true, minCols: 6, fine: k > 2 },
      )
    }
  }
}

function hyacinth(b) {
  const { sweep, base, accent, phase, random, m } = b
  const pale = mix(base, colour('#a9bf5d'), 0.45)
  for (let i = 0; i < m.count; i++) {
    const q = (i + 0.5) / m.count,
      a = phase + i * turn
    const reach = 0.16 + 0.27 * q,
      rise = 0.5 - 0.26 * q + 0.05 * random()
    // The petiole swells into a smooth float just above the water.
    const path = (t) => polar(a, 0.05 + reach * t ** 0.8, 0.02 + rise * t ** 1.2)
    const bulb = 0.045 + 0.022 * q
    sweep(path, (t) => 0.015 + bulb * max(0, 1 - ((t - 0.27) / 0.29) ** 2) ** 0.75, pale, {
      rows: 12,
      cols: 9,
      tile: 1,
      minRows: 6,
      minCols: 5,
      paint: (t, x, c) => shade(mix(c, base, clamp(t * 1.6 - 0.5)), 0.86 + 0.18 * t),
    })
    sheet(b, path(1), a + 0.35 * random(), 0.25, 0.158, base, {
      from: 0.5 + 0.7 * q,
      to: 0.75 + 0.7 * q,
      narrow: 0.5,
      widest: 0.5,
      tip: 0.5,
      cup: 0.34,
      back: 0.12,
      rows: 9,
      cols: 6,
      flutter: true,
      light: [0.9, 1.1],
    })
  }
  const lilac = mix(accent, colour('#ffffff'), 0.22),
    violet = colour('#6347bd'),
    eye = colour('#f3cf35')
  for (let s = 0; s < 2; s++) {
    const a = phase + 2.2 + s * 2.6,
      h = s ? 0.72 : 0.93
    const path = (t) => polar(a, 0.03 + (s ? 0.17 : 0.05) * t, h * t)
    sweep(path, (t) => 0.018 - 0.008 * t, base, { rows: 7, cols: 7 })
    const n = s ? 8 : 13
    for (let k = 0; k < n; k++) {
      const t = k / n,
        d = a + k * turn
      const at = shift(path(1 - 0.36 * t), polar(d), 0.026)
      const axis = polar(d, 0.86, 0.5).normalize()
      const r = 0.115 * (0.72 + 0.35 * sin(pi * min(1, t + 0.2)))
      // Six lobes open flat. The upper one carries the yellow eye.
      for (let j = 0; j < 6; j++) {
        const across = polar(d + pi / 2),
          high = across.clone().cross(axis)
        const dir = high.multiplyScalar(cos((j * tau) / 6)).addScaledVector(across, sin((j * tau) / 6))
        sheet(b, at, dir, r, r * (j ? 0.29 : 0.38), lilac, {
          axis,
          from: 0.6,
          to: 1.5,
          tip: 0.6,
          tile: 2,
          rows: 5,
          cols: 2,
          cup: 0.16,
          narrow: 0.36,
          widest: 0.62,
          light: [0.92, 1.05],
          fine: j % 2 === 1 && k % 2 === 1,
          paint:
            j === 0
              ? (u, x, c) =>
                  abs(x) < 0.2 && u > 0.3 && u < 0.7
                    ? eye
                    : mix(c, violet, u < 0.85 ? 0.62 - 0.4 * abs(x) : 0)
              : (u, x, c) => mix(c, violet, 0.35 * (1 - u) * (abs(x) < 0.4 ? 1 : 0)),
        })
      }
    }
  }
}

function hornwort(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      l = 0.62 + 0.38 * rng(),
      foot = polar(a, 0.26 * sqrt(i / m.count))
    const path = (t) =>
      shift(foot, up, l * t)
        .addScaledVector(polar(a), 0.24 * t * t)
        .addScaledVector(polar(phase), 0.05 * sin(t * 6 + i) * t)
    sweep(path, (t) => 0.0052 * (1 - 0.6 * t), mix(base, colour('#8a7a4a'), 0.3), {
      rows: 14,
      cols: 5,
      minRows: 5,
    })
    // Whorls of stiff forked threads crowd together towards the growing tip.
    const whorls = 32
    for (let j = 0; j < whorls; j++) {
      const t = 1 - (1 - (j + 1) / whorls) ** 1.28,
        at = path(t)
      const size = 0.088 * (0.8 + 0.3 * sin(pi * t)) * (1 - 0.62 * t ** 8) * (0.68 + 0.3 * l)
      const tint = mix(base, accent, 0.15 + 0.7 * t ** 2)
      for (let k = 0; k < 9; k++) {
        const d = a + j * 0.35 + (k * tau) / 9 + 0.1 * random()
        const lift = 0.35 + 1.1 * t ** 6 + 0.12 * random()
        const fork = shift(at, polar(d, 0.52, 0.52 * lift * 0.7), size)
        const fine = k % 3 === 1 && j % 2 === 1
        hair(b, (s) => mix(at, fork, s), 0.0042, tint, { rows: 1, taper: 0.3, tilt: 0.8 })
        for (const s of [-1, 1]) {
          const end = shift(fork, polar(d + s * 0.36, 0.55, 0.55 * lift), size)
          hair(b, (q) => mix(fork, end, q), 0.0036, shade(tint, 1.08), {
            rows: 1,
            taper: 0.7,
            tilt: 0.8,
          })
        }
      }
    }
  }
}

function reeds(b) {
  const { sweep, bead, base, accent, phase, rng, random, close, m } = b
  const cattail = m.form === 'cattail'
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      l = 0.7 + 0.3 * rng(),
      foot = polar(a, sqrt(i / m.count) * (cattail ? 0.2 : 0.17))
    const path = (t) => shift(foot, up, l * t).addScaledVector(polar(a), (cattail ? 0.06 : 0.17) * t * t)
    sweep(path, (t) => m.width * (0.72 - 0.42 * t), base, { rows: cattail ? 9 : 7, cols: 6 })
    if (cattail) {
      // A velvety brown cylinder with the thin straw-coloured male spike above.
      const from = 0.76 + 0.03 * random()
      sweep(
        (t) => path(from + 0.13 * t),
        (t) => 0.0145 * min(1, sin(pi * (0.03 + 0.94 * t)) * 5) ** 0.6,
        accent,
        {
          rows: 10,
          cols: close ? 16 : 12,
          tile: 2,
          minRows: 5,
          minCols: 7,
          paint: (t, x, c) => shade(c, 0.94 + 0.12 * t),
        },
      )
      sweep(
        (t) => path(from + 0.13 + 0.11 * t),
        (t) => 0.0056 * (1 - 0.8 * t ** 3),
        colour('#b59a5d'),
        {
          rows: 4,
          cols: 6,
          tile: 2,
        },
      )
      for (let j = 0; j < 5; j++)
        sheet(b, foot, a + j * turn, 0.72 + 0.3 * rng(), 0.0135, base, {
          from: 0.06 + 0.07 * rng(),
          to: 0.18 + 0.4 * rng() + (j === 4 ? 0.5 : 0),
          narrow: 0.75,
          widest: 0.35,
          tip: 0.95,
          fold: 0.3,
          cup: 0,
          cols: 2,
          rows: 7,
          twist: 1.6 * random(),
        })
      continue
    }
    // Small ovoid spikelets on uneven rays sit just below a short green bract.
    const node = path(0.94)
    for (let k = 0; k < 7; k++) {
      const d = a + k * turn,
        reach = k < 3 ? 0.012 : 0.022 + 0.034 * rng()
      const end = shift(node, polar(d, reach, 0.012 + 0.75 * reach - (k > 4 ? 0.03 : 0)), 1)
      if (k > 2)
        hair(b, (t) => mix(node, end, t).addScaledVector(up, 0.012 * sin(pi * t)), 0.0026, base, {
          taper: 0.2,
        })
      bead(end, 0.0062, 0.0145, b.varied(accent, 0.5), {
        axis: polar(d, 0.8, k > 4 ? 0.1 : 1).normalize(),
        cols: 5,
        rows: 3,
        shape: (z) => 1 - 0.25 * z,
        fine: k > 4,
      })
    }
  }
}

// Royal water lily: flat ribbed pads with a low upturned rim.
function victoria(b) {
  const { patch, stem, phase, base, accent, close, rng, varied, m } = b
  const wall = colour('#8d5a43'),
    span = m.width * 2.6
  for (let i = 0; i < m.count; i++) {
    const a = phase + (i * tau) / m.count
    const r = span * (0.76 + 0.24 * rng())
    const centre = polar(a, span * (1.76 + 0.25 * rng()), 0.012 * rng())
    const c = varied(base)
    patch(
      close ? 24 : 14,
      close ? 72 : 54,
      1,
      (u, t) => {
        const theta = tau * u + a,
          edge = clamp((t - 6 / 7) * 7),
          flat = clamp((t * 7) / 6)
        const notch = 1 - 0.035 * max(0, cos(theta - a)) ** 60
        const pos = shift(centre, polar(theta), r * (0.004 + 0.996 * flat + 0.012 * edge) * notch)
        pos.y += r * (0.012 * flat ** 2 + 0.095 * edge) + 0.02
        // Thirteen main veins fork towards the rim in a paler green net.
        const vein =
          abs(cos(6.5 * (theta - a))) ** 24 * (1 - 0.5 * flat) +
          0.4 * abs(cos(13 * (theta - a) + 0.5)) ** 24 * flat
        return [
          pos,
          shade(mix(mix(c, colour('#a9b45c'), 0.45 * vein), wall, edge * 0.7), 0.94 + 0.1 * flat),
        ]
      },
      { wrap: true, minRows: 7, minCols: 18 },
    )
  }
  const at = shift(origin, up, 0.06)
  stem(origin, at, 0.05, 0.045, base)
  flower(
    b,
    at,
    0.86,
    accent,
    [
      [12, 1.25, 1.55, 1, 0.17],
      [12, 0.86, 1.2, 0.98, 0.16],
      [10, 0.5, 0.75, 0.92, 0.15],
      [8, 0.24, 0.26, 0.8, 0.13],
    ],
    {
      tip: 0.75,
      sepals: 4,
      sepal: 0.2,
      calyx: colour('#7c5145'),
      stalk: 0.08,
      petal: { flutter: true },
    },
  )
  stamens(b, at, up, 40, 0.3, 0.36, colour('#e8b04f'), { anther: colour('#c4577a'), width: 0.022 })
}

function duckPotato(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const maroon = colour('#7a1f3c')
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      q = (i + 0.5) / m.count
    const h = 0.5 + 0.2 * rng() - 0.18 * q,
      lean = 0.1 + 0.27 * q
    const foot = polar(a, 0.08 * sqrt(q))
    const path = (t) => shift(foot, up, h * t).addScaledVector(polar(a), lean * t ** 1.7)
    sweep(path, (t) => 0.014 - 0.007 * t, base, { rows: 7, cols: 6, tile: 1 })
    // Two long pointed lobes run back past the stalk of the arrowhead.
    sheet(b, path(1), a + 0.3 * random(), 0.27, 0.082, base, {
      from: 0.45 + 0.6 * q,
      to: 0.85 + 0.7 * q,
      narrow: 0.92,
      widest: 0.16,
      tip: 1.15,
      back: 0.95,
      corner: 0.95,
      cup: 0.1,
      fold: 0.12,
      rows: 11,
      cols: 8,
      minCols: 4,
      flutter: true,
    })
  }
  for (let s = 0; s < 3; s++) {
    const a = phase + 1.1 + s * 2.1,
      h = 0.93 - 0.13 * s
    const path = (t) => polar(a, 0.03 + (0.06 + 0.07 * s) * t * t, h * t)
    sweep(path, (t) => 0.012 - 0.006 * t, base, { rows: 7, cols: 6 })
    for (let k = 0; k < 9; k++) {
      const tier = Math.floor(k / 3),
        d = a + (k * tau) / 3 + tier * 0.6,
        node = path(1 - 0.09 * tier)
      const axis = polar(d, 0.8, 0.62).normalize()
      const end = shift(node, polar(d, 0.052 + 0.012 * tier, 0.042), 1)
      b.stem(node, end, 0.0034, 0.003, base, { cols: 4 })
      flower(b, end, 0.058, accent, [[3, 0.75, 1.5, 1, 0.56]], {
        axis,
        tip: 0.5,
        cup: 0.12,
        sepals: 0,
        stalk: 0.2,
        petal: {
          flutter: true,
          widest: 0.66,
          rows: 7,
          paint: (t, x, c) => mix(c, maroon, t > 0.1 && t < 0.42 && abs(x) < 0.8 ? 0.85 : 0),
        },
      })
      stamens(b, end, axis, 14, 0.018, 0.02, gold, { width: 0.0022 })
    }
  }
}

function poppies(b) {
  const { patch, sweep, base, accent, phase, rng, random, close, varied, m } = b
  for (let i = 0; i < m.count * 2; i++) {
    const d = phase + i * turn,
      at = polar(d, 0.14 + 0.34 * sqrt(i / m.count / 2) * (1.7 + 0.25 * random()), 0.006 + 0.012 * rng())
    const heading = d + 0.9 * random(),
      size = 0.115 + 0.045 * rng()
    const c = varied(mix(base, colour('#83ae35'), 0.2 + 0.3 * rng()))
    sweep((t) => polar(d - 0.25 * (1 - t), at.length() * t, 0.005 + (at.y - 0.005) * t), 0.0028, base, {
      rows: 4,
      cols: 4,
    })
    patch(
      close ? 10 : 7,
      close ? 44 : 32,
      1,
      (u, t) => {
        const a = tau * u,
          rib = cos(7 * a)
        const r = size * t * (1 - 0.28 * max(0, -cos(a)) ** 9)
        const pt = shift(at, polar(heading), r * cos(a) * 1.12).addScaledVector(
          polar(heading + pi / 2),
          r * 0.94 * sin(a),
        )
        pt.y += size * (0.07 * t * (1 - t) + 0.018 * t * sin(3 * a + i))
        return [pt, shade(c, 0.88 + 0.2 * t + 0.05 * max(0, rib) ** 6)]
      },
      { wrap: true, minRows: 3, minCols: 12 },
    )
    if (i % 5) continue
    const top = shift(at, polar(d + 1.2, 0.07, 0.19 + 0.05 * rng()), 1)
    sweep((t) => mix(at, top, t).addScaledVector(polar(d), 0.02 * sin(pi * t)), 0.0068, base, {
      rows: 4,
      cols: 5,
    })
    const axis = polar(d + 1.2, 0.28, 1).normalize()
    flower(b, top, 0.155, accent, [[3, 0.8, 1.35, 1, 0.62]], {
      axis,
      tip: 0.5,
      cup: 0.22,
      sepals: 3,
      stalk: 0.09,
      petal: {
        flutter: true,
        widest: 0.66,
        cols: 6,
        rows: 9,
        paint: (t, x, c) => mix(c, colour('#f2b92a'), max(0, 0.8 - 1.7 * t)),
      },
    })
    stamens(b, top, axis, 26, 0.036, 0.048, colour('#74304a'), {
      anther: colour('#5b2338'),
      width: 0.0034,
    })
  }
}

function thalia(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const bract = mix(accent, colour('#d9c8d8'), 0.4),
    violet = mix(accent, colour('#6a35a5'), 0.5)
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      q = (i + 0.5) / m.count
    const foot = polar(a, 0.09 * sqrt(q)),
      h = 0.34 + 0.2 * rng() - 0.08 * q
    const path = (t) => shift(foot, up, h * t).addScaledVector(polar(a), (0.05 + 0.14 * q) * t * t)
    sweep(path, (t) => 0.0095 - 0.004 * t, base, { rows: 6, cols: 6, tile: 1 })
    sheet(b, path(1), a + 0.25 * random(), 0.3 + 0.05 * rng(), 0.072, base, {
      from: 0.12 + 0.5 * q,
      to: 0.42 + 0.7 * q,
      narrow: 0.5,
      widest: 0.32,
      tip: 0.95,
      cup: 0.14,
      fold: 0.1,
      rows: 10,
      cols: 6,
      flutter: true,
    })
  }
  for (let s = 0; s < 3; s++) {
    const a = phase + 0.6 + s * 2.2,
      h = 0.93 - 0.08 * s
    const path = (t) => polar(a, 0.03 + 0.07 * (s + 0.4) * t * t, h * t)
    sweep(path, (t) => 0.0066 - 0.003 * t, base, { rows: 8, cols: 5 })
    for (let k = 0; k < 9; k++) {
      const d = a + k * turn,
        from = path(1 - 0.021 * k)
      const reach = 0.1 + 0.05 * rng(),
        drop = 0.12 + 0.08 * rng()
      // The rachis zigzags as it hangs. Each angle holds a pair of bracts.
      const spray = (t) =>
        shift(from, polar(d), reach * sin(min(1, t * 1.25) * 1.45)).addScaledVector(
          up,
          0.06 * sin(pi * t * 0.8) - drop * t * t,
        )
      hair(b, spray, 0.0035, base, { rows: 6, taper: 0.4 })
      for (let j = 0; j < 7; j++) {
        const at = spray(0.36 + 0.64 * (j / 6)),
          side = d + (j % 2 ? 1 : -1) * 1.1
        for (const w of [0.35, -0.35])
          sheet(b, at, side + w, 0.024, 0.0066, bract, {
            from: 1.5,
            to: 2.2,
            tip: 1,
            tile: 2,
            rows: 3,
            cols: 2,
            cup: 0.6,
            fine: j % 2 === 1,
          })
        if (j % 2 === 0)
          floret(
            b,
            shift(at, polar(side, 0.012, -0.004), 1),
            polar(side, 1, 0.1).normalize(),
            0.0125,
            violet,
            {
              points: 4,
              cup: 0.7,
              heart: colour('#f0e2ff'),
            },
          )
      }
    }
  }
}

export const pondForms = {
  lily: lilies,
  lotus: lilies,
  nouchali: lilies,
  whiteLotus: lilies,
  duckweed,
  hyacinth,
  hornwort,
  cattail: reeds,
  bulrush: reeds,
  victoria,
  sagittaria: duckPotato,
  hydrocleys: poppies,
  thalia,
}
