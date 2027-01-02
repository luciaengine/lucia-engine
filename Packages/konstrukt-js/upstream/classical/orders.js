import { measures } from '../limits.js'
// Orders carved as volumes. A capital stands on y = 0 with its axis at the origin.
import { CatmullRomCurve3, Matrix4, Vector3 } from 'three'
import { Frame } from '../facade/index.js'
import { atticBase, shaft, vaseProfile } from './moulding.js'
import { Clay } from './sculpt.js'

const DEG = Math.PI / 180
// all sides of a capital are alike: an eighth is modelled, from the middle of a face to its corner
const eighth = (x, y, z) => { x = Math.abs(x); z = Math.abs(z); return x > z ? [z, y, x] : [x, y, z] }
const polar = (a, r, y) => [Math.sin(a) * r, y, Math.cos(a) * r]

// Acanthus leaf that grows up a bell and curls over at the tip: a thin blade with a lobed edge, folds that run
// from the midrib to the lobes, and a grooved midrib. `course` lists [distance from the axis, height], w is half the width.
function leaf(c, a, course, w, { lobes = 4, thick = 0.13, k = 0.1, taper = 0.32 } = {}) {
  const p = new CatmullRomCurve3(course.map(([r, y]) => new Vector3(r, y, 0))).getPoints(14), n = p.length - 1, S = Math.sin(a), C = Math.cos(a), R = Math.max(...course.map(q => q[0]))
  const mid = [(course[0][0] + R) / 2, (course[0][1] + Math.max(...course.map(q => q[1]))) / 2], reach = Math.max(...p.map(q => Math.hypot(q.x - mid[0], q.y - mid[1]))) + w
  return c.solid((x, y, z) => {
    const u = Math.abs(C * x - S * z) / w, q = S * x + C * z
    let best = Infinity, t = 0, off = 0
    for (let i = 0; i < n; i++) {
      const g = p[i], dx = p[i + 1].x - g.x, dy = p[i + 1].y - g.y, l = dx * dx + dy * dy, X = q - g.x, Y = y - g.y, e = Math.max(0, Math.min(1, (X * dx + Y * dy) / l))
      const d = Math.hypot(X - dx * e, Y - dy * e); if (d < best) { best = d; t = (i + e) / n; off = d * (X * dy - Y * dx > 0 ? 1 : -1) }
    }
    const lobe = Math.abs(Math.sin(Math.PI * lobes * (t - 0.12 * u))) ** 0.55, edge = (0.62 + 0.5 * Math.sin(Math.PI * Math.min(1, 0.15 + t * 0.95)) - taper * t) * (0.7 + 0.32 * lobe)
    const fold = 0.075 * Math.cos(2 * Math.PI * lobes * (t - 0.3 * u) + Math.PI) * Math.min(1, u * 3), rib = 0.13 * Math.exp(-((u - 0.13) ** 2) / 0.006) - 0.05 * Math.exp(-(u * u) / 0.004)
    const side = u - edge, face = Math.abs(off / w + 0.34 * u * u - fold - rib) - thick * (1 - 0.4 * u), h = Math.max(0, 0.12 - Math.abs(face - side)) / 0.12
    return (Math.max(face, side) + h * h * 0.03) * w * 0.62
  }, polar(a, mid[0], mid[1]), reach, { k: w * k })
}

// The lays of the two whorls in units of neck radius and capital height.
// The fragment cutter also follows these courses, including the longer corner leaf.
export const leafCourses = [
  [[1.0, 0], [1.05, 0.14], [1.1, 0.25], [1.22, 0.335], [1.42, 0.36], [1.47, 0.315]],
  [[1.0, 0.1], [1.08, 0.3], [1.14, 0.46], [1.3, 0.575], [1.55, 0.6], [1.6, 0.545]],
  [[1.0, 0.1], [1.08, 0.3], [1.16, 0.46], [1.34, 0.575], [1.6, 0.6], [1.66, 0.545]]
]
export const bellRadius = t => 0.98 + 0.3 * Math.max(0, t - 0.25) ** 1.6

function corinthian({ r, h, width, step, error }) {
  const c = new Clay({ fold: eighth }), Y = v => v * h, half = width / 2, g = half * 1.27, bell = y => r * bellRadius(y / h)
  c.solid((x, y, z) => (Math.hypot(x, z) - bell(y)) * 0.92, [0, Y(0.45), 0], h, { k: 0 })
  const L = (a, course, w, o) => leaf(c, a * DEG, course.map(([p, y]) => [r * p, Y(y)]), r * w, o)
  L(22.5, leafCourses[0], 0.42, { lobes: 4, thick: 0.13 })
  L(0, leafCourses[1], 0.43, { lobes: 5, thick: 0.12 })
  L(45, leafCourses[2], 0.43, { lobes: 5, thick: 0.12 })
  const roll = (cx, cy, q, turns, from, n = 18) => Array.from({ length: n }, (_, i) => { const t = i / (n - 1), a = from - t * turns, d = q * (1 - 0.8 * t); return [cx + Math.cos(a) * d, cy + Math.sin(a) * d] })
  // corner volutes in the diagonal plane, smaller helices towards the middle of the face
  const q = r * 0.3, R = roll(g - q * 1.1, Y(0.79) - q * 0.2, q, 8.6, 2.3), stem = [[r * 1.12, Y(0.5)], [r * 1.3, Y(0.68)]]
  c.limb([...stem, ...R].map(([p, y]) => polar(45 * DEG, p, y)), [r * 0.09, r * 0.1, ...R.map((_, i) => r * (0.1 - 0.0035 * i))], { k: r * 0.04 })
  c.ball(polar(45 * DEG, g - q * 1.1, Y(0.79) - q * 0.2), [q * 0.5, q * 0.8, q * 0.5], { k: r * 0.02 })
  const s = r * 0.17, H = roll(0, 0, s, 8, 0.6).map(([a, b]) => [r * 0.3 - a, Y(0.76) + b, r * (1.32 + 0.1)]); c.limb([[r * 0.62, Y(0.5), r * 1.0], [r * 0.52, Y(0.66), r * 1.22], ...H], [r * 0.06, r * 0.07, ...H.map(() => r * 0.05)], { k: r * 0.03 })
  c.limb([[r * 0.62, Y(0.42), r * 0.98], [r * 0.6, Y(0.56), r * 1.04]], [r * 0.07, r * 0.1], { k: r * 0.04 })
  for (const a of [0, 72, 144, 216, 288]) c.ball([Math.sin(a * DEG) * r * 0.15, Y(0.93) + Math.cos(a * DEG) * r * 0.15, half * 0.95], [r * 0.11, r * 0.11, r * 0.08], { k: r * 0.02 })
  c.ball([0, Y(0.93), half * 0.99], r * 0.07, { k: r * 0.01 })
  return c.mesh([0, 0, 0], [half * 1.12, h, half * 1.12], step, { cavity: r * 0.24, mirror: [0, 2], error })
}
// four corner volutes after Scamozzi, a band of eggs and a lily on every side
function ionic({ r, h, width, step, error }) {
  const c = new Clay({ fold: eighth }), Y = v => v * h, half = width / 2, n = 60
  c.solid((x, y, z) => { const R = Math.hypot(x, z), t = (y - Y(0.42)) / Y(0.16), e = Math.abs(((Math.atan2(x, z) / (30 * DEG) + 0.5) % 1 + 1) % 1 - 0.5) * 2; return (Math.hypot((R - r * 0.98) / (r * 0.34), t) - 1 + 0.4 * Math.max(0, e - 0.62) * Math.min(1, Math.max(0, R / r - 0.6))) * r * 0.2 }, [0, Y(0.42), 0], r * 1.5, { k: 0 })
  c.solid((x, y, z) => Math.max(Math.hypot(x, z) - r * 1.12, Math.abs(y - Y(0.68)) - Y(0.16)) * 0.9, [0, Y(0.68), 0], r * 1.4, { k: 0 })
  // volute: a band that winds towards an eye in a plane swung out to the corner
  const u = [0.93, 0.37], q = Y(0.3), ox = half * 0.66, oy = Y(0.5), oz = half * 0.86 + 0.12 * r, at = (a, b, d = 0) => [ox + u[0] * a - u[1] * d, oy + b, oz + u[1] * a + u[0] * d - 0.12 * r]
  const S = Array.from({ length: n }, (_, i) => { const t = i / (n - 1), a = Math.PI * 0.62 - t * Math.PI * 4.6, d = q * (1 - 0.8 * t ** 0.8); return at(Math.cos(a) * d, Math.sin(a) * d) })
  c.limb([[0, Y(0.74), r * 1.16], [half * 0.3, Y(0.76), r * 1.22], ...S], [r * 0.075, r * 0.08, ...S.map((_, i) => r * (0.085 - 0.036 * i / n))], { k: r * 0.025 })
  c.solid((x, y, z) => { const X = x - ox, Z = z - oz + 0.12 * r, a = u[0] * X + u[1] * Z, d = -u[1] * X + u[0] * Z; return Math.max(Math.hypot(a, y - oy) - q * 0.94, Math.abs(d + r * 0.16) - r * 0.15) * 0.9 }, [ox, oy, oz - 0.2 * r], q * 1.5, { k: r * 0.03 })
  c.ball(at(0, 0, r * 0.02), r * 0.1, { k: r * 0.02 })
  // lily above the channel
  for (const [x, y, w] of [[0, 1.02, 0.09], [0.16, 0.93, 0.07], [0.24, 0.8, 0.06]]) c.limb([[0, Y(0.66), r * 1.24], [r * x * 0.8, Y((0.66 + y) / 2), r * 1.32], [r * x * 1.3, Y(y), r * 1.38]], [r * 0.05, r * w, r * w * 0.5], { k: r * 0.03 })
  return c.mesh([0, Y(0.2), 0], [half * 1.3, h, half * 1.3], step, { cavity: r * 0.24, mirror: [0, 2], error })
}
const kinds = {
  corinthian: { build: corinthian, h: 2.3, width: 3.1, abacus: [[.95, .87, .93], [1, .925, 1]] },
  ionic: { build: ionic, h: 1.5, width: 2.9, abacus: [[.94, .82, .9], [1, .895, 1]] }
}
const finest = { full: [80, .004], low: [54, .009] }, made = new Map()
/**
 * Carved capital for a neck of `radius`: { position, normal, shade, index } with one value of shade per vertex for the hollows.
 * `detail` is full or low. The same call returns the same object, so do not change it. The first one takes about a second.
 */
export function capital(order, { radius = .2, height, width, detail = 'full' } = {}) {
  measures({ radius })
  if (height !== undefined) measures({ height })
  if (width !== undefined) measures({ width })
  const kind = Object.hasOwn(kinds, order) && kinds[order], fine = Object.hasOwn(finest, detail) && finest[detail]
  if (!kind) throw new RangeError('Choose corinthian or ionic.')
  if (!fine) throw new RangeError('Choose full or low detail.')
  const r = radius, h = height ?? r * kind.h, w = width ?? r * kind.width
  if (!(r > 0 && h > r * .8 && w > r * 2)) throw new RangeError('The capital is too small for its neck.')
  const key = [order, r, h, w, detail].join()
  if (!made.has(key)) made.set(key, kind.build({ r, h, width: w, step: h / fine[0], error: h * fine[1] }))
  return made.get(key)
}

/** Plan of an abacus with hollow sides and cut corners. */
export function abacus(a, hollow = .12, cut = .16, n = 10) {
  const c = a * (1 - cut * .5), out = []
  for (let k = 0; k < 4; k++) for (let i = 0; i <= n; i++) { const t = i / n * 2 - 1, x = t * c, z = a - a * hollow * (1 - t * t), q = k * Math.PI / 2; out.push([x * Math.cos(q) + z * Math.sin(q), -x * Math.sin(q) + z * Math.cos(q)]) }
  return out
}
function prism(mesh, plan, y0, y1, zone) {
  const at = y => plan.map(([x, z]) => new Vector3(x, y, z)), low = at(y0), high = at(y1)
  mesh.loft(plan.map((_, i) => [low[i], high[i]]), zone, { wrap: true }); mesh.polygon(high, zone); mesh.polygon(low.reverse(), zone)
}

/** Adds a carved surface to a mesh, with its shade as vertex colours. UVs are metres on the plane that each triangle faces most. */
export function addSurface(mesh, { position, normal, shade, index }, zone = 'stone') {
  const P = position.map(p => new Vector3(...p)), N = normal.map(p => new Vector3(...p))
  for (let i = 0; i < index.length; i += 3) {
    const f = [index[i], index[i + 1], index[i + 2]], m = [0, 1, 2].map(a => Math.abs(f.reduce((s, q) => s + normal[q][a], 0))), [a, b] = m[2] >= m[0] && m[2] >= m[1] ? [0, 1] : m[0] >= m[1] ? [2, 1] : [0, 2]
    mesh.tri(zone, f.map(q => P[q]), f.map(q => N[q]), f.map(q => [position[q][a], position[q][b]]), f.map(q => [shade[q], shade[q], shade[q]]))
  }
  return mesh
}

/** Column with plinth, attic base, a shaft with entasis and a carved capital. `height` includes them all, `turn` is in radians. Equal columns are instanced. */
export function carvedColumn(mesh, position, { height = 4, radius = height / 20, order = 'corinthian', taper = .85, zone = 'stone', carving = zone, detail = 'full', turn = 0 } = {}) {
  measures({ height, radius, taper, turn })
  const r = radius, neck = r * taper, kind = Object.hasOwn(kinds, order) && kinds[order]
  if (!kind) throw new RangeError('Choose corinthian or ionic.')
  const plinth = r * .42, base = r * .73, cap = neck * kind.h, half = neck * kind.width / 2, long = height - plinth - base - cap, w = r * 1.42, sides = detail === 'low' ? 16 : 40
  if (!(r > 0 && long > r * 4)) throw new RangeError('The column is too short for its radius.')
  mesh.repeat(['column', order, height, r, taper, zone, carving, detail].join(), m => {
    const f = new Frame([0, 0], [1, 0])
    m.box(f, -w, w, 0, plinth, -w, w, zone)
    m.lathe([0, plinth, 0], atticBase(r, base), zone, { sides, turn: Math.PI }); m.lathe([0, plinth + base, 0], shaft(r, long, { taper }), zone, { sides, turn: Math.PI }) // the seam of the UVs lies at the back
    const y = height - cap, up = capital(order, { radius: neck, detail })
    if (order === 'ionic') m.lathe([0, y, 0], [[neck, 0], [neck, cap * .3]], carving, { sides })
    addSurface(m, { ...up, position: up.position.map(([a, b, c]) => [a, b + y, c]) }, carving)
    for (const [k, y0, y1] of kind.abacus) prism(m, abacus(half * k), y + cap * y0, y + cap * y1, carving)
  }, new Matrix4().makeRotationY(turn).setPosition(position.x, position.y, position.z))
}

/** Vase baluster between a square foot and a square head, instanced at a matrix. */
export function vaseBaluster(mesh, matrix, { height = .55, width = .2, zone = 'stone', detail = 'full' } = {}) {
  const h = height, R = width / 2, rows = vaseProfile(h, width)
  mesh.repeat(['vase', h, width, zone, detail].join(), m => {
    const f = new Frame([0, 0], [1, 0])
    m.box(f, -R, R, 0, h * .09, -R, R, zone); m.lathe([0, 0, 0], rows, zone, { sides: detail === 'low' ? 8 : 24 }); m.box(f, -R * .92, R * .92, h * .905, h, -R * .92, R * .92, zone)
  }, matrix)
}
/**
 * Balustrade of vase balusters between s0 and s1. `rise` is the height it gains on the way: plinth and rail climb, the balusters stay upright on
 * wedges of the plinth. `y` is the foot at s0.
 */
export function vaseBalustrade(mesh, frame, s0, s1, y, { height = .95, depth = .3, width = .2, pitch = width * 1.25, rise = 0, d = 0, zone = 'stone', detail = 'full' } = {}) {
  measures({ height, depth, width, rise, d })
  measures({ pitch }, .001, 100000)
  const L = s1 - s0, g = rise / L, foot = height * .16, rail = height * .17, step = Math.abs(g) * width / 2, n = Math.floor(L / pitch)
  if (!(L > 0 && pitch >= width && n >= 1)) throw new RangeError('The balustrade needs room for at least one baluster.')
  const h = height - foot - rail - 2 * step; if (h < width) throw new RangeError('The balustrade is too steep for its height.')
  const bar = (a, b, w) => mesh.slab(frame, [[s0, y + a], [s1, y + a + rise], [s1, y + b + rise], [s0, y + b]], d - w / 2, d + w / 2, zone, { back: true })
  bar(0, foot, depth); bar(height - rail, height - rail * .6, depth * .9); bar(height - rail * .6, height, depth * 1.12)
  for (let i = 0; i < n; i++) {
    const s = s0 + L * (i + .5) / n, z = y + g * (s - s0) + foot
    if (step) for (const [a, b, up] of [[z, z + step, 1], [z + step + h, z + 2 * step + h, 0]]) { // wedges between the slope and the level blocks
      const l = g * width / 2, w = width / 2, p = up ? [[s - w, a - l], [s + w, a + l], [s + w, b], [s - w, b]] : [[s - w, a], [s + w, a], [s + w, b + l], [s - w, b - l]]
      mesh.slab(frame, p, d - w, d + w, zone, { back: true })
    }
    vaseBaluster(mesh, frame.matrix(s, z + step, d), { height: h, width, zone, detail })
  }
}

/** Row of scrolled modillions under a cornice; `y` is their upper edge. */
export function modillions(mesh, frame, s0, s1, y, { reach = .26, width = .11, height = .11, pitch = .36, d = 0, zone = 'stone' } = {}) {
  measures({ reach, width, height, d })
  measures({ pitch }, .001, 100000)
  const h = height, n = Math.max(1, Math.round((s1 - s0) / pitch)), bend = (cx, cy, r, a, b) => Array.from({ length: 7 }, (_, i) => { const t = a + (b - a) * i / 6; return [cx + r * Math.cos(t), cy + r * Math.sin(t)] })
  if (!(reach > h && width > 0 && h > 0 && s1 > s0)) throw new RangeError('A modillion reaches out further than it is high.')
  const side = [[0, 0], [reach, 0], [reach, -h * .35], ...bend(reach - h * .3, -h * .42, h * .3, 0, -Math.PI * .6), [reach * .55, -h * .52], [reach * .3, -h * .75], ...bend(h * .45, -h * .62, h * .4, -.3, -Math.PI * .7), [0, -h * .95]]
  for (let i = 0; i < n; i++) mesh.repeat(['modillion', reach, width, h, zone].join(), m => {
    // drawn in profile: s runs out of the wall
    m.slab(new Frame([-width / 2, 0], [-width / 2, 1]), side, -width, 0, zone, { back: true })
  }, frame.matrix(s0 + (s1 - s0) * (i + .5) / n, y, d))
}
