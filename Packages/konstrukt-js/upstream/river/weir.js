import { Color } from 'three'
import { Assembly, beam, member, random, up, xyz } from '../crossings/geometry.js'
import { frame, piece, tones } from '../workshop/mill-parts.js'
import { axes, bar, eye, finish, gauge, heart, iron, knee, measure, oak, plank, timber } from './parts.js'
import { drivePile, pileSite } from './piles.js'

export const weirLimits = [2.4, 36]
const sides = [-1, 1], core = .072, cheek = .088, face = core + cheek, lap = .172
const board = .15, thickness = .14, rear = 1.41

function bay(f, a, b) {
  // Seat every sill below the lowest sample in its own bay. Keeping the
  // pitch integral avoids a very thin board on a sloping bed.
  let low = f.waterY
  const n = Math.ceil((b - a) / .16)
  for (let i = 0; i <= n; i++) for (const z of [-core, 0, core])
    low = Math.min(low, f.bed(a + i * (b - a) / n, z))
  const count = Math.ceil((f.crestY - low + .121) / board)
  if (count > 44) throw new RangeError('Choose a shallower bed for the timber weir.')
  const sillY = f.crestY - count * board
  const pts = y => [xyz(f.at(a + core, .002, y)), xyz(f.at(b - core, .002, y))]
  return { sill: pts(sillY), crest: pts(f.crestY), count, boardHeight: board, liftingEyes: [], partIds: [] }
}

function framePost(m, f, x, i, bottom) {
  const { at, u, v, crestY, waterY, bed, posts, waterline } = f
  const top = crestY + .412 + .097 * random(i * 35 + m.plan.seed)
  const post = drivePile(m, f, 'weir-post', x, 0, top, core * 2, Math.max(.94, bed(x, 0) - bottom + .91), .008)
  // Two cheeks form actual grooves either side of the web. The downstream
  // one bears against a raker and the upstream one guides the removable logs.
  for (const sign of sides) {
    const z = sign * (core + cheek / 2)
    const levels = m.full ? [bottom - .16, waterY, waterY + .31, top] : [bottom - .16, top]
    member(m, 'weir-guide', 'wood', oak, levels.map(y => ({ center: at(x, z, y), across: u, vertical: v })),
      lap * 2, cheek, { bevel: .012, info: { post: post.id } })
  }
  const cap = top + .032
  timber(m, 'post-head', at(x - lap - .015, 0, cap), at(x + lap + .015, 0, cap), 2 * face + .028, .064, v, heart)
  for (const t of [-1, 1]) waterline.push(xyz(at(x + t * lap, face, waterY)))
  const toeTop = waterY + .226 + .065 * random(i + m.plan.seed)
  const rakerPost = drivePile(m, f, 'brace-pile', x, rear, toeTop, .218, 1.12)
  const h = crestY + .184, low = waterY - .073, z = rear - .109
  const plane = frame(at(x, 0), v, up, u.clone().negate())
  const raker = knee(m, 'weir-brace', plane, [face, h], [z, low], .152, .154,
    [face, z, low - .23, h + .23], 0x896347, { front: post.id, rear: rakerPost.id })
  posts.push({ upright: post, rear: rakerPost,
    brace: { id: raker.id, from: xyz(at(x, face, h)), to: xyz(at(x, z, low)) } })
  if (!m.full) return
  for (const sign of sides) {
    for (const y of [bottom + .16, waterY + .118, top - .06]) {
      bar(m, 'guide-pin', at(x, sign * (face - .043), y), at(x, sign * (face + .024), y), .047)
      bar(m, 'guide-washer', at(x, sign * face, y), at(x, sign * (face + .008), y), .081)
    }
  }
  // Hardwood cleats under the inclined ends take the downward thrust.
  const drop = .076 * Math.hypot(z - face, h - low) / (z - face)
  for (const [s, r, y] of [[face, 1, h], [z, -1, low]]) {
    const a = Math.min(s, s + .142 * r), b = a + .142
    const seat = t => y - drop - (h - low) * (t - s) / (z - face)
    const base = seat(b) - .108
    piece(m, 'raker-cleat', 'wood', heart, plane,
      [[a, base], [b, base], [b, seat(b)], [a, seat(a)]], .1, -.1, { grain: 'n' })
    bar(m, 'cleat-pin', at(x, s - r * .014, base + .054), at(x, s + r * .167, base + .054), .037)
  }
}

function panel(m, f, b, i) {
  const { at, v, u, crestY, waterline, stations } = f
  const a = stations[i], x = stations[i + 1], L = a + core, R = x - core
  const cuts = m.full ? Array.from({ length: b.count + 1 }, (_, j) => j) : [0, Math.ceil(b.count / 2), b.count - 1, b.count]
  for (let j = 1; j < cuts.length; j++) {
    const first = cuts[j - 1], n = cuts[j] - first
    if (!n) continue
    const y = b.sill[0].y + (first + n / 2) * board
    const color = new Color(cuts[j] === b.count ? plank : oak).multiplyScalar(tones(m.plan.seed + i * 631, j, .248))
    const part = timber(m, 'weir-board', at(L, .002, y), at(R, .002, y), thickness, n * board,
      v, color, { bay: i, first, count: n }, .007)
    b.partIds.push(part.id)
  }
  for (const s of [L + .247, R - .247]) {
    const p = at(s, .002, crestY), center = p.clone().setY(crestY + .082)
    beam(m, 'lift-plate', 'metal', iron, p, p.clone().setY(crestY + .018), .163, .114, { across: u })
    bar(m, 'lift-shank', p.clone().setY(crestY + .018), p.clone().setY(crestY + .032), .038)
    const ring = eye(m, 'lift-ring', center, u, up, .053, .017)
    b.liftingEyes.push({ id: ring.id, position: xyz(center), direction: xyz(up) })
  }
  for (const s of [a + lap, x - lap]) waterline.push(xyz(at(s, core, f.waterY)))
}

export function buildWeir(kind, points, o, heightAt, site) {
  const frame = axes(points, weirLimits), { at, length, v } = frame
  const waterY = gauge(o, site, at(0, .45), 0)
  const crestY = waterY + measure(o.rise, 'rise', .26, 1.4, .75)
  const count = Math.ceil(length / measure(o.bay, 'bay', 1.6, 3.2, 2.45))
  const stations = Array.from({ length: count + 1 }, (_, i) => (i / count - .5) * length)
  const f = { ...pileSite(frame, waterY, heightAt, .8), stations, crestY, posts: [], waterline: [] }
  const bays = stations.slice(1).map((b, i) => bay(f, stations[i], b))
  const m = new Assembly({ kind, anchors: points, closed: false, detail: o.detail ?? 'full', seed: o.seed ?? 53,
    axisLength: length, parts: [], footings: [], connectors: [], surfaces: [], waterline: f.waterline })
  for (const [i, x] of stations.entries()) {
    const bottom = Math.min(bays[i - 1]?.sill[0].y ?? Infinity, bays[i]?.sill[0].y ?? Infinity)
    framePost(m, f, x, i, bottom)
    if (bays[i]) panel(m, f, bays[i], i)
  }
  m.plan.weir = { waterY, crestY, downstream: xyz(v), bays, posts: f.posts }
  return finish(m, waterY)
}
