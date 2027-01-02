// Flowering shrubs, small flowering trees and heath. CPU only: no renderer, shader or DOM. Metres, y up, stem base at the origin.
import * as THREE from 'three'
import { build, closeBlade, limbs, skeleton, stream } from './branching.js'
import {treeOptics} from './leaf-optics.js'

const bush = { trunk: 0.15, step: 0.15, reach: 0.8, kill: 0.26, crook: 0.4, bark: 0x6a5a48, tip: 0.005, stems: 5 }
/**
 * `frame` holds the branch fields of `treeForms`. `leaf` is length and width, `whorl` the leaves round a shoot, `fill` the shoots on each piece of thin wood, `droop` how far they hang.
 * `flower` is a `truss` (ball of funnels), `cup` (single bloom), `open` (flat five petals), `double` (`rings` of petals round a `heart`) or `raceme` (hanging chain).
 * `whips` adds arching canes that bow over to the ground: `count`, `length` and `rise` in metres.
 * Forms with `shoots` instead of a `frame` are cushions of upright shoots with needles.
 */
export const shrubForms = {
  rhododendron: { frame: { ...bush, crown: [1.75, 1.35, 1.75], centre: 1.2, points: 520 }, fill: 5, leaf: [0.15, 0.046], whorl: 9, droop: 0.35, green: [0x2f4a27, 0x3a572e, 0x27401f], flower: 'truss', count: 15, size: 0.036, ball: 0.062, petals: 5, colour: 0xb27bb8, eye: 0x7d3f86, share: 0.2 },
  azalea: { frame: { ...bush, crown: [1.15, 0.85, 1.15], centre: 0.95, points: 430, step: 0.12, reach: 0.65, kill: 0.21 }, fill: 6, leaf: [0.07, 0.025], whorl: 7, droop: -0.35, green: [0x5b7a34, 0x6b8a3e, 0x4c692b], flower: 'truss', count: 9, size: 0.03, ball: 0.045, petals: 5, colour: 0xe58a2f, eye: 0xc8482a, share: 0.27, stamens: true },
  magnolia: { frame: { ...bush, trunk: 1, stems: 2, crown: [1.9, 2.1, 1.9], centre: 2.7, points: 480, step: 0.2, reach: 1, kill: 0.34, tip: 0.007, bark: 0x7d776c }, fill: 4, leaf: [0.19, 0.078], whorl: 8, droop: 0.1, green: [0x3c5a2b, 0x4a6b33, 0x314d25], flower: 'cup', size: 0.13, petals: 9, colour: 0xf6f0e2, eye: 0xc9b26a, share: 0.09 },
  wildRose: { frame: { ...bush, crown: [1.1, 0.75, 1.1], centre: 0.85, points: 430, step: 0.12, reach: 0.65, kill: 0.21, crook: 0.55, bark: 0x5f4a38 }, fill: 9, leaf: [0.046, 0.027], whorl: 8, droop: 0, green: [0x4b6c30, 0x5b7d3a, 0x3e5b28], flower: 'open', size: 0.032, petals: 5, colour: 0xe79ab4, eye: 0xe6c95a, share: 0.2 },
  laburnum: { frame: { ...bush, trunk: 1.7, stems: 2, crown: [1.8, 1.7, 1.8], centre: 3.5, points: 480, step: 0.2, reach: 1, kill: 0.34, tip: 0.007, bark: 0x5e6047 }, fill: 6, leaf: [0.062, 0.028], whorl: 9, droop: 0.15, green: [0x5d7d3c, 0x6c8c47, 0x4e6c32], flower: 'raceme', count: 20, size: 0.023, length: 0.3, petals: 3, colour: 0xf0c92c, eye: 0xc9921c, share: 0.3 },
  bramble: { frame: { ...bush, crown: [1.5, 0.62, 1.5], centre: 0.62, points: 420, step: 0.13, reach: 0.7, kill: 0.23, crook: 0.6, tip: 0.0042, bark: 0x6b4b43, stems: 7 }, whips: { count: 13, length: 2.3, rise: 1.15 }, fill: 6, leaf: [0.085, 0.056], whorl: 6, droop: 0.3, green: [0x4a662f, 0x5b7a3a, 0x3c5528], flower: 'open', size: 0.021, petals: 5, colour: 0xf2e6ea, eye: 0xc9b98a, share: 0.16 },
  oleander: { frame: { ...bush, crown: [1.25, 1.35, 1.25], centre: 1.75, points: 420, step: 0.16, crook: 0.18, up: 0.5, bark: 0x7c7462, stems: 9 }, fill: 5, leaf: [0.155, 0.023], whorl: 9, droop: 0.12, green: [0x4b6a44, 0x5a7a50, 0x3e5a39], flower: 'truss', count: 9, size: 0.038, ball: 0.06, petals: 5, colour: 0xe38ba4, eye: 0xb84a6c, share: 0.24 },
  laurel: { frame: { ...bush, crown: [1.3, 1.8, 1.3], centre: 1.85, points: 620, step: 0.18, reach: 0.95, kill: 0.3, crook: 0.2, up: 0.3, bark: 0x5b564a, stems: 6 }, fill: 10, leaf: [0.11, 0.042], whorl: 9, droop: 0.05, green: [0x2f4a24, 0x3b5a2d, 0x263d1e], flower: 'truss', count: 6, size: 0.008, ball: 0.012, petals: 4, colour: 0xe6dc9a, eye: 0xcdbb5c, share: 0.1 },
  myrtle: { frame: { ...bush, crown: [0.9, 0.8, 0.9], centre: 0.78, points: 480, step: 0.11, reach: 0.6, kill: 0.18, bark: 0x7a5a45, stems: 7 }, fill: 9, leaf: [0.044, 0.021], whorl: 9, droop: 0, green: [0x35522a, 0x436334, 0x2b4422], flower: 'open', size: 0.015, petals: 5, colour: 0xf7f3e8, eye: 0xe9dfae, share: 0.2 },
  broom: { shoots: 420, height: 2.1, spread: 1.25, needle: 0.02, rows: 11, side: 0.8, green: [0x4f6b3a, 0x5d7a43, 0x43602f], bark: 0x55703c, bells: 0.34, size: 0.03, colour: 0xf4c81f, eye: 0xdca214, share: 0.8 },
  treePeony: { frame: { ...bush, crown: [0.72, 0.5, 0.72], centre: 0.8, points: 260, step: 0.11, reach: 0.6, kill: 0.2, bark: 0x7a6752 }, fill: 4, leaf: [0.13, 0.05], whorl: 9, droop: 0.4, green: [0x55743f, 0x64834b, 0x476536], flower: 'double', rings: 5, size: 0.085, petals: 9, colour: 0xe7a9bd, eye: 0xc25c84, heart: 0xe8bd4a, share: 0.16 },
  camellia: { frame: { ...bush, crown: [0.75, 1.05, 0.75], centre: 1.25, points: 520, step: 0.115, reach: 0.65, kill: 0.21, bark: 0x85796a }, fill: 5, leaf: [0.085, 0.043], whorl: 8, droop: 0.15, green: [0x26441f, 0x315227, 0x1e381a], flower: 'double', rings: 5, size: 0.043, petals: 7, colour: 0xc2203a, eye: 0x9c142c, heart: 0xdcae3e, share: 0.13 },
  chinaRose: { frame: { ...bush, crown: [0.55, 0.48, 0.55], centre: 0.62, points: 260, step: 0.09, reach: 0.5, kill: 0.16, crook: 0.5, bark: 0x5d5a38 }, fill: 6, leaf: [0.045, 0.024], whorl: 7, droop: 0.1, green: [0x3f5f2e, 0x4e7038, 0x5f4a34], flower: 'double', rings: 4, size: 0.034, petals: 6, colour: 0xd8607f, eye: 0xb83a5e, heart: 0xb83a5e, share: 0.22 },
  hydrangea: { frame: { ...bush, crown: [0.8, 0.52, 0.8], centre: 0.82, points: 260, step: 0.11, reach: 0.6, kill: 0.2, bark: 0x8a7a60 }, fill: 4, leaf: [0.125, 0.075], whorl: 8, droop: 0.4, green: [0x4c7034, 0x5b8040, 0x3e602b], flower: 'truss', count: 38, size: 0.017, ball: 0.062, petals: 4, open: 1, colour: 0xdc9fb6, eye: 0xefe4cf, share: 0.2 },
  furze: { shoots: 460, height: 1.15, spread: 0.85, needle: 0.03, rows: 15, side: 0.7, green: [0x3f5a2c, 0x4c6833, 0x344c25], bark: 0x5a4c38, bells: 0.7, size: 0.02, colour: 0xf2c21d, eye: 0xd99a12, share: 0.75 },
  heath: { shoots: 230, height: 0.34, spread: 0.36, needle: 0.0085, rows: 24, green: [0x40562f, 0x4d6537, 0x354a28], bark: 0x5d4a3a, bells: 0.42, size: 0.0062, colour: 0xb45d92, eye: 0x7e3a68, share: 0.85 }
}

/** Collects triangles in linear vertex colours; faces turn towards their shading normal. */
function sheet(close = false) {
  const pos = [], nor = [], uv = [], col = [], u = new THREE.Vector3(), v = new THREE.Vector3()
  let part=0
  const put = (p, n, c, k) => { pos.push(p.x, p.y, p.z); nor.push(n.x, n.y, n.z); uv.push(part||p.x, part||close ? -1 : p.y); col.push(c.r * k, c.g * k, c.b * k) }
  let id = 0
  return {
    close,
    set part(value){part=value},
    // One blade with its true outline. `P(across, along)` gives the place in space.
    blade(P, X, dir, n, c, k) {
      const e = id++, m = new THREE.Vector3(), first = pos.length
      for (const [x, t] of closeBlade) { const p = P(x, t); m.copy(n).addScaledVector(X, -0.3 * x).addScaledVector(dir, 0.35 * (t - 0.35)).normalize(); put(p, m, c, k * (0.86 + 0.14 * Math.min(1, t * 3))); uv[uv.length - 2] = e % 64 + 0.5 + 0.48 * x; uv[uv.length - 1] = t }
      // The front of the outline follows the shading normal.
      const q = i => new THREE.Vector3(pos[first + i * 3], pos[first + i * 3 + 1], pos[first + i * 3 + 2]), a = q(3), flip = q(4).sub(a).cross(q(5).sub(a)).dot(n) < 0
      if (flip) for (let i = first / 3; i < pos.length / 3; i += 3) for (const [list, w] of [[pos, 3], [nor, 3], [uv, 2], [col, 3]]) for (let j = 0; j < w; j++) { const s = list[(i + 1) * w + j]; list[(i + 1) * w + j] = list[(i + 2) * w + j]; list[(i + 2) * w + j] = s }
    },
    tri(a, b, c, n, ca, cb = ca, cc = cb, ka = 1, kb = ka, kc = kb) {
      const flip = u.subVectors(b, a).cross(v.subVectors(c, a)).dot(n) < 0
      put(a, n, ca, ka); if (flip) { put(c, n, cc, kc); put(b, n, cb, kb) } else { put(b, n, cb, kb); put(c, n, cc, kc) }
    },
    geometry: () => build(pos, nor, uv, col)
  }
}
/** Local frame round `y`. */
function frame(y, turn = 0) {
  const Y = y.clone().normalize(), X = new THREE.Vector3(Math.abs(Y.x) < 0.9 ? 1 : 0, 0, Math.abs(Y.x) < 0.9 ? 0 : 1).cross(Y).normalize().applyAxisAngle(Y, turn)
  return { X, Y, Z: new THREE.Vector3().crossVectors(X, Y) }
}
const at = (o, X, x, Y, y, Z, z) => new THREE.Vector3(o.x + X.x * x + Y.x * y + Z.x * z, o.y + X.y * x + Y.y * y + Z.y * z, o.z + X.z * x + Y.z * y + Z.z * z)

/** Petals round an axis: `open` 1 lies flat, 0 closes to a tube; `round` ones have broad tips. */
function bloom(S,o,axis,options){
  S.part=-1
  petalsOf(S,o,axis,options)
  S.part=0
}
function petalsOf(S, o, axis, { size, petals, open, width, colour, eye, n, turn, step = 1, k = 1, round = false }) {
  const { X, Y, Z } = frame(axis, turn), centre = at(o, X, 0, Y, size * (1 - open) * 0.1, Z, 0), w = width * Math.PI / petals
  if (S.close) {
    // Rounded petals: narrow at the claw, broad and slightly notched at the rim, bowed outwards.
    const rows = [[0.03, 0.7], [0.4, 0.86], [0.72, 1], [0.93, 0.8], [1, 0.42]], reach = 0.45 + 0.6 * open, lift = 1 - open
    for (let i = 0; i < petals; i++) {
      const a = i / petals * Math.PI * 2, P = ([t, b], s) => { const e = a + s * b * Math.min(w * 1.06, 1.15) * (1 - 0.25 * t), d = reach * t * (s ? 1 : t === 1 ? 0.97 : 1); return at(o, X, Math.cos(e) * size * d, Y, size * (lift * (0.3 + 0.76 * t) * Math.min(1, t * 3) + 0.16 * t * (1 - t) + 0.05 * Math.abs(s) * t + (i % 2) * 0.03), Z, Math.sin(e) * size * d) }
      const tone = t => eye.clone().lerp(colour, Math.min(1, t * 2.4)), light = t => k * (0.93 + 0.13 * t)
      for (let j = 1; j < rows.length; j++) for (const s of [-1, 1]) {
        const p = rows[j - 1], q = rows[j], cp = tone(p[0]), cq = tone(q[0]), e = s < 0 ? 0.8 : 0.9
        S.tri(P(p, 0), P(p, s), P(q, s), n, cp, cp, cq, light(p[0]), light(p[0]) * e, light(q[0]) * e); S.tri(P(p, 0), P(q, s), P(q, 0), n, cp, cq, cq, light(p[0]), light(q[0]) * e, light(q[0]))
      }
    }
    return
  }
  for (let i = 0; i < petals; i += step) {
    const a = i / petals * Math.PI * 2, P = (da, d, h) => at(o, X, Math.cos(a + da) * size * d, Y, size * h, Z, Math.sin(a + da) * size * d), rise = 1 - open
    const l = P(-w, 0.62 * (0.35 + 0.65 * open), rise * 0.75 + 0.12), q = P(w, 0.62 * (0.35 + 0.65 * open), rise * 0.75 + 0.12), tip = P(0, 0.45 + 0.6 * open, rise + 0.06)
    if (round) { const e = P(-w * 0.62, 0.42 + 0.55 * open, rise + 0.08), g = P(w * 0.62, 0.42 + 0.55 * open, rise + 0.08); S.tri(centre, l, q, n, eye, colour, colour, k); S.tri(l, e, q, n, colour, colour, colour, k, k * 1.08, k); S.tri(e, g, q, n, colour, colour, colour, k * 1.08, k * 1.02, k); S.tri(e, tip, g, n, colour, colour, colour, k * 1.08, k * 1.12, k * 1.02); continue }
    S.tri(centre, l, q, n, eye, colour, colour, k); S.tri(l, tip, q, n, colour, colour, colour, k, k * 1.08, k)
  }
}

function leaf(S, o, dir, up, l, w, droop, c, n, k, level) {
  const X = new THREE.Vector3().crossVectors(dir, up).normalize(), Z = new THREE.Vector3().crossVectors(X, dir).normalize(), P = (x, t) => at(o, X, x * w / 2, dir, l * t, Z, -droop * l * t * t + Math.abs(x) * w * 0.16)
  if (S.close) return S.blade(P, X, dir, n, c, k)
  if (level) { const a = P(0, 0), b = P(-1, 0.5), d = P(1, 0.5), e = P(0, 1); S.tri(a, b, e, n, c, c, c, k * 0.8, k, k * 1.05); S.tri(a, d, e, n, c, c, c, k * 0.75, k * 0.9, k); return }
  const m = [P(0, 0), P(0, 0.4), P(0, 0.75), P(0, 1)]
  for (const s of [-1, 1]) {
    const a = P(s, 0.4), b = P(s * 0.8, 0.75), q = k * (s > 0 ? 1 : 0.88)
    S.tri(m[0], a, m[1], n, c, c, c, k * 0.8, q, k * 1.2); S.tri(m[1], a, b, n, c, c, c, k * 1.2, q, q); S.tri(m[1], b, m[2], n, c, c, c, k * 1.2, q, k * 1.15); S.tri(m[2], b, m[3], n, c, c, c, k * 1.15, q, q)
  }
}

/** Canes from the heart of the shrub that rise, bow and hang down outside it. */
function arch(nodes, { count, length, rise }, F, r) {
  for (let i = 0; i < count; i++) {
    const a = i / count * 6.2832 + r.range(-0.3, 0.3), l = length * r.range(0.7, 1.1), top = rise * r.range(0.75, 1.15), start = 0.25, steps = Math.max(4, Math.round(l * 1.25 / F.step)), foot = new THREE.Vector3(Math.cos(a) * 0.08, 0, Math.sin(a) * 0.08), side = r.range(-0.35, 0.35)
    const P = t => { const s = l * 0.85 * t, b = a + side * t * t; return new THREE.Vector3(foot.x + Math.cos(b) * s, Math.max(0.05, start * (1 - t) + top * 4.2 * t * (1 - t) ** 0.8 * 0.62), foot.z + Math.sin(b) * s) }
    for (let k = 0; k <= steps; k++) {
      const p = P(k / steps), dir = P(Math.min(1, (k + 0.5) / steps)).sub(P(Math.max(0, (k - 0.5) / steps))).normalize(), id = nodes.length
      nodes.push({ p, dir, parent: k ? id - 1 : -1, kids: k < steps ? [id + 1] : [], radius: F.tip * (2.2 - 1.2 * k / steps) })
    }
  }
}

function crowned(f, r, bloomAmount, level, close) {
  const F = { ...f.frame }
  if (level) Object.assign(F, { points: Math.round(F.points * (level > 1 ? 0.42 : 0.65)), step: F.step * (level > 1 ? 1.6 : 1.25), reach: F.reach * (level > 1 ? 1.6 : 1.25), kill: F.kill * (level > 1 ? 1.5 : 1.2), tip: F.tip * (level > 1 ? 2.2 : 1.5) })
  const nodes = skeleton(F, r); if (f.whips) arch(nodes, f.whips, F, r)
  const S = sheet(close), greens = f.green.map(g => new THREE.Color(g)), colour = new THREE.Color(f.colour), eye = new THREE.Color(f.eye), middle = new THREE.Vector3(0, F.centre - F.crown[1] * 0.4, 0), up = new THREE.Vector3(0, 1, 0)
  const big = [1, 1.45, 2.5][level], whorl = [f.whorl, Math.ceil(f.whorl * 0.7), 4][level], out = new THREE.Vector3(), twig = new THREE.Vector3(), bark = new THREE.Color(f.frame.bark)
  for (const q of nodes) {
    if (q.parent < 0 || q.radius > F.tip * 2.4) continue
    const end = !q.kids.length, spots = Math.max(1, Math.round(f.fill * (end ? 1 : 0.6) * [1, 0.75, 0.6][level]))
    for (let s = 0; s < spots; s++) {
      // A shoot: it bends to the light and carries its leaves in a whorl under the bud.
      out.copy(q.p).sub(middle).normalize()
      const depth = Math.min(1, Math.hypot(q.p.x / F.crown[0], (q.p.y - F.centre) / F.crown[1], q.p.z / F.crown[2])), axis = q.dir.clone().addScaledVector(out, 0.9).addScaledVector(up, 0.45); axis.x += r.range(-1, 1) * 0.5; axis.z += r.range(-1, 1) * 0.5; axis.normalize()
      const side = new THREE.Vector3(r.range(-1, 1), r.range(-0.7, 0.8), r.range(-1, 1)).normalize().addScaledVector(q.dir, 0.4), o = q.p.clone().addScaledVector(side, s ? f.fill * f.leaf[0] * 0.32 * r.range(0.4, 1.1) + 0.03 : 0).addScaledVector(axis, F.step * r.range(0.1, 0.9)); if (o.y < 0.04) continue
      if (s) { twig.crossVectors(side, axis).normalize().multiplyScalar(F.tip * 0.5); S.part=-2; S.tri(q.p.clone().add(twig), q.p.clone().sub(twig), o, out, bark); S.part=0 }
      const { X, Y, Z } = frame(axis, r() * 6.28), c = r.pick(greens), tone = (0.5 + 0.62 * depth) * r.range(0.85, 1.15)
      for (let i = 0; i < whorl; i++) {
        const a = i * 2.4 + r.range(-0.2, 0.2), lift = r.range(0.05, 0.6), d = new THREE.Vector3().addScaledVector(X, Math.cos(a)).addScaledVector(Z, Math.sin(a)).addScaledVector(Y, lift).normalize(), n = d.clone().multiplyScalar(0.35).addScaledVector(out, 0.75).addScaledVector(up, 0.4).normalize()
        leaf(S, o.clone().addScaledVector(Y, -i * f.leaf[0] * 0.03), d, Y, f.leaf[0] * big * r.range(0.75, 1.12), f.leaf[1] * big * r.range(0.85, 1.1), f.droop, c, n, tone * r.range(0.85, 1.15), level)
      }
      if (!(r() < f.share * [1, 1.35, 2.2][level] * bloomAmount * (end ? 1 : 0.7) * (depth > 0.62 ? 1 : 0.1))) continue
      flower(S, f, r, o.addScaledVector(Y, f.leaf[0] * 0.18), Y, out, colour, eye, level)
    }
  }
  return { wood: limbs(nodes, F, close), leaves: S.geometry(), nodes: nodes.length }
}

function flower(S, f, r, o, Y, out, colour, eye, level) {
  const base = { petals: f.petals, colour, eye }, tone = r.range(0.88, 1.1), size = f.size * r.range(0.88, 1.12), swell = [1, 1.35, 2.3][level]
  if (f.flower === 'cup') return bloom(S, o, Y, { ...base, size: size * (level > 1 ? 1.3 : 1), open: r.range(0.35, 0.8), width: 1.25, n: Y.clone().addScaledVector(out, 0.6).normalize(), turn: r() * 6, step: level > 1 ? 2 : 1, k: tone })
  if (f.flower === 'open') {
    for (let i = 0; i < (level > 1 ? 1 : 3); i++) { const { X, Z } = frame(Y, r() * 6.28), d = Y.clone().addScaledVector(X, r.range(-0.7, 0.7)).addScaledVector(Z, r.range(-0.7, 0.7)).normalize(); bloom(S, o.clone().addScaledVector(d, size * r.range(0.8, 1.8)), d, { ...base, size: size * swell, open: 0.9, width: 1.15, n: d.clone().addScaledVector(out, 0.6).normalize(), turn: r() * 6, k: tone }) }
    return
  }
  if (f.flower === 'double') { // the outer petals lie open, the inner ones stand up round the heart
    const rings = [f.rings, 3, 1][level], wide = size * [1, 1.15, 1.75][level], heart = new THREE.Color(f.heart ?? f.eye), n = Y.clone().addScaledVector(out, 0.6).normalize(), turn = r() * 6
    for (let i = 0; i < rings; i++) {
      const t = i / rings, petals = Math.max(4, Math.round(f.petals * (1 - t * 0.35)))
      bloom(S, o.clone().addScaledVector(Y, wide * 0.1 * i), Y, { size: wide * (1 - t * 0.68), petals, open: Math.max(0.1, 1.02 - t * 1.05), width: 1.45, colour: colour.clone().lerp(eye, t * 0.45), eye: i ? eye : colour.clone().lerp(eye, 0.6), n, turn: turn + i * 0.9, round: true, k: tone * (1.06 - t * 0.22) * r.range(0.94, 1.06) })
    }
    if (!level) bloom(S, o.clone().addScaledVector(Y, wide * 0.42), Y, { size: wide * 0.14, petals: 6, open: 0.8, width: 1.1, colour: heart, eye: heart, n, turn, k: 1 })
    return
  }
  const count = [f.count, Math.round(f.count * 0.6), Math.max(3, Math.round(f.count * 0.25))][level]
  if (f.flower === 'raceme') {
    const foot = o.clone().addScaledVector(out, 0.05), sway = new THREE.Vector3(r.range(-1, 1), 0, r.range(-1, 1)).multiplyScalar(0.12), l = f.length * r.range(0.7, 1.15)
    for (let i = 0; i < count; i++) {
      const t = (i + 0.5) / count, a = i * 2.4, wide = 0.032 * (1 - t * 0.75), p = foot.clone().addScaledVector(sway, t * l * 3); p.y -= t * l; const d = new THREE.Vector3(Math.cos(a), 0.1, Math.sin(a))
      bloom(S, p.addScaledVector(d, wide), d, { ...base, size: size * swell * (1.25 - t * 0.6), open: 0.6, width: 0.9, n: d.clone().addScaledVector(out, 0.5).normalize(), turn: 1.57, k: tone })
    }
    return
  }
  // Truss: funnels point out of the upper two thirds of a ball.
  const { X, Z } = frame(Y, r() * 6.28), ball = f.ball * r.range(0.85, 1.1)
  for (let i = 0; i < count; i++) {
    const h = 1 - (i + 0.5) / count * 1.25, s = Math.sqrt(Math.max(0, 1 - h * h)), a = i * 2.4, d = new THREE.Vector3().addScaledVector(Y, h).addScaledVector(X, Math.cos(a) * s).addScaledVector(Z, Math.sin(a) * s).normalize(), p = o.clone().addScaledVector(Y, ball * 0.4).addScaledVector(d, ball)
    const n = d.clone().addScaledVector(out, 0.5).normalize(); bloom(S, p, d, { ...base, size: size * swell * (S.close ? 1.18 : 1), open: f.open ?? 0.62, width: 1.2, n, turn: r() * 6, k: tone * (0.8 + 0.25 * Math.max(0, h)) * (S.close ? 0.84 + 0.3 * Math.abs(Math.sin(i * 5.1)) : 1) })
    if (f.stamens && !level) { const side = new THREE.Vector3().crossVectors(d, Y).normalize().multiplyScalar(0.0012), tip = p.clone().addScaledVector(d, size * 1.9); tip.y += size * 0.3; S.tri(p.clone().add(side), p.clone().sub(side), tip, n, eye, eye, colour) }
  }
}

function cushion(f, r, bloomAmount, level, close) {
  const S = sheet(close), W = sheet(close), greens = f.green.map(g => new THREE.Color(g)), bark = new THREE.Color(f.bark), colour = new THREE.Color(f.colour), eye = new THREE.Color(f.eye)
  const shoots = Math.round(f.shoots * [1, 0.6, 0.22][level]), rows = Math.round(f.rows * [1, 0.55, 0.3][level]), needle = f.needle * [1, 1.7, 3.6][level], swell = [1, 1.5, 3][level]
  for (let i = 0; i < shoots; i++) {
    const q = Math.sqrt((i + 0.5) / shoots), a = i * 2.39996 + r.range(-0.2, 0.2), lean = q * r.range(0.75, 1.05), dir = new THREE.Vector3(Math.cos(a) * lean * f.spread, f.height * (1 - 0.42 * q * q) * r.range(0.78, 1.12), Math.sin(a) * lean * f.spread), foot = new THREE.Vector3(Math.cos(a) * q * f.spread * 0.22, -0.02, Math.sin(a) * q * f.spread * 0.22)
    // Side shoots leave the main ones part of the way up and spread.
    if (r() < (f.side ?? 0)) { const t = r.range(0.25, 0.85); foot.addScaledVector(dir, t); dir.multiplyScalar(r.range(0.2, 0.42)); dir.x += r.range(-1, 1) * f.spread * 0.3; dir.z += r.range(-1, 1) * f.spread * 0.3; dir.y = Math.abs(dir.y) * r.range(0.3, 1.2) }
    const P = t => new THREE.Vector3(foot.x + dir.x * t, foot.y + dir.y * (t * 1.18 - t * t * 0.18), foot.z + dir.z * t), out = new THREE.Vector3(dir.x * 1.5, f.height * 0.8, dir.z * 1.5).normalize(), c = r.pick(greens), thick = f.height * 0.0065 * swell, side = new THREE.Vector3(-dir.z, 0, dir.x); if (side.lengthSq() < 1e-8) side.set(1, 0, 0); side.normalize().multiplyScalar(thick)
    W.tri(P(0).add(side), P(0).sub(side), P(0.95), out, bark); W.tri(P(0).add(side).addScaledVector(out, thick), P(0).addScaledVector(out, -thick), P(0.95), side.clone().normalize(), bark)
    const flowers = r() < Math.min(1, f.share * (1 + level * 0.2)) * bloomAmount, start = 0.12, { X, Y, Z } = frame(dir, r() * 6.28)
    for (let j = 0; j < rows; j++) {
      const t = start + (1 - start) * (j + r()) / rows, o = P(t), shade = 0.42 + 0.68 * Math.min(1, Math.max(t * 0.6, o.y / f.height))
      for (let b = 0; b < 3; b++) {
        const e = j * 1.1 + b * 2.094, d = new THREE.Vector3().addScaledVector(X, Math.cos(e)).addScaledVector(Z, Math.sin(e)).addScaledVector(Y, 0.55).normalize(), w = new THREE.Vector3().crossVectors(d, Y).normalize().multiplyScalar(needle * 0.13), n = d.clone().multiplyScalar(0.5).add(out).normalize()
        S.tri(o.clone().add(w), o.clone().sub(w), o.clone().addScaledVector(d, needle * r.range(0.7, 1.2)), n, c, c, c, shade * 0.8, shade * 0.8, shade * 1.2)
      }
      if (flowers && t > 1 - f.bells && r() < 0.85) for (let b = 0; b < (level ? 1 : 2); b++) {
        const e = r() * 6.28, d = new THREE.Vector3().addScaledVector(X, Math.cos(e)).addScaledVector(Z, Math.sin(e)).addScaledVector(Y, 0.3).normalize()
        bloom(S, o.clone().addScaledVector(d, f.size * 0.4), d, { size: f.size * swell * r.range(0.8, 1.15), petals: 3, open: 0.4, width: 1, colour, eye, n: d.clone().add(out).normalize(), turn: e, k: r.range(0.85, 1.12) })
      }
    }
  }
  return { wood: W.geometry(), leaves: S.geometry(), nodes: shoots }
}

/** Fewer triangles over the same shape: those that stay grow by the share of the lost ones. `largest` keeps the biggest instead of an even choice. */
function thin(geometry, count, grow, largest = false) {
  const g = geometry.index ? geometry.toNonIndexed() : geometry, p = g.attributes.position, all = p.count / 3, k = Math.max(1, all / count), size = Math.max(1, Math.sqrt(k) * grow), out = new THREE.BufferGeometry()
  const v = [0, 1, 2].map(() => new THREE.Vector3()), get = i => v.forEach((q, j) => q.fromBufferAttribute(p, i * 3 + j)), area = i => { get(i); return v[1].sub(v[0]).cross(v[2].sub(v[0])).length() }
  const order = Array.from({ length: all }, (_, i) => i), chosen = largest ? order.map(i => [area(i), i]).sort((a, b) => b[0] - a[0]).slice(0, count).map(e => e[1]) : order.filter(i => Math.floor(i / k) !== Math.floor((i - 1) / k))
  for (const [name, a] of Object.entries(g.attributes)) { const w = a.itemSize * 3, data = new Float32Array(chosen.length * w); chosen.forEach((i, j) => { for (let q = 0; q < w; q++) data[j * w + q] = a.array[i * w + q] }); out.setAttribute(name, new THREE.BufferAttribute(data, a.itemSize)) }
  if (!largest) { const q = out.attributes.position, c = new THREE.Vector3(); chosen.forEach((i, j) => { get(i); c.copy(v[0]).add(v[1]).add(v[2]).divideScalar(3); v.forEach((x, n) => { x.sub(c).multiplyScalar(size).add(c); q.setXYZ(j * 3 + n, x.x, Math.max(0, x.y), x.z) }) }) }
  if (g !== geometry) g.dispose()
  return out
}

/**
 * Grows one flowering shrub. Returns `{ wood, leaves, nodes }` like `growTree`, so that `plantTrees` places both.
 * `form` is a key of `shrubForms` or an object with the same fields, `options.form` changes single fields, also within `frame` and `whips`. `bloom` from 0 to 1 opens the
 * flowers and `bloomColour` tints them. `detail` is `full`, `close` for the last metres before the viewer (see `weedsjs/close`), `mid` from about 8 m , `low` from about 30 m or `far` for whole
 * landscapes: about 600 triangles with the same outline and colour.
 */
export function growShrub(form = 'rhododendron', { seed = 1, bloom: amount = 1, bloomColour, form: changes, detail = 'full' } = {}) {
  if (typeof form === 'string' && !Object.hasOwn(shrubForms, form)) throw new RangeError('Unknown shrub form: ' + form)
  if (!(amount >= 0 && amount <= 1)) throw new RangeError('bloom must lie between zero and one')
  const far = detail === 'far', close = detail === 'close', level = far ? 2 : close ? 0 : ['full', 'mid', 'low'].indexOf(detail); if (level < 0) throw new RangeError('Unknown shrub detail: ' + detail)
  const base = typeof form === 'string' ? shrubForms[form] : form, f = { ...base, ...changes }
  for (const k of ['frame', 'whips']) if (base?.[k] && changes?.[k]) f[k] = { ...base[k], ...changes[k] }
  if (bloomColour != null) f.colour = bloomColour
  const shrub = (f.frame ? crowned : cushion)(f, stream(seed * 7411 + 29), amount, level, close)
  const species=typeof form==='string'?form:'shrub'
  if (!far) return treeOptics(shrub,species,true)
  const light = { wood: thin(shrub.wood, 60, 1.5, true), leaves: thin(shrub.leaves, 560, 0.8), nodes: shrub.nodes }; shrub.wood.dispose(); shrub.leaves.dispose(); return treeOptics(light,species,true)
}
