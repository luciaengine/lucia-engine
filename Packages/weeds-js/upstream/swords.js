// Plants with sword-shaped leaves in rosettes: dracaena, cabbage tree, yucca, agave. Common in tubs on terraces and in dry
// gardens. CPU only: no renderer, shader or DOM. Metres, y up, stem base at the origin.
import * as THREE from 'three'
import { build, stream } from './branching.js'
import {treeOptics} from './leaf-optics.js'

/**
 * `stem` is the height of the bare stem, `girth` its radius, `heads` the number of rosettes, `fork` the share of the stem below
 * the fork. `leaf` gives length and width of a blade, `count` the blades of a rosette, `lift` the angle of the youngest and the
 * oldest blade above the horizontal, `sag` how far a blade bends down under its weight, `fold` the depth of its gutter,
 * `widest` the place of the greatest width, `thick` the thickness of a fleshy blade. `dead` is the share of dry blades that hang below.
 */
export const swordForms = {
  dracaena: { stem: 1.5, girth: 0.032, heads: 1, fork: 0.7, leaf: [0.62, 0.032], count: 80, lift: [1.45, -0.75], sag: 0.55, fold: 0.18, widest: 0.3, thick: 0, dead: 0.08, green: [0x3f5a2c, 0x4d6a35, 0x35502a], bark: 0x6d6152 },
  cabbageTree: { stem: 2.6, girth: 0.075, heads: 4, fork: 0.62, leaf: [0.75, 0.05], count: 90, lift: [1.45, -0.6], sag: 0.35, fold: 0.22, widest: 0.38, thick: 0, dead: 0.12, green: [0x5a7340, 0x68814b, 0x4b6336], bark: 0x80715c },
  yucca: { stem: 0.35, girth: 0.07, heads: 1, fork: 0.5, leaf: [0.6, 0.045], count: 85, lift: [1.45, -0.35], sag: 0.12, fold: 0.3, widest: 0.45, thick: 0, dead: 0.12, green: [0x5b7560, 0x68826b, 0x4c6652], bark: 0x7c6d58 },
  agave: { stem: 0, girth: 0.09, heads: 1, fork: 0.5, leaf: [0.95, 0.17], count: 34, lift: [1.4, 0.15], sag: -0.12, fold: 0.3, widest: 0.34, thick: 0.022, dead: 0.03, green: [0x6f8a80, 0x7c968b, 0x5f7a70], bark: 0x8b8672 }
}
const levels = { full: [9, 1], mid: [5, 0.7], low: [2, 0.4] }
const need = (ok, text) => { if (!ok) throw new RangeError(text) }, finite = Number.isFinite, pair = v => Array.isArray(v) && v.length === 2 && v.every(finite), shareOf = v => finite(v) && v >= 0 && v <= 1, colour = v => finite(v) || typeof v === 'string'

/**
 * Grows one plant. Returns `{ wood, leaves }` like `growTree`, two geometries with vertex colours, so that `plantTrees` places
 * both. `form` is a key of `swordForms` or an object with the same fields, `options.form` changes single fields. `lean` from 0 to 1
 * lets the stem grow aslant and turn up again, as in a tub that stood by a window. `detail` is `full`, `mid` from about 6 m or `low` from about 25 m.
 */
export function growSwordPlant(form = 'dracaena', { seed = 1, lean = 0.2, form: changes, detail = 'full' } = {}) {
  need(typeof form !== 'string' || Object.hasOwn(swordForms, form), 'Unknown sword plant: ' + form); need(Object.hasOwn(levels, detail), 'Unknown detail: ' + detail); need(lean >= 0 && lean <= 1, 'lean must be from 0 to 1')
  const f = { ...(typeof form === 'string' ? swordForms[form] : form), ...changes }, [parts, share] = levels[detail], r = stream(seed * 5743 + 19)
  need(finite(f.stem) && f.stem >= 0 && finite(f.girth) && f.girth > 0 && Number.isInteger(f.heads) && f.heads >= 1 && Number.isInteger(f.count) && f.count >= 1 && pair(f.leaf) && f.leaf[0] > 0 && f.leaf[1] > 0, 'A sword plant needs a girth, heads, leaves and their size')
  need(pair(f.lift) && shareOf(f.fork) && finite(f.sag) && finite(f.fold), 'Lift and angles must be finite, fork a share from 0 to 1')
  need(finite(f.widest) && f.widest >= 0 && f.widest < 1 && finite(f.thick) && f.thick >= 0 && shareOf(f.dead), 'Widest must be from 0 to less than 1, thick not negative and dead a share from 0 to 1')
  need(Array.isArray(f.green) && f.green.length > 0 && f.green.every(colour) && colour(f.bark), 'Green and bark need colours')
  const V = (x = 0, y = 0, z = 0) => new THREE.Vector3(x, y, z), wood = { p: [], n: [], u: [], c: [] }, leaf = { p: [], n: [], u: [], c: [] }
  const put = (g, p, n, u, v, c, k) => { g.p.push(p.x, p.y, p.z); g.n.push(n.x, n.y, n.z); g.u.push(u, v); g.c.push(c.r * k, c.g * k, c.b * k) }
  const bark = new THREE.Color(f.bark), dry = new THREE.Color(0x9b8158), greens = f.green.map(c => new THREE.Color(c))

  // Stems: bent tubes with the scars of the fallen leaves as uneven rings.
  const turn = r() * 6.28, sides = detail === 'full' ? 12 : detail === 'mid' ? 8 : 5
  const tube = (points, r0, r1) => {
    const line = new THREE.CatmullRomCurve3(points), l = line.getLength(), n = Math.max(2, Math.round(l / (detail === 'full' ? 0.012 : detail === 'mid' ? 0.05 : 0.25))), x = V(), z = V(), rows = []
    for (let i = 0; i <= n; i++) {
      const t = i / n, p = line.getPointAt(t), d = line.getTangentAt(t); x.set(1, 0, 0).addScaledVector(d, -d.x).normalize(); z.crossVectors(x, d)
      const scar = detail === 'low' ? 0 : (i % 2 ? 0.06 : -0.05) + r.range(-0.03, 0.03), foot = 1 + 0.35 * Math.exp(-t * l * 22)
      rows.push(Array.from({ length: sides + 1 }, (_, j) => { const a = j % sides / sides * Math.PI * 2, o = x.clone().multiplyScalar(Math.cos(a)).addScaledVector(z, Math.sin(a)), w = (r0 + (r1 - r0) * t) * foot * (1 + scar + 0.05 * Math.sin(a * 3 + t * l * 9)); return { p: p.clone().addScaledVector(o, w), n: o, u: j / sides, v: t * l, k: 0.86 + scar * 3 + 0.1 * Math.sin(a * 5 + t * 31) } }))
    }
    for (let i = 0; i < n; i++) for (let j = 0; j < sides; j++) { const [a, b, c, d] = [rows[i][j], rows[i][j + 1], rows[i + 1][j], rows[i + 1][j + 1]]; for (const q of [a, c, b, b, c, d]) put(wood, q.p, q.n, q.u, q.v, bark, q.k) }
    return { end: points.at(-1), dir: line.getTangentAt(1) }
  }
  const slope = lean * 0.62, at = (h, side = 0) => V(Math.cos(turn) * slope * h * (1.25 - 0.4 * h / Math.max(f.stem, 1e-3)) + side * Math.sin(turn), h, Math.sin(turn) * slope * h * (1.25 - 0.4 * h / Math.max(f.stem, 1e-3)) - side * Math.cos(turn))
  const heads = []
  if (f.stem <= 0) heads.push({ end: V(0, 0.02, 0), dir: V(0, 1, 0) })
  else {
    const wobble = f.girth * 0.9, up = f.heads > 1 ? f.stem * f.fork : f.stem, main = [0, 0.25, 0.5, 0.75, 1].map((t, i) => at(up * t, i % 4 ? r.range(-wobble, wobble) : 0)); main[0].y = -0.05
    const top = tube(main, f.girth * 1.12, f.girth * (f.heads > 1 ? 0.95 : 0.85))
    if (f.heads === 1) heads.push(top)
    else for (let i = 0; i < f.heads; i++) {
      const a = turn + (i + r.range(-0.2, 0.2)) / f.heads * Math.PI * 2, rest = f.stem * (1 - f.fork) * r.range(0.75, 1.1), out = rest * r.range(0.45, 0.65), p = q => top.end.clone().add(V(Math.cos(a) * out * q ** 0.6, rest * q, Math.sin(a) * out * q ** 0.6)); heads.push(tube([top.end.clone().addScaledVector(top.dir, -f.girth), p(0.35), p(0.7), p(1)], f.girth * 0.75, f.girth * 0.6))
    }
  }

  // Blades: the golden angle around the axis, young ones upright in the middle, old ones hanging below.
  const wide = t => t < f.widest ? 0.62 + 0.38 * Math.sin(t / f.widest * Math.PI / 2) : Math.max(0, 1 - ((t - f.widest) / (1 - f.widest)) ** 1.7)
  for (const { end, dir } of heads) {
    const n = Math.max(3, Math.round(f.count * share)), grow = Math.sqrt(1 / share), axis = new THREE.Quaternion().setFromUnitVectors(V(0, 1, 0), dir.clone().lerp(V(0, 1, 0), 0.35).normalize()), spin = r() * 6.28
    for (let i = 0; i < n; i++) {
      const age = (i + 0.5) / n, a = spin + i * 2.39996 + r.range(-0.14, 0.14), old = age > 1 - f.dead, L = f.leaf[0] * (0.62 + 0.38 * Math.sin(Math.min(1, age * 1.7 + 0.15) * Math.PI / 2)) * r.range(0.86, 1.1), W = f.leaf[1] * grow * r.range(0.88, 1.12)
      const pitch = old ? -1.15 + r.range(-0.2, 0.2) : f.lift[0] + (f.lift[1] - f.lift[0]) * age ** 0.85 + r.range(-0.1, 0.1), out = V(Math.cos(a), 0, Math.sin(a)), side = V(-Math.sin(a), 0, Math.cos(a)).applyQuaternion(axis)
      const twist = r.range(-0.25, 0.25), colour = old ? dry : greens[i % greens.length], tone = r.range(0.84, 1.14) * (0.72 + 0.28 * Math.min(1, age * 2.2)), p = end.clone().addScaledVector(dir, -age * Math.min(f.stem * 0.12, 0.13)).addScaledVector(out.clone().applyQuaternion(axis), f.girth * 0.5), rows = []
      let e = pitch
      for (let j = 0; j <= parts; j++) {
        const t = j / parts, d = out.clone().multiplyScalar(Math.cos(e)).add(V(0, Math.sin(e), 0)).applyQuaternion(axis), up = V().crossVectors(side, d).multiplyScalar(-1); if (up.dot(V(0, 1, 0).applyQuaternion(axis)) < 0 && e < 1.2 && e > -1.2) up.negate()
        const s = side.clone().applyAxisAngle(d, twist * t), m = up.clone().applyAxisAngle(d, twist * t), w = W / 2 * wide(t) + (t === 1 ? 0.0004 : 0)
        rows.push({ t, mid: p.clone().addScaledVector(m, -f.fold * w * 2), left: p.clone().addScaledVector(s, -w), right: p.clone().addScaledVector(s, w), under: p.clone().addScaledVector(m, -f.fold * w * 2 - f.thick * (1 - t) ** 0.7), m, s })
        p.addScaledVector(d, L / parts); e -= (old ? 0.3 : f.sag) * (0.35 + 1.3 * t) * Math.max(0.15, Math.cos(e)) * 2 / parts
      }
      const strip = (A, B, na, nb, dark) => {
        for (let j = 0; j < parts; j++) {
          const [q, o] = [rows[j], rows[j + 1]], N = (row, k) => row.m.clone().addScaledVector(row.s, k).normalize().multiplyScalar(dark), c = (row, edge) => tone * (dark < 0 ? 0.8 : 1) * (0.7 + 0.36 * row.t) * (edge ? 1.08 : 0.9)
          const v = [[q[A], N(q, na), A !== 'mid' && A !== 'under', q], [q[B], N(q, nb), B !== 'mid' && B !== 'under', q], [o[A], N(o, na), A !== 'mid' && A !== 'under', o], [o[B], N(o, nb), B !== 'mid' && B !== 'under', o]]
          for (const k of j === parts - 1 ? [0, 1, 2] : [0, 1, 2, 1, 3, 2]) { const [P, n, edge, row] = v[k]; put(leaf, P, n, edge ? 1 : 0, row.t, colour, c(row, edge)) }
        }
      }
      strip('left', 'mid', f.fold, f.fold, 1); strip('mid', 'right', -f.fold, -f.fold, 1)
      if (f.thick > 0 && detail !== 'low') { strip('under', 'left', 0, 1, -1); strip('right', 'under', -1, 0, -1) }
    }
  }
  if (!wood.p.length) { const o = V(0, 1, 0); for (const p of [V(-0.01, 0, 0), V(0.01, 0, 0), V(0, 0.01, 0)]) put(wood, p, o, 0, 0, bark, 1) }   // hosts expect both geometries
  return treeOptics({ wood: build(wood.p, wood.n, wood.u, wood.c), leaves: build(leaf.p, leaf.n, leaf.u, leaf.c) },typeof form==='string'?form:'thick')
}
