import { Assembly, random, strand, tau, up, vec, xyz } from '../crossings/geometry.js'
import { prepareTrack, random as stream, support } from '../wildwood/track.js'
import { weave } from '../wildwood/woven.js'
import { axes, face, finish, gauge, measure, rope } from './parts.js'

export const fishLimits = [3.6, 14]
const endRadius = .058, gate = .59, radius = 1.12, returnRun = .83

// A sloping axe cut leaves a bright edge above the weathered bark.
function stake(m, f, seat, r, terminal, roll) {
  const { waterY, high, stakes, u, v } = f, { x, z, groundY } = seat
  if (groundY > high - .025) throw new RangeError('Set the stake below the top of the fish weir.')
  const footY = Math.min(seat.footY, waterY - .31)
  const head = high + (terminal ? .247 : .128) + roll(-.033, .099)
  const p = vec(x, 0, z), at = y => p.clone().setY(y)
  const cut = roll(.12, .57), lean = roll(-.047, .047), angle = roll(0, tau)
  const around = theta => u.clone().multiplyScalar(Math.cos(theta)).addScaledVector(v, Math.sin(theta))
  const tip = at(head).addScaledVector(around(angle), lean)
  const part = m.add('fish-stake', 'wood', roll() > .5 ? 0x684a34 : 0x795b3f, {
    from: xyz(at(footY)), to: xyz(tip), diameter: 2 * r, seat: { ...seat, footY, embedM: groundY - footY }
  }, batch => {
    const n = m.full ? 9 : 5
    const shoulder = high + (terminal ? .133 : .045)
    const levels = m.full ? [footY, waterY, waterY + .15, shoulder] : [footY, shoulder]
    const layers = [...levels.map(at), tip]
    let last
    for (const [j, q] of layers.entries()) {
      const top = q === tip
      const ring = Array.from({ length: n }, (_, k) => {
        const a = angle + k * tau / n
        const reach = r * (top ? .84 : 1)
        return q.clone().addScaledVector(around(a), reach).addScaledVector(up, top ? reach * cut * Math.sin(a) : 0)
      })
      if (!last || top) face(batch, ring, top ? up : up.clone().negate(), top ? 2.14 : .45)
      if (last) for (let k = 0; k < n; k++) {
        const next = (k + 1) % n, outward = around(angle + (k + .5) * tau / n)
        const tone = .88 + .23 * random(k * 13 + m.plan.seed + j)
        face(batch, [last[k], last[next], ring[next], ring[k]], outward, tone, up)
      }
      last = ring
    }
  })
  m.plan.footings.push({ id: part.id, position: xyz(at(groundY)), embed: groundY - footY, waterY })
  m.plan.contacts.push({ member: part.id, support: 'ground', type: 'embedded', depth: groundY - footY })
  const post = { id: part.id, r, x, z }
  stakes.push({ id: part.id, radius: r, foot: part.from, head: part.to, waterline: xyz(at(waterY)), bedY: groundY })
  return post
}

// One basket-like enclosure and two inward returns share their jambs
// with the wing ends. Terminal rods are seated into those larger posts.
function panel(m, f, name, anchors, start, end, key) {
  const { high, waterY, soil, spacing } = f
  const track = prepareTrack(anchors, .14, soil), { length } = track
  const roll = stream(m.plan.seed ^ (key + 1) * 3391)
  const count = Math.max(2, Math.round(length / spacing)), stops = []
  let bottom = waterY - .1
  for (let j = 0, n = Math.ceil(length / .126); j <= n; j++)
    for (const d of [-.062, 0, .062]) bottom = Math.min(bottom, track.at(j / n * length, d).y)
  bottom -= .095
  if (bottom < waterY - 1.62) throw new RangeError('Set the fish weir in shallower water.')
  for (let i = 0; i <= count; i++) {
    const terminal = !i || i === count, s = i * length / count + (terminal ? 0 : roll(-.032, .032))
    const r = terminal ? endRadius : roll(.036, .045)
    const post = (i === 0 && start) || (i === count && end)
      || stake(m, f, support(track, s, 0, r, terminal ? .62 : .46), r, terminal, roll)
    stops.push({ ...post, socket: terminal, s: s + (i === 0 ? .045 : i === count ? -.045 : 0) })
  }
  const drift = roll(.012, .033), rows = [], ids = new Map()
  // Bundle vertically only. A round bundle also thickens the plan view and
  // pushes every switch outwards at the posts, closing the narrow throat.
  const diameter = m.full ? .032 : .24
  const woven = {
    low: !m.full, contacts: [],
    rod(id, role, points, r, options) {
      // At distance one thicker bundle follows the contact points of
      // several adjacent rods. All stakes and socket positions stay put.
      const deep = m.full && points.every(p => p.y < waterY - .09)
      const line = deep ? points.filter((p, i) => i % 2 === 0) : points
      const part = strand(m, 'brushwood', options.color, line, 2 * r, { material: 'wood', stripe: false,
        sides: m.full && !deep ? 5 : 4, radial: up, heightScale: m.full ? 1 : .49 * options.pitch / r, info: options.data })
      ids.set(id, part.id)
      rows.push(part.id)
    }
  }
  weave(woven, { name, stops, length, height: high - bottom, diameter, width: .032, panel: true,
    divisions: m.full ? undefined : [0, .25, .75, 1],
    base: s => bottom + drift * Math.sin(2 * tau * s / length),
    position: (s, offset, y) => {
      const p = track.frame(s)
      return vec(p.x + offset * p.nx, y, p.z + offset * p.nz)
    }, random: roll })
  for (const c of woven.contacts) m.plan.contacts.push({ ...c, member: ids.get(c.member) })
  f.panels.push({ name, bottomY: bottom, rows, stakes: stops.map(p => p.id),
    waterline: stops.map(({ x, z }) => ({ x, z, y: waterY })) })
  return stops.at(-1)
}

function binding(m, f, post) {
  if (!m.full) return
  const line = []
  for (let i = 0; i <= 42; i++) {
    const theta = i * tau / 14
    const r = i === 0 || i === 42 ? post.r - .006 : post.r + .007
    line.push(vec(post.x + r * Math.cos(theta), f.high + .059 + i * .00137, post.z + r * Math.sin(theta)))
  }
  strand(m, 'stake-binding', rope, line, .018, { sides: 5 })
}

export function buildFishWeir(kind, points, o, heightAt, site) {
  const frame = axes(points, fishLimits), { at, length, v } = frame
  const run = .54 * length, clear = measure(o.throat, 'throat', .28, .65, .42)
  const waterY = gauge(o, site, at(0, run), 0), high = waterY + measure(o.height, 'height', .22, .82, .53)
  const soil = heightAt ?? (() => waterY - .57)
  const spacing = measure(o.spacing, 'spacing', .33, .55, .4)
  const f = { ...frame, high, waterY, soil, spacing, panels: [], stakes: [] }
  const m = new Assembly({ kind, anchors: points, closed: false, detail: o.detail ?? 'full', seed: o.seed ?? 37,
    parts: [], footings: [], connectors: [], surfaces: [], contacts: [], axisLength: length })
  const gateposts = [], throat = []
  for (const sign of [-1, 1]) {
    const hand = sign < 0 ? 'left' : 'right', j = sign < 0 ? 0 : 1
    const entry = at(sign * length / 2, 0), exit = at(sign * gate, run)
    const mid = entry.clone().lerp(exit, .493).addScaledVector(v, (.17 * random(m.plan.seed + j) - .085))
    const jamb = panel(m, f, hand + '-wing', [entry, mid, exit], null, null, j)
    gateposts.push(jamb)
    const x = sign * (clear / 2 + endRadius)
    const back = panel(m, f, hand + '-return', [exit, at(x, run + returnRun)], jamb, null, j + 2)
    throat.push(xyz(at(sign * clear / 2, run + returnRun, waterY)))
    binding(m, f, jamb)
    binding(m, f, back)
  }
  const centre = run + Math.sqrt(radius * radius - gate * gate), arc = Math.PI - Math.asin(gate / radius)
  const path = Array.from({ length: 19 }, (_, i) => {
    const t = arc * (i / 9 - 1)
    return at(radius * Math.sin(t), centre + radius * Math.cos(t))
  })
  panel(m, f, 'pound', path, gateposts[0], gateposts[1], 4)
  m.plan.fishWeir = { waterY, highY: high, downstream: xyz(v), throat, clearWidth: clear,
    chamber: xyz(at(0, centre, waterY)), panels: f.panels, stakes: f.stakes }
  return finish(m, waterY)
}
