import { counts, measures } from '../limits.js'
// Gothic rooms: four-centred arches with clustered mouldings, fan and rib vaults, open timber roofs.
import { Matrix4, Vector3 } from 'three'
import { Frame } from '../facade/mesh.js'
import { arc } from '../facade/arches.js'
import { openingOutline } from '../facade/ornament.js'
import { bend, labelProfile, leafRings } from './carving.js'
import { sides } from './parts.js'

const V = (x, y, z) => new Vector3(x, y, z), tau = Math.PI * 2, lerp = (a, b, t) => a + (b - a) * t

/** Frame whose middle is at (x, z) and that looks towards (nx, nz). `half` is half its length; s runs from 0 to 2 half. */
export const facing = (x, z, nx, nz, half) => { const l = Math.hypot(nx, nz), u = [nz / l, -nx / l]; return new Frame([x - u[0] * half, z - u[1] * half], [x + u[0] * half, z + u[1] * half]) }
/** Inner faces of a room: every frame looks into it. */
export const inward = plan => sides(plan).map(f => new Frame([f.at(f.length, 0).x, f.at(f.length, 0).z], [f.x, f.z]))

/** Four-centred (Tudor) arch from the left springing over the crown to the right. */
export function tudorArch(half, rise, { haunch = .45, n = 14 } = {}) {
  measures({ half, rise, haunch })
  counts({ n }, 1, 4096)
  const r = Math.min(half * haunch, rise * .9); let a = 0, b = Math.PI / 2
  const f = t => (half - r * (1 - Math.cos(t))) * Math.cos(t) - (rise - r * Math.sin(t)) * Math.sin(t)
  for (let i = 0; i < 40; i++) { const m = (a + b) / 2; if (f(m) > 0) a = m; else b = m }
  const left = Array.from({ length: n + 1 }, (_, i) => { const t = a * i / n; return [-half + r * (1 - Math.cos(t)), r * Math.sin(t)] })
  return [...left, [0, rise], ...left.map(([x, y]) => [-x, y]).reverse()]
}
/** Closed outline of a doorway under any arch curve. */
export const archway = (s, y, spring, curve) => [[s + curve[0][0], y], [s + curve.at(-1)[0], y], ...[...curve].reverse().map(([x, h]) => [s + x, spring + h])]
/** Open path up one jamb, over the arch and down the other. */
export const archPath = (s, y, spring, curve, grow = 0) => { measures({ grow }); const k = 1 + grow / curve.at(-1)[0]; return [[s + curve[0][0] - grow, y], ...curve.map(([x, h]) => [s + x * k, spring + h * k]), [s + curve.at(-1)[0] + grow, y]] }
/** Clustered mouldings round an archway: rolls and hollows given as [grow, radius, d]. Shafts get a base and a capital. */
export function archMoulding(mesh, f, s, y, spring, curve, rolls, { zone = 'stone', caps = true, base = .5 } = {}) {
  measures({ base })
  for (const [grow, r, d] of rolls) {
    mesh.strip(f, archPath(s, y, spring, curve, grow), arc(0, 0, r, 0, Math.PI, 14).map(([a, b]) => [a, d + b]).reverse(), zone, { caps: false, crease: 60 })
    if (caps) for (const k of [-1, 1]) {
      const p = f.at(s + k * (curve.at(-1)[0] + grow), 0, d), round = { sides: 24, crease: 45 }, u = (...a) => bend(...a).map(([q, h]) => [q * r, h * r])
      mesh.lathe([p.x, spring + f.y, p.z], [[r, -3.4 * r], ...u(1.02, -3.1, .22, -80, 80, 5), [r, -2.85 * r], [r * 1.02, -2.2 * r], [r * 1.12, -1.6 * r], [r * 1.36, -1.1 * r], ...u(1.4, -.75, .28, -80, 80, 6), ...u(1.5, -.15, .34, -80, 80, 6), [r * 1.4, .24 * r], [r, .5 * r]], zone, round)
      if (base) {
        mesh.lathe([p.x, y + f.y, p.z], [[r * 1.95, 0], [r * 1.95, base * .42], [r * 1.7, base * .5], [r * 1.7, base * .68]], zone, { sides: 8, turn: Math.PI / 8, crease: 20 })
        mesh.lathe([p.x, y + f.y, p.z], [[r * 1.7, base * .68], ...bend(1.55, 0, .3, -70, 80, 6).map(([q, h]) => [q * r, base * .75 + h * r]), [r * 1.35, base * .75 + r * .42], ...bend(1.25, 0, .2, -70, 80, 5).map(([q, h]) => [q * r, base * .75 + r * .75 + h * r]), [r, base * .75 + r * 1.1]], zone, round)
      }
    }
  }
}

// A roll with a fillet on a web, hollows on both sides.
const RIB = (h => [...h, ...h.map(([a, b]) => [-a, b]).reverse()])([[-.5, -.2], [-.5, .16], [-.46, .22], [-.36, .27], [-.24, .38], [-.17, .52], [-.24, .6], [-.28, .72], [-.24, .86], [-.14, .95], [-.07, .97], [-.07, 1.03]])
const SLIM = RIB.filter((_, i) => [0, 2, 5, 7, 10, 13, 16, 18, 21, 23].includes(i)) // for ribs thinner than a hand
/** Moulded rib along a 3D curve. `up` points from the web into the room. */
export function rib(mesh, points, width, depth, zone, up) {
  const n = points.length, section = width < .07 ? SLIM : RIB
  mesh.loft(points.map((p, i) => {
    const t = points[Math.min(i + 1, n - 1)].clone().sub(points[Math.max(i - 1, 0)]).normalize(), u = (typeof up === 'function' ? up(p, i) : up).clone(); u.addScaledVector(t, -u.dot(t)).normalize()
    const s = t.clone().cross(u)
    return section.map(([a, b]) => p.clone().addScaledVector(s, -a * width).addScaledVector(u, b * depth))
  }), zone, { crease: 40 })
}
/**
 * One fan of a vault. `foot` is the springing point, `ends` the points where the ribs arrive, in order round the fan.
 * `sweep` below 90 degrees gives pointed curves. Rings are bands of tracery at shares of the curve.
 */
export function fan(mesh, foot, ends, { sweep = 80, steps = 18, web = 'vault', zone = 'stone', width = .07, depth = .08, rings = [], ribs = 1, start = .06 } = {}) {
  measures({ width, depth, start })
  measures({ sweep }, .0001, 179.9999)
  counts({ steps, ribs })
  const a = sweep * Math.PI / 180, curve = e => Array.from({ length: steps + 1 }, (_, i) => { const t = lerp(start, 1, i / steps) * a, k = (1 - Math.cos(t)) / (1 - Math.cos(a)), h = Math.sin(t) / Math.sin(a); return V(lerp(foot.x, e.x, k), lerp(foot.y, e.y, h), lerp(foot.z, e.z, k)) })
  const mid = ends.reduce((s, e) => s.add(e), V(0, 0, 0)).divideScalar(ends.length), out = mid.clone().sub(foot).setY(0).normalize()
  const lines = ends.map(curve), k = Math.min(5, steps), first = lines[0][k], last = lines.at(-1)[k], turn = first.clone().sub(foot).cross(last.clone().sub(foot)).y
  mesh.loft(turn > 0 ? lines : [...lines].reverse(), web, { crease: 60 })
  const up = p => out.clone().multiplyScalar(.6).add(V(p.x - foot.x, 0, p.z - foot.z).normalize().multiplyScalar(.6)).add(V(0, -1, 0).multiplyScalar(lerp(.05, 1.4, (p.y - foot.y) / (mid.y - foot.y))))
  lines.forEach((l, i) => { if (i % ribs === 0) rib(mesh, l, width, depth, zone, up) })
  for (const t of rings) rib(mesh, lines.map(l => { const k = t * steps, i = Math.min(steps - 1, Math.floor(k)); return l[i].clone().lerp(l[i + 1], k - i) }), width * 1.1, depth * 1.1, zone, up)
  return lines
}
/** Carved boss, seen from below. */
export const boss = (mesh, [x, y, z], r, zone = 'stone') => { mesh.repeat(`boss${r}${zone}`, m => bossShape(m, r, zone), new Matrix4().makeTranslation(x, y, z)) }
function bossShape(mesh, r, zone) {
  const x = 0, y = 0, z = 0, small = r < .13
  mesh.lathe([x, y, z], [[0, -r * .8], ...bend(0, -.52, .28, -80, 60, 8).map(([q, h]) => [q * r, h * r]), [r * .2, -r * .3], [r * .5, -r * .26], [r * .62, -r * .1], [r * .6, r * .05]], zone, { sides: 24, crease: 50 })
  // two rounds of leaves that hang from the web and curl up to the rim
  for (const [n, q, size, h, turn] of [[8, .3, .62, -.06, 0], [6, .1, .44, -.3, .3]]) for (let i = 0; i < n; i++) {
    const a = turn + i * tau / n, c = Math.cos(a), t = Math.sin(a), at = (u, v, w) => V(x + c * u - t * w, y + v, z + t * u + c * w)
    mesh.loft(leafRings(size * r, { across: small ? 8 : 14 }).filter((_, i, all) => !small || i % 2 === 0 || i === all.length - 1).map(o => o.map(p => at(q * r + p.y, h * r - p.x * .55, p.z))), zone, { closed: true, crease: 75, caps: true })
  }
}

/** Truss of an open timber roof as one pierced plate: wall brackets with pendants, great arch, collar with cusped lights. Plane of `f`, middle at s. */
export function timberTruss(mesh, f, s, { half = 4, foot = 12, plate = 15, ridge = 20.5, hammer = .58, collar = .5, thickness = .3, zone = 'timber' } = {}) {
  measures({ half, foot, plate, ridge, hammer, collar, thickness })
  const h = half * hammer, y1 = lerp(plate, ridge, collar), n = 20, small = Array.from({ length: n + 1 }, (_, i) => { const a = i / n * Math.PI / 2; return [half - .12 - (half - h - .3) * (1 - Math.cos(a)), lerp(foot + .3, plate - .55, Math.sin(a))] })
  const big = Array.from({ length: n + 1 }, (_, i) => { const a = i / n * 1.22; return [(h - .18) * (1 - (1 - Math.cos(a)) / (1 - Math.cos(1.22))), lerp(plate - .5, y1 - .25, Math.sin(a) / Math.sin(1.22))] })
  const side = [[half, plate], [half, foot], [half - .12, foot], ...small, [h + .18, plate - .95], [h - .18, plate - .95], ...big]
  const outline = [[0, ridge], ...side, ...side.slice(0, -1).reverse().map(([x, y]) => [-x, y])].map(([x, y]) => [s + x, y])
  const holes = [], roofAt = x => ridge - (ridge - plate) * Math.abs(x) / half
  for (const [x, w] of [[-.95, .38], [-.33, .42], [.33, .42], [.95, .38]]) { const top = roofAt(Math.abs(x) + w / 2) - .4; if (top - y1 > .6) holes.push(openingOutline({ s: s + x, y: y1 + .2, w, h: Math.min(1.35, top - y1 - .2), head: 'trefoil', rise: w * .8 })) }
  for (const k of [-1, 1]) { const x = h + (half - h) * .42; const top = roofAt(x + .2) - .3; if (top - plate > .5) holes.push(openingOutline({ s: s + k * x, y: plate + .15, w: .42, h: top - plate - .15, head: 'trefoil', rise: .35 })) }
  mesh.slab(f, outline, -thickness / 2, thickness / 2, zone, { holes, back: true, edge: .025, holeEdge: [[.05, 0], [.03, .015], [.01, .05], [0, .08]], backEdge: .025 })
  for (const g of [f.out(thickness / 2), new Frame([f.at(f.length, 0, -thickness / 2).x, f.at(f.length, 0, -thickness / 2).z], [f.at(0, 0, -thickness / 2).x, f.at(0, 0, -thickness / 2).z], f.y)]) {
    const c = g.length - s, m = Math.abs(g.x - f.at(0, 0, thickness / 2).x) + Math.abs(g.z - f.at(0, 0, thickness / 2).z) < .01 ? s : c
    for (const p of [[...big.map(([x, y]) => [m - x, y]), ...big.slice(0, -1).reverse().map(([x, y]) => [m + x, y])], small.map(([x, y]) => [m - x, y]), [...small].reverse().map(([x, y]) => [m + x, y])]) mesh.strip(g, p, labelProfile(.027, .2, -.01, .1), zone, { crease: 48 })
    mesh.box(g, m - half, m + half, plate - .12, plate + .1, 0, .07, zone); mesh.box(g, m - (half - .3) * (1 - collar), m + (half - .3) * (1 - collar), y1 - .1, y1 + .1, 0, .07, zone)
  }
  for (const k of [-1, 1]) {
    const p = f.at(s + k * h, 0), q = f.at(s + k * (half - .14), 0)
    mesh.lathe([p.x, f.y, p.z], [[0, plate - 1.75], [.06, plate - 1.7], [.17, plate - 1.5], [.1, plate - 1.38], [.2, plate - 1.2], [.24, plate - 1.0], [.24, plate - .9], [.17, plate - .85]], zone, { sides: 20 })
    mesh.lathe([q.x, f.y, q.z], [[0, foot - .75], [.12, foot - .6], [.09, foot - .5], [.2, foot - .2], [.24, foot], [.2, foot + .1]], zone, { sides: 20 })
  }
}
/** Stone or timber balustrade of cusped openings that may climb: from [s0, y0] to [s1, y1]. */
export function pierced(mesh, f, [s0, y0], [s1, y1], { height = .9, count = 8, thickness = .16, zone = 'stone' } = {}) {
  measures({ height, thickness })
  counts({ count })
  const at = t => lerp(y0, y1, t), w = (s1 - s0) / count, holes = Array.from({ length: count }, (_, i) => { const t = (i + .5) / count, s = s0 + w * (i + .5), y = at(t) + .12, k = (y1 - y0) / (s1 - s0); return openingOutline({ s, y, w: w * .6, h: height - .36, head: 'pointed' }).map(([a, b]) => [a, b + (a - s) * k]) })
  mesh.slab(f, [[s0, y0], [s1, y1], [s1, y1 + height], [s0, y0 + height]], -thickness / 2, thickness / 2, zone, { holes, back: true, holeEdge: [[.03, 0], [.012, .012], [0, .04]], backEdge: .012 })
  mesh.strip(f, [[s0, y0 + height], [s1, y1 + height]], [[-.08, -thickness * .75], [-.08, thickness * .75], [.03, thickness * .75], [.07, 0], [.03, -thickness * .75]], zone)
}
