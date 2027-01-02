import { member, random, up, xyz } from '../crossings/geometry.js'
import { frame, piece } from '../workshop/mill-parts.js'
import { bar, heart, knee, oak, plank, timber, wear } from '../river/parts.js'
import { recess } from './stone.js'

const offset = .76, width = .209, height = .237, seat = 2.45, rear = .823
const sides = [-offset, offset]

// Coordinates on the stone face are independent of its inclination.
// Rise and cross each advance one metre in the corresponding world direction.
// On a horizontal table the sockets receive short upright stools instead.
export function mortises(f, holes, map, center, cross, rise, out, upright = false) {
  const { fragment } = f
  if (fragment.reuse === 'none') return
  const at = (z, h) => center.map((v, i) => v + z * cross[i] + h * rise[i])
  const p = (z, h) => map(...at(z, h))
  const depth = upright ? .27 : .38, into = (upright ? up : out).clone().multiplyScalar(-depth)
  const origin = p(0, 0), vertical = upright ? up : p(0, 1).sub(origin)
  const dir = out.clone().cross(up), half = width / 2 + .012
  const holesAt = sides.map(z => {
    const low = upright ? -half : 0, high = upright ? half : height + .029
    const rim = [at(z - half, low), at(z + half, low), at(z + half, high), at(z - half, high)]
    const hole = recess(f, holes, 'socket', map, rim, into)
    const position = p(z, 0).addScaledVector(into, upright ? 1 : .5)
    return { ...hole, position: xyz(position), depth, direction: xyz(into.clone().normalize()) }
  })
  return stone => {
    for (const hole of holesAt) fragment.sockets.push({ ...hole, id: stone.id })
    if (fragment.reuse === 'sockets') return
    const base = origin.clone().addScaledVector(up, upright ? .233 : 0)
    const point = (d, y, z) => base.clone().addScaledVector(out, d).addScaledVector(up, y).addScaledVector(dir, z)
    const bearing = (part, support, position) => fragment.bearings.push({
      id: part.id, supportId: support.id, position: xyz(position) })
    platform({ ...f, point, bearing, out, dir }, stone, vertical, upright, depth)
  }
}

function platform(f, stone, vertical, upright, depth) {
  const { m, point, bearing, ground, dir, out, fragment } = f
  const end = 2.679, deck = height + .063
  const posts = sides.map(z => {
    const tip = point(seat, -.176, z), bottom = ground(tip.x, tip.z)
    if (bottom > tip.y - .38) throw new RangeError('The ground rises above the platform knees.')
    const post = timber(m, 'platform-post', tip.clone().setY(bottom - .51), tip, .194, .194, dir, heart)
    m.plan.footings.push({ id: post.id, position: xyz(tip.clone().setY(bottom)), embed: .51 })
    return post
  })
  const beams = [], floor = []
  const cap = timber(m, 'platform-cap', point(seat, -.088, -.994), point(seat, -.088, .994), .2, .176, out)
  for (const [i, z] of sides.entries()) {
    bearing(cap, posts[i], point(seat, -.176, z))
    const start = upright ? -.136 : -depth
    const beam = member(m, 'socket-beam', 'wood', oak, [
      { center: point(start, 0, z).addScaledVector(vertical, height / 2), across: dir, vertical },
      { center: point(end, height / 2, z), across: dir }
    ], width, height)
    beams.push(beam)
    if (upright) {
      const heel = point(0, -.233 - depth, z)
      const stool = timber(m, 'socket-stool', heel, point(0, 0, z), width, width, dir, heart)
      bearing(stool, stone, heel)
      bearing(beam, stool, point(0, 0, z))
    } else bearing(beam, stone, point(-depth / 2, 0, z))
    bearing(beam, cap, point(seat, 0, z))
    const face = seat - .097, length = Math.min(.869, (point(seat, 0, z).y - posts[i].from.y - .51) * .75)
    const foot = face - length
    const plane = frame(point(0, 0, z), out, up, dir)
    const brace = knee(m, 'platform-knee', plane, [foot, 0], [face, -length], .129, .143,
      [0, face, -length - .15, 0], plank)
    bearing(brace, posts[i], point(face, -length, z))
    bearing(brace, beam, point(foot, 0, z))
    const cheek = Math.sign(z) * (offset - .097), under = cheek * .307
    const cross = frame(point(seat, 0, 0), dir, up, out.clone().negate())
    const diagonal = knee(m, 'cap-knee', cross, [cheek, -.176 - length * .56], [under, -.176],
      .115, .129, [-Math.abs(cheek), Math.abs(cheek), -length - .34, -.176], oak)
    bearing(diagonal, posts[i], point(seat, -.176 - length * .56, cheek))
    bearing(diagonal, cap, point(seat, -.176, under))
    if (m.full) {
      for (const [d, y, wide] of [[seat,-length,.194],[foot,.077,width]]) {
        bar(m, 'draw-peg', point(d, y, z - wide / 2 - .012), point(d, y, z + wide / 2 + .017),
          .037, 'wood', wear)
      }
    }
  }
  const front = 2.66, back = .017, boards = 13
  const corners = [point(back, deck, -1), point(front, deck, -1), point(front, deck, 1), point(back, deck, 1)]
  m.plan.surfaces.push({ id: 'platform', role: 'deck', points: corners.map(xyz), below: deck })
  m.plan.connectors.push({ id: 'platform', position: xyz(point(front, deck, 0)), direction: xyz(out),
    width: fragment.reuse === 'leanTo' ? 1.36 : 2 })
  for (let i = 0; i < boards; i++) {
    const w = (front - back) / boards, d = back + w * (i + .5)
    const dim = 1.018 + .042 * random(f.seed + i)
    const board = timber(m, 'platform-board', point(d, deck - .0315, -dim), point(d, deck - .0315, dim),
      w - .005, .063, out, i % 4 === 1 ? wear : plank, {}, .003)
    for (const [j, z] of sides.entries()) bearing(board, beams[j], point(d, height, z))
    floor.push({ d, board })
    if (m.full && (fragment.reuse !== 'leanTo' || Math.abs(d - rear) > .135 && Math.abs(d - seat) > .135))
      for (const z of sides) bar(m, 'spike', point(d, deck, z), point(d, deck + .006, z), .025)
  }
  if (fragment.reuse === 'leanTo') canopy(f, deck, floor)
}

function canopy(f, deck, floor) {
  const { m, point, dir, out, bearing } = f
  const roof = d => deck + 2.694 - .212 * d
  const plane = frame(point(0, 0, 0), out, up, dir)
  const strip = (role, a, b, d, h, z, w, color) => piece(m, role, 'wood', color, plane,
    [[a,roof(a)+d],[b,roof(b)+d],[b,roof(b)+d+h],[a,roof(a)+d+h]], z + w/2, z - w/2,
    { grain: w > 1 ? 'n' : Math.atan(-.212) })
  const back = rear, front = seat
  const plates = [back, front].map(d => {
    const h = roof(d) - .142
    const { d: station, board } = floor.reduce((a, b) => Math.abs(a.d - d) < Math.abs(b.d - d) ? a : b)
    const plate = piece(m, 'shelter-plate', 'wood', heart, plane,
      [[d-.08,h],[d+.08,h],[d+.08,roof(d+.08)],[d-.08,roof(d-.08)]], .95, -.95, { grain: 'n' })
    for (const z of sides) {
      const post = timber(m, 'shelter-post', point(d, deck, z), point(d, h, z), .15, .15, dir)
      // A joint may straddle a seam. Record the centre of its bearing patch.
      bearing(post, board, point((d + station) / 2, deck, z))
      bearing(plate, post, point(d, h, z))
      const face = Math.sign(z) * (offset - .075), end = face * .32
      const section = frame(point(d, 0, 0), dir, up, out.clone().negate())
      const brace = knee(m, 'shelter-knee', section, [face, h - .508], [end, h], .096, .112,
        [-Math.abs(face), Math.abs(face), deck, h], plank)
      bearing(brace, post, point(d, h - .508, face))
      bearing(brace, plate, point(d, h, end))
    }
    return plate
  })
  const rafters = sides.map(z => {
    const rafter = strip('lean-to-rafter', .401, 2.827, 0, .131, z, .135, oak)
    for (const [i, d] of [back, front].entries()) bearing(rafter, plates[i], point(d, roof(d), z))
    return rafter
  })
  const n = 14, w = 2.488 / n, cover = []
  for (let i = 0; i < n; i++) {
    const d = .378 + i * w
    const board = strip('roof-board', d, d + w - .002, .131, .043, 0, 2.31 + random(f.seed + i + 41) * .069,
      i % 4 === 1 ? plank : oak)
    const x = d + w / 2
    for (const [j, z] of sides.entries()) bearing(board, rafters[j], point(x, roof(x) + .131, z))
    if (i === 0 || i === n - 1) cover.push({ x, board })
  }
  for (const z of [-1.114, 1.114]) {
    const batten = strip('roof-batten', .384, 2.852, .174, .042, z, .084, heart)
    for (const { x, board } of cover) bearing(batten, board, point(x, roof(x) + .174, z))
  }
}
