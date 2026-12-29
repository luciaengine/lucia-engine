import { along, beam, member, strand, up, vec, xyz } from './geometry.js'
import { wrap } from './ropes.js'
import { masonryBridge } from './masonry.js'
import { deckClearance } from '../terrain/site.js'

const cedar = 0xc28b52, oak = 0x996238, walnut = 0x713e28
const brass = 0xb28e50, iron = 0x354244, hemp = 0xc69e67, tarred = 0x68513a
const signs = [-1, 1]
const times = (count, f) => Array.from({ length: count + 1 }, (_, i) => f(i / count, i))

// A horizontal cross-section locates the deck, cable seats and framing alike.
// End elevations are absolute. Terrain may limit the sag but never moves a
// connector that was explicitly positioned by the host.
function bridgeSite(model, site, o, suspended) {
  const { plan } = model
  const { frame, length, ground, at } = site
  if (site.closed) throw new RangeError('A bridge needs two different landings. Open the path.')
  const thick = suspended ? .065 : .055
  const landings = [0, length].map((s, i) => {
    const { center, forward } = frame(s)
    const target = i ? o.endY : o.startY
    const elevation = target ?? Math.max(...[-.5, 0, .5].map(t => ground(at(s, t * o.width)))) + o.deckRise
    const point = vec(center.x, elevation, center.z)
    const connector = {
      id: i ? 'end' : 'start', position: xyz(point), direction: xyz(forward.multiplyScalar(i ? 1 : -1)),
      width: o.width
    }
    plan.connectors.push(connector)
    return { s, external: target !== undefined, elevation, connector }
  })
  const baseline = s => landings[0].elevation + (landings[1].elevation - landings[0].elevation) * s / length
  const weight = s => 4 * (s / length) * (1 - s / length)
  const rise = Math.min(o.rise ?? 0, length * .25)
  let sag = Math.min(o.sag ?? 0, length * .18)
  const checks = Math.max(12, Math.ceil(length / .25))
  for (let i = 1; suspended && i < checks; i++) {
    const s = i / checks * length
    const grade = Math.max(...[-.5, 0, .5].map(t => ground(at(s, o.width * t))))
    sag = Math.min(sag, Math.max(0, (baseline(s) - grade - thick - .19) / weight(s)))
  }
  const elevation = s => baseline(s) + weight(s) * (suspended ? -sag : rise)
  function point(s, offset, delta = 0) {
    const p = at(s, offset)
    return vec(p.x, elevation(s) + delta, p.z)
  }
  const stations = (a, b, step) => times(Math.max(1, Math.ceil((b - a) / step)), t => a + (b - a) * t)
  const section = (s, offset, delta) => ({ center: point(s, offset, delta), across: frame(s).across })
  const course = (a, b, offset, delta) => stations(a, b, model.full ? .16 : .35).map(s => section(s, offset, delta))
  const count = Math.max(2, Math.round((length + o.gap) / (o.plankWidth + o.gap)))
  // Reserve room for the stringers or the suspended deck's cross-bearers.
  const below = thick + (suspended ? .18 : Math.min(.255, Math.max(.145, length * .028)) + .035)
  const pitch = (length + o.gap) / count, half = o.width / 2
  const boards = Array.from({length:count}, (_,i) => {
    const a = i * pitch, b = i === count - 1 ? length : (i + 1) * pitch - o.gap
    const points = [point(a,-half), point(b,-half), point(b,half), point(a,half)].map(xyz)
    return { a, b, points, below, joint:i>0 }
  })
  if (site.terrain) {
    plan.clearance = deckClearance(site.terrain, boards, o, below, true)
    const {lift} = plan.clearance
    for (const landing of landings) {
      landing.elevation += lift
      landing.connector.position.y = landing.elevation
    }
    for (const board of boards) for (const p of board.points) p.y += lift
  }
  plan.profile = { startY: landings[0].elevation, endY: landings[1].elevation, ...(suspended ? { sag } : { rise }) }
  return { ...site, thick, point, course, section, stations, elevation, baseline, weight, landings, boards }
}

function decking(model, site, o) {
  const { thick, section } = site
  for (const { a, b, points, joint, below } of site.boards) {
    const sections = [section(a, 0, -thick / 2), section(b, 0, -thick / 2)]
    const board = member(model, 'plank', 'wood', cedar, sections, o.width, thick, {
      grainAcross: true, bevel: .004, info: { stationStart: a, stationEnd: b }
    })
    model.plan.surfaces.push({ id:board.id, role:'deck', points, joint, below })
  }
}

// A stepped timber cap and a bronze collar leave the post end grain protected.
function cap(model, center, across, size) {
  const pad = (role, level, height, width, material, color) => {
    const a = center.clone().addScaledVector(up, level)
    beam(model, role, material, color, a, a.clone().addScaledVector(up, height),
      width, width, { across, bevel: .01 })
  }
  if (model.full) pad('post-collar', -.044, .049, size + .009, 'metal', iron)
  pad('post-cap', -.003, .037, size + .036, 'wood', oak)
  if (model.full) pad('finial', .032, .027, size + .01, 'metal', brass)
}

function archGuard(model, site, o, side, posts) {
  const { point, course, frame } = site
  const height = o.railingHeight
  const inset = site.landings.some(l => l.external) ? .071 : .053
  const offset = side * (o.width / 2 - inset)
  for (const [i, s] of posts.entries()) {
    const end = i === 0 || i === posts.length - 1
    const size = end ? .148 : .112
    const { across } = frame(s)
    const crown = point(s, offset, height + (end ? .13 : .055))
    const post = beam(model, 'guard-post', 'wood', walnut, point(s, offset, -.145), crown, size, size,
      { across, info: { station: s } })
    cap(model, crown, across, size)
    if (model.full) {
      const pin = point(s, offset, -.073)
      strand(model, 'bolt', brass, [.36, .60].map(k => pin.clone().addScaledVector(across, k * size * side)),
        .043, { stripe: false, material: 'metal', sides: 8, info: { post: post.id } })
    }
    if (i === 0) continue
    // Both rails enter the post by 18 mm. Their hidden end faces stay
    // separate, even where an outgoing run changes direction at the post.
    const a = posts[i - 1] + (i === 1 ? .074 : .056) - .018
    const b = s - size / 2 + .018
    member(model, 'handrail', 'wood', oak, course(a, b, offset, height - .047), .115, .094, { bevel: .014 })
    member(model, 'lower-rail', 'wood', walnut, course(a, b, offset, .17), .074, .088)
    const count = Math.max(2, Math.round((b - a) / .245))
    for (let k = 1; k < count; k++) {
      const station = a + (b - a) * k / count
      beam(model, 'baluster', 'wood', oak, point(station, offset, .192), point(station, offset, height - .071),
        .047, .052, { across: frame(station).across, bevel: .003 })
    }
  }
}

function arch(model, site, o) {
  const { length, thick, course, point, frame, landings, ground } = site
  const depth = Math.max(.145, Math.min(.255, length * .028))
  const inset = Math.min(.085, length * .12)
  // Step the end grain back under the landing plank, one reveal per layer.
  const reveal = Math.min(.012, inset * .2)
  const gaps = Math.max(1, Math.ceil((o.width - .20) / 1.32))
  // Continuous bent stringers and their laminated lower edge.
  const offsets = times(gaps, t => (t - .5) * (o.width - .20))
  for (const offset of offsets) {
    member(model, 'arch-rib', 'wood', walnut, course(reveal, length - reveal, offset, -thick - depth / 2 + .005), .162, depth)
    if (model.full) {
      member(model, 'lamination', 'wood', oak, course(2 * reveal, length - 2 * reveal, offset, -thick - depth + .009), .169, .035)
    }
    for (const landing of landings) {
      if (landing.external) continue
      const station = landing.s === 0 ? inset : length - inset
      const contact = point(station, offset, -thick - depth + .017)
      const y = ground(contact)
      const from = vec(contact.x, Math.min(y - .14, contact.y - .095), contact.z)
      const footing = beam(model, 'abutment', 'stone', 0xaca28d, from, contact, .29, .32,
        { across: frame(station).across, bevel: .017, info: { groundY: y } })
      model.plan.footings.push({ id: footing.id, position: { x: from.x, y, z: from.z }, embed: y - from.y })
    }
  }
  const bays = Math.max(1, Math.round((length - 2 * inset) / o.bay))
  const posts = times(bays, t => inset + (length - 2 * inset) * t)
  for (const s of posts.slice(1, -1)) {
    const ends = signs.map(sign => point(s, sign * (o.width / 2 - .10), -thick - depth * .51))
    beam(model, 'cross-tie', 'wood', oak, ...ends, .128, depth * .69)
  }
  for (const side of signs) {
    if (o.railing === 'both' || o.railing === (side < 0 ? 'left' : 'right')) {
      archGuard(model, site, o, side, posts)
    }
  }
}

function portal(model, site, o, landing, offset, upper) {
  const { point, frame, ground, thick, length } = site
  const { s, external } = landing, { across, forward } = frame(s)
  const outward = forward.clone().multiplyScalar(s ? 1 : -1)
  const beamY = o.towerHeight, postSize = .19
  // Keep the continuous post faces proud of both through-beams by 15 mm.
  // Equal sections leave overlapping oak and walnut faces at every joint.
  const cross = (role, level, reach, depth) => {
    beam(model, role, 'wood', walnut, ...signs.map(sign => point(s, sign * reach, level)), postSize - .03, depth)
  }
  // Snap mode fits the entire portal, including the lintel and end beam,
  // inside the host socket's 190 mm margin on either side of the planks.
  cross('lintel', beamY, offset + (external ? .11 : .23), .185)
  cross('landing-beam', -thick - .118, offset + (external ? .11 : .14), .146)
  for (const side of signs) {
    const x = side * offset, y = ground(point(s, x))
    const foot = point(s, x, -.232)
    if (!external) foot.y = Math.min(foot.y, y - .20)
    const crown = point(s, x, beamY + .19)
    const post = beam(model, 'tower', 'wood', oak, foot, crown, postSize, postSize, {
      across, bevel: .012, info: { station: s, side, external, groundY: y }
    })
    if (!external) {
      model.plan.footings.push({ id: post.id, position: { x: foot.x, y, z: foot.z }, embed: y - foot.y })
    }
    cap(model, crown, across, postSize)
    beam(model, 'knee-brace', 'wood', walnut,
      point(s, x - side * .06, beamY - .41),
      point(s, x - side * Math.min(.445, offset * .69), beamY - .061), .102, .093)
    const saddle = upper(s, side)
    const shoe = saddle.clone().addScaledVector(up, -.04)
    beam(model, 'saddle', 'metal', iron, shoe, saddle.clone().addScaledVector(up, .035), .213, .216,
      { across, info: { post: post.id } })
    if (external) continue
    // A standalone portal has a real backstay to a ground anchor. A snapped
    // portal transfers that reaction through the host's deck instead.
    const anchor = point(s, x).addScaledVector(outward, Math.min(1.28, length * .16))
      .addScaledVector(across, side * .24)
    const earth = ground(anchor)
    anchor.y = earth + .195
    const base = anchor.clone().addScaledVector(up, -.44)
    const stake = beam(model, 'ground-anchor', 'wood', walnut, base, anchor.clone().addScaledVector(up, .09),
      .156, .156, { across, info: { groundY: earth } })
    model.plan.footings.push({ id: stake.id, position: { x: anchor.x, y: earth, z: anchor.z }, embed: earth - base.y })
    strand(model, 'backstay', tarred, [saddle, anchor], .046, {
      info: { tower: post.id, anchor: stake.id }
    })
    strand(model, 'anchor-band', iron, [anchor.clone().addScaledVector(up, -.05), anchor.clone().addScaledVector(up, .05)],
      .217, { material: 'metal', stripe: false })
  }
}

function suspended(model, site, o) {
  const { length, point, thick, frame, baseline, weight, landings } = site
  const offset = o.width / 2 + .074
  const count = Math.max(2, Math.round(length / o.bay))
  const bays = times(count, t => t * length)
  const segments = Math.max(1, Math.ceil(length / count / (model.full ? .115 : .28)))
  const grid = times(count * segments, t => t * length)
  // On a very short span a tall portal cannot also pull the cable down to
  // railing height. Limit the curvature and lengthen the vertical hangers.
  const cableDrop = Math.min(length * .24,
    o.towerHeight + .12 + model.plan.profile.sag - o.railingHeight - .22)
  const upper = (s, side) => {
    const p = point(s, side * offset)
    p.y = baseline(s) + o.towerHeight + .12 - cableDrop * weight(s)
    return p
  }
  for (const landing of landings) portal(model, site, o, landing, offset, upper)
  // Under-deck ropes sit on cross-bearers and extend under both end boards.
  const spans = Math.max(1, Math.ceil((o.width - .20) / 1.06))
  for (const x of times(spans, t => (t - .5) * (o.width - .20))) {
    strand(model, 'deck-rope', tarred, grid.map(s => point(s, x, -thick - .025)), .061)
  }
  for (const s of bays.slice(1, -1)) {
    const ends = signs.map(side => point(s, side * (offset + .08), -thick - .107))
    beam(model, 'bearer', 'wood', walnut, ...ends, .117, .123, { info: { station: s } })
  }
  for (const side of signs) {
    const line = grid.map(s => upper(s, side))
    const cable = strand(model, 'main-cable', tarred, line, .065, { info: { side, axis: line.map(xyz) } })
    for (const level of [.21, o.railingHeight]) {
      strand(model, 'guard-rope', hemp, grid.map(s => point(s, side * offset, level)), level === .21 ? .029 : .041)
    }
    for (let i = 1; i < count; i++) {
      const s = bays[i], axisIndex = i * segments
      // The rope terminates inside the shoe, 8 mm above its bottom cap.
      const a = line[axisIndex], b = point(s, side * offset, -thick - .172)
      const hanger = strand(model, 'hanger', hemp, [a, b], .031,
        { info: { station: s, side, cable: cable.id } })
      const axis = along(line[axisIndex - 1], line[axisIndex + 1])
      const normal = frame(s).across.projectOnPlane(axis).normalize()
      if (model.full) {
        wrap(model, a, axis, normal, .041, .023, 2, 0xba8850, 'cable-tie', { hanger: hanger.id })
        const foot = [-.008, .051].map(d => b.clone().addScaledVector(up, d))
        strand(model, 'hanger-shoe', iron, foot, .071, { material: 'metal', stripe: false })
        for (const level of [.21, o.railingHeight]) {
          const pivot = point(s, side * offset, level)
          strand(model, 'guard-binding', 0x3c574d,
            signs.map(sign => pivot.clone().addScaledVector(up, sign * .036)), .058, { sides: 7 })
        }
      }
    }
  }
}

export function bridge(model, route, options) {
  if (model.plan.kind === 'archBridge' && options.profile === 'masonry') {
    masonryBridge(model, route, options)
    return
  }
  const suspendedDeck = model.plan.kind === 'suspensionBridge'
  const site = bridgeSite(model, route, options, suspendedDeck)
  decking(model, site, options)
  if (suspendedDeck) suspended(model, site, options)
  else arch(model, site, options)
}
