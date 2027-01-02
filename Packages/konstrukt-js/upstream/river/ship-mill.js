import { Assembly, along, lerp, strand, up, xyz } from '../crossings/geometry.js'
import { axes, bar, derrick, finish, gauge, heart, measure, oak, plank, rope, timber, wear } from './parts.js'
import { floatHull, moor, plankHull } from './hulls.js'
import { drive } from './drive.js'
import { cabin } from './house.js'

export const shipLimits = [12, 16]
const millLength = 6.08, millWidth = 3.28, sill = .325, door = -(millLength - .14) / 5
const reach = 5.13, bank = -7.52, roller = .126

function surface(m, f, id, role, x, X, z, Z, y, below) {
  m.plan.surfaces.push({ id, role, below,
    points: [[x, z], [X, z], [X, Z], [x, Z]].map(([s, d]) => xyz(f.at(s, d, y))) })
}

function gallery(m, f, house, outrigger) {
  const { at, u, v } = f, deck = house.deckY, floor = deck + sill
  const level = Math.max(deck, outrigger.deckY) + .086
  for (const sign of [-1, 1]) {
    const x = sign * 3.63
    const tie = timber(m, 'connecting-beam', at(x, 1.34, level + .155), at(x, 9.92, level + .155), .298, .31, u, oak)
    for (const [z, y] of [[1.94, deck], [9.4, outrigger.deckY]]) {
      timber(m, 'tie-chock', at(x - .42, z, (y + level) / 2), at(x + .42, z, (y + level) / 2),
        .49, level - y, v, heart, { carries: tie.id })
      if (m.full) for (const s of [-1, 1]) {
        const d = z + s * .132
        for (const t of [-1, 1])
          bar(m, 'tie-dog', at(x + t * .158, d, level), at(x + t * .158, d, level + .329), .027)
        bar(m, 'tie-dog', at(x - .16, d, level + .329), at(x + .16, d, level + .329), .027)
      }
    }
    const cross = level + .39
    for (const t of [-1, 1])
      timber(m, 'crossing-board', at(x + t * .145, 1.26, cross - .04), at(x + t * .145, 9.99, cross - .04),
        .29, .08, u, t < 0 ? plank : wear)
    // Only the downstream beam has a hand line, leaving the fore tie
    // low in front of the wheel.
    if (sign > 0) {
      const rail = cross + .82
      const pts = [1.71, 3.64, 5.57, 7.5, 9.43].map(z => at(x + .236, z, rail))
      pts.forEach(p => timber(m, 'crossing-post', p.clone().setY(cross), p.clone().setY(rail + .09), .092, .092, u, heart))
      for (let i = 1; i < pts.length; i++) {
        const a = pts[i - 1], b = pts[i]
        strand(m, 'hand-line', rope, [a, lerp(a, b, .25).addScaledVector(up, -.069),
          lerp(a, b, .5).addScaledVector(up, -.091), lerp(a, b, .75).addScaledVector(up, -.069), b], .04)
      }
    }
  }

  for (const z of [-1.25, .17, 1.58])
    timber(m, 'house-sleeper', at(-3.06, z, deck + .13), at(3.06, z, deck + .13), .226, .26, v, heart)
  const n = m.full ? 27 : 1
  for (let i = 0; i < n; i++) {
    const x = ((i + .5) / n - .5) * millLength
    timber(m, 'floor-board', at(x, -1.44, floor - .0325), at(x, 1.84, floor - .0325),
      millLength / n, .065, u, plank, {}, .002)
  }
  const building = cabin(m, { ...f, at: (x, z, y) => at(x, z + .2, y) },
    { length: millLength, width: millWidth, floor, height: 2.55, pitch: .78, mill: true })
  const gap = .594
  for (let i = 0; i < 2; i++) {
    const y = floor - i * sill / 2, z = -1.44 - i * .268
    const step = timber(m, 'gallery-step', at(door - gap, z - .134, (deck + y) / 2),
      at(door + gap, z - .134, (deck + y) / 2), .268, y - deck, v, i ? plank : wear)
    surface(m, f, step.id, 'step', door - gap, door + gap, z - .268, z, y, y - deck)
  }
  // Follow the narrowing bow, keeping the roller's full travel on deck.
  const ledge = [[-3.32, -2.51], [-1.77, -2.73], [3.48, -2.73], [3.48, -1.44], [-3.32, -1.44]]
  m.plan.surfaces.push({ id: 'gallery', role: 'deck', below: .065, points: ledge.map(([x, z]) => xyz(at(x, z, deck))) })
  surface(m, f, 'mill-floor', 'floor', -2.9, 2.9, -1.44, 1.69, floor, sill)
  m.plan.connectors.push({ id: 'door', role: 'mill-entrance', position: xyz(at(door, -1.44, floor)),
    direction: xyz(v.clone().negate()), width: building.doorWidth, clearHeight: 1.98 })
  const rails = (a, b, z, y, n) => {
    for (let i = 0; i <= n; i++) {
      const x = a + (b - a) * i / n
      timber(m, 'gallery-post', at(x, z, y), at(x, z, y + .773), .099, .099, u, oak)
    }
    timber(m, 'gallery-rail', at(a - .082, z, y + .811), at(b + .082, z, y + .811), .108, .076, v, wear)
  }
  rails(-3.58, door - .82, -2.26, deck, 1)
  rails(door + .82, 3.21, -2.53, deck, 2)
  rails(-3.24, 3.24, 10.04, outrigger.deckY, 4)
  return floor
}

function gangway(m, f, deck, bankY, ground) {
  const { at, u, v } = f, rise = deck + roller - bankY
  if (Math.abs(rise) > 1.45) throw new RangeError('Bring the bank hinge within 1.45 m of the landing roller.')
  const hinge = at(door, bank, bankY), tip = at(door, bank + Math.sqrt(reach ** 2 - rise ** 2), deck + roller)
  const dir = along(hinge, tip), normal = dir.clone().cross(u), width = 1.16
  const pt = (s, x, h = 0) => hinge.clone().addScaledVector(dir, s).addScaledVector(u, x).addScaledVector(normal, h)
  for (const sign of [-1, 1]) {
    const x = door + sign * .66, y = ground(x, bank)
    const post = timber(m, 'hinge-post', at(x, bank, Math.min(y, bankY - .2) - .55), at(x, bank, bankY + .15), .15, .16, u, heart)
    m.plan.footings.push({ id: post.id, position: xyz(at(x, bank, y)), embed: y - post.from.y })
  }
  bar(m, 'bank-pin', at(door - .78, bank, bankY), at(door + .78, bank, bankY), .081)
  const start = m.plan.parts.length
  // A pair of forked shoes carries the roller just beyond the stringers.
  for (const sign of [-1, 1]) {
    const x = sign * .422
    timber(m, 'gangway-stringer', pt(0, x), pt(reach - .129, x), .125, .126, u)
    bar(m, 'roller-cheek', pt(reach - .246, sign * .525), pt(reach, sign * .525), .082)
    bar(m, 'roller-pin', pt(reach, sign * .48), pt(reach, sign * .59), .039)
    for (let j = 0; j < 4; j++) {
      const s = .086 + (reach - .301) * j / 3
      timber(m, 'gangway-post', pt(s, sign * .533, .114), pt(s, sign * .533, .973), .09, .09, u, plank)
    }
    timber(m, 'gangway-rail', pt(0, sign * .533, 1.009), pt(reach, sign * .533, 1.009), .09, .072, u, wear)
  }
  const count = m.full ? 24 : 1
  for (let i = 0; i < count; i++) {
    const run = reach - .129, s = (i + .5) / count * run, thickness = .051
    timber(m, 'gangway-board', pt(s, -.58, .0885), pt(s, .58, .0885), run / count, thickness, dir, plank, {}, .003)
    if (m.full && i % 2 && i < count - 1)
      timber(m, 'tread-cleat', pt(s, -.47, .124), pt(s, .47, .124), .046, .02, dir, wear, {}, .002)
  }
  bar(m, 'landing-roller', pt(reach, -.484), pt(reach, .484), roller * 2, 'wood', heart, {}, 16)
  const points = [pt(0, -.58, .114), pt(reach - .129, -.58, .114), pt(reach - .129, .58, .114), pt(0, .58, .114)].map(xyz)
  m.plan.surfaces.push({ id: 'gangway', role: 'deck', below: .177, points })
  m.plan.connectors.push({ id: 'bank', position: xyz(pt(0, 0, .114)), direction: xyz(v.clone().negate()), width: .976 })
  return { hinge: xyz(hinge), axis: xyz(u), tip: xyz(tip), length: reach, width, rise,
    partIds: m.plan.parts.slice(start).map(p => p.id) }
}

export function buildShipMill(kind, points, o, heightAt, site) {
  const f = axes(points, shipLimits), { at, u, v } = f
  const sample = (fn, x, z) => { const p = at(x, z); return fn(p.x, p.z) }
  const waterY = gauge(o, site, at(0, 5.57), heightAt ? sample(heightAt, 0, 0) + 2.1 : 0)
  const ground = (x, z) => heightAt ? sample(heightAt, x, z) : waterY + (z < -7.45 ? .61 : -2.1)
  const house = floatHull(f, true, waterY, measure(o.houseMass, 'houseMass', 16000, 54000, 32000))
  const outrigger = floatHull(f, false, waterY, measure(o.outriggerMass, 'outriggerMass', 3800, 10500, 7400))
  const hulls = [house, outrigger], deck = house.data.deckY
  const dip = waterY + 2.5 - deck - 1.395
  if (dip < .096 || dip > .695) throw new RangeError('Choose a houseMass that puts the floats in the current.')
  let clearance = Infinity
  for (const { data, center, table } of hulls) {
    for (let i = 1; i < table.length; i++) {
      const [x0, w0] = table[i - 1], [x1, w1] = table[i]
      const n = Math.ceil((x1 - x0) / .4)
      for (let k = 0; k <= n; k++) for (let j = -5; j <= 5; j++) {
        const x = x0 + (x1 - x0) * k / n, w = w0 + (w1 - w0) * k / n
        clearance = Math.min(clearance, data.keelY - ground(x, center + w * j / 5))
      }
    }
  }
  for (let i = -10; i <= 10; i++) for (let j = -10; j <= 10; j++)
    clearance = Math.min(clearance, waterY + 2.5 - dip - Math.sqrt(6.25 - (i * .25) ** 2) - ground(i * .25, 5.57 + j * .25))
  if (clearance < .05) throw new RangeError('The keel or wheel would ground. Choose deeper water.')
  const angle = measure(o.wheelAngle, 'wheelAngle', 0, 360, 0)
  const ashore = ground(door, bank)
  const bankY = measure(o.bankY, 'bankY', -1e5, 1e5, Math.max(waterY + .66, ashore + .071))
  const m = new Assembly({ kind, anchors: points, closed: false, axisLength: f.length, seed: o.seed ?? 23,
    detail: o.detail ?? 'full', parts: [], footings: [], connectors: [], surfaces: [], deckY: deck,
    waterline: house.data.waterline })
  const chains = hulls.map(h => moor(m, f, h, plankHull(m, f, h, waterY), ground))
  const floor = gallery(m, f, house.data, outrigger.data)
  const wheel = drive(m, f, house.data, outrigger.data, waterY, floor, angle)
  const hoist = derrick(m, at(4.36, -1.69, deck), v.clone().negate(), 2.94, 1.91, 1.79)
  const ramp = gangway(m, f, deck, bankY, ground)
  const min = waterY - Math.min(clearance - .05, 1.45 + ramp.rise)
  const max = waterY + 1.45 - ramp.rise
  m.plan.shipMill = { waterY, minWaterY: min, maxWaterY: max, downstream: xyz(u), bedClearance: clearance,
    hulls: hulls.map(h => h.data), chains, gangway: ramp, wheel, hoist }
  return finish(m, waterY)
}
