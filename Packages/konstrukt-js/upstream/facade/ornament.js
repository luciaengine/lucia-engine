import { counts, measures } from '../limits.js'
import { Vector3 } from 'three'
import { Frame } from './mesh.js'
import { arc, heads } from './arches.js'
import { glazedFace } from '../rooms/pane.js'

const tau = Math.PI * 2
const lerp = (a, b, t) => a + (b - a) * t
/** Outline of an opening. `s` is its centre, `y` its sill. `head`: flat, round, segment, pointed, ogee or trefoil. `rise` is the height of a segment or gothic head. */
export function openingOutline({ s, y, w, h, head = 'flat', rise = w * (heads[head] ? .87 : .18), n }) {
  const a = s - w / 2, b = s + w / 2
  if (head === 'flat') return [[a, y], [b, y], [b, y + h], [a, y + h]]
  if (head === 'round') return [[a, y], [b, y], ...arc(s, y + h - w / 2, w / 2, 0, Math.PI, n ?? 14)]
  if (heads[head]) return [[a, y], [b, y], ...heads[head](w / 2, rise).reverse().map(([x, q]) => [s + x, y + h - rise + q])]
  if (head !== 'segment') throw new RangeError('Choose a flat, round, segment, pointed, ogee or trefoil head.')
  const r = (w * w / 4 + rise * rise) / (2 * rise), t = Math.asin(Math.min(1, w / 2 / r))
  return [[a, y], [b, y], ...arc(s, y + h - r, r, Math.PI / 2 - t, Math.PI / 2 + t, n ?? 8)]
}

/** Flat dressed surround, flush at the opening. `sill` leaves the bottom open. */
export function surround(mesh, frame, o, { width = .16, depth = .05, zone = 'stone', ears = 0, sill = false } = {}) {
  measures({ width, depth, ears })
  const inner = openingOutline(o), k = { ...o, s: o.s, w: o.w + 2 * width, h: o.h + width + (sill ? width : 0), y: o.y - (sill ? width : 0) }
  if (o.head === 'segment') k.rise = (o.rise ?? o.w * .18) * k.w / o.w
  if (heads[o.head]) k.rise = (o.rise ?? o.w * .87) + width
  const outer = openingOutline(k)
  if (!sill) {
    // One closed ring without the bottom member.
    const ring = [outer[0], inner[0], ...inner.slice(2).reverse(), inner[1], outer[1], ...outer.slice(2)]
    // inner head runs right to left, so reversed it leads from the left jamb to the right one
    mesh.slab(frame, ring, 0, depth, zone)
  } else mesh.slab(frame, outer, 0, depth, zone, { holes: [inner] })
  if (ears) for (const side of [-1, 1]) for (let y = o.y + .15, i = 0; y + .3 < o.y + o.h; y += .62, i++) {
    const a = o.s + side * (o.w / 2 + width), b = a + side * ears
    mesh.box(frame, Math.min(a, b), Math.max(a, b), y, y + .3, 0, depth, zone)
  }
}

/** Projecting shelf or cornice on a front with returned ends. Profile [[d, y], ...] from bottom to top. */
export function ledge(mesh, frame, s0, s1, y, profile, zone = 'stone', d = 0) {
  const ends = [[s0, 0], [s1, 0]], line = (frame.split ? frame.split(ends, false) : ends).map(([s]) => { const p = frame.at(s, 0, d); return [p.x, p.z] })
  mesh.run(line, profile, zone, { y: frame.y + y })
}
const scaled = (rows, depth, height) => rows.map(([d, y]) => [d * depth, y * height])
export const profiles = {
  sill: (d = .12, h = .16) => scaled([[0, 0], [.55, .05], [.6, .35], [1, .5], [1, .85], [.9, 1], [0, 1.05]], d, h),
  string: (d = .1, h = .24) => scaled([[0, 0], [.35, .08], [.4, .4], [.85, .55], [1, .62], [1, .85], [0, 1]], d, h),
  cornice: (d = .45, h = .6) => scaled([[0, 0], [.12, 0], [.14, .16], [.24, .24], [.26, .4], [.42, .52], [.8, .58], [.82, .74], [.9, .78], [1, .93], [1, 1], [0, 1.06]], d, h),
  base: (d = .1, h = .6) => scaled([[1, 0], [1, .82], [.55, .94], [0, 1]], d, h)
}

/** Row of blocks under a cornice. */
export function dentils(mesh, frame, s0, s1, y, { width = .14, height = .16, depth = .12, pitch = .3, d = 0, zone = 'stone', console: scroll = false } = {}) {
  measures({ width, height, depth, d })
  measures({ pitch }, .001, 100000)
  const n = Math.max(1, Math.round((s1 - s0) / pitch)), key = ['dentil', width, height, depth, zone, scroll].join()
  const f = new Frame([0, 0], [1, 0])
  for (let i = 0; i < n; i++) mesh.repeat(key, m => {
    if (!scroll) return m.box(f, -width / 2, width / 2, 0, height, 0, depth, zone)
    const side = [[0, 0], [.35, .12], [.55, .4], [.95, .62], [1, .85], [1, 1]].map(([a, b]) => [a * depth, b * height])
    m.loft([-width / 2, width / 2].map(x => side.map(([z, h]) => new Vector3(x, h, z))), zone, { crease: 50 })
    for (const x of [-1, 1]) {
      const p = [...side, [0, height]].map(([z, h]) => new Vector3(x * width / 2, h, z))
      m.polygon(x > 0 ? p.reverse() : p, zone)
    }
  }, frame.matrix(lerp(s0, s1, (i + .5) / n), y, d))
}

/** Dressed corner blocks with brick between them. `side` is +1 when the wall continues towards larger s. */
export function quoins(mesh, frame, s, y0, y1, { side = 1, height = .36, pitch = 1.08, long = .62, short = .62, depth = .07, zone = 'stone' } = {}) {
  measures({ side, height, long, short, depth })
  measures({ pitch }, .001, 100000)
  let i = 0
  for (let y = y0; y + height <= y1 + 1e-6; y += pitch, i++) {
    const w = i % 2 ? short : long, a = side > 0 ? s - depth : s - w, b = side > 0 ? s + w : s + depth, c = .025
    const o = [[a, y], [b, y], [b, y + height], [a, y + height]], q = [[a + c, y + c], [b - c, y + c], [b - c, y + height - c], [a + c, y + height - c]]
    mesh.loft(o.map((p, k) => [frame.at(p[0], p[1], 0), frame.at(p[0], p[1], depth - c), frame.at(q[k][0], q[k][1], depth)]), zone, { wrap: true, crease: 10 })
    mesh.face(frame, q, zone, { d: depth })
  }
}

const balusterProfiles = { turned: [[.5, 0], [.5, .09], [.34, .11], [.28, .17], [.46, .3], [.5, .4], [.4, .55], [.25, .7], [.22, .78], [.36, .83], [.3, .88], [.5, .91], [.5, 1]],
  colonnette: [[.5, 0], [.5, .08], [.33, .12], [.36, .4], [.3, .7], [.4, .73], [.4, .75], [.29, .78], [.34, .88], [.5, .95], [.5, 1]] }
/** Balustrade between s0 and s1. The caller sets piers, see `pier`. */
export function balustrade(mesh, frame, s0, s1, y, { height = .85, depth = .26, pitch = .26, d = 0, zone = 'stone', detail = 'full', baluster = 'turned' } = {}) {
  measures({ height, depth, d })
  measures({ pitch }, .001, 100000)
  const rows = balusterProfiles[baluster]
  if (!rows) throw new RangeError('Choose turned or colonnette balusters.')
  const foot = height * .16, rail = height * .17, h = height - foot - rail, r = Math.min(.095, pitch * .4)
  mesh.box(frame, s0, s1, y, y + foot, d - depth / 2, d + depth / 2, zone)
  mesh.box(frame, s0, s1, y + height - rail, y + height - rail * .55, d - depth * .5, d + depth * .5, zone)
  mesh.box(frame, s0, s1, y + height - rail * .55, y + height, d - depth * .62, d + depth * .62, zone)
  const n = Math.max(1, Math.floor((s1 - s0) / pitch)), sides = detail === 'low' ? 5 : 10
  for (let i = 0; i < n; i++) mesh.repeat(['baluster', baluster, h.toFixed(3), r, zone, sides].join(),
    m => m.lathe([0, 0, 0], rows.map(([a, b]) => [a * 2 * r, b * h]), zone, { sides }), frame.matrix(lerp(s0, s1, (i + .5) / n), y + foot, d))
}
/** Square pier or pedestal centred on (s, d) with foot and cap. */
export function pier(mesh, frame, s, y, { width = .4, height = 1, d = 0, zone = 'stone', cap = .06 } = {}) {
  measures({ width, height, d, cap })
  mesh.lathe(frame.at(s, y, d).toArray(), [[width / 2 + cap * .6, 0], [width / 2 + cap * .6, height * .12], [width / 2, height * .16], [width / 2, height * .84], [width / 2 + cap, height * .88], [width / 2 + cap, height]]
    .map(([r, h]) => [r * Math.SQRT2, h]), zone, { sides: 4, turn: turnOf(frame, s) })
  mesh.polygon([[-1, 1], [1, 1], [1, -1], [-1, -1]].map(([a, b]) => frame.at(s + a * (width / 2 + cap), y + height, d + b * (width / 2 + cap))), zone)
}

const turnOf = (frame, s) => { const [ux, uz] = frame.axes?.(s) ?? [frame.ux, frame.uz]; return Math.atan2(-uz, ux) + Math.PI / 4 }
/** Obelisk on a moulded foot, square on plan. */
export function obelisk(mesh, frame, s, y, { width = .42, height = 2, d = 0, zone = 'stone', ball = true } = {}) {
  measures({ width, height, d })
  const w = width / 2 * Math.SQRT2, h = height, top = ball ? .9 : 1
  mesh.lathe(frame.at(s, y, d).toArray(), [[1, 0], [1, .1], [.8, .12], [.8, .2], [1.1, .23], [1.1, .27], [.62, .29], [.7, .34], [.66, .37], [.2, top * .97], [0, top]].map(([r, t]) => [r * w, t * h]), zone, { sides: 4, turn: turnOf(frame, s) })
  if (ball) sphere(mesh, frame.at(s, y + h * .92, d), width * .2, zone)
}
export function sphere(mesh, p, r, zone = 'stone', sides = 12) {
  counts({ sides }, 3, 256)
  measures({ r })
  mesh.lathe([p.x, p.y, p.z], arc(0, 0, r, -Math.PI / 2, Math.PI / 2, Math.max(5, sides >> 1)).map(([a, b]) => [Math.max(0, a), b]), zone, { sides })
}
/** Pedestal with a ball. */
export function ballFinial(mesh, frame, s, y, { width = .42, height = 1.1, d = 0, zone = 'stone' } = {}) {
  measures({ width, height, d })
  const r = Math.min(width * .5, height * .24), h = height - 2 * r
  mesh.lathe(frame.at(s, y, d).toArray(), [[1, 0], [1, .1], [.84, .16], [.84, .66], [1.18, .78], [1.18, .86], [.5, .9], [.32, 1], [0, 1.02]].map(([a, t]) => [a * width / 2 * Math.SQRT2, t * h]), zone, { sides: 4, turn: turnOf(frame, s) })
  sphere(mesh, frame.at(s, y + h + r * .92, d), r, zone, 16)
}
/** Gable finial, square on plan: flared foot, swelling moulding, tall slender shaft, cap and ball. */
export function finial(mesh, frame, s, y, { width = .5, height = 2.4, d = 0, zone = 'stone', ball = true } = {}) {
  measures({ width, height, d })
  const w = width / 2 * Math.SQRT2, r = width * .17, h = height - (ball ? 2 * r : 0)
  mesh.lathe(frame.at(s, y, d).toArray(), [[1, 0], [1, .05], [.88, .08], [.62, .15], [.54, .24], [.62, .27], [.84, .33], [.84, .37], [.6, .42], [.52, .46], [.58, .48], [.58, .5], [.46, .53], [.27, .9], [.46, .94], [.46, .97], [.2, 1], [0, 1]].map(([a, t]) => [a * w, t * h]), zone, { sides: 4, turn: turnOf(frame, s), crease: 12 })
  if (ball) sphere(mesh, frame.at(s, y + h + r * .92, d), r, zone, 14)
}
/** Turned roof spike: shaft, bulbs and a small vane. */
export function spike(mesh, p, { height = 3, radius = .16, zone = 'metal', vane = true } = {}) {
  measures({ height, radius })
  const rows = [[1.6, 0], [1, .06], [.8, .16], [1.4, .18], [1.5, .2], [.9, .23], [.55, .4], [.28, .62], [.55, .63], [.8, .66], [.55, .69], [.14, .7], [.12, .97], [0, 1]]
  mesh.lathe([p.x, p.y, p.z], rows.map(([r, t]) => [r * radius, t * height]), zone, { sides: 10 })
  if (vane) {
    const f = new Frame([p.x, p.z], [p.x + 1, p.z], p.y), y = height * .86, w = radius * 2.6
    for (const a of [-1, 1]) mesh.strip(f, arc(a * w * .5, y, w * .5, a > 0 ? Math.PI : 0, a > 0 ? -.4 : Math.PI + .4, 8), [[-.012, -.01], [-.012, .01], [.012, .01], [.012, -.01], [-.012, -.01]], zone, { caps: false })
  }
}

/** Spiral scroll with a boss. `start` is the outer end, `dir` +1 winds anticlockwise. */
export function volute(mesh, frame, { cx, cy, r, turns = 1.4, start = Math.PI / 2, dir = 1, width = r * .3, depth = .16, d = 0, zone = 'stone', eye = r * .24, plate = null } = {}) {
  measures({ cx, cy, r, start, dir, width, depth, d, eye })
  measures({ turns }, 0, 100)
  const n = Math.max(14, Math.ceil(turns * 18)), inner = eye * 1.1
  const curve = Array.from({ length: n + 1 }, (_, i) => { const t = i / n, q = lerp(r - width / 2, inner, t ** .85), a = start + dir * tau * turns * t; return [cx + q * Math.cos(a), cy + q * Math.sin(a)] })
  const w = width / 2, p = [[-w, d], [-w, d + depth * .7], [-w * .55, d + depth], [w * .55, d + depth], [w, d + depth * .7], [w, d]]
  mesh.strip(frame, dir > 0 ? curve : curve.reverse(), p, zone, { scale: t => dir > 0 ? lerp(1, .4, t) : lerp(.4, 1, t) })
  mesh.loft(ringsFacing(frame, cx, cy, [[eye, d], [eye, d + depth * .8], [eye * .7, d + depth * 1.15], [0, d + depth * 1.25]], 14), zone, { wrap: true })
  if (plate) mesh.slab(frame, arc(cx, cy, r - width * .4, 0, tau, 28).slice(0, -1), d, d + depth * .35, plate)
}
/** Rings for a body turned around the normal of a front. Profile [[radius, d], ...] from the wall outwards. */
export function ringsFacing(frame, cx, cy, profile, sides = 24, ry = 1) {
  counts({ sides }, 3, 4096)
  measures({ ry })
  return Array.from({ length: sides }, (_, i) => { const a = tau * i / sides, c = Math.cos(a), s = Math.sin(a); return profile.map(([r, d]) => frame.at(cx + r * c, cy + r * s * ry, d)) })
}
/** Round or oval moulded ring. */
export function ring(mesh, frame, cx, cy, r, { width = .16, depth = .12, d = 0, zone = 'stone', ry = 1, sides = 32 } = {}) {
  measures({ r, width, depth, d, ry })
  const p = [[r + width, d], [r + width, d + depth * .55], [r + width * .75, d + depth * .7], [r + width * .5, d + depth], [r + width * .2, d + depth * .85], [r, d + depth * .5], [r, d]]
  mesh.loft(ringsFacing(frame, cx, cy, p, sides, ry), zone, { wrap: true, crease: 50 })
}

/** Fan-shaped shell filling a half round. */
export function shell(mesh, frame, cx, y, r, { ribs = 9, depth = .16, d = 0, zone = 'stone', ry = 1, detail = 'full' } = {}) {
  counts({ ribs }, 1, 256)
  measures({ r, depth, d, ry })
  const n = ribs * (detail === 'low' ? 2 : 6), rows = detail === 'low' ? 3 : 7, rings = []
  for (let i = 0; i <= n; i++) {
    const a = Math.PI * i / n, lobe = Math.abs(Math.sin(a * ribs)), row = []
    for (let j = 0; j <= rows; j++) {
      const t = 1 - j / rows, q = t * r * (1 - .07 * (1 - lobe) * t)
      row.push(frame.at(cx + q * Math.cos(a), y + q * Math.sin(a) * ry, d + depth * (.25 + .5 * (1 - t) ** 2 + .45 * lobe * t * (1.15 - t))))
    }
    rings.push(row)
  }
  mesh.loft(rings, zone, { crease: 55 })
  mesh.loft(rings.map((row, i) => [frame.at(cx + r * Math.cos(Math.PI * i / n), y + r * Math.sin(Math.PI * i / n) * ry, d), row[0]]), zone, { crease: 40 })
  mesh.loft(ringsFacing(frame, cx, y + r * .1, [[r * .17, d], [r * .17, d + depth * .8], [0, d + depth * 1.15]], 12), zone, { wrap: true, crease: 60 })
}

/** Triangular or round pediment over a front, base line at y. */
export function pediment(mesh, frame, cx, y, w, h, { depth = .3, type = 'triangle', bar = .16, zone = 'stone', field = zone, back = 0, open = 0 } = {}) {
  measures({ w, h }, .000001, 100000)
  measures({ depth, bar, back, open })
  const a = cx - w / 2, b = cx + w / 2, r = (w * w / 4 + h * h) / (2 * h), cy = y + h - r, t = Math.atan2(y - cy, w / 2)
  const top = type === 'triangle' ? [[b, y + bar], [cx, y + h], [a, y + bar]] : arc(cx, cy, r, t, Math.PI - t, 24)
  ledge(mesh, frame, a, b, y, profiles.cornice(depth, bar), zone, back)
  const k = 1 - 1.6 * bar / w, inner = top.map(([s, q]) => [cx + (s - cx) * k, Math.max(y + bar * .9, y + (q - y) * (1 - bar * .8 / h))])
  mesh.slab(frame, type === 'triangle' ? inner : [[inner[0][0], y + bar * .5], ...inner, [inner.at(-1)[0], y + bar * .5]], back, back + depth * .25, field)
  const p = [[-bar * .12, back], [-bar * .12, back + depth], [0, back + depth], [bar * .45, back + depth * .9], [bar * .5, back + depth * .6], [bar, back + depth * .45], [bar, back]]
  // an open pediment ends exactly at its gap, also where no corner of the outline lies there
  const at = s => { const i = top.findIndex(([q], k) => k && (q - s) * (top[k - 1][0] - s) <= 0), [p0, y0] = top[i - 1], [p1, y1] = top[i]; return [s, y0 + (y1 - y0) * (s - p0) / (p1 - p0 || 1)] }
  const halves = open ? [[...top.filter(q => q[0] > cx + open / 2 + 1e-6), at(cx + open / 2)], [at(cx - open / 2), ...top.filter(q => q[0] < cx - open / 2 - 1e-6)]] : [top]
  for (const q of halves) if (q.length > 1) mesh.strip(frame, q, p, zone, { crease: 40 })
}

/** Column with base and capital. order: tuscan, ionic or corinthian (simplified leaves). */
export function column(mesh, p, { height = 3, radius = .2, zone = 'stone', order = 'tuscan', sides = 20, half = false, turn = 0 } = {}) {
  counts({ sides }, 3, 1024)
  measures({ height, radius, turn })
  const r = radius, cap = order === 'corinthian' ? 2 * r : order === 'ionic' ? .9 * r : .8 * r, base = .9 * r, shaft = height - cap - base
  const rows = [[1.35, 0], [1.35, base * .3], [1.4, base * .36], [1.4, base * .55], [1.18, base * .62], [1.14, base * .74], [1.25, base * .8], [1.22, base * .95], [1.03, base]]
  for (let i = 1; i <= 8; i++) { const t = i / 8; rows.push([1 - .16 * t ** 1.8, base + shaft * t]) }
  const y = base + shaft
  if (order === 'corinthian') rows.push([.95, y + cap * .04], [.86, y + cap * .06], [1.02, y + cap * .3], [.92, y + cap * .33], [1.14, y + cap * .62], [1, y + cap * .66], [1.32, y + cap * .86])
  else rows.push([.95, y + cap * .1], [.86, y + cap * .14], [.88, y + cap * .4], [1.15, y + cap * .66])
  const arcs = half ? { from: -Math.PI / 2, to: Math.PI / 2, turn } : { turn }
  mesh.lathe([p.x, p.y, p.z], rows.map(([a, h]) => [a * r, h]), zone, { sides: half ? sides >> 1 : sides, ...arcs })
  const w = 1.3 * r * Math.SQRT2
  mesh.lathe([p.x, p.y, p.z], [[0, height - cap * .16], [w, height - cap * .16], [w, height], [0, height]], zone, { sides: 4, turn: turn + Math.PI / 4 })
  mesh.lathe([p.x, p.y, p.z], [[0, 0], [1.45 * r * Math.SQRT2, 0], [1.45 * r * Math.SQRT2, base * .28], [0, base * .28]], zone, { sides: 4, turn: turn + Math.PI / 4 })
  if (order !== 'tuscan') {
    const f = new Frame([p.x, p.z], [p.x + Math.cos(turn), p.z - Math.sin(turn)], p.y), e = r * .42
    for (const side of [-1, 1]) volute(mesh, f, { cx: side * r * 1.02, cy: height - cap * .16 - e * .8, r: e, dir: side, start: Math.PI / 2, turns: 1.1, depth: r * .22, d: r * (order === 'corinthian' ? .82 : .7), zone })
  }
}

/** Strapwork cartouche: curled plate, oval moulding and a field left blank for the owner's emblem. */
export function cartouche(mesh, frame, cx, cy, w, h, { depth = .18, d = 0, zone = 'stone', field = zone, crest = true, oval = .62 } = {}) {
  measures({ w, h, depth, d, oval })
  const a = w / 2, b = h / 2, plate = []
  for (const [sx, sy] of [[1, -1], [1, 1], [-1, 1], [-1, -1]]) {
    const q = [[.42, .82], [.62, 1], [.82, .96], [.8, .78], [1, .62], [.92, .42]].map(([x, y]) => [cx + sx * x * a, cy + sy * y * b])
    plate.push(...(sx * sy > 0 ? q.reverse() : q))
  }
  mesh.slab(frame, plate, d, d + depth * .45, zone)
  mesh.loft(ringsFacing(frame, cx, cy, [[a * oval, d + depth * .3], [a * oval, d + depth * .55], [a * oval * .6, d + depth * .8], [0, d + depth * .9]], 28, b / a), field, { wrap: true, crease: 50 })
  ring(mesh, frame, cx, cy, a * oval, { width: a * .13, depth: depth, d, zone, ry: b / a })
  for (const [sx, sy] of [[1, -1], [1, 1], [-1, 1], [-1, -1]])
    volute(mesh, frame, { cx: cx + sx * a * .78, cy: cy + sy * b * .8, r: Math.min(a, b) * .24, dir: -sx * sy, start: sy > 0 ? -Math.PI / 2 : Math.PI / 2, depth: depth * .7, d: d + depth * .3, turns: 1.1, zone })
  if (crest) {
    shell(mesh, frame, cx, cy + b * .88, a * .3, { depth: depth * .9, d: d + depth * .2, zone, ribs: 7 })
    mesh.loft(ringsFacing(frame, cx, cy - b * .92, [[a * .14, d], [a * .14, d + depth * .8], [0, d + depth * 1.1]], 10), zone, { wrap: true, crease: 60 })
  }
}

/** Medallion with a plain head. A stand-in with the right size and shadow, meant to be replaced. */
export function headMedallion(mesh, frame, cx, cy, r, { depth = .2, d = 0, zone = 'stone' } = {}) {
  measures({ r, d, depth })
  ring(mesh, frame, cx, cy, r * .82, { width: r * .18, depth: depth * .6, d, zone })
  mesh.slab(frame, arc(cx, cy, r * .84, 0, tau, 24).slice(0, -1), d, d + depth * .12, zone)
  mesh.loft(ringsFacing(frame, cx, cy + r * .12, [[.34, 0], [.36, .5], [.28, .95], [.12, 1.25], [0, 1.3]].map(([q, t]) => [q * r, d + t * depth]), 14, 1.32), zone, { wrap: true, crease: 70 })
  mesh.loft(ringsFacing(frame, cx, cy - r * .62, [[.52, 0], [.5, .4], [.3, .75], [0, .85]].map(([q, t]) => [q * r, d + t * depth]), 14, .42), zone, { wrap: true, crease: 70 })
}

/**
 * Gable in the northern Renaissance manner. `half` is the right half of the outline from the foot to the crown, measured from the axis:
 * points [x, y]. The left half is mirrored. The coping follows the outline, volutes and finials are placed by the caller's measurements.
 */
export function scrolledGable(mesh, frame, { s, half, wall = 'brick', zone = 'stone', thickness = .5, coping = .22, reach = .1, holes = [], reveal = .2, revealZone = zone, breaks = [] } = {}) {
  measures({ s, thickness, coping, reach, reveal })
  if (!Array.isArray(half)) throw new TypeError('Give the half outline of the gable.')
  const right = half.map(([x, y]) => [s + x, y]), left = [...half].reverse().filter(([x]) => x > 1e-6).map(([x, y]) => [s - x, y])
  const outline = [...right, ...left]
  mesh.face(frame, outline, wall, { holes, reveal, revealZone })
  mesh.polygon([...outline].reverse().map(([a, y]) => frame.at(a, y, -thickness)), wall)
  mesh.loft([...outline].map(([a, y]) => [frame.at(a, y, -thickness), frame.at(a, y, 0)]), zone, { crease: 40 })
  const p = [[-coping * .12, -thickness], [-coping * .12, reach], [coping * .2, reach * 1.25], [coping * .5, reach], [coping * .55, reach * .6], [coping * .9, reach * .5], [coping, 0]]
  // Split at the breaks, so that cornices can pass through.
  const parts = [[]]
  for (const q of right) { parts.at(-1).push(q); if (breaks.some(y => Math.abs(q[1] - y) < 1e-6)) parts.push([q]) }
  for (const part of parts) if (part.length > 1) {
    mesh.strip(frame, part, p, zone, { crease: 40 })
    mesh.strip(frame, part.map(([a, y]) => [2 * s - a, y]).reverse(), p, zone, { crease: 40 })
  }
}

/**
 * Window: sash, glazing bars, glass and curtains behind an opening outline.
 * `uprights` adds thin vertical glazing bars to each light.
 * `cols` and `rows` are the number of lights or arrays of relative positions; stone mullions separate them.
 */
export function windowLights(mesh, frame, o, { d = -.16, cols = 1, rows = [], mullion = .16, transom = .14, stone = 'stone', sash = 'sash', glass = 'glass', room = 'room', curtain = 'curtain', bars = 1, uprights = 0, stoneDepth = .14, frameWidth = .055, detail = 'full', rooms = mesh.rooms } = {}) {
  if (!Array.isArray(cols)) counts({ cols })
  if (!Array.isArray(rows)) { counts({ rows }); rows = Array.from({ length: rows - 1 }, (_, i) => (i + 1) / rows) }
  measures({ bars: Number(bars), uprights: Number(uprights) }, 0, 256)
  measures({ d, mullion, transom, stoneDepth, frameWidth })
  const a = o.s - o.w / 2, top = o.y + o.h, outline = openingOutline(o)
  glazedFace(mesh, frame, o, outline, glass, d - .03, rooms)
  if (!rooms) {
    mesh.face(frame, outline, room, { d: d - .5 })
    mesh.loft([...outline, outline[0]].map(([s, y]) => [frame.at(s, y, d - .03), frame.at(s, y, d - .5)]), room)
  }
  if (!rooms && curtain && detail !== 'low') {
    const c = o.w * .3, h = o.head === 'round' ? o.h - o.w * .5 : o.h
    for (const side of [0, 1]) {
      const n = 10, rows2 = []
      for (let i = 0; i <= n; i++) { const t = i / n; rows2.push([0, 1].map(k => frame.at(side ? o.s + o.w / 2 - c * (1 - t) : a + c * t, o.y + .05 + k * (h - .1), d - .16 + .035 * Math.sin(t * 19)))) }
      mesh.loft(rows2, curtain, { crease: 60 })
    }
  }
  const arch = s => { // height of the opening above s
    if ((o.head ?? 'flat') === 'flat') return top
    const c = outline.slice(2)
    for (let i = 1; i < c.length; i++) if ((c[i - 1][0] - s) * (c[i][0] - s) <= 0 && c[i - 1][0] !== c[i][0]) return lerp(c[i - 1][1], c[i][1], (s - c[i - 1][0]) / (c[i][0] - c[i - 1][0]))
    return c[0][1]
  }
  const xs = typeof cols === 'number' ? Array.from({ length: cols - 1 }, (_, i) => a + o.w * (i + 1) / cols) : cols.map(t => a + o.w * t)
  const ys = rows.map(t => o.y + o.h * t)
  for (const x of xs) mesh.box(frame, x - mullion / 2, x + mullion / 2, o.y, arch(x) + .02, d - .04, d + stoneDepth, stone)
  for (const y of ys) mesh.box(frame, a, a + o.w, y - transom / 2, y + transom / 2, d - .04, d + stoneDepth * .9, stone)
  const X = [a, ...xs, a + o.w], Y = [o.y, ...ys, top]
  for (let i = 0; i + 1 < X.length; i++) for (let j = 0; j + 1 < Y.length; j++) {
    const s0 = X[i] + (i ? mullion / 2 : 0), s1 = X[i + 1] - (i + 2 < X.length ? mullion / 2 : 0), y0 = Y[j] + (j ? transom / 2 : 0), last = j + 2 === Y.length
    const w = frameWidth, y1 = Y[j + 1] - (last ? 0 : transom / 2)
    let edge = [[s0, y0], [s1, y0], [s1, y1], [s0, y1]]
    if (last && (o.head ?? 'flat') !== 'flat') {
      const curve = outline.slice(2).filter(([s]) => s > s0 + 1e-4 && s < s1 - 1e-4)
      edge = [[s0, y0], [s1, y0], [s1, arch(s1)], ...curve, [s0, arch(s0)]]
    }
    if (edge.length > 4 && edge[2][1] - y0 < 2 * w) continue
    const p = [[0, d - .03], [0, d + .03], [w, d + .03], [w, d - .03]]
    mesh.strip(frame, edge, p, sash, { closed: true, crease: 30 })
    if (detail !== 'low') for (let k = 1; k <= uprights; k++) { const x = lerp(s0, s1, k / (uprights + 1)); mesh.box(frame, x - .022, x + .022, y0 + w, Math.max(y0 + w, (last ? arch(x) : y1) - w), d - .03, d + .025, sash) }
    if (bars && detail !== 'low') {
      const n = Math.max(1, Math.round((y1 - y0) / .75)) * bars
      for (let k = 1; k < n; k++) { const y = lerp(y0, y1, k / n); if (y < Math.min(arch(s0 + .02), arch(s1 - .02)) - .05) mesh.box(frame, s0 + w, s1 - w, y - .014, y + .014, d - .03, d + .015, sash) }
    }
  }
}

/** Slated or tiled dormer with a pointed hood. Sits with its front on (s, y, d) of a frame. */
export function hoodedDormer(mesh, frame, s, y, { width = .95, height = 1.1, depth = 1.6, roof = .95, wall = 'wood', slate = 'slate', spikeHeight = 1.3 } = {}) {
  measures({ width, height, depth, roof, spikeHeight })
  const w = width / 2, e = w + .22
  mesh.face(frame, [[s - w, y], [s + w, y], [s + w, y + height], [s - w, y + height]], wall, { holes: [openingOutline({ s, y: y + .1, w: width - .3, h: height - .22 })], reveal: .08 })
  windowLights(mesh, frame, { s, y: y + .1, w: width - .3, h: height - .22 }, { d: -.08, bars: 0, curtain: null })
  for (const k of [-1, 1]) {
    const p = [frame.at(s + k * w, y, 0), frame.at(s + k * w, y + height, 0), frame.at(s + k * w, y + height, -depth), frame.at(s + k * w, y, -depth)]
    mesh.polygon(k > 0 ? p.reverse() : p, slate)
  }
  mesh.box(frame, s - w - .06, s + w + .06, y - .08, y, -.05, .1, wall)
  // Pyramid hood with flared eaves, its point over the middle of a square plan
  const eave = y + height, apex = frame.at(s, eave + roof, -w), rings = [[1, -.06], [.72, .13], [.44, .4], [.2, .72]]
  const level = rings.map(([k, t]) => [[-1, 1], [1, 1], [1, -1], [-1, -1]].map(([a, b]) => frame.at(s + a * e * k, eave + Math.max(-.06, t * roof), -w + b * e * k)))
  for (let i = 0; i < level.length; i++) for (let j = 0; j < 4; j++) {
    const q = (j + 1) % 4, A = level[i][j], B = level[i][q]
    mesh.polygon(i + 1 < level.length ? [A, B, level[i + 1][q], level[i + 1][j]] : [A, B, apex], slate)
  }
  mesh.polygon([...level[0]].reverse(), wall)
  if (spikeHeight) spike(mesh, apex, { height: spikeHeight, radius: .06, vane: false })
}

/** Brick chimney with offsets and a stone cap. */
export function chimney(mesh, p, { width = .9, depth = .7, height = 3, turn = 0, zone = 'brick', cap = 'stone', panels = true } = {}) {
  measures({ width, depth, height, turn })
  const c = Math.cos(turn), s = Math.sin(turn), at = (x, y, z) => new Vector3(p.x + x * c + z * s, p.y + y, p.z - x * s + z * c)
  const box = (w, d, y0, y1, zn) => {
    const line = [[-w / 2, d / 2], [w / 2, d / 2], [w / 2, -d / 2], [-w / 2, -d / 2]].map(([x, z]) => { const q = at(x, 0, z); return [q.x, q.z] })
    mesh.run(line, [[0, y0], [0, y1]], zn, { closed: true, y: p.y })
    mesh.polygon([[-w / 2, d / 2], [w / 2, d / 2], [w / 2, -d / 2], [-w / 2, -d / 2]].map(([x, z]) => at(x, y1, z)), zn)
    mesh.polygon([[-w / 2, -d / 2], [w / 2, -d / 2], [w / 2, d / 2], [-w / 2, d / 2]].map(([x, z]) => at(x, y0, z)), zn)
  }
  // Shaft, corbelled ring, head with sunk panels between corner strips, second ring and cap
  const top = height - .5, neck = Math.max(.3, top - Math.max(.7, width * .55)), strip = .13
  box(width, depth, 0, neck, zone); box(width + .1, depth + .1, neck - .2, neck - .1, zone); box(width + .2, depth + .2, neck - .1, neck + .04, zone)
  box(width - (panels ? .08 : 0), depth - (panels ? .08 : 0), neck, top, zone)
  if (panels) {
    const n = Math.max(1, Math.round(width / .6)), post = (x, z, w, d) => { const q = at(x, 0, z), line = [[-w / 2, d / 2], [w / 2, d / 2], [w / 2, -d / 2], [-w / 2, -d / 2]].map(([a, b]) => [q.x + a * c + b * s, q.z - a * s + b * c]); mesh.run(line, [[0, neck], [0, top]], zone, { closed: true, y: p.y }) }
    for (let i = 0; i <= n; i++) for (const k of [-1, 1]) post((width - strip) * (i / n - .5), k * (depth - strip) / 2, strip, strip)
  }
  box(width + .1, depth + .1, top - .02, top + .14, zone); box(width + .2, depth + .2, top + .14, top + .32, zone); box(width + .28, depth + .28, top + .32, height, cap)
}
