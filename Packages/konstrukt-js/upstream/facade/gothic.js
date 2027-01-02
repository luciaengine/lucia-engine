import { counts, measures } from '../limits.js'
import { Matrix4, Vector3 } from 'three'
import { Frame } from './mesh.js'
import { arc, foil, heads, starOutline } from './arches.js'
import { balustrade, dentils, ledge, pier, profiles } from './ornament.js'

const tau = Math.PI * 2
const local = new Frame([0, 0], [1, 0])
const hood = (w, h, d) => [[-w / 2, 0], [-w / 2, h * .24], [-w * .3, h * .45], [-w * .08, h * .62], [0, h * .95], [w * .18, h], [w * .32, h * .9], [w * .38, h * .58], [w / 2, h * .54], [w / 2, 0]].map(([o, q]) => [o, d + q])
const flat = (w, h, d) => [[-w / 2, d], [-w / 2, d + h], [w / 2, d + h], [w / 2, d]]
const head = (o, grow = 0) => {
  if (!heads[o.head]) throw new RangeError('Choose a pointed, ogee or trefoil head.')
  const rise = o.rise ?? o.w * .87, spring = o.y + o.h - rise
  return { spring, points: heads[o.head](o.w / 2 + grow, rise + grow).map(([x, y]) => [o.s + x, spring + y]) }
}

/** Moulding over the head of a pointed, ogee or trefoil opening. `drop` runs it down the jambs, `returns` turns its feet outwards. */
export function hoodMould(mesh, frame, o, { width = .16, depth = .1, gap = 0, drop = 0, returns = 0, d = 0, zone = 'stone' } = {}) {
  measures({ width, depth, gap, drop, returns, d })
  const { points } = head(o, gap + width / 2), a = points[0], b = points.at(-1), feet = returns ? [[[a[0] - returns, a[1] - drop], [a[0], a[1] - drop]], [[b[0], b[1] - drop], [b[0] + returns, b[1] - drop]]] : drop ? [[[a[0], a[1] - drop]], [[b[0], b[1] - drop]]] : [[], []]
  mesh.strip(frame, [...feet[0], ...points, ...feet[1]], hood(width, depth, d), zone, { crease: 40 })
}

/** Slender shaft with a moulded foot and a leaf capital. `twist` is the height of one full turn of a rope moulding. */
export function colonnette(mesh, p, { height = 2, radius = .08, capital = radius * 2.4, base = radius * 1.6, leaves = 8, twist = 0, strands = 4, turn = 0, zone = 'stone', detail = 'full' } = {}) {
  measures({ height, radius, capital, base, twist, turn })
  counts({ leaves, strands }, 1, 256)
  const r = radius, low = detail === 'low', top = height - capital, sides = low ? 8 : 18, at = [p.x, p.y, p.z]
  if (!(top > base)) throw new RangeError('The shaft is too short for its base and capital.')
  const block = (half, y0, y1) => mesh.lathe(at, [[0, y0], [half, y0], [half, y1], [0, y1]].map(([q, y]) => [q * Math.SQRT2, y]), zone, { sides: 4, turn: turn + Math.PI / 4 })
  block(1.5 * r, 0, base * .38)
  mesh.lathe(at, [[1.42, .38], [1.48, .5], [1.4, .62], [1.14, .7], [1.12, .78], [1.26, .84], [1.22, .95], [1, 1]].map(([q, t]) => [q * r, t * base]), zone, { sides, turn })
  // Skin with a radius that depends on angle and height; closed around the axis.
  const skin = (n, ys, radiusAt, crease) => mesh.loft(Array.from({ length: n }, (_, i) => {
    const a = tau * i / n, s = Math.sin(a + turn), c = Math.cos(a + turn)
    return ys.map(y => { const q = radiusAt(a, y); return new Vector3(p.x + q * s, p.y + y, p.z + q * c) })
  }), zone, { wrap: true, crease })
  const steps = (a, b, n) => Array.from({ length: n + 1 }, (_, i) => a + (b - a) * i / n)
  if (twist) {
    const n = low ? 12 : 24, rows = Math.ceil((top - base) / Math.abs(twist) * strands * (low ? 3 : 6))
    counts({ rows }, 1, 4096)
    skin(n, steps(base, top, rows), (a, y) => r * (.8 + .26 * Math.abs(Math.cos((a + y / twist * tau) * strands / 2)) ** .6), 50)
  } else mesh.lathe(at, [[r, base], [r * .995, base + (top - base) * .4], [r * .93, top]], zone, { sides, turn })
  const neck = r * .93, half = 1.5 * neck, y0 = top + capital * .1, y1 = height - capital * .16
  mesh.lathe(at, [[neck, top], [neck * 1.25, top + capital * .03], [neck * 1.28, top + capital * .07], [neck, y0]], zone, { sides, turn })
  const bell = t => neck + (half * .92 - neck) * t ** 1.8
  skin(low ? 8 : leaves * 6, steps(y0, y1, low ? 3 : 10), (a, y) => {
    const t = Math.min(1, Math.max(0, (y - y0) / (y1 - y0)))
    if (low) return bell(t)
    // two tiers of leaves lean out and curl at the tip, the top widens to a square
    const wave = Math.cos(a * leaves), under = t < .52 ? Math.max(0, wave) ** .7 * Math.sin(Math.PI * t / .52 * .93) ** .8 : 0, over = Math.max(0, -wave) ** .7 * Math.sin(Math.PI * t * .92) ** 1.2
    const square = 1 / Math.max(Math.abs(Math.cos(a)), Math.abs(Math.sin(a)))
    return bell(t) * (1 + (square - 1) * .55 * t * t) + neck * (.36 * under + .3 * over)
  }, 55)
  block(half, y1, y1 + capital * .07); block(half * 1.1, y1 + capital * .07, height)
}

/**
 * Row of open lights on colonnettes with a pierced field above. `spring`, `rise` and `top` are measured from y.
 * `foils` sets quatrefoils over the shafts ('between'), over the crowns ('above') or none (null).
 * Returns the outlines of all openings, for glass or for the hole in the wall behind.
 */
export function tracery(mesh, frame, s0, s1, y, { lights = 4, spring = 1.6, rise = .8, top = 3, shaft = .07, head: kind = 'trefoil', foils = 'between', foilRadius, thickness = .2, bar = .05, d = 0, ends = true, zone = 'stone', detail = 'full' } = {}) {
  counts({ lights }, 1, 256)
  measures({ spring, rise, top, shaft, thickness, bar, d })
  const pitch = (s1 - s0) / lights, half = pitch / 2 - shaft * 1.2, f = frame, low = detail === 'low'
  if (!heads[kind]) throw new RangeError('Choose a pointed, ogee or trefoil head.')
  if (!(lights >= 1 && half > shaft)) throw new RangeError('The lights are too narrow for their shafts.')
  if (!(spring + rise < top)) throw new RangeError('The arches reach above the field.')
  const arches = Array.from({ length: lights }, (_, i) => heads[kind](half, rise).map(([x, h]) => [s0 + pitch * (i + .5) + x, y + spring + h]))
  const free = foils === 'above' ? top - spring - rise : top - spring - rise * .5
  const r = foilRadius ?? (foils === 'above' ? Math.min(pitch * .42, free * .42) : Math.min(pitch * .36, free * .36)), cy = y + top - free / 2
  const centres = !foils ? [] : foils === 'above' ? arches.map((_, i) => s0 + pitch * (i + .5)) : arches.slice(1).map((_, i) => s0 + pitch * (i + 1))
  const holes = centres.map(s => foil(s, cy, r, { n: low ? 4 : 8 }))
  mesh.slab(f, [[s0, y + spring], ...arches.flat(), [s1, y + spring], [s1, y + top], [s0, y + top]], d - thickness, d, zone, { holes, back: true })
  if (!low) {
    for (const a of arches) mesh.strip(f, a, hood(bar * 1.4, bar, d), zone, { crease: 40 })
    for (const s of centres) mesh.strip(f, arc(s, cy, r + bar * .6, 0, tau, 28).slice(0, -1), hood(bar, bar, d), zone, { closed: true, crease: 50 })
  }
  for (let i = ends ? 0 : 1; i <= lights - (ends ? 0 : 1); i++) mesh.repeat(['colonnette', spring, shaft, zone, detail].join(), m => colonnette(m, new Vector3(), { height: spring, radius: shaft, zone, detail }), f.matrix(s0 + pitch * i, y, d - thickness / 2))
  return [...arches.map(a => [[a[0][0], y], [a.at(-1)[0], y], ...[...a].reverse()]), ...holes]
}

const motifs = { star: r => starOutline(0, 0, r), quatrefoil: r => foil(0, 0, r), trefoil: r => foil(0, 0, r, { count: 3 }) }
/** Parapet of square panels, each pierced by a star, quatrefoil or trefoil, below a coping. */
export function piercedParapet(mesh, frame, s0, s1, y, { height = .6, depth = .12, pitch = height, motif = 'star', d = 0, coping = .1, zone = 'stone', detail = 'full' } = {}) {
  measures({ height, depth, d, coping })
  measures({ pitch }, .001, 100000)
  if (!motifs[motif]) throw new RangeError('Choose a star, quatrefoil or trefoil.')
  const n = Math.max(1, Math.round((s1 - s0) / pitch)), w = (s1 - s0) / n, h = height - coping, r = Math.min(w, h) * .32
  if (!(h > 0)) throw new RangeError('The coping is higher than the parapet.')
  for (let i = 0; i < n; i++) mesh.repeat(['panel', motif, w.toFixed(4), h, depth, zone, detail].join(), m => {
    m.slab(local, [[-w / 2, -h / 2], [w / 2, -h / 2], [w / 2, h / 2], [-w / 2, h / 2]], -depth / 2, depth / 2, zone, { holes: [motifs[motif](r)], back: true })
    if (detail !== 'low') for (const f of [local.out(depth / 2), new Frame([0, -depth / 2], [-1, -depth / 2])]) {
      const a = w / 2 - .025, b = h / 2 - .025
      m.strip(f, [[-a, -b], [a, -b], [a, b], [-a, b]], flat(.05, .025, 0), zone, { closed: true })
      m.strip(f, arc(0, 0, r * 1.16, 0, tau, 24).slice(0, -1), hood(r * .18, .022, 0), zone, { closed: true, crease: 50 })
    }
  }, frame.matrix(s0 + w * (i + .5), y + h / 2, d))
  mesh.box(frame, s0, s1, y + h, y + height, d - depth * .8, d + depth * .8, zone)
}

/** Balcony on scrolled consoles with a balustrade on three sides. y is its floor. */
export function balcony(mesh, frame, s0, s1, y, { depth = .9, slab = .18, height = .95, consoles = Math.max(2, Math.round((s1 - s0) / 1.2)), console: size = {}, baluster = 'colonnette', pitch = .22, zone = 'stone', detail = 'full' } = {}) {
  measures({ depth, slab, height })
  counts({ consoles }, 0, 256)
  measures({ pitch }, .001, 100000)
  const c = { width: .2, height: .5, ...size }, inset = .14, reach = depth - inset
  mesh.box(frame, s0, s1, y - slab, y, 0, depth, zone)
  ledge(mesh, frame, s0, s1, y - slab, profiles.string(.06, slab), zone, depth)
  if (consoles) dentils(mesh, frame, s0, s1, y - slab - c.height, { ...c, depth: depth * .85, pitch: (s1 - s0) / consoles, console: true, zone })
  const a = s0 + inset, b = s1 - inset, plan = (s, d) => { const p = frame.at(s, 0, d); return [p.x, p.z] }, options = { height, depth: .2, pitch, baluster, zone, detail }
  balustrade(mesh, frame, a + .11, b - .11, y, { ...options, d: reach })
  for (const [p, q] of [[plan(a, 0), plan(a, reach - .11)], [plan(b, reach - .11), plan(b, 0)]]) { const side = new Frame(p, q, frame.y); balustrade(mesh, side, 0, side.length, y, options) }
  for (const s of [a, b]) pier(mesh, frame, s, y, { width: .22, height: height + .04, d: reach, cap: .03, zone })
}

/** Border of small blocks in two staggered rows along a path on a front. */
export function billets(mesh, frame, path, { width = .1, pitch = .12, depth = .035, closed = false, d = 0, zone = 'stone' } = {}) {
  measures({ width, depth, d })
  measures({ pitch }, .001, 100000)
  const key = ['billet', width, pitch, depth, zone].join()
  for (let i = 0; i < path.length - (closed ? 0 : 1); i++) {
    const a = path[i], b = path[(i + 1) % path.length], dx = b[0] - a[0], dy = b[1] - a[1], length = Math.hypot(dx, dy), n = Math.max(1, Math.round(length / pitch)), turn = new Matrix4().makeRotationZ(Math.atan2(dy, dx))
    if (length > 1e-6) for (let k = 0; k < n; k++) for (const row of [-1, 1]) {
      const t = (k + .5 + row * .25) / n, o = row * width / 4
      mesh.repeat(key, m => m.box(local, -pitch * .25, pitch * .25, -width / 4, width / 4, 0, depth, zone), frame.matrix(a[0] + dx * t - dy / length * o, a[1] + dy * t + dx / length * o, d).multiply(turn))
    }
  }
}
