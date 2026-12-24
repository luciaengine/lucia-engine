import { up, polar, shift, mix, shade, colour, turn, pi, origin, clamp } from './brush.js'
import { orchidFlower } from './orchid.js'
import { lamina, needle, petiole, pulp } from './organs.js'
const { sin, cos, abs, sqrt, max, min } = Math
const ivory = colour('#fffbea'),
  pollen = colour('#f6b82e')

// Long-spurred orchids. Tepal length and width, lip, leaves and spray by form.
const comets = {
  sesquipedale: { tepal: [1, 0.17], lip: 0.82, broad: 0.33, spur: 0.62, size: 1.05 },
  eburneum: { tepal: [0.92, 0.105], lip: 0.86, broad: 0.55, spur: 0.12, size: 1.15, flip: -1 },
  leonis: { tepal: [1, 0.15], lip: 0.85, broad: 0.5, spur: 0.34, size: 0.95 },
  magdalenae: { tepal: [1, 0.24], lip: 1, broad: 0.46, spur: 0.24, size: 0.9 },
  citrata: { tepal: [0.8, 0.3], lip: 0.85, broad: 0.42, spur: 0.055, size: 1 },
  articulata: { tepal: [1, 0.22], lip: 0.95, broad: 0.28, spur: 0.297, size: 1 },
  fastuosa: { tepal: [1, 0.2], lip: 1, broad: 0.27, spur: 0.24, size: 1.15 },
  viguieri: { tepal: [1.05, 0.085], lip: 0.85, broad: 0.46, spur: 0.214, size: 1 },
}
function star(b, at, a, r) {
  const { m, sweep, accent } = b
  const s = comets[m.form],
    warm = m.form === 'viguieri',
    erect = m.form === 'eburneum'
  const axis = polar(a, 1, m.form === 'citrata' ? -0.2 : 0.1).normalize()
  const tint = warm || erect ? accent : mix(accent, colour('#ffffff'), 0.5)
  const [long, wide] = s.tepal
  orchidFlower(b, at, axis, r * s.size, {
    sepal: [long, wide, 0.3, 2.3],
    petal: [long * 0.92, wide * 0.95, 0.3, 1.24],
    lip: 'shell',
    lipLength: s.lip,
    lipWidth: s.broad,
    tint,
    lipTint: colour('#fffef4'),
    curl: 0.05,
    flip: s.flip ?? 1,
  })
  // The nectar spur leaves the back of the lip and falls in a slow curve.
  const side = polar(a + pi / 2)
  sweep(
    (t) =>
      shift(at, axis, -r * 0.4 * sin(pi * t ** 0.7) * (1 - 0.6 * t))
        .addScaledVector(side, s.spur * 0.07 * sin(4 * t))
        .addScaledVector(up, -s.spur * t ** 1.2),
    (t) => r * (0.045 - 0.022 * t),
    mix(ivory, colour('#b8c98a'), 0.45),
    { rows: 11, cols: 5, minRows: 7, tile: 3 },
  )
}
function orchids(b) {
  const { m, phase, base, random, rng, stem, sweep, blade } = b
  const f = m.form,
    tiny = f === 'citrata',
    chain = tiny || f === 'fastuosa' || f === 'articulata',
    fan = f === 'leonis',
    erect = f === 'eburneum',
    low = f === 'magdalenae',
    comet = f === 'sesquipedale'
  const n = fan ? 9 : chain ? 7 : erect ? 15 : low ? 9 : 12
  const top = shift(origin, up, chain ? 0.09 : fan ? 0.14 : low ? 0.2 : 0.55)
  // The woody lower stem sends silvery roots over its support.
  stem(origin, top, chain || fan ? 0.018 : 0.026, 0.016, mix(base, colour('#8a7f62'), 0.45))
  for (let i = 0; i < (chain || fan ? 6 : 8); i++) {
    const a = phase + i * turn,
      h = top.y * (0.1 + 0.5 * rng()),
      reach = (chain || fan ? 0.12 : 0.17) * (0.7 + 0.6 * rng())
    sweep((t) => polar(a + 0.5 * sin(4 * t + i), 0.012 + reach * t, h * (1 - t) ** 1.6 + 0.02 * sin(pi * t)), (t) => 0.0075 * (1 - 0.55 * t), colour('#b9bba2'), { rows: 7, cols: 5, tile: 3, minRows: 4 })
  }
  for (let i = 0; i < n; i++) {
    const q = i / n,
      at = mix(origin, top, 0.126 + 0.874 * q)
    const angle = phase + (i % 2) * pi + (fan ? 0.05 : 0.18) * random() + (erect || f === 'articulata' ? 1.09 : 0)
    if (fan) {
      // Fleshy leaves are flattened sideways and curve like sickles.
      const dir = polar(angle, 1, 0.18 + 1.5 * q).normalize()
      pulp(b, at, dir, 0.34 * (0.85 + 0.25 * sin(pi * q)), 0.042, 0.011, base, {
        face: polar(phase + pi / 2),
        rows: 9,
        cols: 8,
        keel: 0,
        neck: 0.95,
        flutter: true,
        shape: (y) => (1.02 - 0.25 * y) * sqrt(max(0, 1 - y ** 2.6)),
        arc: 0.3 * (i % 2 ? -1 : 1),
      })
      continue
    }
    const len = (chain ? 0.34 : low ? 0.4 : 0.52) * (1 - 0.4 * q * q + 0.09 * random())
    blade(at, angle, len, len * (q * 1.14 - (chain ? 0.3 : 0.2)), len * (chain ? 0.25 : low ? 0.13 : 0.105), base, {
      flare: chain ? 0.43 : 0.05,
      arch: len * 0.22,
      fold: 0.5,
      twist: 0.2 * random(),
      power: 0.3,
      flutter: true,
      rows: 12,
      cols: 6,
      minRows: 9,
      minCols: 5,
    })
  }
  const sprays = tiny ? 3 : chain || erect ? 2 : fan ? 2 : comet ? 2 : low ? 2 : 1
  const total = fan || comet || low ? 2 : f === 'fastuosa' ? 3 : m.count
  for (let j = 0; j < sprays; j++) {
    const a = phase + 1.19 + j * (sprays === 2 ? 2.6 : 2.32) + (low ? 0.4 : 0)
    const start = mix(origin, top, chain ? 0.5 : low ? 0.35 : 0.72)
    const reach = tiny ? 0.24 : f === 'fastuosa' ? 0.24 : chain ? 0.34 : fan ? 0.3 : erect ? 0.3 : low ? 0.34 : 0.4
    const rise = tiny ? -0.697 : f === 'fastuosa' ? 0.03 : chain ? -0.5 : low ? 0.24 : fan ? 0.24 : erect ? 0.62 : 0.24
    const path = (t) => shift(start, polar(a, reach * sin(t * 1.45), rise * t ** (chain ? 1.5 : 1) + (chain ? 0.1 : 0.07) * sin(pi * t)), 1)
    sweep(path, (t) => 0.0065 - 0.0028 * t, mix(base, colour('#8f9a55'), 0.35), { rows: 14, cols: 6, minRows: 7, tile: 3 })
    for (let i = 0; i < total; i++) {
      const t = total > 1 ? 1 - (i / (total - 1)) * (chain ? (tiny ? 0.8 : 0.72) : erect ? 0.72 : 0.42) : 1
      const facing = erect ? a + pi / 2 + (i % 2 ? pi : 0) + 0.12 * random() : a + (i % 2 ? 1 : -1) * ((chain ? 0.75 : 0.62) + 0.15 * random())
      const centre = shift(path(t), polar(facing, tiny ? 0.045 : erect ? 0.05 : 0.075, i % 2 ? 0.035 : 0.01), 1)
      stem(path(t), centre, 0.0035, 0.0045, base)
      star(b, centre, facing, m.width * (1 - 0.07 * i * (chain ? 0 : 1)) * (1 + 0.05 * random()))
    }
  }
}
// Euphorbia leuconeura. A green, five-angled stem with bristly ridges ends
// in a crown of broad leaves with bright white veins.
function jewelPlant(b) {
  const { m, phase, base, accent, rng, random, varied, sweep } = b
  const skin = mix(base, colour('#6f8a4c'), 0.55),
    path = (t) => polar(phase, 0.03 * sin(3 * t), 0.62 * t),
    radius = (t) => 0.034 * (0.72 + 0.5 * sin(pi * min(1, 0.2 + 0.75 * t)))
  sweep(path, radius, skin, {
    rows: 22,
    cols: 15,
    minRows: 7,
    minCols: 10,
    tile: 3,
    sculpt: (pt, o, t, a) => mix(o, pt, 1 + 0.2 * cos(5 * a)),
    paint: (t, a, c) => mix(shade(c, 0.9 + 0.16 * cos(5 * a)), colour('#8a7a58'), 0.65 * clamp(1 - 3.2 * t) + 0.25 * max(0, cos(5 * a)) ** 8),
  })
  for (let k = 0; k < 5; k++)
    for (let j = 0; j < 17; j++) {
      const t = 0.12 + (0.86 * j) / 17,
        d = polar((k * 2 * pi) / 5, 1)
      const at = shift(path(t), d, radius(t) * 1.15)
      for (let i = 0; i < 3; i++) needle(b, at, shift(d, polar(k * 1.257 + 1.57, i - 1, 0.6 * random()), 0.7).normalize(), 0.02, 0.0045, varied(colour('#7b5138')))
    }
  const n = 17
  for (let i = 0; i < n; i++) {
    const t = (i + 0.3) / n,
      a = phase + i * turn,
      from = shift(path(0.76 + 0.24 * t), polar(a), 0.02)
    const at = shift(from, polar(a, 1, 0.2 + 2.2 * t * t).normalize(), 0.08)
    petiole(b, from, at, 0.0055, colour('#a8515a'), { rows: 3, cols: 5 })
    lamina(b, at, polar(a, 1, -0.12 + 1.75 * t).normalize(), m.width * (1 - 0.3 * t) * (0.92 + 0.16 * rng()), varied(base, 0.3), {
      outline: (y) => [y + 0.03 * (1 - y), 0.2 * sin(pi * y ** 1.05) ** 0.62],
      rows: 18,
      cols: 8,
      droop: 0.32,
      fold: 0.3,
      wave: 0.05,
      quilt: 0.006,
      flutter: false,
      paint: (y, x, c, j) => {
        const q = abs(x)
        if (q < 0.03) return mix(c, accent, 0.9)
        return j % 3 === 0 ? mix(c, accent, 0.72 * (1 - 0.75 * q)) : c
      },
    })
  }
}
function euphorbia({ m, phase, base, accent, stem, sweep, bead, blade, random }) {
  const pink = m.form === 'lophogona',
    spiny = m.form === 'milii'
  const count = pink ? 3 : m.count
  const wood = colour(pink ? '#866950' : spiny ? '#725344' : '#713f2b')
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn
    const path = (t) =>
      polar(
        a,
        (i / count) * (spiny ? 0.558 : 0.423) * t + 0.038 * sin(t * 5.64),
        t * (0.826 - (0.29 * i) / count + 0.061 * sin(i * 11)),
      )
    const r = pink ? 0.031 : spiny ? 0.021 : 0.013
    sweep(path, (t) => r * (1 - 0.61 * t ** 11), wood, {
      rows: 21,
      cols: 10,
      minRows: 6,
      minCols: 5,
      sculpt: (pt, o, t, a) => mix(o, pt, 1 + 0.163 * cos(5 * a + 0.89 * t) + 0.064 * sin(37 * t)),
      paint: (t, a, c) => shade(c, 0.95 + 0.24 * cos(5 * a) + 0.14 * cos(63 * t)),
    })
    if (spiny || pink) {
      for (let j = 0; j < 32; j++) {
        const t = j / 34,
          d = polar(a + j * turn, 1, 0.38)
        const pt = shift(path(t), d, r * 0.73)
        stem(pt, shift(pt, d, spiny ? 0.065 : 0.026), 0.006, 0.00019, wood, { fine: true, cols: 4 })
      }
    }
    const n = pink ? m.count : spiny ? 11 : 17
    for (let j = 0; j < n; j++) {
      const t = j / n,
        angle = a + (spiny || pink ? j * turn : (j % 2) * pi + pi * 0.5 * Math.floor(j / 2))
      const q = pink ? 0.611 : spiny ? 0.67 : 0.29
      const root = path(q + (1 - q) * (spiny || pink ? t : (2 * Math.floor(j / 2)) / n))
      const len = m.width * (1 + 0.14 * random() - 0.33 * t ** 4)
      const pt = shift(root, polar(angle, len * 0.239, len * (0.51 * t - 0.16)), 1)
      stem(root, pt, 0.006, 0.004, base)
      blade(
        pt,
        angle,
        len,
        len * (t * 1.318 - 0.517),
        len * (pink ? 0.162 : 0.296),
        base,
        {
          rows: 10,
          cols: 6,
          power: 0.677,
          flare: 0.589,
          arch: 0.172 * len,
        },
      )
    }
    for (let j = 0; j < (pink ? 12 : 5); j++) {
      const angle = a + turn * j
      const end = shift(path(0.972), polar(angle, 0.065 + 0.036 * random(), 0.059 + 0.047 * random()), 1)
      stem(path(0.972), end, 0.005, 0.004, base)
      const axis = polar(angle, 0.69, 0.738).normalize()
      for (let sign of [-1, 1]) {
        const pt = shift(end, polar(angle + pi * 0.5), sign * 0.024)
        bead(pt, 0.035, 0.006, accent, { axis, rows: 4, cols: 10, tile: 2, minCols: 7 })
      }
      bead(shift(end, axis, 0.006), 0.012, 0.012, pollen, { rows: 4, cols: 6 })
    }
  }
}

export const flowerForms = {
  sesquipedale: orchids,
  eburneum: orchids,
  leonis: orchids,
  magdalenae: orchids,
  citrata: orchids,
  articulata: orchids,
  fastuosa: orchids,
  viguieri: orchids,
  milii: euphorbia,
  leuconeura: jewelPlant,
  lophogona: euphorbia,
  geroldii: euphorbia,
}
