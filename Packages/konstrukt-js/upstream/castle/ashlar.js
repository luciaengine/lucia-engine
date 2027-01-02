import { BufferAttribute, BufferGeometry } from 'three'
import { offset, triangulate } from './stonework.js'

const random = seed => () => {
  seed = (seed + 0x6d2b79f5) | 0
  let t = Math.imul(seed ^ (seed >>> 15), 1 | seed)
  t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t
  return ((t ^ (t >>> 14)) >>> 0) / 4294967296
}
const pair = (v, name) => { if (!Array.isArray(v) || v.length !== 2 || !(v[0] > 0) || !(v[1] >= v[0])) throw new RangeError(`${name} is a range [min, max]`); return v }

/** Levels of the bed joints between v0 and v1. Walls that share them have courses that meet at the corners. */
export function courseLevels(v0, v1, { height = [.27, .35], seed = 1 } = {}) {
  pair(height, 'height'); if (!(v1 > v0)) throw new RangeError('Courses need v1 above v0')
  const r = random(seed), list = [v0]
  do list.push(list.at(-1) + height[0] + (height[1] - height[0]) * r())
  while (list.at(-1) < v1 - height[0] * .5)
  const k = (v1 - v0) / (list.at(-1) - v0)
  return list.map((v, i) => i === list.length - 1 ? v1 : v0 + (v - v0) * k)
}

/** Growing typed array. */
class Store {
  constructor(Type) { this.a = new Type(4096); this.n = 0 }
  push(...v) {
    if (this.n + v.length > this.a.length) { const b = new this.a.constructor(this.a.length * 2); b.set(this.a); this.a = b }
    for (const x of v) this.a[this.n++] = x
  }
  done() { return this.a.slice(0, this.n) }
}

/** Curve of an arch head: half width at a height above the springing, for the intrados widened by q. */
function headCurve(o, q) {
  const { w, h, head } = o, rise = head === 'round' ? Math.min(w / 2, h) : head === 'pointed' ? Math.min(o.rise ?? w * .86, h) : head === 'segment' ? Math.min(o.rise ?? w * .18, w / 2, h) : 0
  if (!rise) return null
  if (head === 'segment') { // one arc whose centre lies `cy` under the springing; `from` is the angle of its skewbacks
    const R = (rise * rise + w * w / 4) / (2 * rise), cy = rise - R, from = Math.asin(Math.max(0, Math.min(1, -cy / R))), crown = rise + q
    return { R, c: 0, cy, from, rise, crown, spring: o.v + h - rise, half: y => (y <= q * Math.sin(from) ? w / 2 + q * Math.cos(from) : y >= crown ? 0 : Math.sqrt(Math.max(0, (R + q) ** 2 - (y - cy) ** 2))) }
  }
  const R = (rise * rise + w * w / 4) / w, c = w / 2 - R, crown = Math.sqrt(Math.max(0, (R + q) ** 2 - c * c))
  return { R, c, cy: 0, from: 0, rise, crown, spring: o.v + h - rise, half: y => (y <= 0 ? w / 2 + q : y >= crown ? 0 : c + Math.sqrt(Math.max(0, (R + q) ** 2 - y * y))) }
}

/**
 * Cut stones laid in level courses on a wall map: every block has a chamfered arris, its own tone, tilt and projection,
 * the joints are real gaps. Openings get jambs of long and short stones, a lintel or a ring of voussoirs, and a sill.
 * The wall behind shows in the joints: give it the colour of mortar.
 */
export class AshlarFacing {
  constructor() {
    this.p = new Store(Float32Array); this.nr = new Store(Int8Array); this.t = new Store(Float32Array); this.c = new Store(Uint8Array); this.w = new Store(Float32Array); this.i = new Store(Uint32Array)
    this.fronts = new Store(Uint32Array)
    this.count = 0; this.r = random(1)
  }

  /** Lays a field. `courses` are levels from `courseLevels`; only those between v[0] and v[1] are used, cut at both ends. Returns the number of stones. */
  lay(map, { u = [0, map.length], v, courses, length = [.42, .92], openings = [], closed = false, joint = .008, bevel = .011, proud = [.009, .017], tones = [1], jamb = [.24, .46], ring = .27, sill = .2, seed = 1, foot, top, marks = 0, signs = masonMarks } = {}) {
    pair(length, 'length'); pair(proud, 'proud'); pair(jamb, 'jamb')
    if (![u, v].every(q => Array.isArray(q) && q.length === 2 && q.every(Number.isFinite) && q[1] > q[0])) throw new RangeError('A facing needs u and v as [from, to]')
    const r = this.r = random(seed), before = this.count, [u0, u1] = u, L = u1 - u0
    this.set = { joint, bevel, proud, tones, foot: foot ?? v[0], top: top ?? v[1], marks, signs }
    if (!signs.length || signs.some(s => !MARKS[s])) throw new RangeError('Unknown mark')
    const inner = (courses ?? courseLevels(v[0], v[1], { seed })).filter(y => y > v[0] + .05 && y < v[1] - .05), ys = [v[0], ...inner, v[1]]
    const list = openings.filter(o => o.u + o.w / 2 > u0 && o.u - o.w / 2 < u1 && o.v + o.h > v[0] && o.v < v[1]).map(o => this._zone(o, ys, { jamb, ring, sill, r })).sort((a, b) => a.o.u - b.o.u)
    for (const z of list) this._surround(map, z)
    let last = []
    for (let j = 0; j + 1 < ys.length; j++) {
      const y0 = ys[j], y1 = ys[j + 1], zones = list.filter(z => z.course[j]), joints = []
      // free runs of wall between the openings of this course
      const runs = []
      if (!zones.length) { const s = closed ? r() * length[1] : 0; runs.push([u0 + s, u1 + s]) } else {
        zones.forEach((z, k) => { const n = zones[k + 1]; if (n) runs.push([z.o.u + z.course[j], n.o.u - n.course[j]]); else if (closed) runs.push([z.o.u + z.course[j], zones[0].o.u - zones[0].course[j] + L]); else runs.push([z.o.u + z.course[j], u1]) })
        if (!closed) runs.push([u0, zones[0].o.u - zones[0].course[j]])
      }
      for (const [a, b] of runs) {
        if (b - a < .03) continue
        for (let s = a; s < b - 1e-6;) {
          let e = s + length[0] + (length[1] - length[0]) * r()
          for (const q of last) if (Math.abs(q - e) < .1) { e = q + .13; break } // no joint straight above another
          if (b - e < length[0] * .6) e = b - s > length[1] * 1.25 ? (s + b) / 2 : b
          this._block(map, s, e, y0, y1); joints.push(e); s = e
        }
      }
      last = joints
    }
    return this.count - before
  }

  /** What an opening takes from each course: half widths, lintel, sill. */
  _zone(o, ys, { jamb, ring, sill, r }) {
    const arch = headCurve(o, ring), z = { o, arch, ring, ys, course: {}, wide: {}, lintel: null, sill: null }, end = o.v + o.h, half = o.w / 2, tight = o.jamb === 0
    const above = ys.findIndex(y => y > end + .24), below = ys.findLastIndex(y => y < o.v - .12), flip = r() < .5 ? 1 : 0
    z.lintel = arch || tight ? null : [end, above < 0 ? ys.at(-1) : ys[above], half + (o.lintel ?? .3)]
    z.sill = o.v <= ys[0] + .01 || o.sill === false ? null : [below < 0 ? ys[0] : ys[below], o.v, half + sill]
    for (let j = 0; j + 1 < ys.length; j++) {
      const y0 = ys[j], y1 = ys[j + 1], meets = (a, b) => y1 > a + 1e-4 && y0 < b - 1e-4
      if (z.lintel && meets(z.lintel[0], z.lintel[1])) z.wide[j] = z.course[j] = z.lintel[2]
      else if (z.sill && meets(z.sill[0], z.sill[1])) z.wide[j] = z.course[j] = z.sill[2]
      else if (arch && meets(arch.spring, arch.spring + arch.crown)) {
        z.wide[j] = arch.half(0); const edge = arch.half(Math.max(0, y0 - arch.spring)); z.course[j] = Math.max(edge, y1 - arch.spring > arch.crown ? .3 : 0) + .16 + r() * .22
        if (y0 < arch.spring) z.course[j] = Math.max(z.course[j], z.wide[j] + .12)
      } else if (meets(o.v, end)) z.wide[j] = z.course[j] = half + (tight ? 0 : o.jamb ?? jamb[(j + flip) % 2])
    }
    return z
  }
  _surround(map, z) {
    const { o, arch, ys } = z, half = o.w / 2, end = arch ? arch.spring : o.v + o.h, low = ys[0], high = ys.at(-1), fine = { proud: [this.set.proud[0] + .003, this.set.proud[1] + .003] }
    const flat = (a, b, y0, y1) => { y0 = Math.max(y0, low); y1 = Math.min(y1, high); if (y1 - y0 > .02) this._block(map, a, b, y0, y1, fine) }
    if (o.jamb !== 0) {
      const cuts = [Math.max(o.v, low)]; for (const y of ys) if (y > cuts[0] + .1 && y < end - .1) cuts.push(y)
      cuts.push(Math.min(end, high))
      for (let k = 0; k + 1 < cuts.length; k++) { const m = (cuts[k] + cuts[k + 1]) / 2, j = Math.max(0, ys.findLastIndex(y => y <= m)), W = z.wide[j] ?? half + .3; flat(o.u - W, o.u - half, cuts[k], cuts[k + 1]); flat(o.u + half, o.u + W, cuts[k], cuts[k + 1]) }
    }
    if (z.lintel) { const [a, b, W] = z.lintel; if (o.w > 1.5) { flat(o.u - W, o.u, a, b); flat(o.u, o.u + W, a, b) } else flat(o.u - W, o.u + W, a, b) }
    if (z.sill) { const [a, b, W] = z.sill; flat(o.u - W, o.u + W, a, b) }
    if (!arch) return
    this.voussoirs(map, o, { ring: z.ring })
    // stones between the ring and the courses follow its back
    for (let j = 0; j + 1 < ys.length; j++) {
      const y0 = ys[j] - arch.spring, y1 = ys[j + 1] - arch.spring; if (y1 < 1e-4 || y0 > arch.crown - 1e-4) continue
      const from = Math.max(0, y0), to = Math.min(y1, arch.crown), out = z.course[j]
      for (const s of [-1, 1]) {
        const line = []; for (let k = 0; k <= 4; k++) { const y = from + (to - from) * k / 4; line.push([arch.half(y), y]) }
        const q = [[out, y0], [out, y1]]; if (y1 > arch.crown) q.push([0, y1]); for (const p of line.reverse()) if (Math.hypot(p[0] - q.at(-1)[0], p[1] - q.at(-1)[1]) > .01) q.push(p)
        if (y0 < 0) q.push([arch.half(0), y0])
        this.polygon(map, q.map(([x, y]) => [o.u + s * x, arch.spring + y]))
      }
    }
  }

  /** Ring of wedge stones round an arch head `{ u, v, w, h, head }`. `d` is the depth of their face, `back` that of their rear. */
  voussoirs(map, o, { ring = .27, size = .24, ...more } = {}) {
    const a = headCurve(o, 0), b = headCurve(o, ring); if (!a) throw new RangeError('Voussoirs need a round, pointed or segment head')
    const top = (q, R) => Math.acos(Math.max(-1, Math.min(1, -a.c / R))), A = top(a, a.R), B = top(b, a.R + ring), n = Math.max(2, Math.round(a.R * (A - a.from) / size))
    const P = (t, R, end, s) => { const angle = a.from + t * (end - a.from); return [o.u + s * (a.c + R * Math.cos(angle)), a.spring + a.cy + R * Math.sin(angle)] }
    for (const s of [-1, 1]) for (let k = 0; k < n; k++) {
      const t0 = k / n, t1 = (k + 1) / n, m = (t0 + t1) / 2
      this.polygon(map, [P(t0, a.R, A, s), P(m, a.R, A, s), P(t1, a.R, A, s), P(t1, a.R + ring, B, s), P(m, a.R + ring, B, s), P(t0, a.R + ring, B, s)], more)
    }
    return n * 2
  }

  _look(o = {}) {
    const { proud, tones, bevel, joint } = { ...this._plain(), ...this.set, ...o }, r = this.r
    return { d: o.d ?? -(proud[0] + (proud[1] - proud[0]) * r()), back: o.back ?? .006, bevel, joint, tone: (o.tone ?? tones[Math.floor(r() * tones.length)]), tilt: [(r() - .5) * .004, (r() - .5) * .004], su: r() * 3, sv: r() * 3, turn: r() < .5 ? -1 : 1 }
  }
  _plain() { return { proud: [.01, .01], tones: [1], bevel: .011, joint: .008, foot: -99, top: 99, marks: 0 } }
  _vertex(P, n, s, t, tone) {
    const { foot, top } = this.set ?? this._plain(), l = Math.hypot(...n) || 1
    this.p.push(P[0], P[1], P[2]); this.nr.push(Math.round(n[0] / l * 127), Math.round(n[1] / l * 127), Math.round(n[2] / l * 127)); this.t.push(s, t); this.w.push(P[1] - foot, top - P[1])
    const c = Array.isArray(tone) ? tone : [tone, tone, tone]; this.c.push(...c.map(x => Math.max(0, Math.min(255, Math.round(x * 200)))))
    return this.p.n / 3 - 1
  }
  _face(a, b, c, out) { // winding follows the outward direction
    const g = k => [this.p.a[k * 3], this.p.a[k * 3 + 1], this.p.a[k * 3 + 2]], A = g(a), B = g(b), C = g(c)
    const x = B[0] - A[0], y = B[1] - A[1], z = B[2] - A[2], p = C[0] - A[0], q = C[1] - A[1], w = C[2] - A[2]
    if ((y * w - z * q) * out[0] + (z * p - x * w) * out[1] + (x * q - y * p) * out[2] < 0) this.i.push(a, c, b); else this.i.push(a, b, c)
  }

  _block(map, a, b, y0, y1, o) {
    const s = { ...this._plain(), ...this.set, ...o }, e = s.joint / 2
    if (b - a < .035 || y1 - y0 < .02) return
    this.block(map, a + e, b - e, y0 + e, y1 - e, o)
    if (s.marks && this.r() < s.marks && b - a > .4) this._mark(map, (a + b) / 2, (y0 + y1) / 2)
  }
  /** One stone from u0 to u1 and v0 to v1. `d` is the depth of its face (negative stands proud). `solid` closes the rear too, for merlons and free blocks. */
  block(map, u0, u1, v0, v1, { solid = false, ...o } = {}) {
    const k = this._look(o), g = Math.min(k.bevel, (u1 - u0) * .3, (v1 - v0) * .3), n = map.du < Infinity ? Math.max(1, Math.ceil((u1 - u0) / .28)) : 1, T = k.tone
    const mu = (u0 + u1) / 2, mv = (v0 + v1) / 2, depth = (u, v, d) => (d === k.d ? d + (u - mu) * k.tilt[0] + (v - mv) * k.tilt[1] : d), uv = (u, v) => [k.su + k.turn * (u - u0), k.sv + v - v0]
    const V = (u, v, d, N, shade = 1, s = uv(u, v)) => this._vertex(map(u, v, depth(u, v, d)), N, s[0], s[1], Array.isArray(T) ? T.map(c => c * shade) : T * shade)
    const side = (from, z, sign) => { // face and four chamfers, seen from outside or from the rear
      const deep = z + sign * g, N = u => map.normal(u).map(c => c * sign)
      const strip = (row, out) => { for (let i = 0; i + 1 < row.length; i++) { this._face(row[i][0], row[i + 1][0], row[i + 1][1], out); this._face(row[i][0], row[i + 1][1], row[i][1], out) } }
      const at = t => u0 + g + (u1 - u0 - 2 * g) * t, wide = t => u0 + (u1 - u0) * t
      const row = f => Array.from({ length: n + 1 }, (_, i) => f(i / n))
      const start = this.i.n
      strip(row(t => [V(at(t), v0 + g, z, N(at(t))), V(at(t), v1 - g, z, N(at(t)))]), N(mu))
      if (from === 1) this._front(start)
      for (const [v, y, up] of [[v0, v0 + g, -1], [v1, v1 - g, 1]]) { const M = u => { const q = N(u); return [q[0], up, q[2]] }; strip(row(t => [V(wide(t), v, deep, M(wide(t)), .86), V(at(t), y, z, M(at(t)))]), [0, up, 0].map((c, i) => c + N(mu)[i])) }
      for (const [u, x, sg] of [[u0, u0 + g, -1], [u1, u1 - g, 1]]) { const t = map.tangent(u), q = N(u), M = [q[0] + t[0] * sg, 0, q[2] + t[2] * sg]; strip([[V(u, v0, deep, M, .86), V(x, v0 + g, z, M)], [V(u, v1, deep, M, .86), V(x, v1 - g, z, M)]], M) }
      return deep
    }
    const front = side(1, k.d, 1), rear = solid ? side(-1, k.back, -1) : k.back
    if (rear > front) { // sides between the chamfers
      const line = Array.from({ length: n + 1 }, (_, i) => u0 + (u1 - u0) * i / n)
      for (const [v, up] of [[v0, -1], [v1, 1]]) { const row = line.map(u => [V(u, v, front, [0, up, 0], .8), V(u, v, rear, [0, up, 0], .8, [k.su + u - u0, k.sv + rear])]); for (let i = 0; i < n; i++) { this._face(row[i][0], row[i + 1][0], row[i + 1][1], [0, up, 0]); this._face(row[i][0], row[i + 1][1], row[i][1], [0, up, 0]) } }
      for (const [u, sg] of [[u0, -1], [u1, 1]]) { const t = map.tangent(u).map(c => c * sg), a = V(u, v0, front, t, .8, [k.su, k.sv]), b = V(u, v1, front, t, .8, [k.su, k.sv + v1 - v0]), c = V(u, v1, rear, t, .8, [k.su + rear - front, k.sv + v1 - v0]), d = V(u, v0, rear, t, .8, [k.su + rear - front, k.sv]); this._face(a, b, c, t); this._face(a, c, d, t) }
    }
    this.count++
  }

  /** One stone with any simple outline [[u, v], …], for voussoirs, spandrels, gables and copings. */
  polygon(map, outline, o = {}) {
    const k = this._look(o), e = k.joint / 2; let area = 0
    outline.forEach((a, i) => { const b = outline[(i + 1) % outline.length]; area += a[0] * b[1] - b[0] * a[1] })
    if (Math.abs(area) < .006) return
    const q = area > 0 ? outline : [...outline].reverse(), g = Math.min(k.bevel, Math.sqrt(Math.abs(area)) * .12), rim = offset(q, -e), face = offset(q, -e - g), [u0, v0] = q[0], N = map.normal(q.reduce((s, p) => s + p[0] / q.length, 0)), T = map.tangent(u0)
    const V = ([u, v], d, n, shade = 1) => this._vertex(map(u, v, d), n, k.su + k.turn * (u - u0), k.sv + v - v0, Array.isArray(k.tone) ? k.tone.map(c => c * shade) : k.tone * shade)
    const start = this.i.n
    const f = face.map(p => V(p, k.d, map.normal(p[0]))); for (const [a, b, c] of triangulate(face)) this._face(f[a], f[b], f[c], N)
    this._front(start)
    for (let i = 0; i < q.length; i++) {
      const j = (i + 1) % q.length, dx = rim[j][0] - rim[i][0], dy = rim[j][1] - rim[i][1], l = Math.hypot(dx, dy) || 1, out = [T[0] * dy / l, -dx / l, T[2] * dy / l], M = N.map((x, m) => x + out[m])
      const a = V(rim[i], k.d + g, M, .86), b = V(rim[j], k.d + g, M, .86), c = V(face[j], k.d, M), d = V(face[i], k.d, M); this._face(a, b, c, M); this._face(a, c, d, M)
      if (k.back > k.d + g) { const s = V(rim[i], k.d + g, out, .8), t = V(rim[j], k.d + g, out, .8), x = V(rim[j], k.back, out, .8), y = V(rim[i], k.back, out, .8); this._face(s, t, x, out); this._face(s, x, y, out) }
    }
    this.count++
  }

  /** A mason's mark, 6 to 9 cm high: strokes with a dark and a light flank, as a cut groove catches the light. */
  _mark(map, u, v) {
    const r = this.r, sign = MARKS[this.set.signs[Math.floor(r() * this.set.signs.length)]], s = .03 + r() * .015, turn = (r() - .5) * .5, d = -(this.set.proud[1] + .0045), ou = u + (r() - .5) * .16, ov = v + (r() - .5) * .06
    for (const line of sign) for (let i = 0; i + 1 < line.length; i++) {
      const [a, b] = [line[i], line[i + 1]].map(([x, y]) => [ou + (x * Math.cos(turn) - y * Math.sin(turn)) * s, ov + (x * Math.sin(turn) + y * Math.cos(turn)) * s]), dx = b[0] - a[0], dy = b[1] - a[1], l = Math.hypot(dx, dy) || 1, n = [-dy / l, dx / l], up = n[1] >= 0 ? 1 : -1, N = map.normal(u)
      for (const [from, to, tone] of [[0, .003 * up, .45], [-.003 * up, 0, 1.12]]) { const q = [[a, from], [b, from], [b, to], [a, to]].map(([p, w]) => this._vertex(map(p[0] + n[0] * w, p[1] + n[1] * w, d), N, 0, 0, tone)); this._face(q[0], q[1], q[2], N); this._face(q[0], q[2], q[3], N) }
    }
  }

  _front(start) {
    for (let i = start; i < this.i.n; i++) this.fronts.push(this.i.a[i])
  }

  /** Snapshot of outward faces only. For a distant wall with a continuous backing,
   * share the attributes of geometry() and setIndex(new BufferAttribute(wall.frontIndex(), 1)).
   */
  frontIndex() { return this.fronts.done() }

  /** Position, normal, uv in metres (each stone starts elsewhere), vertex colour around .78 and `wear` as in `Stonework`. */
  geometry() {
    const g = new BufferGeometry()
    g.setAttribute('position', new BufferAttribute(this.p.done(), 3)); g.setAttribute('normal', new BufferAttribute(this.nr.done(), 3, true)); g.setAttribute('uv', new BufferAttribute(this.t.done(), 2))
    g.setAttribute('color', new BufferAttribute(this.c.done(), 3, true)); g.setAttribute('wear', new BufferAttribute(this.w.done(), 2)); g.setIndex(new BufferAttribute(this.i.done(), 1))
    return g
  }
}

const arc = (x, y, r, a, b, n = 6) => Array.from({ length: n + 1 }, (_, i) => { const t = a + (b - a) * i / n; return [x + r * Math.cos(t), y + r * Math.sin(t)] })
/** Simple signs as masons cut them everywhere. */
const MARKS = {
  cross: [[[-1, 0], [1, 0]], [[0, -1], [0, 1]]], arrow: [[[0, -1], [0, 1]], [[-.6, .4], [0, 1], [.6, .4]]], square: [[[-.7, -.7], [.7, -.7], [.7, .7], [-.7, .7], [-.7, -.7]]], triangle: [[[-.8, -.7], [.8, -.7], [0, .8], [-.8, -.7]]],
  star: [[[-.9, 0], [.9, 0]], [[-.45, -.8], [.45, .8]], [[.45, -.8], [-.45, .8]]], heart: [[[0, -1], [-.92, .2], ...arc(-.45, .35, .47, Math.PI, 0), ...arc(.45, .35, .47, Math.PI, 0), [0, -1]]],
  crescent: [arc(0, 0, .85, .8, 5.5, 10), arc(.35, 0, .62, 1.2, 5.1, 8)], a: [[[-.7, -1], [0, 1], [.7, -1]], [[-.4, -.1], [.4, -.1]]], v: [[[-.8, 1], [0, -1], [.8, 1]]], n: [[[-.6, -1], [-.6, 1], [.6, -1], [.6, 1]]]
}
/** Names of the signs for `signs`. Repeat a name to see it more often. */
export const masonMarks = Object.keys(MARKS)
