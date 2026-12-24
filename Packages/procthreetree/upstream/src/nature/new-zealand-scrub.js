import { pi, tau, turn, origin, polar, up, shift, mix, shade, colour, clamp, v } from './brush.js'
import { frame } from '../plants/surfaces.js'
import { sheet } from './parts.js'

// Flax and native shrubs of New Zealand. Lengths are metres on the whole
// plant; the brush then fits the result to the chosen height.
const { sin, cos, abs, max, min, sqrt } = Math

// Batches copy every vertex, so the dense leaf grids share these points.
const at = v(),
  side = v(),
  face = v(),
  spot = v(),
  sag = v()

// A leaf along `dir`. The outline lists half widths from the stalk to the tip.
function leaf(b, root, dir, length, half, c, outline, opts = {}) {
  const { cols = 2, fold = 0.25, droop = 0.12, roll = 0, tile = 1, light = [0.72, 1.08], edge, minRows = 2, fine = false, wisp = false, tip = c } = opts
  const rows = outline.length - 1
  side.crossVectors(dir, up)
  if (side.lengthSq() < 1e-4) side.set(1, 0, 0)
  side.normalize()
  if (roll) side.applyAxisAngle(dir, roll)
  face.crossVectors(side, dir).normalize()
  const ax = side.x, ay = side.y, az = side.z, fx = face.x, fy = face.y, fz = face.z
  const ink = c.clone()
  b.patch(rows, cols, tile, (u, t, j) => {
    const x = 2 * u - 1,
      w = half * outline[j],
      lift = fold * w * abs(x)
    at.copy(root).addScaledVector(dir, length * t)
    at.x += ax * x * w + fx * lift
    at.y += ay * x * w + fy * lift - droop * length * t * t
    at.z += az * x * w + fz * lift
    // Low leaves rest on the ground, so the canes stay rooted in it.
    if (at.y < 0.004) at.y = 0.004
    ink.copy(c).lerp(tip, t)
    if (edge && abs(x) === 1) ink.lerp(edge, 0.7)
    return [at, ink.multiplyScalar((light[0] + (light[1] - light[0]) * sqrt(t)) * (x ? 1 : 1.12))]
  }, { minRows, fine, wisp, flutter: tile > 0 })
}

// A tapered twig through a curved path.
function twig(b, path, r0, r1, c, rows, cols, opts = {}) {
  b.sweep(path, (t) => r0 + (r1 - r0) * t, c, { rows, cols, minRows: min(2, rows), minCols: 3, ...opts })
}
const curve = (a, m, z) => (t) => {
  const s = 1 - t
  return v(
    s * s * a.x + 2 * s * t * m.x + t * t * z.x,
    s * s * a.y + 2 * s * t * m.y + t * t * z.y,
    s * s * a.z + 2 * s * t * m.z + t * t * z.z,
  )
}

// A dense bush. Shoot tips are spread through the whole volume of an uneven
// mound, from the heart to the rim and down to the ground, and every one is
// joined to the nearest branch below it. `deep` is 0 in the heart, 1 outside.
function mound(b, o) {
  const { rng, random, phase } = b
  const { height, wide, canes, forks, shoots, r, bark, rough = 0.16, belly = 0.36, foot = 0.1, crook = 0, sag: drop = 0.12, kink = 0, fine = 3 } = o
  const mid = height * belly, bark2 = shade(bark, 0.8)
  // Broad shoulders and hollows, so no two sides share an outline.
  const swell = (a, y) => 1 + rough * (0.6 * sin(2 * a + phase + 1.7 * y) + 0.55 * sin(3 * a - 2 * phase - 2.4 * y) + 0.4 * sin(5 * a + 3 * y))
  const spread = (i, n, deep, skew = 0) => {
    // Two thirds of the tips fill the taller upper part.
    const q = (i + 0.5) / n, y = q < 0.68 ? 1 - q / 0.68 : (0.68 - q) / 0.32, a = i * turn + phase + skew, ring = (1 - y * y) ** 0.42
    const k = swell(a, y) * deep, out = wide * ring * k
    return v(cos(a) * out, max(height * 0.04, mid + (y > 0 ? height - mid : mid) * y * k), sin(a) * out)
  }
  const spots = []
  const mark = (path, girth, n, from) => {
    for (let j = 0; j <= n; j++) {
      const t = from + ((1 - from) * j) / n
      spots.push({ p: path(t), r: girth * (1 - 0.6 * t) })
    }
  }
  // The cheapest joint is about one shoot away and not above the tip.
  const nearest = (tip, ideal = 0) => {
    let best = 1e9, pick
    for (const s of spots) {
      const cost = abs(s.p.distanceTo(tip) - ideal) + 0.9 * max(0, s.p.y - tip.y)
      if (cost < best) {
        best = cost
        pick = s
      }
    }
    return pick
  }
  const bent = (from, to, sway, waves) => {
    const len = from.distanceTo(to), axis = to.clone().sub(from).normalize(), ring = frame(axis), q = random() * pi
    const arc = curve(from, mix(from, to, 0.5).addScaledVector(up, -drop * len).addScaledVector(ring(q), sway * len * random()), to)
    if (!waves) return arc
    // Sharp elbows at even steps; the sweep places one row on each.
    const across = ring(q + 1)
    return (t) => {
      const x = t * waves, k = Math.floor(x), f = x - k
      const z = (h) => (h <= 0 || h >= waves ? 0 : h % 2 ? 1 : -1)
      return arc(t).addScaledVector(across, 0.32 * (len / waves) * (z(k) * (1 - f) + z(k + 1) * f))
    }
  }
  for (let i = 0; i < canes; i++) {
    const tip = spread(i, canes * 1.35, 0.62 + 0.12 * random()), root = polar(Math.atan2(tip.z, tip.x) + 0.5 * random(), foot * wide * sqrt((i + 0.4) / canes))
    const path = bent(root, tip, crook, kink && 6), girth = r * (0.75 + 0.4 * rng())
    twig(b, path, girth, girth * 0.36, bark, kink ? 6 : 8, 6, { minRows: 3 })
    mark(path, girth, 8, 0.12)
  }
  const n = canes * forks, wood = []
  for (let i = 0; i < n; i++) {
    const tip = spread(i, n, 0.5 + 0.34 * rng(), 1), s = nearest(tip)
    const path = bent(s.p, tip, crook, kink && 6), girth = min(s.r * 0.8, r * 0.5)
    twig(b, path, girth, girth * 0.4, bark, kink ? 6 : 5, 4, { fine: i % 2 === 1 })
    wood.push([path, girth])
  }
  for (const [path, girth] of wood) mark(path, girth, 6, 0.15)
  const ends = []
  for (let i = 0; i < shoots; i++) {
    const layer = (i * 0.7548776662 + 0.3) % 1, deep = 0.3 + 0.7 * sqrt(layer)
    const tip = spread(i, shoots, deep * (1 + 0.07 * random()), 2), s = nearest(tip, o.shoot), len = tip.distanceTo(s.p)
    const path = bent(s.p, tip, crook, 0), a = path(0.9)
    ends.push({
      path, length: max(len, 0.01), start: s.p, stop: tip, dir: tip.clone().sub(a).normalize(), k: i, deep: layer,
      draw: () => twig(b, path, min(s.r * 0.7, r * 0.2), r * 0.07, mix(bark2, o.green ?? bark, layer), 3, 3, { fine: i % fine > 0 }),
    })
  }
  return ends
}

const axisAt = (path, t) => path(min(1, t + 0.02)).sub(path(max(0, t - 0.02))).normalize()

// New Zealand flax. Leaves stand in flat, two-ranked fans; every blade is
// folded into a keel at the base and opens out towards the point.
function sword(b, root, plane, sign, tilt, bend, length, half, c, o) {
  const { margin, rows = 11, pow = 2.4, twist = 0 } = o
  const xs = [-1, -0.93, -0.5, 0, 0.5, 0.93, 1]
  const ca = cos(plane) * sign,
    sa = sin(plane) * sign
  // Points are integrated once per row, then each row spreads across them.
  let x = root.x, y = root.y, z = root.z
  const step = length / rows,
    ink = c.clone()
  let nx = 0, ny = 0, nz = 0, bx = 0, by = 0, bz = 0, w = 0, open = 0
  b.patch(rows, 6, 1, (u, t, j, i) => {
    if (!i) {
      const th = tilt + bend * t ** pow
      if (j) {
        const m = tilt + bend * (t - 0.5 / rows) ** pow
        x += step * sin(m) * ca
        z += step * sin(m) * sa
        y = max(0.012, y + step * cos(m))
      }
      const roll = twist * t
      const ux = -cos(th) * ca, uy = sin(th), uz = -cos(th) * sa
      bx = -sa * cos(roll) + ux * sin(roll)
      by = uy * sin(roll)
      bz = ca * cos(roll) + uz * sin(roll)
      nx = ux * cos(roll) + sa * sin(roll)
      ny = uy * cos(roll)
      nz = uz * cos(roll) - ca * sin(roll)
      w = half * (t < 0.62 ? 0.62 + 0.38 * sin((pi / 2) * (t / 0.62)) : max(0.015, 1 - ((t - 0.62) / 0.38) ** 1.75))
      // The two halves of the blade part from a tight fold to a shallow V.
      open = 1.38 - 1.12 * min(1, t * 1.9)
    }
    const q = xs[i], out = q * w * cos(open), rise = abs(q) * w * sin(open)
    at.set(x + bx * out + nx * rise, y + by * out + ny * rise, z + bz * out + nz * rise)
    ink.copy(c)
    if (t < 0.22) ink.lerp(o.sheath, 0.75 * (1 - t / 0.22))
    if (t > 0.94) ink.lerp(margin, 0.7)
    if (abs(q) === 1) ink.lerp(margin, 0.85)
    return [at, ink.multiplyScalar((0.66 + 0.4 * sqrt(t)) * (i === 3 ? 1.14 : 1))]
  }, { minRows: 4, minCols: 2, flutter: true })
}

function flax(b) {
  const { m, rng, random, phase, base, accent, sweep, bead, varied, close } = b
  const large = m.form === 'harakeke'
  const margin = colour(large ? '#7e3517' : '#7d5a22'),
    sheath = colour(large ? '#a08a5c' : '#a7a05c')
  const greens = large ? [base, colour('#58733a'), colour('#7c8d57'), colour('#6b8060')] : [base, colour('#7f9b3c'), colour('#93a848'), colour('#668a35')]
  const straw = colour('#a98f5f')
  const fans = m.count, foot = large ? 0.5 : 0.28
  const long = large ? 2.25 : 1.2, half = large ? 0.047 : 0.029
  for (let i = 0; i < fans; i++) {
    const a = phase + i * turn, q = sqrt((i + 0.25) / fans), r = foot * q
    const root = polar(a, r)
    // Outer fans lean away from the middle of the clump.
    const plane = a + (i % 3 ? 0.5 : 1.2) * random(), n = large ? 9 : 8
    for (let j = 0; j < n; j++) {
      const sign = j % 2 ? 1 : -1, age = (j + 0.5) / n
      const spread = (large ? 0.07 + 0.66 * age ** 1.3 : 0.1 + 0.72 * age ** 1.2) + 0.05 * random()
      const lean = 0.34 * q * sign * cos(a - plane)
      const tilt = spread + lean, old = age > 0.8 && rng() < 0.3
      const bend = large ? (rng() < 0.18 ? 1.5 + 0.8 * rng() : 0.12 + 0.5 * age * rng()) : 0.6 + 1.3 * age * (0.6 + 0.6 * rng())
      sword(b, shift(root, polar(plane), sign * 0.02 * age), plane + 0.14 * random(), sign, tilt, bend,
        long * (1 - 0.28 * age * age) * (0.86 + 0.2 * rng()), half * (0.85 + 0.25 * rng()), varied(old ? straw : greens[(i + j) % 4], 0.35),
        { margin, sheath, pow: large ? 3 : 1.9, twist: (large ? 0.5 : 0.7) * random(), rows: large ? 11 : 10 })
    }
  }
  const stems = large ? 6 : 4, wood = colour(large ? '#3b2423' : '#4d3a35'), bloomy = colour(large ? '#5a3a3c' : '#6a5468')
  const red = accent, rust = colour(large ? '#8e2416' : '#c0622c'), orange = colour('#f0912f')
  const black = colour(large ? '#2a1c18' : '#3c2a1e'), green = colour('#8f9a45')
  for (let i = 0; i < stems; i++) {
    const a = phase + 0.8 + i * turn, q = (i + 0.3) / stems
    const tall = (large ? 3.7 : 1.75) * (1 - 0.24 * q), lean = large ? 0.16 + 0.42 * q : 0.35 + 0.5 * q
    const root = polar(a, foot * 0.45 * q)
    const path = (t) => shift(root, polar(a), lean * (0.35 * t + 0.65 * t * t)).setY(tall * t)
    const r = large ? 0.017 : 0.0095
    sweep(path, (t) => r * (1.1 - 0.78 * t), wood, { rows: 10, cols: 7, minRows: 4, minCols: 4, paint: (t, s, c) => shade(mix(c, bloomy, 0.6 * t), 0.85 + 0.2 * t) })
    const pods = i % 2 === 1, from = large ? 0.6 : 0.5, arms = large ? 15 : 11
    const face = a + 0.4 * random()
    for (let j = 0; j < arms; j++) {
      const u = j / (arms - 1), t = from + (1 - from) * u * 0.97, start = path(t)
      const s = face + (j % 2 ? 1 : -1) * (1.15 + 0.4 * random()) + pi / 2
      const reach = (large ? 0.24 : 0.17) * (1 - 0.7 * u) * (0.85 + 0.3 * rng())
      const end = shift(start, polar(s), reach).addScaledVector(up, reach * (large ? 0.42 : 0.2))
      const arm = curve(start, mix(start, end, 0.55).addScaledVector(up, -0.12 * reach), end)
      twig(b, arm, r * 0.42 * (1 - 0.4 * u), r * 0.22, mix(wood, bloomy, 0.4), 3, 5)
      // A dry papery bract sits below each arm.
      if (j % 2 === 0) leaf(b, start, shift(polar(s), up, 0.9).normalize(), large ? 0.09 : 0.05, large ? 0.014 : 0.008, mix(wood, straw, 0.35), [0.6, 1, 0.7, 0.05], { cols: 1, tile: 1 })
      const n = pods ? (large ? 6 : 4) : large ? 9 : 7
      for (let k = 0; k < n * (1 - 0.45 * u); k++) {
        const w = 0.25 + (0.75 * (k + 0.5)) / n, seat = arm(w)
        const tip = shift(polar(s + 1.5 * random(), 0.55), up, 1).normalize()
        const joint = shift(seat, tip, large ? 0.014 : 0.01)
        twig(b, (x) => mix(seat, joint, x), 0.0022, 0.0022, wood, 1, 3, { fine: true, minRows: 1 })
        if (pods) {
          const l = (large ? 0.075 : 0.13) * (0.8 + 0.4 * rng()), c = mix(black, green, large ? 0.1 * rng() : 0.35 * rng())
          if (large) {
            const top = shift(joint, tip, l)
            sweep((x) => mix(joint, top, x), (x) => 0.0098 * sin(pi * min(0.995, 0.12 + 0.88 * x)) ** 0.6, c, { rows: 4, cols: 6, tile: 3, minRows: 2, sculpt: (p, o, x, z) => mix(o, p, 1 + 0.18 * cos(3 * z)) })
          } else {
            // Mountain flax pods hang down and twist like a corkscrew.
            const spin = tau * rng(), out = polar(s + random(), 1)
            sweep((x) => shift(joint, out, 0.05 * sin(1.7 * x) + 0.012 * sin(6 * x + spin)).addScaledVector(up, 0.02 * sin(pi * x) - l * x), (x) => 0.0088 * sin(pi * min(0.995, 0.1 + 0.9 * x)) ** 0.55, c, { rows: 7, cols: 6, tile: 3, minRows: 3, sculpt: (p, o, x, z) => mix(o, p, 1 + 0.32 * cos(3 * z + 9 * x)) })
          }
          continue
        }
        const l = (large ? 0.046 : 0.036) * (0.85 + 0.3 * rng()), young = u > 0.8 && k % 2
        const nod = shift(tip, polar(s), 0.35).normalize(), top = shift(joint, tip, l * 0.6).addScaledVector(nod, l * (young ? 0.1 : 0.4))
        const flower = curve(joint, shift(joint, tip, l * 0.45), top)
        const body = large ? red : green
        sweep(flower, (x) => (large ? 0.0082 : 0.0066) * (0.42 + 0.75 * sin(pi * (0.1 + 0.68 * x))) * (young ? 0.75 : 1), body, { rows: 3, cols: 6, tile: 2, paint: (x, z, c) => shade(mix(large ? mix(rust, c, x) : mix(rust, c, min(1, 0.25 + x)), orange, large ? 0.3 * x ** 4 : 0.1), 0.86 + 0.2 * x) })
        if (young) continue
        // Recurved petal tips, then the long stamens with orange pollen.
        for (let h = 0; h < 3; h++) {
          const ray = shift(polar(s + h * 2.1, 0.8), tip, 0.6).normalize()
          leaf(b, flower(0.94), ray, l * 0.26, 0.0034, large ? orange : colour('#b7b84a'), [1, 0.8, 0.08], { cols: 1, tile: 2, droop: 0.3, light: [0.95, 1.1], fine: h > 0 })
          const st = shift(shift(nod, polar(s + h * 2.1 + 1), 0.24), tip, 0.4).normalize()
          leaf(b, flower(0.9), st, l * 0.5, 0.0016, large ? rust : colour('#a03c2a'), [0.6, 0.6, 1.5, 0.4], { cols: 1, tile: 2, droop: 0, tip: orange, light: [1, 1.15], fine: h > 0, roll: h })
        }
      }
    }
    if (large && i < 5) {
      const top = path(1)
      bead(top, 0.011, 0.05, mix(wood, red, 0.25), { rows: 4, cols: 6 })
    }
  }
}

const willowy = [0.22, 0.94, 0.78, 0.04],
  paddle = [0.14, 0.72, 1, 0.9, 0.24]

// Opposite leaves in crossed pairs along the end of a shoot, older ones
// spreading wider. Leaves in the shaded heart are cut from fewer facets.
function pairs(b, e, o) {
  const { step, reach, length, half, tints, outline, plain, droop, tint } = o
  const inner = e.deep < 0.42, span = min(e.length * 0.94, reach), nodes = max(2, Math.round(span / step))
  for (let j = 0; j < nodes; j++) {
    const t = 1 - (span * (1 - (j + 0.7) / nodes)) / e.length,
      p = e.path(min(1, t)),
      axis = axisAt(e.path, t),
      ring = frame(axis)
    const open = 1.3 - 0.85 * ((j + 0.5) / nodes) ** 1.8,
      size = (j > nodes - 2 ? 0.7 : 1) * (0.84 + 0.3 * b.rng())
    for (let s = 0; s < 2; s++) {
      const out = ring(e.k + (j * pi) / 2 + s * pi + 0.25 * b.random())
      const dir = out.multiplyScalar(sin(open)).addScaledVector(axis, cos(open)).normalize()
      // Lift the leaf faces to the light instead of leaving them on edge.
      dir.y += 0.14
      dir.normalize()
      const c = b.varied(tints[(j + s + e.k) % tints.length], 0.4).multiplyScalar(inner ? 0.78 : 1)
      if (tint && j > nodes - 2) c.lerp(tint, 0.45)
      leaf(b, p, dir, length * size, half * size, c, inner ? plain : outline, { droop: droop * (0.6 + 0.8 * b.rng()), cols: inner ? 1 : 2, fold: 0.3, minRows: 2, fine: (j + s + e.k) % 2 > 0 })
    }
  }
}

// The small open cup of a hebe flower: four lobes on a short tube.
function cup(b, p, dir, length, r, c, inner, fine = true) {
  const ring = frame(dir)
  const a = ring(0), z = ring(pi / 2)
  b.patch(1, 4, 2, (u, t) => {
    const w = r * (t ? 1 : 0.2), s = u * tau
    at.copy(p).addScaledVector(dir, length * t).addScaledVector(a, cos(s) * w).addScaledVector(z, sin(s) * w)
    return [at, t ? c : inner]
  }, { wrap: true, minCols: 3, fine })
}

// A hebe spike: a tapering core of buds, clothed in open flowers whose long
// stamens stand well clear of them.
function spike(b, path, o) {
  const { rng, random } = b
  const { r, florets, from, open, petal, inner, bud, thread, anther, lobe } = o
  const wide = (u) => r * (1 - 0.78 * u ** 1.5)
  b.sweep((t) => path(from + (1 - from) * t), (t) => (t ? wide(t) * (t > 0.99 ? 0.1 : 0.62) : r * 0.2), petal, {
    rows: 5, cols: 5, tile: 2, minRows: 3,
    paint: (t, a, c) => shade(mix(c, bud, clamp((t - open + 0.12) * 5)), 0.8 + 0.1 * t),
  })
  for (let j = 0; j < florets; j++) {
    const u = (j + 0.4) / florets, t = from + (1 - from) * u, p = path(t), axis = axisAt(path, t)
    const d = frame(axis)(j * turn).addScaledVector(axis, 0.15 + 0.75 * u * u).normalize(), w = wide(u)
    if (u > open + 0.08 * random()) {
      cup(b, p, d, w * 0.95, lobe * 0.5, bud, bud)
      continue
    }
    cup(b, shift(p, d, w * 0.25), d, w * 0.5, lobe * (0.85 + 0.3 * rng()), petal, inner)
    for (let h = 0; h < 1 + (j % 2); h++)
      leaf(b, shift(p, d, w * 0.5), shift(shift(d, axis, 0.5 * random()), up, 0.3 * random()).normalize(), w * (0.8 + 0.4 * rng()), 0.0009, thread, [0.8, 1.5], { cols: 1, tile: 2, droop: 0, tip: anther, light: [1, 1.05], fine: true, roll: j + h })
  }
}

function hebe(b) {
  const { m, rng, random, base, accent } = b
  const willow = m.form === 'koromiko'
  const ends = mound(b, willow
    ? { height: 1.6, wide: 0.78, canes: 10, forks: 5, shoots: 340, shoot: 0.17, r: 0.013, crook: 0.25, rough: 0.11, bark: colour('#6d5a46'), green: colour('#8f9a52') }
    : { height: 0.92, wide: 0.62, canes: 9, forks: 5, shoots: 265, shoot: 0.1, r: 0.012, crook: 0.25, rough: 0.12, belly: 0.34, bark: colour('#6d5a48'), green: colour('#80743f') })
  const tints = willow ? [base, colour('#4f7d38'), colour('#6d9348')] : [base, colour('#3f7434'), colour('#5b8a42')]
  const young = colour(willow ? '#a3b866' : '#8fa54c')
  const white = shade(colour('#fbfff4'), 1.5), pale = colour('#a9b66a')
  const look = willow
    ? { r: 0.0195, florets: 56, from: 0.2, open: 0.8, petal: white, inner: shade(white, 0.92), bud: colour('#eef3dc'), thread: white, anther: white, lobe: 0.0066 }
    : { r: 0.0185, florets: 60, from: 0.2, open: 0.56, petal: accent, inner: shade(accent, 0.8), bud: colour('#a3174f'), thread: colour('#c552b4'), anther: colour('#5c2a78'), lobe: 0.0058 }
  let gap = 0
  ends.forEach((e) => {
    e.draw()
    pairs(b, e, willow
      ? { step: 0.03, reach: 0.17, length: 0.115, half: 0.0125, tints, outline: willowy, plain: [0.25, 1, 0.06], droop: 0.3, tint: young }
      : { step: 0.02, reach: 0.1, length: 0.082, half: 0.0185, tints, outline: paddle, plain: [0.3, 1, 0.3], droop: 0.08, tint: young })
    // Spikes rise from the leaf axils at the tips of the outer shoots.
    if (e.deep < 0.55 || e.stop.y < (willow ? 0.55 : 0.3) || ++gap % (willow ? 3 : 2)) return
    for (let s = 0; s < (rng() < 0.35 ? 2 : 1); s++) {
      const root = e.path(0.96), out = frame(e.dir)(e.k + s * pi + 0.4), l = (willow ? 0.165 : 0.082) * (0.85 + 0.3 * rng())
      const dir = shift(shift(polar(Math.atan2(e.stop.z, e.stop.x), 0.5), up, willow ? 0.8 : 0.9), out, 0.45).normalize()
      const path = curve(root, shift(root, dir, 0.55 * l), shift(shift(root, dir, l), up, willow ? -0.16 * l : 0))
      twig(b, path, 0.0019, 0.0008, pale, 3, 3, { fine: true })
      spike(b, path, look)
    }
  })
}

// Whipcord hebe. The leaves are scales pressed to the stem, so each shoot is
// one plump cord; the scale pattern comes from the fruit tile.
function whipcord(b) {
  const { rng, random, base, sweep } = b
  const ends = mound(b, { height: 0.27, wide: 0.22, canes: 12, forks: 5, shoots: 400, shoot: 0.06, r: 0.0042, crook: 0.3, rough: 0.12, belly: 0.3, foot: 0.2, sag: 0.2, bark: colour('#6a5442'), fine: 9 })
  const tints = [base, colour('#8a9430'), colour('#a5a53a'), colour('#6f8530')]
  const white = colour('#fdfcf8'), throat = colour('#e9ecc9')
  const cord = (path, r, c, rows, fine) => sweep(path, (t) => r * (t > 0.99 ? 0.12 : 1), c, {
    rows, cols: 6, tile: 3, minRows: 2, fine,
    sculpt: (p, o, t, a) => mix(o, p, 1 + 0.1 * cos(2 * a + pi * Math.round(t * rows))),
    paint: (t, a, q) => shade(q, 0.72 + 0.4 * t),
  })
  let heads = 0
  ends.forEach((e, i) => {
    const c = b.varied(tints[i % 4], 0.35).multiplyScalar(e.deep < 0.35 ? 0.8 : 1), r = 0.0027
    const from = max(0, 1 - 0.07 / e.length)
    if (from) e.draw()
    cord((t) => e.path(from + (1 - from) * (1 - (1 - t) ** 2.4)), r, c, 5, false)
    // Short side cords rise beside the main one, like the fingers of a hand.
    for (let j = 0; j < 2; j++) {
      const t = 1 - (0.05 - 0.02 * j) / max(0.06, e.length), p = e.path(max(0.05, t)), axis = axisAt(e.path, max(0.05, t))
      const out = frame(axis)(i + j * pi + 0.6 * random()), l = 0.045 * (0.7 + 0.5 * rng())
      const bend = shift(shift(p, out, 0.34 * l), axis, 0.3 * l), end = shift(shift(p, out, 0.44 * l), axis, l).addScaledVector(up, 0.2 * l)
      bend.y = max(0.006, bend.y)
      end.y = max(0.006, end.y)
      const arm = curve(p, bend, end)
      cord((s) => arm(1 - (1 - s) ** 2.2), r * 0.94, b.varied(tints[(i + j + 1) % 4], 0.35), 4, j > 0 || i % 3 > 0)
    }
    if (e.deep < 0.7 || e.stop.y < 0.1 || ++heads % 3) return
    // A tight head of small white flowers caps some of the cords.
    const top = e.path(1), ring = frame(e.dir)
    for (let j = 0; j < 7; j++) {
      const q = sqrt((j + 0.3) / 7), o = ring(j * turn)
      const d = shift(shift(up, e.dir, 1), o, 1.5 * q).normalize()
      const p = shift(shift(top, d, 0.0035), o, 0.004 * q)
      cup(b, p, d, 0.0045, 0.002, throat, throat)
      const f = frame(d)
      for (let h = 0; h < 4; h++) leaf(b, shift(p, d, 0.0035), shift(f((h * pi) / 2 + j), d, 0.45).normalize(), 0.0052, 0.0023, white, [0.5, 1, 0.45], { cols: 1, tile: 2, droop: 0, light: [0.94, 1.06], fine: j > 1 })
    }
  })
}

// Kākābeak. Ferny leaves on arching branches, and hanging bunches of flowers.
// The keel is one long claw that bulges outwards and hooks to a point; the
// standard is swept back above it, and both leave the same small green calyx.
function beak(b, seat, out, s, red, o, fine) {
  const across = polar(Math.atan2(out.z, out.x) + pi / 2)
  b.bead(seat, 0.0052, 0.0058, o.calyx, { rows: 2, cols: 5, fine: true })
  const c0 = shift(shift(seat, out, 0.62 * s), up, -0.16 * s), c1 = shift(shift(seat, out, 0.5 * s), up, -0.78 * s), tip = shift(shift(seat, out, 0.12 * s), up, -1.05 * s)
  const keel = (t) => mix(curve(seat, c0, c1)(t), curve(c0, c1, tip)(t), t)
  b.sweep(keel, (t) => s * (t > 0.99 ? 0.004 : 0.02 + 0.125 * sin(pi * t ** 0.72) ** 0.85), red, {
    rows: 8, cols: 6, tile: 2, minRows: 4, fine,
    sculpt: (q, c) => q.addScaledVector(across, -0.42 * spot.copy(q).sub(c).dot(across)),
    paint: (t, a, c) => shade(mix(mix(o.pale, c, min(1, 0.45 + 2.4 * t)), o.dark, 0.35 * t * t), 0.94 + 0.1 * t),
  })
  // The banner curls up and away from the claw to a point of its own.
  const half = [0.3, 0.9, 1, 0.62, 0.03], w = 0.17 * s
  const banner = curve(seat, shift(shift(seat, up, 0.42 * s), out, 0.1 * s), shift(shift(seat, up, 0.72 * s), out, -0.5 * s))
  b.patch(4, 2, 2, (u, t, j) => {
    const x = 2 * u - 1, k = half[j] * w
    at.copy(banner(t)).addScaledVector(across, x * k).addScaledVector(out, 0.5 * k * abs(x))
    return [at, shade(mix(j < 2 ? mix(red, o.pale, 0.4) : red, o.dark, 0.2 * t), x ? 0.98 : 1.06)]
  }, { minRows: 3, fine })
  for (const q of [-1, 1])
    leaf(b, shift(seat, across, 0.004 * q), shift(shift(out, up, -0.75), across, 0.55 * q).normalize(), 0.42 * s, 0.06 * s, shade(red, 0.9), [0.5, 1, 0.1], { cols: 1, tile: 2, droop: 0.15, light: [0.95, 1.05], fine: true })
}

// Rounded oblong leaflets in pairs with one at the tip.
function pinnateLeaf(b, root, dir, length, n, c, o) {
  const { rng } = b
  const flat = v().crossVectors(dir, up)
  if (flat.lengthSq() < 1e-4) flat.set(1, 0, 0)
  flat.normalize().applyAxisAngle(dir, 0.5 * b.random())
  const droop = 0.15 + 0.35 * rng()
  const path = (t) => shift(root, dir, length * t).addScaledVector(up, -droop * length * t * t)
  leaf(b, root, dir, length, 0.0011, o.rachis, [1, 0.8, 0.4], { cols: 1, droop, tile: 0, fine: true })
  const axis = axisAt(path, 0.6), light = b.varied(c, 0.35)
  for (let j = 0; j <= n; j++) {
    const t = 0.14 + (0.86 * j) / n, p = path(t), l = o.leaflet * (0.72 + 0.4 * sin(pi * (0.12 + 0.72 * t)))
    for (const s of j === n ? [0] : [-1, 1]) {
      const d = s ? v().copy(flat).multiplyScalar(s).addScaledVector(axis, 0.3) : axis.clone()
      d.y += 0.1
      d.normalize()
      leaf(b, p, d, l, l * 0.26, light, [0.62, 1, 0.64], { cols: 1, droop: 0.1, light: [0.9, 1.1], wisp: true, roll: s * 0.12 })
    }
  }
}
function kakabeak(b) {
  const { rng, random, base, accent } = b
  const ends = mound(b, { height: 1.22, wide: 0.68, canes: 9, forks: 5, shoots: 266, shoot: 0.15, r: 0.0115, bark: colour('#75623f'), green: colour('#7f9a4a'), crook: 0.2, rough: 0.12, belly: 0.38 })
  const tints = [base, colour('#4d8a35'), colour('#74ab48')]
  const o = { pale: colour('#f2a097'), dark: colour('#a01528'), calyx: colour('#9fb45c') }
  const taken = []
  ends.forEach((e, i) => {
    e.draw()
    const inner = e.deep < 0.4, n = inner ? 2 : 3, span = min(0.9 * e.length, 0.14)
    for (let j = 0; j < n; j++) {
      const t = 1 - (span * (n - 0.9 - j)) / n / e.length, axis = axisAt(e.path, t)
      const d = shift(frame(axis)(e.k + j * 2.6), axis, 0.5 + 0.5 * (j / n)).addScaledVector(up, 0.12).normalize()
      pinnateLeaf(b, e.path(min(1, t)), d, 0.155 * (0.85 + 0.35 * rng()), inner ? 6 : 8, shade(tints[(i + j) % 3], inner ? 0.8 : 1), { leaflet: inner ? 0.041 : 0.035, rachis: colour('#8a9a58') })
    }
    // Bunches hang clear of the leaves on the outer side, well apart.
    const far = Math.hypot(e.stop.x, e.stop.z)
    if (e.deep < 0.6 || e.stop.y < 0.36 || far < 0.3 || taken.length > 17 || taken.some((q) => q.distanceTo(e.stop) < 0.24)) return
    taken.push(e.stop)
    const a = Math.atan2(e.stop.z, e.stop.x), root = e.path(0.92), hub = shift(shift(root, polar(a), 0.1), up, -0.075)
    twig(b, curve(root, shift(shift(root, polar(a), 0.085), up, 0.012), hub), 0.0022, 0.0018, o.calyx, 4, 4)
    const count = 6 + Math.floor(4 * rng())
    for (let j = 0; j < count; j++) {
      // Two whorls, the lower one tucked inside the upper.
      const low = j % 2, s = a + (j * tau) / count + 0.45 * random()
      const from = shift(hub, up, 0.014 - 0.03 * low), p = shift(shift(from, polar(s), (low ? 0.018 : 0.036) * (0.8 + 0.5 * rng())), up, -0.012 - 0.03 * low - 0.022 * rng())
      twig(b, (t) => mix(from, p, t), 0.0012, 0.0012, o.calyx, 1, 3, { minRows: 1, fine: true })
      beak(b, p, polar(s), 0.07 * (0.8 + 0.36 * rng()), b.varied(accent, 0.2), o, j % 2 > 0)
    }
  })
}

// Matagouri: a dense tangle of thin dark twigs. Spines stand in opposite
// pairs, each pair at right angles to the last, with tiny leaves in the axils.
function matagouri(b) {
  const { rng, random, base, accent } = b
  const grey = colour('#7d766b'), dark = colour('#51463c'), pale = colour('#9d9587'), point = colour('#5f3626')
  const ends = mound(b, { height: 1.12, wide: 0.64, canes: 11, forks: 7, shoots: 470, shoot: 0.22, r: 0.0125, bark: grey, crook: 0.8, rough: 0.13, belly: 0.36, foot: 0.16, sag: 0.05 })
  const tints = [base, colour('#5d7436'), colour('#7d8a3f')], white = colour('#f6f5ea')
  ends.forEach((e, i) => {
    const wood = i % 4 ? mix(dark, grey, rng()) : mix(dark, base, 0.35)
    twig(b, e.path, 0.0031, 0.0011, wood, 4, 3, { fine: i % 3 > 0 })
    const span = min(e.length, 0.26), nodes = max(3, Math.round(span / 0.043))
    for (let j = 0; j < nodes; j++) {
      const t = 1 - (span * (1 - (j + 0.7) / nodes)) / e.length, p = e.path(t), axis = axisAt(e.path, t), ring = frame(axis)
      for (let s = 0; s < 2; s++) {
        const out = ring(e.k + (j * pi) / 2 + s * pi + 0.15 * random())
        const d = shift(out, axis, 0.38 + 0.2 * random()).normalize(), l = 0.042 * (0.7 + 0.6 * rng())
        twig(b, (x) => shift(p, d, l * x), 0.0016, 0.0002, mix(wood, pale, 0.35), 1, 3, { minRows: 1, paint: (x, q, c) => shade(mix(c, point, 0.75 * x), 0.95), fine: (i + j + s) % 7 > 0 })
        const g = shift(shift(ring(e.k + j * 1.57 + s * pi + 0.9 * random()), axis, 0.8), up, 0.3).normalize()
        for (let h = 0; h < (e.deep > 0.6 ? 2 : 1); h++) leaf(b, p, h ? shift(g, out, 0.9).normalize() : g, 0.019 * (0.7 + 0.6 * rng()), 0.0044, tints[(i + j + h) % 3], [0.45, 1, 0.45], { cols: 1, droop: 0, light: [0.85, 1.12], wisp: true })
      }
      if (i % 6 === 0 && j % 2) {
        for (let h = 0; h < 3; h++) {
          const d = shift(ring(h * 2.1 + j), up, 0.3).normalize()
          cup(b, shift(p, d, 0.002), d, 0.005, 0.0036, white, accent)
        }
      }
    }
  })
}

// Wire-netting bush: dark wiry twigs that turn at every node and lace through
// each other. The small spoon leaves are thin enough to leave the wires bare.
function netting(b) {
  const { rng, random, base, accent, sweep } = b
  const wood = colour('#3b312b'), grey = colour('#6f655b')
  const ends = mound(b, { height: 0.98, wide: 0.62, canes: 10, forks: 6, shoots: 270, shoot: 0.19, r: 0.0095, bark: mix(wood, grey, 0.45), crook: 0.5, rough: 0.12, belly: 0.36, foot: 0.14, sag: 0.05, kink: 1 })
  const tints = [base, colour('#567a30'), colour('#6f8f3a'), colour('#4a6a34')], bronze = colour('#a8812f')
  const berry = colour('#b3201c'), silver = colour('#a9ad92')
  const wire = (start, dir, length, n, r, seed, fine) => {
    // Alternate bends lie in a plane that slowly turns along the twig.
    const pts = [start.clone()], ring = frame(dir), step = length / n
    let p = start
    for (let j = 1; j <= n; j++) {
      const s = ring(seed + 0.6 * j)
      p = shift(p, shift(dir, s, (j % 2 ? 0.95 : -0.95) * (0.8 + 0.4 * rng())).normalize(), step * (1.1 + 0.4 * rng()))
      if (p.y < 0.01) p.y = 0.01
      pts.push(p)
    }
    const path = (t) => {
      const x = min(n - 1e-6, max(0, t * n)), k = Math.floor(x)
      return mix(pts[k], pts[k + 1], x - k)
    }
    sweep(path, (t) => r * (1 - 0.55 * t), mix(wood, grey, 0.6 * rng()), { rows: n, cols: 3, minRows: 3, minCols: 3, fine })
    return pts
  }
  ends.forEach((e, i) => {
    const whole = e.stop.clone().sub(e.start), n = max(4, min(10, Math.round(e.length / 0.026)))
    const main = wire(e.start, whole.normalize(), e.length, n, 0.0023, i, false)
    const tips = [main]
    for (let j = 0; j < 2; j++) {
      const from = main[max(1, n - 2 - 2 * j)], out = frame(e.dir)(i * 1.3 + j * 2.7)
      tips.push(wire(from, shift(out, e.dir, 0.15).normalize(), 0.12, 5, 0.0015, i + j, true))
    }
    tips.forEach((pts, w) => {
      for (let j = max(1, pts.length - 6); j < pts.length; j++) {
        const last = j === pts.length - 1
        for (let h = 0; h < (last ? 2 : (i + j + w) % 3 ? 1 : 0); h++) {
          const d = polar(i + j * 2.4 + h * 2.2 + random(), 1, 0.35 + 0.6 * random()).normalize()
          leaf(b, pts[j], d, 0.0185 * (0.75 + 0.5 * rng()), 0.0062, b.varied(rng() < 0.05 ? bronze : tints[(i + j + h) % 4], 0.35), [0.14, 0.9, 1, 0.42], { cols: 1, droop: 0, light: [0.8, 1.1], fine: w > 0 })
        }
        const q = (i * 5 + w * 3 + j) % 9
        if (e.deep > 0.35 && q === 2) {
          const d = shift(polar(Math.atan2(e.stop.z, e.stop.x) + 0.7 * random()), up, 0.75).normalize(), p = shift(pts[j], d, 0.009), f = frame(d)
          twig(b, (t) => mix(pts[j], p, t), 0.0008, 0.0012, silver, 1, 3, { minRows: 1, fine: true })
          for (let h = 0; h < 5; h++) leaf(b, p, shift(f((h * tau) / 5), d, 0.22).normalize(), 0.0112, 0.0031, accent, [0.5, 1, 0.12], { cols: 1, tile: 2, droop: 0.04, light: [1, 1.12], fine: w > 0 || h % 3 > 0 })
          b.bead(shift(p, d, 0.001), 0.0018, 0.0016, colour('#e58a1c'), { axis: d, rows: 2, cols: 4, fine: true })
        } else if (q === 7 && w === 1 && i % 3 === 0) {
          const p = shift(pts[j], up, -0.012)
          twig(b, (t) => mix(pts[j], p, t), 0.0007, 0.0007, wood, 1, 3, { minRows: 1, fine: true })
          b.bead(shift(p, up, -0.003), 0.0042, 0.0048, berry, { rows: 4, cols: 6, fine: true })
        }
      }
    })
  })
}

export const newZealandScrubForms = {
  harakeke: flax,
  wharariki: flax,
  koromiko: hebe,
  napuka: hebe,
  whipcord,
  kakabeak,
  matagouri,
  wireNetting: netting,
}
