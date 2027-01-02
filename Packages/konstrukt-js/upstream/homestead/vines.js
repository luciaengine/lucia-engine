import { preparePath } from '../stone/path.js'
import { Assembly, along, beam, lerp, member, strand, tau, up, vec, xyz } from '../crossings/geometry.js'

const timber = 0xa3693e, dark = 0x7c4529, iron = 0x35433e, brass = 0xb3894c, wire = 0x515e59
const sides = [-1, 1]
const move = (p, dir, d) => p.clone().addScaledVector(dir, d)
const level = (p, y) => vec(p.x, y, p.z)
const join = (a, b, d) => move(a, along(a, b), d)

function settings(arbor, input) {
  function number(key, initial, min, max) {
    const value = input[key] === undefined ? initial : input[key]
    if (!Number.isFinite(value)) throw new TypeError('Expected a finite value for ' + key + '.')
    return Math.max(min, Math.min(max, value))
  }
  function choice(key, values) {
    const value = input[key] === undefined ? values[0] : input[key]
    if (!values.includes(value)) throw new RangeError('Choose ' + key + ' from ' + values.join(', ') + '.')
    return value
  }
  const rowHeights = input.rowHeights === undefined ? undefined : (() => {
    if (!Array.isArray(input.rowHeights) || input.rowHeights.length < 2 || input.rowHeights.length > 10 ||
      Array.from(input.rowHeights).some((height, index) => !Number.isFinite(height) || height < 0 || height > 20 ||
        (index > 0 && height - input.rowHeights[index - 1] < .08))) {
      throw new RangeError('rowHeights must be 2–10 finite, strictly increasing metre values at least 0.08 m apart.')
    }
    return [...input.rowHeights]
  })()
  if (rowHeights && (arbor || input.mount !== 'wall'))
    throw new RangeError('Measured rowHeights need a wall-mounted wireTrellis.')
  const rowCount = rowHeights?.length ?? Math.round(number('rows', arbor ? 6 : 5, 2, arbor ? 10 : 8))
  const rowSags = input.rowSags === undefined ? undefined : (() => {
    if (!Array.isArray(input.rowSags) || input.rowSags.length !== rowCount ||
      Array.from(input.rowSags).some(sag => !Number.isFinite(sag) || sag < 0 || sag > .15)) {
      throw new RangeError('rowSags must match the row count and contain finite values from 0 to 0.15 m.')
    }
    return [...input.rowSags]
  })()
  const bracketStations = input.bracketStations === undefined ? undefined : (() => {
    if (!Array.isArray(input.bracketStations) || input.bracketStations.length < 1 ||
      Array.from(input.bracketStations).some((station, index) => !Number.isFinite(station) || station < 0 ||
        (index > 0 && station - input.bracketStations[index - 1] < .35))) {
      throw new RangeError('bracketStations must be ordered metre values at least 0.35 m apart.')
    }
    return [...input.bracketStations]
  })()
  const mount = choice('mount', ['posts', 'wall'])
  if (arbor && input.sideRows !== undefined && (!Number.isInteger(input.sideRows) || input.sideRows < 0 || input.sideRows > 8))
    throw new RangeError('Choose 0 to 8 whole rows for each side.')
  if (arbor && input.supportWidth !== undefined &&
      (!Number.isFinite(input.supportWidth) || input.supportWidth < .8 || input.supportWidth > 8))
    throw new RangeError('Choose supportWidth from 0.8 to 8 m.')
  const postWidth = arbor ? number('postWidth', .18, .12, .26) : number('postWidth', .14, .10, .22)
  if (arbor && input.overhang !== undefined &&
      (!Number.isFinite(input.overhang) || input.overhang < postWidth / 2 + .01 || input.overhang > .45))
    throw new RangeError('Leave at least 1 cm of lintel overhang beyond the post face, up to 45 cm from the axis.')
  if (arbor && mount === 'wall' && input.projection !== undefined &&
      (!Number.isFinite(input.projection) || input.projection < .68 || input.projection > .90))
    throw new RangeError('Choose a projection from 0.68 to 0.90 m.')
  return {
    detail: choice('detail', ['full', 'low']), seed: input.seed ?? 7,
    width: arbor ? number('width', 3.2, input.supportWidth === undefined ? 1.4 : .8, 4.8) : 0,
    height: arbor ? number('height', 2.65, 1.9, 3.8) : number('height', 1.85, .85, 3.2),
    bay: number('bay', arbor ? 2.4 : 2.1, arbor ? 1.1 : .9, 3.4),
    postWidth,
    rows: rowCount, rowHeights, rowSags,
    sag: number('sag', .045, 0, .15), wireDiameter: number('wireDiameter', .012, .006, .024),
    mount, side: arbor && mount === 'posts' ? 'both' : choice('side', ['right', 'left']),
    standOff: arbor ? .065 : number('standOff', .12, .06, .30),
    supportWidth: arbor ? input.supportWidth : undefined,
    sideRows: arbor && mount === 'posts' ? input.sideRows ?? 3 : 0,
    overhang: arbor ? input.overhang ?? .25 : undefined,
    projection: arbor ? number('projection', .78, .68, .90) : 0,
    mountHeight: arbor ? number('mountHeight', input.height ?? 2.65, 1.9, 4.5) : 0,
    bracketStations
  }
}

// A wall path lies on the mounting face. An arbor path runs down the centre
// of the clear opening. A chord must stay outside the opening even on a bend.
function stations(path, o, requestedStations) {
  const { at, length, closed } = path
  // Nominal bays of a wall arbor must keep its brackets close enough for the ledger.
  const fewest = o.mount === 'wall' && o.width ? Math.ceil(length / (o.bay * 1.35)) : 1
  const count = Math.max(closed ? 4 : 1, fewest, Math.round(length / o.bay))
  const result = requestedStations ? [...requestedStations] : [0]
  function add(a, b) {
    const s = (a + b) / 2
    let canSplit = b - a > .92
    let err = false
    for (const side of sides) {
      const supportOffset = o.mount === 'wall' && o.width ? o.projection
        : o.width ? (o.supportWidth ?? (o.width + 2 * o.postWidth + .12)) / 2 : o.postWidth + o.standOff
      const offset = side * supportOffset
      const p = at(a, offset), q = at(b, offset), m = at(s, offset)
      if (Math.min(Math.hypot(m.x - p.x, m.z - p.z), Math.hypot(m.x - q.x, m.z - q.z)) < o.postWidth * 1.75) {
        canSplit = false
      }
      if (Math.hypot(m.x - (p.x + q.x) / 2, m.z - (p.z + q.z) / 2) > .12) err = true
    }
    if (err && canSplit) { add(a, s); add(s, b) }
    else result.push(b)
  }
  if (!requestedStations) for (let i = 0; i < count; i++) add(i * length / count, (i + 1) * length / count)
  return result.slice(0, closed ? -1 : undefined).map((s, i) => {
    const center = at(s), q = at(s, 1)
    const across = vec(q.x - center.x, 0, q.z - center.z).normalize()
    const forward = up.clone().cross(across)
    return { s, i, center, across, forward, at: (t, y) => move(level(center, y), across, t) }
  })
}

function post(model, frame, p, top, size, ground) {
  const floor = ground(p), base = floor + .107
  const options = { across: frame.across, bevel: .009 }
  const pad = beam(model, 'stone-pad', 'stone', 0xada18c, level(p, floor - .13), level(p, floor + .12),
    size * 1.58, size * 1.58, { ...options, bevel: .018 })
  model.plan.footings.push({ id: pad.id, position: xyz(level(p, floor)), embed: .13 })
  const shaft = beam(model, 'upright', 'wood', timber, level(p, base), level(p, top), size, size, options)
  beam(model, 'post-shoe', 'metal', iron, level(p, floor + .115), level(p, floor + .23),
    size + .023, size + .023, options)
  if (model.full) for (const sign of sides) {
    const seat = level(p, floor + .175)
    strand(model, 'shoe-bolt', brass,
      [.50, .64].map(k => move(seat, frame.across, sign * k * size)), .030,
      { material: 'metal', stripe: false, sides: 8 })
  }
  return shaft
}

// The wire passes through the eye's centre. The stem joins the back of the
// ring and the wall plate or post face, never the open centre of the eye.
function eye(model, center, normal, radial, diameter) {
  const r = Math.max(.017, diameter * .5 + .012)
  const cord = .0055
  const axis = normal.clone().cross(radial).normalize()
  const n = model.full ? 12 : 7, m = model.full ? 6 : 3
  return model.add('wire-eye', 'metal', iron, { center: xyz(center), radius: r }, batch => {
    let previous
    for (let i = 0; i <= n; i++) {
      const theta = i % n * tau / n
      const outward = normal.clone().multiplyScalar(Math.cos(theta)).addScaledVector(radial, Math.sin(theta))
      const origin = move(center, outward, r)
      const ring = []
      for (let j = 0; j <= m; j++) {
        const phi = j % m * tau / m
        const direction = outward.clone().multiplyScalar(Math.cos(phi)).addScaledVector(axis, Math.sin(phi))
        ring.push(batch.vertex(move(origin, direction, cord), direction, i / n * tau * r, j / m * tau * cord))
      }
      if (previous) for (let j = 0; j < m; j++) batch.quad(previous[j], ring[j], ring[j + 1], previous[j + 1])
      previous = ring
    }
  })
}

function attach(model, mount, o) {
  const { face, normal, radial, host } = mount
  const center = move(face, normal, o.standOff)
  // Seat the conductor on the lower inside rim, with a small bearing overlap.
  const eyeRadius = Math.max(.017, o.wireDiameter * .5 + .012)
  const eyeCenter = move(center, up, eyeRadius - .0055 - o.wireDiameter / 2 + .0007)
  const loop = eye(model, eyeCenter, normal, radial, o.wireDiameter)
  const back = move(eyeCenter, normal, -loop.radius)
  const stem = strand(model, 'stand-off', iron, [move(face, normal, -.014), back], .022,
    { material: 'metal', stripe: false, info: { eye: loop.id } })
  let support = host
  if (o.mount === 'wall' && mount.attachmentMode !== 'rafter') {
    const plate = move(face, normal, .008)
    const half = mount.plateHalf ?? Math.min(.067, (o.height - .3) / (o.rows - 1) * .40)
    support = beam(model, 'wall-plate', 'metal', iron, move(plate, up, -half), move(plate, up, half),
      .018, .084, { across: normal, bevel: .004 })
    for (const sign of sides) {
      const p = move(face, up, sign * half * .65)
      const bolt = strand(model, 'wall-bolt', brass, [move(p, normal, -.042), move(p, normal, .029)], .019,
        { material: 'metal', stripe: false, sides: model.full ? 8 : 5 })
      model.plan.wallAnchors.push({ id: bolt.id, position: xyz(p), direction: xyz(normal), plate: support.id })
    }
    if (o.standOff > .09) {
      const base = move(plate, up, -half * .66)
      beam(model, 'bracket-gusset', 'metal', iron, base, lerp(plate, back, .73), .014, .02, { bevel: .002 })
    }
  } else if (model.full) {
    strand(model, 'washer', brass, [move(face, normal, -.004), move(face, normal, .009)], .051,
      { material: 'metal', stripe: false, sides: model.full ? 10 : 5 })
  }
  return { center, eye: loop.id, stem: stem.id, host: support.id, face, normal }
}

function train(model, mounts, o, location, row, rowHeight, rowSag = o.sag) {
  const anchors = mounts.map(m => attach(model, m, o))
  const points = [anchors[0].center], indices = [0], sags = []
  const spans = model.plan.closed ? anchors.length : anchors.length - 1
  for (let i = 0; i < spans; i++) {
    const a = anchors[i].center, b = anchors[(i + 1) % anchors.length].center
    const span = a.distanceTo(b)
    if (span < .10) throw new RangeError('Wire anchors overlap on the inside of the bend.')
    const sag = Math.min(rowSag, span * .13)
    sags.push(sag)
    const count = Math.max(4, Math.ceil(span / .20))
    for (let j = 1; j < count; j++) {
      const t = j / count
      points.push(lerp(a, b, t).addScaledVector(up, -4 * t * (1 - t) * sag))
    }
    indices.push(points.length)
    points.push(b)
  }
  const seam = model.plan.closed ? along(points.at(-2), points[1]) : undefined
  const run = strand(model, 'training-wire', wire, points, o.wireDiameter, {
    material: 'metal', sides: model.full ? 7 : 4, stripe: false, startSocket: seam, endSocket: seam,
    info: { location, row, rowHeight, sag: Math.max(...sags) }
  })
  const guide = { id: run.id, points: points.map(xyz), radius: o.wireDiameter / 2, location, row,
    ...(rowHeight === undefined ? {} : { rowHeight }), sag: Math.max(...sags) }
  model.plan.guides.push(guide)
  for (const [i, a] of anchors.entries()) {
    model.plan.fasteners.push({
      id: a.eye, partId: a.eye, guideId: run.id, sampleIndex: indices[i], position: xyz(a.center),
      direction: xyz(a.normal), mountPoint: xyz(a.face), hostId: a.host, stemId: a.stem,
      location, row, ...(rowHeight === undefined ? {} : { rowHeight })
    })
  }
  if (!model.plan.closed) for (const [a, b] of [[points[0], points[1]], [points.at(-1), points.at(-2)]]) {
    const length = Math.min(.088, a.distanceTo(b) * .78)
    const from = join(a, b, -.022), to = join(a, b, length)
    strand(model, 'tension-sleeve', brass, [from, to], o.wireDiameter + .016,
      { material: 'metal', stripe: false, sides: 6, info: { wire: run.id } })
  }
}

function trellis(model, frames, o, ground) {
  const sign = o.side === 'left' ? -1 : 1
  const supports = frames.map(frame => {
    const y = ground(frame.center), position = level(frame.center, y)
    const normal = frame.across.clone().multiplyScalar(sign)
    if (o.mount === 'wall') return { face: position, normal, radial: up }
    const crown = y + o.height + .14
    const host = post(model, frame, position, crown, o.postWidth, ground)
    beam(model, 'post-cap', 'wood', dark, level(position, crown - .012), level(position, crown + .03),
      o.postWidth + .03, o.postWidth + .03, { across: frame.across, bevel: .01 })
    return { face: move(position, normal, o.postWidth / 2), normal, radial: up, host }
  })
  const heights = o.rowHeights ?? Array.from({ length: o.rows }, (_, row) => .30 + row * (o.height - .30) / (o.rows - 1))
  for (let row = 0; row < o.rows; row++) {
    const y = heights[row]
    const gap = Math.min(y - (heights[row - 1] ?? -Infinity), (heights[row + 1] ?? Infinity) - y)
    if (row && o.rowSags && y - heights[row - 1] - (o.rowSags[row] - o.rowSags[row - 1]) <= o.wireDiameter)
      throw new RangeError('Separate the wire rows or reduce the sag of the upper wire.')
    train(model, supports.map(s => ({ ...s, face: move(s.face, up, y), plateHalf: o.rowHeights ? Math.min(.067, gap * .4) : undefined })),
      o, o.side, row, y, o.rowSags?.[row] ?? o.sag)
  }
}

function arbor(model, path, frames, o, ground) {
  const offset = o.supportWidth === undefined ? o.width / 2 + o.postWidth + .06 : o.supportWidth / 2
  const depth = o.postWidth * 1.12, cross = o.postWidth * .88
  function high(station) {
    const steps = Math.ceil(2 * offset / .24)
    let top = -Infinity
    for (let j = 0; j <= steps; j++) {
      top = Math.max(top, ground(path.at(station, offset * (2 * j / steps - 1))))
    }
    return top
  }
  const checks = Math.ceil(path.length / .22)
  let grade = Math.max(...frames.map(frame => high(frame.s)))
  for (let i = 0; i <= checks; i++) grade = Math.max(grade, high(i * path.length / checks))
  const underside = grade + o.height + .045
  const header = underside + depth + cross / 2 - .012
  model.plan.supportWidth = 2 * offset
  model.plan.supportAxes = []
  const posts = frames.map(f => {
    const floor = high(f.s), top = floor + o.height
    const clearWidth = model.plan.clearWidth
    const clearHalf = clearWidth / 2
    model.plan.passages.push({ id: 'portal-' + f.i, station: f.s, width: clearWidth, requestedWidth: o.width, height: o.height,
      direction: xyz(f.forward), points: [f.at(-clearHalf, floor), f.at(clearHalf, floor), f.at(clearHalf, top), f.at(-clearHalf, top)].map(xyz) })
    const lintel = beam(model, 'lintel', 'wood', dark,
      f.at(-offset - o.overhang, header), f.at(offset + o.overhang, header), o.postWidth, cross,
      { bevel: .009 })
    const uprights = sides.map(side => {
      const footing = f.at(side * offset, 0)
      const shaft = post(model, f, footing, underside + .04, o.postWidth, ground)
      const axis = f.across.clone().multiplyScalar(side)
      const pivot = f.at(side * offset, underside - .11)
      strand(model, 'post-pin', brass, [.43, .56].map(k => move(pivot, axis, k * o.postWidth)),
        .042, { material: 'metal', stripe: false, sides: model.full ? 10 : 5 })
      return { shaft, axis, footing }
    })
    const [left,right] = model.plan.footings.slice(-2).map(p=>p.position)
    model.plan.supportAxes.push({station:f.s,left,right})
    return { lintel, uprights }
  })

  const bays = path.closed ? frames.length : frames.length - 1
  for (let i = 0; i < bays; i++) {
    const pair = [frames[i], frames[(i + 1) % frames.length]]
    for (const side of sides) {
      const bearingCenters = pair.map(f => f.at(side * offset, underside + depth / 2))
      const sections = pair.map((f, end) => {
        const center = bearingCenters[end].clone()
        if (!path.closed && i === 0 && end === 0) center.addScaledVector(f.forward, -(o.postWidth / 2 + .02))
        if (!path.closed && i === bays - 1 && end === 1) center.addScaledVector(f.forward, o.postWidth / 2 + .02)
        return { center, across: f.across }
      })
      member(model, 'carrier', 'wood', dark, sections, o.postWidth * .92, depth, { bevel: .008 })
      const [a, b] = bearingCenters
      const reach = Math.min(.61, a.distanceTo(b) * .33)
      if (reach < o.postWidth * 1.4) continue
      for (const [end, other] of [[a, b], [b, a]]) {
        const start = level(join(end, other, o.postWidth * .32), underside - reach * .83)
        const tip = level(join(end, other, reach), underside + .032)
        beam(model, 'knee-brace', 'wood', timber, start, tip, o.postWidth * .63, o.postWidth * .69)
      }
    }
  }
  for (let row = 0; row < o.rows; row++) {
    const t = (row / (o.rows - 1) - .5) * model.plan.clearWidth
    train(model, frames.map((f, i) => ({
      face: f.at(t, header + cross / 2), normal: up, radial: f.across, host: posts[i].lintel
    })), o, 'canopy', row)
  }
  for (const [j, side] of sides.entries()) for (let row = 0; row < o.sideRows; row++) {
    train(model, posts.map(({ uprights }) => {
      const { shaft, axis, footing } = uprights[j]
      const progress = o.sideRows === 1 ? .46 : .21 + row * .50 / (o.sideRows - 1)
      const y = ground(footing) + o.height * progress
      return { face: move(level(footing, y), axis, o.postWidth / 2), normal: axis, radial: up, host: shaft }
    }), o, side < 0 ? 'left' : 'right', row)
  }
}

// A wall arbor is carried by pier plates and knee braces. Rafters bear on two
// ledgers; no post, pad or footing is emitted in this mount mode.
function wallArbor(model, path, frames, bracketFrames, ledgerFrames, o, ground) {
  const sign = o.side === 'left' ? -1 : 1
  const projection = o.projection * sign, rafterDepth = .14, rafterWidth = .10
  let grade = -Infinity
  const gradeSteps = Math.ceil(path.length / .22), acrossSteps = Math.ceil(o.projection / .12)
  for (let i = 0; i <= gradeSteps; i++) for (let j = 0; j <= acrossSteps; j++) {
    grade = Math.max(grade, ground(path.at(path.length * i / gradeSteps, projection * j / acrossSteps)))
  }
  const underside = grade + o.mountHeight, rafterY = underside + rafterDepth / 2, ledgerY = underside - .055
  const ledgerSections = offset => ledgerFrames.map(f => ({ center: f.at(offset, ledgerY), across: f.across }))
  const wallLedger = member(model, 'wall-ledger', 'wood', dark, ledgerSections(sign * .094), .14, .16, { bevel: .008 })
  const eavesLedger = member(model, 'eaves-ledger', 'wood', dark, ledgerSections(projection), .14, .16, { bevel: .008 })
  const rafters = frames.map(f => beam(model, 'wall-rafter', 'wood', timber,
    f.at(sign * .028, rafterY), f.at(projection, rafterY), rafterWidth, rafterDepth,
    { across: f.forward, bevel: .008, info: { station: f.s, projection:o.projection } }))
  const bracketPlans = []
  for (const [i, f] of bracketFrames.entries()) {
    const plateBottom = underside - .76, plateTop = underside + .04
    const plate = beam(model, 'pier-plate', 'metal', iron,
      f.at(.013 * sign, plateBottom), f.at(.013 * sign, plateTop), .16, .026,
      { across: f.forward, bevel: .004, info: { station: f.s } })
    const braceStart = f.at(.026 * sign, underside - .68)
    const braceTip = f.at(projection * .70, underside + .018)
    const brace = beam(model, 'wall-knee-brace', 'wood', timber, braceStart, braceTip, .085, .105,
      { across: f.forward, bevel: .006, info: { station: f.s, ledger: eavesLedger.id } })
    const anchors = []
    for (const [row, y] of [underside - .62, underside - .05].entries()) for (const side of [-1, 1]) {
      const base = f.at(0, y).addScaledVector(f.forward, side * .045)
      const normal = f.across.clone().multiplyScalar(sign)
      const bolt = strand(model, 'pier-anchor', brass,
        [move(base, normal, -.025), move(base, normal, row ? .18 : .04)], .022,
        { material: 'metal', stripe: false, sides: model.full ? 8 : 5, info: { bracket: i, row } })
      model.plan.wallAnchors.push({ id: bolt.id, position: xyz(base), direction: xyz(normal), plate: plate.id, bracket: i })
      anchors.push(bolt.id)
    }
    bracketPlans.push({ id: 'wall-bracket-' + i, station: f.s, plateId: plate.id, braceId: brace.id,
      wallLedgerId: wallLedger.id, eavesLedgerId: eavesLedger.id, anchorIds: anchors })
  }
  model.plan.brackets.push(...bracketPlans)
  for (let row = 0; row < o.rows; row++) {
    const t = sign * (.086 + (o.projection - .14) * row / (o.rows - 1))
    train(model, frames.map((f, index) => ({
      face: f.at(t, rafterY + rafterDepth / 2), normal: up, radial: f.across,
      host: rafters[index], attachmentMode: 'rafter'
    })), o, 'canopy', row)
  }
}

/** Bare wire guides and real mounting hardware for host-side vine growth. */
export function build(kind, points, options = {}, heightAt = () => 0) {
  if (kind !== 'vineArbor' && kind !== 'wireTrellis') throw new RangeError('Unknown vine support kind.')
  const o = settings(kind === 'vineArbor', options)
  if (kind === 'vineArbor' && (options.rowHeights !== undefined || options.rowSags !== undefined)) {
    throw new RangeError('rowHeights and rowSags are only available for wireTrellis.')
  }
  if (kind === 'vineArbor' && o.mount !== 'wall' && o.bracketStations !== undefined) {
    throw new RangeError('bracketStations are only used by a wall-mounted vineArbor.')
  }
  if (kind === 'vineArbor' && o.mount === 'wall' && o.supportWidth !== undefined) {
    throw new RangeError('supportWidth applies to the post axes of a post-mounted vineArbor.')
  }
  if (kind === 'vineArbor' && o.supportWidth !== undefined && o.supportWidth <= o.postWidth + .4) {
    throw new RangeError('supportWidth must leave at least 0.4 m of clear space between post axes.')
  }
  const pathWidth = kind === 'vineArbor'
    ? o.mount === 'wall' ? Math.max(.30, o.projection * 2)
      : Math.max(o.width, (o.supportWidth ?? (o.width + 2 * o.postWidth + .12)) + 2 * (o.overhang ?? .25))
    : Math.max(.30, 2 * o.standOff)
  const path = preparePath(points, pathWidth)
  const { anchors, closed, length } = path
  if (kind === 'vineArbor' && o.bracketStations && o.bracketStations.some(station => station > length + 1e-5)) {
    throw new RangeError('Every bracket station must lie on the vine-arbor path.')
  }
  if (kind === 'vineArbor' && o.mount === 'wall' && closed) throw new RangeError('A wall-mounted arbor needs an open wall path.')
  const plan = { kind, anchors, closed, length, detail: o.detail, seed: o.seed, mount: o.mount,
    supportWidth: o.supportWidth, sideRows: o.sideRows, overhang: o.overhang ?? .25,
    clearWidth: kind === 'vineArbor' && o.mount === 'posts'
      ? o.supportWidth === undefined ? o.width : Math.min(o.width, o.supportWidth - o.postWidth)
      : undefined,
    projection: o.mount === 'wall' && kind === 'vineArbor' ? o.projection : undefined,
    mountHeight: o.mount === 'wall' && kind === 'vineArbor' ? o.mountHeight : undefined,
    bracketStations: [], brackets: [],
    parts: [], footings: [], guides: [], fasteners: [], wallAnchors: [], passages: [] }
  const ground = p => {
    const y = heightAt(p.x, p.z)
    if (!Number.isFinite(y)) throw new TypeError('heightAt must return a finite height in metres.')
    return y
  }
  const frames = stations(path, o)
  // Reject a fold only when the actual offset footings or their anchors
  // would reverse order. A single tight pointer sample is harmless.
  const bayCount = path.closed ? frames.length : frames.length - 1
  if (o.mount === 'posts' || kind === 'wireTrellis') for (let i = 0; i < bayCount; i++) {
    const a = frames[i], b = frames[(i + 1) % frames.length]
    for (const sign of sides) {
      const offset = o.width ? (o.supportWidth ?? (o.width + 2 * o.postWidth + .12)) / 2 : 0
      const travel = b.at(sign * offset, 0).sub(a.at(sign * offset, 0))
      const clear = o.mount === 'wall' ? .11 : o.postWidth * 1.65
      if (travel.length() < clear || travel.dot(a.forward) < .09 || travel.dot(b.forward) < .09) {
        throw new RangeError('The inner supports overlap. Widen the turn or use a narrower opening.')
      }
    }
  }
  const model = new Assembly(plan)
  if (kind === 'vineArbor' && o.mount === 'wall') {
    const requested = o.bracketStations ?? frames.map(f => f.s)
    const maxCantilever = Math.min(.8, o.bay * .35)
    const firstCantilever = requested[0], lastCantilever = length - requested.at(-1)
    if (firstCantilever > maxCantilever || lastCantilever > maxCantilever) {
      throw new RangeError('End rafters need a pier bracket within 0.8 m of each wall-path end.')
    }
    if (requested.some((station, i) => i > 0 && station - requested[i - 1] > o.bay * 1.35)) {
      throw new RangeError('Wall brackets must be close enough to support the eaves ledger.')
    }
    const brackets = stations(path, o, requested)
    // Let measured rafters replace any nearby nominal station. Two close
    // stations otherwise put a second rafter through the bracket's own one.
    const infill = frames.filter(f => brackets.every(b => Math.abs(b.s - f.s) > .16))
    const wallFrames = [...infill, ...brackets].sort((a, b) => a.s - b.s)
    const ledgerEnds = stations(path, o, [0, length])
    const allLedgerFrames = new Map([...ledgerEnds, ...brackets].map(f => [f.s.toFixed(5), f]))
    const ledgerFrames = [...allLedgerFrames.values()].sort((a, b) => a.s - b.s)
    plan.bracketStations = o.bracketStations ? [...o.bracketStations] : brackets.map(f => f.s)
    wallArbor(model, path, wallFrames, brackets, ledgerFrames, o, ground)
  }
  else if (kind === 'vineArbor') arbor(model, path, frames, o, ground)
  else trellis(model, frames, o, ground)
  return model.compile()
}
