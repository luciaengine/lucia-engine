import { counts, measures } from '../limits.js'
// Overshot wheel with its timber trough, and a beam pump that it can drive.
import { Group, MeshStandardMaterial } from 'three'
import { FacadeMesh, Frame } from '../facade/mesh.js'
import { pole, stick, V } from '../timber/sticks.js'

const need = (v, name, min, max) => { if (!(v >= min && v <= max)) throw new RangeError(`Choose ${name} between ${min} and ${max}.`) }
const tau = Math.PI * 2
export const waterWheelZones = ['wood', 'wet', 'iron', 'stone', 'water']

/** The wheel round the x axis, middle at the origin. Its top moves towards +z. */
export function overshotWheel(m, { radius = 2, width = 1.2, shroud = .3, buckets, arms = 8, axle = .22, reach = .6, crank = 0 } = {}) {
  measures({ axle, reach, crank })
  need(radius, 'radius', .6, 9); need(width, 'width', .3, 4); need(shroud, 'shroud', .08, radius / 2); need(arms, 'arms', 4, 16); buckets ??= Math.round(tau * radius / .38); need(buckets, 'buckets', 8, 160)
  if (!Number.isInteger(arms) || !Number.isInteger(buckets)) throw new RangeError('Choose whole numbers of arms and buckets.')
  const at = (x, r, t) => V(x, r * Math.cos(t), r * Math.sin(t)), inner = radius - shroud, half = width / 2
  for (const k of [-1, 1]) for (let i = 0; i < buckets; i++) { // felloes, jointed at every bucket
    const a = i / buckets * tau, b = (i + 1) / buckets * tau, x = k * half, y = x + k * .055, q = [[inner, a], [radius, a], [radius, b], [inner, b]]
    const o = q.map(([r, t]) => at(y, r, t)), p = q.map(([r, t]) => at(x, r, t)); m.polygon(k > 0 ? o : o.reverse(), 'wet'); m.polygon(k > 0 ? p.reverse() : p, 'wet'); m.polygon([at(Math.min(x, y), radius, a), at(Math.min(x, y), radius, b), at(Math.max(x, y), radius, b), at(Math.max(x, y), radius, a)], 'wet')
    m.polygon([at(Math.max(x, y), inner, a), at(Math.max(x, y), inner, b), at(Math.min(x, y), inner, b), at(Math.min(x, y), inner, a)], 'wet')
  }
  const board = (r0, a, r1, b, t = .028) => { const p = at(0, r0, a), q = at(0, r1, b), n = q.clone().sub(p).cross(V(1, 0, 0)).normalize(); stick(m, p, q, width, t, 'wet', n) }
  for (let i = 0; i < buckets; i++) { const a = i / buckets * tau, s = tau / buckets; board(inner + .01, a, inner + .01, a + s); board(inner, a, inner + shroud * .42, a); board(inner + shroud * .42, a, radius - .01, a - s * .85) }
  for (const k of [-1, 1]) for (let i = 0; i < arms; i++) { const t = (i + .5) / arms * tau, x = k * (half - .1); stick(m, at(x, axle * .8, t), at(x, inner + shroud * .5, t), .16, .11, 'wood', V(1, 0, 0), i) }
  const end = half + reach; pole(m, V(-end, 0, 0), V(end, 0, 0), axle, 'wood', { sides: 8 })
  for (const x of [-end + .06, -half - .12, half + .12, end - .06]) m.loft([x - .03, x + .03].map(q => Array.from({ length: 16 }, (_, i) => at(q, axle * 1.06, -i / 16 * tau))), 'iron', { closed: true, crease: 60 })
  for (const k of [-1, 1]) pole(m, V(k * end, 0, 0), V(k * (end + .3), 0, 0), .05, 'iron')
  if (crank) { const x = end + .3; stick(m, V(x, -.09, 0), V(x, crank + .06, 0), .06, .13, 'iron', V(0, 0, 1)); pole(m, V(x - .03, crank, 0), V(x + .2, crank, 0), .035, 'iron') }
  return { end, pin: end + .4 }
}

/**
 * Open trough of planks along [x, y, z] points, y at its floor. Trestles stand wherever it is higher than `clear`
 * above `ground(x, z)`. The water inside is a surface in the zone `water`.
 */
export function launder(m, line, { width = .6, depth = .34, fill = .55, board = .05, ground = null, pitch = 2.6, clear = .35 } = {}) {
  measures({ pitch }, .001, 100000)
  measures({ board, clear })
  if (line.length < 2) throw new RangeError('A trough needs at least two points.'); need(width, 'width', .15, 3); need(depth, 'depth', .1, 1.5); need(fill, 'fill', 0, .95)
  const pts = line.map(p => V(...p)), up = V(0, 1, 0)
  for (let i = 1; i < pts.length; i++) {
    const a = pts[i - 1], b = pts[i], d = b.clone().sub(a), L = d.length(), side = V(-d.z, 0, d.x).normalize(), q = (t, s, y) => a.clone().lerp(b, t).addScaledVector(side, s).add(V(0, y, 0)), n = Math.max(1, Math.round(L / pitch)), w = width / 2
    stick(m, q(0, 0, -board / 2), q(1, 0, -board / 2), width + 2 * board, board, 'wet', up, i); for (const k of [-1, 1]) stick(m, q(0, k * (w + board / 2), depth / 2), q(1, k * (w + board / 2), depth / 2), board, depth, 'wet', up, i + k * 9 + 20)
    if (fill) m.polygon([q(0, -w, depth * fill), q(0, w, depth * fill), q(1, w, depth * fill), q(1, -w, depth * fill)], 'water')
    for (let j = i === 1 ? 0 : 1; j <= n; j++) {
      const t = n === 1 && pts.length > 2 ? j : Math.min(.985, Math.max(.015, j / n)); stick(m, q(t, -w - .14, depth + .03), q(t, w + .14, depth + .03), .08, .06, 'wood', up, j); stick(m, q(t, -w - .22, -board - .06), q(t, w + .22, -board - .06), .11, .12, 'wood', up, j + 7)
      if (!ground) continue; const foot = k => { const y0 = q(t, 0, -board - .12).y, g = q(t, k * (w + .05), 0); let p = g; for (let r = 0; r < 4; r++) { const h = y0 - ground(p.x, p.z); p = q(t, k * (w + .05 + Math.max(0, h) * .16), 0) } p.y = ground(p.x, p.z) - .3; return [p, q(t, k * (w + .05), -board - .12)] }, legs = [-1, 1].map(foot), h = legs[0][1].y - legs[0][0].y - .3
      if (h < clear) continue; for (const [p, r] of legs) stick(m, p, r, .12, .12, 'wood', d, j + i * 5)
      if (h > 1.3) for (let y = 1; y < h - .4; y += 1.7) { const f = y / h, [l, r] = legs.map(([p, e]) => p.clone().lerp(e, Math.min(.9, f + .08))); stick(m, l, r, .05, .11, 'wood', up, j) }
      if (h > 2) { const [l, r] = legs; stick(m, l[0].clone().lerp(l[1], .22).addScaledVector(d, .06 / L), r[0].clone().lerp(r[1], .88).addScaledVector(d, .06 / L), .05, .1, 'wood', d, j) }
    }
  }
  return m
}

/** Sheet of water that leaves a trough at `from` with `speed` m/s along [x, z] and falls to height `to`. */
export function waterFall(m, from, [dx, dz], { width = .5, speed = 1.4, to = 0, steps = 7, thick = .05 } = {}) {
  counts({ steps }, 1, 4096)
  measures({ width, speed, to, thick })
  const l = Math.hypot(dx, dz), fall = from[1] - to; if (!(l > 0 && fall > 0)) throw new RangeError('Water needs a direction and a lower end.')
  const T = Math.sqrt(2 * fall / 9.81), ux = dx / l, uz = dz / l, ring = i => { const t = T * i / steps, r = speed * t, y = from[1] - 9.81 * t * t / 2, w = width / 2 * (1 - .18 * i / steps), h = thick * (1 - .4 * i / steps); return [[-w, h], [w, h], [w, 0], [-w, 0]].map(([s, u]) => V(from[0] + ux * (r + u * .6) - uz * s, y + u, from[2] + uz * (r + u * .6) + ux * s)) }
  return m.loft(Array.from({ length: steps + 1 }, (_, i) => ring(i)), 'water', { closed: true, crease: 50 })
}

const spares = () => { const f = (color, roughness, extra) => new MeshStandardMaterial({ color, roughness, ...extra }); return { wood: f(0x7d6446, .85), wet: f(0x4b3a28, .55), iron: f(0x2b2c2e, .55, { metalness: .5 }), stone: f(0x8f8570, .95), water: f(0x9fb4b8, .12, { transparent: true, opacity: .72 }) } }

/**
 * Wheel on two stone piers with a rocking beam that works two pumps. Middle of the wheel at the origin.
 * `ground(x, z)` is the terrain below it. `set(angle)` turns the wheel and moves rods and beam with it.
 */
export function createPumpingWheel({ radius = 2, width = 1.2, ground = () => -radius - .3, crank = Math.min(.42, radius * .16), pump = true, materials = {}, ...wheel } = {}) {
  const M = { ...spares(), ...materials }, group = new Group(), make = (name, build) => { const m = new FacadeMesh(), out = build(m), g = m.toGroup(M, { name }); group.add(g); return [g, out] }
  group.name = 'pumping-wheel'
  const dispose = () => { // the geometries and the own materials; materials of the host stay
    group.traverse(o => { if (o.isMesh) { o.geometry.dispose(); if (o.isInstancedMesh) o.dispose() } })
    for (const [zone, material] of Object.entries(M)) if (!(zone in materials)) material.dispose()
  }
  const [turning, { end, pin }] = make('wheel', m => overshotWheel(m, { radius, width, crank: pump ? crank : 0, ...wheel })), axle = wheel.axle ?? .22, x = pin, beamY = radius * .3 + 1.25, L = Math.max(1.5, radius * .6), pivot = [beamY, L], rod = beamY, reach = L * .95
  const pumps = [reach * .55, reach].map(q => pivot[1] + q)
  make('piers', m => {
    for (const k of [-1, 1]) { const c = k * (end + .02), g = Math.min(ground(c, -.8), ground(c, .8), ground(c, 0)) - .5, f = new Frame([c - .27, .75], [c + .27, .75]); m.box(f, 0, .54, g, -axle - .12, -1.5, 0, 'stone'); stick(m, V(c, -.13, -.55), V(c, -.13, .55), .34, .2, 'wood', undefined, k + 2) }
    if (!pump) return
    for (const k of [-1, 1]) { const s = x + k * .3; for (const z of [-.75, .75]) { const p = V(s + k * .25, 0, pivot[1] + z); p.y = ground(p.x, p.z) - .3; stick(m, p, V(s, beamY - .08, pivot[1] + z * .12), .15, .15, 'wood', V(1, 0, 0), k + z) } stick(m, V(s, beamY - .1, pivot[1] - .32), V(s, beamY - .1, pivot[1] + .32), .16, .16, 'wood') }
    pole(m, V(x - .4, beamY, pivot[1]), V(x + .4, beamY, pivot[1]), .045, 'iron')
    for (const z of pumps) { const g = Math.min(ground(x, z), beamY - 1.9), h = beamY - .95; m.lathe([x, g - .1, z], [[.2, 0], [.2, .16], [.13, .18], [.13, h - g - .1], [.17, h - g - .08], [.17, h - g], [.1, h - g + .02], [.05, h - g + .08]], 'iron', { sides: 16 }) }
    const zs = pumps, g = zs.map(z => ground(x + .36, z)); for (const [i, z] of zs.entries()) pole(m, V(x + .1, g[i] + .32, z), V(x + .36, g[i] + .32, z), .045, 'iron'); pole(m, V(x + .36, g[0] + .32, zs[0] - .15), V(x + .36, g[1] + .32, zs[1] + 1.1), .06, 'iron'); pole(m, V(x + .36, g[1] + .32, zs[1] + 1), V(x + .36, ground(x + .36, zs[1] + 1.4) - .3, zs[1] + 1.35), .06, 'iron')
  })
  if (!pump) { const model = { group, wheel: turning, end, dispose, set(angle) { turning.rotation.x = angle; return model } }; return model }
  const [beam] = make('beam', m => { stick(m, V(0, 0, -L - .12), V(0, 0, reach + .15), .16, .26, 'wood'); for (const z of [-L, 0, reach * .55, reach]) m.box(new Frame([-.1, z + .05], [.1, z + .05]), 0, .2, -.15, .15, -.1, 0, 'iron') })
  const [link] = make('connecting-rod', m => stick(m, V(0, 0, 0), V(0, rod, 0), .07, .09, 'wood', V(1, 0, 0))), rods = pumps.map((_, i) => make('pump-rod-' + i, m => pole(m, V(0, -1.25, 0), V(0, 0, 0), .022, 'iron'))[0])
  beam.position.set(x, beamY, pivot[1])
  const model = {
    group, wheel: turning, beam, end, pin, pumps, dispose,
    /** Angle in radians; a growing angle moves the top of the wheel towards +z. */
    set(angle) {
      turning.rotation.x = angle; const py = crank * Math.cos(angle), pz = crank * Math.sin(angle), dy = beamY - py, dz = L - pz, d = Math.hypot(dy, dz), a = (rod * rod - L * L + d * d) / (2 * d), h = Math.sqrt(Math.max(0, rod * rod - a * a)), ey = py + (a * dy + h * dz) / d, ez = pz + (a * dz - h * dy) / d
      link.position.set(x, py, pz); link.rotation.x = Math.atan2(ez - pz, ey - py); const tilt = Math.atan2(ey - beamY, L - ez); beam.rotation.x = tilt
      for (let i = 0; i < rods.length; i++) { const q = pumps[i] - L; rods[i].position.set(x, beamY - Math.sin(tilt) * q, L + Math.cos(tilt) * q) }
      return model
    }
  }
  return model.set(0)
}
