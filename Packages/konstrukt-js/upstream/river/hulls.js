import { along, lerp, member, strand, tau, up, xyz } from '../crossings/geometry.js'
import { box, frame, piece, tones } from '../workshop/mill-parts.js'
import { bar, eye, face, heart, oak, plank, rope, tar, timber, wear } from './parts.js'

// Half breadths at the sheer. A full afterbody carries the grinding gear.
// Similar horizontal sections give planar strakes and an exact displacement
// integral, including the rake at the stem and the transom.
const stations = [[-.5,.083],[-.455,.405],[-.39,.704],[-.30,.9],[-.18,.974],
  [0,1],[.22,1],[.38,.985],[.465,.949],[.5,.87]]
const sides = [-1, 1]
const lid = .065

export function floatHull(f, house, waterY, mass) {
  const length = f.length * (house ? 1 : 11.6 / 13), beam = house ? 5.65 : 2
  const depth = house ? 1.32 : 1.16, center = house ? 0 : 9.41, id = house ? 'house' : 'outrigger'
  const table = stations.map(([x, w]) => [length * x, w * beam * .5])
  let area = 0
  for (let i = 1; i < table.length; i++) {
    const [x0, b0] = table[i - 1], [x1, b1] = table[i]
    area += (x1 - x0) * (b0 + b1)
  }
  const chine = house ? .84 : .78, rate = (1 - chine) / depth
  const scale = Math.cbrt(chine ** 3 + 3 * rate * mass / (1000 * area))
  const draught = (scale - chine) / rate
  if (draught < .32 || draught > depth - .32) throw new RangeError('Check the ' + id + ' mass and length for a safe freeboard.')
  const keelY = waterY - draught, sheerY = keelY + depth, deckY = sheerY + lid
  const section = (x, z, y) => {
    const k = chine + rate * (y - keelY)
    return f.at(x * k, center + z * k, y)
  }
  const outline = y => sides.flatMap(side => (side < 0 ? table : table.slice().reverse())
    .map(([x, w]) => xyz(section(x, w * side, y))))
  const waterline = outline(waterY)
  waterline.push({ ...waterline[0] })
  const data = { id, mass, length, beam, draught, depth, deckY, keelY, freeboard: deckY - waterY,
    displacement: mass / 1000, waterplaneArea: area * scale ** 2, waterline,
    outline: outline(sheerY).map(p => ({ ...p, y: deckY })), bottom: outline(keelY) }
  return { data, center, section, table, sheerY }
}

export function plankHull(m, f, hull, waterY) {
  const { table, center, section, sheerY, data } = hull
  const { id, keelY, deckY, length } = data, { at, u, v } = f, seed = m.plan.seed
  const hullInfo = { hull: id }
  const end = table.length - 1
  const rim = [...table.map(([x, w]) => [x, -w]), ...table.slice().reverse()]
  const courses = m.full ? 7 : 2
  const lines = [keelY, waterY, waterY + .083, sheerY]
  if (m.full) for (let j = 1; j < courses; j++) {
    const y = keelY + (sheerY - keelY) * j / courses
    if (Math.abs(y - waterY - .04) > .09) lines.push(y)
  }
  lines.sort((a, b) => a - b)
  for (let j = 1; j < lines.length; j++) {
    const a = lines[j - 1], b = lines[j]
    const wet = a < waterY + .08
    m.add('hull-strake', 'wood', wet ? a < waterY ? 0x463b32 : 0x4c4433 : oak,
      { ...hullInfo, course: j, from: xyz(section(...rim[0], a)), to: xyz(section(...rim[end], b)) }, batch => {
        for (const [k, p] of rim.entries()) {
          const q = rim[(k + 1) % rim.length]
          const P = section(...p, a), Q = section(...q, a)
          const normal = along(P, Q).cross(up).negate()
          const color = tones(seed + j * 53, k, .1)
          const panel = (lo, hi, tint) => face(batch, [section(...p, lo), section(...q, lo),
            section(...q, hi), section(...p, hi)], normal, tint)
          if (m.full) panel(a, a + .009, .39)
          panel(a + (m.full ? .009 : 0), b, color)
        }
      })
  }
  m.add('bottom-planking', 'wood', tar, hullInfo, batch =>
    face(batch, rim.map(p => section(...p, keelY)), up.clone().negate(), .8, u))

  // Trapezoidal boards at the changes of beam. The joint at each station
  // is a single shared edge all the way from gunwale to gunwale.
  const floor = frame(at(0, center), u, v, up.clone().negate())
  for (let i = 1; i <= end; i++) {
    const [x, w] = table[i - 1], [X, W] = table[i]
    const n = m.full ? Math.ceil((X - x) / .245) : 1
    for (let j = 0; j < n; j++) {
      const t = j / n, d = (j + 1) / n
      const a = x + t * (X - x), b = x + d * (X - x), left = w + t * (W - w), right = w + d * (W - w)
      const seam = m.full ? .007 : 0
      const nose = right - seam * (W - w) / (X - x)
      const board = [[a, -left], [b - seam, -nose], [b - seam, nose], [a, left]]
      if (m.full) {
        piece(m, 'caulking', 'wood', tar, floor, [[b - seam, -nose], [b, -right], [b, right], [b - seam, nose]],
          -sheerY, .002 - deckY, { grain: 'y', info: hullInfo })
        if ((left + right) / 2 > .26) for (const sign of sides) {
          const pin = at((a + b) / 2, center + sign * ((left + right) / 2 - .162), deckY)
          bar(m, 'deck-plug', pin, pin.clone().addScaledVector(up, .003), .029, 'wood', heart, hullInfo, 6)
        }
      }
      piece(m, 'deck-board', 'wood', plank, floor, board, -sheerY, -deckY,
        { grain: 'y', info: hullInfo, tone: tones(seed + i * 19, j, .16) })
    }
  }

  for (const sign of sides) {
    // All the wales are sawn on the bisectors, including at the stem.
    const corners = table.map(([x, w]) => section(x, sign * w, sheerY - .084))
    const sections = corners.map((p, i) => {
      const dir = k => along(corners[k], corners[k + 1])
      const a = dir(Math.max(0, i - 1)), b = dir(Math.min(end - 1, i))
      const across = a.clone().add(b).normalize().cross(up)
      across.divideScalar(across.dot(a.clone().cross(up)))
      return { center: p.clone().addScaledVector(across, sign * .048), across }
    })
    member(m, 'rubbing-wale', 'wood', heart, sections, .107, .135, { info: hullInfo })
    // Raised washboards leave a break for the gangway and the two ties.
    const inset = (x, y) => {
      const i = Math.max(1, table.findIndex(([s]) => x <= s + 1e-8))
      const [a, A] = table[i - 1], [b, B] = table[i]
      return at(x, center + sign * (A + (B - A) * (x - a) / (b - a) - .056), y)
    }
    // Set the rails back from the narrow stem. Each end still has
    // sufficient beam for the full gunwale and the opposite cut.
    const a = -length / 2 + (id === 'house' ? .087 : .19), b = length / 2
    const runs = id === 'house' && sign < 0 ? [[a, -1.95], [-.42, b]] :
      (id === 'house') === (sign > 0) ? [[a, -4.06], [-3.19, 3.19], [4.06, b]] : [[a, b]]
    for (const [x0, x1] of runs) {
      const chain = [x0, ...table.map(([x]) => x).filter(x => x > x0 + .008 && x < x1 - .008), x1]
      const path = chain.map(x => inset(x, deckY + .079))
      const cut = path.map((p, i) => {
        const alongAt = j => along(path[j], path[j + 1])
        const from = alongAt(Math.max(0, i - 1)), to = alongAt(Math.min(path.length - 2, i))
        const across = from.clone().add(to).normalize().cross(up)
        return { center: p, across: across.divideScalar(across.dot(from.cross(up))) }
      })
      member(m, 'washboard', 'wood', oak, cut, .078, .158, { info: hullInfo })
      if (m.full) member(m, 'gunwale', 'wood', wear, cut.map(s =>
        ({ ...s, center: s.center.clone().addScaledVector(up, .1) })), .1, .042, { info: hullInfo })
    }
    for (const [i, p] of corners.entries()) {
      if (!m.full) continue
      const side = sections[i].across, pin = k => p.clone().addScaledVector(side, k * sign)
      bar(m, 'wale-nail', pin(.099), pin(.117), .043)
      if (i > 0 && i < end) {
        const [x, w] = table[i]
        const a = section(x, sign * w, waterY + .096), b = section(x, sign * w, sheerY - .152)
        if (b.y > a.y + .09) timber(m, 'hull-rib', a, b, .077, .042, u, heart, hullInfo)
      }
    }
  }
  // Lay the stem along the actual rake. Dividing the bow moulding
  // at this timber leaves the plank ends clear of the iron shackle.
  const half = id === 'house' ? .077 : .056
  for (const sign of sides) {
    const [x, w] = table[sign < 0 ? 0 : end]
    const width = w + .047, rim = z => at(x + sign * .033, center + z, deckY - .034)
    const cuts = sign < 0 ? [[-width, -half], [half, width]] : [[-width, width]]
    for (const [a, b] of cuts)
      timber(m, 'transom-cap', rim(a), rim(b), .066, .061, u, heart, hullInfo)
  }
  const station = y => section(table[0][0], 0, y).sub(at(0, center)).dot(u)
  const lo = keelY + .02, hi = deckY + .36, a = station(lo), b = station(hi)
  const shape = [[a - .19, lo], [a, lo], [b, hi], [b - .19, hi]]
  const stem = piece(m, 'stem', 'wood', heart, frame(at(0, center), u, up, v), shape, half, -half,
    { grain: Math.atan2(hi - lo, b - a), info: hullInfo })
  const head = at(station(hi - .177) - .19, center, hi)
  for (const sign of sides) {
    const pt = (x, y) => at(x, center + sign * .225, y)
    timber(m, 'bow-bitt', pt(-length / 2 + .75, deckY), pt(-length / 2 + .75, deckY + .51), .134, .134, v, oak)
    if (m.full) bar(m, 'bitt-pin', pt(-length / 2 + .6, deckY + .4), pt(-length / 2 + .9, deckY + .4), .046)
  }
  if (m.full) {
    // Belay between the two bitts, with each successive turn above the last.
    const turns = []
    for (let j = 0; j <= 48; j++) {
      const a = tau * j / 16, side = Math.cos(a) < 0 ? -1 : 1
      turns.push(at(-length / 2 + .75 + .108 * Math.sin(a),
        center + .225 * side + .108 * Math.cos(a), deckY + .182 + j * .00263))
    }
    strand(m, 'bitt-lashing', rope, turns, .039, { sides: 6 })
    if (id === 'house') {
      // A low coaming and battened lift cover give access to the hold.
      const hatch = frame(at(length / 2 - 1.04, center + .06, deckY), u, v, up.clone().negate())
      piece(m, 'coaming', 'wood', heart, hatch, box(-.57, .57, -.827, .827), 0, -.119)
      for (let j = 0; j < 5; j++) piece(m, 'hatch-board', 'wood', plank, hatch,
        box(-.55 + .22 * j, -.331 + .22 * j, -.801, .801), -.119, -.162, { grain: 'y', tone: tones(seed, j) })
      for (const sign of sides) {
        const z = sign * .574
        piece(m, 'hatch-strap', 'metal', tar, hatch, box(-.55, .55, z - .04, z + .04), -.162, -.173)
        const h = at(length / 2 - 1.04, center + .06 + z, deckY + .186)
        bar(m, 'hatch-stud', h.clone().addScaledVector(up, -.014), h.clone().addScaledVector(up, .028), .041)
        eye(m, 'hatch-lift', h.clone().addScaledVector(v, .073), u, v, .076, .022)
      }
    }
  }
  return { head, stem: stem.id }
}

// Mooring chain falls from a shackle on the stem to a stock anchor.
// Its upstream end stays in the bed when the river rises.
export function moor(m, f, hull, bow, bed) {
  const { at, u, v } = f, x = -hull.data.length / 2 - 5.4, z = hull.center
  const y = bed(x - .46, z), root = at(x - .46, z, y), anchor = at(x + .37, z, y + .33)
  const shank = bar(m, 'anchor-shank', at(x - .46, z, y - .12), anchor, .102)
  m.plan.footings.push({ id: shank.id, position: xyz(root), embed: root.y - shank.from.y })
  bar(m, 'anchor-stock', at(x + .216, z - .48, y + .244), at(x + .216, z + .48, y + .244), .098, 'wood', tar)
  for (const sign of sides) {
    const fluke = at(x - .29, z + sign * .36, y + .08)
    bar(m, 'anchor-arm', at(x - .46, z, y - .12), fluke, .069)
    bar(m, 'anchor-fluke', fluke, at(x - .17, z + sign * .41, y + .18), .112)
  }
  const fairlead = bow.head.clone().addScaledVector(u, -.112).addScaledVector(up, -.177)
  bar(m, 'stem-bolt', fairlead.clone().addScaledVector(u, .075), fairlead.clone().addScaledVector(u, .225), .052)
  eye(m, 'bow-shackle', fairlead, u, up, .09, .036)
  eye(m, 'anchor-shackle', anchor, u, up, .091, .037)
  const start = m.plan.parts.length, dist = anchor.distanceTo(fairlead)
  // Both shackles lie in the same plane. An odd number of links lets
  // the first and last run transversely through their eyes.
  const n = m.full ? 2 * Math.round((dist / .175 - 1) / 2) + 1 : 1
  const alongChain = t => lerp(anchor, fairlead, t).addScaledVector(up, -.95 * t * (1 - t))
  if (m.full) {
    for (let i = 0; i < n; i++) {
      const a = alongChain(i / n), b = alongChain((i + 1) / n), axis = along(a, b)
      eye(m, 'chain-link', a.clone().lerp(b, .5), axis, i % 2 ? axis.clone().cross(v) : v,
        .049, .022, a.distanceTo(b) / 2 + .012)
    }
  } else bar(m, 'chain', anchor, fairlead, .06)
  return { anchor: xyz(anchor), fairlead: xyz(fairlead), hull: hull.data.id, stem: bow.stem,
    partIds: m.plan.parts.slice(start).map(p => p.id) }
}
