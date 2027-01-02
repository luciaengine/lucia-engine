import {
  BufferAttribute, BufferGeometry, Group, InstancedMesh, Matrix3, Matrix4, Mesh, ShapeUtils, Vector2, Vector3
} from 'three'
import { checkedRooms, instanceStep } from '../rooms/pane.js'

const v = (x, y, z) => new Vector3(x, y, z)

/**
 * A vertical working plane. `s` runs left to right as seen from outside, `y` is up and `d` points out of the wall.
 * Everything on a front is placed with these three numbers.
 */
export class Frame {
  constructor(a, b, y = 0) {
    if (!Number.isFinite(y)) throw new RangeError('Choose a finite y.')
    const [ax, az] = a, [bx, bz] = b, length = Math.hypot(bx - ax, bz - az)
    if (!(length > 1e-6)) throw new RangeError('A front needs two different end points.')
    this.length = length
    this.x = ax; this.z = az; this.y = y
    this.ux = (bx - ax) / length; this.uz = (bz - az) / length
  }
  at(s, y, d = 0) { return v(this.x + this.ux * s - this.uz * d, this.y + y, this.z + this.uz * s + this.ux * d) }
  /** The same plane moved out by d. */
  out(d, s = 0) {
    const p = this.at(s, 0, d), f = Object.create(Frame.prototype)
    return Object.assign(f, this, { x: p.x, z: p.z, length: this.length - s })
  }
  matrix(s, y, d = 0) {
    const p = this.at(s, y, d)
    return new Matrix4().makeBasis(v(this.ux, 0, this.uz), v(0, 1, 0), v(-this.uz, 0, this.ux)).setPosition(p)
  }
}

/**
 * A front that curves in plan. `sag` is how far its middle stands behind the straight line from a to b; negative values
 * bow outwards. `s` is measured along the curve. Faces and mouldings are cut every `step` metres.
 */
export class ArcFrame extends Frame {
  constructor(a, b, sag, { y = 0, step = .3 } = {}) {
    super(a, b, y)
    const half = this.length / 2
    if (!(Math.abs(sag) > 1e-4 && Math.abs(sag) <= half)) throw new RangeError('The sag must lie between zero and half the width.')
    if (!Number.isFinite(step) || step < .0001) throw new RangeError('Choose a finite step of at least 0.0001.')
    const r = (half * half + sag * sag) / (2 * Math.abs(sag)), m = super.at(half, 0, Math.sign(sag) * (r - Math.abs(sag)))
    this.side = Math.sign(sag); this.radius = r; this.cx = m.x; this.cz = m.z; this.step = step
    this.half = 2 * Math.atan(Math.abs(sag) / half); this.length = 2 * this.half * r; this.d = 0; this.s = 0
  }
  /** Direction along the front and out of it at s. */
  axes(s) {
    const t = ((s + this.s) / this.radius - this.half) * this.side, c = Math.cos(t), n = Math.sin(t)
    return [this.ux * c - this.uz * n, this.uz * c + this.ux * n]
  }
  at(s, y, d = 0) {
    const [ux, uz] = this.axes(s), r = this.radius * this.side - this.d - d
    return v(this.cx + uz * r, this.y + y, this.cz - ux * r)
  }
  /** The same curve moved out by d. `s` keeps its angle, so that parts at one s stay in line. */
  out(d, s = 0) { return Object.assign(Object.create(ArcFrame.prototype), this, { d: this.d + d, s: this.s + s, length: this.length - s }) }
  matrix(s, y, d = 0) {
    const [ux, uz] = this.axes(s)
    return new Matrix4().makeBasis(v(ux, 0, uz), v(0, 1, 0), v(-uz, 0, ux)).setPosition(this.at(s, y, d))
  }
  /** Adds a point wherever a line crosses one of the cuts. */
  split(line, closed = true) {
    const out = [], n = closed ? line.length : line.length - 1, k = this.step
    for (let i = 0; i < n; i++) {
      const [s0, y0] = line[i], [s1, y1] = line[(i + 1) % line.length], up = s1 > s0, cuts = []
      out.push(line[i])
      for (let c = Math.floor(Math.min(s0, s1) / k) + 1; c * k < Math.max(s0, s1) - 1e-6; c++) if (c * k > Math.min(s0, s1) + 1e-6) cuts.push(c * k)
      for (const c of up ? cuts : cuts.reverse()) out.push([c, y0 + (y1 - y0) * (c - s0) / (s1 - s0)])
    }
    if (!closed) out.push(line.at(-1))
    return out
  }
}
/** Outline as the frame needs it: a curved front gets points at its cuts. */
const fit = (frame, line, closed = true) => frame.split ? frame.split(line, closed) : line

const area = o => o.reduce((sum, p, i) => { const q = o[(i + 1) % o.length]; return sum + p[0] * q[1] - q[0] * p[1] }, 0) / 2
const ccw = o => area(o) < 0 ? [...o].reverse() : o
/** The same outline moved out by c, in by a negative c, with mitred corners. */
export function grow(outline, c) {
  const o = ccw(outline).filter((p, i, a) => { const q = a[(i + 1) % a.length]; return Math.hypot(p[0] - q[0], p[1] - q[1]) > 1e-7 }), n = o.length
  const dir = i => { const a = o[(i + n) % n], b = o[(i + 1) % n], l = Math.hypot(b[0] - a[0], b[1] - a[1]); return [(b[1] - a[1]) / l, (a[0] - b[0]) / l] }
  return o.map((p, i) => { const a = dir(i - 1), b = dir(i), k = Math.max(1 + a[0] * b[0] + a[1] * b[1], .35); return [p[0] + c * (a[0] + b[0]) / k, p[1] + c * (a[1] + b[1]) / k] })
}
/** An arris as [inset, depth] from the front: a number gives a rounded one, a list any profile. */
const arris = e => typeof e === 'number' ? [[1, 0], [.5, .134], [.134, .5], [0, 1]].map(([a, b]) => [a * e, b * e]) : e
const clean = o => ccw(o).filter((p, i, a) => { const q = a[(i + 1) % a.length]; return Math.hypot(p[0] - q[0], p[1] - q[1]) > 1e-7 })

/** Collects triangles by material zone. UVs are in metres. */
export class FacadeMesh {
  constructor({ rooms } = {}) {
    this.zones = new Map(); this.shared = new Map(); this.tint = null; this.shift = null
    this.rooms = checkedRooms(rooms)
  }

  /** Everything added by `build` gets the vertex colour `tint` [r, g, b], a factor on the colour of the material, and UVs moved by `shift` metres. */
  paint(tint, shift, build) {
    const old = [this.tint, this.shift]
    this.tint = tint; this.shift = shift
    try { build(this) } finally { [this.tint, this.shift] = old }
    return this
  }

  zone(name) {
    let z = this.zones.get(name)
    if (!z) this.zones.set(name, z = { position: [], normal: [], uv: [] })
    return z
  }

  tri(zone, p, n, t, shade = null) {
    const z = this.zone(zone), [su, sv] = this.shift ?? [0, 0]
    if ((this.tint || shade) && !z.color) z.color = new Array(z.position.length).fill(1)
    for (let i = 0; i < 3; i++) {
      z.position.push(p[i].x, p[i].y, p[i].z); z.normal.push(n[i].x, n[i].y, n[i].z); z.uv.push(t[i][0] + su, t[i][1] + sv)
      if (z.color) z.color.push(...(this.tint ?? [1, 1, 1]).map((c, k) => shade ? c * shade[i][k] : c))
    }
  }

  /** Flat polygon in 3D, counter-clockwise from outside. U runs level, V up the slope. */
  polygon(points, zone, holes = []) {
    const n = v(0, 0, 0)
    points.forEach((p, i) => {
      const q = points[(i + 1) % points.length]
      n.x += (p.y - q.y) * (p.z + q.z); n.y += (p.z - q.z) * (p.x + q.x); n.z += (p.x - q.x) * (p.y + q.y)
    })
    if (!(n.lengthSq() > 1e-16)) return this
    n.normalize()
    const level = Math.abs(n.y) > .9999 ? v(1, 0, 0) : v(0, 1, 0).cross(n).normalize(), up = n.clone().cross(level)
    const to2 = p => new Vector2(p.dot(level), p.dot(up))
    const all = [...points, ...holes.flat()], flat = all.map(to2)
    for (const f of ShapeUtils.triangulateShape(points.map(to2), holes.map(h => h.map(to2)))) {
      let [a, b, c] = f
      if (all[b].clone().sub(all[a]).cross(all[c].clone().sub(all[a])).dot(n) < 0) [b, c] = [c, b]
      this.tri(zone, [all[a], all[b], all[c]], [n, n, n], [a, b, c].map(i => [flat[i].x, flat[i].y]))
    }
    return this
  }

  /** Face on a front at depth d, with optional holes and their reveals. */
  face(frame, outline, zone, { d = 0, holes = [], reveal = 0, revealZone = zone } = {}) {
    const place = o => o.map(([s, y]) => frame.at(s, y, d))
    if (frame.split) this.bent(frame, ccw(outline), zone, d, holes.map(ccw))
    else this.polygon(place(ccw(outline)), zone, holes.map(h => place(ccw(h))))
    if (reveal) for (const h of holes) {
      const o = fit(frame, ccw(h))
      this.loft(o.map(([s, y]) => [frame.at(s, y, d), frame.at(s, y, d - reveal)]), revealZone, { wrap: true })
    }
    return this
  }

  /** Face on a curved front: triangles are cut at the steps of the frame and shaded round. */
  bent(frame, outline, zone, d, holes = [], back = false) {
    const flat = o => o.map(([s, y]) => new Vector2(s, y)), all = [...outline, ...holes.flat()], k = frame.step
    const cut = (o, c, side) => o.flatMap((p, i) => {
      const q = o[(i + 1) % o.length], a = (p[0] - c) * side, b = (q[0] - c) * side, cross = a * b < -1e-14
      return [...(a >= 0 ? [p] : []), ...(cross ? [[c, p[1] + (q[1] - p[1]) * a / (a - b)]] : [])]
    })
    for (const f of ShapeUtils.triangulateShape(flat(outline), holes.map(flat))) {
      const t = ccw(f.map(i => all[i])), lo = Math.min(...t.map(p => p[0])), hi = Math.max(...t.map(p => p[0]))
      for (let c = Math.floor(lo / k + 1e-6); c * k < hi - 1e-6; c++) {
        const o = cut(cut(t, c * k, 1), (c + 1) * k, -1)
        for (let i = 1; i + 1 < o.length; i++) {
          const g = back ? [o[0], o[i + 1], o[i]] : [o[0], o[i], o[i + 1]]
          if (Math.abs(area(g)) < 1e-10) continue
          this.tri(zone, g.map(([s, y]) => frame.at(s, y, d)), g.map(([s]) => { const [ux, uz] = frame.axes(s), n = back ? -1 : 1; return v(-uz * n, 0, ux * n) }), g)
        }
      }
    }
    return this
  }

  /**
   * Solid plate between two depths. The back stays open: it sits on the wall. `edge` and `holeEdge` work the arrises of
   * the front: a number rounds them, a list of [inset, depth] from the front edge inwards cuts any profile. `backEdge` does the same behind.
   */
  slab(frame, outline, d0, d1, zone, { holes = [], back = false, edge = 0, holeEdge = 0, backEdge = 0, turned = false } = {}) {
    if (edge || holeEdge || backEdge) {
      const cut = o => fit(frame, clean(o)), body = cut(outline), open = holes.map(cut), E = edge ? arris(edge) : [[0, 0]], H = holeEdge ? arris(holeEdge) : [[0, 0]], B = backEdge ? arris(backEdge) : [[0, 0]]
      const skin = (o, F, sign, G) => {
        const lines = [...(G ? G.map(([c, t]) => [grow(o, sign * c), d0 + t]) : [[o, d0]]), ...[...F].reverse().map(([c, t]) => [grow(o, sign * c), d1 - t])]
        this.loft(o.map((_, i) => (r => sign < 0 ? r : r.reverse())(lines.map(([l, d]) => frame.at(l[i][0], l[i][1], d)))), zone, { wrap: true, turned })
      }
      skin(body, E, -1, backEdge && B); for (const o of open) skin(o, H, 1)
      this.face(frame, grow(body, -E[0][0]), zone, { d: d1, holes: open.map(o => grow(o, H[0][0])) })
      if (back) { const o = grow(body, -B[0][0]); if (frame.split) this.bent(frame, o, zone, d0, open, true); else this.polygon([...o].reverse().map(([s, y]) => frame.at(s, y, d0)), zone, open.map(h => h.map(([s, y]) => frame.at(s, y, d0)))) }
      return this
    }
    const o = ccw(outline)
    this.face(frame, o, zone, { d: d1, holes, reveal: d1 - d0 })
    this.loft(fit(frame, o).map(([s, y]) => [frame.at(s, y, d0), frame.at(s, y, d1)]), zone, { wrap: true, turned })
    if (back && frame.split) this.bent(frame, o, zone, d0, holes.map(ccw), true)
    else if (back) this.polygon([...o].reverse().map(([s, y]) => frame.at(s, y, d0)), zone, holes.map(h => ccw(h).map(([s, y]) => frame.at(s, y, d0))))
    return this
  }

  /** Rectangular block. On every upright face U runs level and V up, so that courses of masonry go round the corner. */
  box(frame, s0, s1, y0, y1, d0, d1, zone) {
    if (!frame.split && s1 > s0 && y1 > y0 && d1 > d0) {
      const p = (s, y, d) => frame.at(s, y, d)
      for (const f of [
        [p(s0, y0, d1), p(s1, y0, d1), p(s1, y1, d1), p(s0, y1, d1)], [p(s1, y0, d0), p(s0, y0, d0), p(s0, y1, d0), p(s1, y1, d0)],
        [p(s1, y0, d1), p(s1, y0, d0), p(s1, y1, d0), p(s1, y1, d1)], [p(s0, y0, d0), p(s0, y0, d1), p(s0, y1, d1), p(s0, y1, d0)],
        [p(s0, y1, d1), p(s1, y1, d1), p(s1, y1, d0), p(s0, y1, d0)], [p(s0, y0, d0), p(s1, y0, d0), p(s1, y0, d1), p(s0, y0, d1)]
      ]) this.polygon(f, zone)
      return this
    }
    return this.slab(frame, [[s0, y0], [s1, y0], [s1, y1], [s0, y1]], d0, d1, zone, { back: true })
  }

  /**
   * Skin over consecutive rings of points. Normals are smoothed across edges flatter than `crease` degrees.
   * Outside is (next ring) x (next point in the ring). U follows the rings, V the points of a ring; `turned` swaps them.
   */
  loft(rings, zone, { closed = false, wrap = false, crease = 32, caps = false, turned = false } = {}) {
    const n = rings.length, m = rings[0].length, limit = Math.cos(crease * Math.PI / 180)
    const I = wrap ? n : n - 1, J = closed ? m : m - 1, faces = []
    const e1 = v(), e2 = v()
    for (let i = 0; i < I; i++) for (let j = 0; j < J; j++) {
      const a = rings[i][j], b = rings[(i + 1) % n][j], c = rings[(i + 1) % n][(j + 1) % m], d = rings[i][(j + 1) % m]
      const normal = e1.subVectors(c, a).cross(e2.subVectors(d, b)).clone(), size = normal.length()
      faces.push(size > 1e-12 ? { normal: normal.divideScalar(size), size } : null)
    }
    const face = (i, j) => {
      if (wrap) i = (i + I) % I
      if (closed) j = (j + J) % J
      return i < 0 || j < 0 || i >= I || j >= J ? null : faces[i * J + j]
    }
    const corner = (own, i, j) => {
      const sum = v()
      for (const f of [face(i, j), face(i - 1, j), face(i, j - 1), face(i - 1, j - 1)])
        if (f && f.normal.dot(own.normal) > limit) sum.addScaledVector(f.normal, f.size)
      return sum.lengthSq() ? sum.normalize() : own.normal
    }
    const along = [0], across = [0]
    const widest = j => { let best = 0; for (let i = 0; i < n; i++) best = Math.max(best, rings[i][j % m].distanceTo(rings[i][(j + 1) % m])); return best }
    for (let i = 0; i < I; i++) {
      let step = 0
      for (let j = 0; j < m; j++) step = Math.max(step, rings[i][j].distanceTo(rings[(i + 1) % n][j]))
      along.push(along[i] + step)
    }
    for (let j = 0; j < J; j++) across.push(across[j] + widest(j))
    for (let i = 0; i < I; i++) for (let j = 0; j < J; j++) {
      const own = face(i, j)
      if (!own) continue
      const k = [[i, j], [i + 1, j], [i + 1, j + 1], [i, j + 1]]
      const p = k.map(([a, b]) => rings[a % n][b % m]), q = k.map(([a, b]) => corner(own, a, b)), t = k.map(([a, b]) => turned ? [across[b], along[a]] : [along[a], across[b]])
      for (const f of [[0, 1, 2], [0, 2, 3]]) {
        const [a, b, c] = f
        if (p[a].distanceToSquared(p[b]) < 1e-14 || p[b].distanceToSquared(p[c]) < 1e-14 || p[a].distanceToSquared(p[c]) < 1e-14) continue
        this.tri(zone, f.map(x => p[x]), f.map(x => q[x]), f.map(x => t[x]))
      }
    }
    if (caps && !wrap) { this.polygon([...rings[0]], zone); this.polygon([...rings[n - 1]].reverse(), zone) }
    return this
  }

  /** Moulding along a plan line [[x, z], ...], left to right seen from outside. Profile [[d, y], ...] from bottom to top. */
  run(line, profile, zone, { closed = false, y = 0, caps = true } = {}) {
    const n = line.length
    const dir = i => { const a = line[(i + n) % n], b = line[(i + 1 + n) % n], l = Math.hypot(b[0] - a[0], b[1] - a[1]); return [(b[0] - a[0]) / l, (b[1] - a[1]) / l] }
    const rings = line.map(([x, z], i) => {
      const p = closed || i > 0 ? dir(i - 1) : dir(i), q = closed || i < n - 1 ? dir(i) : dir(i - 1)
      const a = [-p[1], p[0]], b = [-q[1], q[0]], k = 1 + a[0] * b[0] + a[1] * b[1], mx = (a[0] + b[0]) / Math.max(k, .15), mz = (a[1] + b[1]) / Math.max(k, .15)
      return profile.map(([d, h]) => v(x + mx * d, y + h, z + mz * d))
    })
    this.loft(rings, zone, { wrap: closed, crease: 20 })
    if (!closed && caps) {
      const back = r => [...r, ...[[0, profile.at(-1)[1]], [0, profile[0][1]]].map(([, h]) => v(0, y + h, 0))]
      for (const [ring, i] of [[rings[0], 0], [rings[n - 1], n - 1]]) {
        const points = back(ring)
        for (const k of [1, 2]) { points.at(-k).x = line[i][0]; points.at(-k).z = line[i][1] }
        this.polygon(i ? points.reverse() : points, zone)
      }
    }
    return this
  }

  /** Moulding along a curve in the plane of a front. Profile [[offset, d], ...] from the right of the travel to its left. */
  strip(frame, curve, profile, zone, { closed = false, caps = true, scale = null, crease = 32 } = {}) {
    if (!scale) curve = fit(frame, curve, closed)
    const n = curve.length
    const dir = i => { const a = curve[(i + n) % n], b = curve[(i + 1) % n], l = Math.hypot(b[0] - a[0], b[1] - a[1]) || 1; return [(b[0] - a[0]) / l, (b[1] - a[1]) / l] }
    const rings = curve.map(([s, y], i) => {
      const p = closed || i > 0 ? dir((i - 1 + n) % n) : dir(i), q = closed || i < n - 1 ? dir(i) : dir(i - 1)
      const k = Math.max(1 + p[0] * q[0] + p[1] * q[1], .3), mx = -(p[1] + q[1]) / k, my = (p[0] + q[0]) / k, f = scale ? scale(i / (n - 1)) : 1
      return profile.map(([o, d]) => frame.at(s + mx * o * f, y + my * o * f, d))
    })
    return this.loft(rings, zone, { wrap: closed, crease, caps: caps && !closed })
  }

  /** Turned or polygonal body around a vertical axis. Profile [[radius, y], ...] from bottom to top. */
  lathe([x, y, z], profile, zone, { sides = 24, turn = 0, from = 0, to = 2 * Math.PI, crease = sides > 10 ? 40 : 20 } = {}) {
    const full = to - from > 2 * Math.PI - 1e-6, rings = []
    for (let i = 0; i < (full ? sides : sides + 1); i++) {
      const a = turn + from + (to - from) * i / sides, s = Math.sin(a), c = Math.cos(a)
      rings.push(profile.map(([r, h]) => v(x + r * s, y + h, z + r * c)))
    }
    return this.loft(rings, zone, { wrap: full, crease })
  }

  /** Turns all repeated parts into plain triangles of this mesh. */
  bake() {
    const p = v(), n = v(), normals = new Matrix3()
    for (const { mesh: part, matrices } of this.shared.values()) for (const [name, from] of part.bake().zones) for (const [index, m] of matrices.entries()) {
      const to = this.zone(name), turn = m.determinant() < 0 ? [0, 2, 1] : [0, 1, 2]
      normals.getNormalMatrix(m)
      if (from.color && !to.color) to.color = new Array(to.position.length).fill(1)
      if (from.roomPane) { to.roomPane ??= []; to.roomZone ??= from.roomZone }
      for (let i = 0; i < from.position.length; i += 9) for (const k of turn) {
        const j = i + 3 * k, u = j / 3 * 2
        p.fromArray(from.position, j).applyMatrix4(m); n.fromArray(from.normal, j).applyMatrix3(normals).normalize()
        to.position.push(p.x, p.y, p.z); to.normal.push(n.x, n.y, n.z); to.uv.push(from.uv[u], from.uv[u + 1])
        if (to.color) to.color.push(...(from.color ? from.color.slice(j, j + 3) : [1, 1, 1]))
        if (from.roomPane) {
          const a = from.roomPane, k = u * 2
          to.roomPane.push(a[k], a[k + 1], (a[k + 2] + index * instanceStep) & 0xffffff, a[k + 3])
        }
      }
    }
    this.shared.clear()
    return this
  }

  /** Builds a part once and places it many times. Parts repeated inside it become part of its own triangles. */
  repeat(name, build, matrix) {
    const key = this.tint || this.shift ? name + '|' + [this.tint, this.shift].join('|') : name // painted parts are built apart
    let part = this.shared.get(key)
    if (!part) { const mesh = new FacadeMesh({ rooms: this.rooms }); mesh.tint = this.tint; mesh.shift = this.shift; build(mesh); mesh.bake(); this.shared.set(key, part = { mesh, matrices: [] }) }
    part.matrices.push(matrix.clone())
    return this
  }

  get triangles() {
    let sum = 0
    for (const z of this.zones.values()) sum += z.position.length / 9
    for (const p of this.shared.values()) sum += p.mesh.triangles * p.matrices.length
    return sum
  }

  /** `materials` maps zone names to materials. Unknown zones throw, so that no part goes missing silently. */
  toGroup(materials, { name = 'facade', scale = 1 } = {}) {
    const group = new Group()
    group.name = name
    const geometry = (z, tinted) => {
      const g = new BufferGeometry()
      g.setAttribute('position', new BufferAttribute(new Float32Array(z.position), 3).applyMatrix4(new Matrix4().makeScale(scale, scale, scale)))
      g.setAttribute('normal', new BufferAttribute(new Float32Array(z.normal), 3))
      g.setAttribute('uv', new BufferAttribute(Float32Array.from(z.uv, t => t * scale), 2))
      if (z.roomPane) g.setAttribute('roomPane', new BufferAttribute(new Float32Array(z.roomPane), 4))
      if (z.color || tinted) g.setAttribute('color', new BufferAttribute(z.color ? new Float32Array(z.color) : new Float32Array(z.position.length).fill(1), 3))
      g.computeBoundingSphere()
      return g
    }
    const material = zone => { const m = zone?.isRoomMaterial ? zone : materials[zone]; if (!m) throw new RangeError('No material for zone ' + zone + '.'); return m }
    const finish = (mesh, zone) => { mesh.name = zone; mesh.castShadow = mesh.receiveShadow = true; group.add(mesh) }
    for (const [zone, z] of this.zones) { const m = material(zone); finish(new Mesh(geometry(z, m.vertexColors), m), z.roomZone ?? zone) }
    for (const [part, { mesh, matrices }] of this.shared) for (const [zone, z] of mesh.zones) {
      const own = material(zone), m = new InstancedMesh(geometry(z, own.vertexColors), own, matrices.length)
      matrices.forEach((x, i) => m.setMatrixAt(i, scale === 1 ? x : x.clone().setPosition(v().setFromMatrixPosition(x).multiplyScalar(scale))))
      m.computeBoundingSphere()
      finish(m, part + ':' + (z.roomZone ?? zone))
    }
    return group
  }
}
