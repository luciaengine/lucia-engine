import {growMatureTree} from './mature.js'
import { willow } from './willow.js'
import {treeOptics} from './leaf-optics.js'
import {leafVariant} from './transmission.js'
import {applyLeafTransmissionNode} from './transmission-node.js'
import {unit} from './seed.js'
// Trees with real branches and leaf blades. Metres, y up, stem base at the origin.
import * as THREE from 'three'
import { build, closeBlade, limbs, skeleton, stream } from './branching.js'

/** Lengths in metres. `lobes` cuts the blades like those of plane or maple, `flakes` are the colours under peeling bark.
 * `points` and `step` set how fine the branches are, `clusters` how dense the leaves. */
export const treeForms = {
  apple: { trunk: 1.7, crown: [2.7, 1.9, 2.7], centre: 3.5, points: 520, step: 0.2, reach: 1.1, kill: 0.36, crook: 0.35, leaf: [0.125, 0.08], clusters: 18, green: [0x55702c, 0x68823a, 0x4a6428], bark: 0x5d5244, tip: 0.007, fruit: { size: 0.036, long: 0.92, colour: [0xa8342a, 0xc9a23c, 0x8f9e3a] } },
  pear: { trunk: 1.9, crown: [2.1, 3.0, 2.1], centre: 4.9, points: 560, step: 0.22, reach: 1.2, kill: 0.38, crook: 0.22, leaf: [0.115, 0.075], clusters: 18, green: [0x4c6b2c, 0x5d7d37, 0x42592a], bark: 0x54493d, tip: 0.007, fruit: { size: 0.033, long: 1.45, neck: 0.55, colour: [0xa9a043, 0xb98f3d] } },
  cherry: { trunk: 2.0, crown: [3.0, 2.6, 3.0], centre: 4.9, points: 600, step: 0.24, reach: 1.3, kill: 0.42, crook: 0.2, leaf: [0.15, 0.08], clusters: 17, green: [0x46622b, 0x557334, 0x3a5325], bark: 0x5a4238, tip: 0.008, fruit: { size: 0.012, long: 0.95, colour: [0x7c1420, 0x9a1f24], bunch: 3 } },
  broad: { trunk: 2.6, crown: [4.6, 4.4, 4.6], centre: 7.0, points: 900, step: 0.36, reach: 2.0, kill: 0.62, crook: 0.22, leaf: [0.21, 0.16], clusters: 15, green: [0x3f5c28, 0x4d6c30, 0x344d24], bark: 0x5a5146, tip: 0.012 },
  plane: { trunk: 3.6, crown: [5.0, 5.8, 5.0], centre: 10.4, points: 1000, step: 0.42, reach: 2.3, kill: 0.72, crook: 0.26, leaf: [0.24, 0.27], lobes: 5, clusters: 14, green: [0x4f6b30, 0x5e7c3a, 0x425b2a], bark: 0x8d8571, flakes: [0xb9b293, 0xa39b80, 0x777261, 0xcac3a6], tip: 0.013 },
  umbrellaPine: { trunk: 8.6, crown: [5.2, 1.6, 5.2], centre: 11.2, points: 1000, step: 0.4, reach: 2.2, kill: 0.6, crook: 0.14, leaf: [0.34, 0.075], clusters: 48, green: [0x3c5a30, 0x48683a, 0x314b28], bark: 0x6d5140, tip: 0.012 },
  poplar: { trunk: 1.4, crown: [1.7, 9.5, 1.7], centre: 11, points: 900, step: 0.4, reach: 1.9, kill: 0.55, crook: 0.08, leaf: [0.17, 0.15], clusters: 16, green: [0x40592c, 0x4f6a34, 0x354c27], bark: 0x5c5648, tip: 0.012, up: 0.55, leader: 17 },
  willow: { trunk: 1.7, crown: [4.3, 3.9, 4.3], centre: 5.6, points: 1500, step: 0.3, reach: 1.9, kill: 0.46, crook: 0.3, leaf: [0.133, 0.024], clusters: 46, green: [0x619626, 0x86b637, 0x457623], bark: 0x5b5243, tip: 0.01 },
  alder: { trunk: 1.5, crown: [2.5, 5.0, 2.5], centre: 6.6, points: 1250, step: 0.33, reach: 1.8, kill: 0.46, crook: 0.14, leaf: [0.15, 0.125], clusters: 25, green: [0x34502a, 0x405f31, 0x2b4424], bark: 0x4c453b, tip: 0.01, up: 0.25, leader: 10.6 },
  oak: { trunk: 2.9, crown: [5.8, 4.6, 5.8], centre: 7.6, points: 1500, step: 0.37, reach: 2.2, kill: 0.54, crook: 0.42, leaf: [0.2, 0.125], clusters: 27, green: [0x41592a, 0x506a33, 0x354a24], bark: 0x544b3e, tip: 0.013 },
  citrus: { trunk: 0.95, crown: [0.56, 0.5, 0.56], centre: 1.5, points: 420, step: 0.07, reach: 0.38, kill: 0.115, crook: 0.3, leaf: [0.078, 0.042], clusters: 9, green: [0x2f4f1f, 0x3b5f26, 0x28431b], bark: 0x5f5a48, tip: 0.0028, fruit: { size: 0.036, long: 0.96, colour: [0xd9821f, 0xe0972b, 0xcf6f1a] } },
  shrub: { trunk: 0.15, crown: [1.35, 1.0, 1.35], centre: 1.1, points: 330, step: 0.13, reach: 0.75, kill: 0.24, crook: 0.4, leaf: [0.085, 0.05], clusters: 11, green: [0x4d6b2f, 0x5f7f3b, 0x3f5a29], bark: 0x5b5040, tip: 0.005, stems: 5 }
}

// Blades in tufts along the thin wood. Normals lean outwards, so the crown shades as a volume.
function foliage(nodes, f, r, { density = 1, blossom = 0, blossomColour = 0xf4efe6, close = false } = {}) {
  const pos = [], nor = [], uv = [], col = [], centre = new THREE.Vector3(0, f.centre - f.crown[1] * 0.25, 0), X = new THREE.Vector3(), Y = new THREE.Vector3(), Z = new THREE.Vector3(), out = new THREE.Vector3(), white = new THREE.Color(blossomColour), eye = white.clone().multiplyScalar(0.55)
  const greens = f.green.map(g => new THREE.Color(g)), [L, W] = f.leaf
  const push = (o, x, y, z, c, n) => { pos.push(o.x + X.x * x + Y.x * y + Z.x * z, o.y + X.y * x + Y.y * y + Z.y * z, o.z + X.z * x + Y.z * y + Z.z * z); nor.push(n.x, n.y, n.z);
    // Use the negative UV row reserved for non-blades.
    if(c===white||c===eye)uv.push(-1,-1)
    else if(c===stem)uv.push(-2,-1)
    else uv.push(x,close?-1:y)
    col.push(c.r, c.g, c.b) }
  const m = new THREE.Vector3(), stem = new THREE.Color(), base = new THREE.Vector3()
  let id = 0
  for (const n of nodes) {
    if (n.radius > f.tip * 2.6 || n.parent < 0) continue
    const a = nodes[n.parent], count = Math.round(f.clusters * density * (n.kids.length ? 0.8 : 1.5) * r.range(0.6, 1.3)), flower = r() < blossom
    for (let i = 0; i < count; i++) {
      const o = a.p.clone().lerp(n.p, r()), side = r() * 6.28
      Y.set(Math.cos(side), r.range(-0.55, 0.55), Math.sin(side)).addScaledVector(n.dir, 0.5).normalize()
      base.copy(o); o.addScaledVector(Y, r.range(0.01, 0.55) * f.step)
      X.set(r.range(-1, 1), r.range(-0.4, 0.4), r.range(-1, 1)).cross(Y).normalize(); Z.crossVectors(X, Y)
      if (Z.y < 0) { Z.negate(); X.negate() }
      out.copy(o).sub(centre).normalize()
      const nn = Z.clone().multiplyScalar(0.55).addScaledVector(out, 0.75).normalize(), k = r.range(0.72, 1.2)
      if (flower && r() < 0.55) {
        // Small open flowers: five petals round a darker eye.
        for (let b = 0; b < 3; b++) {
          const q = o.clone().addScaledVector(X, r.range(-1, 1) * L * 0.5).addScaledVector(Y, r.range(0, 1) * L * 0.5).addScaledVector(Z, 0.02), size = L * r.range(0.17, 0.23), turn = r() * 6.28
          for (let e = 0; e < 5; e++) {
            const at = (a, d) => [Math.cos(turn + e * 1.2566 + a) * size * d, Math.sin(turn + e * 1.2566 + a) * size * d, d * size * 0.35]
            for (const [t, c] of [[at(0, 0), eye], [at(-0.52, 0.75), white], [at(0, 1), white], [at(0, 0), eye], [at(0, 1), white], [at(0.52, 0.75), white]]) push(q, ...t, c, nn)
          }
        }
        continue
      }
      const c = r.pick(greens).clone().multiplyScalar(k), l = L * r.range(0.7, 1.15), w = W * r.range(0.8, 1.1) / 2, cup = w * 0.45, d = c.clone().multiplyScalar(0.9)
      if (close && !f.lobes) {
        // The true outline: folded along the middle rib, bowed towards the tip, wavy at the rim, on a stalk that starts at the twig.
        const e = id++, bow = l * (0.1 + 0.16 * Math.abs(Math.sin(e * 7.3))), wave = w * 0.13, sway = Math.sin(e * 3.7) * l * 0.07
        for (const [x, t] of closeBlade) {
          const bx = x * w + sway * t * t, by = t * l, bz = Math.abs(x) * cup * (1 - 0.35 * t) - bow * t * t + Math.sin(t * 13 + e + x * 2) * wave * x * x, k = 0.88 + 0.12 * Math.min(1, t * 3)
          pos.push(o.x + X.x * bx + Y.x * by + Z.x * bz, o.y + X.y * bx + Y.y * by + Z.y * bz, o.z + X.z * bx + Y.z * by + Z.z * bz)
          m.copy(nn).addScaledVector(X, -0.3 * x).addScaledVector(Y, 0.42 * (t - 0.35)).normalize(); nor.push(m.x, m.y, m.z); uv.push(e % 64 + 0.5 + 0.48 * x, t); col.push(c.r * k, c.g * k, c.b * k)
        }
        const long = base.distanceTo(o), rod = Math.min(0.0011, w * 0.05); stem.copy(c).multiplyScalar(0.8); stem.r *= 1.35
        if (long > 1e-3) for (const [x, y] of [[-rod, 0], [rod, 0], [rod, 1], [-rod, 0], [rod, 1], [-rod, 1]]) push(o, x, (y - 1) * long, 0, stem, nn)
        continue
      }
      if (f.spray) {
        // Several small leaves of one triangle share the room of a large one, so that simple crowns keep a fine grain.
        for (let b = 0; b < f.spray; b++) {
          const a = r() * 6.28, u = r.range(-1, 1) * w * 1.7, v = r() * l * 0.42, z = r.range(-0.2, 0.2) * l, ll = l * r.range(0.48, 0.7), ww = Math.max(w * 0.62, ll * 0.16), sx = Math.sin(a), cy = Math.cos(a), dip = r.range(-0.3, 0.3) * ll
          const s = b % 2 ? c : d
          push(o, u, v, z, s, nn); push(o, u + sx * ll * 0.45 + cy * ww, v + cy * ll * 0.45 - sx * ww, z + dip, s, nn); push(o, u + sx * ll, v + cy * ll, z - dip * 0.4, s, nn)
        }
        continue
      }
      if (f.lobes) {
        // Pointed lobes round the end of the stalk, the middle one longest, with bays between them.
        const m = f.lobes, rim = [[0, 0, 0]], at = (a, d) => [Math.sin(a) * d * w * 2, l * 0.3 + Math.cos(a) * d * l * 0.7, -cup * d * d * 0.8]
        for (let e = 0; e < m; e++) { const a = (e / (m - 1) - 0.5) * 3.7; if (e) rim.push(at(a - 1.85 / (m - 1), 0.52)); rim.push(at(a, 1 - 0.13 * Math.abs(a))) }
        for (let e = 0; e < rim.length; e++) for (const t of [[0, l * 0.3, 0], rim[(e + 1) % rim.length], rim[e]]) push(o, ...t, e % 2 ? c : d, nn)
        continue
      }
      for (const s of [-1, 1]) {
        const tri = [[0, 0, 0], [s * w * 0.8, l * 0.28, cup], [s * w, l * 0.55, cup], [0, 0, 0], [s * w, l * 0.55, cup], [0, l, -l * 0.12]]
        for (const t of s > 0 ? tri : tri.reverse()) push(o, ...t, s > 0 ? c : d, nn)
      }
    }
  }
  return build(pos, nor, uv, col)
}

// Fruit on short stalks under the thin wood, more of it towards the outside. Written into the leaf geometry, so a tree stays two draws.
function hangFruit(leaves, nodes, f, seed, amount, colour, detail) {
  const kind = f.fruit, r = stream(seed * 104729 + 71), tones = (colour === undefined ? kind.colour : [colour]).map(c => new THREE.Color(c))
  const [around, rows, grow] = detail === 'close' ? [18, 12, 1] : detail === 'full' ? [10, 7, 1] : detail === 'mid' ? [7, 5, 1.15] : [5, 3, 1.7], arrays = { position: [], normal: [], uv: [], color: [] }, v = new THREE.Vector3(), n = new THREE.Vector3(), c = new THREE.Color()
  for (const twig of nodes) {
    if (twig.kids.length > 1 || twig.radius > f.tip * 2 || twig.parent < 0 || r() > amount) continue
    for (let b = 0; b < (kind.bunch ?? 1); b++) {
      const size = kind.size * grow * r.range(0.85, 1.12), half = size * (kind.long ?? 1), tone = r.pick(tones), cheek = r() * 6.28, lean = r.range(-0.25, 0.25)
      const o = twig.p.clone().add(v.set(r.range(-1, 1) * size, -half - size * r.range(0.2, 0.9), r.range(-1, 1) * size))
      const at = (i, j) => {
        const a = i / around * Math.PI * 2, t = j / rows * Math.PI, y = Math.cos(t), w = Math.sin(t) * (y > 0 ? 1 - (kind.neck ?? 0) * y : 1)
        n.set(Math.cos(a) * w, y, Math.sin(a) * w); v.set(o.x + n.x * size + lean * y * half, o.y + y * half - (y > 0.95 ? size * 0.12 : 0), o.z + n.z * size); n.normalize()
        // One cheek is riper, the hollow round the stalk stays dark.
        c.copy(tone).multiplyScalar((0.86 + 0.2 * Math.cos(a - cheek) * w) * (y > 0.95 ? 0.45 : 1))
        arrays.position.push(v.x, v.y, v.z); arrays.normal.push(n.x, n.y, n.z); arrays.uv.push(-2,-1); arrays.color.push(c.r, c.g, c.b)
      }
      for (let j = 0; j < rows; j++) for (let i = 0; i < around; i++) {
        if (j < rows - 1) { at(i, j); at(i + 1, j + 1); at(i, j + 1) }
        if (j) { at(i, j); at(i + 1, j); at(i + 1, j + 1) }
      }
    }
  }
  for (const [name, more] of Object.entries(arrays)) {
    const old = leaves.attributes[name], all = new Float32Array(old.array.length + more.length)
    all.set(old.array); all.set(more, old.array.length); leaves.setAttribute(name, new THREE.BufferAttribute(all, old.itemSize))
  }
  return leaves
}

// Distant crown: broad sprigs along the same twigs, darker inside, with a tapered stem and a few limbs.
function distant(nodes, f, r, density) {
  const pos = [], nor = [], uv = [], col = [], tones = f.green.map(g => new THREE.Color(g)), twigs = nodes.filter(n => n.parent >= 0 && n.radius < f.tip * 2.6 && n.p.y > 0.2)
  const middle = twigs.reduce((a, n) => a.add(n.p), new THREE.Vector3()).divideScalar(twigs.length), size = Math.cbrt(f.crown[0] * f.crown[1] * f.crown[2]), n = new THREE.Vector3(), c = new THREE.Color(), v = new THREE.Vector3()
  const depth = p => Math.hypot((p.x - middle.x) / f.crown[0], (p.y - middle.y) / f.crown[1], (p.z - middle.z) / f.crown[2]), count = Math.round(290 * density)
  for (let i = 0; i < count; i++) {
    const twig = twigs[Math.floor((i + r()) / count * twigs.length)], o = nodes[twig.parent].p.clone().lerp(twig.p, r()), y = new THREE.Vector3(r.range(-1, 1), r.range(-0.5, 0.9), r.range(-1, 1)).normalize(), l = size * r.range(0.2, 0.34), w = l * r.range(0.32, 0.46)
    o.addScaledVector(y, -l * 0.3); n.copy(o).sub(middle).normalize()
    // Faces turn towards the outside, so that few of them are seen on edge.
    const x = new THREE.Vector3(r.range(-1, 1), r.range(-1, 1), r.range(-1, 1)).multiplyScalar(0.7).add(n).cross(y).negate().normalize(), k = r.range(0.75, 1.2) * Math.min(1.1, 0.55 + 0.5 * depth(o)); n.y += 0.4; n.normalize(); c.copy(r.pick(tones))
    const a = r.range(0.3, 0.5), b = r.range(0.45, 0.7), cup = l * 0.16, z = new THREE.Vector3().crossVectors(x, y), q = [[0, 0, 0], [w, l * a, cup], [0, l, 0], [-w, l * b, cup]]
    for (const e of [0, 1, 2, 0, 2, 3]) { const [u, t, h] = q[e]; v.copy(o).addScaledVector(x, u).addScaledVector(y, t).addScaledVector(z, h); pos.push(v.x, v.y, v.z); nor.push(n.x, n.y, n.z); uv.push(u, t); const g = k * (e ? 1 : 0.7); col.push(c.r * g, c.g * g, c.b * g) }
  }
  const wood = { pos: [], nor: [], uv: [], col: [] }, bark = new THREE.Color(f.bark), girth = Math.max(...nodes.map(k => k.radius))
  const rod = (a, b, ra, rb) => { const y = b.clone().sub(a).normalize(), x = new THREE.Vector3(Math.abs(y.x) < 0.9 ? 1 : 0, 0, Math.abs(y.x) < 0.9 ? 0 : 1).cross(y).normalize(), z = new THREE.Vector3().crossVectors(x, y); for (let i = 0; i < 5; i++) { const O = j => x.clone().multiplyScalar(Math.cos(j * 1.25664)).addScaledVector(z, -Math.sin(j * 1.25664)), A = O(i), B = O(i + 1); for (const [q, e, w] of [[A, a, ra], [B, b, rb], [A, b, rb], [A, a, ra], [B, a, ra], [B, b, rb]]) { wood.pos.push(e.x + q.x * w, e.y + q.y * w, e.z + q.z * w); wood.nor.push(q.x, q.y, q.z); wood.uv.push(0, e.y); wood.col.push(bark.r, bark.g, bark.b) } } }
  const foot = new THREE.Vector3(0, -0.1, 0), fork = new THREE.Vector3(middle.x * 0.4, Math.max(f.trunk, 0.1), middle.z * 0.4)
  rod(foot, fork, girth, girth * 0.7); for (let i = 0; i < 4; i++) rod(fork, twigs[Math.floor((i + 0.5) / 4 * twigs.length)].p, girth * 0.55, girth * 0.15); if (f.leader) rod(fork, new THREE.Vector3(middle.x, f.leader, middle.z), girth * 0.7, girth * 0.2)
  return { wood: build(wood.pos, wood.nor, wood.uv, wood.col), leaves: build(pos, nor, uv, col) }
}

// Closed lump with the outline of the form, dark underneath. For woods by the ten thousand.
function lump(f, r) {
  const ball = new THREE.IcosahedronGeometry(1, 1).attributes.position, pos = [], nor = [], uv = [], col = [], tones = f.green.map(g => new THREE.Color(g)), v = new THREE.Vector3(), known = new Map(), base = f.centre - f.crown[1]
  const swell = (x, y, z) => { const key = [x, y, z].map(c => Math.round(c * 50)).join(); if (!known.has(key)) known.set(key, r.range(0.8, 1.14)); return known.get(key) }
  for (let i = 0; i < ball.count; i += 3) {
    const tone = r.pick(tones), k = r.range(0.85, 1.12)
    for (let j = i; j < i + 3; j++) {
      const x = ball.getX(j), y = ball.getY(j), z = ball.getZ(j), s = swell(x, y, z), shade = k * (0.62 + 0.38 * Math.min(1, Math.max(0, y * 0.7 + 0.6)))
      pos.push(x * s * f.crown[0], Math.max(base * 0.9, f.centre + y * s * f.crown[1]), z * s * f.crown[2]); v.set(x / f.crown[0], y / f.crown[1] + 0.35 / f.crown[1], z / f.crown[2]).normalize(); nor.push(v.x, v.y, v.z); uv.push(0, 0); col.push(tone.r * shade, tone.g * shade, tone.b * shade)
    }
  }
  const wood = { pos: [], nor: [], uv: [], col: [] }, bark = new THREE.Color(f.bark), girth = f.crown[0] * 0.045
  for (let i = 0; i < 3; i++) for (const [a, y] of [[i, -0.1], [i + 1, f.centre], [i + 1, -0.1], [i, -0.1], [i, f.centre], [i + 1, f.centre]]) { const t = a / 3 * Math.PI * 2; wood.pos.push(Math.cos(t) * girth, y, Math.sin(t) * girth); wood.nor.push(Math.cos(t), 0, Math.sin(t)); wood.uv.push(0, 0); wood.col.push(bark.r, bark.g, bark.b) }
  return { wood: build(wood.pos, wood.nor, wood.uv, wood.col), leaves: build(pos, nor, uv, col), nodes: 0 }
}

/**
 * Grows one tree towards points spread through its crown. Returns `{ wood, leaves, nodes }`, two geometries with vertex colours.
 * `detail: 'mature'` returns a live broadleaf prototype for `createMatureGrove` or offline export.
 * `detail` is `full`, `close` for the last metres before the viewer (true leaf outlines on stalks, bent limbs; see `weedsjs/close` for
 * its materials), `low` beyond about 60 m or `far` for whole landscapes: under 700 triangles with the same outline, without blossom or fruit.
 * `horizon` is a closed lump of 86 triangles for woods beyond about 800 m.
 * `fruit` from 0 to 1 is the share of twigs that bear, on forms that have a `fruit` entry.
 * `form` is a key of `treeForms` or an object with the same fields, `options.form` changes single fields. Changed values hold as given at the
 * level of detail asked for. A willow bears no fruit.
 */
export function growTree(form, options = {}) {
  if (options.detail === 'mature') return growMatureTree(form, options)
  if (form === undefined) form = 'apple'
  const { seed = 1, density = 1, blossom = 0, blossomColour, fruit = 0, fruitColour, season, form: changes, detail = 'full' } = options
  if (typeof form === 'string' && !Object.hasOwn(treeForms, form)) throw new RangeError('Unknown tree form: ' + form)
  for (const [k, v] of Object.entries({ density, blossom, fruit })) if (!(v >= 0) || !Number.isFinite(v)) throw new RangeError(k + ' must be zero or more')
  const base = typeof form === 'string' ? treeForms[form] : form, f = { ...base }
  // Fewer twigs with sprays of simple leaves keep the same outline and shade. `spray` is the number of leaves in place of one.
  if (!['close', 'full', 'mid', 'low', 'far', 'horizon'].includes(detail)) throw new RangeError('Unknown tree detail: ' + detail)
  if (form === 'willow' && detail !== 'horizon') {
    if (fruit) throw new RangeError('This tree form bears no fruit')
    return willow({ ...f, ...changes, seed, density, detail, season })
  }
  const close = detail === 'close'
  if (detail === 'mid') Object.assign(f, { points: Math.round(f.points * 0.6), step: f.step * 1.3, reach: f.reach * 1.25, kill: f.kill * 1.25, tip: f.tip * 1.5, clusters: Math.round(f.clusters * 0.62), leaf: f.leaf.map(v => v * 1.8), ...(f.lobes ? { lobes: 3 } : { spray: 4 }) })
  else if (detail !== 'full' && !close) Object.assign(f, { points: Math.round(f.points * 0.3), step: f.step * 1.8, reach: f.reach * 1.6, kill: f.kill * 1.7, tip: f.tip * 2.2, clusters: Math.round(f.clusters * 0.45), leaf: f.leaf.map(v => v * 3), lobes: 0, spray: f.lobes ? 6 : 4 })
  Object.assign(f, changes)
  if (base?.fruit && changes?.fruit) f.fruit = { ...base.fruit, ...changes.fruit }
  if (f.spray && !(Number.isInteger(f.spray) && f.spray > 0)) throw new RangeError('spray must be a whole number above zero')
  if (f.lobes && !(Number.isInteger(f.lobes) && f.lobes > 1)) throw new RangeError('lobes must be a whole number above one')
  if (fruit && !f.fruit) throw new RangeError('This tree form bears no fruit')
  const r = stream(seed * 7919 + 13)
  const species=typeof form==='string'?form:'broad'
  if (detail === 'horizon') return treeOptics(lump(f, r),species,false,season)
  const nodes = skeleton(f, r)
  if (detail === 'far') return treeOptics({ ...distant(nodes, f, r, density), nodes: nodes.length },species,false,season)
  const leaves = foliage(nodes, f, r, { density, blossom, blossomColour, close })
  return treeOptics({ wood: limbs(nodes, f, close), leaves: fruit ? hangFruit(leaves, nodes, f, seed, fruit, fruitColour, detail) : leaves, nodes: nodes.length },species,blossom||fruit||close,season)
}

/**
 * Instances a few grown trees at many places `{ at: [x, y, z], turn, scale, tall, tone, tree }`. `tree` is the index of the
 * prototype, `tall` stretches the height, `tone` brightens or darkens. Two draws per prototype.
 */
export function plantTrees(prototypes, places, { wood, leaves, translucency=1 }) {
  unit(translucency,'translucency')
  if (places.some(p => !prototypes[p.tree ?? 0])) throw new RangeError('A place names a tree that does not exist')
  const group = new THREE.Group()
  prototypes.forEach((t, i) => {
    const mine = places.filter(p => (p.tree ?? 0) === i)
    if (!mine.length) return
    const {species,tissue,season}=t.leaves.userData
    const options={species,tissue,season,translucency}
    const blades=leaves?.isNodeMaterial&&leaves.lights&&!leaves.leafTransmissionNode&&translucency
      ?applyLeafTransmissionNode(leaves.clone(),options):leafVariant(leaves,options)
    // Keep host colour updates live while the lighting hooks stay local.
    // A seasonal tint is often shared by the entire planting.
    if(blades!==leaves&&leaves.color)blades.color=leaves.color
    if(blades!==leaves&&leaves.emissive)blades.emissive=leaves.emissive
    for (const [g, m] of [[t.wood, wood], [t.leaves, blades]]) {
      const mesh = new THREE.InstancedMesh(g, m, mine.length), o = new THREE.Object3D()
      if(g===t.leaves&&m!==leaves)mesh.addEventListener('dispose',()=>m.dispose())
      mine.forEach((p, j) => {
        o.position.set(...p.at); o.rotation.set(0, p.turn ?? 0, 0); const k = p.scale ?? 1; o.scale.set(k, k * (p.tall ?? 1), k); o.updateMatrix()
        mesh.setMatrixAt(j, o.matrix)
        mesh.setColorAt(j, new THREE.Color().setScalar(p.tone ?? 1))
      })
      mesh.castShadow = mesh.receiveShadow = true
      mesh.computeBoundingSphere()
      group.add(mesh)
    }
  })
  return group
}

/**
 * Pollard such as a willow cut back every few years: a short stout trunk with a swollen head and straight rods in a sheaf.
 * `height` is the total height, `trunk` the height of the head, `girth` the radius of the trunk, `spread` how far the rods lean out (0 to 1).
 * `density: 0` shows bare rods as in winter. Returns `{ wood, leaves, nodes }` like `growTree`.
 */
export function growPollard({ season, seed = 1, height = 4.6, trunk = 1.8, girth = 0.24, rods = 64, spread = 0.55, density = 1, detail = 'full', leaf = [0.11, 0.022], green = [0x659730, 0x87ae40, 0x477829], bark = 0x5d5344 } = {}) {
  for (const [k, v] of Object.entries({ height, trunk, girth, rods })) if (!(v > 0) || !Number.isFinite(v)) throw new RangeError(k + ' must be more than zero')
  if (trunk >= height) throw new RangeError('trunk must be shorter than the whole tree')
  if (!(density >= 0) || !Number.isFinite(density)) throw new RangeError('density must be zero or more')
  return willow({ seed, height, trunk, girth, rods, spread, density, detail, leaf, green, bark, season })
}

/** Pine or spruce for whole woods: straight stem and whorls of drooping boughs, a few hundred triangles. Returns `{ wood, leaves }`. */
export function growConifer({ seed = 1, height = 18, spread = 2.5, whorls = 15, arms = 8, green = [0x2f4327, 0x3a5030, 0x283a24] } = {}) {
  if (!(Number.isInteger(whorls) && whorls >= 0)) throw new RangeError('whorls must be a whole number, zero or more')
  const r = stream(seed), pos = [], col = [], c = new THREE.Color(), tones = green.map(g => new THREE.Color(g))
  for (let w = 0; w < whorls; w++) {
    const t = whorls > 1 ? w / (whorls - 1) : 0, y = height * (0.2 + 0.78 * t), reach = spread * (1 - t) ** 0.8 * r.range(0.8, 1.15) + 0.25, turn = r() * 6.28
    for (let i = 0; i < arms; i++) {
      const a = turn + i / arms * 6.28 + r.range(-0.25, 0.25), l = reach * r.range(0.75, 1.15), half = l * 0.34, drop = l * r.range(0.25, 0.5), cos = Math.cos(a), sin = Math.sin(a), P = (d, s, h) => [cos * d - sin * s, y + h, sin * d + cos * s]
      c.copy(r.pick(tones)).multiplyScalar(r.range(0.75, 1.2))
      for (const [p, q, s] of [[P(0, 0, 0.35), P(l * 0.55, half, -drop * 0.6), P(l, 0, -drop)], [P(0, 0, 0.35), P(l, 0, -drop), P(l * 0.55, -half, -drop * 0.6)], [P(l * 0.1, 0, 0.3), P(l * 0.5, 0, -drop * 0.2 - 0.5), P(l * 0.95, 0, -drop * 0.9)]]) {
        pos.push(...p, ...q, ...s)
        for (const k of [0.45, 0.95, 1.1]) col.push(c.r * k, c.g * k, c.b * k)
      }
    }
  }
  const leaves = new THREE.BufferGeometry()
  leaves.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3)); leaves.setAttribute('color', new THREE.Float32BufferAttribute(col, 3)); leaves.computeVertexNormals()
  // Normals lean outwards and up, so that a crown shades as one body.
  const n = leaves.attributes.normal, v = new THREE.Vector3()
  for (let i = 0; i < n.count; i++) { v.set(pos[i * 3], 0, pos[i * 3 + 2]).normalize().multiplyScalar(0.8); n.setXYZ(i, v.x, 0.75, v.z) }
  leaves.normalizeNormals()
  const wood = new THREE.CylinderGeometry(0.03, height * 0.012, height * 0.9, 7, 1, true).translate(0, height * 0.45, 0), bark = new THREE.Color(0x57453a), m = wood.attributes.position.count
  wood.setAttribute('color', new THREE.Float32BufferAttribute(Array.from({ length: m }, () => bark.toArray()).flat(), 3))
  return treeOptics({wood,leaves},'conifer')
}

/**
 * Columnar evergreen such as the Mediterranean cypress: a spindle of steep sprays around a dark core. `spread` is the largest
 * radius, `foot` the height of the lowest sprays, `ragged` loosens the outline. Returns `{ wood, leaves }`.
 */
export function growCypress({ seed = 1, height = 14, spread = 1.15, foot = 0.5, ragged = 0.5, detail = 'full', green = [0x2c3d24, 0x36482a, 0x24331f, 0x3f4f2e] } = {}) {
  for (const [k, v] of Object.entries({ height, spread })) if (!(v > 0) || !Number.isFinite(v)) throw new RangeError(k + ' must be more than zero')
  if (!(foot >= 0 && foot < height)) throw new RangeError('foot must lie between zero and the height')
  if (!['full', 'mid', 'low', 'far', 'horizon'].includes(detail)) throw new RangeError('Unknown tree detail: ' + detail)
  const r = stream(seed * 6151 + 5), far = detail === 'far' || detail === 'horizon', low = far || detail === 'low', pos = [], nor = [], col = [], tones = green.map(g => new THREE.Color(g)), c = new THREE.Color()
  // Few strong limbs run up the column and leave shallow furrows between them.
  const ribs = Array.from({ length: 7 }, () => ({ a: r() * 6.28, twist: r.range(-0.35, 0.35), k: r.range(0.1, 0.24) }))
  const crown = height - foot
  const outline = t => (0.5 + 0.5 * Math.min(1, t / 0.2) ** 0.6) * Math.max(0, 1 - t ** 1.7) ** 0.72 + 0.015
  const radius = (t, a) => {
    let k = 0.86
    for (const b of ribs) k += b.k * (Math.max(0, Math.cos(a - b.a - b.twist * t * 6)) ** 6 - 0.16)
    return spread * outline(t) * k * (1 + ragged * 0.09 * Math.sin(t * 31 + a * 2 + seed))
  }
  const put = (p, n, k) => { pos.push(p.x, p.y, p.z); nor.push(n.x, n.y, n.z); col.push(c.r * k, c.g * k, c.b * k) }
  const at = (t, a, k) => { const q = radius(t, a) * k; return new THREE.Vector3(Math.cos(a) * q, foot + t * crown, Math.sin(a) * q) }
  // Dark core, so that no daylight shows through.
  const rings = far ? 6 : low ? 8 : 18, sides = far ? 6 : low ? 7 : 12
  c.copy(tones[2]).multiplyScalar(0.55)
  for (let j = 0; j < rings; j++) for (let i = 0; i < sides; i++) {
    const P = (u, v) => at(v / rings, u / sides * 6.2832, 0.8), q = [P(i, j), P(i, j + 1), P(i + 1, j + 1), P(i + 1, j)]
    for (const k of [0, 1, 2, 0, 2, 3]) put(q[k], new THREE.Vector3(q[k].x, spread * 0.3, q[k].z).normalize(), 1)
  }
  // Sprays: pointed blades in pairs, pressed to the column, tips standing free.
  const count = Math.round((far ? 9 : low ? 70 : 420) * crown * Math.sqrt(spread)), size = far ? 3.6 : low ? 2.1 : 1, side = new THREE.Vector3(), up = new THREE.Vector3(), out = new THREE.Vector3(), n = new THREE.Vector3()
  for (let i = 0; i < count; i++) {
    const t = r() ** 1.12 * 0.985, a = r() * 6.2832, o = at(t, a, r.range(0.76, 1)), l = size * r.range(0.2, 0.46) * (1 - t * 0.35), w = l * r.range(0.13, 0.2)
    out.set(Math.cos(a), 0, Math.sin(a)); side.set(-out.z, 0, out.x)
    up.set(0, 1, 0).addScaledVector(out, r.range(0.04, 0.34) - 0.3 * Math.max(0, t - 0.6)).addScaledVector(side, r.range(-0.22, 0.22)).normalize()
    side.applyAxisAngle(up, r.range(-1.1, 1.1))
    c.copy(r.pick(tones)).multiplyScalar(r.range(0.75, 1.3))
    n.copy(out).multiplyScalar(0.9).addScaledVector(side, r.range(-0.35, 0.35)); n.y += 0.32; n.normalize()
    const tip = o.clone().addScaledVector(up, l), mid = o.clone().addScaledVector(up, l * 0.42)
    for (const s of [-1, 1]) {
      put(o, n, 0.55); put(mid.clone().addScaledVector(side, s * w).addScaledVector(out, 0.02), n, 0.95); put(tip, n, 1.2)
      if (!low) {
        const b = o.clone().addScaledVector(up, l * 0.12)
        put(b, n, 0.6); put(b.clone().addScaledVector(side, s * w * 1.7).addScaledVector(up, l * 0.5), n, 1.1); put(mid, n, 0.9)
      }
    }
  }
  const leaves = new THREE.BufferGeometry()
  for (const [k, v] of [['position', pos], ['normal', nor], ['color', col]]) leaves.setAttribute(k, new THREE.Float32BufferAttribute(v, 3))
  const long = Math.min(height * 0.6, foot + 2), stem = spread * 0.16
  const wood = new THREE.CylinderGeometry(stem * 0.7, stem, long + 0.1, low ? 6 : 10, 1, true).translate(0, long / 2 - 0.1, 0), bark = new THREE.Color(0x5b4b3e)
  wood.setAttribute('color', new THREE.Float32BufferAttribute(Array.from({ length: wood.attributes.position.count }, () => bark.toArray()).flat(), 3))
  return treeOptics({wood,leaves},'cypress')
}
export {matureForms} from './mature.js'
export {growMatureTree}
