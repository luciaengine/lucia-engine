import { up, polar, shift, mix, shade, colour, turn, pi, tau } from './brush.js'
import { sheet, hair, stamens, flower, funnel, fan, mound, cover, speck } from './parts.js'
const { sin, cos, sqrt, max, min, abs, floor } = Math
const white = colour('#ffffff')

function vellozia(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const bark = colour('#7a6a58'),
    violet = mix(accent, colour('#cdb8ff'), 0.25)
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      h = 0.2 + 0.26 * rng(),
      r = 0.16 * sqrt(i / m.count)
    const path = (t) => polar(a, r + 0.13 * t * t * (0.4 + r * 5), h * t)
    // Broken leaf bases ring the stem like overlapping scales.
    const rings = 11
    sweep(path, (t) => 0.026 * (0.92 + 0.3 * ((t * rings) % 1)) * (1 - 0.15 * t), bark, {
      rows: rings * 2,
      cols: 8,
      minRows: rings,
      minCols: 5,
      paint: (t, x, c) =>
        shade(c, 0.62 + 0.5 * ((t * rings) % 1) + 0.12 * cos(5 * x + floor(t * rings) * 2)),
    })
    const top = path(1)
    for (let j = 0; j < 30; j++) {
      const q = j / 30
      sheet(
        b,
        shift(top, up, 0.02 * q),
        a + j * turn,
        (0.4 - 0.1 * q) * (0.85 + 0.25 * rng()),
        m.width * 0.62,
        b.varied(mix(base, colour('#86a046'), 0.25), 0.3),
        {
          from: 1.35 - 1.15 * q,
          to: 2.35 - 1.7 * q,
          narrow: 0.9,
          widest: 0.2,
          tip: 1,
          fold: 0.42,
          cup: 0,
          rows: 7,
          cols: 2,
          flutter: true,
          fine: j % 4 === 1,
        },
      )
    }
    for (let k = 0; k < 1 + (i % 3 === 0); k++) {
      const d = a + 2.1 * k + random(),
        end = shift(top, polar(d, 0.075, 0.3 + 0.05 * k), 1)
      sweep((t) => mix(top, end, t).addScaledVector(polar(d), -0.015 * sin(pi * t)), 0.0055, base, {
        rows: 4,
        cols: 5,
      })
      const axis = polar(d, 0.75, 0.75).normalize()
      flower(
        b,
        end,
        0.15,
        violet,
        [
          [3, 0.7, 1.55, 1, 0.15],
          [3, 0.6, 1.4, 0.95, 0.165],
        ],
        {
          axis,
          tip: 0.95,
          cup: 0.25,
          stalk: 0.13,
          petal: {
            flutter: true,
            narrow: 0.35,
            widest: 0.5,
            rows: 8,
            paint: (t, x, c) => mix(c, white, max(0, 0.45 - t) + 0.15 * (abs(x) < 0.2 ? 1 : 0)),
          },
        },
      )
      stamens(b, end, axis, 18, 0.026, 0.045, colour('#e6a51e'), {
        anther: colour('#f7cf3b'),
        width: 0.0032,
      })
      hair(b, (t) => shift(end, axis, 0.062 * t), 0.005, colour('#e8cf4a'), { rows: 1, taper: 0 })
    }
  }
}

// Flowering spikes packed in pale wool. Dry bracts fold back from it and dark
// blue-green flowers look out between them.
function puya(b) {
  const { sweep, base, accent, phase, rng, random, close, m } = b
  const narrow = m.form === 'hamata'
  const dry = colour('#94765a'),
    wool = mix(accent, colour('#cfc5b2'), narrow ? 0.72 : 0.78),
    teal = narrow ? colour('#28506b') : colour('#2f7391')
  const crown = polar(phase, 0.004, 0.05)
  for (let i = 0; i < m.count; i++) {
    const t = (i + 0.5) / m.count,
      a = phase + turn * i
    const len = (narrow ? 0.29 : 0.38) * (0.84 + 0.2 * rng()),
      from = 1.72 - 1.45 * t + 0.05 * random(),
      old = t < 0.16
    sheet(
      b,
      shift(crown, up, 0.03 * t),
      a,
      len,
      m.width * 0.95,
      old ? dry : mix(base, colour('#7c9a4a'), narrow ? 0.12 : 0.3),
      {
        from: min(from, 1.62),
        to: from + 0.28,
        narrow: 1,
        widest: 0.08,
        tip: 1.05,
        fold: 0.4,
        cup: 0.1,
        tooth: 0.26,
        rows: close ? 22 : 15,
        cols: 4,
        minRows: 7,
        flutter: true,
        paint: (y, x, c) => (abs(x) === 1 ? mix(c, colour('#c9a57a'), 0.45) : c),
      },
    )
  }
  const from = narrow ? 0.4 : 0.48,
    r = narrow ? 0.034 : 0.058
  const axis = (t) => polar(phase, 0.004 + 0.02 * t, 0.05 + 0.95 * t)
  sweep(
    (t) => axis(t * (from + 0.1)),
    (t) => (narrow ? 0.014 : 0.021) - 0.006 * t,
    mix(dry, wool, 0.3),
    { rows: 9, cols: 8 },
  )
  // The stalk below the head carries clasping bracts too.
  for (let i = 0; i < 22; i++) {
    const at = axis(0.1 + ((from - 0.1) * i) / 22),
      a = phase + i * turn
    sheet(b, shift(at, polar(a), 0.012), a, 0.085, 0.011, dry, {
      from: 0.12,
      to: 0.55,
      narrow: 1,
      widest: 0.1,
      tip: 1,
      cup: 0.5,
      rows: 4,
      cols: 2,
      fine: i % 3 === 1,
    })
  }
  const at = (t) => axis(from + (1 - from) * t),
    body = (t) =>
      r *
      (narrow ? 0.92 - 0.35 * t : 0.8 + 0.3 * t) *
      sqrt(max(0, 1 - max(0, (t - (narrow ? 0.72 : 0.84)) / (narrow ? 0.281 : 0.161)) ** 2)) *
      min(1, 0.55 + 4 * t)
  sweep(
    (t) => at(t),
    (t) => body(t) * (1 + 0.07 * sin(60 * t)),
    wool,
    {
      rows: 20,
      cols: 12,
      tile: 2,
      minRows: 9,
      minCols: 7,
      paint: (t, x, c) => shade(c, 0.8 + 0.2 * cos(9 * x + 47 * t) ** 2),
    },
  )
  const n = narrow ? 170 : 165
  for (let i = 0; i < n; i++) {
    const t = 0.02 + (0.95 * (i + 0.5)) / n,
      a = phase + i * turn,
      size = r * (narrow ? 0.9 : 0.62)
    const root = shift(at(t), polar(a), body(t) * 0.9)
    sheet(b, shift(root, up, -0.2 * size), a, size, size * 0.3, mix(dry, wool, 0.35 * rng()), {
      from: 0.6,
      to: 1.9,
      narrow: 0.9,
      widest: 0.2,
      tip: 1,
      cup: 0.35,
      rows: 3,
      cols: 2,
      fine: i % 4 === 3,
    })
    // Loose woolly hairs blur the edge of the spike.
    for (let k = 0; k < 4; k++) {
      const d = polar(a + 0.6 * random(), 1, 0.7 * random()),
        along = polar(a + pi / 2, random(), random())
      hair(
        b,
        (s) => shift(root, d, size * 0.75 * s).addScaledVector(along, size * 0.45 * s * s),
        size * 0.2,
        wool,
        { rows: 1, taper: 0.85, tile: 2, tilt: rng() * pi },
      )
    }
    if (i % 3 === 0 || t > 0.93) continue
    const axisOut = polar(a, 0.92, 0.42).normalize(),
      mouth = shift(root, axisOut, size * 0.12)
    for (let k = 0; k < 3; k++) {
      const ring = polar(a + pi / 2, cos((k * tau) / 3 + i), sin((k * tau) / 3 + i))
      const dir = ring.addScaledVector(axisOut, -ring.dot(axisOut)).normalize()
      sheet(b, mouth, dir, size * 0.72, size * 0.24, teal, {
        axis: axisOut,
        from: 0.12,
        to: 0.95,
        narrow: 0.8,
        widest: 0.5,
        tip: 0.55,
        cup: 0.7,
        tile: 2,
        rows: 3,
        cols: 2,
        light: [0.65, 1.15],
      })
    }
    hair(b, (s) => shift(mouth, axisOut, size * 0.8 * s), size * 0.13, colour('#e08a2c'), {
      rows: 1,
      taper: -0.4,
    })
  }
}

function plantago(b) {
  const { base, accent, phase, rng, random, m } = b
  const surface = mound(b, 1.05, 0.3, mix(base, colour('#3d3a22'), 0.12), {
    rows: 9,
    cols: 30,
    bumps: 0.035,
  })
  const n = Math.round(m.count * 3.1),
    spread = cover(n, 1.05, 0.3)
  for (let i = 0; i < n; i++) {
    const a = phase + i * turn,
      q = spread(i) * 0.99,
      at = surface(a, q)
    const axis = polar(a, 1.1 * q ** 4 + 0.05 * random(), 1).normalize(),
      size = 0.112 * (0.86 + 0.25 * rng())
    const tint = b.varied(mix(base, accent, 0.1 + 0.25 * rng()), 0.35)
    for (let k = 0; k < 17; k++) {
      const s = k / 17,
        ring = polar(i + k * turn),
        lift = 0.12 + 1.5 * s * s
      const dir = ring
        .addScaledVector(axis, -ring.dot(axis))
        .normalize()
        .addScaledVector(axis, lift)
        .normalize()
      const root = shift(at, axis, 0.012 + 0.016 * s)
      hair(
        b,
        (t) => shift(root, dir, size * (1 - 0.45 * s) * t),
        size * 0.25,
        mix(tint, accent, 0.5 * s),
        { rows: 2, taper: 0.8, flutter: true, tile: 1, tilt: 0.25 * random() },
      )
    }
  }
}

// Long rooting runners, notched goat-foot leaves held up on stalks and
// flowers singly along the stem instead of piled on the crown.
function beachGlory(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const lush = mix(base, colour('#8fae3c'), 0.3)
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      reach = 1.35 + 0.65 * rng()
    const path = (t) =>
      polar(a + 0.4 * sin(2.2 * t + i), 0.04 + reach * t, 0.022 + 0.02 * sin(9 * t + i) ** 2)
    sweep(path, (t) => 0.0135 - 0.006 * t, mix(base, colour('#9a5a48'), 0.5), {
      rows: 12,
      cols: 5,
      minRows: 6,
    })
    for (let k = 0; k < 9; k++) {
      const at = path((k + 0.6) / 9.1),
        d = a + (k % 2 ? 1 : -1) * (0.95 + 0.4 * rng())
      const end = shift(at, polar(d, 0.09, 0.13 + 0.13 * rng()), 1)
      hair(
        b,
        (t) => mix(at, end, t).addScaledVector(polar(d), 0.02 * sin(pi * t)),
        0.012,
        mix(base, colour('#a56a50'), 0.4),
        { taper: 0.2 },
      )
      fan(b, end, d, 0.155 * (1 - 0.3 * (k / 9) ** 3) * (0.85 + 0.25 * rng()), b.varied(lush, 0.35), {
        lobes: 2,
        depth: 0.24,
        tooth: 0,
        teeth: 1,
        span: 2.95,
        basal: 0.72,
        round: 0.55,
        tilt: 1.15 + 0.35 * random(),
        droop: -0.12,
        flutter: true,
        pleat: 0.02,
        rows: 3,
        seg: 8,
      })
      if ((k + 2 * i) % 7 !== 3) continue
      const top = shift(at, polar(d + 2.4, 0.06, 0.25 + 0.1 * rng()), 1)
      hair(b, (t) => mix(at, top, t), 0.011, base, { taper: 0.1, tilt: 0.7 })
      const axis = polar(d + 2.1, 0.8, 0.85).normalize()
      for (let s = 0; s < 5; s++)
        sheet(b, top, polar((s * tau) / 5), 0.035, 0.013, base, {
          axis,
          from: 0.75,
          to: 0.25,
          rows: 2,
          cols: 2,
          tip: 0.8,
        })
      funnel(b, top, axis, 0.2, 0.135, mix(accent, white, 0.12), {
        throat: colour('#a02f8c'),
        star: mix(accent, colour('#a8328f'), 0.55),
      })
    }
  }
}

// Trailing red stems with spaced pairs of plump leaves. Starry flowers face
// the sky from the leaf axils.
function purslane(b) {
  const { sweep, bead, base, accent, phase, rng, random, m } = b
  const red = colour('#b4483f')
  const run = (path, n, scale) => {
    for (let k = 0; k < n; k++) {
      const t = (k + 0.9) / n,
        at = path(min(1, t))
      const heading = path(min(1, t + 0.03)).sub(path(max(0, t - 0.03)))
      const a = Math.atan2(heading.z, heading.x)
      for (const s of [-1, 1]) {
        const d = polar(
          a + s * (1.15 - 0.45 * t) + (k % 2 ? 0.25 * s : 0),
          0.8,
          0.45 + 0.5 * rng() + 0.5 * t ** 4,
        ).normalize()
        const len = 0.17 * scale * (0.85 + 0.3 * rng()) * (1 - 0.35 * t ** 5)
        bead(
          shift(at, d, len * 0.52),
          len * 0.135,
          len * 0.52,
          b.varied(mix(base, colour('#8fae4a'), 0.25), 0.4),
          {
            axis: d,
            rows: 6,
            cols: 6,
            tile: 2,
            depth: 0.6,
            shape: (z) => 1 + 0.42 * z,
            paint: (y, x, c) => mix(shade(c, 0.85 + 0.25 * y), red, 0.35 * y ** 7),
          },
        )
      }
      if ((k + 1) % 4 || t > 0.95) continue
      const axis = polar(a + random(), 0.22, 1).normalize(),
        top = shift(at, axis, 0.13)
      hair(b, (y) => mix(at, top, y), 0.012, base, { rows: 1, taper: 0.1 })
      flower(b, top, 0.092, mix(accent, colour('#ffc4dd'), 0.3), [[5, 0.85, 1.45, 1, 0.3]], {
        axis,
        tip: 0.95,
        cup: 0.25,
        stalk: 0.22,
        petal: { rows: 5, cols: 2, narrow: 0.65, widest: 0.4 },
      })
      stamens(b, top, axis, 16, 0.036, 0.034, mix(accent, colour('#8c2f6b'), 0.35), {
        width: 0.0045,
        inner: 0.35,
      })
    }
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      reach = 0.9 + 0.55 * rng()
    const path = (t) =>
      polar(
        a + 0.42 * sin(2.6 * t + i),
        0.03 + reach * t,
        0.022 + 0.022 * sin(8 * t + i) ** 2 + 0.13 * t ** 5,
      )
    sweep(path, (t) => 0.017 - 0.008 * t, red, { rows: 11, cols: 6, minRows: 5 })
    run(path, 9, 1)
    for (let k = 0; k < 2; k++) {
      const root = path(0.3 + 0.27 * k),
        d = a + (k ? -0.8 : 0.85),
        len = 0.38 + 0.15 * rng()
      const side = (t) =>
        shift(root, polar(d), len * t * (1 - 0.15 * t)).addScaledVector(up, 0.2 * t * t)
      sweep(side, (t) => 0.0125 - 0.005 * t, red, { rows: 5, cols: 5 })
      run(side, 4, 0.92)
    }
  }
}

// Small fine-textured domes rest on a ruff of stiff silvery spines.
function seaHolly(b) {
  const { sweep, bead, base, accent, phase, rng, random, m } = b
  const silver = mix(base, colour('#dfe8e4'), 0.5),
    steel = mix(accent, colour('#9fb6da'), 0.3)
  const spiny = (at, d, len, from, c, rows = 11) =>
    sheet(b, at, d, len, len * 0.42, c, {
      from,
      to: from + 0.5,
      narrow: 0.35,
      widest: 0.55,
      tip: 0.75,
      tooth: 0.55,
      bite: 1.6,
      wave: 0.16,
      waves: 3,
      fold: 0.2,
      cup: 0.08,
      rows,
      cols: 4,
      minRows: 5,
      rib: 0.34,
      paint: (t, x, k) => mix(k, silver, 0.55 * abs(x) ** 4),
    })
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      h = 0.66 + 0.14 * rng(),
      r = 0.3 * sqrt((i + 0.3) / m.count)
    // Stems sprawl from the crown, then turn up towards the light.
    const path = (t) => polar(a + 0.3 * sin(3 * t + i), 0.03 + r * sin(1.5 * t), h * t * (0.72 + 0.28 * t))
    sweep(path, (t) => 0.0135 - 0.006 * t, mix(base, steel, 0.12), { rows: 7, cols: 6 })
    for (let j = 0; j < 6; j++) {
      const d = a + j * turn,
        at = path(0.04 + 0.11 * j),
        end = shift(at, polar(d, 0.07, 0.05), 1)
      hair(b, (t) => mix(at, end, t), 0.011, base, { rows: 1, taper: 0.1 })
      spiny(end, d, 0.21 - 0.012 * j, 0.95 + 0.25 * random(), mix(base, silver, 0.35))
    }
    for (let j = 0; j < 4; j++) {
      const d = a + 0.7 + j * turn,
        root = path(j ? 0.6 + 0.11 * j : 1),
        top = shift(root, polar(d, j ? 0.17 : 0.02, j ? 0.1 + 0.13 * rng() : 0.11), 1)
      sweep(
        (t) => mix(root, top, t).addScaledVector(polar(d), 0.02 * sin(pi * t)),
        0.0062,
        mix(base, steel, 0.4),
        { rows: 3, cols: 5 },
      )
      const size = j ? 1.12 : 1.4
      for (let k = 0; k < 6; k++)
        spiny(top, d + (k * tau) / 6, 0.098 * size, 1.15 + 0.2 * random(), mix(silver, steel, 0.3), 7)
      const head = shift(top, up, 0.03 * size)
      bead(head, 0.027 * size, 0.034 * size, shade(steel, 0.75), { rows: 5, cols: 8 })
      for (let k = 0; k < 64; k++) {
        const y = 1 - (1.72 * (k + 0.5)) / 64,
          e = polar(k * turn, sqrt(1 - y * y), y)
        const from = shift(head, polar(k * turn, 0.026 * sqrt(1 - y * y), 0.033 * y), size)
        hair(
          b,
          (t) => shift(from, e, 0.0145 * size * t),
          0.0085 * size,
          mix(steel, white, 0.35 * rng()),
          { rows: 1, taper: 0.7, tile: 2, tilt: k },
        )
      }
    }
  }
}

// Soft oval leaves in pairs. The pink splashes come from noise fixed to each
// blade, so no two match and none reaches the green veins.
function polkaDot(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const pink = mix(accent, colour('#ffc2d6'), 0.35)
  const blade = (at, d, len, from, young) => {
    const s1 = rng() * 20,
      s2 = rng() * 20
    sheet(b, at, d, len, len * 0.33, mix(base, colour('#4f8a45'), 0.35), {
      from,
      to: from + 0.75,
      narrow: 0.4,
      widest: 0.42,
      tip: 0.8,
      cup: 0.1,
      fold: 0.12,
      rows: 15,
      cols: 10,
      minRows: 9,
      minCols: 8,
      rib: 0,
      light: [0.92, 1.05],
      flutter: true,
      paint: (t, x, c) => {
        // Three crossed waves give round freckles; the slow ones vary their size.
        const p = 33 * (t + 0.03 * sin(9 * x + s2)),
          w = 10 * (x + 0.08 * sin(11 * t + s1))
        const spot =
          sin(p + s1) + sin(w - p / 2 + s2) + sin(-w - p / 2 + s1 + s2) + 0.7 * sin(7 * t + 3 * x + s2)
        const vein = abs(x) < 0.1 || abs(sin(16 * t - 5.5 * abs(x))) < 0.17
        return mix(c, pink, vein ? 0.05 : spot > (young ? -0.1 : 0.25) ? 0.92 : 0.1)
      },
    })
  }
  const stems = m.count + 3
  for (let i = 0; i < stems; i++) {
    const a = phase + i * turn,
      q = sqrt(i / stems),
      h = 0.92 - 0.38 * q * q - 0.1 * rng()
    const path = (t) => polar(a, 0.04 + 0.34 * q * t ** 1.3, h * t)
    sweep(path, (t) => 0.0125 - 0.006 * t, mix(base, colour('#8d5a63'), 0.35), { rows: 6, cols: 5 })
    for (let j = 0; j < 6; j++) {
      const t = 0.24 + 0.15 * j,
        at = path(min(1, t))
      for (const s of [0, pi]) {
        const d = a + s + (j * pi) / 2 + 0.25 * random(),
          end = shift(at, polar(d, 0.035, 0.022), 1)
        hair(b, (y) => mix(at, end, y), 0.007, base, { rows: 1, taper: 0.1 })
        blade(
          end,
          d,
          (j === 5 ? 0.13 : 0.19) * (0.85 + 0.25 * rng()),
          j === 5 ? 0.55 : 0.95 + 0.25 * random(),
          j > 3,
        )
      }
    }
  }
}

function sugarcane(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const straw = mix(accent, colour('#b59a66'), 0.5),
    wax = colour('#a58d8a')
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn,
      h = i ? 0.56 + 0.16 * rng() : 0.72,
      r = 0.17 * sqrt(i / m.count)
    const path = (t) => polar(a, r + 0.12 * (0.3 + r * 4) * t * t, h * t)
    const n = 11,
      tint = mix(mix(base, wax, 0.45 + 0.3 * rng()), colour('#7b4a52'), 0.2 * rng())
    // Each joint is a dark ring under a pale waxy band.
    sweep(path, (t) => m.width * (1 - 0.35 * t) * (1 + 0.12 * abs(cos(pi * t * n)) ** 14), tint, {
      rows: n * 4,
      cols: 8,
      minRows: n,
      minCols: 5,
      tile: 1,
      paint: (t, x, c) => {
        const s = (t * n) % 1
        return s < 0.12 || s > 0.97 ? shade(c, 0.6) : mix(c, colour('#ddd6c8'), s > 0.72 ? 0.5 : 0.08)
      },
    })
    for (let k = 0; k < 15; k++) {
      const t = 0.5 + (0.5 * k) / 14,
        d = a + k * pi + 0.5 * random(),
        dead = k < 3
      const len = (dead ? 0.3 : 0.42 + 0.1 * rng()) * (k > 12 ? 0.8 : 1)
      const lift = dead ? 1.2 : 0.72 - 0.55 * (k / 14)
      sheet(
        b,
        path(t),
        d,
        len,
        0.0155,
        dead ? straw : b.varied(mix(base, colour('#4f8a35'), 0.45), 0.35),
        {
          from: lift,
          to: dead ? 3 : lift + 1.15 + 0.75 * rng(),
          narrow: 0.75,
          widest: 0.3,
          tip: 1.1,
          fold: 0.32,
          cup: 0,
          curve: 0.12 * random(),
          twist: 0.7 * random(),
          rows: 10,
          cols: 4,
          minRows: 6,
          rib: 0.5,
        },
      )
    }
  }
}

// Arum with a banana-like false stem of clasping green sheaths, long stalks
// and great upright arrowheads.
function typhonodorum(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  const sheath = mix(base, colour('#a8b96a'), 0.5),
    dry = colour('#8f7350'),
    rib = mix(accent, colour('#dfe6a8'), 0.4)
  const trunk = (t) => polar(phase, 0.012 * sin(3 * t), 0.34 * t)
  sweep(trunk, (t) => 0.074 - 0.03 * t + 0.012 * (1 - t) ** 6, sheath, {
    rows: 12,
    cols: 14,
    minRows: 5,
    minCols: 8,
    tile: 1,
    // Slanting sheath edges wind up the stem. Dead ones brown the base.
    sculpt: (pt, c, t, a) =>
      c.clone().add(
        pt
          .clone()
          .sub(c)
          .multiplyScalar(1 + 0.12 * max(0, sin(a + 14 * t)) ** 5),
      ),
    paint: (t, x, c) => shade(mix(c, dry, max(0, 0.85 - 3.4 * t)), 0.86 + 0.16 * sin(x + 14 * t)),
  })
  for (let k = 0; k < 7; k++) {
    const a = phase + k * turn
    sheet(b, polar(a, 0.055, 0.05 + 0.02 * k), a, 0.15, 0.03, dry, {
      from: 0.5,
      to: 2.7,
      narrow: 1,
      widest: 0.2,
      tip: 0.9,
      wave: 0.15,
      cup: 0.4,
      rows: 6,
      cols: 4,
    })
  }
  for (let i = 0; i < m.count; i++) {
    const q = (i + 0.5) / m.count,
      a = phase + i * turn
    const root = trunk(0.62 + 0.36 * q).add(polar(a, 0.02)),
      len = 0.2 + 0.1 * q + 0.04 * rng(),
      open = 1.05 - 0.92 * q
    const path = (t) =>
      shift(root, polar(a), len * sin(open) * t * (0.55 + 0.6 * t)).addScaledVector(
        up,
        len * cos(open * 0.75) * t,
      )
    sweep(path, (t) => 0.021 - 0.011 * t, sheath, { rows: 7, cols: 7, tile: 1 })
    sheet(
      b,
      path(1),
      a + 0.15 * random(),
      0.36 + 0.06 * rng(),
      0.155,
      b.varied(mix(base, colour('#5f9a3a'), 0.35), 0.3),
      {
        from: open + 0.02,
        to: open + 0.55 + 0.35 * (1 - q),
        narrow: 0.97,
        widest: 0.14,
        tip: 0.95,
        back: 0.5,
        corner: 1.1,
        cup: 0.1,
        fold: 0.16,
        wave: 0.045,
        waves: 5,
        rows: 14,
        cols: 10,
        minRows: 8,
        minCols: 8,
        flutter: true,
        rib: 0.1,
        paint: (t, x, c) =>
          abs(x) < 0.09 ? mix(c, rib, 0.75) : shade(c, 1 + 0.07 * cos(40 * t - 14 * abs(x))),
      },
    )
  }
  // One white spathe wraps its spadix among the inner stalks.
  const d = phase + 1.2,
    foot = trunk(0.95),
    top = shift(foot, polar(d, 0.09, 0.13), 1)
  sweep((t) => mix(foot, top, t), 0.013, sheath, { rows: 4, cols: 6 })
  sweep(
    (t) => shift(top, up, 0.17 * t),
    (t) => 0.009 * (1 - 0.7 * t * t),
    colour('#e9cf8e'),
    { rows: 5, cols: 6, tile: 2 },
  )
  sheet(b, shift(top, polar(d + pi), 0.012), d + pi, 0.25, 0.05, colour('#fbf8ea'), {
    from: 0.3,
    to: -0.25,
    narrow: 0.7,
    widest: 0.35,
    tip: 0.95,
    cup: 0.75,
    tile: 2,
    rows: 10,
    cols: 6,
    flutter: true,
    light: [0.9, 1.04],
  })
}

// Leafless stems branch into flat arching sprays. Papery funnels line the upper
// side of every twig above a rosette of long spoon-shaped leaves.
function limonium(b) {
  const { sweep, base, accent, phase, rng, random, m } = b
  for (let i = 0; i < 22; i++) {
    const a = phase + i * turn,
      q = (i + 0.5) / 22
    sheet(b, polar(a, 0.02, 0.01), a, 0.42 - 0.12 * q, 0.056, b.varied(base, 0.3), {
      from: 0.35 + 0.6 * (1 - q),
      to: 1.5 + 0.25 * random(),
      narrow: 0.12,
      widest: 0.68,
      tip: 0.6,
      cup: 0.12,
      fold: 0.14,
      wave: 0.06,
      rows: 8,
      cols: 4,
      rib: 0.3,
    })
  }
  const green = mix(base, colour('#8a8a5a'), 0.3),
    bract = mix(base, colour('#a8596a'), 0.6)
  for (let i = 0; i < m.count; i++) {
    const a = phase + 0.6 + i * turn,
      h = 0.78 + 0.22 * rng(),
      r = 0.36 * sqrt((i + 0.2) / m.count)
    const path = (t) => polar(a + 0.12 * sin(5 * t + i), 0.02 + r * t ** 1.3, h * t)
    sweep(path, (t) => 0.0085 * (1 - 0.65 * t), green, { rows: 8, cols: 5, minRows: 4 })
    for (let j = 0; j < 8; j++) {
      const t = 0.42 + 0.083 * j,
        root = path(t),
        d = a + j * turn,
        reach = 0.27 * (1.2 - 0.75 * t)
      const arm = (s) => shift(root, polar(d), reach * s).addScaledVector(up, 0.17 * s * (1 - 0.35 * s))
      hair(b, arm, 0.007, green, { rows: 3, taper: 0.4 })
      for (let k = 0; k < 4; k++) {
        const from = arm(k ? 0.35 + 0.2 * k : 0.98),
          e = d + (k ? (k % 2 ? 0.75 : -0.75) : 0) + 0.2 * random(),
          len = 0.1 + 0.035 * rng()
        const twig = (s) => shift(from, polar(e), len * s).addScaledVector(up, len * (0.75 * s - 0.4 * s * s))
        hair(b, twig, 0.0045, green, { rows: 3, taper: 0.3 })
        for (let n = 0; n < 8; n++) {
          const side = n % 2 ? 1 : -1,
            at = twig(0.12 + 0.125 * n),
            axis = polar(e + side * 0.9, 0.55, 1).normalize(),
            mouth = shift(at, axis, 0.015)
          hair(b, (s) => mix(at, mouth, s * 1.05), 0.008, bract, { rows: 1, taper: -0.4, tile: 2 })
          speck(b, mouth, axis, 0.0115 + 0.003 * rng(), b.varied(mix(accent, white, 0.28 * rng()), 0.4), {
            angle: n,
            heart: mix(accent, white, 0.55),
          })
        }
      }
    }
  }
}

export const wildForms = {
  limonium,
  vellozia,
  hercules: puya,
  hamata: puya,
  rigidaMat: plantago,
  pesCaprae: beachGlory,
  purslane,
  eryngium: seaHolly,
  hypoestes: polkaDot,
  cane: sugarcane,
  typhonodorum,
}
