import { Color } from 'three'
import { beam, lerp, member, random, up, xyz } from '../crossings/geometry.js'
import { plate } from '../crossings/timber-bridge.js'
import { box, frame, piece, tones } from '../workshop/mill-parts.js'
import { ashlar, elevation, trim } from './ashlar.js'
import { bar, collar, eye, face, heart, iron, knee, oak, plank, timber, wear } from './parts.js'

const sides = [-1, 1]
const lanes = [-1.51, -.755, 0, .755, 1.51]
const slab = .09, girder = .38, depth = slab + girder, bed = depth + .27

// Transverse saddles take the five stringers. At the change of grade
// the top is sawn on the deck line and the underside stays horizontal.
function saddle(m, f, x, bearingY, role, left = -2.04, right = 2.04) {
  const shape = [[x - .185, bearingY], [x + .185, bearingY], [x + .185, f.deck(x + .185) - depth]]
  if (!f.sound) for (const q of f.ramp.slice().reverse())
    if (q > x - .185 && q < x + .185) shape.push([q, f.deck(q) - depth])
  shape.push([x - .185, f.deck(x - .185) - depth])
  const part = piece(m, 'saddle', 'wood', oak, elevation(f), shape, right, left, { grain: 'n', info: { seat: role } })
  f.bearings.push({ id: part.id, kind: role, station: x, position: xyz(f.at(x, 0, bearingY)) })
  return part.id
}

function pockets(m, f) {
  const { level, high, deck, at, u, v } = f
  const support = (x, y, isPier) => {
    const top = deck(x) - depth
    const a = isPier ? -5.23 : -2.17, b = isPier && !f.sound ? 4.33 : 2.17
    const id = saddle(m, f, x, y, 'pocket', a, b)
    // Paired cheek stones leave a socket across the top of the course.
    for (const side of sides) {
      const t = side * 1.797
      for (const end of sides) {
        const s = x + end * .32, half = .135
        ashlar(m, 'pocket-cheek', elevation(f), box(s - half, s + half, y, Math.min(top, y + .25)),
          t - .142, t + .142, { socket: id }, trim, .021)
      }
      if (m.full) bar(m, 'saddle-pin', at(x, t, y + .085), at(x, t, top + .066), .048, 'wood', wear)
    }
  }
  if (!f.sound) {
    const start = -f.end + .48, end = f.ramp[0], n = Math.ceil((end - start) / 2.42)
    for (let i = 0; i <= n; i++) support(start + (end - start) * i / n, high - bed, false)
  }
  for (const p of f.supports) {
    if (!p.cap) continue
    const [a, b] = p.cap, pier = p === f.middle
    const seats = [a + .46, b - .46]
    if (pier) seats.splice(1, 0, f.c)
    for (const x of seats) support(x, level - bed, pier)
    // Stone brackets keyed into the sides of the masonry carry the
    // overhanging sills. Their tapered tails meet the vertical core.
    for (const sign of sides) {
      if (sign < 0 && p !== f.middle && p !== f.right || sign > 0 && p === f.right) continue
      const x = sign > 0 ? b : a
      const inner = x - sign * (pier ? .34 : .21), y = level - bed
      const outline = [[inner, y - 1.04], [x + sign * .85, y - .354], [x + sign * .85, y],
        [x, y], [x, y - .45], [inner, y - .45]]
      const head = x + sign * .55
      for (const z of [-1.51, 0, 1.51]) {
        // Split on the underside of the cap. Both pieces have convex cuts.
        const s = x + sign * .85 - sign * (Math.abs(x - inner) + .85) * .096 / .686
        ashlar(m, 'corbel-tail', elevation(f), [outline[0], [s, y - .45], outline[5]], z - .28, z + .28, { pier: p.id })
        ashlar(m, 'corbel', elevation(f), [outline[4], [s, y - .45], outline[1], outline[2], outline[3]],
          z - .28, z + .28, { pier: p.id }, trim)
      }
      saddle(m, f, head, y, 'corbel')
    }
    if (!pier) continue
    for (const x of seats) {
      const plane = frame(at(x, 0), v, up, u.clone().negate())
      knee(m, 'jetty-knee', plane, [-f.width, level - 2.22], [-5.038, level - bed], .187, .204,
        [-5.23, -f.width, level - 2.47, level - bed], heart)
      if (!f.sound) knee(m, 'crane-knee', plane, [f.width, level - 1.96], [4.23, level - bed], .13, .179,
        [f.width, 4.33, level - 2.23, level - bed], heart)
    }
  }
}

function shoe(m, f, x, sign) {
  const { shoulder, at, u, v } = f
  const center = x + sign * (f.sound ? .59 : .384)
  if (f.sound) {
    const edge = x + sign * 1.176
    for (const z of [-1.51, 0, 1.51])
      ashlar(m, 'skewback', elevation(f), [[x, shoulder - .528], [edge, shoulder - .23], [edge, shoulder], [x, shoulder]],
        z - .28, z + .28, {}, trim)
  }
  const sill = timber(m, 'shoulder-sill', at(center, -1.996, shoulder + .11), at(center, 1.996, shoulder + .11),
    1.14, .22, u, heart)
  const seat = { id: sill.id, position: xyz(at(center, 0, shoulder)), struts: [] }
  f.seats.push(seat)
  return seat
}

// A double strut frame carries the open deck from below. The horizontal
// straining beams close the two inclined members against one another.
function truss(m, f, [a, b], index) {
  const { at, u, v, level, shoulder } = f
  const span = b - a, left = a + span * .355, right = b - span * .355
  const bottom = shoulder + .22, y = level - bed
  const centre = (a + b) / 2
  for (const x of [left, centre, right]) saddle(m, f, x, y, 'frame', -2.086, 2.086)
  for (const z of [-1.51, 0, 1.51])
    timber(m, 'straining-beam', at(left - .36, z, y - .173), at(right + .36, z, y - .173), .31, .346, v, oak, { span: index })
  for (const sign of sides) {
    const origin = sign > 0 ? a : b, head = sign > 0 ? left : right, seat = shoe(m, f, origin, sign)
    const second = origin + sign * f.shortRun
    saddle(m, f, second, y, 'frame')
    for (const z of [-1.51, 0, 1.51]) {
      const plane = frame(at(0, z), u, up, v)
      for (const main of [false, true]) {
        const x = origin + sign * ((f.sound ? .59 : .384) + (main ? .26 : -.26))
        const s = main ? head : second, top = main ? y - .346 : y
        const part = knee(m, main ? 'main-strut' : 'short-strut', plane, [x, bottom], [s, top], main ? .295 : .228,
          main ? .274 : .208, [Math.min(x, s) - .55, Math.max(x, s) + .55, bottom, top],
          main ? 0x865f3e : 0x96704e, { seat: seat.id, span: index })
        seat.struts.push({ id: part.id, from: xyz(at(x, z, bottom)), to: xyz(at(s, z, top)) })
        if (m.full && z !== 0) {
          const t = z + Math.sign(z) * (main ? .143 : .111)
          const axis = at(s, z, top).sub(at(x, z, bottom)).normalize()
          for (const [px, py, direction] of [[x, bottom, 1], [s, top, -1]]) {
            const p = at(px, t, py).addScaledVector(axis, direction * .158)
            bar(m, 'strut-pin', p.clone().addScaledVector(v, -.023), p.clone().addScaledVector(v, .023), .056)
          }
        }
      }
      if (m.full && z !== 0) {
        const x = head - sign * .295
        for (const d of [-1, 1]) {
          const side = z + d * .164
          beam(m, 'iron-strap', 'metal', iron, at(x, side, y - .346), at(x, side, y - .045),
            .084, .018, { across: u })
          bar(m, 'strap-pin', at(x, side, y - .118), at(x, side + d * .024, y - .118), .051)
        }
        beam(m, 'strap-return', 'metal', iron, at(x, z - .174, y - .355), at(x, z + .174, y - .355),
          .084, .018, { across: u })
      }
    }
  }
}

function widen(f, x) {
  return f.spans.reduce((value, [a, b]) =>
    Math.max(value, Math.max(0, Math.min(1, (2.43 - Math.abs(x - (a + b) / 2)) / 1.22))), 0) * .85
}

function stations(f) {
  const controls = [-f.end, f.end, ...(f.sound ? [] : f.ramp), f.c - 2.66, f.c + 3.21]
  for (const [a, b] of f.spans) {
    const c = (a + b) / 2
    for (const x of [-2.43, -1.21, 0, 1.21, 2.43]) controls.push(c + x)
  }
  const knots = controls.sort((a, b) => a - b).filter((x, i, a) => !i || x > a[i - 1] + .02)
  const posts = [knots[0]]
  for (let i = 1; i < knots.length; i++) {
    const a = knots[i - 1], b = knots[i], n = Math.ceil((b - a) / 2.15)
    for (let j = 1; j <= n; j++) posts.push(a + (b - a) * j / n)
  }
  return posts
}

// Wheels polish the two runs, with darker water and grit trapped along
// the edges. Keep the UV continuous across every strip on a single board.
function tread(seed, n) {
  const phase = random(seed + 13 * n), drift = Math.sin(n * .116) * .044
  return (batch, a, b, c, d) => {
    const A = a.distanceTo(b), B = d.distanceTo(c)
    const normal = b.clone().sub(a).cross(d.clone().sub(a)).normalize()
    const sides = [[0, .63], [.245, .83], [1.01 + drift, .91], [1.16 + drift, 1.18],
      [1.32 + drift, .99], [1.91, 1.12], [2.484 + drift, .96], [2.63 + drift, 1.19],
      [2.81 + drift, .882], [3.49, .85]]
    let last
    for (let i = 0; i <= sides.length; i++) {
      const [x, tone] = sides[i] ?? [A, .66]
      const y = i === sides.length ? B : x
      const u = batch.vertex(lerp(a, b, x / A), normal, phase + x, phase, tone)
      const v = batch.vertex(lerp(d, c, y / B), normal, phase + y, phase + d.distanceTo(a), tone)
      if (last) batch.quad(last[0], u, v, last[1])
      last = [u, v]
    }
  }
}

function decking(m, f, posts) {
  const { at, deck, v, u } = f
  const cuts = [-f.end, ...(f.sound ? [] : f.ramp), f.end]
  const bearings = f.bearings.map(b => b.station).sort((a, b) => a - b)
  for (const x of bearings) {
    if (cuts.every(s => Math.abs(x - s) > 3.69)) cuts.push(x)
  }
  cuts.sort((a, b) => a - b)
  // Every plank, including the splays at passing places, has a level
  // cross section. Walking polygons are shared by both resolutions.
  for (let i = 1; i < posts.length; i++) {
    const a = posts[i - 1], b = posts[i], count = Math.max(1, Math.round((b - a) / .267))
    const pt = (s, sign) => at(s, sign * (1.893 + (sign > 0 ? widen(f, s) : 0)), deck(s))
    const corners = (a, b) => [pt(a, -1), pt(b, -1), pt(b, 1), pt(a, 1)]
    if (!m.full) plate(m, 'deck-section', plank, corners(a, b), slab, { bay: i })
    for (let j = 0; j < count; j++) {
      const x = a + (b - a) * j / count, X = a + (b - a) * (j + 1) / count
      const id = 'deck-plank-' + f.boards++
      if (m.full) {
        const color = new Color(plank).multiplyScalar(tones(m.plan.seed, f.boards, .205))
        plate(m, 'deck-plank', color, corners(x, X - .007), slab, { bay: i }, tread(m.plan.seed, f.boards))
        for (const sign of sides) {
          const z = sign * 1.51, s = (x + X) / 2
          bar(m, 'deck-spike', at(s, z, deck(s) - .005), at(s, z, deck(s) + .003), .029, 'metal', iron, {}, 5)
        }
      }
      m.plan.surfaces.push({ id, role: 'deck', points: corners(x, X).map(xyz), below: depth })
    }
  }
  for (const z of lanes) {
    for (let i = 1; i < cuts.length; i++) {
      const axes = [cuts[i - 1], cuts[i]].map(x => ({ center: at(x, z, deck(x) - slab - girder / 2), across: v }))
      member(m, 'longitudinal', 'wood', heart, axes, .276, girder, { bevel: .009 })
      if (m.full && i > 1 && Math.abs(z) > 1) {
        const s = cuts[i - 1], side = Math.sign(z)
        const y = deck(s) - .252
        beam(m, 'splice-plate', 'metal', iron, at(s - .28, z + side * .147, y), at(s + .28, z + side * .147, y),
          .018, .115, { across: v })
        for (const x of [s - .183, s + .183])
          bar(m, 'splice-pin', at(x, z + side * .15, y), at(x, z + side * .18, y), .045)
      }
    }
  }
  for (const [a, b] of f.spans) {
    const c = (a + b) / 2, plane = frame(at(c, 0), v, up, u.clone().negate())
    const y = deck(c) - slab
    // Project the outer joist on two pegged outriggers. The central
    // saddle and both knees land against the outer straining beam.
    timber(m, 'bay-joist', at(c - 1.28, 2.52, y - .133), at(c + 1.28, 2.52, y - .133), .173, .266, v)
    for (const x of [c - .97, c + .97]) {
      const p = { ...plane, o: at(x, 0) }
      knee(m, 'bay-knee', p, [1.665, y - .868], [2.484, y - .266], .141, .15,
        [1.665, 2.6, y - 1, y - .266], plank)
    }
  }
}

// An unlit, fixed horn housing. The host can place a light at its centre.
function housing(m, f, mount) {
  const { u, v } = f
  const p = (x, y, z) => mount.clone().addScaledVector(u, x).addScaledVector(v, z).addScaledVector(up, y)
  const h = -.379
  if (m.full) {
    eye(m, 'lamp-loop', p(0, -.048, 0), v, up, .054, .014)
    for (const s of sides) for (const t of sides)
      bar(m, 'lamp-mullion', p(s * .111, h - .144, t * .111), p(s * .111, h + .144, t * .111), .018)
    bar(m, 'lamp-button', p(0, h - .229, 0), p(0, h - .18, 0), .052)
  }
  const cap = p(0, -.103, 0)
  m.add('lamp-hood', 'metal', iron, { center: xyz(cap) }, batch => {
    const ring = [[-1,-1],[1,-1],[1,1],[-1,1]].map(([x, z]) => p(x * .163, h + .144, z * .163))
    for (let i = 0; i < 4; i++) face(batch, [ring[i], ring[(i + 1) % 4], cap], up)
    face(batch, ring, up.clone().negate())
  })
  beam(m, 'lamp-horn', 'metal', 0xe7bd7a, p(0, h - .144, 0), p(0, h + .144, 0), .208, .208, { across: u })
  beam(m, 'lamp-foot', 'metal', iron, p(0, h - .18, 0), p(0, h - .144, 0), .267, .267, { across: u })
  return xyz(p(0, h, 0))
}

// Saw the foot on the grade of the board below it. A post directly
// over a change of slope needs both cuts at that station.
function foot(m, f, role, x, z, y, width, height) {
  const limits = [x - width / 2, x + width / 2]
  if (!f.sound && f.ramp.includes(x)) limits.splice(1, 0, x)
  for (let i = 1; i < limits.length; i++) {
    const a = limits[i - 1], b = limits[i]
    piece(m, role, 'wood', oak, elevation(f), [[a, f.deck(a)], [b, f.deck(b)], [b, y], [a, y]],
      z + height / 2, z - height / 2, { grain: 'y' })
  }
}

export function lantern(m, f, x, z, sign, y) {
  const { at, u, v } = f
  const a = at(x, z, y), tilt = (random(m.plan.seed ^ Math.round(x * 13)) - .5) * .077
  const h = y + 2.67, top = at(x + tilt, z, h)
  foot(m, f, 'lantern-foot', x, z, y + .526, .14, .14)
  const post = piece(m, 'lantern-post', 'wood', oak, elevation(f),
    [[x - .07, y + .526], [x + .07, y + .526], [x + tilt + .07, h], [x + tilt - .07, h]],
    z + .07, z - .07, { grain: 'y' })
  const tip = z + sign * .68
  timber(m, 'lantern-arm', at(x + tilt, z + sign * .07, h - .153), at(x + tilt, tip, h - .153), .109, .114, u, plank)
  const face = frame(at(x + tilt, 0), v, up, u.clone().negate())
  knee(m, 'lantern-brace', face, [z + sign * .07, h - .615], [z + sign * .45, h - .21], .075, .074,
    [Math.min(z + sign * .07, tip), Math.max(z + sign * .07, tip), h - .78, h - .21], oak)
  const eyeAt = at(x + tilt, tip - sign * .081, h - .271)
  if (m.full) {
    eye(m, 'lantern-eye', eyeAt, u, up, .064, .018)
    bar(m, 'post-cap', top, top.clone().addScaledVector(up, .075), .199, 'wood', heart, {}, 8)
    for (const k of [.075, .257]) {
      const centre = a.clone().setY(y + k)
      collar(m, 'post-band', 'metal', iron, frame(centre, v, u, up), box(-.077, .077, -.077, .077),
        box(-.07, .07, -.07, .07), 0, .047)
    }
  } else bar(m, 'lamp-hanger', eyeAt.clone().addScaledVector(up, .064), eyeAt.clone().addScaledVector(up, -.17), .029)
  const mount = eyeAt.clone().addScaledVector(up, -.064)
  f.lanterns.push({ id: post.id, position: xyz(mount), center: housing(m, f, mount), direction: xyz(up.clone().negate()) })
}

function guards(m, f, posts) {
  const { at, v, deck, c } = f
  for (const sign of sides) {
    let last = null, next = -f.end + (sign > 0 ? 2 : 5.3)
    for (let i = 0; i < posts.length; i++) {
      const x = i === 0 ? -f.end + .08 : i === posts.length - 1 ? f.end - .08 : posts[i]
      const opening = (sign < 0 || !f.sound) && x > c - 2.661 && x < c + 3.211
      if (opening && x > c - 2.659 && x < c + 3.209) continue
      if (last && last.x < c && x > c && (sign < 0 || !f.sound)) last = null
      const z = sign * (1.783 + (sign > 0 ? widen(f, x) : 0)), y = deck(x)
      const tall = x >= next && !opening && x < f.end - 1.5
      if (tall) {
        lantern(m, f, x, z, sign, y)
        next = x + 7.3
      } else {
        const h = .497 + .056 * random(m.plan.seed + i)
        foot(m, f, 'rail-post', x, z, y + h, .115, .112)
      }
      // Tenons sit between the two inner faces, including where a
      // passing bay splays out. Keep the line low across the ramp.
      const half = tall ? .07 : .0575
      const section = (s, z) => ({ center: at(s, z, deck(s) + .405), across: v })
      if (last) member(m, 'low-rail', 'wood', wear, [last.start, section(x - half, z)], .089, .081)
      if (m.full) bar(m, 'rail-pin', at(x, z, y + .405), at(x, z + sign * (half + .021), y + .405), .034, 'wood', heart)
      last = { x, start: section(x + half, z) }
    }
  }
}

export function buildTimber(m, f) {
  pockets(m, f)
  f.spans.forEach((span, i) => truss(m, f, span, i))
  const posts = stations(f)
  f.lanterns = []
  f.boards = 0
  decking(m, f, posts)
  guards(m, f, posts)
  f.deckPath = posts.map(x => xyz(f.at(x, 0, f.deck(x))))
  for (const sign of sides) m.plan.connectors.push({
    id: sign < 0 ? 'start' : 'end', position: f.deckPath.at(sign < 0 ? 0 : -1),
    width: 3.4, role: 'deck', direction: xyz(f.u.clone().multiplyScalar(sign)) })
}
