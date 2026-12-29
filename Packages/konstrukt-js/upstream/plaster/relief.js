import { measures } from '../limits.js'
import { BufferAttribute, BufferGeometry, DoubleSide, Group, InstancedBufferAttribute, InstancedMesh, Matrix4, Mesh, MeshBasicMaterial, MultiplyBlending, ShapeUtils, Vector2, Vector3 } from 'three'
import { lost } from './material.js'
import { clamp, random } from './tiles.js'

const cross = (a, b, p) => (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])
const size = o => o.reduce((s, p, i) => { const q = o[(i + 1) % o.length]; return s + p[0] * q[1] - q[0] * p[1] }, 0) / 2
const ccw = o => size(o) < 0 ? [...o].reverse() : [...o]
const convex = o => o.every((p, i) => cross(p, o[(i + 1) % o.length], o[(i + 2) % o.length]) > -1e-9)
const parts = o => { o = ccw(o); return convex(o) ? [o] : ShapeUtils.triangulateShape(o.map(p => new Vector2(...p)), []).map(t => ccw(t.map(i => o[i]))) }

/** Cuts a convex polygon of [s, y, d] along a line; d is carried along. */
function split(poly, a, b) {
  const inside = [], outside = []
  poly.forEach((p, i) => {
    const q = poly[(i + 1) % poly.length], u = cross(a, b, p), v = cross(a, b, q)
    if (u >= 0) inside.push(p); if (u <= 0) outside.push(p)
    if (u > 0 && v < 0 || u < 0 && v > 0) { const t = u / (u - v), m = p.map((x, k) => x + (q[k] - x) * t); inside.push(m); outside.push(m) }
  })
  return [inside, outside].map(o => o.length > 2 && Math.abs(size(o)) > 1e-10 ? o : null)
}
const box = o => { let a = 1e9, b = 1e9, c = -1e9, d = -1e9; for (const [x, y] of o) { a = Math.min(a, x); b = Math.min(b, y); c = Math.max(c, x); d = Math.max(d, y) } return [a, b, c, d] }
const apart = (p, q) => p[2] <= q[0] || q[2] <= p[0] || p[3] <= q[1] || q[3] <= p[1]
function clip(poly, outlines, holes) {
  let list = []
  for (const o of outlines) { if (apart(box(poly), o.box)) continue; let p = poly; for (let i = 0; p && i < o.length; i++) p = split(p, o[i], o[(i + 1) % o.length])[0]; if (p) list.push(p) }
  for (const h of holes) list = list.flatMap(poly => {
    if (apart(box(poly), h.box)) return [poly]
    const out = []; let rest = poly
    for (let i = 0; rest && i < h.length; i++) { const [a, b] = split(rest, h[i], h[(i + 1) % h.length]); if (b) out.push(b); rest = a }
    return rest ? out : out.length ? out : [poly]
  })
  return list
}

/** Flat pieces of one block: joint floor, bevels and face. */
function facets(a, x0, x1, y0, y1, left, right) {
  const small = Math.min(1, (x1 - x0) * .45 / (a.joint / 2 + a.bevel)), h = a.joint / 2 * small, k = h + a.bevel * small, f = -a.depth, list = [], sides = [true, right, true, left], u = [x0, x0 + h * left, x0 + k * left, x1 - k * right, x1 - h * right, x1], v = [y0, y0 + h, y0 + k, y1 - k, y1 - h, y1]
  const quad = (p, q, r, s) => list.push([p, q, r, s])
  const ring = i => [[u[i], v[i]], [u[5 - i], v[i]], [u[5 - i], v[5 - i]], [u[i], v[5 - i]]], d = [f, f, 0]
  for (const i of [0, 1]) { const o = ring(i), n = ring(i + 1); for (let e = 0; e < 4; e++) { if (!sides[e]) continue; const g = (e + 1) % 4; quad([...o[e], d[i]], [...o[g], d[i]], [...n[g], d[i + 1]], [...n[e], d[i + 1]]) } }
  const r = ring(2)
  if (a.rise && a.upright) { const c = [(x0 + x1) / 2, (y0 + y1) / 2, a.rise]; for (let e = 0; e < 4; e++) list.push([[...r[e], 0], [...r[(e + 1) % 4], 0], c]) } else list.push(r.map(p => [...p, 0]))
  return list
}

/** Wedges round an arch. `around` is the area they take from the level blocks, down to a chord inside the opening. */
function voussoirs(a, { s, y, r, rise = r, from = 0, to = 180, width = a.course, stones = 9 }) {
  if (rise > r) return pointed(a, { s, y, r, rise, width, stones })
  if (!(r > 0) || rise !== r || !(width > a.joint + 2 * a.bevel) || !(to > from) || to - from > 180 || !(Number.isInteger(stones) && stones > 1)) throw new RangeError('Invalid arch.')
  const step = (to - from) / stones * Math.PI / 180, low = r * Math.cos(step / 2) * .96, spot = (q, i) => { const t = from * Math.PI / 180 + step * i; return [s + Math.cos(t) * q, y + Math.sin(t) * q] }
  return { around: [...Array.from({ length: stones + 1 }, (_, i) => spot(r + width, i)), spot(low, stones), spot(low, 0)], facets: Array.from({ length: stones }, (_, i) => wedge(a, [spot(low, i), spot(r + width, i), spot(r + width, i + 1), spot(low, i + 1)], spot(r + width / 2, i + .5))).flat() }
}

/** Two arcs that meet in a point over the middle, with an upright joint there. `rise` is the height of the point above the springing. */
function pointed(a, { s, y, r, rise, width, stones }) {
  if (!(r > 0) || !(width > a.joint + 2 * a.bevel) || !(Number.isInteger(stones) && stones > 1)) throw new RangeError('Invalid arch.')
  const R = (r * r + rise * rise) / (2 * r), c = R - r, n = Math.ceil(stones / 2), end = Math.acos(c / R), low = R - r * .06, out = []
  const spot = (q, i, side) => i === n ? [s, y + Math.sqrt(Math.max(0, q * q - c * c))] : [s + side * Math.max(0, Math.cos(end / n * i) * q - c), y + Math.sin(end / n * i) * q]
  for (const side of [1, -1]) out.push({ around: [...Array.from({ length: n + 1 }, (_, i) => spot(R + width, i, side)), [s, y]], facets: Array.from({ length: n }, (_, i) => { const o = [spot(low, i, side), spot(R + width, i, side), spot(R + width, i + 1, side), spot(low, i + 1, side)]; return wedge(a, side > 0 ? o : [o[3], o[2], o[1], o[0]], o[0].map((_, k) => (o[0][k] + o[1][k] + o[2][k] + o[3][k]) / 4)) }).flat() })
  return out
}
/** Bevels and face of one wedge. Its first and third edge are joints, the second is the back; the last lies inside the opening. */
function wedge(a, o, middle) {
  const h = a.joint / 2, f = -a.depth, list = []
  const inset = by => o.map((p, e) => { const l = [o[(e + 3) % 4], p], m = [p, o[(e + 1) % 4]], move = ([a, b], d) => { const n = Math.hypot(b[0] - a[0], b[1] - a[1]), x = -(b[1] - a[1]) / n * d, z = (b[0] - a[0]) / n * d; return [[a[0] + x, a[1] + z], [b[0] + x, b[1] + z]] }
    const [a, b] = move(l, e === 0 ? 0 : by), [c, d] = move(m, e === 3 ? 0 : by), u = (c[0] - a[0]) * (d[1] - c[1]) - (c[1] - a[1]) * (d[0] - c[0]), v = (b[0] - a[0]) * (d[1] - c[1]) - (b[1] - a[1]) * (d[0] - c[0]), t = u / v; return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t] })
  const rings = [[o, f], [inset(h), f], [inset(h + a.bevel), 0]]
  for (const k of [0, 1]) for (const e of [0, 1, 2]) { const [p, d] = rings[k], [q, g] = rings[k + 1]; list.push([[...p[e], d], [...p[e + 1], d], [...q[e + 1], g], [...q[e], g]]) }
  const face = rings[2][0], top = [...middle, a.rise]
  if (a.rise) for (let e = 0; e < 4; e++) list.push([[...face[e], 0], [...face[(e + 1) % 4], 0], top]); else list.push(face.map(p => [...p, 0]))
  return list
}

class Build {
  constructor() { this.position = []; this.normal = []; this.uv = [] }
  tri(p, n, t) { for (let i = 0; i < 3; i++) { this.position.push(p[i].x, p[i].y, p[i].z); this.normal.push(n[i].x, n[i].y, n[i].z); this.uv.push(...t[i]) } }
  flat(p, t, out) { const n = new Vector3(), e = new Vector3(), g = new Vector3(); for (let i = 1; i + 1 < p.length; i++) n.add(e.subVectors(p[i], p[0]).cross(g.subVectors(p[i + 1], p[0]))); if (n.lengthSq() < 1e-20) return; n.normalize(); if (out && n.dot(out) < 0) { n.negate(); p = [...p].reverse(); t = [...t].reverse() } for (let i = 1; i + 1 < p.length; i++) this.tri([p[0], p[i], p[i + 1]], [n, n, n], [t[0], t[i], t[i + 1]]) }
  geometry() { const g = new BufferGeometry(); for (const [k, n] of [['position', 3], ['normal', 3], ['uv', 2]]) g.setAttribute(k, new BufferAttribute(new Float32Array(this[k]), n)); g.computeBoundingSphere(); g.computeBoundingBox(); return g }
}

/**
 * Real blocks and joints on a front. `frame` has `at(s, y, d)` like `Frame` of the facade module; `outline` and `holes` are lists of [s, y].
 * `lift` moves the block faces out of the wall. With `lift` equal to the joint depth the relief sits on an existing wall.
 * `corners` lists building edges as `{ s, normal }` with the outward normal of the neighbour wall: blocks run round them without a joint, and joints are mitred.
 * `arches` lays wedges round arched openings: `{ s, y, r, from, to, width, stones }` with the centre, the radius, and the angles of the arch in degrees from the right.
 * A `rise` above `r` makes it pointed; `r` is then half the width of the opening.
 */
export function plasterRelief(options) {
  if (!options?.frame || !options.outline || !options.plaster) throw new TypeError('Give a frame, outline and plaster.')
  return skin(blocks(options)[0], options.plaster.plain, 'plaster-relief')
}
const skin = (g, m, name) => { const mesh = new Mesh(g, m); mesh.name = name; mesh.castShadow = mesh.receiveShadow = true; return mesh }

/** Geometry of all blocks. With `far` only the wedges are built, and a flat sheet that leaves room for them. */
function blocks({ frame, outline, holes = [], plaster, lift = 0, ends = lift > 0, corners = [], arches = [], origin = [0, 0], far = false }) {
  measures({ lift })
  const a = plaster.ashlar; if (!a) throw new RangeError('Real relief needs a finish with joints; use `plasterEdges` for rough render.')
  const outer = parts(outline).map(o => Object.assign(o, { box: box(o) })), free = holes.flatMap(parts).map(o => Object.assign(o, { box: box(o) })), rounds = arches.flatMap(o => voussoirs(a, o)), rings = rounds.map(o => { const c = ccw(o.around); return Object.assign(c, { box: box(c) }) }), cut = [...free, ...rings], all = box(outline), work = new Build(), sheet = new Build(), front = frame.at(0, 0, 1).sub(frame.at(0, 0, 0)), axis = frame.at(1, 0, 0).sub(frame.at(0, 0, 0))
  const turns = corners.map(({ s, normal }) => { const n = normal.isVector3 ? normal : new Vector3(...normal); return [s, (1 - front.dot(n)) / axis.dot(n)] }), turn = s => turns.find(c => Math.abs(c[0] - s) < 1e-6), at = p => frame.at(p[0] + (turn(p[0])?.[1] ?? 0) * lift, p[1], p[2] + lift)
  let out = work
  // Joints end in the plane that halves the corner.
  const mitre = poly => { for (const [s, k] of turns) { const over = p => Math.sign(k) * (p[0] - s - k * p[2]), kept = []; poly.forEach((p, i) => { const q = poly[(i + 1) % poly.length], u = over(p), v = over(q); if (u <= 1e-9) kept.push(p); if (u > 1e-9 && v < -1e-9 || u < -1e-9 && v > 1e-9) { const t = u / (u - v); kept.push(p.map((x, j) => x + (q[j] - x) * t)) } }); poly = kept } return poly }
  // Cut edges are closed down to the joint floor. On the ends of a front that meets a neighbour only what stands proud of the face is closed.
  const rims = [...[...holes, ...rings].map(h => [h, -a.depth]), [outline, ends ? -a.depth : 0]].flatMap(([h, foot]) => ccw(h).map((p, i, o) => [p, o[(i + 1) % o.length], foot]))
  const close = (p, q) => { for (const [a, b, foot] of rims) {
    const l = Math.hypot(b[0] - a[0], b[1] - a[1]); if (l < 1e-9 || Math.abs(a[0] - b[0]) < 1e-6 && turn(a[0]) || Math.abs(cross(a, b, p)) > 1e-6 * l || Math.abs(cross(a, b, q)) > 1e-6 * l) continue
    const along = c => ((c[0] - a[0]) * (b[0] - a[0]) + (c[1] - a[1]) * (b[1] - a[1])) / (l * l), u = along(p), v = along(q); if (Math.abs(u - v) < 1e-7) continue
    const [t0, t1] = [(0 - u) / (v - u), (1 - u) / (v - u)].sort((x, y) => x - y), from = Math.max(0, t0), to = Math.min(1, t1); if (to - from < 1e-6) continue
    const at_ = t => p.map((x, k) => x + (q[k] - x) * t); let m = at_(from), n = at_(to); if (m[2] <= foot + 1e-7 && n[2] <= foot + 1e-7) continue
    if (m[2] < foot || n[2] < foot) { const t = (foot - m[2]) / (n[2] - m[2]), c = m.map((x, k) => x + (n[k] - x) * t); if (m[2] < foot) m = c; else n = c }
    const upright = Math.abs(n[1] - m[1]) > Math.abs(n[0] - m[0]), ring = [m, n, [n[0], n[1], foot], [m[0], m[1], foot]], w = frame.at(m[0] + n[1] - m[1], m[1] - n[0] + m[0], 0).sub(frame.at(m[0], m[1], 0))
    out.flat(ring.map(at), ring.map(c => [c[0] + (upright ? c[2] : 0), c[1] + (upright ? 0 : c[2])]), w)
  } }
  const lay = (f, cut) => { for (const c of clip(f, outer, cut)) {
    const p = mitre(c); if (p.length < 3) continue
    out.flat(p.map(at), p.map(q => [q[0], q[1]]), front)
    p.forEach((m, i) => close(m, p[(i + 1) % p.length]))
  } }
  rounds.forEach((o, i) => { for (const f of o.facets) lay(f, [...free, ...rings.slice(0, i)]) })
  if (far) { out = sheet; for (const o of outer) lay(o.map(p => [...p, 0]), cut) } else for (let row = Math.floor((all[1] - origin[1]) / a.course); origin[1] + row * a.course < all[3]; row++) {
    const y = origin[1] + row * a.course, shift = ((row % 2) + 2) % 2 * a.bond * a.length, first = a.upright ? Math.floor((all[0] - origin[0] + shift) / a.length) : 0, last = a.upright ? Math.ceil((all[2] - origin[0] + shift) / a.length) : 1
    for (let col = first; col < last; col++) {
      // Blocks at the ends of the front are made shorter, not cut, so a corner shows whole bosses.
      const left = origin[0] + col * a.length - shift, x0 = a.upright ? Math.max(all[0], left) : all[0], x1 = a.upright ? Math.min(all[2], left + a.length) : all[2]
      if (x1 - x0 < 1e-6) continue
      for (const f of facets(a, x0, x1, y, y + a.course, +(a.upright && !turn(x0)), +(a.upright && !turn(x1)))) lay(f, cut)
    }
  }
  return far ? [work.geometry(), sheet.geometry()] : [work.geometry()]
}

/** Height of the baked tile in metres at a place on the wall. */
function sampler({ tile: t }) {
  const n = t.size, f = v => v - Math.floor(v)
  return (u, v) => { const x = f(u / t.width) * n, y = f(v / t.height) * n, i = Math.floor(x), j = Math.floor(y), p = x - i, q = y - j, z = (a, b) => t.data[((b % n) * n + a % n) * 4 + 2]; return ((z(i, j) * (1 - p) + z(i + 1, j) * p) * (1 - q) + (z(i, j + 1) * (1 - p) + z(i + 1, j + 1) * p) * q) / 255 * t.relief }
}

/**
 * Real relief along edges, where a normal map would leave a ruler-straight outline: a strip of small triangles wraps each arris.
 * An edge is `{ path, a, b, start }`: points in 3D, the two outward normals (one, or one per point) and the place where the UVs of face a begin. `bevel` rounds the edge.
 */
export function plasterEdges(plaster, edges, { width = .07, cell = { ultra: .004, high: .008, medium: .012, low: .02 }[plaster.detail] ?? .008, bevel = .005, roughness = 1 } = {}) {
  measures({ width, cell }, .0001, 100000)
  measures({ bevel, roughness })
  if (!(width > 0) || !(cell > 0) || !(bevel >= 0)) throw new RangeError('Invalid edge measures.')
  const h = sampler(plaster), out = new Build(), low = plaster.tile.relief * .3, vec = p => p.isVector3 ? p.clone() : new Vector3(...p)
  for (const e of edges) {
    const path = e.path.map(vec), many = n => Array.isArray(n) && typeof n[0] !== 'number', normal = (n, i) => vec(many(n) ? n[Math.min(i, n.length - 1)] : n), rows = []
    let run = 0
    for (let i = 0; i + 1 < path.length; i++) {
      const p = path[i], q = path[i + 1], l = p.distanceTo(q), steps = Math.max(1, Math.round(l / cell)), a0 = normal(e.a, i), a1 = normal(e.a, i + 1), b0 = normal(e.b, i), b1 = normal(e.b, i + 1)
      for (let k = i ? 1 : 0; k <= steps; k++) { const t = k / steps; rows.push({ p: p.clone().lerp(q, t), a: a0.clone().lerp(a1, t).normalize(), b: b0.clone().lerp(b1, t).normalize(), run: run + l * t }) }
      run += l
    }
    const half = Math.max(2, Math.round(width / cell)), grid = rows.map(({ p, a, b, run }) => {
      // Along face a the strip runs against b, along face b against a.
      const line = []
      for (let k = -half; k <= half; k++) {
        const side = k <= 0 ? a : b, into = k <= 0 ? b : a, r = Math.abs(k) / half * width, z = h(run + 3.1, k / half * width + p.y * .37 + 1.7) - low, fade = clamp((1 - Math.abs(k) / half) * 2.2), q = p.clone().addScaledVector(into, -r), out = (Math.max(0, z) + bevel * .5) * fade * roughness - (Math.abs(k) === half ? .0012 : 0)
        // The strip stays outside the flat wall. The arris itself comes out less than its neighbours, which rounds it.
        if (k) q.addScaledVector(side, out); else q.addScaledVector(a, out * .5).addScaledVector(b, out * .5)
        line.push(q)
      }
      return line
    })
    // Shading comes from the same coordinates as the wall behind, so the strip does not show; only its outline is rough.
    const level = n => Math.abs(n.y) > .9998 ? new Vector3(1, 0, 0) : new Vector3(n.z, 0, -n.x).normalize(), upright = Math.abs(path.at(-1).y - path[0].y) > .98 * run, start = e.start ? vec(e.start) : new Vector3()
    const place = (i, j, side) => { const { a, b, run: along, p } = rows[i], q = grid[i][j]; if (side && !upright) return [q.clone().sub(p).dot(a), along]; const n = side ? b : a, u = level(n), d = q.clone().sub(start); return [d.dot(u), d.dot(n.clone().cross(u))] }
    const lean = (i, j) => { const { a, b } = rows[i], k = j - half, t = clamp(Math.abs(k) / half * width / Math.max(bevel, 1e-4)); return a.clone().add(b).normalize().lerp(k <= 0 ? a : b, k ? t : 0).normalize() }
    const m = 2 * half + 1, n = grid.length, u = new Vector3(), w = new Vector3()
    const flip = u.subVectors(grid[1][half], grid[0][half]).cross(w.subVectors(grid[0][half + 1], grid[0][half - 1])).dot(rows[0].a.clone().add(rows[0].b)) < 0
    for (let i = 0; i + 1 < n; i++) for (let j = 0; j + 1 < m; j++) for (const t of [[[i, j], [i + 1, j], [i + 1, j + 1]], [[i, j], [i + 1, j + 1], [i, j + 1]]]) { const o = flip ? [t[0], t[2], t[1]] : t; out.tri(o.map(([x, y]) => grid[x][y]), o.map(([x, y]) => lean(x, y)), o.map(([x, y]) => place(x, y, j >= half))) }
  }
  const mesh = new Mesh(out.geometry(), plaster.plain); mesh.name = 'plaster-edges'; mesh.castShadow = mesh.receiveShadow = true
  return mesh
}

/** Edge between a front and the reveal of one opening, ready for `plasterEdges`. `skipSill` leaves the lowest side free. */
export function openingEdge(frame, outline, { d = 0, skipSill = true } = {}) {
  measures({ d })
  let o = ccw(outline); const low = Math.min(...o.map(p => p[1])), n = o.length
  const front = frame.at(0, 0, 1).sub(frame.at(0, 0, 0)), start = skipSill ? o.findIndex((p, i) => Math.abs(p[1] - low) < 1e-6 && Math.abs(o[(i + 1) % n][1] - low) < 1e-6) : -1
  o = start < 0 ? [...o, o[0]] : [...o.slice(start + 1), ...o.slice(0, start + 1)]
  const side = (p, q) => frame.at(p[0] - (q[1] - p[1]), p[1] + (q[0] - p[0]), 0).sub(frame.at(p[0], p[1], 0)).normalize(), edges = []
  let path = [], normals = []
  const close = () => { if (path.length > 1) edges.push({ path, a: front, b: normals, start: frame.at(0, 0, 0) }); path = []; normals = [] }
  for (let i = 0; i + 1 < o.length; i++) {
    const own = side(o[i], o[i + 1]), last = i ? side(o[i - 1], o[i]) : null, next = i + 2 < o.length ? side(o[i + 1], o[i + 2]) : null
    if (!path.length) { path.push(frame.at(...o[i], d)); normals.push(last && last.dot(own) > .8 ? last.clone().add(own).normalize() : own) }
    path.push(frame.at(...o[i + 1], d)); const soft = next && next.dot(own) > .8; normals.push(soft ? next.clone().add(own).normalize() : own); if (!soft) close()
  }
  close(); return edges
}

function plate(frame, outline, holes, d) {
  const o = ccw(outline), hs = holes.map(ccw), all = [...o, ...hs.flat()], out = new Build(), front = frame.at(0, 0, 1).sub(frame.at(0, 0, 0))
  for (const t of ShapeUtils.triangulateShape(o.map(p => new Vector2(...p)), hs.map(h => h.map(p => new Vector2(...p))))) out.flat(t.map(i => frame.at(all[i][0], all[i][1], d)), t.map(i => [...all[i]]), front)
  return out.geometry()
}
function jambs(frame, holes, d0, d1) {
  const out = new Build()
  for (const h of holes.map(ccw)) { let run = 0
    const n = h.length, inward = (p, q) => frame.at(p[0] - (q[1] - p[1]), p[1] + (q[0] - p[0]), 0).sub(frame.at(p[0], p[1], 0)).normalize()
    h.forEach((p, i) => { const q = h[(i + 1) % n], l = Math.hypot(q[0] - p[0], q[1] - p[1]); if (l < 1e-9) return
      const own = inward(p, q), soft = o => o.dot(own) > .8 ? o.clone().add(own).normalize() : own, a = soft(inward(h[(i + n - 1) % n], p)), b = soft(inward(q, h[(i + 2) % n]))
      const P = [frame.at(...p, d0), frame.at(...q, d0), frame.at(...q, d1), frame.at(...p, d1)], upright = Math.abs(q[0] - p[0]) < 1e-6, uv = upright ? [[p[0] + d0, p[1]], [q[0] + d0, q[1]], [q[0] + d1, q[1]], [p[0] + d1, p[1]]] : [[d0, run], [d0, run + l], [d1, run + l], [d1, run]], N = [a, b, b, a]
      const good = P[1].clone().sub(P[0]).cross(P[2].clone().sub(P[0])).dot(own) > 0
      for (const t of [[0, 1, 2], [0, 2, 3]]) { const o = good ? t : [t[0], t[2], t[1]]; out.tri(o.map(k => P[k]), o.map(k => N[k]), o.map(k => uv[k])) }
      run += l })
  }
  return out.geometry()
}

/** Moves an outline sideways, to the left of its direction for a positive distance. Sharp corners are kept short. */
function shifted(o, by, closed = true) {
  const n = o.length, side = (p, q) => { const l = Math.hypot(q[0] - p[0], q[1] - p[1]) || 1; return [-(q[1] - p[1]) / l, (q[0] - p[0]) / l] }
  return o.map((p, i) => { const a = closed || i ? side(o[(i + n - 1) % n], p) : null, b = closed || i < n - 1 ? side(p, o[(i + 1) % n]) : null, u = a ?? b, v = b ?? a, k = by / Math.max(.35, 1 + u[0] * v[0] + u[1] * v[1]); return [p[0] + (u[0] + v[0]) * k, p[1] + (u[1] + v[1]) * k] })
}
/** The band round an opening as an outline for `createPlasterPanel`: down both sides and over the head, open at the sill. */
export function openingBand(outline, width = .12) {
  measures({ width })
  if (!(width > 0)) throw new RangeError('Invalid band width.')
  const o = ccw(outline), low = Math.min(...o.map(p => p[1])), n = o.length, start = o.findIndex((p, i) => Math.abs(p[1] - low) < 1e-6 && Math.abs(o[(i + 1) % n][1] - low) < 1e-6), path = start < 0 ? o : [...o.slice(start + 1), ...o.slice(0, start + 1)]
  return ccw([...path, ...shifted(path, -width, false).reverse()])
}

/**
 * A sheet of render with real thickness and a rounded rim: bands round windows, infill between timbers, render that runs out against stone. Metres on the front.
 * `thickness` is the height of its face above d, `rim` the width of the rounded edge, `swell` makes the middle fuller, `waver` lets the edge wander as by hand, `foot` is how deep the rim starts behind d.
 */
export function createPlasterPanel({ frame, outline, holes = [], plaster, d = 0, thickness = .012, rim = Math.min(.012, thickness), swell = 0, waver = 0, foot = .004, seed = 1 } = {}) {
  if (!frame || !outline || !plaster) throw new TypeError('Give a frame, outline and plaster.')
  measures({ d, thickness, rim, swell, waver, foot })
  if (!(thickness > 0) || !(rim > 0) || !(swell >= 0) || !(waver >= 0) || !(foot >= 0)) throw new RangeError('Invalid panel measures.')
  const r = random(seed * 71 + 5), out = new Build(), zero = frame.at(0, 0, 0), axis = frame.at(1, 0, 0).sub(zero), up = frame.at(0, 1, 0).sub(zero), front = frame.at(0, 0, 1).sub(zero), wave = Array.from({ length: 6 }, (_, i) => [2 ** (i / 1.6) * 5, r() * 9, r() * 9, .9 ** i])
  // One wandering field for the whole panel, so neighbouring points move together and nothing crosses.
  const stray = (x, y, k) => waver * wave.reduce((s, [f, a, b, w]) => s + w * Math.sin(f * (k ? x * .6 + y : x - y * .7) + (k ? a : b) + 1.7 * Math.sin(f * .6 * (k ? y : x) + b)), 0) / 2.4
  // Coarse render keeps its grain on the rim.
  const grain = plaster.tile.relief >= .003 ? sampler(plaster) : null, low = plaster.tile.relief * .45, fine = grain ? { ultra: .003, high: .005 }[plaster.detail] ?? .012 : waver ? .012 : 0
  const loop = (o, hole) => { o = ccw(o); if (hole) o.reverse(); if (fine) { o = o.flatMap((p, i) => { const q = o[(i + 1) % o.length], m = Math.max(1, Math.round(Math.hypot(q[0] - p[0], q[1] - p[1]) / fine)); return Array.from({ length: m }, (_, k) => [p[0] + (q[0] - p[0]) * k / m, p[1] + (q[1] - p[1]) * k / m]) }).map(([x, y]) => [x + stray(x, y, 0), y + stray(x, y, 1)]) } return o }
  const loops = [loop(outline), ...holes.map(h => loop(h, true))], inner = loops.map(o => shifted(o, rim)), lines = inner.flatMap(o => o.map((p, i) => [p, o[(i + 1) % o.length]])), steps = plaster.detail === 'low' ? 2 : 6
  const inset = (x, y) => { let m = 1e9; for (const [p, q] of lines) { const a = q[0] - p[0], b = q[1] - p[1], t = clamp(((x - p[0]) * a + (y - p[1]) * b) / (a * a + b * b || 1)); m = Math.min(m, Math.hypot(x - p[0] - a * t, y - p[1] - b * t)) } return m }
  const full = (x, y) => { if (!swell) return 0; const t = clamp(inset(x, y) / .16); return swell * t * (2 - t) }
  const face = ShapeUtils.triangulateShape(inner[0].map(p => new Vector2(...p)), inner.slice(1).map(h => h.map(p => new Vector2(...p)))), all = inner.flat(), put = (list, n) => { const p = list.map(q => frame.at(q[0], q[1], d + q[2])); if (p[1].clone().sub(p[0]).cross(p[2].clone().sub(p[0])).dot(front) < 0) { p.reverse(); list = [...list].reverse(); n = [...n].reverse() } out.tri(p, n, list.map(q => [q[0], q[1]])) }
  const tilt = ([x, y]) => { const e = .004; return front.clone().addScaledVector(axis, -(full(x + e, y) - full(x - e, y)) / (2 * e)).addScaledVector(up, -(full(x, y + e) - full(x, y - e)) / (2 * e)).normalize() }
  for (const t of face) { const tri = ccw(t.map(i => all[i])), lay = p => [...p, thickness + full(...p)]
    if (!swell) { put(tri.map(lay), [front, front, front]); continue }
    // A full panel needs points inside: cut it along one grid for the whole front.
    const b = box(tri), c = .03, own = [Object.assign(tri, { box: b })]
    for (let j = Math.floor(b[1] / c); j * c < b[3]; j++) for (let i = Math.floor(b[0] / c); i * c < b[2]; i++) for (const poly of clip([[i * c, j * c], [i * c + c, j * c], [i * c + c, j * c + c], [i * c, j * c + c]], own, [])) for (let k = 1; k + 1 < poly.length; k++) { const p = [poly[0], poly[k], poly[k + 1]]; if (Math.abs(size(p)) > 1e-10) put(p.map(lay), p.map(tilt)) } }
  const h = thickness + foot
  loops.forEach((o, l) => { const m = o.length, away = inner[l].map((p, i) => { const a = o[i], x = a[0] - p[0], y = a[1] - p[1], s = Math.hypot(x, y) || 1; return axis.clone().multiplyScalar(x / s).addScaledVector(up, y / s) })
    const ring = k => { const t = k / steps * Math.PI / 2; return o.map((p, i) => { const q = inner[l][i], c = 1 - Math.cos(t); return [p[0] + (q[0] - p[0]) * c, p[1] + (q[1] - p[1]) * c, h * Math.sin(t) - foot] }).map((q, i) => { const g = grain && k && k < steps ? (grain(q[0] + 2.3, q[1] + q[2]) - low) * Math.sin(2 * t) : 0, s = away[i]; return g ? [q[0] + s.dot(axis) * g * Math.cos(t), q[1] + s.dot(up) * g * Math.cos(t), q[2] + g * Math.sin(t)] : q }) }, bend = (i, k) => { const t = k / steps * Math.PI / 2; return away[i].clone().multiplyScalar(Math.cos(t) * h).addScaledVector(front, Math.sin(t) * rim).normalize() }
    for (let k = 0; k < steps; k++) { const a = ring(k), b = ring(k + 1); for (let i = 0; i < m; i++) { const j = (i + 1) % m; put([a[i], a[j], b[j]], [bend(i, k), bend(j, k), bend(j, k + 1)]); put([a[i], b[j], b[i]], [bend(i, k), bend(j, k + 1), bend(i, k + 1)]) } } })
  return skin(out.geometry(), plaster.plain, 'plaster-panel')
}

/** Tells each vertex its place on the front, for gaps that agree on faces, reveals, edges and the wall behind. */
function place(geometry, frame, corners, side) {
  const zero = frame.at(0, 0, 0), axis = frame.at(1, 0, 0).sub(zero), up = frame.at(0, 1, 0).sub(zero), front = frame.at(0, 0, 1).sub(zero), pos = geometry.attributes.position, n = pos.count, face = new Float32Array(n * 4), edge = new Float32Array(n * 3), p = new Vector3(), away = zero.dot(axis) + zero.dot(front) * 1.37 + axis.x * 5.1 + axis.z * 8.3 // Fronts in one line go on with the pattern, others start elsewhere in it.
  const ends = corners.map(({ s, normal }) => { const c = frame.at(s, 0, 0), m = normal.isVector3 ? normal : new Vector3(...normal); return { s, key: c.x * .83 + c.z * .56, right: m.dot(axis) > 0, bend: Math.abs(m.dot(axis)) } }), left = ends.find(e => !e.right), right = ends.find(e => e.right)
  for (let i = 0; i < n; i++) {
    p.fromBufferAttribute(pos, i).sub(zero); let s = p.dot(axis), depth = -p.dot(front), round = null
    // The strip along a corner lies half on the neighbour.
    if (side) for (const e of ends) if (Math.abs(s - e.s) < .03 && depth > .001) { round = e; s = e.s + (e.right ? -1 : 1) * depth / e.bend; depth = 0 }
    face.set([s + away, p.dot(up), left ? s - left.s : 1e3, right ? right.s - s : 1e3], i * 4); edge.set([left?.key ?? 0, right?.key ?? 0, depth], i * 3)
  }
  geometry.setAttribute('plasterFace', new BufferAttribute(face, 4)); geometry.setAttribute('plasterEdge', new BufferAttribute(edge, 3)); return geometry
}

/**
 * A complete rendered front with openings. Near the camera it has real joints, rough edges and gaps where render is lost, farther away a flat face with the same pattern.
 * Call `update(camera)` before each frame. `corners` lists the s of upright building edges as `{ s, normal }` with the outward normal of the neighbour wall.
 * Both walls name their common edge and share one plaster; one of them says `strip: false`, so that the rough edge is built once.
 */
export function createPlasterWall({ frame, outline, holes = [], plaster, reveal = .2, revealPlaster = plaster, corners = [], arches = [], near = 9, edge = {}, skipSill = true, origin = [0, 0] } = {}) {
  if (!frame || !outline || !plaster) throw new TypeError('Give a frame, outline and plaster.')
  measures({ reveal, near })
  const a = plaster.ashlar, depth = a?.depth ?? 0, group = new Group(), close = new Group(), away = new Group(), centre = new Vector3(), eye = new Vector3(), swap = []; group.name = 'plaster-wall'; close.name = 'near'; away.name = 'far'
  const add = (to, g, m, name, side) => { const mesh = skin(place(g, frame, corners, side), m, name); to.add(mesh); return mesh }
  // Hairlines are drawn. Round an arch they are cut like the deeper joints.
  const real = a && (depth + a.rise >= .006 || arches.length > 0)
  // UVs count from the origin of the joints.
  const sheet = d => { const g = plate(frame, outline, holes, 0), uv = g.attributes.uv, pos = g.attributes.position, zero = frame.at(0, 0, 0); for (let i = 0; i < uv.count; i++) uv.setXY(i, uv.getX(i) - origin[0], uv.getY(i) - origin[1])
    if (d) { const axis = frame.at(1, 0, 0).sub(zero), front = frame.at(0, 0, 1).sub(zero), p = new Vector3(); for (let i = 0; i < pos.count; i++) { p.fromBufferAttribute(pos, i); const s = p.clone().sub(zero).dot(axis), c = corners.find(c => Math.abs(c.s - s) < 1e-4), n = c && (c.normal.isVector3 ? c.normal : new Vector3(...c.normal)), k = c ? -d * (1 - front.dot(n)) / axis.dot(n) : 0; p.addScaledVector(axis, k).addScaledVector(front, -d); pos.setXYZ(i, p.x, p.y, p.z); uv.setX(i, uv.getX(i) + k) } g.computeBoundingSphere(); g.computeBoundingBox() }
    return g }
  if (real) {
    add(close, plasterRelief({ frame, outline, holes, plaster, corners, arches, origin }).geometry, plaster.face('skin'), 'plaster-relief')
    if (arches.length) { const [rings, flat] = blocks({ frame, outline, holes, plaster, corners, arches, origin, far: true }), t = flat.attributes.uv; for (let i = 0; i < t.count; i++) t.setXY(i, t.getX(i) - origin[0], t.getY(i) - origin[1]); add(away, flat, plaster.face('wall'), 'plaster-face'); add(away, rings, plaster.plain, 'plaster-arches') } else add(away, sheet(0), plaster.face('wall'), 'plaster-face')
  } else swap.push([add(group, sheet(0), plaster.face('wall'), 'plaster-face'), plaster.face('wall'), plaster.face('gaps')])
  if (holes.length && reveal > 0) {
    const m = add(real ? close : group, jambs(frame, holes, real ? -depth : 0, -reveal), real ? revealPlaster.face('skin') : revealPlaster.plain, 'plaster-reveal')
    if (real) add(away, jambs(frame, holes, 0, -reveal), revealPlaster.plain, 'plaster-reveal'); else swap.push([m, revealPlaster.plain, revealPlaster.face('skin')])
  }
  if (!real && plaster.tile.relief >= .003) {
    const front = frame.at(0, 0, 1).sub(frame.at(0, 0, 0)), y = outline.map(p => p[1]), list = [...holes.flatMap(h => openingEdge(frame, h, { skipSill })), ...corners.filter(c => c.strip !== false).map(({ s, normal, from = Math.min(...y), to = Math.max(...y) }) => ({ path: [frame.at(s, from, 0), frame.at(s, to, 0)], a: front, b: normal, start: frame.at(0, 0, 0) }))]
    if (list.length) add(close, plasterEdges(plaster, list, edge).geometry, plaster.face('skin'), 'plaster-edges', true)
  }
  const core = add(close, sheet(lost + depth), plaster.face('core'), 'plaster-core'), edges = core.geometry.attributes.plasterEdge; core.castShadow = false; for (let i = 0; i < edges.count; i++) edges.setZ(i, 0) // It follows the pattern of the face.
  group.add(close, away); const b = box(outline); centre.copy(frame.at((b[0] + b[2]) / 2, (b[1] + b[3]) / 2, 0)); const w = (b[2] - b[0]) / 2, h = (b[3] - b[1]) / 2, axis = frame.at(1, 0, 0).sub(frame.at(0, 0, 0))
  const count = o => { let n = 0; o.traverse(m => { if (m.isMesh) n += (m.geometry.index?.count ?? m.geometry.attributes.position.count) / 3 }); return n }, shared = count(group) - count(close) - count(away)
  close.visible = false
  return {
    group, triangles: { near: shared + count(close), far: shared + count(away) },
    update(camera) {
      group.worldToLocal(eye.setFromMatrixPosition(camera.matrixWorld)).sub(centre); const s = eye.dot(axis), gap = Math.hypot(Math.max(0, Math.abs(s) - w), Math.max(0, Math.abs(eye.y) - h), Math.sqrt(Math.max(0, eye.x ** 2 + eye.z ** 2 - s * s)))
      close.visible = gap < near; away.visible = !close.visible; core.visible = plaster.age.loss > 0; const open = close.visible && core.visible; for (const [m, whole, cut] of swap) m.material = open ? cut : whole
    },
    dispose() { group.traverse(m => { if (m.isMesh) m.geometry.dispose() }); group.removeFromParent() }
  }
}

/**
 * Lays UVs in metres over walls that bend: towers, bays, arches. Neighbouring triangles unroll without stretch while the bend stays below `crease` degrees.
 * Level runs stay level, and v is the height wherever a wall stands upright. Returns a new geometry.
 */
export function wallUVs(geometry, { crease = 40 } = {}) {
  const g = geometry.index ? geometry.toNonIndexed() : geometry.clone(), p = g.attributes.position, n = p.count / 3, uv = new Float32Array(n * 6), at = i => new Vector3().fromBufferAttribute(p, i), key = v => `${Math.round(v.x * 1e4)},${Math.round(v.y * 1e4)},${Math.round(v.z * 1e4)}`, limit = Math.cos(crease * Math.PI / 180)
  const tris = Array.from({ length: n }, (_, t) => {
    const v = [at(t * 3), at(t * 3 + 1), at(t * 3 + 2)], normal = v[1].clone().sub(v[0]).cross(v[2].clone().sub(v[0])).normalize(), u = Math.abs(normal.y) > .9998 ? new Vector3(1, 0, 0) : new Vector3(normal.z, 0, -normal.x).normalize(), w = normal.clone().cross(u)
    return { v, normal, keys: v.map(key), flat: v.map(q => [q.dot(u), q.dot(w)]) }
  }), edges = new Map()
  tris.forEach((t, i) => { for (let k = 0; k < 3; k++) { const e = [t.keys[k], t.keys[(k + 1) % 3]].sort().join('|'); if (!edges.has(e)) edges.set(e, []); edges.get(e).push([i, k]) } })
  const seeds = tris.map((_, i) => i).sort((a, b) => Math.abs(tris[a].normal.y) - Math.abs(tris[b].normal.y))
  for (const s of seeds) { if (tris[s].done) continue; tris[s].done = tris[s].flat; const queue = [s]
    while (queue.length) { const i = queue.shift(), t = tris[i]
      for (let k = 0; k < 3; k++) for (const [j, m] of edges.get([t.keys[k], t.keys[(k + 1) % 3]].sort().join('|'))) { const o = tris[j]; if (o.done || o.normal.dot(t.normal) < limit) continue
        const same = o.keys[m] === t.keys[k], a = o.flat[m], b = o.flat[(m + 1) % 3], c = t.done[same ? k : (k + 1) % 3], d = t.done[same ? (k + 1) % 3 : k], turn = Math.atan2(d[1] - c[1], d[0] - c[0]) - Math.atan2(b[1] - a[1], b[0] - a[0]), C = Math.cos(turn), S = Math.sin(turn)
        o.done = o.flat.map(q => { const x = q[0] - a[0], y = q[1] - a[1]; return [c[0] + x * C - y * S, c[1] + x * S + y * C] }); queue.push(j) } } }
  tris.forEach((t, i) => t.done.forEach((q, k) => uv.set(q, (i * 3 + k) * 2)))
  g.setAttribute('uv', new BufferAttribute(uv, 2)); return g
}

/**
 * Dirty runs below sills, ledges and brackets: one draw call for any number of them. Each place is `{ frame, s, y, w, h, d }`, y the underside of the sill.
 * The runs darken what lies behind, so they fit every finish. WebGL only.
 */
export function createSillStreaks(places, { strength = .6, seed = 1, colour = [.42, .39, .35] } = {}) {
  if (!(strength >= 0 && strength <= 1)) throw new RangeError('Strength runs from 0 to 1.')
  const g = new BufferGeometry(), r = random(seed * 53 + 3), data = new Float32Array(places.length * 4), m = new MeshBasicMaterial({ transparent: true, depthWrite: false, blending: MultiplyBlending, premultipliedAlpha: true, toneMapped: false, fog: false, side: DoubleSide, polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -4 }), level = { value: strength }
  g.setAttribute('position', new BufferAttribute(new Float32Array([0, -1, 0, 1, -1, 0, 1, 0, 0, 0, 0, 0]), 3)); g.setAttribute('normal', new BufferAttribute(new Float32Array(12).map((_, i) => i % 3 === 2 ? 1 : 0), 3)); g.setAttribute('uv', new BufferAttribute(new Float32Array([0, 1, 1, 1, 1, 0, 0, 0]), 2)); g.setIndex([0, 1, 2, 0, 2, 3])
  const mesh = new InstancedMesh(g, m, places.length); mesh.name = 'sill-streaks'; mesh.renderOrder = 1
  places.forEach((o, i) => { const { frame, s, y, w, h = 1.3, d = .004 } = o, x = frame.at(s + 1, 0, 0).sub(frame.at(s, 0, 0)), z = frame.at(0, 0, 1).sub(frame.at(0, 0, 0)); mesh.setMatrixAt(i, new Matrix4().makeBasis(x.multiplyScalar(w), new Vector3(0, h, 0), z).setPosition(frame.at(s - w / 2, y, d))); data.set([w, h, r() * 40, o.strength ?? 1], i * 4) })
  g.setAttribute('streak', new InstancedBufferAttribute(data, 4))
  m.onBeforeCompile = s => {
    s.uniforms.streakLevel = level
    s.vertexShader = s.vertexShader.replace('#include <common>', '#include <common>\nattribute vec4 streak; varying vec4 vStreak; varying vec2 vRun;').replace('#include <begin_vertex>', '#include <begin_vertex>\nvStreak = streak; vRun = vec2( uv.x * streak.x, uv.y );')
    s.fragmentShader = s.fragmentShader.replace('#include <common>', `#include <common>
      varying vec4 vStreak; varying vec2 vRun; uniform float streakLevel;
      float skHash( float n ) { return fract( sin( n * 78.233 ) * 43758.5453 ); }
      float skNoise( float x ) { float i = floor( x ), f = fract( x ); return mix( skHash( i ), skHash( i + 1. ), f * f * ( 3. - 2. * f ) ); }`)
      .replace('#include <opaque_fragment>', `
        float x = vRun.x + .006 * sin( vRun.y * 9. + vStreak.z ) + vStreak.z, edge = min( vRun.x, vStreak.x - vRun.x ), y = vRun.y, soft = clamp( .02 / ( fwidth( vRun.x ) + 1e-5 ), 0., 1. ), sum = 0.;
        // Water leaves the sill at its ends first, so the runs are longest there.
        float ends = exp( -edge * edge / .004 ), long1 = .25 + .75 * max( ends, skNoise( x * 13. ) ), long2 = .15 + .7 * skNoise( x * 34. + 9. );
        sum += ( .3 + .7 * skNoise( x * 23. + 3. ) ) * smoothstep( long1, long1 * .15, y ) * .75; sum += mix( .5, skNoise( x * 90. ), soft ) * smoothstep( long2, 0., y ) * .6; sum += smoothstep( .1, 0., y ) * .3;
        sum *= smoothstep( 0., .03, edge ) * smoothstep( 1., .7, y ) * vStreak.w * streakLevel;
        outgoingLight = mix( vec3( 1. ), vec3( ${colour.map(v => v.toFixed(3)).join(', ')} ), clamp( sum, 0., .9 ) ); diffuseColor.a = 1.;
        gl_FragColor = vec4( outgoingLight, 1. );`).replace('#include <colorspace_fragment>', '')
  }
  m.customProgramCacheKey = () => 'sill-streaks' + colour
  mesh.computeBoundingSphere()
  return { mesh, setStrength(v) { level.value = clamp(v) }, dispose() { g.dispose(); m.dispose(); mesh.dispose(); mesh.removeFromParent() } }
}
