import { up, polar, shift, mix, shade, colour, turn, pi, tau, clamp } from './brush.js'
import { sheet, hair, stamens } from './parts.js'
import { petiole, pulp } from './organs.js'
import { frame } from '../plants/surfaces.js'
const { sin, cos, abs, sqrt, min, max, round, floor } = Math

// New Zealand herbs of the high country, the subantarctic and the Chatham
// Islands. Every plant is drawn in metres around the origin.
const white = colour('#ffffff'),
  gold = colour('#f6b81d')
// Pale petals and felt pass skylight. Without this lift their shaded sides
// only pick up the warm bounce of the ground and turn beige.
const lit = (c) => {
  const pale = clamp((min(c.r, c.g, c.b) / max(c.r, c.g, c.b, 1e-4) - 0.45) / 0.35)
  const x = c.clone()
  x.r *= 1 + 0.12 * pale
  x.g *= 1 + 0.2 * pale
  x.b *= 1 + 0.38 * pale
  return x
}
const felt = lit(colour('#dfe5df'))
// Shaded undersides need a cooler felt to read as white.
const back = colour('#bfdaf0').multiplyScalar(1.25)
// A soft shadow along the margin separates overlapping petals.
const rimmed = (t, x, c) => shade(c, 1 - 0.17 * abs(x) ** 4 - 0.1 * (1 - t) ** 3)

// These blades carry long parallel veins in the shared leaf tile.
export const alpineParallel = new Set([
  'alpineLyallii', 'alpineHortensia', 'alpineCirratum', 'alpineIxioides', 'alpineSemicordata', 'alpineAurea',
  'alpineFragrans', 'alpineCorymbifera', 'alpineSpeciosum', 'alpineRossii',
])

// A strap or sword leaf: broad from the base, folded along the keel.
const strap = (b, at, a, len, w, c, from, to, opts) =>
  sheet(b, at, a, len, w, c, {
    from, to, narrow: 0.72, widest: 0.3, tip: 0.95, cup: 0, fold: 0.34, rows: 10, cols: 4, minRows: 5, flutter: true, ...opts,
  })

const line = (from, to) => (t) => mix(from, to, t)

// Rays, a domed disc of small florets and a cup of bracts below.
function daisy(b, at, axis, r, o) {
  const { rays, width, tint, disc, heart = shade(disc, 0.8), size = 0.3, dome = 0.12, rise = 0.12, droop = 0.2, bract = b.base, florets = 40, rows = 3, cols = 2, layers = 1, closed = 0 } = o
  const ring = frame(axis), q = r * size, spin = b.rng() * tau
  b.bead(shift(at, axis, -0.1 * r), q * 1.02, r * 0.2, bract, { axis, rows: 4, cols: 9, tile: 0, minCols: 5 })
  for (let i = 0; i < rays; i++) {
    const a = spin + ((i + 0.3 * b.random()) * tau) / rays, out = ring(a), side = ring(a + pi / 2)
    const low = i % 2 ? 0 : 0.035, len = (r - 0.8 * q) * (0.93 + 0.1 * b.rng()) * (layers > 1 && i % 2 ? 0.84 : 1)
    const lift = rise + low + closed + 0.06 * b.random(), roll = 0.35 * b.random(), c = b.varied(tint, 0.12)
    b.patch(
      rows, cols, 2,
      (u, t) => {
        const x = 2 * u - 1, w = width * r * (0.42 + 0.58 * sin(pi * min(1, 0.12 + 0.6 * t))) * (t === 1 ? 0.62 : 1)
        const run = 0.8 * q + len * t * (1 - 0.35 * closed) - (t === 1 ? 0.05 * r * x * x : 0)
        return [
          shift(at, out, run).addScaledVector(side, x * w).addScaledVector(axis, r * (lift * t - droop * t * t + 0.02) + w * (0.25 * x * x + roll * x * t)),
          shade(c, 0.93 + 0.12 * t),
        ]
      },
      { minRows: 1, minCols: 1 },
    )
  }
  b.bead(shift(at, axis, 0.02 * r), q, r * dome, heart, { axis, rows: 5, cols: 10, minCols: 6 })
  for (let i = 0; i < florets; i++) {
    const k = sqrt((i + 0.5) / florets), a = i * turn
    const p = shift(at, ring(a), q * 0.96 * k).addScaledVector(axis, r * (0.02 + dome * sqrt(max(0, 1 - k * k * 0.94))))
    b.patch(1, 5, 2, (u, t) => [
      shift(p, ring(-u * tau), q * (t ? 0.15 : 0.02)).addScaledVector(axis, r * 0.06 * (t ? 1 : 0)),
      t ? shade(disc, 0.9 + 0.25 * b.rng()) : shade(heart, 0.7),
    ], { wrap: true, minCols: 3, wisp: true })
  }
}

// One fused corolla. The rows run out of the tube and over the open limb,
// and every lobe has its own sinus, shoulders and tip in the columns.
function limb(b, at, axis, r, o) {
  const { lobes = 5, cut = 0.4, round: blunt = 0.5, depth = 0.4, curl = 0, rows = 4, seg = 4, spin = b.rng() * tau, throat, mid = o.rim, rim, vein, veinAt = 0.8, tube = 0.12, bell = 1, uneven = 0 } = o
  const ring = frame(axis), cols = lobes * seg
  b.patch(
    rows, cols, 2,
    (u, t, j, i) => {
      const a = spin + u * tau, w = abs(sin((lobes * u * tau) / 2)), core = i % seg === seg / 2
      const edge = 1 - cut * (1 - w ** blunt) * min(1, t * 1.05) ** 1.5
      const reach = r * (tube + (1 - tube) * t ** bell) * edge * (1 + uneven * t * cos(a - spin))
      const p = shift(at, ring(a), reach).addScaledVector(axis, r * depth * (t ** 0.7 - curl * t ** 3) - r * 0.05 * (1 - w) * t)
      const c = t < 0.42 ? mix(throat, mid, t / 0.42) : mix(mid, rim, (t - 0.42) / 0.58)
      if (vein && core && t > 0.1 && t < 0.95) c.lerp(vein, veinAt)
      return [p, shade(c, 0.95 + 0.08 * t)]
    },
    { wrap: true, minRows: 2, minCols: min(60, lobes * 2) },
  )
}

// Mount Cook lily: saucer leaves on stalks below branched sprays of white.
function lyallii(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const pale = colour('#c9dba0'), stalk = mix(base, colour('#a9c06a'), 0.5)
  for (let i = 0; i < m.count; i++) {
    const q = sqrt((i + 0.4) / m.count), a = phase + i * turn, r = m.width * (0.72 + 0.42 * rng()) * (0.85 + 0.2 * q)
    const foot = polar(a, 0.09 * q), h = 0.38 - 0.24 * q + 0.09 * rng()
    const hub = polar(a, 0.05 + 0.36 * q, h)
    petiole(b, foot, hub, 0.0065, stalk, { bow: 0.1, taper: 0.7, rows: 6, cols: 6 })
    // The dish faces up and outwards, and the stalk meets it behind the middle.
    const axis = polar(a + 0.7 * random(), 0.35 + 0.75 * q * rng() + 0.1, 1).normalize()
    const face = Math.atan2(axis.z, axis.x), out = polar(face), fwd = out.addScaledVector(axis, -out.dot(axis)).normalize(), side = fwd.clone().cross(axis)
    const tint = b.varied(base, 0.22), cup = 0.26 + 0.24 * rng(), sway = rng() * tau, notch = i % 3 === 0 ? 0.3 : 0.1
    b.patch(
      7, 48, 1,
      (u, t, j, k) => {
        const g = u * tau, s = t ** 0.85
        const back = max(0, -cos(g)) ** 40
        const rad = r * s * (1 + 0.22 * cos(g)) * (1 - notch * back * t) * (1 + (k % 2 ? -0.014 : 0.014) * t ** 6)
        const z = r * (cup * s * s + 0.05 * s * s * sin(3 * g + sway) + 0.028 * s * s * sin(5 * g + 2 * sway) - 0.016 * (k % 4 === 0 ? 1 : 0) * (1 - s) * s * 4 - 0.12 * (1 - s) ** 6)
        const c = shade(tint, 0.86 + 0.2 * s)
        c.lerp(pale, 0.8 * (1 - s) ** 5 + (k % 4 === 0 ? 0.3 * (1 - s) : 0) + (t === 1 ? 0.22 : 0))
        return [shift(hub, fwd, rad * cos(g)).addScaledVector(side, rad * sin(g)).addScaledVector(axis, z), c]
      },
      { wrap: true, minRows: 3, minCols: 16 },
    )
  }
  // Every stem forks from a collar of toothed bracts into stalked flowers.
  const heads = 5
  for (let i = 0; i < heads; i++) {
    const a = phase + 0.6 + i * turn, foot = polar(a, 0.05), top = polar(a, 0.09 + 0.17 * sqrt(i / heads), 0.66 - 0.055 * i)
    const path = petiole(b, foot, top, 0.0085, stalk, { bow: 0.02, taper: 0.7, rows: 8, cols: 7 })
    const collar = (at, n, size, spin) => {
      for (let k = 0; k < n; k++)
        sheet(b, at, spin + (k * tau) / n, size, size * 0.42, base, { from: 0.9, to: 1.6, narrow: 0.5, widest: 0.6, tip: 0.45, tooth: 0.2, rows: 9, cols: 4, cup: 0.25, flutter: true })
    }
    collar(path(0.55), 1, 0.11, a + 1)
    collar(top, 3, 0.075, a)
    const n = 7 - (i % 2)
    for (let k = 0; k < n; k++) {
      const g = a + 0.4 + k * turn, q = sqrt(k / n)
      const end = shift(top, polar(g, 0.035 + 0.115 * q, 0.19 - 0.13 * q + 0.03 * rng()), 1)
      const stem = petiole(b, top, end, 0.0042, stalk, { bow: 0.1, taper: 0.75, rows: 5, cols: 5 })
      if (k === 2) collar(stem(0.5), 2, 0.035, g)
      const axis = polar(g, 0.35 + 0.75 * q, 1).add(polar(1.2, 0.35)).normalize()
      if (k === n - 1) {
        b.bead(end, 0.012, 0.014, mix(base, colour('#dfe6b4'), 0.6), { axis, rows: 5, cols: 8 })
        continue
      }
      buttercup(b, end, axis, 0.037 + 0.005 * rng(), accent)
    }
  }
}
function buttercup(b, at, axis, r, tint) {
  const ring = frame(axis), spin = b.rng() * tau, n = 9 + floor(b.rng() * 3)
  for (let k = 0; k < 5; k++)
    sheet(b, at, ring(spin + (k * tau) / 5), r * 0.55, r * 0.17, mix(b.base, colour('#dfe6b4'), 0.5), { axis, from: 1.3, to: 1.7, rows: 3, cols: 2, tile: 0, fine: true })
  // Broad wedge petals overlap in two rows and end in a smooth, full curve.
  for (let i = 0; i < n; i++) {
    const a = spin + ((i + 0.2 * b.random()) * tau) / n, inner = i % 2, from = 1.12 - 0.2 * inner
    const foot = shift(at, axis, 0.03 * r * (1 + inner)), len = r * (inner ? 0.94 : 1.04) * (0.96 + 0.08 * b.rng()), w = r * 0.45
    const shape = { axis, tile: 2, from, to: from + 0.36 + 0.14 * b.random(), narrow: 0.2, widest: 0.7, tip: 0.46, cup: 0.2, rows: 8, cols: 4, minRows: 3, twist: 0.12 * b.random() }
    sheet(b, foot, ring(a), len, w, tint, { ...shape, light: [0.97, 1.06], paint: (t, x, c) => mix(shade(rimmed(t, x, c), 1 - 0.05 * abs(sin(9 * x)) * (1 - t)), colour('#f1ec7a'), 0.7 * max(0, 1 - 3.4 * t)) })
    // A cool sheet below keeps the shaded back of the petal white.
    sheet(b, foot, ring(a), len * 0.995, w * 0.99, shade(back, 1.18), { ...shape, relief: () => -0.035, light: [0.96, 1.04] })
  }
  b.bead(shift(at, axis, 0.14 * r), r * 0.17, r * 0.2, colour('#8fb338'), { axis, rows: 5, cols: 8 })
  stamens(b, shift(at, axis, 0.05 * r), axis, 46, r * 0.48, r * 0.34, colour('#fff27a').multiplyScalar(1.9), { anther: colour('#ffe02a').multiplyScalar(2.2), width: r * 0.042, inner: 0.42 })
}

// Chatham Island forget-me-not: rhubarb-sized, glossy leaves with sunken
// veins that sweep from the base to the tip.
function hortensia(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const stalk = mix(base, colour('#b7c96b'), 0.55), ribs = 11
  for (let i = 0; i < m.count; i++) {
    const q = sqrt((i + 0.35) / m.count), a = phase + i * turn, len = m.width * (0.72 + 0.4 * q + 0.12 * random())
    const foot = polar(a, 0.05 * q), at = polar(a, 0.05 + 0.2 * q, 0.31 - 0.18 * q + 0.05 * rng())
    petiole(b, foot, at, 0.011, stalk, { bow: 0.12, taper: 0.7, rows: 6, cols: 7, sheath: 0.5 })
    const from = 0.55 + 0.6 * q + 0.15 * random()
    sheet(b, at, a + 0.25 * random(), len, len * 0.53, base, {
      from, to: from + 1.05, narrow: 0.66, widest: 0.36, tip: 0.66, back: 0.24, corner: 2, cup: 0.12, fold: 0.22, rows: 14, cols: ribs * 4, minRows: 6, minCols: 22, light: [0.86, 1.04], flutter: true, wave: 0.07, waves: 1.4, twist: 0.25 * random(), rib: 0,
      relief: (t, x) => 0.05 * abs(sin((ribs * pi * (x + 1)) / 2)) ** 0.7 * sin(pi * min(1, t * 1.02 + 0.03)) ** 0.5,
      paint: (t, x, c) => {
        const v = abs(sin((ribs * pi * (x + 1)) / 2))
        return shade(mix(c, stalk, abs(x) < 0.03 ? 0.6 * (1 - t) : 0), 0.72 + 0.36 * v ** 0.6)
      },
    })
  }
  const blue = accent, pale = colour('#f0f4ff'), eye = colour('#2a2468')
  for (let i = 0; i < 6; i++) {
    const a = phase + 1 + i * turn, q = sqrt((i + 0.2) / 6)
    const top = polar(a, 0.04 + 0.2 * q, 0.47 - 0.09 * q + 0.04 * rng())
    const path = petiole(b, polar(a, 0.03), top, 0.009, stalk, { bow: 0.03, rows: 7, cols: 7 })
    for (let k = 0; k < 3; k++) sheet(b, path(0.75 + 0.08 * k), a + 1 + k * turn, 0.1, 0.03, base, { from: 0.8, to: 1.5, tip: 0.8, rows: 6, cols: 4, flutter: true })
    const axis = polar(a, 0.45 * q + 0.1, 1).normalize(), ring = frame(axis)
    const n = 58, R = 0.053 + 0.01 * rng(), heart = shift(top, axis, 0.028)
    for (let k = 0; k < n; k++) {
      const z = 1 - (1.32 * (k + 0.5)) / n, d = ring(k * turn).multiplyScalar(sqrt(max(0, 1 - z * z))).addScaledVector(axis, z).normalize()
      const at = shift(heart, d, R * (0.94 + 0.13 * rng()))
      if (k % 2 === 0) hair(b, line(shift(top, axis, 0.012), shift(at, d, -0.004)), 0.0032, stalk, { rows: 1, taper: 0.3 })
      if (k % 13 === 6) {
        b.bead(at, 0.0036, 0.0046, mix(blue, stalk, 0.4), { axis: d, rows: 3, cols: 5, fine: true })
        continue
      }
      limb(b, at, shift(d, ring(k), 0.12).normalize(), 0.0106 + 0.0016 * rng(), { cut: 0.32, round: 0.55, depth: 0.16, rows: 3, seg: 4, throat: eye, mid: shade(mix(blue, pale, 0.12), 0.95 + 0.35 * rng()), rim: mix(blue, pale, 0.86), tube: 0.05 })
      b.bead(shift(at, d, 0.001), 0.0014, 0.0014, colour('#ffe9a0'), { axis: d, rows: 2, cols: 4, wisp: true, fine: true })
    }
  }
}

// Rengarenga: broad arching straps and airy sprays of nodding white stars.
function cirratum(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const crowns = 5, stalk = mix(base, colour('#a5b66a'), 0.4), dusk = colour('#8a5d6e')
  for (let i = 0; i < m.count; i++) {
    const k = i % crowns, c = polar(phase + k * turn, k ? 0.13 : 0), a = phase + k + floor(i / crowns) * turn, inner = i / m.count
    const len = 0.55 * (0.72 + 0.4 * rng()) * (1 - 0.25 * inner)
    const from = 0.75 - 0.55 * inner + 0.12 * random()
    strap(b, shift(c, polar(a), 0.012), a, len, m.width * (0.85 + 0.3 * rng()), base, from, from + 1.25 + 0.35 * rng(), {
      narrow: 0.5, widest: 0.52, tip: 0.85, fold: 0.3, wave: 0.12, waves: 1.6, rows: 12, twist: 0.35 * random(), rib: 0.22, curve: 0.08 * random(),
    })
  }
  for (let i = 0; i < 4; i++) {
    const a = phase + 0.8 + i * turn, foot = polar(phase + i * turn, i ? 0.11 : 0), h = 0.88 - 0.07 * i
    const path = (t) => shift(foot, polar(a, 0.13 * t * t + 0.01, h * t), 1)
    b.sweep(path, (t) => 0.0052 - 0.0034 * t, stalk, { rows: 11, cols: 6 })
    for (let k = 0; k < 14; k++) {
      const t = 0.45 + 0.53 * (k / 13), g = a + k * turn, long = 0.19 * (1.25 - t) * 1.6
      const at = path(t), end = shift(at, polar(g, long, long * 0.75), 1)
      const twig = (s) => mix(at, end, s).addScaledVector(up, 0.18 * long * sin(pi * s))
      b.sweep(twig, (s) => 0.0021 - 0.0012 * s, mix(stalk, dusk, 0.35), { rows: 4, cols: 4 })
      sheet(b, at, g, 0.05 * (1.4 - t), 0.005, stalk, { from: 0.4, to: 1, rows: 3, cols: 2 })
      const n = 7 + round((1 - t) * 6)
      for (let j = 0; j < n; j++) {
        const s = 0.3 + (0.7 * (j + 1)) / n, root = twig(s), d = g + (j % 2 ? 1 : -1) * (0.7 + 0.5 * rng()), hang = 0.014 + 0.014 * rng()
        const tip = shift(root, polar(d, hang, -0.4 * hang), 1)
        hair(b, (x) => mix(root, tip, x).addScaledVector(up, 0.35 * hang * sin(pi * x)), 0.0016, dusk, { rows: 2, taper: 0.2 })
        const axis = polar(d, 0.7, -0.62 + 0.3 * random()).normalize()
        if ((j + k) % 5 > 1) {
          const L = 0.0105 + 0.004 * rng()
          b.bead(shift(tip, axis, L * 0.9), 0.0034, L, accent, { axis, rows: 5, cols: 6, tile: 2, minRows: 3, paint: (q, x, c) => mix(shade(c, 0.95 + 0.06 * q), dusk, 0.4 * max(0, 1 - 4 * q)) })
        } else lilyStar(b, tip, axis, 0.0215, accent)
      }
    }
  }
}
function lilyStar(b, at, axis, r, tint) {
  const ring = frame(axis), spin = b.rng() * tau
  for (let i = 0; i < 6; i++)
    sheet(b, at, ring(spin + (i * tau) / 6), r, r * (i % 2 ? 0.27 : 0.17), tint, { axis, tile: 2, from: 0.95, to: 1.95, narrow: 0.4, widest: 0.45, tip: 0.9, rows: 5, cols: 2, fold: 0.15, light: [0.95, 1.06] })
  for (let i = 0; i < 6; i++) {
    const d = ring(spin + ((i + 0.5) * tau) / 6), p = (t) => shift(at, axis, r * 0.85 * t).addScaledVector(d, r * (0.1 + 0.16 * sin(pi * t)))
    // Woolly filaments are purple below and yellow towards the anther.
    hair(b, (t) => p(0.5 * t), r * 0.075, colour('#a988b8'), { rows: 1, taper: 0 })
    hair(b, (t) => p(0.45 + 0.5 * t), r * 0.17, colour('#f8b714'), { rows: 1, taper: 0.4 })
  }
}

// Libertia ixioides: a stiff fan tussock, amber along the midribs, with
// three-petalled white flowers and round golden capsules.
function ixioides(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const amber = colour('#dc8a2c'), wood = colour('#8a4a2c')
  for (let i = 0; i < m.count; i++) {
    const q = sqrt((i + 0.3) / m.count), a = phase + i * turn, len = 0.42 * (0.7 + 0.42 * rng()), from = 0.08 + 0.5 * q + 0.1 * random()
    const warm = rng() ** 1.6
    strap(b, polar(a, 0.07 * q), a, len, m.width * (0.8 + 0.4 * rng()), base, from, from + 0.35 + 0.75 * rng() * q, {
      narrow: 0.8, widest: 0.3, tip: 1.1, rows: 8, cols: 2, minRows: 4, minCols: 1, fold: 0.5, twist: 0.5 * random(), rib: 0,
      paint: (t, x, c) => mix(c, amber, (abs(x) < 0.1 ? 0.55 : 0.12) * warm + 0.62 * warm * t ** 3),
    })
  }
  for (let i = 0; i < 7; i++) {
    const a = phase + 1 + i * turn, h = 0.44 - 0.022 * i, foot = polar(a, 0.03)
    const path = (t) => shift(foot, polar(a, 0.13 * t * t, h * t), 1)
    b.sweep(path, (t) => 0.0028 - 0.0014 * t, mix(base, wood, 0.6), { rows: 8, cols: 5 })
    for (let k = 0; k < 6; k++) {
      const at = path(0.52 + 0.095 * k), g = a + k * turn
      sheet(b, at, g, 0.035, 0.004, amber, { from: 0.3, to: 0.8, rows: 3, cols: 2 })
      const n = 3
      for (let j = 0; j < n; j++) {
        const d = g + (j - 1) * 0.9, tip = shift(at, polar(d, 0.028 + 0.016 * rng(), 0.018 + 0.02 * rng()), 1)
        b.stem(at, tip, 0.0009, 0.0008, wood, { cols: 3 })
        const axis = polar(d, 0.8, 0.75).normalize()
        if (i % 3 === 2 && k < 4) {
          b.bead(shift(tip, axis, 0.0055), 0.0062, 0.0066, colour('#f2a423'), { axis, rows: 5, cols: 9, shape: (z, x) => 1 + 0.08 * cos(3 * x) })
          b.bead(shift(tip, axis, 0.012), 0.0018, 0.0014, wood, { axis, rows: 2, cols: 5, fine: true })
        } else if (j === 1 && k < 5) b.bead(shift(tip, axis, 0.004), 0.003, 0.0052, mix(accent, base, 0.25), { axis, rows: 4, cols: 6 })
        else {
          const ring = frame(axis), spin = rng() * tau, r = 0.0125
          for (let e = 0; e < 6; e++) {
            const big = e % 2 === 0
            sheet(b, shift(tip, axis, 0.001), ring(spin + (e * tau) / 6), r * (big ? 1 : 0.5), r * (big ? 0.46 : 0.12), big ? accent : mix(accent, amber, 0.3), { axis, tile: 2, from: 1.05, to: 1.35, narrow: 0.25, widest: 0.62, tip: 0.45, rows: big ? 5 : 3, cols: big ? 4 : 2, cup: 0.25, light: [0.97, 1.06] })
          }
          stamens(b, tip, axis, 3, r * 0.3, r * 0.42, white, { anther: gold, width: r * 0.06 })
        }
      }
    }
  }
}

// Silver mountain daisy: sword leaves with a satin skin and a felted back.
function semicordata(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const crowns = [[0, 0, 1, m.count], [0.24, 2.3, 0.72, round(m.count * 0.62)]]
  crowns.forEach(([off, dir, size, n], k) => {
    const c = polar(phase + dir, off)
    for (let i = 0; i < n; i++) {
      const q = 1 - i / n, a = phase + k + i * turn, len = 0.37 * size * (0.62 + 0.38 * sin(pi * min(1, 0.25 + 0.6 * q)) + 0.06 * random())
      const from = 0.1 + 0.92 * q ** 1.2 + 0.07 * random(), bend = 0.25 + 0.45 * q, w = m.width * size * (0.75 + 0.3 * q), at = shift(c, polar(a, 0.03 * q, 0.05 * (1 - q)), 1)
      const twist = 0.12 * random(), tint = b.varied(base, 0.14)
      const shape = { narrow: 0.72, widest: 0.46, tip: 0.86, fold: 0.3, rows: 9, cols: 8, minCols: 4, twist, light: [0.94, 1.1], rib: 0 }
      const satin = (t, x, col) => mix(col, colour('#dde3d6'), 0.12 + 0.26 * (round(4 * (x + 1)) % 2) + (abs(x) > 0.95 ? 0.5 : 0))
      strap(b, at, a, len, w, tint, from, from + bend, { ...shape, paint: satin, relief: (t, x) => 0.03 * (round(4 * (x + 1)) % 2) })
      if (i < n * 0.7) strap(b, at, a, len, w * 0.98, back, from, from + bend, { ...shape, cols: 2, minCols: 2, relief: () => -0.05, light: [0.98, 1.08] })
    }
  })
  for (let i = 0; i < 5; i++) {
    const crown = i > 3 ? polar(phase + 2.3, 0.24) : polar(0, 0), a = phase + 1.4 + i * turn, h = 0.36 + 0.09 * rng()
    const top = shift(crown, polar(a, 0.1 + 0.07 * rng(), h), 1), from = shift(crown, polar(a, 0.02), 1)
    const path = petiole(b, from, top, 0.0062, felt, { bow: 0.05, taper: 0.85, rows: 8, cols: 7 })
    for (let k = 0; k < 8; k++) sheet(b, path(0.22 + 0.09 * k), a + k * turn, 0.06 - 0.003 * k, 0.0055, mix(base, felt, 0.5), { from: 0.15, to: 0.7, narrow: 0.8, tip: 1, rows: 4, cols: 2 })
    const axis = polar(a, 0.5, 1).add(polar(1.3, 0.35)).normalize()
    daisy(b, shift(top, axis, 0.006), axis, 0.043 + 0.006 * rng(), { rays: 44, width: 0.055, tint: accent, disc: gold, heart: colour('#d98d12'), size: 0.33, bract: mix(base, felt, 0.6), florets: 60, rise: 0.16, droop: 0.12, layers: 2 })
  }
}

// Golden speargrass: hundreds of straight, needle-tipped blades. Leafy spines
// and golden flower clusters are stacked up the tall column.
function aurea(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const amber = colour('#dd8a22')
  const spear = (at, dir, len, w, tint, tipped, side) => {
    const across = (side ?? dir.clone().cross(up)).normalize(), n = across.clone().cross(dir).normalize()
    b.patch(4, 2, 1, (u, t) => {
      const x = 2 * u - 1, half = w * (0.75 + 0.25 * sin(pi * t)) * (t === 1 ? 0.04 : 1 - 0.45 * t ** 3)
      const c = mix(shade(tint, 0.78 + 0.32 * t), amber, tipped * t ** 5 + 0.28 * abs(x) * tipped)
      return [shift(at, dir, len * t).addScaledVector(across, half * x).addScaledVector(n, half * (0.55 * abs(x)) - 0.03 * len * t * t), c]
    }, { minRows: 1, minCols: 1, flutter: true })
  }
  for (let i = 0; i < m.count; i++) {
    const q = (i + 0.5) / m.count, a = phase + i * turn, tilt = 1.53 * q ** 0.62 + 0.07 * random(), dir = polar(a, sin(tilt), cos(tilt))
    const foot = polar(a, 0.05 * sqrt(q), 0.09 * (1 - q) + 0.03), len = 0.5 * (0.8 + 0.3 * rng()), tint = mix(b.varied(base, 0.4), colour('#b99a35'), 0.35 * rng() ** 2)
    const side = dir.clone().cross(polar(a, 0.2, 1)).normalize(), fork = 0.36 + 0.08 * rng()
    spear(foot, dir, len, m.width, tint, 0.65, side)
    // The leaf is once divided into rigid pairs that point forward.
    for (let k = 0; k < 2; k++)
      for (const s of [-1, 1]) {
        const at = shift(foot, dir, len * (fork + 0.2 * k)), out = shift(dir, side, s * (0.3 - 0.06 * k)).normalize()
        spear(at, out, len * (0.62 - 0.2 * k) * (0.9 + 0.2 * rng()), m.width * 0.85, tint, 0.65, side.clone().addScaledVector(dir, -side.dot(dir)))
      }
  }
  for (let i = 0; i < 3; i++) {
    const a = phase + 0.7 + (i * tau) / 3, h = 1.05 - 0.14 * i, lean = 0.13 + 0.1 * i
    const path = (t) => polar(a, lean * t ** 1.2 + 0.015, 0.05 + h * t)
    b.sweep(path, (t) => 0.017 * (1 - 0.72 * t), mix(accent, colour('#e0b24a'), 0.4), { rows: 10, cols: 8 })
    const nodes = 46
    for (let k = 0; k < nodes; k++) {
      const t = 0.33 + (0.66 * k) / nodes, at = path(t), g = a + k * turn, fat = (1 - 0.72 * ((t - 0.33) / 0.67) ** 1.6) * min(1, 0.5 + 6 * (t - 0.33))
      const dir = polar(g, 1, 0.75 + 0.5 * t).normalize()
      const bract = shift(at, dir, 0.012)
      spear(at, dir, 0.065 + 0.115 * fat, 0.0044, mix(accent, colour('#d9b856'), 0.5 * rng()), 0.7)
      for (const s of [-1, 1]) spear(bract, shift(dir, polar(g + pi / 2), 0.45 * s).normalize(), 0.045 + 0.07 * fat, 0.003, mix(accent, amber, 0.4), 0.7)
      // Small rounded umbels crowd in the axil of every spiny bract.
      for (let j = 0; j < 9; j++) {
        const w = g + 0.32 * (j - 4), c = shift(at, polar(w, 0.014 + 0.046 * fat * (0.35 + 0.75 * rng()), 0.024 * rng()), 1), axis = polar(w, 1, 0.6).normalize()
        if (j % 4 === 0) hair(b, line(at, c), 0.0024, accent, { rows: 1, taper: 0.2 })
        const r = (0.0052 + 0.0042 * fat) * (0.75 + 0.5 * rng()), tint = mix(mix(accent, colour('#f3dfa0'), 0.75 * rng()), colour('#7a4a26'), 0.3 * rng() ** 2)
        b.bead(c, r, r * 0.8, tint, { axis, rows: 3, cols: 5, minRows: 2, paint: (y, x, col) => shade(col, 0.68 + 0.5 * y) })
      }
    }
  }
}

// Vegetable sheep: one woolly skin over many soft lobes. All lobes belong to
// one smooth field, and each has its own patch so that the tiny rosettes of
// the relief tile keep their size.
function eximia(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const R = 0.52, H = 0.36, low = 0.07, n = m.count, lobes = []
  // The core is an ellipsoid with broad swellings; it bulges a little above the ground.
  const core = (d) => {
    const g = Math.atan2(d.z, d.x), side = min(1, 1.6 * sqrt(d.x * d.x + d.z * d.z)) ** 2
    const swell = 1 + side * (0.05 * sin(3 * g + phase) + 0.035 * sin(5 * g + 2 * phase + 3 * d.y) + 0.03 * sin(7 * d.y + 2 * g))
    return d.multiplyScalar(swell / sqrt((d.x * d.x + d.z * d.z) / (R * R) + (d.y * d.y) / (H * H)))
  }
  const facing = (p) => p.clone().set(p.x / (R * R), p.y / (H * H), p.z / (R * R)).normalize()
  for (let i = 0; i < n; i++) {
    // An even spiral over the dome, spaced by the area of the ellipsoid.
    const k = (i + 0.5) / n, y = 1 - 1.2 * k, flat = sqrt(max(0, 1 - y * y)), g = phase + i * turn
    const at = core(polar(g, flat * R, y * H).add(polar(rng() * tau, 0.02 * rng())).normalize())
    lobes.push({ at, r: m.width * (0.82 + 0.5 * rng()), high: 0.031 + 0.024 * rng(), tone: 0.35 + 0.35 * rng(), spin: rng() * tau })
  }
  // The skin above a point of the core, and how far lobe i lies beneath it.
  const soft = 0.0045
  const skin = (p, i, near) => {
    let sum = 0, own = 0, tone = 0
    for (const o of near) {
      const e = Math.exp((o.high * (1 - 1.05 * p.distanceToSquared(o.at) / (o.r * o.r))) / soft)
      sum += e
      tone += e * o.tone
      if (o === lobes[i]) own = e
    }
    return [soft * Math.log(sum), soft * Math.log(sum / own), tone / sum]
  }
  const place = (i, near) => {
    const { at, spin } = lobes[i], ring = frame(facing(at)), x1 = ring(spin), z1 = ring(spin + pi / 2)
    return (x, y) => {
      const p = core(shift(at, x1, x).addScaledVector(z1, y).normalize()), [top, under, tone] = skin(p, i, near)
      const q = shift(p, facing(p), top - 0.3 * under)
      q.y = max(0, q.y + low)
      return [q, under, tone]
    }
  }
  const red = colour('#96504f'), rust = colour('#8a5a45'), straw = colour('#d8b878')
  for (let i = 0; i < n; i++) {
    const o = lobes[i], near = lobes.filter((x) => x.at.distanceTo(o.at) < 0.26), half = 0.082, spot = place(i, near)
    b.patch(8, 8, 3, (u, t) => {
      const [p, under, tone] = spot((2 * u - 1) * half, (2 * t - 1) * half)
      return [p, shade(mix(base, accent, tone), 1.06 - 0.2 * min(1, under / 0.02))]
    }, { minRows: 3, minCols: 3 })
    // Dull red flower heads sit in loose drifts on a few of the lobes.
    const heads = i % 11 === 2 ? 16 : i % 7 === 5 ? 3 : 0
    for (let k = 0; k < heads; k++) {
      const a = k * turn + i, q = 0.07 * rng(), [at, under] = spot(q * cos(a) + 0.01 * random(), q * sin(a) + 0.01 * random())
      if (at.y < 0.04 || under > 0.004) continue
      const axis = facing(shift(at, up, -low)), ring = frame(axis), r = 0.0048
      b.bead(at, r * 0.75, r * 0.6, k % 3 ? red : rust, { axis, rows: 2, cols: 5, fine: true })
      for (let j = 0; j < 6; j++)
        hair(b, (t) => shift(at, ring(j * turn + k), r * (0.2 + 0.85 * t)).addScaledVector(axis, r * (0.35 + 0.75 * t)), 0.0021, j % 3 ? red : straw, { rows: 1, taper: 0.4, tile: 2, flutter: true })
    }
  }
}
// Close packed rosettes, about five millimetres wide: soft woolly tufts with
// a slightly darker heart.
export function woolRosettes(seed) {
  const n = 30, hash = (x, y, k) => { const s = sin(x * 127.1 + y * 311.7 + k * 74.7 + seed) * 43758.5453; return s - floor(s) }
  const px = new Float32Array((n + 2) * (n + 2) * 2)
  for (let y = 0; y < n + 2; y++) for (let x = 0; x < n + 2; x++) {
    const k = 2 * (y * (n + 2) + x)
    px[k] = x + 0.5 * (y % 2) + 0.5 * (hash(x, y, 1) - 0.5)
    px[k + 1] = y + 0.5 + 0.5 * (hash(x, y, 2) - 0.5)
  }
  return (u, v) => {
    const X = u * n + 1, Y = v * n + 1, cx = floor(X), cy = floor(Y)
    let a = 9, b = 9
    for (let y = max(0, cy - 2); y <= min(n + 1, cy + 2); y++) for (let x = max(0, cx - 2); x <= min(n + 1, cx + 2); x++) {
      const k = 2 * (y * (n + 2) + x), d = sqrt((px[k] - X) ** 2 + (px[k + 1] - Y) ** 2)
      if (d < a) { b = a; a = d } else if (d < b) b = d
    }
    const seam = min(1, (b - a) * 2.2), pit = max(0, 1 - a * 3.6)
    return [0.85 + 0.11 * seam - 0.09 * pit, 0.4 + 0.17 * seam - 0.07 * pit]
  }
}

// South Island edelweiss: a mat of tiny silver rosettes under woolly stars.
function grandiceps(b) {
  const { base, phase, rng, random, m } = b, cream = lit(mix(b.accent, colour('#fbf6dc'), 0.7)), R = 0.135
  // The upright inner leaves show their shaded backs, so they start out cooler.
  const cool = mix(base, colour('#9cc4e2').multiplyScalar(1.2), 0.46)
  const floorAt = (a, q) => 0.013 * (1 - q ** 3) + 0.003 * sin(5 * q * cos(a) + phase) * (1 - q)
  // Old shoots and shade fill the gaps below the rosettes.
  b.patch(4, 22, 3, (u, t) => {
    const a = u * tau, q = 1 - t
    return [polar(a, R * q * (1 + 0.05 * sin(3 * a + phase)), floorAt(a, q)), shade(mix(base, colour('#8d8f7c'), 0.4), 0.62 + 0.1 * t)]
  }, { wrap: true, minCols: 10 })
  const leaf = (at, axis, d, len, tilt, tint, k) =>
    sheet(b, at, d, len, len * 0.36, tint, { axis, from: tilt, to: tilt + 0.42, narrow: 0.62, widest: 0.6, tip: 0.42, cup: 0.3, rows: 3, cols: 2, light: [0.78, 1.1], rib: 0, flutter: k % 4 === 0 })
  for (let i = 0; i < m.count; i++) {
    const q = sqrt((i + 0.4) / m.count), a = phase + i * turn, at = polar(a + 0.04 * random(), R * q, floorAt(a, q) - 0.001)
    const axis = polar(a, 0.6 * q ** 2 + 0.12 * random(), 1).normalize(), ring = frame(axis), size = m.width * (0.75 + 0.45 * rng()), tint = b.varied(base, 0.22), n = 11
    const high = size * (0.35 + 0.4 * rng())
    for (let k = 0; k < n; k++) {
      const t = k / (n - 1)
      leaf(shift(at, axis, high * t), axis, ring(k * turn + i), size * (1 - 0.5 * t), 1.3 - 1.1 * t, mix(tint, cool, t), k)
    }
  }
  for (let i = 0; i < 15; i++) {
    const a = phase + 0.5 + i * turn, q = sqrt((i + 0.4) / 15), h = 0.026 + 0.016 * rng(), foot = polar(a, R * 0.88 * q, 0.004), top = polar(a, R * 0.98 * q, h + floorAt(a, q))
    const path = petiole(b, foot, top, 0.0021, mix(base, back, 0.4), { bow: 0.05, taper: 0.95, rows: 4, cols: 5 })
    const axis = polar(a, 0.5 * q, 1).add(polar(1.3, 0.3)).normalize(), ring = frame(axis), r = 0.0165 * (0.85 + 0.3 * rng()), n = 7 + floor(4 * rng())
    for (let k = 0; k < 9; k++) leaf(path(0.25 + 0.08 * k), up, polar(k * turn + i), 0.0085, 0.75, mix(base, back, 0.25), k)
    // Thick felted bracts: a rounded section, a blunt end and uneven lengths.
    for (let k = 0; k < n; k++) {
      const g = (k * tau) / n + 0.22 * random(), dir = ring(g).addScaledVector(axis, 0.08 + 0.2 * random()).normalize(), root = shift(top, ring(g), r * 0.22), len = r * (0.55 + 0.45 * rng()), wide = r * (0.25 + 0.05 * rng()), thick = r * 0.25
      pulp(b, root, dir, len, wide, thick, cream, { face: axis, rows: 6, cols: 8, keel: 0, neck: 0.85, tile: 2, bend: -0.12, shape: (t) => (0.84 + 0.24 * t) * sqrt(max(0, 1 - t ** 6)), paint: (t, x, c) => shade(c, 0.98 + 0.05 * t) })
    }
    // Separate small flower heads, each a cushion of its own.
    const heads = 9 + floor(4 * rng()), dark = colour('#a5761c')
    b.bead(shift(top, axis, r * 0.02), r * 0.44, r * 0.12, mix(dark, cream, 0.3), { axis, rows: 4, cols: 9 })
    for (let k = 0; k < heads; k++) {
      const s = sqrt((k + 0.3) / heads), size = r * (0.115 + 0.02 * rng()), c = shift(top, ring(k * turn), r * 0.42 * s).addScaledVector(axis, r * (0.24 - 0.12 * s * s))
      const lean = shift(axis, ring(k * turn), 0.5 * s).normalize(), rim = frame(lean), yellow = b.varied(colour('#f0b51e'), 0.35)
      b.bead(c, size, size * 0.9, yellow, { axis: lean, rows: 4, cols: 7, fine: k % 2 === 1, paint: (t, x, col) => mix(dark, col, clamp(2.4 * t - 0.5)) })
      for (let j = 0; j < 9; j++) {
        const d = rim(j * turn + k).multiplyScalar(0.95 * sqrt((j + 0.3) / 9)).add(lean).normalize()
        hair(b, (t) => shift(c, d, size * (0.8 + 0.55 * t)), size * 0.42, j % 3 ? colour('#ffd23a') : colour('#e9a41c'), { rows: 1, taper: 0.2, tile: 2 })
      }
    }
  }
}

// Kakaha: long keeled leaves with silver ribs arch out of a woolly crown.
function fragrans(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const silver = colour('#d5dcc4'), under = colour('#b2dcc4').multiplyScalar(1.3)
  for (let i = 0; i < m.count; i++) {
    const q = (i + 0.5) / m.count, a = phase + i * turn, len = 2.05 * (0.7 + 0.32 * rng()) * (1 - 0.2 * (1 - q) ** 2), from = 0.03 + 0.4 * q + 0.05 * random()
    // Leaves rise steeply first, and the weight of the blade bends the outer half.
    const rows = 15, cols = 6, bend = 1.3 + 1.05 * rng() * (0.6 + 0.4 * q), sway = 0.35 * random(), out = polar(a), across = polar(a + pi / 2), mid = [], tilt = []
    let x = 0, y = 0
    for (let k = 0; k <= rows; k++) {
      const s = k / rows, g = from + bend * s ** 1.9
      mid.push(polar(a, 0.085 * sqrt(q) + x, y).addScaledVector(across, 0.12 * sway * len * s * s))
      tilt.push(g)
      x += (sin(g) * len) / rows
      y += (cos(g) * len) / rows
    }
    const w = m.width * (0.8 + 0.3 * rng()), tint = b.varied(base, 0.2)
    // The green face, then the silver one just beneath it.
    for (const below of [0, 1])
      b.patch(rows, cols, 1, (u, t, j, i) => {
        const X = 2 * u - 1, e = abs(X), half = w * min(1, 0.7 + 2.4 * t) * (1 - max(0, (t - 0.35) / 0.65) ** 1.9) ** 0.9 + 0.0006, roll = sway * t * t
        const lift = half * (0.45 * e + (i === 1 || i === 5 ? 0.09 : 0)) - 0.0022 * below, g = tilt[j]
        const c = shade(below ? under : tint, 0.84 + 0.24 * sqrt(t))
        // A deep keel with a raised, pale rib on either side of it.
        if (!below) c.lerp(silver, (i === 3 ? 0.3 : i === 1 || i === 5 ? 0.4 : 0.05) * (1 - 0.35 * t) + 0.55 * max(0, 1 - 7 * t))
        return [shift(mid[j], across, half * X * cos(roll)).addScaledVector(out, -lift * cos(g)).addScaledVector(up, lift * sin(g) + half * X * sin(roll)), c]
      }, { minRows: 6, minCols: 2, flutter: true })
  }
  const ripe = accent, unripe = colour('#3f5a2a')
  for (let i = 0; i < 4; i++) {
    const a = phase + 0.4 + (i * tau) / 4, top = polar(a, 0.44, 0.74), path = petiole(b, polar(a, 0.05), top, 0.013, mix(base, silver, 0.5), { bow: 0.05, rows: 7, cols: 7 })
    for (let k = 0; k < 9; k++) {
      const at = path(0.5 + 0.06 * k), g = a + k * turn, long = 0.21 - 0.012 * k, end = shift(at, polar(g, long * 0.75, long * 0.75), 1)
      b.stem(at, end, 0.0034, 0.0022, mix(base, silver, 0.35), { cols: 5 })
      for (let j = 0; j < 17; j++) {
        const s = 0.16 + (0.86 * j) / 17, d = polar(j * turn, 1, 0.4), c = shift(mix(at, end, s), d.normalize(), 0.0125), glow = (j * 7 + k * 3) % 10 < 7
        b.bead(c, 0.0095, 0.0098, glow ? b.varied(ripe, 0.3) : unripe, { axis: d, rows: 4, cols: 6, minCols: 4 })
      }
    }
  }
}

// Snow gentian: one dark stem and a rounded head of white, green-hearted cups.
function corymbifera(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const bronze = colour('#9a5a34'), dark = colour('#4e2b2c'), leafTint = (t, x, c) => mix(c, bronze, 0.12 + 0.35 * abs(x) ** 4 + 0.45 * t ** 4)
  for (let i = 0; i < m.count; i++) {
    const q = 1 - i / m.count, a = phase + i * turn, len = 0.085 * (0.75 + 0.35 * rng())
    strap(b, polar(a, 0.006, 0.012 * (1 - q)), a, len, 0.0105, base, 0.45 + 0.55 * q, 1.45 + 0.35 * q, { narrow: 0.42, widest: 0.62, tip: 0.72, rows: 8, cols: 4, fold: 0.3, paint: leafTint, twist: 0.2 * random() })
  }
  const h = 0.2, path = (t) => polar(phase, 0.008 * sin(3 * t), 0.005 + h * t)
  b.sweep(path, (t) => 0.0046 - 0.001 * t, dark, { rows: 8, cols: 8 })
  for (let k = 0; k < 5; k++)
    for (const s of [0, pi]) {
      const t = 0.2 + 0.185 * k, len = 0.058 - 0.005 * k
      strap(b, path(t), phase + k * 1.57 + s, len, len * 0.14, base, 0.35, 1.15, { narrow: 0.75, widest: 0.4, tip: 0.85, rows: 6, cols: 4, paint: leafTint })
    }
  const n = 54, green = colour('#c4d768')
  const hub = path(0.93)
  for (let k = 0; k < n; k++) {
    // Branches rise from the upper leaf pairs and end on one broad dome.
    const q = sqrt((k + 0.3) / n), a = phase + k * turn, R = 0.06, at = polar(a, R * q * 1.02, 0.262 - 0.075 * q ** 2.4 + 0.01 * random())
    const from = shift(hub, polar(a, 0.003, -0.05 * q - 0.004), 1), joint = shift(at, polar(a, 0.35 * q, 1).normalize(), -0.017)
    if (k % 2 === 0) b.stem(from, joint, 0.0016, 0.0011, mix(dark, base, 0.4), { cols: 4 })
    else hair(b, line(from, joint), 0.0024, mix(dark, base, 0.55), { rows: 1, taper: 0.3 })
    const axis = polar(a + 0.25 * random(), 0.95 * q, 1).add(polar(1.3, 0.24)).normalize(), dir = frame(axis)
    // The calyx keeps every cup on its stalk.
    b.sweep((t) => shift(joint, axis, 0.009 * t), (t) => 0.0013 + 0.0032 * t, mix(base, bronze, 0.3), { rows: 2, cols: 6, tile: 0 })
    for (let j = 0; j < 5; j++) sheet(b, shift(joint, axis, 0.005), dir(j * tau / 5 + k), 0.011, 0.0021, mix(base, bronze, 0.25), { axis, from: 0.35, to: 0.5, tip: 1, rows: 3, cols: 2, tile: 0, fine: j % 2 === 1 })
    const cup = shift(joint, axis, 0.006)
    if (k % 9 === 7) {
      b.bead(shift(cup, axis, 0.007), 0.0042, 0.0095, accent, { axis, rows: 5, cols: 8, tile: 2, shape: (z, x) => 1 + 0.08 * cos(5 * x) })
      continue
    }
    const spin = rng() * tau, r = 0.0152 + 0.002 * rng()
    for (let j = 0; j < 5; j++)
      sheet(b, cup, dir(spin + (j * tau) / 5), r * 1.3, r * 0.5, accent, { axis, tile: 2, from: 0.3, to: 1.28 + 0.16 * random(), narrow: 0.4, widest: 0.66, tip: 0.44, cup: 0.3, rows: 6, cols: 4, minRows: 3, light: [0.96, 1.05], paint: (t, x, c) => mix(rimmed(t, x, c), green, 0.85 * max(0, 1 - 1.9 * t)) })
    b.stem(cup, shift(cup, axis, r * 0.85), 0.0014, 0.0011, green, { cols: 5, fine: true })
    for (let j = 0; j < 5; j++) {
      const d = dir(spin + ((j + 0.5) * tau) / 5), tip = shift(cup, axis, r * 0.88).addScaledVector(d, r * 0.36)
      hair(b, line(shift(cup, axis, r * 0.2), tip), 0.0008, green, { rows: 1, taper: 0 })
      hair(b, (t) => shift(tip, axis, 0.0022 * (t - 0.4)), 0.0014, colour('#57504a'), { rows: 1, taper: 0.2 })
    }
  }
}

// Campbell Island daisy: huge corrugated leaves pressed to the ground.
function speciosum(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const ribs = 15, pale = mix(base, felt, 0.4), plum = colour('#4a1838')
  for (let i = 0; i < m.count; i++) {
    const q = 1 - i / m.count, a = phase + i * turn, len = m.width * (0.38 + 0.66 * q ** 0.7) * (0.94 + 0.12 * rng())
    const from = 0.42 + 0.92 * q ** 0.6, crest = (x) => abs(sin((ribs * pi * (x + 1)) / 2))
    sheet(b, polar(a, 0.02, 0.035 + 0.05 * (1 - q)), a, len, len * 0.4, base, {
      from, to: from + 0.3 + 0.1 * random(), narrow: 0.3, widest: 0.62, tip: 0.5, fold: 0.1, cup: 0.05, wave: 0.09, waves: 1.5, rows: 13, cols: ribs * 4, minRows: 5, minCols: 30, light: [0.9, 1.06], rib: 0, flutter: true,
      relief: (t, x) => 0.05 * crest(x) * sin(pi * min(1, t + 0.03)) ** 0.4,
      paint: (t, x, c) => shade(mix(c, pale, 0.16 * crest(x) + (abs(x) > 0.96 || t === 1 ? 0.3 : 0)), 0.7 + 0.4 * crest(x)),
    })
  }
  for (let i = 0; i < 6; i++) {
    const a = phase + 0.9 + i * turn, h = 0.31 + 0.1 * rng(), top = polar(a, 0.1 + 0.14 * sqrt(i / 6), h)
    const path = petiole(b, polar(a, 0.03, 0.04), top, 0.0095, pale, { bow: 0.05, taper: 0.7, rows: 8, cols: 7 })
    for (let k = 0; k < 4; k++) sheet(b, path(0.25 + 0.13 * k), a + k * turn, 0.1 - 0.012 * k, 0.017, mix(base, pale, 0.4), { from: 0.3, to: 1.1, tip: 0.8, rows: 6, cols: 4, flutter: true })
    const n = 11
    for (let k = 0; k < n; k++) {
      const t = 0.7 + (0.3 * k) / (n - 1), g = a + k * turn, reach = k === n - 1 ? 0.004 : 0.055 - 0.028 * (k / n), at = path(t)
      const end = shift(at, polar(g, reach, 0.02 + 0.55 * reach), 1)
      b.stem(at, end, 0.0032, 0.0028, pale, { cols: 5 })
      sheet(b, at, g, 0.05, 0.007, mix(base, pale, 0.5), { from: 0.6, to: 1.3, tip: 0.9, rows: 4, cols: 2 })
      const axis = polar(g, 1.1 * (1 - k / n) + 0.1, 0.75).normalize()
      daisy(b, shift(end, axis, 0.005), axis, 0.027 + 0.004 * rng(), { rays: 26, width: 0.085, tint: mix(accent, colour('#e3b9ea'), 0.45 * rng()), disc: colour('#7a2a58'), heart: plum, size: 0.34, dome: 0.13, rows: 2, cols: 2, florets: 22, bract: pale, rise: 0.2, droop: 0.12 })
    }
  }
}

// Ross lily: dark recurved straps and stout golden cylinders.
function rossii(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const crowns = 4, stalk = mix(base, colour('#a9c45c'), 0.45)
  for (let i = 0; i < m.count; i++) {
    const k = i % crowns, c = polar(phase + k * turn, k ? 0.12 : 0), a = phase + k + floor(i / crowns) * turn, q = 1 - i / m.count, from = 0.22 + 0.62 * q + 0.08 * random()
    strap(b, shift(c, polar(a), 0.018), a, 0.43 * (0.75 + 0.35 * rng()), m.width * (0.85 + 0.3 * rng()), base, from, from + 1.15 + 0.65 * rng() + 0.3 * (1 - q), {
      narrow: 0.95, widest: 0.2, tip: 1, fold: 0.42, rows: 12, cols: 6, light: [0.84, 1.08], rib: 0.2, twist: 0.3 * random(),
    })
  }
  for (let i = 0; i < 10; i++) {
    const c = polar(phase + (i % crowns) * turn, i % crowns ? 0.12 : 0), a = phase + 0.5 + i * turn, h = 0.25 + 0.1 * rng()
    const from = shift(c, polar(a, 0.015), 1), top = shift(c, polar(a, 0.06 + 0.1 * rng(), h), 1), axis = top.clone().sub(from).normalize(), ring = frame(axis)
    petiole(b, from, top, 0.0085, stalk, { bow: 0.01, taper: 0.9, rows: 5, cols: 8 })
    const L = 0.085 + 0.045 * rng(), R = 0.026 + 0.005 * rng(), n = 170
    b.sweep((t) => shift(top, axis, L * t), (t) => R * 0.72 * sqrt(max(0.02, 1 - t ** 4)), shade(accent, 0.62), { rows: 7, cols: 9 })
    for (let k = 0; k < n; k++) {
      const t = (k + 0.5) / n, w = min(1, 0.6 + 5 * t) * sqrt(max(0, 1 - t ** 3.4)), g = k * turn
      const d = shift(ring(g), axis, 0.15 + 1.7 * t ** 7).normalize(), at = shift(top, axis, L * t).addScaledVector(ring(g), R * 0.7 * w)
      const bud = t > 0.86, tint = shade(mix(accent, colour('#ffd32e'), 0.7 * rng()), 0.92 + 0.2 * rng())
      if (bud) { b.bead(shift(at, d, 0.003), 0.0027, 0.0042, mix(tint, colour('#b8b534'), 0.5), { axis: d, rows: 3, cols: 5, fine: k % 2 === 1, tile: 2 }); continue }
      // Six-pointed stars with the stamens standing clear of the tepals.
      const face = frame(d), tip = shift(at, d, 0.004 + 0.004 * w)
      b.patch(1, 12, 2, (u, s, j, q) => [shift(s ? tip : at, face(u * tau + k), s ? (q % 2 ? 0.0034 : 0.0082) : 0.0006).addScaledVector(d, s && q % 2 === 0 ? 0.0022 : 0), s ? shade(tint, q % 2 ? 0.8 : 1.12) : shade(accent, 0.55)], { wrap: true, minCols: 6 })
      for (let j = 0; j < 3; j++) hair(b, (s) => shift(at, d, 0.003 + 0.0105 * s).addScaledVector(face(j * 2.1 + k), 0.0045 * s), 0.0017, colour('#ffdc3c'), { rows: 1, taper: 0, tile: 2 })
    }
  }
}

// Mountain foxglove: scalloped, quilted leaves and tiers of white flowers.
function macrophylla(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const stalk = mix(base, colour('#a8a25c'), 0.45), lemon = colour('#f3d64a')
  const scallop = (at, a, len, from, to, k = 0.44) =>
    sheet(b, at, a, len, len * k, base, {
      from, to, narrow: 0.45, widest: 0.5, tip: 0.5, back: 0.05, tooth: 0.08, bite: 6, rows: 18, cols: 8, minRows: 7, minCols: 4, cup: 0.08, fold: 0.14, wave: 0.02, flutter: true, rib: 0.12,
      relief: (t, x) => 0.045 * sin(pi * (t * 9 - 2.2 * abs(x))) * (1 - abs(x)) ** 0.5 * min(1, 4 * abs(x) + 0.2),
      paint: (t, x, c) => shade(c, 0.94 + 0.16 * sin(pi * (t * 9 - 2.2 * abs(x)))),
    })
  for (let i = 0; i < m.count; i++) {
    const q = sqrt((i + 0.4) / m.count), a = phase + i * turn, len = m.width * (0.72 + 0.45 * rng()), at = polar(a, 0.035 + 0.115 * q, 0.055 - 0.035 * q + 0.022 * rng())
    petiole(b, polar(a, 0.02 + 0.03 * q), at, 0.0021, stalk, { bow: 0.12, rows: 4, cols: 5 })
    const from = 0.75 + 0.45 * q + 0.15 * random()
    scallop(at, a + 0.5 * random(), len, from, from + 0.5)
  }
  for (let i = 0; i < 4; i++) {
    const a = phase + 0.7 + i * turn, h = 0.3 - 0.034 * i, foot = polar(a, 0.03 + 0.03 * sqrt(i)), path = (t) => shift(foot, polar(a + 0.6 * t, 0.045 * t, h * t), 1)
    b.sweep(path, (t) => 0.0025 - 0.0008 * t, stalk, { rows: 9, cols: 6 })
    for (let k = 0; k < 3; k++) {
      const t = 0.42 + 0.27 * k, at = path(min(1, t + 0.04)), n = k === 2 ? 5 : 4
      for (let j = 0; j < 3; j++) scallop(at, a + k + (j * tau) / 3, 0.036 - 0.009 * k, 1, 1.6, 0.36)
      if (!k && i % 2) continue
      for (let j = 0; j < n; j++) {
        const g = a + 0.5 + k + (j * tau) / n + 0.3 * random(), end = shift(at, polar(g, 0.03 + 0.012 * rng(), 0.034 + 0.014 * rng()), 1)
        petiole(b, at, end, 0.0009, stalk, { bow: 0.12, taper: 0.9, rows: 4, cols: 4 })
        const axis = polar(g, 1, 0.12 + 0.35 * rng()).normalize(), ring = frame(axis)
        for (let e = 0; e < 5; e++) sheet(b, end, ring((e * tau) / 5), 0.0075, 0.0017, stalk, { axis, from: 0.25, to: 0.45, tip: 0.8, rows: 3, cols: 2, tile: 0, fine: true })
        if (k === 2 && j === n - 1) { b.bead(shift(end, axis, 0.004), 0.0032, 0.0048, mix(accent, stalk, 0.35), { axis, rows: 4, cols: 6 }); continue }
        // A short tube opens into five broad lobes, the lower three longest.
        const r = 0.0135 + 0.0015 * rng()
        b.sweep((s) => shift(end, axis, 0.0068 * s), (s) => 0.0014 + 0.0018 * s, mix(accent, lemon, 0.2), { rows: 2, cols: 8, tile: 2 })
        const mouth = shift(end, axis, 0.0062), down = up.clone().addScaledVector(axis, -up.dot(axis)).normalize().negate(), side = down.clone().cross(axis)
        for (let e = 0; e < 5; e++) {
          const ang = (e * tau) / 5, dir = down.clone().multiplyScalar(cos(ang)).addScaledVector(side, sin(ang)), low = cos(ang) > 0
          sheet(b, shift(mouth, dir, 0.0016), dir, r * (low ? 1 : 0.82), r * 0.42, accent, { axis, tile: 2, from: 0.85, to: 1.5, narrow: 0.42, widest: 0.68, tip: 0.36, cup: 0.15, rows: 5, cols: 4, light: [0.98, 1.06], paint: (s, x, c) => mix(rimmed(s, x, c), lemon, max(0, (low ? 0.9 : 0.55) - 2.4 * s)) })
        }
        b.bead(shift(mouth, axis, 0.0006), 0.0026, 0.0012, colour('#c7a92e'), { axis, rows: 2, cols: 6, fine: true })
        stamens(b, mouth, axis, 4, 0.0022, 0.0042, lemon, { anther: colour('#e0b23a'), width: 0.0005 })
      }
    }
  }
}

// New Zealand harebell: flat tufts of spoon leaves and one pale bell a stem.
function albomarginata(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const wine = colour('#8d5a3c'), veinTint = colour('#8f9be0'), tufts = 6
  for (let i = 0; i < tufts; i++) {
    const c = polar(phase + i * turn, 0.052 * sqrt(i))
    for (let k = 0; k < m.count; k++) {
      const q = 1 - k / m.count, a = i + k * turn, len = 0.026 * (0.72 + 0.45 * rng())
      sheet(b, shift(c, polar(a), 0.002), a, len, len * 0.17, base, { from: 0.55 + 0.6 * q, to: 1.3 + 0.35 * q, narrow: 0.32, widest: 0.7, tip: 0.55, cup: 0.25, rows: 6, cols: 4, flutter: true, paint: (t, x, col) => mix(col, felt, abs(x) > 0.9 && t > 0.3 ? 0.5 : 0) })
    }
  }
  for (let i = 0; i < 15; i++) {
    const c = polar(phase + (i % tufts) * turn, 0.052 * sqrt(i % tufts)), a = phase + 0.4 + i * turn, h = 0.105 + 0.055 * rng(), nod = i % 5 === 4
    const path = (t) => shift(c, polar(a, 0.035 * t * t + 0.004, h * t - (nod ? 0.014 * max(0, t - 0.86) * 7 : 0)), 1)
    b.sweep(path, (t) => 0.0007 - 0.0002 * t, mix(base, wine, 0.55), { rows: 9, cols: 4, minRows: 4 })
    for (let k = 0; k < 3; k++) sheet(b, path(0.1 + 0.11 * k), a + k * turn, 0.013, 0.0015, base, { from: 0.3, to: 1, tip: 0.9, rows: 4, cols: 2 })
    const top = path(1), axis = (nod ? polar(a, 0.7, -0.8) : polar(a, 0.65, 0.8).add(polar(1.3, 0.3))).normalize(), ring = frame(axis)
    b.bead(shift(top, axis, 0.0015), 0.0018, 0.0032, mix(base, wine, 0.3), { axis, rows: 4, cols: 7, tile: 0 })
    for (let k = 0; k < 5; k++) sheet(b, shift(top, axis, 0.0035), ring((k * tau) / 5), 0.0048, 0.0008, base, { axis, from: 0.4, to: 0.7, tip: 1, rows: 2, cols: 2, tile: 0, fine: true })
    if (i % 7 === 6) {
      b.bead(shift(top, axis, 0.007), 0.0022, 0.005, accent, { axis, rows: 4, cols: 7, tile: 2 })
      continue
    }
    const r = 0.0145 + 0.002 * rng(), hue = mix(accent, white, 0.5 * rng())
    limb(b, shift(top, axis, 0.0035), axis, r * (nod ? 0.8 : 1), { cut: 0.68, round: 0.72, depth: nod ? 1.1 : 0.52, curl: nod ? 0 : 0.34, bell: 0.95, rows: 7, seg: 6, throat: colour('#eef0c8'), mid: hue, rim: mix(hue, white, 0.35), vein: veinTint, veinAt: 0.42, tube: 0.13 })
    b.stem(shift(top, axis, 0.003), shift(top, axis, 0.0095), 0.0006, 0.0008, white, { cols: 4, fine: true })
    for (let k = 0; k < 3; k++) hair(b, (t) => shift(top, axis, 0.0093 + 0.0012 * t).addScaledVector(ring(k * 2.1), 0.002 * t), 0.0011, colour('#f4eec0'), { rows: 1, taper: 0.2, tile: 2 })
  }
}

// Woodrose: a leafless parasite. Scaly buds break the soil above a warty
// tuber and open around a crowd of pale flower spikes.
function taylorii(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const dark = colour('#3b211d'), cream = colour('#e9d6b4'), pink = colour('#c98d86')
  // The warty tuber swells just above the soil.
  for (let i = 0; i < 6; i++) {
    const a = phase + i * turn, r = 0.034 + 0.016 * rng(), at = polar(a, 0.062 * sqrt(i / 5)), high = 0.013 + 0.007 * rng(), tint = mix(colour('#4b362a'), base, 0.2 * rng())
    b.patch(6, 18, 3, (u, t) => {
      const g = u * tau, wart = sin(5 * g + i + 9 * t) * sin(7 * t * pi + 3 * g)
      return [shift(at, polar(g, r * t * (1 + 0.07 * sin(3 * g + i))), 1).addScaledVector(up, high * sqrt(max(0, 1 - t ** 2.4)) * (1 + 0.16 * wart)), shade(tint, 1 - 0.3 * t + 0.3 * wart)]
    }, { wrap: true, minRows: 3, minCols: 7 })
  }
  for (let i = 0; i < m.count; i++) {
    const a = phase + i * turn, q = sqrt((i + 0.15) / m.count), size = m.width * (0.72 + 0.5 * rng()) * (1.1 - 0.25 * q), at = polar(a, 0.1 * q, 0.006), axis = polar(a, 0.5 * q, 1).normalize(), ring = frame(axis)
    const open = i % 3 === 0 ? 0 : i % 3 === 1 ? 0.55 : 1, h = size * 2.1, wide = size * (0.78 + 0.28 * open)
    // A short stock and a full body sit inside the overlapping scales.
    b.bead(shift(at, axis, h * 0.36), wide * 0.72, h * 0.42, mix(base, dark, 0.45), { axis, rows: 6, cols: 10, tile: 0 })
    const rows = 4, per = 8
    for (let k = 0; k < rows * per; k++) {
      const tier = floor(k / per), g = ((k % per) + 0.5 * (tier % 2)) * (tau / per) + 0.12 * random(), z = h * (0.02 + 0.13 * tier), f = tier / (rows - 1)
      const out = ring(g), root = shift(at, axis, z).addScaledVector(out, wide * (0.5 + 0.1 * sin(pi * f)))
      const lean = 0.42 - 0.12 * f, tint = b.varied(mix(base, accent, 0.12 + 0.75 * f * rng() + 0.15 * f), 0.5)
      sheet(b, root, out, h * (0.42 + 0.26 * f) * (0.9 + 0.2 * rng()), wide * 0.34, tint, {
        axis, from: lean + 0.12 * open, to: open ? lean - 0.35 + 0.95 * open * (0.5 + 0.5 * rng()) : -0.72 - 0.2 * f, narrow: 0.75, widest: 0.42, tip: 0.72, cup: -0.35, rows: 7, cols: 4, tile: 0, twist: 0.3 * random() * open, light: [0.8, 1.1], flutter: open > 0,
        // Dark veins and brown tips over the pink to straw ground.
        paint: (t, x, c) => mix(mix(c, cream, 0.6 * max(0, 1 - 2 * t)), dark, (abs(x) < 0.05 ? 0.62 : abs(x) > 0.95 ? 0.4 : 0.06) * min(1, 2 * t) + 0.5 * t ** 4),
      })
    }
    if (!open) continue
    const spikes = 17
    for (let k = 0; k < spikes; k++) {
      const s = sqrt((k + 0.4) / spikes), foot = shift(at, axis, h * 0.55).addScaledVector(ring(k * turn), wide * 0.5 * s), d = shift(axis, ring(k * turn), 0.35 * s).normalize()
      const L = h * (0.17 + 0.05 * rng()) * (1 - 0.25 * s), tint = mix(cream, pink, 0.65 * rng())
      b.bead(shift(foot, d, L), wide * 0.13, L, tint, { axis: d, rows: 7, cols: 7, minRows: 3, shape: (z, x) => 1 + 0.2 * sin(4 * x + 13 * z), paint: (t, x, c) => shade(c, 0.72 + 0.36 * (0.5 + 0.5 * sin(5 * x + 25 * t)) + 0.1 * t) })
    }
  }
}

// Marlborough rock daisy: broad leather leaves in rosettes at the shoot ends
// make a low mound. The felt shows below, along the rim and on the buds.
function insignis(b) {
  const { base, phase, rng, random, m } = b, accent = lit(b.accent)
  const wool = mix(back, colour('#c9bfa6'), 0.35), wood = colour('#8a7a66'), R = 0.4, H = 0.3
  const leather = (at, axis, d, len, tilt) => {
    // A leaf that would dip into the soil is held higher.
    for (let k = 0; k < 8; k++) if (at.y + (len + 0.02) * (sin(tilt + 0.2) * d.y + cos(tilt + 0.2) * axis.y) < 0.012) tilt -= 0.12
    const tint = b.varied(mix(base, colour('#7c8f45'), 0.35 * rng()), 0.22), w = len * (0.3 + 0.035 * rng())
    const shape = { axis, to: tilt + 0.3, from: tilt, twist: 0.22 * random(), narrow: 0.3, widest: 0.56, tip: 0.5, cup: 0.05, fold: 0.05, rows: 7, cols: 4, minRows: 4, flutter: true, rib: 0 }
    const foot = shift(at, d, 0.022 * sin(tilt)).addScaledVector(axis, 0.022 * cos(tilt))
    b.stem(at, foot, 0.0034, 0.003, wool, { cols: 5 })
    sheet(b, foot, d, len, w, tint, { ...shape, light: [0.9, 1.06], paint: (t, x, c) => mix(c, felt, abs(x) < 0.05 ? 0.3 * (1 - 0.8 * t) : 0) })
    // The felted underside is a little wider, which leaves a thin white margin.
    sheet(b, foot, d, len * 1.02, w * 1.045, back, { ...shape, relief: () => -0.045, light: [0.96, 1.06] })
  }
  for (let i = 0; i < m.count; i++) {
    const q = ((i + 0.3) / m.count) ** 0.4, a = phase + i * turn, end = polar(a, R * q, 0.05 + H * (1 - q ** 3) + 0.03 * random()), foot = polar(a, 0.05 * q)
    const path = (t) => mix(foot, end, t).addScaledVector(polar(a), 0.06 * q * sin(pi * t)).addScaledVector(up, 0.02 * sin(pi * t))
    b.sweep(path, (t) => 0.0075 - 0.003 * t, wood, { rows: 6, cols: 6, paint: (t, x, c) => mix(c, wool, clamp(3 * t - 1.8)) })
    const axis = polar(a, 1.25 * q ** 1.6, 1).normalize(), ring = frame(axis), n = 8, spin = rng() * tau
    for (let k = 0; k < n; k++) {
      const s = k / (n - 1)
      leather(shift(end, axis, -0.05 * (1 - s)), axis, ring(spin + k * turn), m.width * (0.9 + 0.2 * rng()) * (1 - 0.32 * s), 1.42 - 0.35 * s)
    }
    // Folded young leaves at the tip are still white all over.
    for (let k = 0; k < 3; k++)
      sheet(b, end, ring(spin + 1 + (k * tau) / 3), 0.034 + 0.01 * rng(), 0.0095, shade(back, 1.2), { axis, from: 0.35, to: 0.2, narrow: 0.6, widest: 0.5, tip: 0.6, cup: 0.7, rows: 4, cols: 2, rib: 0 })
    if (i % 2) continue
    const g = a + 0.8 * random(), head = shift(end, polar(g, 0.03 + 0.09 * q, 0.15 + 0.05 * rng()), 1)
    petiole(b, end, head, 0.0036, wool, { bow: 0.04, taper: 0.9, rows: 6, cols: 6 })
    const face = polar(g, 0.55, 1).add(polar(1.3, 0.35)).normalize()
    if (i % 8 === 4) {
      // Drumstick buds are covered in overlapping woolly scales.
      const r = 0.015, rim = frame(face), c = shift(head, face, r * 0.7)
      b.bead(c, r, r * 0.95, wool, { axis: face, rows: 6, cols: 10 })
      for (let k = 0; k < 44; k++) {
        const z = -0.8 + (1.75 * k) / 44, d = rim(k * turn).multiplyScalar(sqrt(max(0, 1 - z * z))).addScaledVector(face, z)
        sheet(b, shift(c, d, r * 0.9), shift(face, d, -face.dot(d)).normalize(), r * 0.5, r * 0.16, mix(wool, colour('#7d6a5c'), 0.35 * rng()), { axis: d.normalize(), from: 1.1, to: 1.7, tip: 0.8, rows: 2, cols: 2, tile: 0 })
      }
    } else daisy(b, shift(head, face, 0.008), face, 0.034 + 0.003 * rng(), { rays: 40, width: 0.058, tint: mix(accent, shade(back, 1.2), 0.2), disc: gold, heart: colour('#d07f12'), size: 0.4, dome: 0.14, bract: wool, florets: 60, rise: 0.12, droop: 0.12, layers: 2 })
  }
}

export const alpineForms = {
  alpineLyallii: lyallii,
  alpineHortensia: hortensia,
  alpineCirratum: cirratum,
  alpineIxioides: ixioides,
  alpineSemicordata: semicordata,
  alpineAurea: aurea,
  alpineEximia: eximia,
  alpineGrandiceps: grandiceps,
  alpineFragrans: fragrans,
  alpineCorymbifera: corymbifera,
  alpineSpeciosum: speciosum,
  alpineRossii: rossii,
  alpineMacrophylla: macrophylla,
  alpineAlbomarginata: albomarginata,
  alpineTaylorii: taylorii,
  alpineInsignis: insignis,
}
