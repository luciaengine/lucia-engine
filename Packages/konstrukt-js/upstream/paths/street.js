import { vec, xyz } from '../crossings/geometry.js'
import { face, point } from './strip.js'
import { pavingSides, sidewalkSurfaceY, sidewalkThickness } from './sidewalk.js'

const finite = n => Number.isFinite(n) && Math.abs(n) <= 1e5
const signOf = side => side === 'right' ? 1 : -1

function readList(value, name) {
  if (value === undefined) return []
  if (!Array.isArray(value) || value.length > 32)
    throw new TypeError('Choose up to 32 ' + name + ' for one road.')
  return value
}

function readFeature(value, name, index, allowed) {
  if (!value || typeof value !== 'object' || Array.isArray(value))
    throw new TypeError('Each ' + name + ' must be an object.')
  if (Object.keys(value).some(key => !allowed.includes(key)))
    throw new TypeError('Choose only ' + allowed.join(', ') + ' for a ' + name + '.')
  const { at, side } = value
  if (!finite(at) || at < 0) throw new RangeError('Choose a finite, non-negative ' + name + ' station.')
  if (side !== 'left' && side !== 'right') throw new RangeError('Choose left or right for a ' + name + '.')
  return { id: name + '-' + index, at, side, sign: signOf(side) }
}

function assertInside(feature, start, end, length, name) {
  if (start < -1e-8 || end > length + 1e-8)
    throw new RangeError('Keep each ' + name + ' and its transition inside the road ends.')
  feature.start = Math.max(0, start)
  feature.end = Math.min(length, end)
}

function sectionY(row, d, road) {
  const t = road.width / 2, g = road.gutterWidth, k = road.kerbWidth, w = road.shoulderWidth
  const x = Math.abs(d), edge = -t * road.crossfall
  let h
  if (x <= t) h = -x * road.crossfall
  else if (x <= t + g * .64) h = edge - .09 * g * ((x - t) / (g * .64))
  else if (x <= t + g) h = edge - .09 * g * (1 - (x - t - g * .64) / (g * .36))
  else if (x < t + g + .014) h = edge + road.kerbHeight - .016
    + .016 * (x - t - g) / .014
  else if (x < t + g + k - .008) h = edge + road.kerbHeight
  else if (x < t + g + k) h = edge + road.kerbHeight - .008 * (x - (t + g + k - .008)) / .008
  else h = edge - .04 * Math.min(w, x - t - g - k)
  return row.center.y + h
}

function rowAt(rows, station) {
  let lo = 0, hi = rows.length - 1
  while (lo < hi) {
    const mid = (lo + hi) >> 1
    if (rows[mid].s < station) lo = mid + 1
    else hi = mid
  }
  const b = rows[lo]
  if (Math.abs(b.s - station) < 1e-8 || lo === 0) return b
  const a = rows[lo - 1], f = (station - a.s) / (b.s - a.s)
  return {
    s: station,
    center: a.center.clone().lerp(b.center, f),
    across: a.across.clone().lerp(b.across, f).normalize(),
    low: a.low + (b.low - a.low) * f,
    base: a.base + (b.base - a.base) * f,
    bottom: a.bottom + (b.bottom - a.bottom) * f
  }
}

function featureRows(rows, start, end) {
  const selected = rows.filter(row => row.s > start + 1e-8 && row.s < end - 1e-8)
  return [rowAt(rows, start), ...selected, rowAt(rows, end)]
}

export function readStreetDetails(kind, options, road, length) {
  const supplied = options.inlets !== undefined || options.crossings !== undefined
  if (!supplied) return null
  if (kind !== 'road' || road.profile !== 'street')
    throw new RangeError('Street inlets and crossings need a road with profile street.')

  const inlets = readList(options.inlets, 'street inlets').map((value, i) => {
    const feature = readFeature(value, 'drain-inlet', i, ['at', 'side', 'length'])
    const run = value.length === undefined ? .72 : value.length
    if (!finite(run) || run < .4 || run > 1.5)
      throw new RangeError('Choose an inlet length between 0.4 and 1.5 metres.')
    if (road.gutterWidth < .12)
      throw new RangeError('A street inlet needs at least 120 mm of gutter width.')
    feature.length = run
    feature.start = feature.at - run / 2
    feature.end = feature.at + run / 2
    assertInside(feature, feature.start, feature.end, length, 'street inlet')
    const t = road.width / 2, g = road.gutterWidth
    const a = feature.sign * (t - .06), b = feature.sign * (t + g)
    feature.low = Math.min(a, b)
    feature.high = Math.max(a, b)
    feature.frame = Math.min(.025, run * .055, (feature.high - feature.low) * .11)
    feature.recess = .018
    feature.depth = .085
    return feature
  })

  const crossings = readList(options.crossings, 'street crossings').map((value, i) => {
    const feature = readFeature(value, 'crossing', i, ['at', 'side', 'width'])
    const width = value.width === undefined ? 1.4 : value.width
    if (!finite(width) || width < .7 || width > 4)
      throw new RangeError('Choose a crossing width between 0.7 and 4 metres.')
    if (!road.sidewalkSides?.[feature.side] && road.shoulderWidth < .2)
      throw new RangeError('A tactile crossing needs at least 200 mm of shoulder width.')
    feature.width = width
    feature.ramp = .42
    feature.start = feature.at - width / 2 - feature.ramp
    feature.end = feature.at + width / 2 + feature.ramp
    assertInside(feature, feature.start, feature.end, length, 'crossing')
    feature.tactileLength = Math.min(.64, width * .62)
    feature.tactileStart = feature.at - feature.tactileLength / 2
    feature.tactileEnd = feature.at + feature.tactileLength / 2
    if (road.sidewalkSides?.[feature.side]) {
      const bounds=road.sidewalkBounds[feature.side]
      feature.low=bounds.minOffset
      feature.high=bounds.maxOffset
    } else {
      const t = road.width / 2, g = road.gutterWidth, k = road.kerbWidth
      const a = feature.sign * (t + g + k), b = feature.sign * (t + g + k + road.shoulderWidth)
      feature.low = Math.min(a, b)
      feature.high = Math.max(a, b)
    }
    return feature
  })

  const intervals = new Map()
  for (const [type, features] of [['inlet', inlets], ['crossing', crossings]]) {
    for (const feature of features) {
      const key = feature.side
      const list = intervals.get(key) ?? []
      const a = feature.start
      const b = feature.end
      if (list.some(([lo, hi]) => a < hi - 1e-7 && b > lo + 1e-7))
        throw new RangeError('Keep street details on the same side separated along the road.')
      list.push([a, b])
      intervals.set(key, list)
    }
  }

  if (!inlets.length && !crossings.length) return null

  const openings = [
    ...inlets.map(feature => ({ type: 'inlet', side: feature.side, start: feature.start, end: feature.end,
      low: feature.low, high: feature.high })),
    ...crossings.map(feature => ({ type: 'tactile', side: feature.side, start: feature.tactileStart,
      end: feature.tactileEnd, low: feature.low, high: feature.high }))
  ]
  const stations = []
  for (const feature of inlets) stations.push(feature.start, feature.start + feature.frame,
    feature.end - feature.frame, feature.end)
  for (const feature of crossings) stations.push(feature.start, feature.at, feature.at - feature.width / 2,
    feature.tactileStart, feature.tactileEnd, feature.at + feature.width / 2, feature.end)
  return { inlets, crossings, openings, stations }
}

export function insertStreetRows(rows, stations) {
  if (!stations.length) return rows
  // Interpolate every new station against the same sorted survey. Binary
  // search cannot use an array that has unsorted cuts appended to it.
  const known = new Map(rows.map(row => [Math.round(row.s * 1e8),row]))
  const added = []
  for (const station of stations) {
    const key = Math.round(station * 1e8)
    let row = known.get(key)
    if (!row) {
      row = rowAt(rows, station)
      if (row.s === station) added.push(row)
      known.set(key,row)
    }
    row.streetDetail = true
  }
  rows.push(...added)
  rows.sort((a, b) => a.s - b.s)
  return rows
}

export function isStreetOpening(role, side, a, b, d0, d1, openings) {
  const type = role === 'carriageway' || role === 'gutter' ? 'inlet'
    : role === 'shoulder' ? 'tactile' : null
  if (!type) return false
  const lo = Math.min(d0, d1), hi = Math.max(d0, d1)
  const mid = (lo + hi) / 2
  return openings.some(opening => opening.type === type
    && (role === 'carriageway' ? Math.sign(mid) === signOf(opening.side) : side === signOf(opening.side))
    && a >= opening.start - 1e-8 && b <= opening.end + 1e-8
    && lo >= opening.low - 1e-8 && hi <= opening.high + 1e-8)
}

export function streetPartRole(stripRole, side, a, b, crossings) {
  if (stripRole !== 'kerb') return stripRole
  return crossings.some(feature => feature.side === (side < 0 ? 'left' : 'right')
    && a >= feature.start - 1e-8 && b <= feature.end + 1e-8)
    ? 'crossing-transition' : stripRole
}

export function crossingDrop(side, station, crossings, height) {
  let drop = 0
  for (const feature of crossings) {
    if (feature.side !== (side < 0 ? 'left' : 'right')) continue
    const half = feature.width / 2, delta = station - feature.at
    const d = Math.abs(delta)
    if (d <= half) drop = Math.max(drop, height)
    else if (d < half + feature.ramp)
      drop = Math.max(drop, height * (1 - (d - half) / feature.ramp))
  }
  return drop
}

export function inletBottom(rows, road, feature) {
  const stations = featureRows(rows, feature.start, feature.end)
  return stations.slice(1).map((b, i) => {
    const a = stations[i]
    return [topPoint(a, feature.low, road, -feature.depth), topPoint(a, feature.high, road, -feature.depth),
      topPoint(b, feature.high, road, -feature.depth), topPoint(b, feature.low, road, -feature.depth)].map(xyz)
  })
}

function topPoint(row, d, road, yOffset = 0) {
  return point(row, d, sectionY(row, d, road) + yOffset)
}

function topPoints(a, b, d0, d1, road, yOffset = 0) {
  return [topPoint(a, d0, road, yOffset), topPoint(a, d1, road, yOffset),
    topPoint(b, d1, road, yOffset), topPoint(b, d0, road, yOffset)]
}

function ringSurfaces(model, part, rows, feature, road) {
  const lo = feature.low, hi = feature.high, innerLo = lo + feature.frame, innerHi = hi - feature.frame
  const innerStart = feature.start + feature.frame, innerEnd = feature.end - feature.frame
  const push = points => model.plan.surfaces.push({ id: part.id, role: 'drain-rim', points: points.map(xyz), below: .05 })
  for (let i = 1; i < rows.length; i++) {
    const a = rows[i - 1], b = rows[i]
    push(topPoints(a, b, lo, innerLo, road))
    push(topPoints(a, b, innerHi, hi, road))
    if (b.s <= innerStart + 1e-8 || a.s >= innerEnd - 1e-8)
      push(topPoints(a, b, innerLo, innerHi, road))
  }
}

function addInlet(model, allRows, road, feature) {
  const rows = featureRows(allRows, feature.start, feature.end)
  const first = rows[0], last = rows.at(-1), lo = feature.low, hi = feature.high
  const innerLo = lo + feature.frame, innerHi = hi - feature.frame
  const innerStart = feature.start + feature.frame, innerEnd = feature.end - feature.frame
  const crossbar=(a,b)=>a.s>=feature.start-1e-8 && b.s<=innerStart+1e-8
    || a.s>=innerEnd-1e-8 && b.s<=feature.end+1e-8
  const data = (yOffset = 0) => ({
    from: xyz(topPoint(first, (lo + hi) / 2, road, yOffset)),
    to: xyz(topPoint(last, (lo + hi) / 2, road, yOffset)),
    stationStart: feature.start, stationEnd: feature.end, side: feature.side,
    length: feature.length, clearWidth: innerHi - innerLo, recess: feature.recess, depth: feature.depth
  })
  const wallY = row => (sectionY(row, innerLo, road) + sectionY(row, innerHi, road)) / 2 - feature.depth

  const frame = model.add('drain-frame', 'stone', 0x555650, data(), batch => {
    const top = (a, b, d0, d1) => topPoints(a, b, d0, d1, road)
    for (let i = 1; i < rows.length; i++) {
      const a = rows[i - 1], b = rows[i]
      const run = b.s - a.s
      face(batch, ...top(a, b, lo, innerLo), run, feature.frame, .98, lo, a.s)
      face(batch, ...top(a, b, innerHi, hi), run, feature.frame, .98, innerHi, a.s)
      if (crossbar(a,b)) face(batch, ...top(a,b,innerLo,innerHi), innerHi-innerLo, run, .98, innerLo, a.s)
      const outerLowA = topPoint(a, lo, road), outerLowB = topPoint(b, lo, road)
      const innerLowA = topPoint(a, innerLo, road), innerLowB = topPoint(b, innerLo, road)
      const outerHighA = topPoint(a, hi, road), outerHighB = topPoint(b, hi, road)
      const innerHighA = topPoint(a, innerHi, road), innerHighB = topPoint(b, innerHi, road)
      face(batch, outerLowA, outerLowB, vec(b.center.x + b.across.x * lo, wallY(b), b.center.z + b.across.z * lo),
        vec(a.center.x + a.across.x * lo, wallY(a), a.center.z + a.across.z * lo), run, feature.depth, .76)
      face(batch, innerLowB, innerLowA, vec(a.center.x + a.across.x * innerLo, wallY(a), a.center.z + a.across.z * innerLo),
        vec(b.center.x + b.across.x * innerLo, wallY(b), b.center.z + b.across.z * innerLo), -run, feature.depth, .76)
      face(batch, outerHighB, outerHighA, vec(a.center.x + a.across.x * hi, wallY(a), a.center.z + a.across.z * hi),
        vec(b.center.x + b.across.x * hi, wallY(b), b.center.z + b.across.z * hi), -run, feature.depth, .76)
      face(batch, innerHighA, innerHighB, vec(b.center.x + b.across.x * innerHi, wallY(b), b.center.z + b.across.z * innerHi),
        vec(a.center.x + a.across.x * innerHi, wallY(a), a.center.z + a.across.z * innerHi), run, feature.depth, .76)
    }
    const bottomPoint = (row, d) => point(row, d, wallY(row))
    // Outside ends face the neighbouring gutter stones. Inside ends face
    // the bars, one frame thickness in from the two pavement cuts.
    const endFace = (row, d0, d1) => face(batch, topPoint(row, d0, road), topPoint(row, d1, road),
      bottomPoint(row, d1), bottomPoint(row, d0), Math.abs(d1 - d0), feature.depth, .76)
    endFace(first, hi, lo)
    endFace(last, lo, hi)
    endFace(rowAt(rows, innerStart), innerLo, innerHi)
    endFace(rowAt(rows, innerEnd), innerHi, innerLo)
  })
  ringSurfaces(model, frame, rows, feature, road)

  const sump = model.add('drain-sump', 'stone', 0x202422, data(-feature.depth), batch => {
    for (let i = 1; i < rows.length; i++) {
      const a = rows[i - 1], b = rows[i]
      face(batch, ...topPoints(a, b, lo, hi, road, -feature.depth), hi - lo, b.s - a.s, .72)
    }
  })

  const bars = model.add('drain-grate', 'metal', 0x333a39, data(-feature.recess), batch => {
    const span = innerEnd - innerStart
    const pitch = model.full ? .078 : .14
    const count = Math.max(2, Math.floor(span / pitch))
    const run = Math.min(.018, span / (count * 2.6))
    const thickness = .012
    for (let i = 0; i < count; i++) {
      const at = innerStart + (i + .5) * span / count
      const a = rowAt(rows, at - run / 2), b = rowAt(rows, at + run / 2)
      const top = topPoints(a, b, innerLo, innerHi, road, -feature.recess)
      const bottom = top.map(p => p.clone().setY(p.y - thickness))
      face(batch, ...top, innerHi - innerLo, run, .96, innerLo, at)
      face(batch, bottom[0], bottom[3], bottom[2], bottom[1], innerHi - innerLo, run, .57, innerLo, at)
      face(batch, top[0], top[3], bottom[3], bottom[0], run, thickness, .73)
      face(batch, top[3], top[2], bottom[2], bottom[3], innerHi - innerLo, thickness, .73)
      face(batch, top[2], top[1], bottom[1], bottom[2], run, thickness, .73)
      face(batch, top[1], top[0], bottom[0], bottom[1], innerHi - innerLo, thickness, .73)
    }
  })
  for (let i = 1; i < allRows.length; i++) {
    const a = allRows[i - 1], b = allRows[i]
    if (a.s < innerStart - 1e-8 || b.s > innerEnd + 1e-8) continue
    model.plan.surfaces.push({ id: bars.id, role: 'drain-cover',
      points: topPoints(a, b, innerLo, innerHi, road, -feature.recess).map(xyz), below: .08 })
  }
  // Keep the grate's horizontal seams closed when a boundary is exactly on a survey sample.
  if (!model.plan.surfaces.some(s => s.id === bars.id)) {
    const a = rowAt(allRows, innerStart), b = rowAt(allRows, innerEnd)
    model.plan.surfaces.push({ id: bars.id, role: 'drain-cover',
      points: topPoints(a, b, innerLo, innerHi, road, -feature.recess).map(xyz), below: .08 })
  }
}

function addBump(batch, center, across, radius, height, tone) {
  const sides = 6, lower = [], upper = [], up = vec(0, 1, 0)
  const axis = across.clone().normalize(), cross = up.clone().cross(axis).normalize()
  const bottomCenter = center.clone(), topCenter = center.clone().addScaledVector(up, height)
  for (let i = 0; i < sides; i++) {
    const theta = i * Math.PI * 2 / sides
    const radial = axis.clone().multiplyScalar(Math.cos(theta)).addScaledVector(cross, Math.sin(theta))
    lower.push(batch.vertex(bottomCenter.clone().addScaledVector(radial, radius), radial, 0, 0, tone * .88))
    upper.push(batch.vertex(topCenter.clone().addScaledVector(radial, radius * .62),
      radial.clone().addScaledVector(up, .5).normalize(), 0, 0, tone))
  }
  for (let i = 0; i < sides; i++) {
    const j = (i + 1) % sides
    batch.quad(lower[i], lower[j], upper[j], upper[i])
  }
  batch.cap(Array.from({ length: sides }, (_, i) => topCenter.clone().addScaledVector(
    axis.clone().multiplyScalar(Math.cos(i * Math.PI * 2 / sides)).addScaledVector(cross, Math.sin(i * Math.PI * 2 / sides)), radius * .62)),
    topCenter, up, false, tone)
}

function addTactile(model, allRows, road, feature, crossings) {
  const start = feature.tactileStart, end = feature.tactileEnd
  const rows = featureRows(allRows, start, end)
  const lo = feature.low, hi = feature.high
  const sidewalk=road.sidewalkSides?.[feature.side]
  const drop=(row)=>crossingDrop(feature.sign,row.s,crossings,road.kerbHeight)
  const top=(row,d)=>sidewalk
    ? point(row,d,sidewalkSurfaceY(row,d,road,feature.side,drop(row)))
    : topPoint(row,d,road)
  const quad=(a,b,d0,d1)=>[top(a,d0),top(a,d1),top(b,d1),top(b,d0)]
  const thickness=sidewalkThickness(road.sidewalkPattern)
  const bounds=road.sidewalkBounds?.[feature.side]
  const bandInner=sidewalk?bounds.innerOffset:lo
  const bandOuter=sidewalk?bandInner+feature.sign*Math.min(.32,road.sidewalkWidth):hi
  const bumpLo=Math.min(bandInner,bandOuter),bumpHi=Math.max(bandInner,bandOuter)
  const alongCount=model.full?7:4,acrossCount=model.full?3:2
  const data = {
    from: xyz(top(rows[0], (lo + hi) / 2)), to: xyz(top(rows.at(-1), (lo + hi) / 2)),
    stationStart: start, stationEnd: end, side: feature.side, width: hi - lo, featureId: feature.id,
    tactileLength:end-start,bumpWidth:bumpHi-bumpLo,bumpRows:acrossCount,
    bumpCount:alongCount*acrossCount
  }
  const part = model.add('crossing-tactile', 'stone', 0xd7c59e, data, batch => {
    for (let i = 1; i < rows.length; i++) {
      const a = rows[i - 1], b = rows[i]
      const surface=quad(a,b,lo,hi)
      face(batch,...surface,hi-lo,b.s-a.s,.97,lo,a.s)
      // The unpaved shoulder has its own bottom face at roadbed level.
      // A paved verge instead carries the tactile panel on the paver bed.
      pavingSides(batch,surface,thickness,.72,{start:i===1,end:i===rows.length-1,
        base:sidewalk?null:[a.base,b.base],sole:sidewalk&&model.full})
    }
    const radius = Math.min(.018, (end - start) / (alongCount * 2.8), (bumpHi - bumpLo) / (acrossCount * 2.8))
    const bumpHeight = .009
    for (let i = 0; i < alongCount; i++) for (let j = 0; j < acrossCount; j++) {
      const station = start + (i + .5) * (end - start) / alongCount
      const offset = bumpLo + (j + .5) * (bumpHi - bumpLo) / acrossCount
      const row = rowAt(allRows, station)
      const center = top(row, offset)
      addBump(batch, center, row.across, radius, bumpHeight, .83)
    }
  })
  for (let i = 1; i < rows.length; i++) {
    const a = rows[i - 1], b = rows[i]
    model.plan.surfaces.push({ id: part.id, role: sidewalk?'sidewalk':'shoulder',
      points: quad(a,b,lo,hi).map(xyz), below: sidewalk?thickness:.04 })
  }
}

export function addStreetDetails(model, rows, road, details) {
  if (!details) return
  for (const inlet of details.inlets) addInlet(model, rows, road, inlet)
  // The crossing drop is applied to both the kerb and the pedestrian finish,
  // so their rear edge shares one exact elevation at the lowered transition.
  for (const crossing of details.crossings) addTactile(model, rows, road, crossing, details.crossings)
}
