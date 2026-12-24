import { up, origin, v, polar, shift, shade, mix, colour, turn, pi, tau, clamp } from './brush.js'
import { orchidFlower } from './orchid.js'
import { corolla, pulp, strand, trumpet } from './organs.js'
const { sin, cos, abs, sqrt, min } = Math

// Flower measurements by form. See orchid.js for the meaning of each part.
const flowers = {
  moth: { sepal: [0.92, 0.36, 1, 2.45], petal: [1, 0.62, 1, 1.32], lip: 'moth', curl: 0.06 },
  cooktown: { sepal: [0.98, 0.21, 0.3, 2.55], petal: [0.98, 0.45, 1, 1.32], lip: 'beak', curl: 0.03 },
  oncidium: { sepal: [0.42, 0.11, 0.3, 2.3], petal: [0.44, 0.15, 0.3, 1.2], lip: 'skirt', lipLength: 0.98, lipSpread: 1.15, curl: 0.12, small: true },
  cattleya: { sepal: [1, 0.2, 0.4, 2.35], petal: [0.98, 0.5, 1, 1.22], lip: 'trumpet', ruffle: 0.05, curl: 0.04 },
  purpurata: { sepal: [1.36, 0.19, 0.3, 2.35], petal: [1.34, 0.34, 0.6, 1.25], lip: 'trumpet', lipLength: 0.75, ruffle: 0.06, curl: 0.05 },
  coccinea: { sepal: [1.02, 0.2, 0.4, 2.62], petal: [0.94, 0.4, 1, 1.38], lip: 'trumpet', lipLength: 0.8, lipSize: 0.5, curl: 0.05 },
}
function orchid(b, at, angle, radius) {
  const { accent, random, m } = b
  const f = m.form
  const axis = polar(angle, 1, (f === 'moth' ? 0.02 : 0.14) + 0.14 * random()).normalize()
  const barred = colour('#8a4a1c'),
    white = colour('#ffffff')
  const look = {
    moth: { tint: mix(accent, white, 0.9), lipTint: white },
    cooktown: { tint: mix(accent, colour('#f08be8'), 0.45), lipTint: mix(accent, colour('#a01468'), 0.6), throat: colour('#4a0a3c'), column: mix(accent, white, 0.5) },
    oncidium: {
      tint: accent,
      lipTint: accent,
      blotch: (c, t, x) => (sin(t * 19) > 0.1 ? mix(c, barred, 0.75) : c),
      lipPaint: (c, t, x) => (t < 0.3 ? mix(barred, c, clamp(t * 3 - 0.2 + abs(x) * 0.3)) : c),
    },
    cattleya: { tint: accent, lipTint: colour('#b81668'), throat: colour('#f6b52c'), edge: mix(accent, white, 0.35) },
    purpurata: { tint: mix(accent, white, 0.4), lipTint: colour('#b01a62'), throat: colour('#e7b14a'), tube: colour('#c65b93'), edge: colour('#b04084') },
    coccinea: {
      tint: shade(accent, 0.62),
      petalTint: accent,
      // Darker veins and base keep the five parts apart from a distance.
      blotch: (c, t, x) => shade(c, 0.7 + 0.34 * t - (abs(abs(x) - 0.5) < 0.1 ? 0.13 : 0) - 0.2 * (1 - abs(x)) ** 6),
      lipTint: colour('#ff9a12'),
      throat: colour('#ffd83a'),
      tube: colour('#ffa81c'),
      edge: colour('#f2551a'),
      column: colour('#ffc040'),
    },
  }[f]
  orchidFlower(b, at, axis, radius * (1 + 0.08 * random()), { ...flowers[f], ...look })
}
function orchids(b) {
  const {
    sweep,
    bead,
    blade,
    stem,
    base,
    accent,
    phase,
    random,
    rng,
    close,
    m: { form: f, width: w, count },
  } = b
  const moth = f === 'moth',
    cane = f === 'cooktown',
    dancing = f === 'oncidium'
  const cluster = moth ? 1 : dancing ? 5 : count
  for (let i = 0; i < cluster; i++) {
    const a = phase + i * turn,
      r = 0.148 * sqrt(i / cluster)
    const foot = polar(a, r)
    const h = moth ? 0.078 : cane ? 0.38 + 0.29 * rng() : dancing ? 0.145 : 0.273 + 0.074 * rng()
    const tip = polar(a, r + h * 0.32, h)
    if (cane) {
      sweep(
        (t) => mix(foot, tip, t),
        (t) => 0.022 * (0.75 + 0.39 * sin(pi * t) + 0.131 * cos(16 * pi * t)),
        b.varied(base),
        { rows: 32, cols: 8, minRows: 8 },
      )
    } else if (!moth) {
      const axis = tip.clone().sub(foot).normalize()
      bead(mix(foot, tip, 0.5), h * (dancing ? 0.243 : 0.19), h * 0.55, mix(base, colour('#8fa85c'), 0.35), {
        axis,
        cols: 12,
        shape: (z, q) => (1 - 0.32 * z) * (1 + 0.05 * cos(6 * q)),
        paint: (t, q, c) => shade(c, 0.94 + 0.1 * t + 0.07 * cos(6 * q)),
      })
    }
    const blades = f === 'purpurata' || f === 'coccinea' ? 1 : moth ? 7 : cane ? 6 : dancing ? 4 : 2
    for (let j = 0; j < blades; j++) {
      const dir = a + j * pi + 0.237 * random()
      const len = (moth ? 0.362 : cane ? 0.224 : dancing ? 0.428 : 0.19) * (0.82 + 0.31 * rng())
      const start = mix(foot, tip, cane ? 0.31 + j * 0.125 : moth ? 0.02 + j * 0.16 : 0.91)
      blade(
        start,
        dir,
        len,
        len * (moth ? 0.13 * j - 0.19 : cane ? 0.32 : dancing ? 0.92 : 1.7),
        len * (moth ? 0.31 : cane ? 0.151 : dancing ? 0.066 : 0.3),
        base,
        {
          arch: len * 0.28,
          fold: 0.32,
          flare: 0.36,
          twist: 0.38 * random(),
          power: moth ? 0.48 : 0.67,
          flutter: b.p.mount || f === 'coccinea' || f === 'purpurata',
          rows: close ? 16 : 10,
        },
      )
    }
    for (let j = 0; j < (moth ? 8 : 3); j++) {
      const dir = a + j * turn
      sweep(
        (t) =>
          shift(foot, polar(dir + sin(t * 7 + i) * 0.24), t * 0.236).addScaledVector(
            up,
            0.064 * t * sin(t * pi),
          ),
        (t) => 0.012 * (1 - 0.87 * t),
        colour('#98ad89'),
        { rows: 10, cols: 5, minRows: 4 },
      )
    }
    const spikes = moth ? count : i < (dancing ? 4 : cane ? 4 : 3) ? 1 : 0
    for (let j = 0; j < spikes; j++) {
      const dir = (moth ? 0.35 + pi * j : a + pi * j) + 0.31 * random()
      const reach = (moth ? 0.53 : dancing ? 0.31 : cane ? 0.27 : 0.26) * (0.93 + 0.19 * random())
      const rise = (moth ? 0.79 : dancing ? 0.86 : cane ? 0.38 : 0.52) * (0.94 + 0.16 * random())
      const path = (t) =>
        shift(tip, polar(dir), reach * t ** (moth ? 2.58 : 1.66)).addScaledVector(
          up,
          rise * t * (1 + (moth ? 0.64 : 0.19) * (1 - t)),
        )
      sweep(path, (t) => 0.0094 * (1 - 0.75 * t), shade(base, 0.69), { rows: 14, cols: 6, minRows: 6 })
      const levels = f === 'coccinea' ? 2 : moth ? 7 : dancing ? 11 : cane ? 5 : 3
      for (let k = 0; k < levels; k++) {
        const first = moth || cane || dancing ? 0.39 : 0.66
        const t = first + ((0.98 - first) * k) / (levels - 1),
          node = path(t)
        // Moth orchids turn every bloom to one side of the arching spray.
        const facing = moth ? pi / 2 + (k % 2 ? 0.75 : -0.75) : dancing ? dir + k * turn : dir + (k % 2 ? 1 : -1) * ((cane ? 0.93 : 0.5) + 0.29 * random())
        const length = dancing ? 0.3 * (1 - 0.68 * t) : w * 0.72
        const end = shift(node, polar(facing), length).addScaledVector(up, 0.44 * length)
        stem(node, end, 0.004, 0.0023, base)
        if (k === levels - 1)
          bead(end, w * 0.17, w * 0.34, mix(base, accent, 0.7), { axis: polar(facing, 0.8, 0.6), rows: 6, shape: (z) => 1 - 0.25 * z })
        else if (dancing)
          for (let m = 0; m < 4; m++) {
            const root = mix(node, end, 0.34 + m * 0.22),
              d = facing + (m % 2 ? 1 : -1) * 1.14
            const pt = shift(root, polar(d), 0.041).addScaledVector(up, 0.024)
            stem(root, pt, 0.0025, 0.001, base)
            orchid(b, pt, d, w * 0.78)
          }
        else orchid(b, end, moth ? pi / 2 + (k % 2 ? 0.4 : -0.3) + 0.15 * random() : facing, w * (moth ? 0.82 : 1) * (1 - 0.23 * t))
      }
    }
  }
}

export function epiphytes(b) {
  const {
    stem,
    blade,
    base,
    accent,
    phase,
    random,
    rng,
    close,
    m: { form: f, width: w, count },
  } = b
  const hanging = f === 'spanish',
    red = f === 'blush',
    quill = f === 'quill'
  if (!['spanish', 'xeric', 'blush', 'quill'].includes(f)) return orchids(b)
  if (hanging) return spanishMoss(b)
  if (red) return ionantha(b)
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn,
      k = i / count
    const tint = b.varied(base)
    const length = (0.97 - 0.42 * k) * (0.9 + 0.19 * rng())
    if (quill) {
      blade(origin, a, length * (1 - 0.93 * k), length * (1.33 * k + 0.25), w, tint, {
        flutter: b.p.mount,
        arch: length * (0.46 - 0.31 * k),
        fold: 0.72,
        twist: 0.58 * random(),
        flare: -1.23,
        power: 0.46,
        curve: 0.157 * random(),
      })
    } else {
      const curl = (1 - k) * 4.53 + 0.61 + 0.56 * random()
      const arc = (t) => a + curl * t * t * 0.38
      const path = (t) =>
        shift(
          origin,
          polar(arc(t)),
          length * (0.16 * t + (0.84 * (1 - cos(curl * t))) / curl),
        ).addScaledVector(up, length * (0.09 * t + (1.22 * sin(t * curl)) / curl))
      blade(origin, a, 1, 1, w * (1.4 - 0.65 * k), tint, {
        mid: path,
        flutter: b.p.mount,
        twist: curl * 0.67,
        rows: close ? 30 : 18,
        minRows: 8,
        edge: (t) => 1.42 - t,
        power: 0.49,
        flare: -0.93,
        fold: 0.62,
        paint: (t, x, c) => mix(c, accent, 0.44 * abs(x) ** 5),
      })
    }
  }
  if (!quill) return
  // A flat paddle of overlapping bracts, two-ranked in one plane.
  const violet = colour('#5a35b8'),
    side = polar(phase),
    face = polar(phase + pi / 2)
  if (face.z < 0) face.negate()
  stem(origin, v(0, 0.66, 0), 0.0085, 0.0085, mix(base, accent, 0.25))
  const n = 21,
    hot = mix(accent, colour('#ff4fae'), 0.5)
  for (let j = 0; j < n; j++) {
    const t = j / (n - 1),
      sign = j % 2 ? 1 : -1,
      at = v(0, 0.66 + t * 0.44, 0).addScaledVector(side, sign * 0.004)
    const wide = 0.74 + 0.5 * sin(pi * (0.1 + 0.66 * t))
    const dir = shift(side.clone().multiplyScalar(sign * (1.08 - 0.92 * t * t)), up, 0.75).normalize()
    // Lower bracts are thicker, so each one laps over the next above it.
    pulp(b, at, dir, 0.2 * wide, 0.047 * wide, 0.027 - 0.016 * t, b.varied(hot, 0.3), {
      face,
      rows: 6,
      cols: 8,
      keel: 0,
      neck: 0.75,
      bend: 0,
      shape: (y) => (0.8 + 0.35 * sin(pi * min(1, y * 1.25))) * sqrt(Math.max(0, 1 - y ** 2.4)),
      paint: (y, x, c) => y > 0.95 ? mix(c, colour('#a8c25a'), 0.35) : mix(shade(c, 0.62 + 0.5 * y), colour('#ffb3dc'), abs(x) > 0.6 ? 0.45 * y : 0),
    })
    if (j === 6 || j === 11 || j === 14) {
      const edge = shift(at, dir, 0.2 * wide * 0.92),
        axis = shift(side.clone().multiplyScalar(sign), up, 0.35).addScaledVector(face, 0.8).normalize()
      trumpet(b, shift(edge, dir, -0.03), dir, 0.045, 0.008, violet, { lobes: 3, flare: 1, cut: 0, rows: 3, cols: 6 })
      corolla(b, shift(edge, dir, 0.012), 0.088, violet, { axis, petals: 3, cup: 0.12, width: 0.62, round: 5, waist: 0.75, rows: 6, cols: 4, spin: j, throat: colour('#efe6ff') })
    }
  }
}

// Tillandsia usneoides. Countless fine, curling threads hang in soft ropes.
function spanishMoss(b) {
  const { base, accent, phase, rng, random, p, m } = b
  const silver = shade(mix(mix(base, accent, 0.5), colour('#d2dccd'), 0.72), 1.32)
  const ropes = m.count + 6
  for (let i = 0; i < ropes; i++) {
    const a = phase + i * turn,
      h = i ? 0.42 + 0.58 * rng() : 1,
      swing = random(),
      drop = p.mount ? 0 : 0.06 * rng()
    const root = p.mount ? origin : polar(a, sqrt(i / ropes) * 0.15, 1 - drop)
    const path = (t) =>
      shift(root, polar(a), 0.05 * t + 0.02 * sin(5 * t + i))
        .addScaledVector(polar(a + pi / 2), 0.045 * swing * sin(3.4 * t) * t)
        .addScaledVector(up, -(h - drop) * t)
    b.sweep(path, (t) => 0.0026 * (1 - 0.6 * t), silver, { rows: 9, cols: 3, tile: 3, minRows: 5 })
    const n = Math.round(88 * h)
    for (let j = 0; j < n; j++) {
      const at = path((j + rng()) / (n + 2)),
        q = rng() * tau,
        long = 0.075 + 0.08 * rng(),
        loops = 3 + 4 * rng(),
        wide = 0.016 + 0.022 * rng(),
        flip = random() > 0 ? 1 : -1
      strand(
        b,
        (t) => at.clone().add(polar(q + flip * loops * t, wide * sin(min(1, t * 2.2) * pi * 0.5), -long * t + 0.012 * sin(9 * t))),
        0.0074,
        b.varied(mix(silver, colour('#8c9a84'), 0.45 * rng()), 0.5),
        { rows: 5, side: polar(q + 1.2, 1, 0.4), fine: j % 3 === 0, flutter: !!p.mount },
      )
    }
  }
}

// Tillandsia ionantha. A tight ball of stiff, silvery, tapering leaves that
// blush towards the centre, with slim violet tubes and long stamens.
function ionantha(b) {
  const { base, accent, phase, rng, random, m } = b
  const n = m.count + 14
  for (let i = 0; i < n; i++) {
    const t = (i + 0.3) / n,
      a = phase + i * turn
    const pitch = -0.1 + 2.7 * t ** 1.5,
      dir = polar(a, 1, pitch).normalize(),
      long = 0.62 * (1 - 0.36 * t) * (0.9 + 0.2 * rng())
    const tint = mix(mix(base, colour('#a9b7a2'), 0.42), accent, 0.95 * clamp((t - 0.42) * 2.1))
    pulp(b, polar(a, 0.05 * (1 - t)), dir, long, 0.052 * (1 - 0.3 * t), 0.02, tint, {
      rows: b.close ? 9 : 6,
      cols: 6,
      bend: 0.24 + 0.2 * random() * (1 - t),
      keel: 0.5,
      neck: 1,
      flutter: !!b.p.mount,
      shape: (y) => (1 - y) ** 0.8 * 0.98 + 0.02,
      paint: (y, x, c) => mix(c, colour('#d9ded2'), 0.22 * (1 - y) + (abs(x) > 0.9 ? 0.2 : 0)),
    })
  }
  const violet = colour('#5b34ad')
  for (let i = 0; i < 4; i++) {
    const a = phase + i * turn,
      dir = polar(a, 0.24, 1).normalize(),
      at = polar(a, 0.025, 0.34)
    trumpet(b, at, dir, 0.3 - 0.03 * i, 0.0145, violet, { lobes: 3, flare: 1.02, cut: 0.35, rows: 5, cols: 7, tip: colour('#7a4fd0') })
    const mouth = shift(at, dir, 0.29 - 0.03 * i)
    for (let k = 0; k < 5; k++) {
      const out = shift(dir, polar(k * 1.257), 0.16).normalize(),
        long = 0.07 + 0.015 * rng()
      b.stem(shift(mouth, dir, -0.03), shift(mouth, out, long), 0.0028, 0.0022, k ? violet : colour('#ffffff'), { cols: 3 })
      b.bead(shift(mouth, out, long), 0.007, 0.012, k ? colour('#f2c51f') : colour('#fbfbf4'), { axis: out, rows: 3, cols: 5 })
    }
  }
}
