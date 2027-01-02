// Geometry kernel for masonry buildings. Generic: no names or data of a particular site.
// Everything is described on a wall map (u along, v elevation, d depth behind the face, all in metres),
// so the same panel, opening, string course or battlement works on a straight wall and on a round tower.
import { BufferGeometry, Float32BufferAttribute, Group, Mesh } from 'three'
import { checkedRooms, markPane, paneTag } from '../rooms/pane.js'

const attach = (f, props) => { for (const k in props) Object.defineProperty(f, k, { value: props[k] }); return f }

/** Straight wall from A to B ([x, z]). Clockwise outlines, seen from above with north up, face outwards. */
export function planeMap(A, B, { slope = 0 } = {}) {
  const L = Math.hypot(B[0] - A[0], B[1] - A[1]), tx = (B[0] - A[0]) / L, tz = (B[1] - A[1]) / L
  const f = (u, v, d = 0) => [A[0] + tx * u - tz * d, v + slope * u, A[1] + tz * u + tx * d]
  return attach(f, { length: L, du: Infinity, normal: () => [tz, 0, -tx], tangent: () => [tx, 0, tz], slope })
}

/** Round wall, clockwise from angle a0 (0 = east, pi/2 = south). `length` limits the arc. */
export function roundMap([cx, cz], r, a0 = 0, a1 = a0 + Math.PI * 2, { batter = null, segment = .16 } = {}) {
  const f = (u, v, d = 0) => {
    const a = a0 + u / r, q = r - d + (batter ? batter(v) : 0)
    return [cx + q * Math.cos(a), v, cz + q * Math.sin(a)]
  }
  return attach(f, {
    length: (a1 - a0) * r, du: Math.max(.5, r * segment), slope: 0,
    normal: u => [Math.cos(a0 + u / r), 0, Math.sin(a0 + u / r)],
    tangent: u => [-Math.sin(a0 + u / r), 0, Math.cos(a0 + u / r)]
  })
}

const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
const unit = a => { const l = Math.hypot(...a) || 1; return [a[0] / l, a[1] / l, a[2] / l] }
const mix = (a, b, t) => a + (b - a) * t

/** Height of a segmental arch at x (-1 to 1) as a share of its rise. */
const segment = (x, w, rise) => { const R = (w * w / 4 + rise * rise) / (2 * rise); return (Math.sqrt(Math.max(0, R * R - x * x * w * w / 4)) - (R - rise)) / rise }

export class Stonework {
  constructor({ rooms } = {}) {
    this.sets = new Map(); this.shift = 0; this.rooms = checkedRooms(rooms)
  }
  _set(name) {
    let s = this.sets.get(name)
    if (!s) this.sets.set(name, s = { p: [], n: [], uv: [], w: [], i: [] })
    return s
  }
  /** Four corners, texture coordinates in metres, wear = [height above foot, distance below top]. */
  quad(mat, P, uv, wear, normals) {
    if (this.cut) return this._broken(mat, P, uv, wear, normals)
    this._quad(mat, P, uv, wear, normals)
  }
  /** Keeps only what lies below the broken edge `cut(x, z)`. Set `cut` to build any part as a ruin. */
  _broken(mat, P, uv, wear, normals) {
    const lerp = (a, b, t) => a.map((v, i) => v + (b[i] - v) * t), W = wear ?? [[9, 9], [9, 9], [9, 9], [9, 9]], n4 = normals?.length === 4 ? normals : null
    let g = cross(sub(P[1], P[0]), sub(P[3], P[0])); if (dot(g, g) < 1e-12) g = cross(sub(P[2], P[1]), sub(P[3], P[1]))
    g = unit(g); const hint = normals?.[0] ?? g, face = dot(g, hint) < 0 ? [-g[0], -g[1], -g[2]] : g
    const n = Math.max(1, Math.ceil(Math.max(Math.hypot(P[1][0] - P[0][0], P[1][2] - P[0][2]), Math.hypot(P[2][0] - P[3][0], P[2][2] - P[3][2])) / .55))
    const V = (i, t) => { const [a, b] = i ? [3, 2] : [0, 1]; return { p: lerp(P[a], P[b], t), uv: lerp(uv[a], uv[b], t), w: lerp(W[a], W[b], t), n: n4 ? unit(lerp(n4[a], n4[b], t)) : face } }
    for (let k = 0; k < n; k++) {
      const poly = [V(0, k / n), V(0, (k + 1) / n), V(1, (k + 1) / n), V(1, k / n)], out = []
      for (const v of poly) v.d = this.cut(v.p[0], v.p[2]) - v.p[1]
      if (poly.every(v => v.d <= 0)) continue
      for (let i = 0; i < 4; i++) { const a = poly[i], b = poly[(i + 1) % 4]; if (a.d > 0) out.push(a); if (a.d > 0 !== b.d > 0) { const t = a.d / (a.d - b.d); out.push({ p: lerp(a.p, b.p, t), uv: lerp(a.uv, b.uv, t), w: lerp(a.w, b.w, t), n: a.n }) } }
      for (let i = 1; i + 1 < out.length; i++) { const q = [out[0], out[i], out[i + 1], out[i + 1]]; this._quad(mat, q.map(v => v.p), q.map(v => v.uv), q.map(v => v.w), q.map(v => v.n)) }
    }
  }
  _quad(mat, P, uv, wear, normals) {
    const s = this._set(mat), k = s.p.length / 3
    let g = cross(sub(P[1], P[0]), sub(P[3], P[0]))
    if (dot(g, g) < 1e-12) g = cross(sub(P[2], P[1]), sub(P[3], P[1]))
    const flat = unit(g), hint = normals?.[0] ?? flat
    const flip = dot(flat, hint) < 0
    for (let j = 0; j < 4; j++) {
      s.p.push(...P[j]); s.uv.push(uv[j][0] + this.shift, uv[j][1])
      const n = normals && normals.length === 4 ? normals[j] : flip ? [-flat[0], -flat[1], -flat[2]] : flat
      s.n.push(...n); s.w.push(...(wear?.[j] ?? [9, 9]))
    }
    if (flip) s.i.push(k, k + 2, k + 1, k, k + 3, k + 2); else s.i.push(k, k + 1, k + 2, k, k + 2, k + 3)
  }
  tri(mat, P, uv, wear, hint) { this.quad(mat, [P[0], P[1], P[2], P[2]], [uv[0], uv[1], uv[2], uv[2]], wear && [wear[0], wear[1], wear[2], wear[2]], hint && [hint]) }

  /** Wall face with real openings. See `opening` for their fields. */
  panel(mat, map, u0, u1, v0, v1, { openings = [], d = 0, foot = v0, top = v1, trim = 'dressed' } = {}) {
    const eps = 1e-4, us = [u0, u1], vs = [v0, v1], step = Math.min(map.du, typeof foot === 'function' ? 2.5 : Infinity)
    if (step < Infinity) { const n = Math.ceil((u1 - u0) / step); for (let i = 1; i < n; i++) us.push(mix(u0, u1, i / n)) }
    const live = openings.filter(o => o.u - o.w / 2 > u0 && o.u + o.w / 2 < u1 && o.v > v0 - eps && o.v + o.h < v1)
    for (const o of live) { us.push(o.u - o.w / 2, o.u + o.w / 2); vs.push(o.v, o.v + o.h) }
    const clean = a => a.sort((x, y) => x - y).filter((x, i) => !i || x - a[i - 1] > eps)
    const U = clean(us), V = clean(vs)
    const at = (u, v) => map(u, v, d), ft = typeof foot === 'function' ? foot : () => foot, wear = (v, u = u0) => [v - ft(u), top - v]
    for (let i = 0; i + 1 < U.length; i++) for (let j = 0; j + 1 < V.length; j++) {
      const a = U[i], b = U[i + 1], c = V[j], e = V[j + 1], mu = (a + b) / 2, mv = (c + e) / 2
      if (live.some(o => Math.abs(mu - o.u) < o.w / 2 && mv > o.v && mv < o.v + o.h)) continue
      const P = [at(a, c), at(b, c), at(b, e), at(a, e)]
      this.quad(mat, P, [[a, P[0][1]], [b, P[1][1]], [b, P[2][1]], [a, P[3][1]]], [wear(c, a), wear(c, b), wear(e, b), wear(e, a)],
        [map.normal(a), map.normal(b), map.normal(b), map.normal(a)])
    }
    for (const o of live) this.opening(mat, map, o, d, ft(o.u), top, trim)
  }

  /** o: { u, v, w, h, head: flat|round|pointed|segment (with rise), depth, back: material|null, trim: bool, lights, bars, sill } */
  opening(mat, map, o, d0, foot, top, trim) {
    if (this.hollow && o.back) o = { ...o, back: null, bars: 0 }
    const { u, v, w, h, head = 'flat', depth = .45, back = 'void', lights = 1 } = o
    const tag = this.rooms && back === 'glass' ? paneTag(o, map(u, v, d0)) : null
    const l = u - w / 2, r = u + w / 2, rise = head === 'round' ? Math.min(w / 2, h) : head === 'pointed' ? Math.min(w * .86, h) : head === 'segment' ? Math.min(o.rise ?? w * .18, w / 2, h) : 0
    const spring = v + h - rise, reveal = o.reveal ?? (o.trim ? trim : mat)
    const N = rise ? (w > 1 ? 10 : 6) : 0
    const arc = [[l, spring]]
    for (let i = 1; i < N; i++) {
      const t = i / N, x = -1 + 2 * t
      const y = head === 'round' ? Math.sqrt(Math.max(0, 1 - x * x)) : head === 'segment' ? segment(x, w, rise) : (() => { const R = (rise * rise + w * w / 4) / w, q = w / 2 - Math.abs(x) * w / 2; return Math.sqrt(Math.max(0, R * R - (R - q) ** 2)) / rise })()
      arc.push([u + x * w / 2, spring + y * rise])
    }
    arc.push([r, spring])
    const P = (a, b, dd) => map(a, b, d0 + dd), wr = b => [b - foot, top - b]
    if (rise) for (let i = 0; i < N; i++) {                              // spandrels up to the square head
      const [a, b] = arc[i], [c, e] = arc[i + 1], y = v + h
      this.quad(mat, [P(a, b, 0), P(c, e, 0), P(c, y, 0), P(a, y, 0)], [[a, b], [c, e], [c, y], [a, y]], [wr(b), wr(e), wr(y), wr(y)], [map.normal((a + c) / 2)])
    }
    const loop = [[l, v], ...arc, [r, v]], cx = u, cy = v + h * .5
    for (let i = 0; i < loop.length; i++) {                               // reveals, sill last
      const [a, b] = loop[i], [c, e] = loop[(i + 1) % loop.length]
      if (Math.hypot(a - c, b - e) < 1e-4) continue
      const p0 = P(a, b, 0), p1 = P(c, e, 0), p2 = P(c, e, depth), p3 = P(a, b, depth)
      const mid = P((a + c) / 2, (b + e) / 2, 0), inn = P(cx, cy, 0)
      const s = Math.hypot(a - c, b - e), dark = [Math.max(0, b - foot), .2]
      this.quad(reveal, [p0, p1, p2, p3], [[a, b], [a + s, b], [a + s, b + depth], [a, b + depth]], [dark, dark, dark, dark], [sub(inn, mid)])
    }
    if (back) {                                                           // glass, boards or darkness at the back
      const k = o.set ?? depth * .72, uvw = (a, b) => [a, b], one = [9, 9]
      const zone = tag ? this.rooms : back, pane = tag ? this._set(zone) : null, start = pane?.p.length
      if (spring > v) this.quad(zone, [P(l, v, k), P(r, v, k), P(r, spring, k), P(l, spring, k)], [uvw(l - u, 0), uvw(r - u, 0), uvw(r - u, spring - v), uvw(l - u, spring - v)], [one, one, one, one], [map.normal(u)])
      for (let i = 0; i < N; i++) {
        const [a, b] = arc[i], [c, e] = arc[i + 1]
        this.quad(zone, [P(a, spring, k), P(c, spring, k), P(c, e, k), P(a, b, k)], [uvw(a - u, spring - v), uvw(c - u, spring - v), uvw(c - u, e - v), uvw(a - u, b - v)], [one, one, one, one], [map.normal(u)])
      }
      // u increases to the viewer's left on an outward-facing castle wall.
      if (pane) markPane(pane, pane.p, start, P(r, v, k), P(l, v, k), h, tag)
    }
    const bar = o.barWidth ?? .11, zd = depth * .3
    for (let i = 1; i < lights; i++) {                                    // mullions, one transom on tall lights
      const m = l + w * i / lights, x = (m - u) / (w / 2)
      const y = rise ? spring + (head === 'round' ? Math.sqrt(1 - x * x) : head === 'segment' ? segment(x, w, rise) : 1 - Math.abs(x) ** 1.5) * rise * .98 : v + h
      this.box(trim, map, m - bar / 2, m + bar / 2, v, y, d0 + zd, d0 + depth * .75)
    }
    if (o.transom) this.box(trim, map, l, r, v + h * o.transom - bar / 2, v + h * o.transom + bar / 2, d0 + zd, d0 + depth * .75)
    if (o.trim) {                                                         // dressed surround, slightly proud
      const q = o.trimWidth ?? .2, e = .035
      this.box(trim, map, l - q, l, v, spring, d0 - e, d0 + .02); this.box(trim, map, r, r + q, v, spring, d0 - e, d0 + .02)
      this.box(trim, map, l - q - .06, r + q + .06, v - .2, v, d0 - .09, d0 + .02)
      if (!rise) this.box(trim, map, l - q, r + q, v + h, v + h + q * 1.15, d0 - e, d0 + .02)
      for (let i = 0; i < N; i++) {
        const out = ([a, b]) => { const dx = a - u, dy = b - spring + (head === 'pointed' ? .12 * w : head === 'segment' ? (w * w / 4 - rise * rise) / (2 * rise) : 0), s = Math.hypot(dx, dy) || 1; return [a + dx / s * q, b + dy / s * q] }
        const A = arc[i], B = arc[i + 1], C = out(B), D = out(A)
        const f = [A, B, C, D], g = .012
        this.quad(trim, f.map(([a, b]) => P(a, b, -e)), f, f.map(([, b]) => wr(b)), [map.normal(u)])
        this.quad(trim, [P(...D, -e), P(...C, -e), P(...C, g), P(...D, g)], [[0, 0], [.3, 0], [.3, .05], [0, .05]], null, [sub(P(...D, -e), P(...A, -e))])
        this.quad(trim, [P(...A, -e), P(...B, -e), P(...B, g), P(...A, g)], [[0, 0], [.3, 0], [.3, .05], [0, .05]], null, [sub(P(...A, -e), P(...D, -e))])
      }
    }
  }

  /** Straight bar between two points [u, v] on the wall, for tracery, struts and braces. */
  bar(mat, map, [ua, va], [ub, vb], width, d0, d1) {
    const l = Math.hypot(ub - ua, vb - va), x = -(vb - va) / l * width / 2, y = (ub - ua) / l * width / 2
    const f = [[ua - x, va - y], [ub - x, vb - y], [ub + x, vb + y], [ua + x, va + y]], N = map.normal((ua + ub) / 2)
    this.quad(mat, f.map(([a, b]) => map(a, b, d0)), [[0, 0], [l, 0], [l, width], [0, width]], null, [N])
    for (let i = 0; i < 4; i++) {
      const [a, b] = f[i], [c, e] = f[(i + 1) % 4], m = map((a + c) / 2, (b + e) / 2, d0), o = map((ua + ub) / 2, (va + vb) / 2, d0)
      this.quad(mat, [map(a, b, d0), map(c, e, d0), map(c, e, d1), map(a, b, d1)], [[0, 0], [l, 0], [l, Math.abs(d1 - d0)], [0, Math.abs(d1 - d0)]], null, [sub(m, o)])
    }
  }
  /** Buttress or blind panel that ends in a pointed gable. */
  gablet(mat, map, u, w, v0, v1, rise, project, { trim = mat, foot = v0 } = {}) {
    const a = u - w / 2, b = u + w / 2, p = -project, N = map.normal(u)
    this.box(mat, map, a, b, v0, v1, p, .05, { foot, top: v1 + rise })
    this.tri(mat, [map(a, v1, p), map(b, v1, p), map(u, v1 + rise, p)], [[a, v1], [b, v1], [u, v1 + rise]], [[9, 2], [9, 2], [9, 0]], N)
    this.bar(trim, map, [a - .08, v1 - .05], [u, v1 + rise + .05], .2, p - .09, .05); this.bar(trim, map, [u, v1 + rise + .05], [b + .08, v1 - .05], .2, p - .09, .05)
  }

  /** Closed profile [[d, v], ...] pulled along the wall. Used for boxes, strings, copings and plinths. */
  extrude(mat, map, u0, u1, profile, { caps = true, foot, top } = {}) {
    const n = map.du < Infinity ? Math.max(1, Math.ceil((u1 - u0) / map.du)) : 1
    const lo = foot ?? -Infinity, hi = top ?? Infinity
    const wear = v => [lo === -Infinity ? 9 : v - lo, hi === Infinity ? 9 : hi - v]
    let cd = 0, cv = 0; for (const [d, v] of profile) { cd += d / profile.length; cv += v / profile.length }
    let run = 0
    for (let k = 0; k < profile.length; k++) {
      const [d0, a] = profile[k], [d1, b] = profile[(k + 1) % profile.length], s = Math.hypot(d1 - d0, b - a)
      if (s < 1e-5) continue
      const vert = Math.abs(b - a) > Math.abs(d1 - d0)
      let area = 0; for (let q = 0; q < profile.length; q++) { const [x1, y1] = profile[q], [x2, y2] = profile[(q + 1) % profile.length]; area += x1 * y2 - x2 * y1 }
      const nd = (b - a) / s * Math.sign(area), nv = -(d1 - d0) / s * Math.sign(area)
      for (let i = 0; i < n; i++) {
        const ua = mix(u0, u1, i / n), ub = mix(u0, u1, (i + 1) / n), N = map.normal((ua + ub) / 2)
        const P = [map(ua, a, d0), map(ub, a, d0), map(ub, b, d1), map(ua, b, d1)]
        const hint = [-N[0] * nd, nv, -N[2] * nd]
        const T = vert ? [P[0][1], P[1][1], P[2][1], P[3][1]] : [d0, d0, d1, d1]
        this.quad(mat, P, [[ua, T[0]], [ub, T[1]], [ub, T[2]], [ua, T[3]]], [wear(a), wear(a), wear(b), wear(b)], [hint])
      }
      run += s
    }
    if (caps) for (const [u, s] of [[u0, -1], [u1, 1]]) {
      const t = map.tangent(u), hint = [t[0] * s, 0, t[2] * s]
      for (let k = 1; k + 1 < profile.length; k++) {
        const q = [profile[0], profile[k], profile[k + 1]]
        this.tri(mat, q.map(([d, v]) => map(u, v, d)), q.map(([d, v]) => [d, v]), q.map(([, v]) => wear(v)), hint)
      }
    }
  }
  box(mat, map, u0, u1, v0, v1, d0, d1, o) { this.extrude(mat, map, u0, u1, [[d0, v0], [d0, v1], [d1, v1], [d1, v0]], o) }

  /** Horizontal polygon, any simple outline of [x, z]. height may be a number or (x, z) => y. */
  cap(mat, outline, height, { up = 1, wear = [9, 9] } = {}) {
    const y = typeof height === 'function' ? height : () => height
    for (const [a, b, c] of triangulate(outline)) {
      const P = [a, b, c].map(i => [outline[i][0], y(...outline[i]), outline[i][1]])
      this.tri(mat, P, P.map(p => [p[0], p[2]]), [wear, wear, wear], [0, up, 0])
    }
  }

  /**
   * Battlement on a wall map: breast wall, merlons with weathered coping, sloping sills between them.
   * outer is the depth of the outer face (negative = projecting), t the thickness.
   */
  battlement(mat, map, u0, u1, v, { trim = 'dressed', outer = 0, t = .55, breast = .95, merlon = 1.05, pitch = 2.1, gap = .72, slits = 0, phase = 'merlon', ruin = null } = {}) {
    const L = u1 - u0, n = Math.max(1, Math.round((L + (phase === 'merlon' ? gap : 0)) / pitch))
    const m = (L + (phase === 'merlon' ? gap : 0)) / n - gap, o = outer, i = outer + t, foot = v - 4
    this.extrude(mat, map, u0, u1, [[o, v], [o, v + breast], [i, v + breast], [i, v]], { foot, top: v + breast + merlon })
    for (let k = 0; k < n; k++) {
      const a = u0 + (phase === 'merlon' ? 0 : gap / 2) + k * (m + gap), b = a + m, y0 = v + breast, y1 = y0 + merlon
      if (ruin && ruin(k, (a + b) / 2)) continue
      const slit = slits && k % slits === 0 && m > .9
      if (slit) {
        const c = (a + b) / 2, s = .06
        for (const [p, q] of [[a, c - s], [c + s, b]]) this.box(mat, map, p, q, y0, y1, o, i, { foot, top: y1 })
        this.box(mat, map, c - s, c + s, y0, y0 + .22, o, i, { foot, top: y1 }); this.box(mat, map, c - s, c + s, y1 - .2, y1, o, i, { foot, top: y1 })
      } else this.box(mat, map, a, b, y0, y1, o, i, { foot, top: y1 })
      this.extrude(trim, map, a - .05, b + .05, [[o - .07, y1], [o - .07, y1 + .07], [o + t * .5, y1 + .2], [i + .07, y1 + .07], [i + .07, y1]], { foot, top: y1 + .2 })
      if (k + 1 < n || phase !== 'merlon') this.extrude(trim, map, b + .05, b + gap - .05, [[o - .05, y0], [o - .05, y0 + .05], [i, y0 + .13], [i, y0]], { foot, top: y0 + .13 })
    }
  }

  /** Row of stone corbels carrying a projecting parapet. */
  corbels(mat, map, u0, u1, v, { project = .35, height = .75, width = .3, pitch = .8 } = {}) {
    const n = Math.max(1, Math.round((u1 - u0) / pitch)), p = (u1 - u0) / n
    for (let k = 0; k < n; k++) {
      const c = u0 + (k + .5) * p, a = c - width / 2, b = c + width / 2
      this.extrude(mat, map, a, b, [[.05, v - height], [-project * .3, v - height * .86], [-project * .42, v - height * .55], [-project * .72, v - height * .45], [-project, v - height * .18], [-project, v], [.05, v]], { foot: v - 6, top: v })
    }
  }
  /** Weathered string course. */
  string(mat, map, u0, u1, v, { project = .12, height = .22, foot, top } = {}) {
    this.extrude(mat, map, u0, u1, [[.03, v], [-project * .6, v + height * .15], [-project, v + height * .45], [-project, v + height * .62], [.03, v + height]], { foot, top })
  }

  /** One mesh per material. A missing material throws. */
  toGroup(materials) {
    const group = new Group()
    for (const [name, geometry] of this.geometries()) {
      const material = geometry.hasAttribute('roomPane') ? this.rooms : materials[name]
      if (!material) throw new Error(`Stonework: no material "${name}"`)
      const mesh = new Mesh(geometry, material); mesh.name = name; mesh.castShadow = mesh.receiveShadow = true; group.add(mesh)
    }
    return group
  }
  /** @returns {Map<string, BufferGeometry>} */
  geometries() {
    const out = new Map()
    for (const [name, s] of this.sets) {
      if (!s.i.length) continue
      const g = new BufferGeometry()
      g.setAttribute('position', new Float32BufferAttribute(s.p, 3)); g.setAttribute('normal', new Float32BufferAttribute(s.n, 3))
      g.setAttribute('uv', new Float32BufferAttribute(s.uv, 2)); g.setAttribute('wear', new Float32BufferAttribute(s.w, 2))
      if (s.roomPane) g.setAttribute('roomPane', new Float32BufferAttribute(s.roomPane, 4))
      // Keep user-authored glass quads in their own ordinary material slot.
      let slot = name
      if (s.roomPane) {
        slot = 'glass'
        while (this.sets.has(slot)) slot += ':rooms'
      }
      g.setIndex(s.i); out.set(slot, g)
    }
    return out
  }
}

/** Ear clipping for small simple outlines. */
export function triangulate(p) {
  const n = p.length; let area = 0
  for (let i = 0; i < n; i++) { const a = p[i], b = p[(i + 1) % n]; area += a[0] * b[1] - b[0] * a[1] }
  const s = Math.sign(area), I = [...p.keys()], out = []
  const c = (a, b, q) => ((b[0] - a[0]) * (q[1] - a[1]) - (b[1] - a[1]) * (q[0] - a[0])) * s
  let guard = n * n
  while (I.length > 3 && guard--) {
    for (let i = 0; i < I.length; i++) {
      const a = I[(i + I.length - 1) % I.length], b = I[i], d = I[(i + 1) % I.length]
      if (c(p[a], p[b], p[d]) <= 1e-9) { if (Math.abs(c(p[a], p[b], p[d])) <= 1e-9) { I.splice(i, 1); break } continue }
      if (I.some(k => k !== a && k !== b && k !== d && c(p[a], p[b], p[k]) >= 0 && c(p[b], p[d], p[k]) >= 0 && c(p[d], p[a], p[k]) >= 0)) continue
      out.push([a, b, d]); I.splice(i, 1); break
    }
  }
  if (I.length === 3) out.push(I)
  return out
}

/** Clockwise order as seen on a map with z pointing south. */
export function clockwise(q) {
  let s = 0; for (let i = 0; i < q.length; i++) { const a = q[i], b = q[(i + 1) % q.length]; s += a[0] * b[1] - b[0] * a[1] }
  return s > 0 ? q : [...q].reverse()
}
/** Moves an outline by d metres, positive outwards, for clockwise outlines. Corners are mitred. */
export function offset(q, d, closed = true) {
  const n = q.length, nor = (a, b) => { const l = Math.hypot(b[0] - a[0], b[1] - a[1]); return [(b[1] - a[1]) / l, -(b[0] - a[0]) / l] }
  return q.map((p, i) => {
    const a = closed || i ? nor(q[(i + n - 1) % n], p) : null, b = closed || i < n - 1 ? nor(p, q[(i + 1) % n]) : null
    if (!a || !b) { const m = a ?? b; return [p[0] + m[0] * d, p[1] + m[1] * d] }
    const k = d / Math.max(.3, 1 + a[0] * b[0] + a[1] * b[1])
    return [p[0] + (a[0] + b[0]) * k, p[1] + (a[1] + b[1]) * k]
  })
}
