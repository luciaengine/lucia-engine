import { turn, pi, origin, up, polar, mix, shift, colour, shade } from './brush.js'
import { pulp, lamina, corolla, trumpet, petiole } from './organs.js'
const { sin, cos, abs, max, min, sqrt } = Math

// Pendant bells are hollow at the mouth. The rim is scalloped into the
// separate petal tips, visible when looking up past the leaf rosette.
function bell(b, at, a, size, c, tilt, flare) {
  const direction = polar(a, cos(tilt), sin(tilt))
  b.sweep(
    (t) => shift(at, direction, t * size).addScaledVector(up, 0.27 * size * sin(pi * t)),
    (t) => size * (0.074 + 0.076 * sin(pi * t) + flare * t ** 5),
    c,
    {
      rows: 7,
      cols: 10,
      tile: 2,
      minRows: 4,
      minCols: 6,
      sculpt: (pt, o, t, x) => shift(pt, direction, size * 0.093 * sin(5 * x) * t ** 5),
      paint: (t, x, color) => shade(color, 0.78 + 0.44 * t + 0.065 * cos(5 * x)),
    },
  )
}
function aloe(b) {
  const { m, base, accent, phase, random, sweep, stem, blade } = b
  const tree = m.form === 'vaombe',
    branch = m.form === 'divaricata',
    head = m.form === 'capitata'
  const bristles = m.form === 'haworthioides',
    single = m.form === 'macroclada',
    snow = m.form === 'rauhii'
  const white = m.form === 'albiflora',
    narrow = white || m.form === 'bellatula'
  const heads = branch ? 3 : bristles ? 5 : 1
  const cream = colour('#e0dcb9'),
    bark = colour('#866342')
  for (let k = 0; k < heads; k++) {
    const at = polar(
      phase + k * turn,
      bristles && k ? 0.37 : branch ? 0.179 * k : 0.01,
      tree ? 0.638 : branch ? 0.59 - 0.089 * k : narrow ? 0.02 : 0.052,
    )
    if (tree || branch) {
      sweep(
        (t) => mix(origin, at, t),
        (t) => (tree ? 0.061 : 0.042) * (1 + 0.17 * cos(53 * t) - 0.26 * t),
        bark,
        { rows: 36, minRows: 9, minCols: 6 },
      )
    } else stem(origin, at, narrow ? 0.03 : 0.067, narrow ? 0.024 : 0.049, base)
    const count = bristles ? Math.ceil(m.count * 0.58) : m.count
    for (let j = 0; j < count; j++) {
      const a = j * turn + phase + k * 2.41,
        q = (j + 0.4) / count
      const angle =
        (tree ? -1.32 : branch ? -0.865 : narrow ? -0.41 : -0.185) +
        q * (tree ? 2.88 : branch ? 2.33 : 1.59)
      const length = m.width * (1 - 0.38 * q ** 3 + 0.088 * random()) * (bristles && k ? 0.66 : 1)
      const width = length * (narrow ? 0.041 : snow ? 0.226 : tree ? 0.096 : 0.14)
      const offset = shift(at, up, -(1 - q) * (tree ? 0.151 : 0.045))
      const arch = length * (tree ? 0.213 : narrow ? 0.226 : 0.073) * (1 - q)
      const mid = (t) =>
        shift(
          offset,
          polar(a, length * t * cos(angle), length * t * sin(angle) + 4 * t * (1 - t) * arch),
          1,
        )
      const edge = (t, x) => 1 + (abs(x) > 0.85 ? 0.059 * cos(22 * pi * t) : 0)
      const c = tree && q < 0.19 ? bark : base
      blade(offset, a, length, 0, width, c, {
        mid,
        edge,
        rows: bristles ? 10 : 22,
        cols: bristles ? 4 : 8,
        minRows: 6,
        minCols: 4,
        power: 0.646,
        flare: -1.05,
        fold: 0.47,
        twist: 0.21 * random(),
        paint: (t, x, col) => {
          if (abs(x) > 0.93) return col.lerp(single || branch ? bark : cream, 0.65)
          if (
            (snow || narrow || bristles) &&
            sin(t * 49 + x * 13.7) * cos(x * 36 + t * 71) > (snow ? 0.24 : 0.67)
          )
            return col.lerp(cream, snow ? 0.87 : 0.67)
          return single ? col.lerp(bark, t ** 3 * (1 - q)) : col
        },
      })
      if (q > 0.87 || narrow) continue
      for (let side of [-1, 1]) {
        const dir = polar(a + (side * pi) / 2)
        for (let j = 2; j < 11; j++) {
          const t = j / 11,
            w = width * (0.012 + sin(pi * t) ** 0.646 * (1 - 1.05 * (t - 0.5)))
          const root = shift(mid(t), dir, 0.971 * w).addScaledVector(up, 0.43 * w)
          stem(
            root,
            shift(root, dir, length * (bristles ? 0.088 : 0.023)).addScaledVector(
              up,
              length * (bristles ? 0.112 : 0.017),
            ),
            length * 0.009,
            0.0002,
            bristles ? cream : bark,
            { cols: 3, fine: true },
          )
        }
      }
    }
    if (bristles) continue
    const top = shift(at, up, tree ? 0.188 : branch ? 0.17 : 0.425)
    stem(at, top, narrow ? 0.007 : 0.017, narrow ? 0.0055 : 0.012, narrow ? mix(base, accent, 0.22) : base)
    const number = tree ? 8 : branch ? 5 : head ? 3 : 1
    for (let i = 0; i < number; i++) {
      const a = phase + turn * i,
        span = (i === 0 ? 0.043 : 0.246) * (1 + random() * 0.126)
      const end = shift(
        top,
        polar(a, span, tree || branch ? 0.226 - 0.018 * i : 0.414 + 0.065 * random()),
        1,
      )
      const path = (t) => mix(top, end, t).addScaledVector(polar(a), span * 0.23 * sin(pi * t))
      sweep(path, (t) => (narrow ? 0.0055 - 0.003 * t : 0.012 - 0.006 * t), narrow ? mix(base, accent, 0.3) : base, { rows: 7, cols: 5 })
      const density = head ? 36 : single ? 62 : tree ? 27 : narrow ? 22 : 19
      for (let j = 0; j < density; j++) {
        const q = j / density
        const start = path(1 - (1 - q) * (head ? 0.186 : single ? 0.966 : 0.648))
        const tint = head ? colour('#ffcd32').lerp(accent, q) : accent
        if (narrow) {
          // Small nodding bells on hair-thin stalks. The youngest buds stay shut.
          const tilt = -1.05 + 1.9 * q ** 1.5,
            dir = polar(a + turn * j, cos(tilt), sin(tilt)),
            out = shift(start, polar(a + turn * j, 1, 0.1), 0.022 * (1 - 0.5 * q))
          stem(start, out, 0.0016, 0.0013, tint, { cols: 3 })
          trumpet(b, out, dir, 0.05 * (1 - 0.45 * q), 0.0095 * (1 - 0.4 * q), tint, { flare: q > 0.6 ? 0.6 : white ? 2.5 : 1.7, lobes: 6, cut: q > 0.6 ? 0 : 0.7, tip: colour(white ? '#ffffff' : '#ffc9b5'), cols: 9, rows: 5 })
          if (white && q < 0.6)
            for (let s = 0; s < 3; s++)
              blade(shift(out, dir, 0.03), shift(dir, polar(s * 2.1 + j), 0.3).normalize(), 0.034, 0, 0.0035, colour('#f0a623'), { rows: 2, cols: 1, minRows: 1, minCols: 1, arch: 0 })
          continue
        }
        bell(
          b,
          start,
          a + turn * j,
          tree || branch ? 0.043 : single ? 0.064 : head ? 0.073 : 0.084,
          tint,
          single ? 0.37 + q * 0.86 : head ? -1.25 + q * 1.41 : -1.07 + q ** 3 * 1.7,
          white ? 0.236 : narrow ? 0.165 : 0.081,
        )
      }
    }
  }
}

// Kalanchoes with thick, felted or glossy leaves in crossed pairs.
function fleshyKalanchoe(b) {
  const { m, base, accent, random, rng, phase, stem, sweep, close } = b
  const f = m.form
  const scars = (t, a, c) => shade(c, 0.94 + 0.1 * cos(46 * t) + 0.07 * cos(3 * a + 9 * t))
  if (f === 'beharensis') {
    const bark = colour('#8c7a63')
    const trunk = (t) => polar(phase, 0.05 * sin(2.6 * t), 0.34 * t)
    sweep(trunk, (t) => 0.034 * (1 - 0.2 * t) * (1 + 0.4 * (1 - t) ** 5), bark, { rows: 12, cols: 10, tile: 3, paint: scars })
    for (let k = 0; k < 4; k++) {
      const a = phase + k * turn,
        from = trunk(k ? 0.62 + 0.1 * k : 1),
        reach = k ? 0.27 + 0.05 * random() : 0.05,
        top = polar(a, reach, k ? 0.72 - 0.06 * k : 0.86)
      const path = (t) => mix(from, top, t).addScaledVector(polar(a), 0.06 * sin(pi * t))
      sweep(path, (t) => 0.026 - 0.009 * t, bark, {
        rows: 14,
        cols: 8,
        tile: 3,
        paint: scars,
        // Old leaf bases leave blunt knobs in opposite pairs.
        sculpt: (pt, o, t, x) => mix(o, pt, 1 + 0.35 * max(0, cos(2 * x)) ** 6 * max(0, cos(38 * t)) ** 2),
      })
      const axis = path(1).sub(path(0.8)).normalize()
      for (let j = 0; j < 7; j++)
        for (const s of [0, pi]) {
          const q = j / 6,
            az = a + s + (j * pi) / 2 + 0.22 * random()
          const at = path(0.6 + 0.4 * q)
          const size = m.width * (0.68 - 0.34 * q ** 2) * (0.92 + 0.16 * rng())
          const out = polar(az, 1, -0.12 + 1.5 * q ** 1.6).normalize()
          const joint = shift(at, out, size * 0.72 * (1 - 0.45 * q)).addScaledVector(axis, size * 0.1)
          petiole(b, at, joint, 0.0105 * (1 - 0.4 * q), mix(base, colour('#a9b48c'), 0.6), { rows: 4, cols: 5, bow: 0.1 })
          const young = colour('#b9a877'),
            lobes = (t, s) => {
              // A blunt triangle with two basal ears and shallow marginal lobes.
              const u = max(0, (t - 0.2) / 0.8),
                w = t < 0.2 ? 0.06 + (t / 0.2) * 0.5 : 0.56 * max(0, 1 - u ** 1.2) ** 0.62
              const y = t < 0.2 ? -0.36 * (t / 0.2) ** 1.4 : -0.36 + 1.36 * u ** 0.95
              return [y, max(0.01, w * (1 + (t > 0.2 ? 0.11 * cos(8 * pi * u) * (1 - 0.6 * u) : 0)))]
            }
          lamina(b, joint, polar(az, 1, -0.5 + 1.75 * q).normalize(), size, shade(mix(base, colour('#a9ba92'), 0.65), 1.1).lerp(young, 0.4 * clamp(q * 1.6 - 0.9)), {
            outline: lobes,
            rows: close ? 34 : 21,
            cols: close ? 12 : 8,
            droop: 0.1,
            fold: 0.42,
            wave: 0.1,
            waves: 3,
            quilt: 0,
            tile: 3,
            flutter: false,
            axisRow: (t) => max(0, (t - 0.14) / 0.86),
            paint: (t, x, c) => (abs(x) > 0.95 ? mix(c, colour('#e3e6cf'), 0.6) : abs(x) < 0.03 ? shade(c, 1.1) : c),
          })
        }
    }
    return
  }
  const panda = f === 'tomentosa',
    copper = f === 'orgyalis',
    katy = f === 'blossfeldiana'
  if (f === 'synsepala') {
    const rim = colour('#8e2a24')
    const plant = (at, s, n) => {
      // A short stem carries the rosette and its lowest leaves lie on the soil.
      stem(at, shift(at, up, 0.07 * s), 0.05 * s, 0.035 * s, mix(base, accent, 0.45), { rows: 1, cols: 7 })
      for (let j = 0; j < n; j++) {
        const q = j / n,
          az = phase + j * turn
        pulp(b, shift(at, up, 0.035 * s), polar(az, 1, -0.02 + 1.15 * q ** 1.25).normalize(), m.width * s * (1 - 0.45 * q) * (0.92 + 0.15 * rng()), m.width * s * 0.33 * (1 - 0.35 * q), m.width * s * 0.035, mix(base, accent, 0.12 + 0.1 * rng()), {
          keel: 0.4,
          bend: 0.16 * q - 0.05,
          neck: 0.3,
          rows: 18,
          cols: 12,
          paint: (y, x, c) => (abs(x) > 0.93 ? rim : abs(x) > 0.8 ? mix(c, rim, 0.4) : c),
          shape: (y) => (0.34 + 0.72 * y ** 1.1) * sqrt(max(0, 1 - y ** 5)) * (1 + 0.075 * cos(38 * y)),
        })
      }
    }
    plant(origin, 1, 9)
    for (let k = 0; k < 4; k++) {
      // Thin runners arch out of the rosette and set a plantlet on the soil.
      const a = phase + 0.5 + k * 1.67,
        reach = 0.62 + 0.2 * rng(),
        side = polar(a + pi / 2)
      const path = (t) => polar(a, reach * t, 0.05 + 0.62 * t * (1 - t) - 0.035 * t).addScaledVector(side, 0.08 * sin(pi * t) * (k % 2 ? 1 : -1))
      sweep(path, (t) => 0.0065 - 0.002 * t, mix(base, accent, 0.45), { rows: 12, cols: 5, minRows: 5 })
      plant(path(1).setY(0), 0.3, 5)
    }
    return
  }
  const stems = panda ? 6 : copper ? 5 : 7
  for (let k = 0; k < stems; k++) {
    const a = phase + k * turn,
      u = sqrt(k / stems)
    const h = (panda ? 0.56 : copper ? 0.86 : 0.24) * (1 - (copper ? 0.42 : 0.38) * u * u + 0.06 * random())
    const foot = polar(a, u * (katy ? 0.16 : 0.07)),
      top = polar(a, u * (panda ? 0.33 : copper ? 0.36 : 0.26), h)
    const path = (t) => shift(mix(foot, top, t), polar(a), 0.05 * u * sin(pi * t))
    const wood = panda ? colour('#a39b82') : copper ? colour('#a9774f') : mix(base, colour('#8b9a5a'), 0.4)
    sweep(path, (t) => (panda ? 0.015 : copper ? 0.015 : 0.013) * (1.1 - 0.4 * t), wood, { rows: 10, cols: 7, tile: 3, paint: scars })
    const pairs = panda ? 8 : copper ? 7 : 5
    for (let j = 0; j < pairs; j++)
      for (const s of [0, pi]) {
        const q = (j + 0.5) / pairs,
          az = a + s + j * (pi / 2) + (panda ? j * 0.35 : 0) + 0.15 * random()
        const at = path(panda ? 0.36 + 0.64 * q : copper ? 0.28 + 0.72 * q : 0.2 + 0.8 * q)
        const size = m.width * (panda ? 0.82 : copper ? 0.86 : 0.78) * (1 - (panda ? 0.5 : 0.5) * q ** 2.4) * (0.92 + 0.15 * rng())
        const dir = polar(az, 1, panda ? 0.32 + 1.6 * q ** 1.5 : copper ? 0.12 + 1.7 * q ** 2 : 0.1 + 0.7 * q).normalize()
        const tint = copper ? mix(mix(base, colour('#a8a58d'), 0.4), accent, clamp(q * 1.35 - 0.1)) : base
        pulp(b, at, dir, size, size * (panda ? 0.3 : copper ? 0.3 : 0.36), size * (panda ? 0.1 : 0.065), tint, {
          keel: panda ? 0.35 : copper ? 0.55 : 0.2,
          bend: copper ? -0.12 : katy ? -0.25 : 0.1,
          neck: copper ? 0.13 : katy ? 0.16 : 0.24,
          rows: panda ? 10 : katy ? 10 : 8,
          cols: panda ? 8 : 8,
          shape: (y) =>
            panda
              ? (0.3 + 0.76 * y ** 0.9) * sqrt(max(0, 1 - y ** 5))
              : copper
                ? 1.2 * y ** 0.8 * sqrt(max(0, 1 - y ** 5))
                : 1.12 * y ** 0.55 * sqrt(max(0, 1 - y ** 4)) * (y > 0.35 ? 1 + 0.09 * cos(28 * y) : 1),
          paint: (y, x, c, z) => {
            // Chocolate spots line the outer margin of a panda leaf.
            if (panda) return abs(x) > 0.9 && y > 0.45 ? mix(c, accent, cos(y * 44) > -0.35 || y > 0.93 ? 0.92 : 0.25) : shade(c, 1.12)
            if (copper) return z < -0.2 ? mix(c, colour('#c9c3b0'), 0.5) : c
            return abs(x) > 0.95 ? mix(c, colour('#8f9b45'), 0.4) : c
          },
        })
      }
    if (!katy || k > 5) continue
    const hub = shift(path(1), polar(a, 0.25 * u, 1), 0.2 + 0.05 * rng())
    stem(path(1), hub, 0.008, 0.006, wood)
    for (let j = 0; j < 30; j++) {
      const r = sqrt((j + 0.5) / 30),
        q = a + j * turn
      const pt = shift(hub, polar(q, 0.13 * r, 0.075 * (1 - r * r) + 0.03), 1),
        axis = polar(q, 0.75 * r, 1).normalize()
      if (j % 2 === 0) stem(hub, pt, 0.0018, 0.0022, mix(base, accent, 0.35), { cols: 3 })
      if (j % 9 === 5) b.bead(pt, 0.007, 0.014, mix(base, accent, 0.7), { axis, rows: 3, cols: 5 })
      else corolla(b, pt, 0.036, accent, { axis, petals: 4, cup: 0.18, width: 0.44, round: 2.6, rows: 3, cols: 2, spin: q, throat: mix(accent, colour('#ffb347'), 0.35) })
    }
  }
}
const clamp = (x) => min(1, max(0, x))

function kalanchoe(b) {
  if (['beharensis', 'tomentosa', 'synsepala', 'blossfeldiana', 'orgyalis'].includes(b.m.form)) return fleshyKalanchoe(b)
  const { m, base, accent, random, phase, stem, blade } = b
  const mother = m.form === 'daigremontiana',
    tubes = m.form === 'delagoensis'
  const scallops = m.form === 'fedtschenkoi'
  const clusters = scallops ? 6 : 1
  for (let k = 0; k < clusters; k++) {
    const a = phase + k * turn
    const root = origin
    const h =
      0.594 *
      (1 - (0.477 * k) / clusters + 0.086 * random())
    const spread = (k / clusters) ** 0.66 * 0.329
    const end = shift(root, polar(a, spread, h), 1)
    stem(root, end, 0.018, 0.009, base)
    for (let j = 0; j < m.count; j++) {
      const q = (j + 0.7) / m.count,
        t = 0.082 + 0.918 * q
      const start = mix(root, end, t)
      const n = tubes ? 3 : 2
      for (let i = 0; i < n; i++) {
        const az = a + pi * ((i * 2) / n + j * (tubes ? 1 / 3 : 0.5)) + 0.138 * random()
        const size = m.width * (1 - 0.396 * q ** 3 + 0.071 * random())
        const width = size * (tubes ? 0.053 : mother ? 0.238 : 0.401)
        const rise = size * (0.012 + q * 0.53 + 0.078 * random())
        const arch = size * (mother ? 0.15 : tubes ? 0.026 : 0.093)
        const side = polar(az + pi / 2)
        const curve = (t) => shift(start, polar(az, t * size, t * rise + 4 * arch * t * (1 - t)), 1)
        const tooth = (t) =>
          (scallops ? 0.089 : mother ? 0.067 : 0.039) * cos(16 * pi * t)
        const flare = mother ? -0.714 : tubes ? 0 : 0.871
        blade(start, az, size, rise, width, base, {
          rows: 24,
          cols: 8,
          minRows: 8,
          minCols: 6,
          mid: curve,
          edge: (t) => 1 + tooth(t),
          fold: mother ? 0.514 : 0.243,
          power: tubes ? 0.147 : 0.57,
          flare,
          ripple: 0.041,
          paint: (t, x, col) => {
            if (tubes && cos(23 * t - 4 * x) * sin(35 * t + 11 * x) > 0.35) return shade(col, 0.28)
            if (scallops && abs(x) > 0.91) return col.lerp(accent, 0.86)
            return col
          },
        })
        if (mother || tubes) {
          for (let s of [-1, 1]) {
            for (let r = tubes ? 14 : 3; r < 16; r++) {
              const t = r / 16
              const w =
                width *
                (0.012 + sin(pi * t) ** (tubes ? 0.147 : 0.57) * (1 + flare * (t - 0.5))) *
                (1 + tooth(t))
              const pt = shift(curve(t), side, s * w).addScaledVector(up, w * (mother ? 0.514 : 0.243))
              for (let z = 0; z < 3; z++)
                blade(pt, az + z * turn, size * 0.046, size * 0.066, size * 0.027, z ? base : accent, {
                  rows: 3,
                  cols: 2,
                  minRows: 2,
                  flare: 0.9,
                })
            }
          }
        }
      }
    }
    if (!scallops) continue
    const centre = shift(end, polar(a, 0.076, 0.244), 1)
    stem(end, centre, 0.013, 0.008, base)
    for (let j = 0; j < 11; j++) {
      const angle = a + turn * j,
        r = 0.033 * Math.sqrt(j)
      const pt = shift(centre, polar(angle, r, 0.092 - 0.5 * r), 1)
      stem(centre, pt, 0.005, 0.008, base)
      bell(b, pt, angle, 0.078, accent, -1.12, 0.227)
    }
  }
}
export const outcropForms = {
  vaombe: aloe,
  macroclada: aloe,
  capitata: aloe,
  haworthioides: aloe,
  bellatula: aloe,
  rauhii: aloe,
  albiflora: aloe,
  divaricata: aloe,
  beharensis: kalanchoe,
  tomentosa: kalanchoe,
  daigremontiana: kalanchoe,
  delagoensis: kalanchoe,
  fedtschenkoi: kalanchoe,
  blossfeldiana: kalanchoe,
  synsepala: kalanchoe,
  orgyalis: kalanchoe,
}
