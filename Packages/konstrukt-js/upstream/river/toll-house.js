import { strand, tau, up, xyz, vec } from '../crossings/geometry.js'
import { plate } from '../crossings/timber-bridge.js'
import { box, clip, frame, piece, strut } from '../workshop/mill-parts.js'
import { weave } from '../wildwood/woven.js'
import { random } from '../wildwood/track.js'
import { ashlar, elevation } from './ashlar.js'
import { bar, derrick, eye, heart, iron, knee, oak, plank, rope, timber, wear } from './parts.js'
import { cabin } from './house.js'

// A slung basket on a four-legged bridle. The switch alternates inside
// and outside each upright, with the same weave that closes a wattle run.
function basket(m, f, hook) {
  const centre = vec().copy(hook), radius = .399, depth = .476, length = tau * radius
  const rim = hook.y - .714, bottom = rim - depth
  const position = (s, offset, y) => centre.clone().setY(y)
    .addScaledVector(f.u, Math.cos(s / radius) * (radius + offset))
    .addScaledVector(f.v, Math.sin(s / radius) * (radius + offset))
  if (m.full) {
    bar(m, 'basket-base', centre.clone().setY(bottom - .053), centre.clone().setY(bottom), .836, 'wood', heart, {}, 20)
    const stops = []
    for (let i = 0; i < 12; i++) {
      const s = i * length / 12, p = position(s, 0, bottom)
      const stake = bar(m, 'basket-upright', p, position(s, 0, rim), .031, 'wood', plank, {}, 5)
      stops.push({ id: stake.id, s, r: .0155, x: p.x, z: p.z })
    }
    stops.push({ ...stops[0], s: length })
    const woven = { low: true, contacts: [], rod(id, role, points, r, o) {
      strand(m, 'basket-switch', o.color, points, r * 2, { material: 'wood', stripe: false, sides: 5,
        closed: true, radial: up, startSocket: f.v, endSocket: f.v })
    } }
    weave(woven, { name: 'basket', stops, length, base: () => bottom, height: depth, diameter: .036,
      position, random: random(m.plan.seed), closed: true })
    for (const y of [bottom, rim]) eye(m, 'basket-hoop', centre.clone().setY(y), f.u, f.v, radius + .01, .042)
  } else bar(m, 'basket', centre.clone().setY(bottom - .053), centre.clone().setY(rim), .86, 'wood', plank)
  for (let i = 0; i < 4; i++)
    bar(m, 'basket-sling', centre, position(i * length / 4, .012, rim), .027, 'rope', rope)
  return xyz(centre.clone().setY(bottom - .053))
}

// The offset flue steps away from the bargeboard before climbing above
// the ridge. Each course bears on the one below, including the lip.
function chimney(m, f, x, z, y) {
  const plane = elevation(f)
  const point = h => x - Math.min(1, Math.max(0, (h - 1.65) / .86)) * .39 - Math.max(0, h - 3.36) * .112
  const height = 4.93, n = m.full ? 29 : 6
  for (let i = 0; i < n; i++) {
    const a = i * height / n, b = (i + 1) * height / n
    const w = i === n - 1 ? .32 : i === n - 2 ? .282 : b < 1.65 ? .246 : .218
    const L = point(a), R = point(b)
    const outline = [[L - w, y + a], [L + w, y + a], [R + w, y + b], [R - w, y + b]]
    ashlar(m, 'flue-course', plane, outline, z - w, z + w, { course: i }, i === n - 1 ? 0x645044 : i % 4 ? 0x925c45 : 0x784c38, .016)
  }
  const cap = point(height)
  piece(m, 'flue-mouth', 'stone', 0x342c28, plane, box(cap - .18, cap + .18, y + height, y + height + .003), z + .18, z - .18)
  return xyz(f.at(cap, z, y + height))
}

function platform(m, f, a, b, z, Z) {
  const { at, u, v, level: y } = f
  const beams = Math.ceil((Z - z) / .76)
  for (let i = 0; i <= beams; i++) {
    const t = z + .111 + i * (Z - z - .222) / beams
    timber(m, 'platform-joist', at(a, t, y - .28), at(b, t, y - .28), .215, .38, v, heart)
  }
  const n = m.full ? Math.ceil((b - a) / .224) : 1
  for (let i = 0; i < n; i++) {
    const x = a + (i + .5) * (b - a) / n
    timber(m, 'landing-board', at(x, z, y - .045), at(x, Z, y - .045), (b - a) / n, .09, u, plank)
  }
  const points = [at(a, z, y), at(b, z, y), at(b, Z, y), at(a, Z, y)].map(xyz)
  m.plan.surfaces.push({ id: z > 0 ? 'crane-landing' : 'stair-head', role: 'landing', points, below: .47 })
}

// Every tread is cut to the same inclined underside as its stringers.
function stair(m, f, a, z) {
  const { at, u, v, level: y, bed, waterY } = f, w = .642
  const foot = waterY + .315, count = Math.ceil((y - foot) / .2), rise = (y - foot) / count
  // Preserve the berth before the flared toe of the far abutment.
  const length = 1.185, available = f.right.a - .72 - length - a
  const going = Math.min(.241, available / count), run = count * going, end = a + run
  const path = s => y - rise * (1 + s / going)
  const top = s => path(s) - .064
  const flight = frame(at(a, z), u, up, v)
  const under = x => top(x) - .227
  for (let i = 0; i < count; i++) {
    const x = a + going * i, h = y - rise * (i + 1)
    const corners = [at(x, z - w, h), at(x + going, z - w, h), at(x + going, z + w, h), at(x, z + w, h)]
    const tread = plate(m, 'stair-tread', i % 4 ? plank : wear, corners, [.064, .064 + rise, .064 + rise, .064], { step: i })
    m.plan.surfaces.push({ id: tread.id, role: 'step', points: corners.map(xyz), below: .288 })
  }
  const n = Math.ceil(run / 1.79)
  for (const sign of [-1, 1]) {
    const t = sign * .498
    const sloping = (role, thickness, h, upAt, base, color) =>
      piece(m, role, 'wood', color, flight, [[0, base], [run, base + h], [run, upAt + h], [0, upAt]],
        t + thickness / 2, t - thickness / 2, { grain: Math.atan2(h, run) })
    sloping('stair-stringer', .162, -rise * count, top(0), under(0), heart)
    if (sign < 0) {
      sloping('stair-rail', .091, -rise * count, y + .693, y + .62, wear)
      for (let j = 0; j <= n; j++) {
        const i = Math.min(count - 1, Math.floor(j * count / n))
        const s = (i + .5) * going
        const start = s - .0485, end = s + .0485, base = y - rise * (i + 1)
        const underside = s => path(s) + rise + .62
        piece(m, 'stair-newel', 'wood', oak, flight, [[start, base], [end, base],
          [end, underside(end)], [start, underside(start)]], t + .0505, t - .0505, { grain: 'y' })
      }
    }
  }
  // The first bent clears the buried flare of the pier, including its
  // inside pile. Leave a short overhang under the last step.
  const posts = Math.ceil(run / 3.42), bay = (run - .51 - .195) / posts
  for (let i = 0; i <= posts; i++) {
    const s = .51 + bay * i, x = a + s
    const h = under(s) - .196
    const seat = [[s - .104, h], [s + .104, h], [s + .104, under(s + .104)], [s - .104, under(s - .104)]]
    piece(m, 'stair-cap', 'wood', oak, flight, seat, .73, -.73, { grain: 'n' })
    for (const sign of [-1, 1]) {
      const t = z + sign * .512, floor = bed(x, t), base = Math.min(floor, h - .1)
      const leg = timber(m, 'stair-pile', at(x, t, base - .65), at(x, t, h), .188, .188, u, heart)
      m.plan.footings.push({ id: leg.id, position: xyz(at(x, t, floor)), embed: floor - leg.from.y })
    }
    if (h - waterY > 1.34) {
      const plane = frame(at(x, z), v, up, u.clone().negate())
      knee(m, 'stair-brace', plane, [-.418, h - 1.41], [.418, h - .151], .127, .138, [-.418, .418, h - 1.64, h])
    }
    if (i > 0 && h - waterY > .64) {
      const last = x - bay
      for (const sign of [-1, 1]) {
        const plane = frame(at(0, z + sign * .512), u, up, v)
        const y0 = waterY + .12, y1 = under(last - a) - .54
        knee(m, 'stair-raker', plane, [last + .094, y1], [x - .094, y0], .15, .16,
          [last + .094, x - .094, waterY - .22, y1 + .21])
      }
    }
  }
  const exit = end + length
  for (const x of [end + .14, exit - .14]) for (const sign of [-1, 1]) {
    const t = z + sign * .514, bottom = bed(x, t)
    const pile = timber(m, 'landing-pile', at(x, t, bottom - .76), at(x, t, foot - .18), .183, .183, u, heart)
    m.plan.footings.push({ id: pile.id, position: xyz(at(x, t, bottom)), embed: .76 })
  }
  const corners = [at(end, z - w, foot), at(exit, z - w, foot), at(exit, z + w, foot), at(end, z + w, foot)]
  const landing = plate(m, 'boat-landing', plank, corners, .18, {})
  m.plan.surfaces.push({ id: landing.id, role: 'landing', points: corners.map(xyz), below: .18 })
  return { top: xyz(at(a, z, y)), foot: xyz(at(exit, z, foot)), count, rise, going }
}

export function fittings(m, f) {
  const { c, at, u, v, level, sound } = f
  const rear = -5.23
  platform(m, f, c - 2.66, c + 3.21, rear, -1.893)
  const stairs = stair(m, f, c + 3.21, rear + .661)
  if (sound) return { stairs }
  platform(m, f, c - 2.66, c + 3.21, 1.893, 4.33)
  const origin = at(c - 1.746, 3.63, level)
  const jib = v.clone().multiplyScalar(.884).addScaledVector(u, -.467).normalize()
  const hoist = derrick(m, origin, jib, 3.72, 4.12, level - f.waterY + .04, true)
  const load = basket(m, f, hoist.hook)
  const porch = (x, z, y) => at(c - .12 - x, -3.72 - z, y)
  const room = { at: porch, u: u.clone().negate(), v: v.clone().negate() }
  const house = cabin(m, room, { length: 3.46, width: 2.54, floor: level, height: 2.5, pitch: 1.17 })
  const stack = chimney(m, f, c - 2.096, -4.413, level)
  // A face board and two projecting brackets shelter the toll window.
  const window = c + (3.46 - .14) / 3 - .12
  const counter = at(window, -2.298, level + .994)
  timber(m, 'toll-counter', counter.clone().addScaledVector(u, -.495), counter.clone().addScaledVector(u, .495), .296, .063, v, wear)
  const shade = z => level + 2.139 - .237 * (z + 2.45)
  for (const d of [-.333, .333]) {
    const plane = frame(at(window + d, 0), v, up, u.clone().negate())
    knee(m, 'counter-bracket', plane, [-2.45, level + .724], [-2.222, level + .9625], .067, .071,
      [-2.45, -2.157, level + .65, level + .9625], oak)
    const outline = strut([-2.493, level + 1.837], [-2.043, shade(-2.043)], .066,
      [-2.493, -1.958, level + 1.76, level + 2.16])
    piece(m, 'hood-bracket', 'wood', oak, plane, clip(outline, (z, y) => shade(z) - y), .034, -.034,
      { grain: Math.atan2(shade(-2.043) - level - 1.837, .45) })
  }
  const hood = frame(at(window, 0), v, up, u.clone().negate())
  const cover = [[-2.45, 0], [-1.927, 0], [-1.927, .057], [-2.45, .057]]
  piece(m, 'window-hood', 'wood', heart, hood, cover.map(([z, h]) => [z, shade(z) + h]), .572, -.572)
  timber(m, 'hood-fascia', at(window - .58, -1.907, level + 2.015), at(window + .58, -1.907, level + 2.015),
    .04, .114, v, 0x84442f)
  return { stairs, hoist: { ...hoist, basket: load, minHeight: .32, maxHeight: level - f.waterY + .22 }, tollHouse: {
    door: xyz(porch(0, -1.27, level)), counter: xyz(counter), ridge: xyz(porch(0, 0, house.ridge)), chimney: stack } }
}
