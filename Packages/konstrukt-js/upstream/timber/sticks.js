// Round and sawn timber for a FacadeMesh. V runs along the grain, U round or across the piece, both in metres.
import { Vector3 } from 'three'

export const V = (x, y, z) => new Vector3(x, y, z)
export const hash = (a, b, c = 0) => { let h = Math.imul(a + 374761393, 668265263) ^ Math.imul(b + 982451653, 2147483647) ^ Math.imul(c + 40503, 1274126177); h = Math.imul(h ^ h >>> 13, 1274126177); return ((h ^ h >>> 16) >>> 0) / 4294967296 }
const axes = (a, b, up) => {
  const d = b.clone().sub(a), length = d.length(); if (!(length > 1e-6)) throw new RangeError('A timber needs two different ends.')
  d.divideScalar(length); const side = d.clone().cross(up ?? V(0, 1, 0)); if (side.lengthSq() < 1e-6) side.set(1, 0, 0).cross(d); side.normalize()
  return { d, length, side, top: side.clone().cross(d) }
}

/** Round timber from a to b. `end` is the zone of the cut faces, null leaves them out. */
export function pole(m, a, b, radius, zone, { sides = 9, end = zone, tip = radius, turn = 0 } = {}) {
  const { d, length, side, top } = axes(a, b), n = [], p = [[], []], shift = turn * 3.7
  for (let i = 0; i < sides; i++) { const t = turn + i / sides * 2 * Math.PI, q = side.clone().multiplyScalar(Math.cos(t)).addScaledVector(top, Math.sin(t)); n.push(q); p[0].push(a.clone().addScaledVector(q, radius)); p[1].push(b.clone().addScaledVector(q, tip)) }
  for (let i = 0; i < sides; i++) {
    const j = (i + 1) % sides, u0 = i / sides * 2 * Math.PI * radius + shift, u1 = (i + 1) / sides * 2 * Math.PI * radius + shift
    m.tri(zone, [p[0][i], p[1][j], p[0][j]], [n[i], n[j], n[j]], [[u0, shift], [u1, shift + length], [u1, shift]]); m.tri(zone, [p[0][i], p[1][i], p[1][j]], [n[i], n[i], n[j]], [[u0, shift], [u0, shift + length], [u1, shift + length]])
  }
  if (end) for (const k of [0, 1]) { const o = k ? d : d.clone().negate(), c = k ? b : a, r = k ? tip : radius; for (let i = 0; i < sides; i++) { const q = [i, (i + 1) % sides]; if (k) q.reverse(); m.tri(end, [c, p[k][q[0]], p[k][q[1]]], [o, o, o], [[0, 0], ...q.map(x => [n[x].dot(side) * r, n[x].dot(top) * r])]) } }
  return m
}

/** Sawn timber from a to b, `width` across and `depth` along `up`, centred on the line. */
export function stick(m, a, b, width, depth, zone, up, seed = 0) {
  const { d, length, side, top } = axes(a, b, up), at = (s, t, k) => (k ? b : a).clone().addScaledVector(side, s * width / 2).addScaledVector(top, t * depth / 2), o = hash(seed, 3) * 7, w = hash(seed, 8) * 5
  const face = (n, q, x) => { const uv = [[w, o], [w + x, o], [w + x, o + length], [w, o + length]]; for (const f of [[0, 1, 2], [0, 2, 3]]) m.tri(zone, f.map(i => q[i]), [n, n, n], f.map(i => uv[i])) }
  const no = v => v.clone().negate()
  face(top, [at(-1, 1, 0), at(1, 1, 0), at(1, 1, 1), at(-1, 1, 1)], width); face(no(top), [at(1, -1, 0), at(-1, -1, 0), at(-1, -1, 1), at(1, -1, 1)], width)
  face(side, [at(1, 1, 0), at(1, -1, 0), at(1, -1, 1), at(1, 1, 1)], depth); face(no(side), [at(-1, -1, 0), at(-1, 1, 0), at(-1, 1, 1), at(-1, -1, 1)], depth)
  for (const k of [0, 1]) { const q = [at(-1, -1, k), at(1, -1, k), at(1, 1, k), at(-1, 1, k)]; if (k) q.reverse(); const uv = [[0, 0], [width, 0], [width, depth], [0, depth]]; for (const f of [[0, 1, 2], [0, 2, 3]]) m.tri(zone, f.map(i => q[i]), [k ? d : no(d), k ? d : no(d), k ? d : no(d)], f.map(i => uv[i])) }
  return m
}
