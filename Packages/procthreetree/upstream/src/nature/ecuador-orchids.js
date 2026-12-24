import { polar, pi, turn, shift, mix, colour, clamp } from './brush.js'
import { orchidFlower } from './orchid.js'
const { sin, cos } = Math
const ivory = colour('#fffbe8'),
  gold = colour('#f7bb28'),
  maroon = colour('#692033')

// Orchids that share the common flower plan of orchid.js.
const plans = {
  maxima: { sepal: [1, 0.17, 0.3, 2.35], petal: [0.98, 0.31, 1, 1.22], lip: 'trumpet', lipLength: 1.05, lipSize: 0.78, ruffle: 0.04, curl: 0.05 },
  sobralia: { sepal: [1, 0.2, 0.4, 2.35], petal: [0.96, 0.32, 1, 1.2], lip: 'trumpet', lipLength: 1.15, ruffle: 0.05, curl: 0.1 },
  vexillaria: { sepal: [0.62, 0.17, 0.6, 2.05], petal: [0.62, 0.23, 1, 0.95], lip: 'skirt', lipLength: 1.2, lipSpread: 1.02, curl: 0.05 },
  macrophylla: { sepal: [1.12, 0.3, 0.4, 2.1], petal: [0.66, 0.25, 0.7, 0.72], lip: 'tongue', lipLength: 0.52, lipSpread: 0.5, lipWave: 0.03, curl: 0.12 },
  medusae: { sepal: [0.95, 0.19, 0.4, 2.35], petal: [0.88, 0.075, 0.3, 1.3], lip: 'fringe', curl: 0.08 },
}
function planned(b, at, a, r) {
  const f = b.m.form,
    { accent } = b
  const look = {
    maxima: { tint: accent, lipTint: mix(accent, ivory, 0.55), throat: gold, edge: mix(accent, ivory, 0.7), tube: mix(accent, colour('#8c1070'), 0.55), lipVein: colour('#b30d7c') },
    sobralia: { tint: mix(accent, ivory, 0.45), lipTint: colour('#c02a86'), throat: gold, edge: colour('#d861a6') },
    vexillaria: {
      tint: accent,
      lipTint: mix(accent, colour('#ffffff'), 0.25),
      // A yellow base with short dark streaks runs into the pale lip.
      lipPaint: (c, t, x) => (t < 0.32 ? mix(sin(x * 26) > 0.35 && t > 0.1 ? maroon : gold, c, clamp((t - 0.16) * 4)) : c),
    },
    macrophylla: { tint: mix(accent, colour('#7d7a3e'), 0.55), petalTint: ivory, lipTint: ivory, throat: mix(ivory, colour('#d9789a'), 0.35) },
    medusae: { tint: mix(accent, colour('#c9808a'), 0.5), lipTint: mix(accent, colour('#5a1024'), 0.6), column: colour('#8c9a4a') },
  }[f]
  orchidFlower(b, at, polar(a, 1, 0.2).normalize(), r, { ...plans[f], ...look })
}

// Each axis faces out from its spray. The lip occupies the lower sector
// of the flower, independently of the pitch of its supporting stalk.
function orchid(b, at, a, r) {
  const { blade, stem, bead, m, accent, close } = b
  if (plans[m.form]) return planned(b, at, a, r)
  const f = m.form,
    spider = f === 'caudata' || f === 'arcuigera',
    tailed = f === 'vampira'
  const slipper = f === 'besseae' || f === 'longifolium',
    ribbon = f === 'longifolium'
  const hook = f === 'gongora',
    star = f === 'nocturnum'
  const axis = polar(a, 1, tailed ? -0.137 : 0.249).normalize()
  const right = polar(a + pi / 2),
    vertical = right.clone().cross(axis)
  const dir = (t) => shift(vertical.clone().multiplyScalar(cos(t)), right, sin(t))
  for (let j = 0; j < 6; j++) {
    if (slipper && (j === 1 || j === 2 || j === 5)) continue
    if (tailed && j >= 3 && j < 5) continue
    const lip = j === 5,
      petal = j === 3 || j === 4
    const angle = [0, -2.346, 2.346, -1.423, 1.423, pi][j]
    const d = dir(angle)
    const length = lip
      ? spider || tailed
        ? 0.568
        : 1.037
      : tailed
        ? 1.15
        : spider
          ? petal
            ? 1.241
            : j === 0
              ? 1.793
              : 2.19
          : ribbon && petal
            ? 2.478
            : hook
              ? 1.186
              : 1
    const width = lip
      ? star
        ? 0.211
        : spider
          ? 0.313
          : 0.43
      : spider || star
        ? 0.098
        : tailed
          ? 0.672
          : ribbon && petal
            ? 0.087
            : slipper && petal
              ? 0.286
              : hook
                ? 0.153
                : 0.223
    let tint = accent
    if (lip && (spider || tailed || star)) tint = ivory
    const tip = blade(
      at,
      d,
      length * r,
      (lip ? 0.584 : tailed ? 0.459 : hook ? 0.672 : 0.143) * r,
      r * width,
      tint,
      {
        axis,
        arch: r * (lip ? -0.073 : 0.084),
        power: spider ? 0.818 : 0.722,
        flare: lip ? 0.574 : spider ? -1.38 : -0.039,
        fold: tailed ? 0.53 : 0.251,
        twist: ribbon && petal ? 2.21 : spider ? 0.382 : 0.094,
        ripple: 0.019,
        tile: 2,
        rows: close ? 16 : 9,
        cols: tailed ? 24 : close ? 10 : 6,
        minRows: 5,
        minCols: tailed ? 12 : 4,
        paint(t, x, c) {
          if (tailed && !lip)
            return mix(
              c,
              gold,
              0.036 + 0.596 * (1 - t) ** 3 + 0.243 * Math.max(0, cos(x * 25 + t * 5)) ** 5,
            )
          if (spider || hook)
            return mix(
              c,
              maroon,
              (t < 0.57 || lip) && sin(t * 30 + x * 5) * sin(x * 10 - t * 7) > 0.5 ? 0.918 : 0,
            )
          if (ribbon && petal) return mix(c, maroon, 0.672 * t)
          return c
        },
      },
    )
    if (tailed && !lip)
      blade(tip, d, r * 1.13, -0.196 * r, 0.038 * r, maroon, { axis, curve: r * 0.303, arch: 0.034 * r })
  }
  if (slipper || tailed) {
    const pouch = shift(at, vertical, -r * 0.358).addScaledVector(axis, r * 0.314)
    bead(pouch, 0.329 * r, 0.454 * r, slipper ? accent : ivory, {
      axis: vertical,
      depth: 0.783,
      rows: 9,
      paint: (t, a, c) => mix(c, gold, 0.584 * t ** 3),
    })
    bead(
      shift(pouch, axis, 0.225 * r).addScaledVector(vertical, 0.237 * r),
      0.166 * r,
      0.083 * r,
      maroon,
      { axis: vertical },
    )
  }
  if (star) {
    const sectors = 2
    for (let i = 0; i < sectors; i++) {
      const d = dir(i ? -2.39 : 2.39)
      blade(
        shift(at, axis, 0.334 * r).addScaledVector(vertical, -0.54 * r),
        d,
        0.548 * r,
        0.184 * r,
        r * 0.107,
        ivory,
        { axis, rows: 4, cols: 2, curve: 0.093 * r },
      )
    }
  }
  const column = shift(at, axis, 0.312 * r)
  stem(at, column, 0.107 * r, 0.087 * r, ivory)
  bead(column, 0.085 * r, 0.1 * r, mix(ivory, gold, 0.4), { axis, rows: 4, cols: 6 })
}

function spray(b) {
  const { m, phase, rng, random, base, stem, blade, bead, sweep } = b
  const { form: f, count, width } = m
  const cane = f === 'sobralia' || f === 'nocturnum' || f === 'medusae'
  const hanging = f === 'gongora' || f === 'vampira'
  const bulb = ['maxima', 'macrophylla', 'gongora', 'caudata', 'arcuigera'].includes(f)
  const stems = cane ? count : f === 'gongora' ? 2 : 3
  for (let i = 0; i < (cane ? stems : count); i++) {
    const a = phase + i * turn,
      t = (i + 0.5) / count
    const pt = polar(a, 0.078 * rng() * (b.p.mount ? 0.14 : 1))
    if (cane) {
      const h = (0.88 + 0.161 * random()) * (f === 'medusae' ? 0.476 : 1)
      const tip = polar(a, 0.151 + 0.292 * t, h)
      stem(pt, tip, 0.011, 0.008, base)
      for (let j = 0; j < 9; j++) {
        const side = a + 0.947 + j * pi
        blade(
          mix(pt, tip, 0.176 + 0.096 * j),
          side,
          f === 'medusae' ? 0.212 : 0.276,
          0.105,
          width,
          base,
          { flutter: true, ripple: 0.096, fold: 0.346, arch: 0.073, power: 0.714 },
        )
      }
      orchid(b, tip, a, f === 'sobralia' ? 0.11 : f === 'medusae' ? 0.152 : 0.165)
      continue
    }
    if (bulb) {
      const end = polar(a, 0.133, f === 'maxima' ? 0.294 : 0.165)
      bead(mix(pt, end, 0.5), width * 0.6, pt.distanceTo(end) * 0.534, mix(base, colour('#8fa85c'), 0.4), {
        axis: end.clone().sub(pt).normalize(),
        rows: 6,
        cols: 10,
        shape: (z, q) => 1 + 0.06 * cos(5 * q),
      })
      pt.copy(end)
    }
    const fall = f === 'caudata' || f === 'longifolium'
    blade(
      pt,
      a,
      (fall ? 0.614 : 0.462) * (0.978 - t * 0.552),
      (0.036 + 0.436 * t) * (hanging ? 1.27 : fall ? 0.541 : 1),
      width,
      base,
      {
        flutter: true,
        rows: 14,
        cols: 8,
        arch: fall ? 0.163 : 0.097,
        ripple: bulb ? 0.082 : 0.029,
        flare: bulb ? 0.37 : -0.28,
        twist: 0.312 * random(),
        power: 0.549,
      },
    )
  }
  if (cane) return
  // A pendant raceme starts at the mounting point. Free plants are
  // grounded by finish(), but an attached orchid retains its local origin.
  const [flowers, size, rise, reach, arc] = {
    vampira: [1, 0.192, -0.226, 0.393, 0.041],
    maxima: [3, 0.158, 0.789, 0.46, 0.073],
    besseae: [2, 0.163, 0.937, 0.206, 0.033],
    longifolium: [1, 0.134, 0.939, 0.278, 0.073],
    vexillaria: [4, 0.137, 0.689, 0.382, 0.109],
    macrophylla: [1, 0.2, 0.5, 0.364, 0.054],
    caudata: [4, 0.129, 0.298, 0.584, 0.115],
    arcuigera: [7, 0.104, 0.468, 0.694, 0.163],
    gongora: [11, 0.064, -0.776, 0.347, 0.108],
  }[f]
  for (let j = 0; j < stems; j++) {
    const a = phase + turn * j,
      h = rise * (1 + 0.143 * random())
    const path = (t) =>
      polar(a, reach * (hanging ? sin(t * 1.52) : t ** 1.54), t * h + arc * sin(pi * t))
    sweep(path, 0.008, base, { rows: 13, cols: 6, minRows: 7 })
    for (let i = 0; i < flowers; i++) {
      const pos = path(1 - ((f === 'maxima' ? 0.9 : 0.647) * i) / flowers),
        facing = f === 'vampira' ? a : a + (0.21 * random() + (i % 2 ? 0.826 : -0.586) * (f === 'maxima' ? 1.5 : 1))
      const tip = pos.clone().add(polar(facing, size * 0.638, (hanging ? -0.36 : 0.25) * size))
      stem(pos, tip, 0.006, 0.004, base)
      orchid(b, tip, facing, size * (1 - (0.219 * i) / flowers))
    }
  }
}
export const orchidForms = {
  vampira: spray,
  maxima: spray,
  besseae: spray,
  longifolium: spray,
  vexillaria: spray,
  macrophylla: spray,
  sobralia: spray,
  caudata: spray,
  arcuigera: spray,
  gongora: spray,
  nocturnum: spray,
  medusae: spray,
}
