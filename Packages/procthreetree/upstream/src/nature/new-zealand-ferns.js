import { Color } from 'three'
import { v, polar, origin, colour, mix, shade, shift, turn, pi, tau } from './brush.js'
const { sin, cos, abs, sqrt, min, max, round } = Math

// Ferns and climbers of New Zealand. All lengths below are metres.
// The brush copies every sample at once, so one point and one colour serve all vertices.
const P = v(),
  C = new Color(),
  sample = [P, C],
  A = v(),
  T = v(),
  N = v(),
  D = v(),
  W = v()

// A midrib in the upright plane of azimuth a. Its slope follows angle(s), which
// may pass any number of turns, so the same line draws arches and croziers.
export function spine(root, a, length, angle, { steps = 28, sway = 0, ground = 0.04 } = {}) {
  const xs = new Float32Array(steps + 1),
    ys = new Float32Array(steps + 1),
    slope = new Float32Array(steps + 1)
  for (let i = 1; i <= steps; i++) {
    let q = angle((i - 0.5) / steps)
    // A frond that reaches the ground levels out and rests on it.
    if (q < 0 && q > -1.6) q = max(q, min(0.06, (-6 * (root.y + ys[i - 1] - ground)) / length))
    slope[i] = q
    xs[i] = xs[i - 1] + (cos(q) * length) / steps
    ys[i] = ys[i - 1] + (sin(q) * length) / steps
  }
  slope[0] = slope[1]
  const dx = cos(a),
    dz = sin(a)
  const pitch = (s) => {
    const f = min(1, max(0, s)) * steps + 0.5,
      i = min(steps - 1, f | 0)
    return slope[i] + (slope[i + 1] - slope[i]) * min(1, f - i)
  }
  const point = (s, to = v()) => {
    const f = min(1, max(0, s)) * steps,
      i = min(steps - 1, f | 0),
      t = f - i
    const x = xs[i] + (xs[i + 1] - xs[i]) * t,
      drift = sway * length * s * s
    return to.set(root.x + dx * x - dz * drift, root.y + ys[i] + (ys[i + 1] - ys[i]) * t, root.z + dz * x + dx * drift)
  }
  const tangent = (s, to = v()) => {
    const q = pitch(s)
    return to.set(dx * cos(q), sin(q), dz * cos(q))
  }
  // The upper face of an arching frond looks along this normal.
  const normal = (s, to = v()) => {
    const q = pitch(s)
    return to.set(-dx * sin(q), cos(q), -dz * sin(q))
  }
  return { point, tangent, normal, side: v(-dz, 0, dx), length }
}

const blunt = (t) => sqrt(max(0, 1 - t ** 4)) * min(1, 0.5 + 4 * t)

// One flat division of a frond, attached at `at`, growing along d with face n.
export function leaflet(b, at, d, n, length, half, c, o = {}) {
  const { rows = 4, cols = 2, tile = 1, droop = 0.1, curve = 0, fold = 0.2, shape = blunt, wave = 0, waves = 4,
    light = 0.86, paint, wisp = false, fine = false, minRows = 2, minCols = 2, flutter = true, twist = 0 } = o
  const wx = d.y * n.z - d.z * n.y,
    wy = d.z * n.x - d.x * n.z,
    wz = d.x * n.y - d.y * n.x
  const dx = d.x, dy = d.y, dz = d.z, nx = n.x, ny = n.y, nz = n.z, ax = at.x, ay = at.y, az = at.z
  b.patch(rows, cols, tile, (u, t) => {
    const x = 2 * u - 1,
      w = half * max(0.03, shape(t, x)),
      e = x * w + curve * length * t * t,
      h = fold * abs(x) * w - droop * length * t * t + (wave ? wave * half * x * sin(waves * tau * t + ax * 90) : 0) + twist * x * w * t
    P.set(ax + dx * length * t + wx * e + nx * h, max(0.002, ay + dy * length * t + wy * e + ny * h), az + dz * length * t + wz * e + nz * h)
    C.copy(c).multiplyScalar(light + (1.12 - light) * t - 0.07 * abs(x))
    if (paint) paint(t, x, C)
    return sample
  }, { minRows, minCols, wisp, fine, flutter })
}

// A tapered stalk along a spine.
const stalk = (b, line, r0, r1, c, o = {}) =>
  b.sweep((t) => line.point(t), (t) => r0 + (r1 - r0) * t, c, { rows: 12, cols: 5, minRows: 6, minCols: 3, ...o })

// Two ranks of divisions. draw(s, u, side, at, dir, normal, k) adds each of them.
function ranks(line, pairs, start, end, pitch, draw, stagger = 0.22) {
  for (let k = 0; k < pairs; k++)
    for (const side of [-1, 1]) {
      const u = (k + 0.5 + stagger * side) / pairs,
        s = start + (end - start) * u,
        q = typeof pitch === 'function' ? pitch(u) : pitch
      line.point(s, A)
      line.tangent(s, T)
      line.normal(s, N)
      D.copy(line.side).multiplyScalar(side * cos(q)).addScaledVector(T, sin(q))
      draw(s, u, side, A, D, N, k)
    }
}

// A crozier: a stalk that winds up towards the crown in a tightening spiral.
export function koru(b, root, a, height, r, thick, c, o = {}) {
  const { lean = 1.3, turns = 2.1, scales = 0, scale = c, wool } = o
  const coil = r * turns * pi,
    length = height + coil,
    split = height / length
  const line = spine(root, a, length, (s) => s < split ? lean + 0.12 * (s / split) : lean + 0.12 + turns * tau * (1 - sqrt(max(0, 1 - (s - split) / (1 - split)))), { steps: 90 })
  b.sweep((t) => line.point(t), (t) => (t < split ? thick : thick * (1 - 0.62 * (t - split) / (1 - split))), c, {
    rows: 44, cols: 6, minRows: 20, minCols: 4,
    paint: (t, q, col) => shade(wool ? mix(col, wool, max(0, (t - split * 0.7) / (1 - split * 0.7))) : col, 0.82 + 0.22 * t),
  })
  for (let i = 0; i < scales; i++) {
    const s = 0.04 + 0.9 * (i / scales) ** 0.8
    line.point(s, A)
    line.tangent(s, T)
    line.normal(s, N)
    const q = i * turn
    D.copy(line.side).multiplyScalar(cos(q)).addScaledVector(N, sin(q))
    if (s > split && sin(q) > 0) D.addScaledVector(N, -1.4 * sin(q))
    D.addScaledVector(T, 0.7).normalize()
    W.copy(line.side).cross(D)
    if (W.lengthSq() < 0.02) W.copy(N)
    W.normalize()
    leaflet(b, A, D, W, thick * (2 + b.rng()), thick * 0.3, scale, { rows: 1, cols: 1, tile: 0, wisp: true })
  }
  return line
}

const attached = (t) => (1 - t ** 3) ** 0.8 * (1 + 0.35 * (1 - t) ** 6)

// Crown fern. A neat shuttlecock on a short trunk, with a ring of croziers inside.
function crown(b) {
  const { base, accent, rng, random, phase, varied } = b
  const wood = colour('#4a3626'), rib = mix(base, colour('#c3c47c'), 0.6)
  const top = v(0, 0.13, 0)
  b.sweep((t) => shift(origin, top, 1.05 * t), (t) => 0.05 - 0.008 * t, wood, {
    rows: 10, cols: 12, minRows: 3, minCols: 6, sculpt: (pt, o, t, a) => mix(o, pt, 1 + 0.16 * cos(5 * a + round(t * 10) * pi)),
  })
  for (let i = 0; i < 40; i++) {
    const a = i * turn
    leaflet(b, polar(a, 0.042, 0.02 + 0.115 * (i / 40)), polar(a, 0.65, 0.75), polar(a, -0.75, 0.65), 0.035, 0.005, varied(wood, 0.6), { rows: 1, tile: 0, wisp: true })
  }
  const count = b.m.count
  for (let i = 0; i < count; i++) {
    const outer = 1 - (i + 0.5) / count, a = phase + i * turn, L = (0.88 + 0.1 * random()) * (0.9 + 0.14 * outer)
    const from = 1.42 - 0.38 * outer, to = 0.72 - 1.02 * outer + 0.12 * random()
    const line = spine(polar(a, 0.03, 0.12), a, L, (s) => from + (to - from) * s ** 1.5, { sway: 0.05 * random() })
    const green = varied(mix(base, accent, 0.45 * (1 - outer) + 0.1 * rng()), 0.4)
    stalk(b, line, 0.0048, 0.001, rib)
    ranks(line, 44, 0.05, 0.995, (u) => 0.16 + 0.55 * u ** 2, (s, u, side, at, d, n) => {
      const size = 0.092 * min(1, 0.13 + 1.55 * u) * (1 - u ** 3.4) ** 0.85 + 0.006
      leaflet(b, at, d, n, size, 0.0112 * (1 - 0.3 * u), green, { rows: 4, shape: attached, curve: -0.09 * side, droop: 0.07, fold: 0.12, light: 0.88 })
    })
  }
  // Young fronds stand upright in the middle. Their tips are still rolled.
  for (let i = 0; i < 8; i++) {
    const a = phase + 0.4 + (i * tau) / 8, h = 0.56 + 0.17 * rng()
    const line = koru(b, polar(a, 0.025, 0.12), a, h, 0.029, 0.0085, mix(accent, colour('#d2d97e'), 0.35), { lean: 1.27 + 0.05 * random(), turns: 1.7, scales: 14, scale: colour('#b98d55') })
    const reach = h / line.length
    ranks(line, 26, 0.08, reach * 0.98, 0.5, (s, u, side, at, d, n) => {
      D.addScaledVector(N, 0.55).normalize()
      leaflet(b, at, d, n, 0.012 + 0.026 * sin(pi * min(1, 0.12 + u * 0.8)), 0.0075, accent, { rows: 2, shape: attached, curve: -0.2 * side, droop: -0.2, wisp: true })
    })
  }
  // Fertile fronds are taller, narrower and carry thin brown pinnae.
  const spore = colour('#5b3a22')
  for (let i = 0; i < 3; i++) {
    const a = phase + 1.1 + i * 2.2, line = spine(polar(a, 0.02, 0.12), a, 0.93, (s) => 1.45 - 0.35 * s)
    stalk(b, line, 0.004, 0.0012, rib)
    ranks(line, 30, 0.12, 0.99, 0.25, (s, u, side, at, d, n) => {
      leaflet(b, at, d, n, 0.012, 0.009, accent, { rows: 2, shape: attached, wisp: true })
      leaflet(b, at, d, n, 0.062 * sin(pi * (0.1 + 0.84 * u)) ** 0.7, 0.0028, spore, { rows: 3, tile: 0, curve: -0.25 * side, droop: 0.12, wisp: true, light: 0.95 })
    })
  }
}

// Kiokio. Long hanging fronds with a few big, wavy, sickle-shaped pinnae.
function kiokio(b) {
  const { base, accent, rng, random, phase, varied } = b
  const rib = mix(base, colour('#b7ae62'), 0.55), blush = colour('#c9584e')
  for (let i = 0; i < 26; i++) {
    const a = i * turn
    leaflet(b, polar(a, 0.03 * sqrt(i / 26), 0), polar(a, 0.5, 0.85), polar(a, -0.85, 0.5), 0.055, 0.008, varied(colour('#5b4029'), 0.6), { rows: 2, tile: 0, wisp: true })
  }
  const count = b.m.count
  for (let i = 0; i < count; i++) {
    const outer = 1 - (i + 0.5) / count, a = phase + i * turn, L = 1.28 * (0.8 + 0.25 * rng()) * (0.8 + 0.25 * outer)
    const from = 1.32 - 0.3 * outer, to = -0.62 - 0.62 * outer + 0.25 * random()
    const line = spine(polar(a, 0.03), a, L, (s) => from + (to - from) * s ** 1.12, { sway: 0.12 * random() })
    const young = i >= count - 2
    const green = varied(young ? mix(mix(base, accent, 0.5), blush, 0.2) : mix(base, accent, 0.35 * rng()), 0.35)
    stalk(b, line, 0.0062, 0.0014, rib, { rows: 14 })
    ranks(line, 17, 0.2, 0.99, (u) => 0.1 + 0.75 * u ** 2.2, (s, u, side, at, d, n) => {
      const size = 0.235 * (0.42 + 0.95 * u) * sqrt(1 - u ** 2.6) * (0.95 + 0.1 * rng()) + 0.02
      leaflet(b, at, d, n, size, 0.026 * (1 - 0.35 * u), green, {
        rows: 8, shape: (t) => (1 - t ** 2.2) * min(1, 0.72 + 3 * t) * 1.08, curve: -0.17 * side, droop: 0.24, fold: 0.16, wave: 0.2, waves: 3.2, minRows: 3,
        paint: young ? (t, x, c) => c.lerp(blush, 0.5 * t ** 0.8) : (t, x, c) => { if (x === 0) c.lerp(rib, 0.45) },
      })
    })
    if (i % 7 !== 2) continue
    // Fertile fronds: nothing but dark threads along a green rib.
    const line2 = spine(polar(a + 1, 0.03), a + 1.2, 0.95, (s) => 1.4 - 0.9 * s * s)
    stalk(b, line2, 0.005, 0.0015, rib)
    ranks(line2, 24, 0.35, 0.99, 0.35, (s, u, side, at, d, n) =>
      leaflet(b, at, d, n, 0.17 * sqrt(1 - u ** 2.2) + 0.01, 0.0026, colour('#4a3222'), { rows: 5, tile: 0, curve: -0.3 * side, droop: 0.12, light: 0.95, wisp: true }))
  }
}

// Hen and chickens. Lacy fronds that carry small bright green plantlets.
function hen(b) {
  const { base, accent, rng, random, phase, varied } = b
  const rib = mix(base, colour('#9fb35e'), 0.45), dark = colour('#4c3a26'), count = b.m.count
  const cut = (t, x) => [0.3, 1, 0.62, 0.42][round(t * 3)]
  for (let i = 0; i < count; i++) {
    const outer = 1 - (i + 0.5) / count, a = phase + i * turn, L = 0.92 * (0.82 + 0.22 * rng()) * (0.82 + 0.22 * outer)
    const from = 1.42 - 0.36 * outer, to = 0.2 - 0.95 * outer + 0.2 * random()
    const line = spine(polar(a, 0.022), a, L, (s) => from + (to - from) * s ** 1.15, { sway: 0.08 * random() })
    const green = varied(mix(base, accent, 0.25 * rng() + 0.2 * (1 - outer)), 0.4)
    stalk(b, line, 0.0052, 0.0011, rib, { paint: (t, q, c) => shade(mix(dark, c, min(1, t * 5)), 0.9 + 0.2 * t) })
    ranks(line, 15, 0.26, 0.985, (u) => 0.2 + 0.6 * u ** 1.6, (s, u, side, at, d, n, k) => {
      const reach = 0.17 * (1 - u ** 1.5) * (0.9 + 0.18 * rng()) + 0.014
      const foot = at.clone(), along = d.clone(), face = n.clone(), over = d.clone().cross(n)
      const sag = 0.16
      leaflet(b, foot, along, face, reach, 0.0016 + 0.0016 * (1 - u), mix(green, rib, 0.5), { rows: 3, cols: 1, droop: sag, fold: 0, wisp: u > 0.6 })
      const parts = max(3, round(8 * (1 - 0.7 * u ** 1.4)))
      for (let j = 0; j <= parts; j++)
        for (const w of j === parts ? [0] : [-1, 1]) {
          const q = j === parts ? 0.93 : 0.09 + (0.86 * (j + 0.22 * w)) / parts
          A.copy(foot).addScaledVector(along, reach * q).addScaledVector(face, -sag * reach * q * q)
          D.copy(over).multiplyScalar(w * 0.8).addScaledVector(along, w ? 0.72 : 1).normalize()
          const size = (0.026 * (1 - 0.5 * q) + 0.006) * (0.55 + 0.5 * (1 - u))
          leaflet(b, A, D, face, size, size * 0.27, green, { rows: 3, shape: cut, droop: 0.12, light: 0.9, fine: j % 2 === 1, minRows: 1, minCols: 1 })
        }
      // Bulbils sit on the upper face, each with two or three tiny fronds.
      if (outer < 0.25 || (k * 7 + side + i * 5) % 6 > 0 || u > 0.93) return
      const q = 0.35 + 0.45 * rng()
      const seat = foot.clone().addScaledVector(along, reach * q).addScaledVector(face, -sag * reach * q * q)
      const lime = varied(colour('#a9cf4c'), 0.3)
      b.bead(seat, 0.0036, 0.0036, dark, { rows: 2, cols: 4, fine: true })
      for (let m = 0; m < 3; m++) {
        const g = phase * 7 + m * 2.2 + k, up = 0.012 + 0.009 * rng(), dir = polar(g, 0.5, 0.85).normalize()
        const tip = shift(seat, dir, up)
        leaflet(b, seat, dir, polar(g, -0.85, 0.5), up, 0.0011, lime, { rows: 1, cols: 1, fold: 0, droop: 0, wisp: true })
        for (const f of [-0.75, 0, 0.75])
          leaflet(b, tip, polar(g + f, 0.9, 0.4).normalize(), polar(g, -0.4, 0.9), 0.021, 0.0075, lime, { rows: 2, shape: (t) => [0.2, 1, 0.55][round(t * 2)], droop: 0.25, light: 0.95, wisp: true })
      }
    })
  }
}

// Shining spleenwort. A few large, glossy, tapering pinnae on a dark rib.
function shining(b) {
  const { base, accent, rng, random, phase, varied } = b
  const rib = colour('#3a2a1c'), count = b.m.count
  for (let i = 0; i < count; i++) {
    const outer = 1 - (i + 0.5) / count, a = phase + i * turn, L = 0.98 * (0.75 + 0.3 * rng()) * (0.85 + 0.18 * outer)
    const from = 1.4 - 0.36 * outer, to = 0.45 - 1.05 * outer + 0.22 * random()
    const line = spine(polar(a, 0.025), a, L, (s) => from + (to - from) * s ** 1.2, { sway: 0.1 * random() })
    const young = i > count - 4, green = varied(mix(base, accent, young ? 0.75 : 0.22 * rng()), 0.35)
    stalk(b, line, 0.0056, 0.0018, rib, { paint: (t, q, c) => mix(c, green, 0.55 * t * t) })
    const pairs = 10
    const blade = (at, d, n, size, half, side) => leaflet(b, at, d, n, size, half, green, {
      rows: 9, cols: 4, minRows: 4, droop: 0.2, curve: -0.12 * side, fold: 0.1,
      // The base is cut away below and swells above. Teeth are fine and shallow.
      shape: (t, x) => (1 - t ** 2.1) * min(1, (x * side < 0 ? 0.62 : 0.3) + 5.5 * t) * (1.04 + (round(t * 9) % 2 ? 0.045 : -0.02)),
      paint: (t, x, c) => { if (x === 0) c.lerp(accent, 0.3); else if (abs(x) < 0.6) c.multiplyScalar(1.05) },
    })
    ranks(line, pairs, 0.27, 0.95, (u) => 0.12 + 0.5 * u * u, (s, u, side, at, d, n) =>
      blade(at, D.addScaledVector(N, 0.12 * random()).normalize(), n, 0.195 * (1 - 0.55 * u ** 1.8) * (0.93 + 0.12 * rng()), 0.028 * (1 - 0.32 * u * u), side), 0.25)
    line.point(1, A)
    line.normal(1, N)
    blade(A, line.tangent(1, D), N, 0.12, 0.021, 1)
  }
  koru(b, polar(phase + 2, 0.02), phase + 2, 0.34, 0.03, 0.006, mix(accent, rib, 0.3), { lean: 1.35, turns: 1.6, scales: 20, scale: colour('#5a4630') })
  koru(b, polar(phase + 4.4, 0.02), phase + 4.4, 0.22, 0.026, 0.0055, mix(accent, rib, 0.3), { lean: 1.3, turns: 1.8, scales: 16, scale: colour('#5a4630') })
}

// Prince of Wales feathers. The segments of every pinna stand up out of the
// frond in several ranks, so that the whole blade becomes a deep, soft plume.
function plume(b) {
  const { base, accent, rng, random, phase, varied } = b
  const wood = colour('#33241a'), rib = colour('#6d6a35'), count = b.m.count, top = 0.14
  b.sweep((t) => v(0, 1.06 * top * t, 0), (t) => 0.055 - 0.01 * t, wood, { rows: 8, cols: 12, minRows: 3, minCols: 6, sculpt: (pt, o, t, a) => mix(o, pt, 1 + 0.18 * cos(5 * a + round(t * 8) * pi)) })
  for (let i = 0; i < count; i++) {
    const outer = 1 - (i + 0.5) / count, a = phase + i * turn, L = 1.02 * (0.88 + 0.16 * rng()) * (0.8 + 0.22 * outer)
    const from = 1.3 - 0.42 * outer, to = -0.35 - 1.0 * outer + 0.2 * random()
    const line = spine(polar(a, 0.028, top), a, L, (s) => from + (to - from) * s ** 1.25, { sway: 0.12 * random() })
    const green = varied(mix(base, accent, 0.3 * rng() + 0.3 * (1 - outer)), 0.35), deep = shade(green, 0.55)
    stalk(b, line, 0.0046, 0.001, mix(rib, green, 0.35))
    // The frond is widest above the middle and narrows to tiny pinnae at the foot.
    ranks(line, 25, 0.06, 0.995, (u) => 0.16 + 0.62 * u ** 1.6, (s, u, side, at, d, n) => {
      const reach = 0.168 * sin(pi * min(1, 0.03 + 0.97 * u) ** 0.86) ** 0.85 * (0.86 + 0.28 * rng()) + 0.008
      const ax = at.x, ay = at.y, az = at.z, dx = d.x, dy = d.y, dz = d.z, nx = n.x, ny = n.y, nz = n.z
      const ox = dy * nz - dz * ny, oy = dz * nx - dx * nz, oz = dx * ny - dy * nx
      const m = max(3, round(14 * reach / 0.168))
      leaflet(b, at, d, n, reach, 0.007, shade(green, 0.6), { rows: 3, cols: 1, droop: 0.09, fold: 0, light: 0.8, flutter: false })
      for (let j = 0; j < m; j++)
        for (let w = 0; w < 4; w++) {
          const q = (j + 0.5 + 0.3 * random()) / m, tall = w > 1, lift = tall ? 0.7 + 0.5 * rng() : 0.1 + 0.25 * rng(), across = (w % 2 ? 1 : -1) * (tall ? 0.5 : 1)
          A.set(ax + dx * reach * q, ay + dy * reach * q, az + dz * reach * q).addScaledVector(N.set(nx, ny, nz), -0.09 * reach * q * q)
          D.set(ox * across + dx * 0.75 + nx * lift, oy * across + dy * 0.75 + ny * lift, oz * across + dz * 0.75 + nz * lift).normalize()
          // Turn the broad side of an upright segment along the pinna.
          W.set(nx - dx * 0.4, ny - dy * 0.4, nz - dz * 0.4)
          W.addScaledVector(D, -W.dot(D)).normalize()
          leaflet(b, A, D, W, (0.019 + 0.012 * rng()) * (0.45 + 0.55 * min(1, reach / 0.09)) * (1.25 - 0.5 * q), 0.0047, tall ? green : mix(green, deep, 0.55), {
            rows: 1, cols: 1, shape: (t) => (t ? 0.3 : 1), droop: 0.1, fold: 0, wisp: true, light: 0.72, minRows: 1,
          })
        }
    })
  }
  for (let i = 0; i < 2; i++) koru(b, polar(phase + 1.7 * i, 0.015, top), phase + 1.7 * i, 0.16 + 0.1 * i, 0.024, 0.006, colour('#8a7440'), { lean: 1.4, turns: 1.9, scales: 26, scale: colour('#a98a55') })
}

// Kidney fern. A carpet of round, folded, almost transparent fronds on wiry stalks.
function kidney(b) {
  const { base, accent, rng, random, phase, varied } = b
  const wire = colour('#2f2418'), root = colour('#8a7a58'), count = b.m.count, R = 0.29, feet = []
  // Fronds rise one by one from creeping stems. The patch frays out along an uneven edge.
  for (let n = 0; n < count * 14 && feet.length < count; n++) {
    const a = tau * rng(), q = rng() ** 0.62, edge = R * (1 + 0.2 * sin(2 * a + phase) + 0.16 * sin(5 * a - 2 * phase))
    const foot = polar(a, q * edge), gap = 0.031 * (1 + 0.75 * q * q)
    let near = null, best = 9
    for (const other of feet) {
      const d = other.distanceTo(foot)
      if (d < best) (best = d), (near = other)
    }
    if (best < gap) continue
    feet.push(foot)
    if (near) {
      const c = shift(near, foot, 1).multiplyScalar(0.5).add(polar(a + 1.5, 0.12 * best * random()))
      b.sweep((t) => mix(mix(near, c, t), mix(c, foot, t), t).setY(0.0006), 0.0008, root, { rows: 4, cols: 3, minRows: 1 })
    }
    const face = a + pi + 0.75 * random(), h = 0.036 + 0.044 * rng() * (1 - 0.4 * q)
    const line = spine(foot, face + pi, h, (s) => 1.45 - 0.2 * s)
    b.sweep((t) => line.point(t), 0.0011, wire, { rows: 3, cols: 4, minRows: 1 })
    const seat = line.point(1), size = 0.0345 * (0.72 + 0.42 * rng()), old = rng() < 0.1
    const tone = varied(old ? mix(base, colour('#6b5a2c'), 0.4) : mix(base, accent, 0.5 * rng()), 0.25), lit = mix(tone, accent, 0.75)
    // The blade stands on its stalk and looks up and outwards. Two round lobes meet behind the notch.
    const tilt = 0.8 + 0.5 * rng(), upward = polar(face, cos(tilt), sin(tilt)), normal = polar(face, -sin(tilt), cos(tilt)), side = polar(face + pi / 2)
    const cup = 0.3 + 0.45 * rng(), wave = 0.035 + 0.05 * rng(), spin = tau * rng()
    const rim = (f, t) => {
      const q = abs(f), e = size * t * (1 + 0.16 * sin(q) ** 2 - 0.42 * max(0, q - 1.9) ** 2)
      const z = size * t * t * (cup * (0.6 + 0.4 * sin(f) ** 2) + wave * sin(4 * f + spin))
      return P.copy(seat).addScaledVector(upward, e * cos(f)).addScaledVector(side, e * sin(f)).addScaledVector(normal, z)
    }
    b.patch(5, 24, 2, (u, t, j, k) => {
      rim((2 * u - 1) * 2.52, t || 0.02)
      // Thin tissue glows towards the margin. Pale veins fan out from the stalk.
      C.copy(tone).lerp(lit, t * t).multiplyScalar((k % 2 ? 1.05 : 0.95) * (0.66 + 0.36 * t))
      return sample
    }, { minRows: 2, minCols: 9, flutter: true })
    if (old || rng() > 0.5) continue
    // Dark spore cups stand side by side along the margin.
    for (let k = 0; k < 25; k++) {
      const f = (k / 24 - 0.5) * 4.7
      const from = rim(f, 0.985).clone(), out = rim(f, 1.1).clone().sub(from)
      leaflet(b, from, out.normalize(), normal, 0.0038, 0.0017, colour(k % 3 ? '#38401c' : '#54491f'), { rows: 1, cols: 1, tile: 0, fold: 0, droop: 0, shape: (t) => 0.75 + 0.35 * t, wisp: true, light: 0.9 })
    }
  }
}

// King fern. A few huge, glossy fronds, twice divided into long blunt pinnules.
function king(b) {
  const { base, accent, rng, random, phase, varied } = b
  const flesh = colour('#3c4a26'), bark = colour('#2c2018'), count = b.m.count
  // The swollen stock keeps the ear-shaped feet of old fronds.
  b.bead(v(0, 0.12, 0), 0.17, 0.13, bark, { rows: 8, cols: 14, tile: 0, shape: (z, a) => 1 + 0.12 * cos(5 * a + 3 * z) })
  for (let i = 0; i < 12; i++) b.bead(polar(i * turn, 0.13, 0.05 + 0.012 * i), 0.045, 0.06, varied(bark, 0.7), { rows: 4, cols: 6, tile: 0 })
  for (let i = 0; i < count; i++) {
    const outer = 1 - (i + 0.5) / count, a = phase + i * turn, L = 2.6 * (0.86 + 0.16 * rng()) * (0.86 + 0.16 * outer)
    const from = 1.48 - 0.2 * outer, to = 0.1 - 0.75 * outer + 0.12 * random()
    const line = spine(polar(a, 0.08, 0.12), a, L, (s) => from + (to - from) * s ** 1.9, { sway: 0.05 * random() })
    const green = varied(mix(base, accent, 0.3 * rng()), 0.3), rib = mix(green, colour('#8a9a55'), 0.4)
    stalk(b, line, 0.024, 0.005, flesh, { rows: 18, cols: 8, paint: (t, q, c) => shade(mix(mix(bark, c, min(1, 6 * t)), rib, max(0, t * 1.3 - 0.4)), 0.95) })
    ranks(line, 8, 0.36, 0.95, (u) => 0.22 + 0.5 * u * u, (s, u, side, at, d, n) => {
      const reach = 0.72 * (1 - 0.6 * u ** 1.7) * (0.94 + 0.1 * rng())
      const foot = at.clone(), along = d.clone().addScaledVector(n, 0.1 * random()).normalize(), face = n.clone().addScaledVector(along, -n.dot(along)).normalize()
      feather(foot, along, face, reach, side)
    }, 0.12)
    line.point(1, A)
    const foot = A.clone(), along = line.tangent(1), face = line.normal(1)
    feather(foot, along, face, 0.4, 1)
    function feather(foot, along, face, reach, side) {
      const sag = 0.24, over = along.clone().cross(face), pairs = max(6, round(reach / 0.066))
      b.sweep((t) => shift(foot, along, reach * t).addScaledVector(face, -sag * reach * t * t), (t) => 0.0062 - 0.0045 * t, rib, { rows: 5, cols: 4, minRows: 3 })
      for (let j = 0; j <= pairs; j++)
        for (const w of j === pairs ? [0] : [-1, 1]) {
          const q = j === pairs ? 0.99 : 0.07 + (0.92 * (j + 0.5 + 0.15 * w)) / pairs
          A.copy(foot).addScaledVector(along, reach * q).addScaledVector(face, -sag * reach * q * q)
          D.copy(over).multiplyScalar(w).addScaledVector(along, w ? 0.42 + 0.3 * q : 1).addScaledVector(face, -0.5 * q * sag).normalize()
          leaflet(b, A, D, face, (0.172 - 0.055 * q * q) * (0.94 + 0.1 * rng()), 0.0195, green, {
            rows: 5, minRows: 3, shape: (t) => (1 - t ** 5) ** 0.7 * min(1, 0.62 + 4 * t), droop: 0.17, curve: -0.05 * w, fold: 0.16, wave: 0.13, waves: 1.5,
            paint: (t, x, c) => { if (x === 0) c.lerp(rib, 0.35) },
          })
        }
    }
  }
  koru(b, polar(phase + 2.2, 0.05, 0.12), phase + 2.2, 0.95, 0.085, 0.02, mix(flesh, accent, 0.25), { lean: 1.45, turns: 2, scales: 40, scale: colour('#4d3a22') })
}

// Button fern. Low, spreading fronds with two neat rows of round leaflets.
function button(b) {
  const { base, accent, rng, random, phase, varied } = b
  const rib = colour('#5b3320'), count = b.m.count
  const round_ = (t) => sqrt(max(0, 1 - (2 * t - 1) ** 2)) * 1.02 + 0.03
  for (let i = 0; i < count; i++) {
    const outer = 1 - (i + 0.5) / count, a = phase + i * turn, L = 0.36 * (0.75 + 0.35 * rng()) * (0.75 + 0.3 * outer)
    const from = 1.25 - 0.62 * outer, to = 0.05 - 0.6 * outer + 0.3 * random()
    const line = spine(polar(a, 0.018), a, L, (s) => from + (to - from) * min(1, s * 1.25) ** 0.8, { sway: 0.22 * random(), ground: 0.012 })
    const old = varied(mix(base, accent, 0.25 * rng()), 0.35), young = mix(accent, colour('#8fb04c'), 0.45)
    stalk(b, line, 0.0016, 0.0008, rib)
    // The rib is rough with short rusty hairs.
    for (let k = 0; k < 16; k++) {
      line.point(0.04 + 0.056 * k, A)
      D.copy(polar(k * turn, 0.8, 0.5))
      leaflet(b, A, D, polar(k * turn, -0.5, 0.8), 0.0048, 0.0005, colour('#93603a'), { rows: 1, cols: 1, tile: 0, wisp: true })
    }
    const fresh = i > count - 5
    ranks(line, round(20 * L / 0.36), 0.16, 0.985, (u) => 0.12 + 0.35 * u ** 3, (s, u, side, at, d, n) => {
      const size = 0.0198 * (1 - 0.45 * u ** 3) * (0.92 + 0.14 * rng())
      D.addScaledVector(N, 0.12 + 0.22 * random()).normalize()
      leaflet(b, A.addScaledVector(D, 0.0014), D, n, size, size * 0.41, varied(fresh ? young : mix(old, young, 0.35 * u ** 2), 0.25), {
        rows: 6, cols: 4, shape: round_, droop: 0.12, fold: -0.12, minRows: 3, minCols: 2, light: 0.9,
        paint: (t, x, c) => c.multiplyScalar(1 + 0.06 * (1 - abs(x))),
      })
    }, 0.24)
  }
}

// Umbrella fern. Each thin stalk ends in forking arms that spread and hang
// like a parasol. Older stalks grow on and open a second one above.
function umbrella(b) {
  const { base, accent, rng, random, phase, varied } = b
  const rib = mix(base, colour('#a58a45'), 0.5), scale = colour('#8a5f35'), count = b.m.count
  const arm = (at, a, L, from, to, green, start) => {
    const line = spine(at, a, L, (s) => from + (to - from) * s, { sway: 0.05 * random() })
    stalk(b, line, 0.0017, 0.0007, rib, { rows: 6, cols: 4, minRows: 4 })
    ranks(line, round(33 * (1 - start) * L / 0.36), start, 0.995, (u) => 0.32 + 0.4 * u ** 3, (s, u, side, at, d, n) =>
      leaflet(b, at, d, n, 0.0285 * min(1, 0.55 + 2.6 * u) * (1 - u ** 4.5) ** 0.8 + 0.002, 0.0043, green, { rows: 2, cols: 1, shape: (t) => 1 - 0.55 * t, droop: 0.06, fold: 0, curve: -0.06 * side, wisp: true, light: 0.9 }), 0.1)
    return line
  }
  for (let i = 0; i < count; i++) {
    const a = phase + i * turn, r = i ? 0.44 * sqrt((i + 0.2) / count) : 0, foot = polar(a, r)
    const tiers = i < count * 0.45 ? 2 : 1, h = (tiers === 2 ? 0.37 : 0.28) + 0.16 * rng()
    let low = foot
    for (let tier = 0; tier < tiers; tier++) {
      const lean = polar(a + 0.6 * random(), 0.05 + 0.03 * rng()), rise = tier ? 0.2 + 0.05 * rng() : h, high = shift(low, lean, 1).setY(low.y + rise)
      b.sweep((t) => mix(low, high, t).addScaledVector(lean, 0.5 * t * (1 - t)), (t) => (0.0034 - 0.0008 * t) * (tier ? 0.75 : 1), rib, { rows: 5, cols: 5, minRows: 2, tile: 0 })
      const green = varied(mix(base, accent, tier || tiers === 1 ? 0.4 + 0.4 * rng() : 0.15 * rng()), 0.35)
      // Two main arms fork twice, always turning a little further around.
      const spin = a + 1.1 * random(), size = 0.33 * (0.85 + 0.22 * rng()) * (tier ? 0.82 : 1)
      for (const s of [-1, 1])
        for (const f of [-1, 1]) {
          const q = spin + s * (pi / 2) + f * 0.62, short = 0.035 * size / 0.33
          const line = spine(high, q, short, () => 0.35)
          stalk(b, line, 0.002, 0.0016, rib, { rows: 2, cols: 4, minRows: 1 })
          const fork = line.point(1)
          for (const g of [-1, 0, 1]) arm(fork, q + g * 0.52 + 0.08 * random(), size * (1 - 0.1 * abs(g)) * (0.93 + 0.12 * rng()), 0.42 - 0.06 * abs(g), -0.95 + 0.16 * random(), green, 0.03)
        }
      // A scaly bud rests in the centre of the parasol.
      b.bead(high, 0.0045, 0.008, scale, { rows: 3, cols: 5, fine: true })
      low = high
    }
  }
}

// Puawānanga. Twisted old stems climb to a hanging tangle of leathery leaves
// in threes, covered with white six-pointed stars.
function clematis(b) {
  const { base, accent, rng, random, phase, varied } = b
  const wood = colour('#75604a'), white = colour('#f9fcff'), shadeWhite = colour('#eaf3e6'), gold = colour('#f2c81c')
  const lead = (k) => (t) => v(0.055 * sin(6 * t + 2.1 * k) + 0.16 * t * t * cos(phase + 2.1 * k), 1.85 * t, 0.055 * cos(6 * t + 2.1 * k) + 0.16 * t * t * sin(phase + 2.1 * k))
  const stems = [0, 1, 2].map((k) => {
    const path = lead(k)
    b.sweep(path, (t) => 0.02 - 0.008 * t - 0.003 * k, wood, { rows: 26, cols: 7, minRows: 9, minCols: 4, sculpt: (pt, o, t, q) => mix(o, pt, 1 + 0.2 * cos(3 * q + 22 * t)) })
    return path
  })
  const ovate = (t) => sqrt(max(0, min(1, 0.02 + 2.6 * t))) * (1 - t ** 2.4) * 1.08
  const D2 = v(), F = v()
  function leaf(at, dir, size, green) {
    // Leaflets turn their upper faces to the light.
    F.copy(dir).multiplyScalar(-dir.y).add({ x: 0, y: 1, z: 0 }).addScaledVector(polar(tau * rng()), 0.35).normalize()
    const hand = shift(at, dir, size * 0.55), over = dir.clone().cross(F).normalize(), face = over.clone().cross(dir).normalize()
    b.stem(at, hand, 0.0013, 0.001, mix(green, wood, 0.3), { cols: 3 })
    for (const s of [-1, 0, 1]) {
      D2.copy(dir).multiplyScalar(s ? 0.2 : 1).addScaledVector(over, s).normalize()
      const heel = shift(hand, D2, size * (s ? 0.06 : 0.12))
      leaflet(b, heel, D2, face, size * (s ? 1.02 : 1.2), size * 0.33, green, {
        rows: 3, cols: 2, shape: ovate, droop: 0.2, fold: 0.12, minRows: 3, paint: (t, x, c) => { if (x === 0) c.lerp(accent, 0.24) },
      })
    }
  }
  function star(at, axis, r) {
    const side = polar(tau * rng(), 1, 0)
    side.addScaledVector(axis, -side.dot(axis)).normalize()
    const over = axis.clone().cross(side), petals = rng() < 0.2 ? 7 : 6, open = 0.12 + 0.35 * rng()
    for (let k = 0; k < petals; k++) {
      const q = (k * tau) / petals + 0.08 * random(), out = side.clone().multiplyScalar(cos(q)).addScaledVector(over, sin(q))
      const d = out.clone().addScaledVector(axis, open).normalize(), n = axis.clone().addScaledVector(d, -axis.dot(d)).normalize()
      leaflet(b, shift(at, d, 0.04 * r), d, n, r * (0.94 + 0.1 * rng()), r * 0.235, white, {
        rows: 3, cols: 2, tile: 2, shape: (t) => min(1, 0.3 + 2 * t) * (1 - t ** 4.5) ** 0.7, droop: 0.16 * random() + 0.08, fold: 0.22, light: 1.0,
        paint: (t, x, c) => { c.copy(white).multiplyScalar(1.03 - 0.03 * abs(x)); if (t < 0.3) c.lerp(shadeWhite, 0.6) },
      })
    }
    b.bead(shift(at, axis, r * 0.07), r * 0.14, r * 0.11, colour('#dcc93a'), { axis, rows: 3, cols: 6 })
    for (let k = 0; k < 9; k++) {
      const q = k * turn, reach = 0.12 + 0.32 * sqrt(k / 9)
      const d = side.clone().multiplyScalar(cos(q) * reach).addScaledVector(over, sin(q) * reach).addScaledVector(axis, 0.36 - 0.35 * reach)
      const long = r * d.length()
      d.normalize()
      F.copy(axis).addScaledVector(d, -axis.dot(d))
      if (F.lengthSq() < 0.01) F.copy(side)
      leaflet(b, at, d, F.normalize(), long, r * 0.034, gold, { rows: 2, cols: 1, tile: 2, fold: 0, droop: 0, shape: (t) => (t < 0.9 ? 0.55 : 1.4), wisp: true, light: 0.95 })
    }
  }
  const shoots = b.m.count
  for (let i = 0; i < shoots; i++) {
    // Most shoots spill from the top and hang to the ground. Some scramble low.
    const low = i % 5 === 4, t0 = low ? 0.05 + 0.3 * rng() : 0.45 + 0.55 * ((i * 0.7549) % 1) ** 0.6, at = stems[i % 3](t0), a = phase + i * turn, L = low ? 0.6 + 0.3 * rng() : (0.55 + 0.5 * rng()) + 0.85 * t0
    const from = (low ? 0.7 : 0.25) + 0.7 * rng(), to = low ? -0.9 : -1.5 + 0.12 * random()
    const line = spine(at, a, L, (s) => from + (to - from) * min(1, (low ? 1.12 : 2.1) * s) ** 0.8, { sway: 0.2 * random() })
    b.sweep((t) => line.point(t), (t) => 0.0045 - 0.0033 * t, mix(wood, base, 0.3), { rows: 10, cols: 4, minRows: 5 })
    const nodes = round(3 + 5.2 * L)
    for (let j = 0; j < nodes; j++) {
      const s = 0.1 + (0.9 * (j + 0.5 * rng())) / nodes, node = line.point(s), tan = line.tangent(s)
      for (const side of [-1, 1]) {
        const q = j % 2 ? 0.35 : 1.25, dir = line.side.clone().multiplyScalar(side * cos(q)).addScaledVector(line.normal(s, N), sin(q) * (side > 0 ? 1 : 0.35)).addScaledVector(tan, 0.35).normalize()
        leaf(node, dir, 0.09 * (0.8 + 0.4 * rng()), varied(mix(base, accent, 0.25 * rng()), 0.4))
      }
      // Flowers open in loose groups above the leaves on the outer half.
      if (s < 0.3 || (j + i) % 2) continue
      const group = 1 + round(1.9 * rng())
      for (let k = 0; k < group; k++) {
        const face = polar(a + (k - 1) * 0.8 + 0.35 * random(), 0.75, 0.75).normalize().addScaledVector(tan, 0.25 * random())
        const tip = shift(node, polar(a + (k - 1) * 1.15 + 0.4 * random(), 0.62, 0.72), 0.12 + 0.05 * rng())
        b.stem(node, tip, 0.0013, 0.0011, mix(base, colour('#a6b06a'), 0.5), { cols: 3 })
        star(tip, face.normalize(), 0.066 * (0.84 + 0.3 * rng()))
      }
    }
  }
}

// Kiekie. Ringed climbing stems end in heavy tufts of long, narrow, arching
// leaves above a collar of dead ones.
function kiekie(b) {
  const { base, accent, rng, random, phase, varied } = b
  const wood = colour('#8b7254'), dead = colour('#9a7c50'), cream = colour('#fbffee')
  const strap = (t) => min(1, 0.7 + 3 * t) * (1 - t ** 3) + 0.02
  const tuft = (at, axis, count, L, bloom) => {
    // The heart of a flowering tuft stays open around its bracts.
    for (let i = 0; i < count * (bloom ? 0.62 : 1); i++) {
      const u = (i + 0.5) / count, a = phase + i * turn, long = L * (0.82 + 0.3 * rng()) * (1 - 0.35 * u ** 4)
      const old = i < count * 0.1, from = old ? -0.25 : 0.3 + 1.17 * u ** 0.8, to = old ? -1.52 : from - 1.7 + 0.5 * u + 0.25 * random()
      const root = shift(at, axis, 0.15 * u - 0.05).add(polar(a, 0.012))
      const line = spine(root, a, long, (s) => from + (to - from) * s ** 1.3, { sway: 0.12 * random(), steps: 14 })
      const c = old ? varied(dead, 0.7) : varied(mix(base, accent, 0.55 * rng()), 0.45), half = 0.0235 * (old ? 0.75 : 1)
      b.patch(8, 2, 1, (w, t) => {
        const x = 2 * w - 1, e = half * strap(t)
        line.point(t, P)
        line.normal(t, N)
        P.addScaledVector(line.side, x * e).addScaledVector(N, 0.42 * abs(x) * e)
        C.copy(c).multiplyScalar(0.72 + 0.42 * sqrt(t) + (x ? 0 : -0.08))
        if (t === 0) C.lerp(cream, old ? 0 : 0.35)
        return sample
      }, { minRows: 4, minCols: 1, flutter: true, fine: i % 4 === 3 })
    }
    if (!bloom) return
    // Fleshy cream bracts open around three upright spikes.
    const top = shift(at, axis, 0.19)
    b.stem(shift(at, axis, 0), top, 0.017, 0.02, mix(base, cream, 0.5), { cols: 6 })
    for (let i = 0; i < 9; i++) {
      const a = i * turn, d = polar(a, 0.45 + 0.6 * (1 - i / 9), 0.8), n = polar(a, -0.8, 0.45 + 0.6 * (1 - i / 9))
      leaflet(b, shift(top, polar(a), 0.012), d.normalize(), n.normalize(), 0.27 * (1.1 - 0.35 * i / 9), 0.043, cream, { rows: 5, tile: 2, shape: (t) => min(1, 0.6 + 2 * t) * (1 - t ** 2.4), droop: 0.12, fold: 0.35, light: 1, minRows: 3 })
    }
    for (let i = 0; i < 3; i++) {
      const d = polar(i * 2.1, 0.25, 1).normalize(), foot = shift(top, polar(i * 2.1), 0.012)
      b.sweep((t) => shift(foot, d, 0.13 * t), (t) => 0.012 * sqrt(1.02 - t ** 6), mix(cream, colour('#cdbd72'), 0.5), { rows: 6, cols: 7, tile: 3 })
    }
  }
  const count = b.m.count
  for (let i = 0; i < count; i++) {
    // Stems creep in from their own roots, climb past each other and lean out at unequal heights.
    const a = phase + i * turn, low = i === count - 1, h = low ? 0.42 : 2.2 - 1.35 * (i / (count - 1)) ** 0.85 + 0.12 * random()
    const foot = 0.2 + 0.3 * rng(), out = low ? 0.62 : 0.16 + 0.5 * (i / count) + 0.12 * rng(), lean = a + 2.4 + 0.5 * random()
    const path = (t) => {
      const q = (1 - t) ** 2.4, e = t ** 2.2, w = 5.2 * t * h + a
      return v(
        foot * q * cos(a) + out * e * cos(lean) + 0.06 * sin(pi * t) * cos(w) + 0.1 * t,
        0.012 + h * t ** 1.3,
        foot * q * sin(a) + out * e * sin(lean) + 0.06 * sin(pi * t) * sin(w),
      )
    }
    const rows = round(14 + 22 * h)
    b.sweep(path, (t) => 0.021 - 0.004 * t, wood, {
      rows, cols: 8, minRows: 8, minCols: 4,
      // Raised rings mark the fallen leaves.
      sculpt: (pt, o, t) => mix(o, pt, round(t * rows) % 2 ? 1.13 : 0.93),
      paint: (t, q, c) => shade(c, round(t * rows) % 2 ? 1.08 : 0.72),
    })
    // Short clinging roots reach sideways in combs. A few long ones hang free.
    for (let k = 0; k < 15 * h; k++) {
      const s = 0.08 + 0.8 * rng(), at = path(s), q = a + 1.1 * random() + (k % 2 ? 0 : pi), long = k % 5 === 0
      const drop = long ? min(at.y, 0.25 + 0.4 * rng()) : min(at.y, 0.07 + 0.12 * rng())
      leaflet(b, at, polar(q, long ? 0.22 : 1, long ? -1 : -0.25).normalize(), polar(q, long ? 1 : 0.3, long ? 0.2 : 1).normalize(), drop, long ? 0.0042 : 0.004, varied(mix(wood, dead, 0.4), 0.4), { rows: 4, cols: 1, tile: 0, fold: 0, droop: 0.35, shape: (t) => 1 - 0.7 * t, wisp: true, flutter: false })
    }
    const at = path(1), axis = path(1).sub(path(0.95)).normalize().add(v(0, 0.75, 0)).normalize()
    tuft(at, axis, 46, (low ? 0.62 : 0.78) * (0.88 + 0.2 * rng()), i < 3)
  }
}

export const newZealandFerns = {
  nzCrown: crown,
  nzKiokio: kiokio,
  nzHen: hen,
  nzShining: shining,
  nzPlume: plume,
  nzKidney: kidney,
  nzKing: king,
  nzButton: button,
  nzUmbrella: umbrella,
  nzClematis: clematis,
  nzKiekie: kiekie,
}
