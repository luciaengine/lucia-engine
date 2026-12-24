import { up, polar, shift, mix, shade, colour, turn, pi, tau } from './brush.js'
import { sheet, hair, stamens, flower, funnel, fan, mound, cover } from './parts.js'
const { sin, cos, sqrt, max, min, abs } = Math
const white = colour('#ffffff')

// Silky tufts hang from the bent tips of the culms. Each is a bundle of hairs
// over a small soft core, so it stays white and loose at any distance.
function cottonGrass(b) {
  const { sweep, bead, base, accent, phase, rng, random, m } = b
  const silk = mix(accent, white, 0.5),
    brown = colour('#7a5a3c')
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      q = sqrt((i + 0.5) / m.count)
    const h = 0.7 + 0.28 * rng(),
      foot = polar(a, 0.2 * q)
    const path = (t) => shift(foot, up, h * t).addScaledVector(polar(a), (0.05 + 0.16 * q) * t * t)
    sweep(path, (t) => 0.0055 - 0.003 * t, mix(base, brown, 0.12), { rows: 6, cols: 5 })
    for (let k = 0; k < 6; k++)
      sheet(b, foot, a + k * turn, 0.36 + 0.36 * rng(), m.width * 0.62, base, {
        from: 0.08 + 0.12 * rng(),
        to: 0.45 + 0.75 * rng(),
        narrow: 0.8,
        widest: 0.25,
        tip: 1,
        fold: 0.35,
        cup: 0,
        cols: 2,
        rows: 6,
        twist: random(),
      })
    const top = path(1),
      heads = 2 + (i % 3 ? 1 : 0)
    for (let k = 0; k < 2; k++)
      sheet(b, top, a + k * 2.6, 0.06 + 0.05 * rng(), 0.006, mix(base, brown, 0.6), {
        from: 0.2 + 0.6 * k,
        to: 0.8,
        tip: 1,
        rows: 3,
        cols: 2,
      })
    for (let k = 0; k < heads; k++) {
      const d = a + (k * tau) / heads + 0.6 * random(),
        reach = 0.035 + 0.045 * rng()
      const node = shift(top, polar(d, reach, 0.012 - 0.022 * k), 1)
      hair(b, (t) => mix(top, node, t).addScaledVector(up, 0.018 * sin(pi * t)), 0.0035, brown, {
        taper: 0.3,
      })
      const size = 0.068 + 0.02 * rng()
      bead(node, 0.0085, 0.011, brown, { rows: 3, cols: 5 })
      bead(shift(node, polar(d, 0.1, -0.46), size), 0.021, size * 0.44, silk, {
        axis: polar(d, 0.22, -1).normalize(),
        rows: 4,
        cols: 6,
        tile: 2,
        shape: (z) => 1 + 0.12 * z,
        paint: (t, x, c) => shade(c, 0.94 + 0.06 * t),
      })
      for (let j = 0; j < 46; j++) {
        const e = d + j * turn,
          out = sqrt(((j * 0.618) % 1) + 0.03)
        const len = size * (0.82 + 0.4 * rng())
        hair(
          b,
          (t) =>
            shift(node, polar(e), len * out * (0.95 * t - 0.42 * t * t))
              .addScaledVector(polar(d), 0.24 * len * t)
              .addScaledVector(
                up,
                len * (0.24 * sin(pi * t) * out - t * t * (0.98 - 0.5 * out) - 0.08 * t),
              ),
          0.0068,
          silk,
          { rows: 3, taper: 0.8, tile: 2, tilt: 0.5 * random() },
        )
      }
    }
  }
}

function avens(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const petal = mix(accent, white, 0.55),
    gold = colour('#f2b51f'),
    wood = colour('#6d4b35')
  const spread = 0.86
  for (let i = 0; i < 12; i++) {
    const a = phase + i * turn
    sweep(
      (t) => polar(a + 0.4 * t * random(), 0.02 + spread * 0.8 * t, 0.025),
      (t) => 0.012 - 0.007 * t,
      wood,
      {
        rows: 4,
        cols: 4,
        minRows: 1,
      },
    )
  }
  // A flat mat of small scalloped leaves, dark above with a sunk midrib.
  for (let i = 0; i < 156; i++) {
    const a = phase + i * turn,
      at = polar(a, spread * sqrt((i + 0.3) / 156), 0.03 + 0.05 * rng())
    const open = 0.75 + 0.6 * rng()
    sheet(b, at, a + 1.6 * random(), 0.18 + 0.06 * rng(), 0.046, shade(base, 0.92 + 0.2 * rng()), {
      from: open,
      to: open + 0.45,
      narrow: 0.6,
      widest: 0.55,
      tip: 0.5,
      tooth: 0.17,
      cup: 0.1,
      fold: 0.12,
      rows: 8,
      cols: 2,
      rib: 0.22,
      fine: i % 4 === 3,
    })
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + 0.5 + i * turn,
      r = 0.7 * sqrt((i + 0.35) / m.count),
      h = 0.55 + 0.35 * rng()
    const path = (t) => polar(a, r + 0.07 * t * t, 0.04 + h * t)
    sweep(path, (t) => 0.011 - 0.003 * t, mix(base, wood, 0.55), { rows: 5, cols: 5 })
    const axis = polar(a, 0.22 + 0.2 * random(), 1).normalize(),
      top = path(1)
    flower(b, top, 0.19, petal, [[8, 1, 1.35, 1, 0.31]], {
      axis,
      tip: 0.5,
      cup: 0.2,
      sepals: 0,
      stalk: 0.16,
      petal: { widest: 0.66, narrow: 0.3, rows: 6 },
    })
    stamens(b, top, axis, 40, 0.085, 0.07, colour('#f5cf52'), {
      anther: gold,
      width: 0.0062,
      inner: 0.35,
    })
    b.bead(shift(top, axis, 0.018), 0.026, 0.026, colour('#b3b03e'), { axis, rows: 3, cols: 6 })
  }
}

function crowberry(b) {
  const { sweep, bead, base, accent, phase, rng, random, m } = b
  const wood = colour('#7d4c37'),
    fresh = mix(base, colour('#93b344'), 0.55)
  const shoots = []
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      reach = 0.95 + 0.6 * rng()
    const path = (t) =>
      polar(
        a + 0.3 * sin(3 * t + i),
        0.04 + reach * t,
        0.035 + 0.05 * sin(5 * t + i) ** 2 + 0.2 * t ** 5,
      )
    sweep(path, (t) => 0.018 - 0.012 * t, wood, { rows: 9, cols: 5 })
    shoots.push([path, 0.12, 1, 72])
    for (let k = 0; k < 7; k++) {
      const t = 0.12 + 0.118 * k,
        root = path(t),
        d = a + (k % 2 ? 1 : -1) * (0.65 + 0.5 * rng())
      const len = 0.42 + 0.22 * rng(),
        rise = 0.12 + 0.3 * rng()
      const side = (s) =>
        shift(root, polar(d), len * s * (1 - 0.3 * s)).addScaledVector(up, rise * s * s + 0.03 * s)
      hair(b, side, 0.013, wood, { rows: 4, taper: 0.6 })
      shoots.push([side, 0.04, 1, 44])
    }
  }
  // Short plump needles clothe every shoot like a tiny conifer.
  for (const [path, from, to, n] of shoots) {
    const spin = rng() * tau
    for (let j = 0; j < n; j++) {
      const t = from + ((to - from) * (j + 0.5)) / n,
        at = path(t),
        d = spin + j * turn
      const tangent = path(min(1, t + 0.03))
        .sub(path(t - 0.03))
        .normalize()
      const dir = polar(d, 0.86, 0.32).addScaledVector(tangent, 0.75).normalize()
      const tint = mix(base, fresh, t * t * (0.7 + 0.3 * rng()))
      hair(b, (s) => shift(at, dir, 0.082 * s), 0.021, tint, {
        rows: 1,
        taper: 0.5,
        tile: 1,
        tilt: 0.6 * random(),
      })
    }
  }
  for (let i = 0; i < 34; i++) {
    const [path] = shoots[(i * 5 + 1) % shoots.length],
      at = path(0.42 + 0.3 * rng())
    for (let k = 0; k < 1 + (i % 3 === 0); k++)
      bead(shift(at, polar(i * turn + 2.4 * k, 0.045, 0.035), 1), 0.041, 0.04, accent, {
        cols: 8,
        rows: 6,
        tile: 2,
        paint: (t, x, c) => shade(mix(c, colour('#5b5f86'), 0.22 * t), 0.8 + 0.3 * t),
      })
  }
}

function saxifrage(b) {
  const { base, accent, phase, rng, random } = b
  const rosettes = 380,
    blooms = 78,
    spread = cover(rosettes, 1.1, 0.5),
    open = cover(blooms, 1.1, 0.5)
  const surface = mound(b, 1.1, 0.5, base, { rows: 9, cols: 36, bumps: 0.04, edge: 0.03 })
  // Opposite scale leaves overlap in four ranks on tightly packed shoots.
  for (let i = 0; i < rosettes; i++) {
    const a = phase + i * turn,
      q = spread(i),
      at = surface(a, q)
    const axis = polar(a, 0.9 * q ** 2 + 0.1 * random(), 1).normalize()
    const tint = mix(base, colour('#8c5a3c'), 0.3 * rng() ** 3)
    for (let k = 0; k < 6; k++) {
      const d = polar(i + (k * pi) / 2 + (k > 3 ? pi / 4 : 0))
      const dir = d
        .addScaledVector(axis, -d.dot(axis))
        .normalize()
        .addScaledVector(axis, k > 3 ? 1.1 : 0.42)
      const root = shift(at, axis, k > 3 ? 0.03 : 0.012)
      hair(b, (t) => shift(root, dir, 0.078 * t), 0.066, shade(tint, k > 3 ? 1.35 : 1.05), {
        taper: 0.85,
        tile: 1,
      })
    }
  }
  const violet = mix(accent, colour('#a743b5'), 0.4)
  for (let i = 0; i < blooms; i++) {
    const a = phase + 1.1 + i * turn,
      q = open(i) * 0.97,
      at = surface(a, q)
    const axis = polar(a, 0.85 * q ** 2 + 0.2 * random(), 1).normalize()
    const top = shift(at, axis, 0.1 + 0.05 * rng())
    hair(b, (t) => mix(at, top, t), 0.02, mix(base, accent, 0.4), { rows: 1, taper: 0.2 })
    flower(b, top, 0.145, b.varied(violet, 0.3), [[5, 0.55, 1.2, 1, 0.38]], {
      axis,
      tip: 0.5,
      cup: 0.22,
      stalk: 0.22,
      turnBy: i,
      petal: {
        rows: 4,
        cols: 2,
        narrow: 0.4,
        widest: 0.6,
        light: [0.62, 1.1],
        fine: false,
      },
    })
    stamens(b, top, axis, 6, 0.05, 0.06, mix(violet, white, 0.2), {
      anther: colour('#c9682f'),
      width: 0.007,
      inner: 0.3,
    })
  }
}

// Ovate basal leaves with wavy margins and tall branched spires. The fruits
// form separate whorls with bare stem between them.
function dock(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  for (let i = 0; i < 15; i++) {
    const a = phase + i * turn,
      q = (i + 0.5) / 15
    const len = 0.33 - 0.09 * q
    const foot = polar(a, 0.03),
      tip = polar(a, 0.12 + 0.07 * rng(), 0.08 + 0.08 * q)
    hair(
      b,
      (t) => mix(foot, tip, t).addScaledVector(up, 0.03 * sin(pi * t)),
      0.014,
      mix(base, accent, 0.3),
      { taper: 0.1, tile: 1 },
    )
    sheet(b, tip, a + 0.3 * random(), len, 0.088, base, {
      from: 0.5 + 0.55 * rng(),
      to: 1.75 + 0.2 * random(),
      narrow: 0.72,
      widest: 0.32,
      tip: 0.62,
      back: 0.1,
      wave: 0.11,
      waves: 4,
      cup: 0.1,
      fold: 0.12,
      rows: 9,
      cols: 4,
      rib: 0.3,
    })
  }
  const fruit = [accent, mix(accent, colour('#c98a4a'), 0.5), mix(accent, colour('#8f9a4c'), 0.55)]
  const whorls = (path, from, to, n, r, size) => {
    for (let k = 0; k < n; k++) {
      const t = from + ((to - from) * k) / n,
        at = path(t),
        ring = 1 - 0.5 * (k / n)
      for (let j = 0; j < 7; j++) {
        const d = k + (j * tau) / 7 + 0.4 * random()
        // Paired membranous wings hang on a thin stalk.
        sheet(
          b,
          shift(at, polar(d, r * 0.2, 0.026 * random()), 1),
          d,
          r * ring * (1.15 + 0.5 * rng()),
          size * ring,
          fruit[(j + k) % 3],
          {
            from: 0.95 + 0.7 * rng(),
            to: 2.5 + 0.4 * random(),
            narrow: 0.35,
            widest: 0.55,
            tip: 0.45,
            cup: 0.12,
            tile: 2,
            rows: 2,
            cols: 2,
            fine: j % 2 === 1,
          },
        )
      }
    }
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + 0.8 + i * turn,
      h = i ? 0.68 + 0.26 * rng() : 1
    const path = (t) => polar(a, 0.03 + 0.17 * sqrt(i / m.count) * t + 0.02 * sin(4 * t), h * t)
    sweep(path, (t) => 0.0085 - 0.0055 * t, mix(base, accent, 0.45), { rows: 9, cols: 5 })
    whorls(path, 0.52, 1.01, 13, 0.03, 0.019)
    for (let k = 0; k < 2; k++) {
      sheet(b, path(0.26 + 0.14 * k), a + k * 2.4 + 1, 0.19 - 0.05 * k, 0.038, base, {
        from: 0.7,
        to: 1.8,
        narrow: 0.35,
        widest: 0.38,
        tip: 0.8,
        wave: 0.1,
        rows: 7,
        cols: 4,
      })
      const root = path(0.42 + 0.13 * k),
        d = a + 1 + k * 2.7,
        len = 0.3 * h
      const side = (t) => shift(root, polar(d), 0.12 * sin(1.5 * t)).addScaledVector(up, len * t)
      sweep(side, (t) => 0.005 - 0.003 * t, mix(base, accent, 0.45), { rows: 5, cols: 4 })
      whorls(side, 0.18, 1.01, 6, 0.027, 0.017)
    }
  }
}

function bindweed(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const pink = mix(accent, colour('#ef9fc0'), 0.5)
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      reach = 0.62 + 0.42 * rng(),
      lift = i % 3 === 0 ? 0.4 : 0.12
    // Weak stems trail, wind and lift their tips for something to climb.
    const path = (t) =>
      polar(
        a + 0.5 * sin(2.6 * t + i),
        0.04 + reach * t,
        0.02 + lift * t ** 2.4 + 0.035 * sin(9 * t + i) ** 2,
      ).addScaledVector(polar(a + pi / 2), 0.03 * sin(12 * t))
    sweep(path, (t) => 0.0085 - 0.004 * t, mix(base, colour('#8d6a4a'), 0.2), {
      rows: 18,
      cols: 5,
      minRows: 7,
    })
    for (let k = 0; k < 13; k++) {
      const at = path((k + 0.7) / 13.4),
        d = a + (k % 2 ? 1 : -1) * (0.9 + 0.5 * rng())
      const end = shift(at, polar(d, 0.05, 0.05 + 0.05 * rng()), 1)
      hair(b, (t) => mix(at, end, t), 0.006, base, { rows: 1, taper: 0.2 })
      sheet(b, end, d + 0.4 * random(), 0.14 - 0.035 * (k / 13), 0.031, base, {
        from: 0.95 + 0.4 * random(),
        to: 1.65 + 0.3 * random(),
        narrow: 0.95,
        widest: 0.12,
        tip: 0.75,
        back: 0.62,
        corner: 1.05,
        cup: 0.1,
        fold: 0.18,
        rows: 7,
        cols: 4,
      })
      if ((k + i) % 6 !== 3) continue
      const top = shift(at, polar(d + 2.2, 0.05, 0.13 + 0.07 * rng()), 1)
      hair(b, (t) => mix(at, top, t), 0.006, base, { taper: 0.2, tilt: 0.7 })
      const axis = polar(d + 1.6, 0.75, 1).normalize()
      for (let s = 0; s < 5; s++)
        sheet(b, top, polar((s * tau) / 5), 0.022, 0.008, base, {
          axis,
          from: 0.7,
          to: 0.3,
          rows: 2,
          cols: 2,
          tip: 0.8,
        })
      funnel(b, top, axis, 0.095, 0.075, mix(accent, white, 0.35), {
        throat: colour('#dfe08c'),
        star: i % 2 ? pink : mix(accent, white, 0.6),
      })
      stamens(b, shift(top, axis, 0.035), axis, 5, 0.012, 0.035, colour('#f3eee0'), { width: 0.0022 })
    }
  }
}

function clover(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const pale = mix(base, colour('#d7e2b4'), 0.55),
    blush = mix(accent, colour('#d58f9d'), 0.55)
  const leaves = m.count * 4
  for (let i = 0; i < leaves; i++) {
    const a = phase + i * turn,
      r = 0.98 * sqrt((i + 0.4) / leaves)
    const top = polar(a, r, 0.17 + 0.17 * rng() - 0.06 * r),
      foot = polar(a, r * 0.86, 0)
    hair(b, (t) => mix(foot, top, t).addScaledVector(polar(a), 0.03 * sin(pi * t)), 0.009, base, {
      taper: 0.1,
    })
    const spin = a + random(),
      size = 0.092 + 0.03 * rng(),
      tilt = 1.25 + 0.2 * random()
    for (let j = 0; j < 3; j++)
      sheet(b, top, spin + (j * tau) / 3, size, size * 0.47, base, {
        from: tilt,
        to: tilt + 0.3,
        narrow: 0.12,
        widest: 0.64,
        tip: 0.45,
        cup: 0.12,
        fold: 0.1,
        rows: 6,
        cols: 4,
        minCols: 4,
        paint: (t, x, c) => mix(c, pale, max(0, 1 - abs(t - 0.62 + 0.24 * abs(x)) * 9)),
      })
  }
  for (let i = 0; i < Math.round(m.count * 0.6); i++) {
    const a = phase + 0.9 + i * turn,
      r = 0.85 * sqrt((i + 0.4) / (m.count * 0.6)),
      h = 0.5 + 0.22 * rng()
    const path = (t) => polar(a, r + 0.04 * sin(3 * t), h * t)
    sweep(path, 0.0058, base, { rows: 4, cols: 4 })
    const top = path(1)
    b.bead(shift(top, up, 0.035), 0.04, 0.042, mix(accent, base, 0.25), { rows: 3, cols: 7 })
    // Slim pea florets stand on the crown and sag around the lower rim.
    for (let k = 0; k < 42; k++) {
      const y = 1 - (1.6 * (k + 0.5)) / 42,
        d = polar(k * turn, sqrt(1 - y * y), y),
        low = max(0, -y + 0.1)
      sheet(
        b,
        shift(shift(top, up, 0.035), d, 0.03),
        polar(k * turn),
        0.058,
        0.0165,
        mix(mix(accent, white, 0.6), blush, min(0.5, low * 0.8 + 0.08 * rng())),
        {
          from: Math.acos(y),
          to: Math.acos(y) + (y > -0.2 ? -0.6 : 0.4),
          narrow: 0.4,
          widest: 0.55,
          tip: 0.6,
          cup: 0.7,
          tile: 2,
          rows: 3,
          cols: 2,
          fine: k % 4 === 3,
        },
      )
    }
  }
}

function dandelion(b) {
  const { sweep, bead, base, accent, phase, rng, random, m } = b
  for (let i = 0; i < 17; i++) {
    const a = phase + i * turn,
      q = (i + 0.5) / 17
    // Backward teeth cut the strap almost to its midrib.
    sheet(b, polar(a, 0.02, 0.012), a, 0.47 - 0.12 * q + 0.05 * random(), 0.058, base, {
      from: 0.75 - 0.35 * q + 0.2 * rng(),
      to: 1.75 - 0.5 * q,
      narrow: 0.18,
      widest: 0.72,
      tip: 0.8,
      tooth: 0.62,
      bite: 1.4,
      cup: 0.1,
      fold: 0.16,
      curve: 0.12 * random(),
      rows: 15,
      cols: 4,
      minRows: 7,
      rib: 0.26,
    })
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + 0.7 + i * turn,
      clock = i % 3 === 1,
      h = (clock ? 0.8 : 0.5) + 0.2 * rng(),
      r = 0.07 + 0.1 * sqrt(i / m.count)
    const path = (t) => polar(a, 0.02 + r * t * (1.6 - 0.6 * t), h * t)
    sweep(path, (t) => 0.008 - 0.0015 * t, mix(base, colour('#a9685a'), 0.35), { rows: 6, cols: 6 })
    const top = path(1),
      axis = polar(a, 0.18, 1).normalize()
    if (clock) {
      bead(shift(top, up, 0.004), 0.02, 0.017, colour('#a4824f'), { rows: 4, cols: 8 })
      for (let k = 0; k < 9; k++)
        sheet(b, top, (k * tau) / 9, 0.05, 0.007, base, { from: 1.8, to: 2.9, tip: 1, rows: 3, cols: 2 })
      // Every seed holds a flat star of hairs. Together the stars close a globe.
      const down = colour('#f6f4ec')
      for (let k = 0; k < 110; k++) {
        const y = 1 - (1.86 * (k + 0.5)) / 110,
          d = polar(k * turn, sqrt(1 - y * y), y)
        const root = shift(top, d, 0.018),
          tip = shift(top, d, 0.098)
        hair(b, (t) => mix(root, tip, t), 0.0024, k % 2 ? down : colour('#b8a583'), {
          rows: 1,
          taper: 0.5,
        })
        const e1 = polar(k * turn + pi / 2),
          e2 = d.clone().cross(e1)
        for (let j = 0; j < 7; j++) {
          const q = (j * tau) / 7 + k
          const end = shift(tip, e1, 0.03 * cos(q))
            .addScaledVector(e2, 0.03 * sin(q))
            .addScaledVector(d, 0.014)
          hair(b, (t) => mix(tip, end, t), 0.0026, down, {
            rows: 1,
            taper: 0.7,
            tile: 2,
            tilt: q,
          })
        }
      }
      continue
    }
    // Sixty strap florets, widest and lowest at the rim, build a full dome.
    b.stem(shift(top, axis, -0.012), shift(top, axis, 0.028), 0.018, 0.028, base, { cols: 9 })
    for (let k = 0; k < 8; k++)
      sheet(b, top, (k * tau) / 8, 0.045, 0.008, base, {
        axis,
        from: 1.5,
        to: 2.8,
        tip: 1,
        rows: 3,
        cols: 2,
      })
    for (let k = 0; k < 84; k++) {
      const q = 1 - k / 84,
        d = k * turn
      const tilt = 0.12 + 1.42 * q ** 0.75
      sheet(
        b,
        shift(top, axis, 0.024).add(polar(d, 0.02 * q)),
        polar(d),
        0.046 + 0.05 * q,
        0.0088,
        mix(accent, colour('#f09a12'), 0.4 * (1 - q)),
        {
          axis,
          from: tilt * 0.75,
          to: tilt + 0.12 * random(),
          narrow: 0.6,
          widest: 0.7,
          tip: 0.35,
          cup: 0.35,
          tile: 2,
          rows: 3,
          cols: 2,
          light: [0.82, 1.08],
          fine: k % 3 === 1,
        },
      )
    }
  }
}

function thistle(b) {
  const { sweep, bead, base, accent, phase, rng, m } = b
  const spine = mix(base, colour('#e9e2b8'), 0.6)
  const leaf = (at, d, len, from) =>
    sheet(b, at, d, len, len * 0.23, base, {
      from,
      to: from + 0.75,
      narrow: 0.55,
      widest: 0.38,
      tip: 1.1,
      tooth: 0.72,
      bite: 1.2,
      wave: 0.12,
      waves: 5,
      fold: 0.22,
      cup: 0,
      rows: 15,
      cols: 4,
      minRows: 7,
      rib: 0.3,
      paint: (t, x, c) => (abs(x) === 1 ? mix(c, spine, 0.55) : c),
    })
  for (let i = 0; i < 7; i++)
    leaf(polar(phase + i * turn, 0.02, 0.012), phase + i * turn, 0.27 + 0.05 * rng(), 0.95 + 0.2 * rng())
  const head = (at, axis, r, open) => {
    bead(shift(at, axis, r * 0.75), r * 0.82, r, base, {
      axis,
      rows: 5,
      cols: 9,
      shape: (z) => 1 - 0.18 * z,
    })
    for (let k = 0; k < 46; k++) {
      const y = -0.8 + (1.6 * k) / 46,
        ring = polar(k * turn)
      const dir = ring.addScaledVector(axis, -ring.dot(axis)).normalize()
      const root = shift(at, axis, r * (0.75 + 0.95 * y)).addScaledVector(
        dir,
        r * 0.76 * sqrt(1 - y * y),
      )
      sheet(b, root, dir, r * 0.62, r * 0.09, k % 3 ? base : spine, {
        axis,
        from: 0.55 - 0.3 * y,
        to: 1.25 - 0.6 * y,
        narrow: 1,
        widest: 0.1,
        tip: 1.2,
        rows: 2,
        cols: 1,
        minCols: 1,
        fine: k % 3 === 1,
      })
    }
    for (let k = 0; k < (open ? 110 : 22); k++) {
      const q = sqrt((k + 0.5) / (open ? 110 : 22)),
        ring = polar(k * turn)
      const dir = ring.addScaledVector(axis, -ring.dot(axis)).normalize()
      const root = shift(at, axis, r * 1.6).addScaledVector(dir, r * 0.42 * q),
        len = r * (open ? 1.45 : 0.45)
      hair(
        b,
        (t) =>
          shift(root, axis, len * t * (1 - 0.34 * q * q)).addScaledVector(
            dir,
            len * 0.72 * q * t ** 1.4,
          ),
        r * 0.1,
        mix(accent, white, 0.25 * rng() * q),
        { rows: 2, taper: 0.35, tile: 2, tilt: k },
      )
    }
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      h = 0.66 + 0.22 * rng(),
      spread = 0.03 + 0.2 * sqrt(i / m.count)
    const path = (t) => polar(a, 0.02 + spread * t, h * t)
    sweep(path, (t) => 0.0095 - 0.004 * t, base, { rows: 8, cols: 6 })
    // Interrupted spiny wings run down the stem from every leaf.
    for (const s of [0, pi / 2, pi, -pi / 2])
      b.patch(
        16,
        1,
        1,
        (u, t, j) => [
          shift(path(0.06 + 0.86 * t), polar(a + s + 1.2 * t), 0.005 + u * (j % 2 ? 0.013 : 0.004)),
          u && j % 2 ? mix(base, spine, 0.45) : base,
        ],
        { minRows: 8 },
      )
    for (let k = 0; k < 6; k++)
      leaf(path(0.16 + 0.13 * k), a + k * turn, 0.21 - 0.024 * k, 0.7 + 0.15 * rng())
    for (let k = 0; k < 2; k++) {
      const root = path(k ? 0.74 : 1),
        d = a + 1.7 * k,
        axis = polar(d, k ? 0.5 : 0.16, 1).normalize()
      const end = k ? shift(root, axis, 0.13) : root
      if (k) b.stem(root, end, 0.0055, 0.005, base)
      head(end, axis, k ? 0.031 : 0.042, !k)
    }
  }
}

function nettle(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const string = mix(base, accent, 0.6)
  for (let i = 0; i < m.count + 1; i++) {
    const a = phase + i * turn,
      h = i ? 0.62 + 0.36 * rng() : 1,
      r = 0.2 * sqrt(i / m.count)
    const path = (t) => polar(a, r * (0.55 + 0.5 * t) + 0.012 * sin(5 * t), h * t)
    sweep(path, (t) => 0.0075 - 0.004 * t, mix(base, colour('#86704e'), 0.2), { rows: 9, cols: 4 })
    const pairs = 9
    for (let k = 0; k < pairs; k++) {
      const t = 0.17 + (0.82 * k) / (pairs - 1),
        at = path(t)
      const size = 0.165 * (0.62 + 0.5 * sin(pi * min(1, t * 1.05))) * (k === pairs - 1 ? 0.5 : 1)
      for (const s of [0, pi]) {
        const d = a + s + (k * pi) / 2 + 0.2 * random()
        const end = shift(at, polar(d, 0.24, 0.13), size)
        hair(b, (q) => mix(at, end, q), 0.0045, base, { rows: 1, taper: 0.2 })
        sheet(b, end, d, size, size * 0.31, shade(base, 0.85 + 0.35 * t), {
          from: 1.05 - 0.45 * t ** 4,
          to: 1.95 - 0.6 * t ** 4,
          narrow: 0.75,
          widest: 0.26,
          tip: 1.05,
          back: 0.1,
          tooth: 0.24,
          fold: 0.16,
          cup: 0.05,
          rows: 9,
          cols: 4,
          minRows: 5,
          fine: k === 0,
        })
        if (k < 4 || k > pairs - 2) continue
        // Thin catkin strings arch out from the axils and hang in the gaps.
        for (const w of k % 2 ? [-0.5] : [-0.5, 0.5]) {
          const e = d + 0.6 * w + pi / 5,
            len = 0.085 + 0.04 * rng()
          const cord = (q) =>
            shift(at, polar(e), len * 0.75 * sin(1.5 * q)).addScaledVector(
              up,
              len * (0.3 * q - 1.15 * q * q),
            )
          b.patch(
            9,
            3,
            3,
            (u, q, j) => {
              const y = u * tau
              return [
                shift(cord(q), polar(y), (j % 2 ? 0.0072 : 0.0028) * (1 - 0.6 * q)),
                shade(string, j % 2 ? 1.1 : 0.85),
              ]
            },
            { wrap: true, minRows: 5, minCols: 3, fine: w > 0 && k % 2 === 1 },
          )
        }
      }
    }
  }
}

function arcticWillow(b) {
  const { sweep, bead, base, accent, phase, rng, random, m } = b
  const wood = colour('#7a5a41'),
    young = mix(base, colour('#b7c08a'), 0.35)
  const branch = (path, n, scale) => {
    for (let k = 0; k < n; k++) {
      const t = 0.22 + (0.78 * (k + 0.5)) / n,
        at = path(t),
        d = phase + k * turn + scale * 9
      const end = shift(at, polar(d, 0.35, 0.65), 0.07)
      hair(b, (q) => mix(at, end, q), 0.011, young, { rows: 1, taper: 0.2 })
      sheet(b, end, d, 0.24 * scale * (0.85 + 0.3 * rng()), 0.085 * scale, k % 4 ? base : young, {
        from: 0.6 + 0.4 * rng(),
        to: 1.35 + 0.3 * random(),
        narrow: 0.3,
        widest: 0.55,
        tip: 0.5,
        cup: 0.2,
        fold: 0.08,
        rows: 5,
        cols: 4,
      })
    }
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      reach = 1.15 + 0.55 * rng()
    // Woody stems creep from a common rootstock. Only the tips turn up.
    const path = (t) =>
      polar(
        a + 0.35 * sin(2.4 * t + i),
        0.02 + reach * t,
        0.03 + 0.035 * sin(5 * t + i) ** 2 + 0.34 * t ** 4,
      )
    sweep(path, (t) => 0.036 - 0.026 * t, wood, { rows: 9, cols: 6 })
    branch(path, 9, 1)
    for (let k = 0; k < 2; k++) {
      const root = path(0.36 + 0.28 * k),
        d = a + (k ? -0.9 : 0.95),
        len = 0.42 + 0.15 * rng()
      const side = (t) => shift(root, polar(d), len * t).addScaledVector(up, 0.3 * t * t)
      sweep(side, (t) => 0.018 - 0.01 * t, wood, { rows: 5, cols: 5 })
      branch(side, 6, 0.9)
      if ((i + k) % 2) continue
      // Upright catkins bristle with pale stigmas on a woolly core.
      const foot = side(0.75),
        top = shift(foot, polar(d, 0.04, 0.17), 1),
        rosy = mix(accent, colour('#b06a63'), 0.45)
      hair(b, (t) => mix(foot, top, t), 0.014, young, { rows: 1, taper: 0.1 })
      bead(shift(top, up, 0.15), 0.042, 0.16, rosy, { rows: 6, cols: 7, shape: (z) => 1 - 0.18 * z })
      for (let j = 0; j < 40; j++) {
        const y = (j + 0.5) / 40,
          e = polar(j * turn, 1, 0.45).normalize()
        const at = shift(top, up, 0.02 + 0.27 * y).add(
          polar(j * turn, 0.036 * sqrt(max(0, 1 - (2 * y - 1) ** 4))),
        )
        hair(b, (t) => shift(at, e, 0.042 * t), 0.012, j % 3 ? accent : colour('#ece3b0'), {
          rows: 1,
          taper: 0.4,
          tilt: j,
        })
      }
    }
  }
}

function cotton(b) {
  const { sweep, stem, bead, base, accent, phase, rng, random, m } = b
  const bark = colour('#7b5745'),
    husk = colour('#8a6746'),
    lint = mix(accent, white, 0.6)
  sweep(
    (t) => polar(phase, 0.012 * sin(5 * t), 0.94 * t),
    (t) => 0.017 - 0.012 * t,
    bark,
    { rows: 8, cols: 8 },
  )
  const leaf = (at, d, r) => {
    const end = shift(at, polar(d, 0.6, 0.3), r)
    hair(b, (t) => mix(at, end, t), 0.006, base, { rows: 2, taper: 0.2 })
    fan(b, end, d, r, base, {
      lobes: 5,
      depth: 0.52,
      teeth: 1,
      tooth: 0,
      basal: 0.72,
      tilt: 1.75 + 0.35 * random(),
      droop: 0.3,
      span: 2.5,
      round: 1.3,
    })
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      t = (i + 0.5) / m.count
    const start = polar(phase, 0, 0.16 + 0.74 * t),
      end = polar(a, 0.35 * (1 - 0.55 * t ** 2), start.y + 0.09 + 0.08 * rng())
    const path = (u) => mix(start, end, u).addScaledVector(polar(a + pi / 2), 0.03 * sin(7 * u))
    sweep(path, (u) => 0.0075 - 0.004 * u, bark, { rows: 6, cols: 5 })
    for (let k = 1; k < 5; k++)
      leaf(
        path(k / 4.6),
        a + (k % 2 ? 1.1 : -1.1) + 0.3 * random(),
        (0.105 - 0.02 * t) * (0.85 + 0.3 * rng()),
      )
    leaf(shift(start, up, -0.03), a + 2.4, 0.11)
    // The open husk is a dry star. Four or five locks of lint swell out of it.
    const bolls = i % 3 === 0 ? 2 : 1
    for (let k = 0; k < bolls; k++) {
      const at = k ? shift(path(0.55), polar(a + 1.4, 0.05, 0.06), 1) : end
      if (k) stem(path(0.55), at, 0.005, 0.004, bark)
      const axis = polar(a + k, 0.35, 0.95).normalize(),
        n = 4 + (i % 2)
      for (let j = 0; j < n; j++) {
        const ring = polar((j * tau) / n + i)
        const dir = ring.addScaledVector(axis, -ring.dot(axis)).normalize()
        sheet(b, at, dir, 0.066, 0.021, husk, {
          axis,
          from: 0.8,
          to: 2.1,
          narrow: 0.5,
          widest: 0.35,
          tip: 1,
          cup: 0.3,
          rows: 5,
          cols: 2,
          tile: 0,
        })
        const lock = shift(at, axis, 0.032).addScaledVector(dir, 0.023)
        bead(lock, 0.027, 0.034, lint, {
          axis: axis.clone().addScaledVector(dir, 0.55).normalize(),
          rows: 8,
          cols: 12,
          tile: 2,
          shape: (z, q) => 1 + 0.12 * sin(3 * q + 5 * z + j) + 0.09 * sin(5 * q - 11 * z),
          paint: (t, x, c) => shade(c, 0.9 + 0.1 * t),
        })
      }
    }
  }
}

export const fieldForms = {
  cottonGrass,
  avens,
  crowberry,
  saxifrage,
  dock,
  bindweed,
  clover,
  dandelion,
  thistle,
  nettle,
  arctic: arcticWillow,
  cotton,
}
