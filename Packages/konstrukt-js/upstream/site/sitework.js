import { BufferGeometry, Float32BufferAttribute, Group, Matrix4, Mesh, Vector3 } from 'three'

const UP = new Vector3(0, 1, 0), SIDE = new Vector3(1, 0, 0)
export function random(seed) { let a = seed >>> 0; const next = () => { a = a + 0x6D2B79F5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296 }; next.range = (from, to) => from + (to - from) * next(); return next }

/** Mean linear colour of every material, for views that do without textures. */
export const siteTones = Object.freeze({ pole: [0.3, 0.23, 0.15], plank: [0.4, 0.29, 0.17], timber: [0.3, 0.22, 0.135], rope: [0.24, 0.16, 0.08], concrete: [0.36, 0.34, 0.29], brickwork: [0.42, 0.22, 0.14], brick: [0.46, 0.24, 0.15], rebar: [0.15, 0.06, 0.03], iron: [0.024, 0.023, 0.022], earth: [0.26, 0.17, 0.08], felt: [0.075, 0.073, 0.07], render: [0.62, 0.57, 0.47], panel: [0.79, 0.74, 0.61] })
/** Collects the pieces of a building site, one buffer per material. `uv` is in metres and runs along the grain in `v`, `color` holds a tint per piece. */
export class Sitework {
  constructor({ seed = 1, sides = 7, lashings = true } = {}) {
    if (!Number.isInteger(sides) || sides < 3 || sides > 256) throw new RangeError('Choose a whole number for sides between 3 and 256.')
    this.r = random(seed); this.sides = sides; this.lashings = lashings; this.sets = new Map(); this.frame = new Matrix4()
  }
  /** Sets the frame of the calls that follow: x along the front, y up, z away from the building. */
  at(matrix) { this.frame = matrix ? matrix.clone() : new Matrix4(); return this }
  set(material) { let s = this.sets.get(material); if (!s) this.sets.set(material, s = { p: [], n: [], uv: [], c: [], i: [] }); return s }
  /** Rows of points `[position, normal, u, v]` joined to a skin. Local frame. */
  skin(material, rows, tint = 1) {
    const s = this.set(material), base = s.p.length / 3, w = rows[0].length, q = new Vector3(), rgb = typeof tint === 'number' ? [tint, tint, tint] : tint
    for (const row of rows) for (const [p, n, u, v] of row) { q.copy(p).applyMatrix4(this.frame); s.p.push(q.x, q.y, q.z); q.copy(n).transformDirection(this.frame); s.n.push(q.x, q.y, q.z); s.uv.push(u, v); s.c.push(...rgb) }
    for (let j = 0; j + 1 < rows.length; j++) for (let i = 0; i + 1 < w; i++) { const a = base + j * w + i, b = a + w; s.i.push(a, a + 1, b + 1, a, b + 1, b) }
    return this
  }
  /** Squared piece on three half axes. The longest axis carries the grain, or the second one if `courses` are to stay level. */
  block(material, centre, x, y, z, { tint = 1, shift = this.r() * 7, courses = false } = {}) {
    const axes = [x, y, z], l = axes.map(v => v.length()), long = courses ? 1 : l.indexOf(Math.max(...l))
    for (let k = 0; k < 3; k++) for (const e of [1, -1]) {
      let a = (k + 1) % 3, b = (k + 2) % 3; if (a === long) [a, b] = [b, a]
      const n = axes[k].clone().multiplyScalar(e / l[k]), f = new Vector3().crossVectors(axes[a], axes[b]).dot(n) > 0 ? 1 : -1, o = centre.clone().addScaledVector(axes[k], e)
      this.skin(material, [-1, 1].map(v => [-f, f].map(u => [o.clone().addScaledVector(axes[a], u).addScaledVector(axes[b], v), n, u * l[a] + shift, v * l[b] + shift])), tint)
    }
    return this
  }
  /** Flat convex face, its corners anticlockwise as seen from outside. The grain runs along `grain`, or along the longest edge. */
  face(material, points, { tint = 1, grain, shift = this.r() * 7 } = {}) {
    const P = points.map(p => p.isVector3 ? p : new Vector3(...p)), n = new Vector3(), e = new Vector3(), f = new Vector3()
    for (let i = 1; i + 1 < P.length; i++) n.add(e.copy(P[i]).sub(P[0]).cross(f.copy(P[i + 1]).sub(P[0])))
    n.normalize(); let v = grain && new Vector3(...grain)
    if (!v) { v = new Vector3(); P.forEach((p, i) => { e.copy(P[(i + 1) % P.length]).sub(p); if (e.lengthSq() > v.lengthSq() + 1e-9) v.copy(e) }) }
    v.addScaledVector(n, -v.dot(n)).normalize(); const u = new Vector3().crossVectors(v, n), s = this.set(material), base = s.p.length / 3
    // One row without a skin only stores the corners, the fan joins them.
    this.skin(material, [P.map(p => [p, n, p.dot(u) + shift, p.dot(v) + shift])], tint); for (let i = 1; i + 1 < P.length; i++) s.i.push(base, base + i, base + i + 1)
    return this
  }
  /** Convex face with a thickness: `depth` leads from the outer face to the back. */
  slab(material, points, depth, options = {}) {
    const P = points.map(p => new Vector3(...p)), d = new Vector3(...depth), o = { shift: this.r() * 7, ...options }
    this.face(material, P, o).face(material, P.map(p => p.clone().add(d)).reverse(), o)
    P.forEach((p, i) => { const q = P[(i + 1) % P.length]; this.face(material, [q, p, p.clone().add(d), q.clone().add(d)], o) }); return this
  }
  box(material, x, y, z, w, h, d, options) { return this.block(material, new Vector3(x, y, z), new Vector3(w / 2, 0, 0), new Vector3(0, h / 2, 0), new Vector3(0, 0, d / 2), options) }
  /** Squared timber from `a` to `b`, `h` measured upwards. */
  beam(material, a, b, w = 0.1, h = w, options) {
    const A = new Vector3(...a), B = new Vector3(...b), y = B.clone().sub(A), l = y.length(), x = new Vector3().crossVectors(y, Math.abs(y.y) > l * 0.99 ? SIDE : UP).normalize(), z = new Vector3().crossVectors(x, y).normalize()
    return this.block(material, A.add(B).multiplyScalar(0.5), x.multiplyScalar(w / 2), y.multiplyScalar(0.5), z.multiplyScalar(h / 2), options)
  }
  /** Round pole that tapers from `r0` to `r1` and bends by `bow` metres in the middle. */
  pole(material, a, b, r0 = 0.055, r1 = r0 * 0.8, { bow = 0, sides = this.sides, tint = this.r.range(0.8, 1.12) } = {}) {
    const A = new Vector3(...a), y = new Vector3(...b).sub(A), l = y.length(), d = y.clone().normalize(), x = new Vector3().crossVectors(d, Math.abs(d.y) > 0.99 ? SIDE : UP).normalize(), z = new Vector3().crossVectors(d, x), turn = this.r() * 6.28, steps = bow ? 4 : 1, lean = x.clone().multiplyScalar(Math.cos(turn)).addScaledVector(z, Math.sin(turn)), shift = this.r() * 5
    const ring = (t, r) => Array.from({ length: sides + 1 }, (_, i) => { const q = i / sides * Math.PI * 2, n = x.clone().multiplyScalar(Math.cos(q)).addScaledVector(z, Math.sin(q)); return [A.clone().addScaledVector(y, t).addScaledVector(lean, bow * Math.sin(t * Math.PI)).addScaledVector(n, r), n, i / sides * Math.max(0.2, Math.round(r0 * 31) / 5), t * l + shift] })
    this.skin(material, Array.from({ length: steps + 1 }, (_, i) => ring(i / steps, r0 + (r1 - r0) * i / steps)), tint)
    for (const [t, r, n] of [[0, r0, d.clone().negate()], [1, r1, d]]) { const edge = ring(t, r).map(([p, , u]) => [p, n, u, shift]), mid = A.clone().addScaledVector(y, t); if (r > 0.012) this.skin(material, t ? [edge, edge.map(() => [mid, n, shift, shift])] : [edge.map(() => [mid, n, shift, shift]), edge], tint * 1.12) }
    return this
  }
  /** Rope around the crossing of two poles at `p`, given by their directions. */
  lash(p, a, b, r = 0.055) {
    if (!this.lashings) return this
    const A = new Vector3(...a).normalize(), B = new Vector3(...b).normalize(), n = new Vector3().crossVectors(A, B); if (n.lengthSq() < 0.01) return this
    n.normalize(); const o = new Vector3(...p)
    for (const e of [1, -1]) {
      const d = A.clone().addScaledVector(B, e).normalize(), w = new Vector3().crossVectors(d, n), k = 8, turns = this.sides > 6 ? 3 : 1, rows = turns * 2, band = q => Array.from({ length: k + 1 }, (_, i) => { const t = i / k * Math.PI * 2, c = Math.cos(t), s = Math.sin(t), v = w.clone().multiplyScalar(c).addScaledVector(n, s); return [o.clone().addScaledVector(w, c * r * 1.75).addScaledVector(n, s * r * 2.15).addScaledVector(v, Math.abs(Math.sin((q + 1) * Math.PI * turns / 2)) * 0.013).addScaledVector(d, q * 0.034), v, q * 0.034, i / k * r * 11] })
      this.skin('rope', Array.from({ length: rows + 1 }, (_, i) => band(1 - 2 * i / rows)), this.r.range(0.85, 1.1))
    }
    return this
  }
  /** @returns {Map<string, BufferGeometry>} */
  geometries() {
    const out = new Map(); for (const [name, s] of this.sets) { const g = new BufferGeometry(); g.setAttribute('position', new Float32BufferAttribute(s.p, 3)); g.setAttribute('normal', new Float32BufferAttribute(s.n, 3)); g.setAttribute('uv', new Float32BufferAttribute(s.uv, 2)); g.setAttribute('color', new Float32BufferAttribute(s.c, 3)); g.setIndex(s.i); out.set(name, g) }
    return out
  }
  /** One geometry for a plain material with `vertexColors`: the tone of each material times the tint of the piece, linear colours. No UVs needed. */
  painted(tones = siteTones) {
    const p = [], n = [], c = [], index = []
    for (const [name, s] of this.sets) { const t = tones[name] ?? siteTones[name]; if (!t) throw new Error(`Sitework: no tone "${name}"`); const base = p.length / 3; for (const [to, from] of [[p, s.p], [n, s.n]]) for (const v of from) to.push(v); s.c.forEach((v, i) => c.push(v * t[i % 3])); for (const i of s.i) index.push(base + i) }
    const g = new BufferGeometry(); g.setAttribute('position', new Float32BufferAttribute(p, 3)); g.setAttribute('normal', new Float32BufferAttribute(n, 3)); g.setAttribute('color', new Float32BufferAttribute(c, 3)); g.setIndex(index); return g
  }
  toGroup(materials) {
    const group = new Group(); for (const [name, geometry] of this.geometries()) { if (!materials[name]) throw new Error(`Sitework: no material "${name}"`); const mesh = new Mesh(geometry, materials[name]); mesh.name = name; mesh.castShadow = mesh.receiveShadow = true; group.add(mesh) }
    return group
  }
}
