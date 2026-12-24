import { v, up, polar, shift, shade, mix, colour, turn, pi, tau, origin, clamp } from './brush.js'
import { cone, acorn, husk } from './mast.js'
import { brackets, vessel, morelPits } from './turned.js'
const { sin, cos, abs, sqrt, max } = Math
export function fungi(b) {
  const {
    sweep,
    patch,
    bead,
    base,
    accent,
    rng,
    random,
    phase,
    close,
    varied,
    m: { form: f, count, width: w },
  } = b
  if (f === 'shelf' || f === 'oyster') return brackets(b)
  const pits = f === 'morel' && morelPits(b.p.seed)
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn,
      h = i ? 0.52 + 0.41 * rng() : 1,
      r = w * h
    const foot = polar(a, sqrt(i) * w * 0.99)
    const capColour = varied(accent)
    if (f === 'puff') {
      puffball(b, foot, h, r)
      continue
    }
    if (f === 'chanterelle') {
      chanterelle(b, foot, a, h, r, capColour, i)
      continue
    }
    const tall = f === 'morel' || f === 'ink'
    const shaft = f === 'ink' ? 0.42 : tall ? 0.45 : f === 'bolete' ? 0.57 : 0.76
    const path = (t) =>
      shift(foot, polar(a), h * (0.09 * t + 0.046 * sin(t * pi))).addScaledVector(up, t * h * shaft)
    const at = path(1),
      thick = (f === 'bolete' ? 0.169 : f === 'ink' ? 0.043 : 0.078) * h
    sweep(path, (t) => thick * (1.25 - 0.58 * t + 0.16 * cos(t * 6)), base, {
      cols: close ? 18 : 12,
      rows: 9,
      tile: 0,
      minRows: 4,
    })
    if (f === 'agaric')
      sweep(
        (t) => path(0.62 + 0.17 * t),
        (t) => thick * (2.06 - 1.22 * t),
        base,
        { rows: 4, cols: 22, paint: (t) => shade(base, 1.12 - 0.12 * t), sculpt: (pt, o, t, x) => shift(pt, up, 0.012 * h * sin(5 * x) * (1 - t)) },
      )
    if (tall) {
      if (f === 'ink') inkCap(b, at, h, r, i)
      else {
        const spin = rng()
        const length = 0.3
        bead(shift(at, up, h * length * 0.82), r * 0.92, h * length, capColour, {
          rows: close ? 44 : 30,
          cols: close ? 64 : 36,
          minRows: 14,
          minCols: 18,
          angle: spin * tau,
          shape: (z, x) =>
            (1 - 0.2 * z) * (1 - 0.3 * pits(x / tau, (Math.asin(clamp((z + 1) / 2) * 2 - 1) / pi + 0.5))),
          paint: (t, x) => {
            const rim = pits(x / tau, t)
            return shade(mix(base, capColour, 0.72), 0.72 + 0.85 * (1 - rim) ** 2 + 0.12 * t)
          },
        })
      }
      continue
    }
    const bolete = f === 'bolete'
    function cap(t, a, underside) {
      const flute = 0.68 * sin(a * 6 + i) + 0.32 * cos(a * 13 - 2 * t)
      const radius = r * (0.003 + 0.997 * t) * (1 + 0.022 * flute)
      const z = (bolete ? 0.38 : 0.31) * sqrt(max(0, 1 - t * t))
      const gill = underside ? 0.024 * sin(a * 52) : 0
      const y =
        (underside ? -0.043 * (1 - t) + gill * (1 - t) : z) + (0.01 + 0.008 * t) * flute * t
      return shift(at, polar(a), radius).addScaledVector(up, h * y)
    }
    for (const underside of [false, true]) {
      patch(
        close ? 19 : 12,
        close ? 64 : 36,
        underside && !bolete ? 2 : 3,
        (u, t) => {
          const theta = u * tau,
            light = underside
              ? 0.61 + 0.26 * t + 0.085 * cos(theta * 37)
              : 1.14 - 0.27 * t + 0.06 * sin(theta * 6)
          return [
            cap(t, theta, underside),
            shade(underside ? base : mix(capColour, base, t ** 23 * 0.5), light),
          ]
        },
        { wrap: true, minRows: 5, minCols: 10 },
      )
    }
    if (f === 'agaric')
      for (let k = 0; k < 43; k++) {
        const t = sqrt((k + 0.28) / 44) * 0.96,
          pt = cap(t, turn * k, false)
        bead(pt, r * (0.038 + 0.039 * rng()), h * 0.022, base, { cols: 6, rows: 3, fine: true })
      }
  }
}
export function timber(b) {
  const {
    patch,
    sweep,
    base,
    accent,
    bead,
    phase,
    rng,
    random,
    close,
    varied,
    m: { form: f, count, width: w },
  } = b
  const log = ['log', 'hollow', 'mossLog'].includes(f),
    root = f === 'roots',
    rough = f === 'shattered'
  // Turn the hollow log so its open end can be seen.
  const yaw = f === 'hollow' ? 0.85 : 0.13
  const axis = log ? v(1, 0, yaw).normalize() : up,
    across = log ? v(-yaw, 0, 1).normalize() : v(1, 0, 0)
  const other = axis.clone().cross(across)
  const radius = log ? 0.43 : root ? 0.21 : w,
    length = log ? w : root ? 0.24 : 1
  const start = log ? shift(v(0, radius, 0), axis, -w / 2) : root ? v(0, 0.54, 0) : origin
  // Match the cut faces and outer/inner rings, including the broken rim.
  const columns = close ? 144 : 88
  const fissure = (a, t) => {
    const phase = 17 * a + 1.7 * sin(4 * a + t * 2) + 0.53 * sin(11 * a - 9 * t)
    return (0.5 + 0.5 * cos(phase)) ** 4 * (0.78 + 0.22 * sin(8 * a + 9 * t))
  }
  const knots = Array.from({ length: log ? 5 : 0 }, () => [rng() * tau, 0.1 + 0.8 * rng(), 0.1 + 0.16 * rng()])
  const edge = (a, t) =>
    radius *
    (log ? 1.1 - 0.3 * t + 0.05 * sin(5 * t + phase) : 1) *
    (1 +
      knots.reduce((sum, [ka, kt, size]) => {
        const da = Math.atan2(sin(a - ka), cos(a - ka)),
          dt = (t - kt) * length
        return sum + size * Math.exp(-7 * da * da - 14 * dt * dt)
      }, 0) +
      0.054 * sin(7 * a + 2 * t) +
      0.028 * sin(15 * a) -
      0.074 * fissure(a, t) +
      (!log ? (0.36 + 0.22 * sin(5 * a)) * (1 - t) ** 4 : 0))
  function ring(a, t, s = 1) {
    const tear = rough ? 0.37 : log ? (f === 'hollow' ? 0.32 : 0.5) : 0.012
    // Uneven splinters: a few long shards, short fibres and one lower side.
    const shards = (n, q) => abs(sin(n * a + q + 0.6 * sin(3 * a + q)))
    const jagged = log
      ? 0.5 * shards(2.5, phase) ** 3 + 0.3 * shards(6.5, 1.7 * phase) ** 2 + 0.2 * shards(14.5, phase) - 0.35 + 0.22 * sin(a + phase)
      : (sin(5 * a) + 0.38 * cos(17 * a) + 0.26 * sin(27 * a)) * s
    const lift = log ? 0.45 + 0.55 * s : 1
    const end = length * t + tear * lift * (jagged * t ** 24 - (log ? jagged * (1 - t) ** 24 : 0))
    const bend = log ? 0.17 * sin(t * 3.3 + phase) : 0
    return shift(start, axis, end)
      .addScaledVector(across, edge(a, t) * s * cos(a) + bend)
      .addScaledVector(other, edge(a, t) * s * sin(a) + (log ? 0.1 * sin(t * pi) + 0.3 * radius * t : 0))
  }
  const barked = log && f !== 'hollow'
  if (!root) {
    // Three lengths of bark keep its plates near their real proportions.
    const pieces = log ? 3 : 1,
      rows = Math.ceil((close ? 45 : 27) / pieces)
    for (let piece = 0; piece < pieces; piece++) patch(
      rows,
      log ? (close ? 120 : 72) : columns,
      0,
      (u, y) => {
        const a = u * tau,
          s = (piece + y) / pieces,
          t = log ? clamp(0.5 - 0.5 * Math.sign(1 - 2 * s) * abs(1 - 2 * s) ** 0.7) : s
        return [
          ring(a, t),
          shade(
            base,
            1.11 + 0.19 * sin(9 * a + 3 * t) + 0.13 * sin(31 * a - 6 * t) - (barked ? 0.2 : 0.66) * fissure(a, t),
          ),
        ]
      },
      { wrap: true, minRows: log ? 3 : 5, minCols: 14 },
    )
    const inner = f === 'hollow' ? 0.8 : 0.006
    if (f === 'hollow')
      patch(
        close ? 24 : 14,
        columns,
        0,
        (u, t) => [
          ring(tau * u, t, inner * (1 - 0.05 * sin(5 * tau * u + 9 * t))),
          shade(mix(base, accent, 0.5), 0.16 + 0.75 * abs(2 * t - 1) ** 5),
        ],
        { wrap: true, minRows: 4, minCols: 14 },
      )
    for (const t of [0, 1])
      patch(
        close ? 36 : 22,
        columns,
        3,
        (u, y) => {
          const r = inner + (1 - inner) * y,
            a = u * tau
          const c = f === 'mossLog' ? colour('#ab8964') : accent
          return [
            ring(a, t, r),
            shade(
              mix(c, base, r ** 13),
              0.92 +
                0.12 * sin(64 * r + sin(5 * a) * r) +
                0.062 * sin(33 * r) -
                0.51 * r ** 3 * max(0, cos(6 * a + 2 * sin(3 * a) + 0.56 * r)) ** 15,
            ),
          ]
        },
        { wrap: true, minRows: 5, minCols: 14 },
      )
  }
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      t = log ? 0.11 + 0.78 * rng() : 0.21 + rng() * 0.15
    const pt = root ? start : ring(a, t, 0.66)
    const end = root
      ? v(cos(a) * (0.53 + 0.48 * rng()), 0.56 + 0.51 * sin(a), 0.5 * random())
      : log
        ? ring(a, t + 0.05 * random(), 1.3 + 0.7 * rng()).addScaledVector(up, 0.1 + 0.3 * rng())
        : polar(a + 0.19 * random(), radius * (1.65 + rng()), 0.005)
    const bend = random() * 0.105
    const side = polar(a + pi / 2)
    const path = (u) =>
      mix(pt, end, u)
        .addScaledVector(side, bend * sin(u * 7) * u)
        .addScaledVector(up, (root ? 0.087 : log ? 0.041 : -0.071) * sin(u * pi))
    const width = radius * (root ? 0.61 : log ? 0.23 : 0.39)
    const thickness = (u) =>
      log ? width * (0.62 + 0.75 * (1 - u) ** 2.4) * (0.72 + 0.5 * abs(sin(i * 2.7))) : width * ((1 - u) ** 1.37 + 0.043)
    sweep(path, thickness, varied(base), {
      rows: close ? 22 : 16,
      cols: close ? 20 : 13,
      sculpt: (p, c, u, x) => p.lerp(c, 0.083 * sin(5 * x + 4 * u)),
      minRows: 5,
      minCols: 5,
    })
    if (log)
      bead(path(1), thickness(1), 0.05, mix(base, accent, 0.7), {
        axis: path(1).sub(path(0.9)).normalize(),
        cols: close ? 20 : 13,
        rows: 5,
        shape: (z, a) => 1 + 0.1 * sin(5 * a),
      })
    if (root)
      for (let k = 0; k < 3; k++) {
        const u = 0.33 + 0.19 * k
        const fork = path(u)
        const tip = shift(path(u + 0.26), polar(a + k * turn), 0.12 + 0.15 * rng()).addScaledVector(
          up,
          0.18 * random(),
        )
        const arch = 0.071 * random()
        sweep(
          (v) =>
            mix(fork, tip, v)
              .addScaledVector(up, arch * sin(5 * v) * v)
              .addScaledVector(side, bend * sin(pi * v)),
          (v) => thickness(u) * (0.46 - 0.43 * v),
          base,
          { rows: 9, cols: close ? 9 : 6 },
        )
      }
  }
  if (f === 'mossLog') {
    // Moss is a continuous cushion that thins out down both flanks.
    const cushion = (x, t) => {
      const a = -pi / 2 + x
      const patchy = sin(3.1 * x + 9 * t + phase) + sin(17 * t - 2.3 * x) + 0.7 * sin(31 * t + 5 * x + phase)
      return 0.075 + 0.022 * patchy - 0.05 * x * x + 0.012 * sin(9 * x + 40 * t) + 0.012 * sin(63 * t - 7 * a)
    }
    const point = (x, t, k = 1) => {
      const pt = ring(-pi / 2 + x, t)
      const centre = ring(-pi / 2 + x, t, 0.001)
      return shift(pt, pt.clone().sub(centre).normalize(), max(-0.05, cushion(x, t)) * k)
    }
    for (let piece = 0; piece < 4; piece++)
      patch(
        close ? 30 : 20,
        close ? 44 : 28,
        1,
        (u, y) => {
          const x = 1.75 * (2 * u - 1),
            t = 0.015 + (0.965 * (piece + y)) / 4,
            depth = clamp(cushion(x, t) * 9)
          return [point(x, t), shade(mix(base, accent, 0.45 + 0.55 * depth), 0.5 + 0.55 * depth)]
        },
        { minRows: 6, minCols: 8 },
      )
    for (let i = 0; i < (close ? 2600 : 1500); i++) {
      const x = 1.35 * random(),
        t = 0.03 + 0.93 * rng()
      if (cushion(x, t) < 0.02) continue
      b.blade(point(x, t, 0.9), rng() * tau, 0.02 + 0.03 * rng(), 0.03 + 0.035 * rng(), 0.012, varied(accent), {
        rows: 2,
        cols: 1,
        tile: 1,
        minRows: 1,
        minCols: 1,
        fine: i % 3 !== 0,
      })
    }
  }
}
export function litter(b) {
  const {
    bead,
    blade,
    stem,
    phase,
    rng,
    random,
    base,
    accent,
    close,
    varied,
    m: { form: f, count, width: w },
  } = b
  for (let i = 0; i < count; i++) {
    const a = i * turn + phase,
      dir = rng() * tau
    const pt = polar(
      a,
      (f === 'cones' ? 1.27 : w) * sqrt(i / count) * (0.78 + 0.22 * rng()),
      rng() * 0.074,
    )
    const c = varied(mix(base, accent, rng())),
      l = 0.65 + rng() * 0.44
    if (f === 'cones') {
      // The first cone stands propped up. The others lie on their sides.
      const axis = polar(dir, i ? 1 : 0.42, i ? 0.13 : 0.9).normalize()
      const girth = 0.33 * (0.92 + 0.16 * rng())
      cone(b, v(pt.x, i ? girth * 0.72 : 0.03, pt.z), axis, 1.02 * l + 0.1, girth)
    } else if (f === 'acorns') {
      acorn(b, pt, polar(a + 0.38 * sin(dir), 1, i % 3 ? 0.12 : 0.55).normalize(), 0.78 + 0.18 * rng())
    } else if (f === 'husks') {
      const axis = polar(dir, i % 2 ? 0.8 : 0.3, i % 2 ? 0.5 : 0.95).normalize()
      husk(b, v(pt.x, 0.24 * axis.y + 0.27 * (1 - axis.y), pt.z), axis, 0.95 + 0.15 * rng(), rng() * tau)
    } else if (f === 'needles') {
      // Fascicles of two long needles, matted most thickly in the middle.
      for (let j = 0; j < 8; j++) {
        const q = polar(rng() * tau, 0.93 * w * rng() ** 0.56, 0.03 + 0.04 * rng()),
          d = rng() * tau,
          long = 0.85 + 0.55 * rng(),
          tint = varied(mix(base, accent, rng()), 0.5)
        for (const s of [-1, 1])
          blade(q, d + s * (0.05 + 0.09 * rng()), long, 0.03 * random(), 0.021, tint, {
            rows: j % 3 ? 2 : 3,
            cols: 1,
            tile: 2,
            arch: 0.05 * rng(),
            curve: 0.12 * random(),
            power: 0.3,
            minRows: 1,
            minCols: 1,
            fine: j % 3 !== 0,
          })
      }
    } else if (f === 'twigs') {
      const r = 0.047,
        tip = shift(pt, polar(dir), l * 2.15).addScaledVector(up, r * random())
      const side = polar(dir + pi / 2)
      const path = (t) =>
        mix(pt, tip, t)
          .addScaledVector(side, r * 1.6 * sin(7 * t + i) * sin(pi * t))
          .addScaledVector(up, r * sin(t * pi))
      b.sweep(path, (t) => r * (1 - t * 0.76), c, {
        rows: 12,
        cols: 9,
      })
      for (let j = 0; j < 3; j++) {
          const fork = path(0.31 + 0.22 * j)
          stem(
            fork,
            shift(fork, polar(dir + random()), l * 0.73).addScaledVector(up, rng() * 0.31),
            r * 0.61,
            r * 0.1,
            base,
            { fine: j === 1 },
          )
        }
    } else if (f === 'ribbons') {
      blade(pt, dir, l * 2.8, 0.053, 0.188, c, {
        power: 0.27,
        rows: close ? 36 : 24,
        cols: 8,
        edge: (t, x) => 1 + 0.13 * sin(31 * t + 3 * x),
        tile: 0,
        arch: 0.14,
        twist: random() * 4,
        curve: 1.2 * random(),
        ripple: 0.23,
      })
    } else {
      const maple = f === 'mapleLitter'
      stem(pt, shift(pt, polar(dir), -0.31), 0.018, 0.009, base)
      for (let k = 0; k < (maple ? 5 : 1); k++) {
        blade(
          pt,
          dir + (maple ? (k - 2) * 0.72 : 0),
          l * (maple ? 1 - 0.13 * abs(k - 2) : 1.57),
          0.082 * random(),
          maple ? 0.25 : 0.49,
          c,
          {
            rows: maple ? (close ? 26 : 17) : close ? 40 : 26,
            cols: maple ? undefined : close ? 6 : 4,
            flare: maple ? 0 : 0.7,
            power: maple ? 0.72 : 0.6,
            // Rounded oak lobes with narrow sinuses, deepest at the middle of the leaf.
            edge: maple
              ? (t, x) => 0.78 + 0.207 * cos(28 * t + 0.86 * x)
              : (t, x) => 0.36 + 0.64 * abs(sin(13.4 * t + 0.35 + 0.3 * Math.sign(x))) ** 0.62,
            arch: 0.115,
            twist: random() * 0.64,
            ripple: 0.097,
          },
        )
      }
    }
  }
}
function puffball(b, foot, h, r) {
  const { base, accent, close } = b
  const tint = b.varied(mix(base, accent, 0.3))
  // A pear: the round head runs into the sterile stalk without a joint.
  b.bead(shift(foot, up, h * 0.5), r * 0.98, h * 0.5, tint, {
    rows: close ? 34 : 22,
    cols: close ? 44 : 28,
    minRows: 8,
    minCols: 10,
    shape: (z, a) => {
      const stalk = clamp((0.25 - z) / 0.75)
      return (1 - 0.1 * z * z) * (1 - 0.42 * stalk ** 0.8) * (1 + 0.45 * stalk ** 5) * (1 + 0.02 * sin(3 * a + 5 * z))
    },
    paint: (t, a, c) => shade(mix(c, base, 1 - t), 0.76 + 0.3 * t),
  })
}
function chanterelle(b, foot, a, h, r, tint, i) {
  const { base, accent, close } = b
  // Stem and cap are one trumpet, with decurrent ridges and a wavy margin.
  const lean = 0.13 * h
  vessel(
    b,
    foot,
    (k, d) => {
      const fold = 0.62 * sin(3 * d + i) + 0.38 * sin(7 * d - 2 * i)
      const flare = r * (0.2 + 0.1 * (1 - k) ** 3 + 0.8 * k ** 3.4)
      return [
        Math.min(1, k / 0.09) * flare * (1 + 0.09 * fold * k ** 5),
        h * (0.98 * max(0, (k - 0.09) / 0.91) ** 0.92 - 0.17 * k ** 9 + 0.07 * fold * k ** 7),
      ]
    },
    h * 0.05,
    {
      tile: 2,
      innerTile: 3,
      rows: close ? 46 : 30,
      cols: close ? 72 : 40,
      warp: (pt, k) => pt.addScaledVector(polar(a), lean * k * k),
      paint: (k, d, inner) =>
        inner
          ? shade(mix(tint, accent, 0.5), 0.8 + 0.3 * k)
          : shade(mix(base, tint, 0.25 + 0.3 * k), 0.8 + 0.26 * k),
    },
  )
}
function inkCap(b, at, h, r, i) {
  const { base, accent, close, rng, random } = b
  const crown = mix(accent, colour('#8a5c34'), 0.75),
    ink = colour('#2c2629'),
    white = mix(base, colour('#ffffff'), 0.55)
  const old = i % 3 === 1
  const top = 0.565 * h,
    bottom = -0.13 * h
  // Tall bullet cap that opens a little at the inky margin with age.
  const radius = (t) => r * (0.62 + 0.36 * t ** 0.7) * sqrt(max(0, 1 - (1 - t) ** 3.1)) * (old ? 1 + 0.3 * t ** 7 : 1 - 0.13 * t ** 8)
  const place = (t, a) => shift(at, polar(a), radius(t) * (1 + 0.02 * sin(5 * a))).addScaledVector(up, top + (bottom - top) * (1 - (1 - t) ** 1.25))
  const colourAt = (t) => {
    const c = mix(crown, white, clamp((t - 0.06) * 9))
    return mix(c, ink, clamp((t - (old ? 0.72 : 0.93)) * (old ? 5 : 9)) * 0.85)
  }
  b.patch(close ? 22 : 14, close ? 34 : 22, 3, (u, s) => {
    const t = s ** 1.7
    return [place(t, u * tau), shade(colourAt(t), 0.94 + 0.1 * (1 - t))]
  }, {
    wrap: true,
    minRows: 7,
    minCols: 9,
  })
  b.patch(4, close ? 34 : 22, 2, (u, t) => [place(1, u * tau).lerp(shift(at, up, bottom * 0.3), t), shade(ink, 1.5 - 0.6 * t)], {
    wrap: true,
    minRows: 1,
    minCols: 9,
  })
  // Upturned scales in loose rows, browner toward the crown.
  const n = close ? 120 : 64
  for (let k = 0; k < n; k++) {
    const t = 0.1 + 0.82 * ((k + rng()) / n) ** 0.85,
      a = k * turn + 0.4 * random()
    const s = r * (0.36 + 0.2 * rng())
    b.blade(place(t, a), polar(a, 0.25, -1).normalize(), s, s * (0.16 + 0.24 * rng()), s * 0.27, mix(colourAt(t), crown, clamp(0.75 - t) * 0.6), {
      cols: 2,
      rows: 3,
      power: 0.45,
      tile: 3,
      axis: polar(a),
      arch: -s * 0.03,
      fine: k % 3 !== 0,
      minRows: 1,
      paint: (y, x, c) => shade(mix(c, crown, 0.4 * y), 1.1),
    })
  }
}
