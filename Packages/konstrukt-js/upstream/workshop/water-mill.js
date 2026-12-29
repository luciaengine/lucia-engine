import { roofPalettes } from '../roof/index.js'
import { Assembly, beam, member, random, up, vec, xyz } from '../crossings/geometry.js'

// A mill house with its back on the bank and its river side on driven piles.
// The path is the bank wall. The wheel plane follows the current, so the
// axle crosses the river side between two rows of piles, under the floor.
const oak = 0x674c36, framing = 0x5b4231, board = 0x86684b, plank = 0x7b6148, wet = 0x5d4a39
const lime = 0xd9cdb4, stone = 0x958f80, iron = 0x3b3c3b, glass = 0x1b2325, shade = 0x4d3528
const wall = .18, sillHeight = .2, joistHeight = .18, boardHeight = .045, beamHeight = .24, pileSize = .26
const floorDepth = boardHeight + joistHeight + beamHeight
const wheelGap = .1, sideGap = .22, gudgeon = .055, skin = .02
export const millLimits = [4, 24]

function range(value, name, min, max, fallback) {
  if (value === undefined) return fallback
  if (!Number.isFinite(value)) throw new TypeError('Expected a finite ' + name + '.')
  if (value < min || value > max) throw new RangeError('Choose ' + name + ' between ' + min + ' and ' + max + '.')
  return value
}

function choice(value, name, options) {
  if (value === undefined) return options[0]
  if (!options.includes(value)) throw new RangeError('Choose ' + options.join(' or ') + ' for ' + name + '.')
  return value
}

function settings(kind, points, o, heightAt) {
  if (kind !== 'waterMill') throw new RangeError('Choose waterMill as the structure kind.')
  if (!o || typeof o !== 'object' || Array.isArray(o)) throw new TypeError('Expected an options object.')
  if (!Array.isArray(points) || points.length !== 2)
    throw new RangeError('A water mill needs two points along its bank wall.')
  if (!points.every(p => Number.isFinite(p?.x) && Number.isFinite(p?.z)))
    throw new TypeError('Use finite end points for the bank wall.')
  if (typeof heightAt !== 'function') throw new TypeError('Expected a terrain height function.')
  const waterSide = choice(o.waterSide, 'waterSide', ['right', 'left'])
  // Facing the other way puts the river on the right again.
  const [a, b] = waterSide === 'right' ? points : [points[1], points[0]]
  const length = Math.hypot(b.x - a.x, b.z - a.z)
  if (length < millLimits[0] - 1e-6 || length > millLimits[1] + 1e-6)
    throw new RangeError('Choose a bank wall between ' + millLimits.join(' and ') + ' m long.')
  const paddles = range(o.paddles, 'paddles', 8, 24, 12)
  if (!Number.isInteger(paddles)) throw new RangeError('Choose paddles as a whole number.')
  const seed = o.seed ?? 23
  if (!Number.isInteger(seed) || seed < 0 || seed > 0xffffffff) throw new RangeError('Use an unsigned 32-bit seed.')
  if (o.waterLevel !== undefined && !(Math.abs(o.waterLevel) <= 1e5))
    throw new RangeError('Use a finite local waterLevel in metres.')
  const s = {
    a, b, length, waterSide, paddles, seed, heightAt,
    width: range(o.width, 'width', 3.6, 10, 6),
    height: range(o.height, 'height', 2.3, 4.5, 2.7),
    bay: range(o.bay, 'bay', 1.6, 3.2, 2.4),
    roofPitch: range(o.roofPitch, 'roofPitch', 35, 60, 50),
    wheelRadius: range(o.wheelRadius, 'wheelRadius', .7, 2, 1.15),
    wheelWidth: range(o.wheelWidth, 'wheelWidth', .4, 1.8, .9),
    wheelDip: range(o.wheelDip, 'wheelDip', .08, .6, undefined),
    wheelAngle: range(o.wheelAngle, 'wheelAngle', 0, 360, 0),
    clearance: range(o.clearance, 'clearance', .8, 6, undefined),
    waterLevel: o.waterLevel,
    roof: choice(o.roof, 'roof', ['gabled', 'hipped']),
    walls: choice(o.walls, 'walls', ['framed', 'boarded']),
    detail: choice(o.detail, 'detail', ['full', 'low'])
  }
  if (s.roof === 'hipped' && length < s.width + .2)
    throw new RangeError('Keep a hipped mill at least 0.2 m longer than its width.')
  return s
}

// Everything that depends on the site: levels, pile rows and the wheel seat.
function measure(s, waterAt) {
  const { a, b, length, width, wheelRadius: R, wheelWidth } = s
  const u = vec((b.x - a.x) / length, 0, (b.z - a.z) / length), v = vec(-u.z, 0, u.x)
  const at = (x, t, y = 0) => vec(a.x + u.x * x + v.x * t, y, a.z + u.z * x + v.z * t)
  const ground = (x, t) => {
    const p = at(x, t), y = s.heightAt(p.x, p.z)
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return finite elevations.')
    return y
  }
  const front = width - pileSize / 2, inner = front - wheelWidth - pileSize - 2 * sideGap
  let bays = Math.max(2, Math.ceil((length - pileSize) / s.bay - 1e-9))
  const seatOf = n => pileSize / 2 + (Math.floor((n - 1) / 2) + .5) * (length - pileSize) / n
  if (seatOf(bays) - R < .25) bays += bays % 2 ? 2 : 1
  const wheelBay = Math.floor((bays - 1) / 2), wheelAt = seatOf(bays)
  if (Math.min(wheelAt, length - wheelAt) - R < .25)
    throw new RangeError('The wheel does not fit under this house. Lengthen the path or lower wheelRadius.')
  const stations = Array.from({ length: bays + 1 }, (_, i) => pileSize / 2 + (length - pileSize) * i / bays)
  const spans = Math.max(1, Math.ceil((inner - .12) / 2.6))
  const rows = Array.from({ length: spans }, (_, i) => .12 + (inner - .12) * (i + 1) / spans)
  rows.push(front)

  let high = -Infinity, surface = null
  const n = Math.max(2, Math.ceil(length / .6)), m = Math.max(2, Math.ceil(width / .5))
  for (let i = 0; i <= n; i++) for (let j = 0; j <= m; j++) {
    const x = length * i / n, t = width * j / m
    high = Math.max(high, ground(x, t))
    const p = at(x, t), y = waterAt?.(p.x, p.z) ?? null
    if (y !== null && t >= inner) surface = Math.max(surface ?? -Infinity, y)
  }
  // The lowest axle that keeps the whole sweep and both bearers off the bed.
  let axleMin = -Infinity
  for (let i = -10; i <= 10; i++) for (let j = 0; j <= 6; j++) {
    const y = ground(wheelAt + R * i / 10, inner + (front - inner) * j / 6)
    axleMin = Math.max(axleMin, y + .08 + R * Math.sqrt(1 - (i / 10) ** 2), y + .5)
  }
  const dry = high + .04
  let waterY = s.waterLevel ?? surface, dip = s.wheelDip ?? .3
  if (waterY === null) {
    const drop = s.clearance ?? 2 * R - dip + wheelGap
    waterY = Math.max(axleMin - R + dip, dry - drop)
  } else {
    if (s.wheelDip === undefined) dip = Math.min(dip, waterY + R - axleMin)
    if (dip < .08 - 1e-9 || waterY - dip + R < axleMin - 1e-9)
      throw new RangeError('The river is too shallow under the wheel. Move the path, raise waterLevel or lower wheelDip.')
  }
  const axleY = waterY - dip + R, need = axleY + R + wheelGap - waterY
  if (s.clearance !== undefined && s.clearance < need - 1e-9)
    throw new RangeError('The wheel needs at least ' + need.toFixed(2) + ' m of clearance below the floor beams.')
  const underY = Math.max(dry, waterY + (s.clearance ?? need))
  const floorY = underY + floorDepth
  const eaveY = floorY + s.height, inset = s.walls === 'boarded' ? .045 : 0
  const pitch = s.roofPitch * Math.PI / 180, tan = Math.tan(pitch), cos = Math.cos(pitch)
  const eaves = .42, verge = s.roof === 'hipped' ? eaves : .32, rafter = .14 / cos
  return { u, v, at, ground, front, inner, stations, rows, bays, wheelBay, wheelAt, waterY, dip, axleY, axleMin, underY,
    floorY, joistTop: floorY - boardHeight, eaveY, inset, pitch, tan, cos, eaves, verge, rafter,
    // Top of the rafters, a horizontal distance t inside the wall face.
    roofY: t => eaveY + (t - inset) * tan + rafter, crownY: eaveY + (width / 2 - inset) * tan + rafter }
}

const tones = (seed, i, spread = .08) => 1 - spread + 2 * spread * random(seed ^ Math.imul(i + 1, 8191))
const box = (x0, x1, y0, y1) => [[x0, y0], [x1, y0], [x1, y1], [x0, y1]]

// Cut a convex outline where the signed distance turns negative.
function clip(outline, distance) {
  const out = []
  for (const [i, p] of outline.entries()) {
    const q = outline[(i + 1) % outline.length], a = distance(...p), b = distance(...q)
    if (a >= 0) out.push(p)
    if (a * b < 0) out.push([0, 1].map(k => p[k] + (q[k] - p[k]) * a / (a - b)))
  }
  return out.filter((p, i) => {
    const q = out[(i + 1) % out.length]
    return Math.hypot(p[0] - q[0], p[1] - q[1]) > 1e-5
  })
}

// A diagonal timber, cut to the clear field between its posts and rails.
function strut([ax, ay], [bx, by], width, [x0, x1, y0, y1]) {
  const l = Math.hypot(bx - ax, by - ay), dx = (bx - ax) / l, dy = (by - ay) / l, w = width / 2
  const from = [ax - dx * width * 2, ay - dy * width * 2], to = [bx + dx * width * 2, by + dy * width * 2]
  let shape = [[from[0] + dy * w, from[1] - dx * w], [to[0] + dy * w, to[1] - dx * w],
    [to[0] - dy * w, to[1] + dx * w], [from[0] - dy * w, from[1] + dx * w]]
  for (const f of [x => x - x0, x => x1 - x, (x, y) => y - y0, (x, y) => y1 - y]) shape = clip(shape, f)
  return shape
}

const frame = (o, e, y, n) => ({ o, e, y, n })
const place = (f, x, y, d) => f.o.clone().addScaledVector(f.e, x).addScaledVector(f.y, y).addScaledVector(f.n, d)

// A flat piece with a convex, anticlockwise outline in the plane of its frame.
// `grain` runs along x, y, the thickness n or an angle in that plane.
function piece(model, role, material, color, f, outline, front, back, { grain = 'x', info = {}, tone = 1, loose = true } = {}) {
  const depth = grain === 'n', angle = grain === 'y' ? Math.PI / 2 : typeof grain === 'number' ? grain : 0
  const c = Math.cos(angle), s = Math.sin(angle), count = outline.length
  // Loose timbers start anywhere in the grain. Render runs on across a seam.
  const shift = loose ? random(model.plan.seed ^ model.plan.parts.length) * 2 : 0
  const mid = outline.reduce((m, p) => [m[0] + p[0] / count, m[1] + p[1] / count], [0, 0])
  return model.add(role, material, color, { from: xyz(place(f, ...mid, back)), to: xyz(place(f, ...mid, front)), ...info }, batch => {
    const uv = (x, y) => depth ? [x, y] : [x * c + y * s + shift, y * c - x * s]
    for (const [d, sign] of [[front, 1], [back, -1]]) {
      const n = f.n.clone().multiplyScalar(sign)
      const ids = outline.map(([x, y]) => batch.vertex(place(f, x, y, d), n, ...uv(x, y), tone))
      for (let i = 2; i < count; i++) batch.indices.push(ids[0], ids[sign > 0 ? i - 1 : i], ids[sign > 0 ? i : i - 1])
    }
    for (let i = 0; i < count; i++) {
      const p = outline[i], q = outline[(i + 1) % count], l = Math.hypot(q[0] - p[0], q[1] - p[1])
      const n = f.e.clone().multiplyScalar((q[1] - p[1]) / l).addScaledVector(f.y, (p[0] - q[0]) / l)
      const along = Math.abs((q[0] - p[0]) * c + (q[1] - p[1]) * s) > l * .5
      const map = ([x, y], d, run) => {
        if (depth) return [d + shift, run]
        const [g, h] = uv(x, y)
        return along ? [g, h + d] : [g + d, h]
      }
      batch.quad(...[[p, back, 0], [q, back, l], [q, front, l], [p, front, 0]]
        .map(([r, d, run]) => batch.vertex(place(f, ...r, d), n, ...map(r, d, run), tone * .96)))
    }
  })
}

// Bevel only the stout uprights and beams. Their edges catch the light.
function timber(model, role, color, a, b, width, height, across, info) {
  const bevel = ['pile', 'floor-beam', 'wall-post', 'wheel-bearer'].includes(role) ? .008 : 0
  return beam(model, role, 'wood', color, a, b, width, height, { across, info, bevel })
}

function substructure(model, s, f) {
  const { length, width, seed } = s
  const { u, v, at, ground, stations, rows, wheelBay, wheelAt, underY, joistTop, axleY } = f
  const R = s.wheelRadius, half = pileSize / 2, tieTop = axleY - gudgeon - .1
  const facing = frame(at(length, 0), u.clone().negate(), up, v.clone().negate())
  // Squared blocks close the bank side. Alternating depths leave a shadow at
  // each joint, without open slits or two faces in one plane.
  const columns = Math.max(3, Math.round(length / .8))
  for (let i = 0; i < columns; i++) {
    const x0 = length * i / columns, x1 = length * (i + 1) / columns, mid = length - (x0 + x1) / 2
    const base = Math.min(ground(mid, 0), ground(mid, .3), ground(length - x0, 0), ground(length - x1, 0)) - .3
    const courses = Math.max(1, Math.round((underY - base) / .34))
    for (let j = 0; j < courses; j++) piece(model, 'plinth-stone', 'stone', stone, facing,
      box(x0, x1, base + (underY - base) * j / courses, base + (underY - base) * (j + 1) / courses),
      .05 + ((i + j) % 2 ? .012 : 0) + .01 * random(seed + i * 31 + j), -.34,
      { tone: tones(seed, i * 17 + j, .11), info: { course: j, column: i } })
  }
  const piles = []
  for (const [row, t] of rows.entries()) for (const [i, x] of stations.entries()) {
    const y = ground(x, t), foot = at(x, t, y), low = underY - y < .5, embed = low ? .3 : .6
    const post = low
      ? beam(model, 'pad-stone', 'stone', stone, at(x, t, y - embed), at(x, t, underY), .42, .34, { across: u, info: { row, station: x } })
      : timber(model, 'pile', wet, at(x, t, y - embed), at(x, t, underY), pileSize, pileSize, u, { row, station: x, groundY: y })
    model.plan.footings.push({ id: post.id, position: xyz(foot), embed })
    piles.push({ id: post.id, row, bay: i, station: x, across: t, ground: xyz(foot), topY: underY, pile: !low })
  }
  const pile = (row, i) => piles[row * stations.length + i]
  const beams = [.12, ...rows]
  for (const [row, t] of beams.entries())
    timber(model, 'floor-beam', oak, at(0, t, underY + beamHeight / 2), at(length, t, underY + beamHeight / 2), .24, beamHeight, v, { row })

  // Ties run at bearer height, so the wheel sits in the same frame.
  const joined = (p, q) => p.pile && q.pile && Math.max(p.ground.y, q.ground.y,
    ground((p.station + q.station) / 2, (p.across + q.across) / 2)) < tieTop - .3
  function braced(p, q, plane, x0, x1, flip, tied, knees, across = false) {
    const h = underY - tieTop, bw = x1 - x0, field = [x0, x1, tieTop, underY]
    const add = (a, b, w, limits) => {
      const shape = strut(a, b, w, limits)
      if (shape.length > 2) piece(model, 'pile-brace', 'wood', oak, plane, shape, .06, -.06,
        { grain: Math.atan2(b[1] - a[1], b[0] - a[0]), info: { posts: [p.id, q.id] } })
    }
    // Only a joist lies above a cross frame. End that brace on the pile.
    if (across) return add([x0, tieTop], [x1, underY - .06], .14, [x0, x1, tieTop, underY + beamHeight])
    if (tied) add(...(flip ? [[x1, tieTop], [x0, underY]] : [[x0, tieTop], [x1, underY]]), .14, field)
    const run = Math.min(.6, bw * .36)
    const room = tied ? h * (1 - run / bw) > run + .3 : Math.min(underY - p.ground.y, underY - q.ground.y) > run + .35
    if (!room) return
    const reach = [x0, x1, underY - run - .3, underY]
    for (const left of [true, false]) if (knees || left !== flip)
      add(...(left ? [[x0, underY - run], [x0 + run, underY]] : [[x1 - run, underY], [x1, underY - run]]), .12, reach)
  }
  for (const [row, t] of rows.entries()) {
    const plane = frame(at(0, t), u, up, v), carries = row >= rows.length - 2
    for (let i = 0; i < stations.length - 1; i++) {
      const p = pile(row, i), q = pile(row, i + 1), seat = carries && i === wheelBay
      if (!p.pile || !q.pile) continue
      const tied = joined(p, q), x0 = p.station + half, x1 = q.station - half
      if (tied || seat) timber(model, seat ? 'wheel-bearer' : 'pile-tie', oak,
        at(x0, t, tieTop - .1), at(x1, t, tieTop - .1), .18, .2, v, { row, bay: i })
      braced(p, q, plane, x0, x1, i > wheelBay, tied && !seat, seat || !tied)
    }
  }
  // Cross frames stay outside the sweep of the wheel.
  for (let row = 0; row < rows.length - 1; row++) for (const [i, x] of stations.entries()) {
    const wheel = row === rows.length - 2
    if (wheel ? Math.abs(x - wheelAt) < R + .3 : i && i < stations.length - 1) continue
    const p = pile(row, i), q = pile(row + 1, i)
    if (!joined(p, q)) continue
    const t0 = p.across + half, t1 = q.across - half
    timber(model, 'pile-tie', oak, at(x, t0, tieTop - .1), at(x, t1, tieTop - .1), .18, .2, u, { row, station: x })
    braced(p, q, frame(at(x, 0), v, up, u.clone().negate()), t0, t1, false, true, false, true)
  }

  // Boards between the joists shut the bank side above the plinth.
  const joists = Math.max(3, Math.ceil(length / .85)), pitch = (length - .18) / joists
  for (let i = 0; i <= joists; i++) {
    const x = .09 + pitch * i, w = i % joists ? .14 : .18, next = i + 1 < joists ? .07 : .09
    timber(model, 'joist', oak, at(x, 0, joistTop - joistHeight / 2), at(x, width + .1, joistTop - joistHeight / 2), w, joistHeight, u, { station: x })
    if (i < joists) piece(model, 'joist-filler', 'wood', framing, facing,
      box(length - x - pitch + next, length - x - w / 2, joistTop - joistHeight, joistTop), -.03, -.07)
  }
  const plane = frame(at(0, 0), v, u, up)
  const boards = Math.round((width - 2 * wall) / .26)
  for (let i = 0; i < boards; i++) {
    const t = k => wall + (width - 2 * wall) * k / boards
    piece(model, 'floor-board', 'wood', plank, plane,
      box(t(i), t(i + 1), wall, length - wall), f.floorY, joistTop, { grain: 'y', tone: tones(seed, i + 400, .1) })
  }
  return piles
}

function wheel(model, s, f) {
  const { at, u, v, wheelAt, inner, front, axleY } = f
  const { wheelRadius: R, wheelWidth: W, paddles } = s, tc = (inner + front) / 2, half = W / 2
  const plane = frame(at(wheelAt, tc, axleY), u, up, v), ids = []
  const sense = s.waterSide === 'right' ? 1 : -1, turn = sense * s.wheelAngle * Math.PI / 180
  const spin = (outline, angle) => {
    const c = Math.cos(angle + turn), d = Math.sin(angle + turn)
    return outline.map(([x, y]) => [x * c - y * d, x * d + y * c])
  }
  const disc = (r, sides) => Array.from({ length: sides }, (_, i) => {
    const a = (i + .5) * 2 * Math.PI / sides
    return [r / Math.cos(Math.PI / sides) * Math.cos(a), r / Math.cos(Math.PI / sides) * Math.sin(a)]
  })
  const part = (role, material, color, outline, angle, d0, d1, options) =>
    ids.push(piece(model, role, material, color, plane, spin(outline, angle), d1, d0, options).id)
  // Radial outlines start on +X, so the grain only needs the same rotation.
  const reach = (front - inner) / 2 - pileSize / 2 - .04, shaft = .14
  part('wheel-shaft', 'wood', oak, disc(shaft, 12), 0, .06 - reach, reach - .06, { grain: 'n' })
  for (const side of [-1, 1]) {
    const hoop = [side * (reach - .06), side * reach].sort((a, b) => a - b)
    part('wheel-hoop', 'metal', iron, disc(shaft + .008, 12), 0, ...hoop)
    part('wheel-gudgeon', 'metal', iron, disc(gudgeon, 12), 0,
      ...[side * reach, side * (reach + .04 + pileSize)].sort((a, b) => a - b))
  }
  const depth = Math.min(.45, Math.max(.2, R * .3)), outer = R - depth, rim = outer - .11, step = 2 * Math.PI / paddles
  const rings = W > 1.3 ? [-1, 0, 1] : [-1, 1], offset = half - Math.min(.14, W * .2)
  for (const [ring, side] of rings.entries()) {
    const d = side * offset, chord = Math.cos(step / 2)
    for (let i = 0; i < 6; i++) part('wheel-arm', 'wood', plank, box(shaft, rim * chord, -.045, .045), i * Math.PI / 3,
      d - .03, d + .03, { grain: i * Math.PI / 3 + turn, info: { ring } })
    for (let i = 0; i < paddles; i++) {
      const corner = (r, a) => [r * Math.cos(a), r * Math.sin(a)]
      part('wheel-felloe', 'wood', oak, [corner(rim, -step / 2), corner(outer, -step / 2), corner(outer, step / 2), corner(rim, step / 2)],
        i * step, d - .04, d + .04, { grain: i * step + turn + Math.PI / 2, tone: tones(s.seed, i + ring * 40), info: { ring } })
      part('wheel-start', 'wood', oak, box(outer * chord, R - .05, -.035, .035), i * step,
        d - .035, d + .035, { grain: i * step + turn, info: { ring, paddle: i } })
    }
  }
  const tip = Math.sqrt(R * R - .07 ** 2)
  for (let i = 0; i < paddles; i++) part('wheel-paddle', 'wood', wet, box(outer + .02, tip, .035, .07), i * step,
    -half, half, { grain: 'n', tone: tones(s.seed, i + 90), info: { paddle: i } })

  // Each gudgeon rolls between two cheeks on a block above the bearer.
  for (const [i, t] of [inner, front].entries()) {
    const seat = frame(at(wheelAt, t, axleY), u, up, v)
    piece(model, 'wheel-block', 'wood', framing, seat, box(-.17, .17, -gudgeon - .1, -gudgeon), .09, -.09, { info: { end: i } })
    for (const side of [-1, 1]) piece(model, 'wheel-cheek', 'wood', framing, seat,
      side > 0 ? box(gudgeon + .004, .15, -gudgeon, .05) : box(-.15, -gudgeon - .004, -gudgeon, .05), .08, -.08, { info: { end: i, side } })
  }
  return { pivot: xyz(at(wheelAt, tc, axleY)), axis: xyz(v.clone().multiplyScalar(sense)), partIds: ids,
    angle: s.wheelAngle, radius: R, width: W, paddles, dip: f.dip,
    clearance: { floor: f.underY - axleY - R, posts: sideGap, bed: axleY - f.axleMin + .08 } }
}

// Split a run into bays no wider than `size`.
function divide(a, b, size) {
  const n = Math.max(1, Math.round((b - a) / size))
  return Array.from({ length: n + 1 }, (_, i) => a + (b - a) * i / n)
}

function house(model, s, f) {
  const { length, width, seed } = s, framed = s.walls === 'framed'
  const { at, u, v, floorY, joistTop, eaveY, inset, tan } = f, back = u.clone().negate(), out = v.clone().negate()
  const sillTop = joistTop + sillHeight, plate = eaveY - wall, stud = .16, depth = wall - inset
  const middle = -(wall + inset) / 2
  const doorWidth = 1.05, doorTop = floorY + 2.05
  const doorAt = length / 2, door = [doorAt - doorWidth / 2, doorAt + doorWidth / 2]
  const sides = [
    { id: 'river', plane: frame(at(0, width), u, up, v), run: length, corners: true },
    { id: 'bank', plane: frame(at(length, 0), back, up, out), run: length, corners: true, door },
    { id: 'start', plane: frame(at(0, 0), v, up, back), run: width },
    { id: 'end', plane: frame(at(length, width), out, up, u), run: width }
  ]
  for (const [index, side] of sides.entries()) {
    const { plane, run, corners } = side, edge = corners ? inset : wall, info = { wall: side.id }
    const line = (role, x0, x1, y, h, color = framing) => timber(model, role, color,
      place(plane, x0, y, middle), place(plane, x1, y, middle), depth, h, plane.n, info)
    const sills = side.door ? [[edge, side.door[0]], [side.door[1], run - edge]] : [[edge, run - edge]]
    for (const [x0, x1] of sills) line('wall-sill', x0, x1, joistTop + sillHeight / 2, sillHeight)
    line('wall-plate', edge, run - edge, plate + wall / 2, wall)

    // Studs, by their two faces. End walls lean on the corner posts.
    const first = corners ? [edge, wall] : [wall, wall], last = corners ? [run - wall, run - edge] : [run - wall, run - wall]
    const inside = (a, b) => divide(a, b, 1.3).slice(1, -1).map(x => [x - stud / 2, x + stud / 2])
    const studs = side.door ? [first, ...inside(wall / 2, side.door[0] - stud / 2), [side.door[0] - stud, side.door[0]],
      [side.door[1], side.door[1] + stud], ...inside(side.door[1] + stud / 2, run - wall / 2), last]
      : [first, ...inside(wall / 2, run - wall / 2), last]
    for (const [x0, x1] of studs) if (x1 > x0) timber(model, 'wall-post', framing,
      place(plane, (x0 + x1) / 2, sillTop, middle), place(plane, (x0 + x1) / 2, plate, middle), x1 - x0, depth, plane.e, info)

    const rail = sillTop + (plate - sillTop) * .46, holes = []
    const infill = (x0, x1, y0, y1) => piece(model, 'infill', 'stone', lime, plane, box(x0, x1, y0, y1), -.035, -.13,
      { info, tone: .97 + .05 * random(seed ^ index), loose: false })
    const fields = studs.slice(1).map(([x], i) => [studs[i][1], x])
    for (const [i, [x0, x1]] of fields.entries()) {
      if (side.door && x0 === side.door[0]) {
        line('wall-rail', x0, x1, doorTop + .07, .14)
        if (framed && plate - doorTop > .2) infill(x0, x1, doorTop + .14, plate)
        holes.push([x0, x1, -Infinity, doorTop])
        hangDoor(model, s, plane, x0, x1, floorY, doorTop, joistTop, inset)
        continue
      }
      line('wall-rail', x0, x1, rail, .14)
      const low = rail + .07, clear = x1 - x0, w = Math.min(.6, clear - .34), h = Math.min(.78, plate - low - .3)
      const lit = corners ? i % 2 === 1 : i === Math.floor((fields.length - 1) / 2) || fields.length === 4 && i === 2
      const window = lit && w > .28 && h > .35
      if (window) {
        const cx = (x0 + x1) / 2, y0 = low + (plate - low - h) * .45, hole = [cx - w / 2, cx + w / 2, y0, y0 + h]
        glaze(model, plane, hole, info, inset)
        if (framed) {
          infill(x0, hole[0], low, plate); infill(hole[1], x1, low, plate)
          infill(hole[0], hole[1], low, hole[2]); infill(hole[0], hole[1], hole[3], plate)
        } else holes.push(hole)
      }
      if (!framed) continue
      infill(x0, x1, sillTop, rail - .07)
      if (!window) infill(x0, x1, low, plate)
      // One long brace per corner passes behind the rail.
      if (i && i < fields.length - 1) continue
      const lean = i ? [[x0, plate], [x1, sillTop]] : [[x0, sillTop], [x1, plate]]
      for (const field of [[x0, x1, sillTop, rail - .07], ...(window ? [] : [[x0, x1, low, plate]])]) {
        const shape = strut(...lean, .15, field)
        if (shape.length > 2) piece(model, 'wall-brace', 'wood', framing, plane, shape, -.006, -.035,
          { grain: Math.atan2(lean[1][1] - lean[0][1], lean[1][0] - lean[0][0]), info })
      }
    }
    if (framed) continue
    const x0 = corners ? 0 : inset, top = corners ? eaveY - inset * tan - .006 : eaveY
    const cuts = [x0, ...holes.flatMap(h => [h[0], h[1]]), run - x0]
    let n = 0
    const clad = (a, b, low, high) => {
      const xs = divide(a, b, .25)
      for (let i = 1; i < xs.length; i++) piece(model, 'wall-board', 'wood', board, plane, box(xs[i - 1], xs[i], low, high),
        n && n % 2 ? -.014 : 0, -inset, { grain: 'y', tone: tones(seed, index * 211 + n++, .12), info })
    }
    for (let i = 1; i < cuts.length; i++) {
      const hole = i % 2 ? null : holes[i / 2 - 1]
      if (!hole) clad(cuts[i - 1], cuts[i], joistTop, top)
      else {
        if (hole[2] > joistTop) clad(hole[0], hole[1], joistTop, hole[2])
        clad(hole[0], hole[1], hole[3], top)
      }
    }
  }
  const pose = at(doorAt, 0, floorY)
  return { threshold: xyz(pose), direction: xyz(out), width: doorWidth, height: doorTop - floorY, station: doorAt }
}

function hangDoor(model, s, plane, x0, x1, floorY, top, joistTop, inset) {
  piece(model, 'door-threshold', 'wood', oak, plane, box(x0, x1, joistTop, floorY), 0, -wall)
  for (let i = 0; i < 4; i++) {
    const x = k => x0 + (x1 - x0) * k / 4
    piece(model, 'door-board', 'wood', board, plane, box(x(i), x(i + 1), floorY + .004, top), -.055 - (i % 2 ? .008 : 0) - inset, -.1 - inset,
      { grain: 'y', tone: tones(s.seed, i + 700, .1) })
  }
  for (const y of [floorY + .35, top - .4])
    piece(model, 'door-hinge', 'metal', iron, plane, box(x0 + .02, x0 + .78, y, y + .055), -.047 - inset, -.055 - inset)
  piece(model, 'door-handle', 'metal', iron, plane, box(x1 - .19, x1 - .13, floorY + .95, floorY + 1.12), -.025 - inset, -.055 - inset)
}

function glaze(model, plane, [x0, x1, y0, y1], info, inset) {
  const t = .065, a = x0 + t, b = x1 - t, low = y0 + t, high = y1 - t
  const put = (role, outline, front, back, grain, material = 'wood', color = framing) =>
    piece(model, role, material, color, plane, outline, front, back, { grain, info })
  put('window-frame', box(x0, x1, y0, low), .035, -.12, 'x')
  put('window-frame', box(x0, x1, high, y1), .02, -.12, 'x')
  put('window-frame', box(x0, a, low, high), .012, -.12, 'y')
  put('window-frame', box(b, x1, low, high), .012, -.12, 'y')
  put('window-pane', box(a, b, low, high), -.07, -.08, 'x', 'metal', glass)
  if (!model.full) return
  const mx = (a + b) / 2, my = low + (high - low) * .58
  put('window-bar', box(mx - .016, mx + .016, low, high), -.04, -.07, 'y')
  put('window-bar', box(a, mx - .016, my - .014, my + .014), -.044, -.07, 'x')
  put('window-bar', box(mx + .016, b, my - .014, my + .014), -.044, -.07, 'x')
}

function steps(model, s, f, door) {
  const { at, u, v, ground, floorY, stations } = f, x = door.station, tread = .3, start = -.062
  let count = 1, rise = floorY - ground(x, -.35)
  for (let i = 0; i < 6; i++) {
    count = Math.max(1, Math.ceil(rise / .19 - 1e-6))
    rise = floorY - ground(x, start - count * tread)
  }
  if (count > 40) throw new RangeError('The door stands too far above the bank. Raise the bank or lower the mill.')
  const plane = frame(at(x, 0), v.clone().negate(), up, u), riser = rise / count, half = .7
  for (let k = 1; k < count; k++) {
    const t0 = -start + (k - 1) * tread, t1 = t0 + tread, y = floorY - k * riser
    const base = Math.min(y - .05, ground(x, -t0), ground(x, -t1), ground(x - half, -t1), ground(x + half, -t1)) - .15
    const part = piece(model, 'door-step', 'stone', stone, plane, box(t0, t1, base, y), half, -half, { tone: tones(s.seed, k + 60, .07) })
    model.plan.surfaces.push({ id: part.id, role: 'step', below: y - base,
      points: [[-half, t0], [half, t0], [half, t1], [-half, t1]].map(([d, t]) => xyz(at(x + d, -t, y))) })
  }
  const foot = -start + (count - 1) * tread
  return { count: count - 1, riser, foot: xyz(at(x, -foot, ground(x, -foot))) }
}

function roof(model, s, f) {
  const { length, width, seed } = s, hipped = s.roof === 'hipped'
  const { at, u, v, tan, cos, eaves, verge, rafter, roofY, eaveY, inset, crownY } = f
  const back = u.clone().negate(), out = v.clone().negate(), run = length + 2 * verge, slope = (width / 2 + eaves) / cos
  const lift = roofY(-eaves), sin = Math.sin(f.pitch)
  // Local x follows the eave, y climbs the slope and n points at the sky.
  const fall = (o, e, inward) => frame(o, e, inward.clone().multiplyScalar(cos).addScaledVector(up, sin),
    e.clone().cross(inward.clone().multiplyScalar(cos).addScaledVector(up, sin)))
  const planes = [
    { id: 'river', inward: out, ...fall(at(-verge, width + eaves, lift), u, out), run },
    { id: 'bank', inward: v, ...fall(at(length + verge, -eaves, lift), back, v), run },
    ...hipped ? [{ id: 'start', inward: u, ...fall(at(-eaves, -eaves, lift), v, u), run: width + 2 * eaves },
      { id: 'end', inward: back, ...fall(at(length + eaves, width + eaves, lift), out, back), run: width + 2 * eaves }] : []
  ]
  const { freshShare: fresh, oldShare } = roofPalettes.clay, old = oldShare * .6
  let tiles = 0, courses = 0
  for (const [index, plane] of planes.entries()) {
    const { run: B } = plane, info = { slope: plane.id }
    const trim = (outline, gap) => hipped ? clip(clip(outline, (x, y) => x - y * cos - gap), (x, y) => B - x - y * cos - gap) : outline

    // Rafters, plumb at the eaves and at the ridge.
    const line = x => {
      const top = hipped ? Math.min(width / 2 + eaves, Math.min(x, B - x) - .15) : width / 2 + eaves
      const from = plane.o.clone().addScaledVector(plane.e, x), to = from.clone().addScaledVector(plane.inward, top)
      from.y = lift - rafter / 2; to.y = lift + top * tan - rafter / 2
      return top > eaves + .3 && member(model, 'rafter', 'wood', oak, [from, to].map(center => ({ center, across: plane.e, vertical: up })),
        .11, rafter, { info, bevel: 0 })
    }
    const a = verge + .11 + inset, stations = divide(a, B - a, .95)
    if (hipped && index < 2) stations.push((width / 2) + eaves, B - width / 2 - eaves)
    const set = hipped ? stations.filter((x, i, all) => all.findIndex(y => Math.abs(x - y) < .3) === i) : [.06, ...stations, B - .06]
    set.sort((x, y) => x - y)
    for (const x of set) line(x)
    // Short boards close the wall top between the rafters.
    const inside = set.filter(x => x > verge + inset && x < B - verge - inset)
    for (let i = 1; i < inside.length; i++) piece(model, 'eave-board', 'wood', plank,
      frame(plane.o.clone().addScaledVector(plane.inward, eaves).setY(0), plane.e, up, plane.inward.clone().negate()),
      box(inside[i - 1] + .056, inside[i] - .056, eaveY, roofY(inset + .05) - .004), -.05 - inset, -.08 - inset, { info })

    piece(model, 'roof-cover', 'wood', shade, plane, trim(box(0, B, 0, slope), 0), skin, 0, { info })
    // Plain tiles: each course laps the head of the one below.
    const over = .045, rows = Math.max(4, Math.round((slope + over) / .29)), gauge = (slope + over) / rows
    const columns = Math.max(4, Math.round(B / .235)), pitch = B / columns
    courses = Math.max(courses, rows)
    const size = 8, high = .05, head = .024
    for (let j = 0; j < rows; j++) {
      const y0 = j * gauge - over, y1 = y0 + gauge, shift = j % 2 / 2
      for (let k = 0; k < columns + 1; k += size) {
        const laid = []
        const lay = (from, to, n) => {
          const outline = trim(box(Math.max(0, from), Math.min(B, to), y0, y1), .02)
          if (outline.length > 2) laid.push([outline, n])
        }
        if (model.full) for (let i = k; i < Math.min(columns + 1, k + size); i++) {
          const x = (i - shift) * pitch
          if (x + pitch > .03 && x < B - .03) lay(x + .003, x + pitch - .003, index * 7001 + j * 131 + i)
        } else lay((k - shift) * pitch, (Math.min(columns + 1, k + size) - shift) * pitch, index * 7001 + j * 131 + k)
        if (!laid.length) continue
        tiles += laid.length
        const level = y => skin + head + (high - head) * (1 - (y - y0) / gauge)
        model.add('roof-tile', 'roof', roofPalettes.clay.base[0], { ...info, course: j, tiles: laid.length, from: xyz(place(plane, ...laid[0][0][0], skin)) }, batch => {
          for (const [outline, n] of laid) {
            const pick = random(seed ^ Math.imul(n + 3, 6151)), set = pick < fresh ? 'fresh' : pick < fresh + old ? 'old' : 'base'
            const tone = tones(seed, n, .07), colors = roofPalettes.clay[set]
            batch.tint.set(colors[Math.floor(random(n ^ seed + 77) * colors.length)])
            const top = outline.map(([x, y]) => place(plane, x, y, level(y)))
            const normal = top[1].clone().sub(top[0]).cross(top.at(-1).clone().sub(top[0])).normalize()
            const ids = top.map((p, i) => batch.vertex(p, normal, ...outline[i], tone))
            for (let i = 2; i < ids.length; i++) batch.indices.push(ids[0], ids[i - 1], ids[i])
            for (const [i, p] of outline.entries()) {
              const q = outline[(i + 1) % outline.length]
              // Only the butt shows. Neighbours, verges and hips hide the rest.
              if (Math.max(p[1], q[1]) > y0 + 1e-6) continue
              const floor = skin + (j ? .012 : 0)
              const l = Math.hypot(q[0] - p[0], q[1] - p[1])
              const side = plane.e.clone().multiplyScalar((q[1] - p[1]) / l).addScaledVector(plane.y, (p[0] - q[0]) / l)
              const base = [p, q].map(([x, y]) => place(plane, x, y, floor))
              const v0 = batch.vertex(base[0], side, 0, 0, tone * .7), v1 = batch.vertex(base[1], side, l, 0, tone * .7)
              const v2 = batch.vertex(top[(i + 1) % top.length], side, l, high, tone * .85), v3 = batch.vertex(top[i], side, 0, high, tone * .85)
              batch.quad(v0, v1, v2, v3)
            }
          }
        })
      }
    }
  }
  const tileTop = (skin + .046) / cos
  // Saddle tiles straddle an edge, `drop` metres down per metre sideways.
  function caps(role, a, b, across, drop) {
    const l = a.distanceTo(b), n = Math.max(1, Math.round(l / .45)), profile = model.full ? [-1, -.55, 0, .55, 1] : [-1, 0, 1]
    const reach = .16, thickness = .03
    for (let i = 0; i < n; i++) {
      const ring = (k, raise, sink) => profile.map(q => a.clone().lerp(b, k).addScaledVector(across, q * reach)
        .addScaledVector(up, raise - sink - drop * reach * (.55 * Math.abs(q) + .45 * q * q)))
      const p = ring(i / n, .016, 0), q = ring((i + 1) / n, .001, 0), r = ring(i / n, .016, thickness), t = ring((i + 1) / n, .001, thickness)
      const tone = tones(seed, i + 900, .1), axis = b.clone().sub(a).normalize()
      model.add(role, 'roof', roofPalettes.clay.base[i % 6], { from: xyz(p[profile.length >> 1]), to: xyz(q[profile.length >> 1]), course: i }, batch => {
        const quad = (w, x, y, z, shade = 1) => {
          const m = x.clone().sub(w).cross(z.clone().sub(w)).normalize()
          batch.quad(batch.vertex(w, m, 0, 0, tone * shade), batch.vertex(x, m, .4, 0, tone * shade),
            batch.vertex(y, m, .4, .1, tone * shade), batch.vertex(z, m, 0, .1, tone * shade))
        }
        // Orient every strip from the actual ridge direction.
        const flip = axis.clone().cross(across).y > 0
        const strip = (w, x, y, z, shade) => flip ? quad(w, x, y, z, shade) : quad(z, y, x, w, shade)
        const last = profile.length - 1
        for (let j = 0; j < last; j++) {
          strip(p[j], q[j], q[j + 1], p[j + 1])
          strip(p[j], p[j + 1], r[j + 1], r[j], .8)
          // The next saddle covers every other tail.
          if (i === n - 1) strip(q[j + 1], q[j], t[j], t[j + 1], .8)
        }
        strip(r[0], t[0], q[0], p[0], .85)
        strip(p[last], q[last], t[last], r[last], .85)
      })
    }
  }
  const crest = crownY + tileTop + .035, end = hipped ? width / 2 : -verge - .045, hood = hipped ? .05 : 0
  caps('ridge-cap', at(end - hood, width / 2, crest), at(length - end + hood, width / 2, crest), v, tan)
  if (hipped) for (const far of [0, 1]) for (const side of [-1, 1]) {
    const x = far ? length : 0, sign = far ? 1 : -1
    const corner = at(x + sign * eaves, width / 2 + side * (width / 2 + eaves), lift + tileTop + .03)
    const peak = at(x - sign * width / 2, width / 2, crest - .02)
    const across = up.clone().cross(peak.clone().sub(corner)).normalize()
    caps('hip-cap', corner.clone().lerp(peak, .004), peak, across, tan / Math.SQRT2)
    // The hip rafter stays below both slopes over its full thickness.
    const sink = up.clone().multiplyScalar(-tileTop - .03 - .055 * tan / Math.SQRT2 - .1)
    timber(model, 'hip-rafter', oak, corner.clone().lerp(peak, .012).add(sink), corner.clone().lerp(peak, .96).add(sink), .1, .15, across, { side, end: far })
  }
  else for (const far of [0, 1]) {
    const plane = far ? frame(at(length, width), out, up, u) : frame(at(0, 0), v, up, back)
    const top = [(x, y) => roofY(x) - .004 - y, (x, y) => roofY(width - x) - .004 - y]
    const xs = divide(inset, width - inset, .25)
    if (inset) { xs.unshift(0); xs.push(width) }
    for (let i = 1; i < xs.length; i++) {
      // The outermost strips also cover the ends of the long wall boards.
      const edge = inset && (i === 1 || i === xs.length - 1)
      let shape = box(xs[i - 1], xs[i], edge ? eaveY - inset * tan - .006 : eaveY, crownY + 1)
      for (const limit of top) shape = clip(shape, limit)
      piece(model, 'gable-board', 'wood', board, plane, shape, i % 2 ? 0 : -.014, -.045,
        { grain: 'y', tone: tones(seed, far * 300 + i, .12), info: { end: far } })
    }
    for (const t of [(wall + inset) / 2, width - (wall + inset) / 2]) timber(model, 'plate-end', framing,
      place(plane, t, eaveY - wall / 2, .001), place(plane, t, eaveY - wall / 2, verge - .012), wall - inset, wall, plane.e, { end: far })
    for (const left of [true, false]) {
      const x = left ? -eaves - .03 : width + eaves + .03, y = roofY(-eaves - .03), low = -rafter - .02, high = tileTop + .012
      const shape = left ? [[x, y + low], [width / 2, crownY + low], [width / 2, crownY + high], [x, y + high]]
        : [[width / 2, crownY + low], [x, y + low], [x, y + high], [width / 2, crownY + high]]
      piece(model, 'verge-board', 'wood', plank, plane, shape, verge + .035, verge, { grain: left ? f.pitch : -f.pitch, info: { end: far } })
    }
  }
  return { shape: s.roof, pitch: s.roofPitch, overhang: eaves, courses, tiles }
}

export function buildWaterMill(kind, points, options = {}, heightAt = () => 0, site) {
  const s = settings(kind, points, options, heightAt)
  const f = measure(s, site?.water)
  const { length, width } = s
  const model = new Assembly({ kind, anchors: points, closed: false, axisLength: length, seed: s.seed, detail: s.detail,
    width, deckY: f.floorY, parts: [], footings: [], connectors: [], surfaces: [], waterMill: null })
  const piles = substructure(model, s, f), turning = wheel(model, s, f)
  const door = house(model, s, f), stoop = steps(model, s, f, door), cover = roof(model, s, f)
  const { plan } = model
  plan.surfaces.push({ id: 'mill-floor', role: 'floor', below: floorDepth,
    points: [[wall, wall], [length - wall, wall], [length - wall, width - wall], [wall, width - wall]].map(([x, t]) => xyz(f.at(x, t, f.floorY))) })
  plan.connectors.push({ id: 'door', position: door.threshold, direction: door.direction, width: door.width,
    clearHeight: door.height, role: 'mill-entrance' })
  plan.waterMill = { length, width, floorY: f.floorY, underY: f.underY, eaveY: f.eaveY, crownY: f.crownY, waterY: f.waterY,
    clearance: f.underY - f.waterY, waterSide: s.waterSide, walls: s.walls, bayCount: f.bays, roof: cover,
    piles: piles.filter(p => p.pile).map(({ id, row, station, ground, topY }) => ({ id, row, station, ground, topY })),
    door: { threshold: door.threshold, direction: door.direction, width: door.width, height: door.height, steps: stoop.count,
      riser: stoop.riser, foot: stoop.foot }, wheel: turning }
  return model.compile()
}
