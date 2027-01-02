import { DoubleSide } from 'three'
import { updateDoorClearance } from './hinges.js'
import { Assembly, beam, member, random, strand, vec, xyz } from '../crossings/geometry.js'
import { backAndEdges } from '../paths/strip.js'

const timber = 0x704830
const timberLight = 0x936743
const metal = 0x52615d
const stone = 0x8e8879
const glass = 0xa9c8bd
const film = 0xf0f0e7
const up = vec(0, 1, 0)
const EPS = 1e-8

function finite(value, name) {
  if (!Number.isFinite(value)) throw new TypeError('Expected a finite ' + name + '.')
  return value
}

function range(value, name, min, max, fallback) {
  const resolved = value === undefined ? fallback : finite(value, name)
  if (resolved < min || resolved > max)
    throw new RangeError('Choose ' + name + ' between ' + min + ' and ' + max + '.')
  return resolved
}

const degrees = value => value * Math.PI / 180

function rotatePoint(point, pivot, axis, angle) {
  return point.clone().sub(pivot).applyAxisAngle(axis, degrees(angle)).add(pivot)
}

function pointBounds(points, padding = 0) {
  const min = vec(Infinity, Infinity, Infinity), max = vec(-Infinity, -Infinity, -Infinity)
  for (const point of points) { min.min(point); max.max(point) }
  min.addScalar(-padding); max.addScalar(padding)
  return { min: xyz(min), max: xyz(max) }
}

function unionBounds(bounds) {
  const min = vec(Infinity, Infinity, Infinity), max = vec(-Infinity, -Infinity, -Infinity)
  for (const box of bounds) {
    min.min(vec(box.min.x, box.min.y, box.min.z))
    max.max(vec(box.max.x, box.max.y, box.max.z))
  }
  return { min: xyz(min), max: xyz(max) }
}

function colliderBounds(corners, normal, thickness = .012) {
  const half = thickness / 2
  const volumeCorners = corners.flatMap(point => [
    point.clone().addScaledVector(normal, half), point.clone().addScaledVector(normal, -half),
  ])
  // An axis aligned conservative collider must retain measurable thickness even
  // when the pane is parallel to a world axis.
  return pointBounds(volumeCorners, .003)
}

export { updateDoorClearance }

function settings(kind, points, options, heightAt) {
  if (kind !== 'greenhouse') throw new RangeError('Choose greenhouse as the structure kind.')
  if (!options || typeof options !== 'object' || Array.isArray(options))
    throw new TypeError('Expected an options object.')
  if (!Array.isArray(points) || points.length !== 2)
    throw new RangeError('A greenhouse needs two end-centres on one straight axis.')
  const [a, b] = points
  if (![a?.x, a?.z, b?.x, b?.z].every(Number.isFinite))
    throw new TypeError('Use finite greenhouse end-centres.')
  const length = Math.hypot(b.x - a.x, b.z - a.z)
  if (length < 3 - EPS || length > 20 + EPS)
    throw new RangeError('Choose a greenhouse axis between 3 and 20 m.')
  if (typeof heightAt !== 'function') throw new TypeError('Expected a terrain height function.')

  const profile = options.profile ?? 'gable'
  if (!['gable', 'arched', 'tunnel'].includes(profile))
    throw new RangeError('Choose gable, arched or tunnel for the profile.')
  const defaultSkin = profile === 'tunnel' ? 'film' : 'glass'
  const skin = options.skin ?? defaultSkin
  if (!['glass', 'film'].includes(skin)) throw new RangeError('Choose glass or film for the skin.')
  const width = range(options.width, 'width', 2, 10, 3.6)
  const bay = range(options.bay, 'bay', .6, 3, 1.2)
  const height = range(options.height, 'height', 1.8, 6, profile === 'tunnel' ? 2.7 : 3.35)
  const eaveHeight = range(options.eaveHeight, 'eaveHeight', 1.4, 4, profile === 'gable' ? 2.3 : 2.2)
  if (profile !== 'tunnel' && height - eaveHeight < .35)
    throw new RangeError('Keep at least 0.35 m between the eave and ridge.')
  const plinthHeight = range(options.plinthHeight, 'plinthHeight', 0, .8, profile === 'tunnel' ? .06 : .32)
  const door = options.door ?? 'open'
  if (!['open', 'leaf', 'none'].includes(door)) throw new RangeError('Choose open, leaf or none for the door.')
  const doorAt = options.doorAt ?? 'start'
  if (!['start', 'end'].includes(doorAt)) throw new RangeError('Choose start or end for doorAt.')
  const doorWidth = range(options.doorWidth, 'doorWidth', .65, 1.8, 1)
  const requestedDoorHeight = range(options.doorHeight, 'doorHeight', 1.5, 2.65, 2.05)
  const doorAngle = range(options.doorAngle, 'doorAngle', 0, 95, 0)
  const roofVents = options.roofVents ?? false
  if (typeof roofVents !== 'boolean') throw new TypeError('Expected a boolean for roofVents.')
  if (roofVents && profile === 'tunnel') throw new RangeError('Roof vents are available on glazed profiles.')
  if (roofVents && skin !== 'glass') throw new RangeError('Roof vents require a glass skin.')
  const ventAngle = range(options.ventAngle, 'ventAngle', 0, 45, 0)
  const detail = options.detail ?? 'full'
  if (!['full', 'low'].includes(detail)) throw new TypeError('Expected full or low detail.')
  const seed = options.seed ?? 19
  if (!Number.isInteger(seed) || seed < 0 || seed > 0xffffffff)
    throw new RangeError('Use an unsigned 32-bit seed.')

  return {
    a, b, length, profile, skin, width, bay, height, eaveHeight, plinthHeight,
    door, doorAt, doorWidth, requestedDoorHeight, doorAngle, roofVents, ventAngle, detail, seed, heightAt,
    bayCount: Math.max(1, Math.ceil(length / bay)),
    ventBayIndex: Math.floor(Math.max(1, Math.ceil(length / bay)) / 2),
  }
}

function measureFrame(s) {
  const { a, b, length, width, bayCount, profile, plinthHeight, heightAt } = s
  const dx = (b.x - a.x) / length, dz = (b.z - a.z) / length
  // Local +Z points right when looking from the start toward the end.
  const rx = -dz, rz = dx
  const world = (station, across, y) => vec(a.x + station * dx + across * rx, y, a.z + station * dz + across * rz)
  const groundAt = (station, across) => {
    const p = world(station, across, 0)
    const y = heightAt(p.x, p.z)
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return finite elevations.')
    return y
  }
  const stations = Array.from({ length: bayCount + 1 }, (_, i) => length * i / bayCount)
  const heights = []
  for (const station of stations) {
    for (const across of [-width / 2, 0, width / 2]) heights.push(groundAt(station, across))
  }
  // Interior floor samples catch a small hump between the support stations.
  for (let i = 0; i < bayCount; i++) {
    const station = (stations[i] + stations[i + 1]) / 2
    for (const across of [-width / 2, -width / 4, 0, width / 4, width / 2])
      heights.push(groundAt(station, across))
  }
  const datum = Math.max(...heights)
  const eaveY = datum + s.eaveHeight
  const crownY = datum + s.height
  const doorHeight = Math.min(s.requestedDoorHeight, s.eaveHeight - .22, s.height - .32)
  if (s.door !== 'none' && doorHeight < 1.42)
    throw new RangeError('The sampled ground leaves too little clear height for the entrance.')
  const sections = stations.map(station => ({
    station,
    leftGround: xyz(world(station, -width / 2, groundAt(station, -width / 2))),
    rightGround: xyz(world(station, width / 2, groundAt(station, width / 2))),
    eaveLeft: xyz(world(station, -width / 2, eaveY)),
    crown: xyz(world(station, 0, crownY)),
    eaveRight: xyz(world(station, width / 2, eaveY)),
  }))
  return { dx, dz, rx, rz, world, groundAt, stations, datum, eaveY, crownY, doorHeight, sections, bayCount }
}

function crossProfile(s, frame, station) {
  const { width, profile, plinthHeight } = s
  const { world, groundAt, eaveY, crownY } = frame
  const base = across => groundAt(station, across) + plinthHeight
  if (profile === 'gable') {
    return [
      { across: -width / 2, y: base(-width / 2), name: 'leftBase' },
      { across: -width / 2, y: eaveY, name: 'leftEave' },
      { across: 0, y: crownY, name: 'ridge' },
      { across: width / 2, y: eaveY, name: 'rightEave' },
      { across: width / 2, y: base(width / 2), name: 'rightBase' },
    ].map(p => ({ ...p, point: world(station, p.across, p.y) }))
  }
  // Every second rib section lines up with a purlin and a glazing seam.
  const steps = profile === 'tunnel' ? 16 : 20
  const sideY = across => profile === 'tunnel' ? base(across) : eaveY
  const first = { across: -width / 2, y: groundAt(station, -width / 2) + plinthHeight }
  const last = { across: width / 2, y: groundAt(station, width / 2) + plinthHeight }
  const points = []
  if (profile === 'arched') points.push(first, { across: -width / 2, y: eaveY })
  for (let i = 0; i <= steps; i++) {
    const t = i / steps, across = -width / 2 + width * t
    const normalized = 2 * t - 1
    const crown = Math.sqrt(Math.max(0, 1 - normalized * normalized))
    const baseLine = (1 - t) * sideY(-width / 2) + t * sideY(width / 2)
    const y = profile === 'arched'
      ? eaveY + (crownY - eaveY) * crown
      : baseLine + (crownY - baseLine) * crown
    points.push({ across, y })
  }
  if (profile === 'arched') points.push({ across: width / 2, y: eaveY })
  points.push(last)
  // Collapse coincident endpoints at the arch spring to keep the surface clean.
  const compact = points.filter((p, i) => !i || Math.hypot(p.across - points[i - 1].across, p.y - points[i - 1].y) > 1e-5)
  return compact.map((p, i) => ({ ...p, name: i === 0 ? 'leftBase' : i === compact.length - 1 ? 'rightBase' : undefined,
    point: world(station, p.across, p.y) }))
}

function sectionAt(s, frame, station, across) {
  const { width, profile, plinthHeight } = s
  const y0 = frame.groundAt(station, -width / 2) + plinthHeight
  const y1 = frame.groundAt(station, width / 2) + plinthHeight
  const t = Math.max(0, Math.min(1, (across + width / 2) / width))
  if (profile === 'gable') {
    const y = Math.abs(across) <= EPS ? frame.crownY
      : frame.eaveY + (frame.crownY - frame.eaveY) * (1 - Math.abs(across) / (width / 2))
    return frame.world(station, across, y)
  }
  const normalized = 2 * t - 1
  const arch = Math.sqrt(Math.max(0, 1 - normalized * normalized))
  if (profile === 'arched') {
    if (Math.abs(across) >= width / 2 - EPS) return frame.world(station, across, frame.eaveY)
    return frame.world(station, across, frame.eaveY + (frame.crownY - frame.eaveY) * arch)
  }
  return frame.world(station, across, (1 - t) * y0 + t * y1 + (frame.crownY - ((1 - t) * y0 + t * y1)) * arch)
}

function normalFor(a, b, c) {
  return b.clone().sub(a).cross(c.clone().sub(a)).normalize()
}

function seededTone(color, seed, index) {
  const tone = .96 + random(seed ^ Math.imul(index + 1, 8191)) * .08
  const channel = shift => Math.min(255, Math.round(((color >> shift) & 255) * tone))
  return (channel(16) << 16) | (channel(8) << 8) | channel(0)
}

function panel(model, role, material, color, corners, uvSize, info = {}) {
  const area1 = corners[1].clone().sub(corners[0]).cross(corners[2].clone().sub(corners[0]))
  const area2 = corners[2].clone().sub(corners[0]).cross(corners[3].clone().sub(corners[0]))
  if (area1.lengthSq() < 1e-10 || area2.lengthSq() < 1e-10) return null
  const [u, v] = uvSize
  const tint = seededTone(color, model.plan.seed, model.plan.parts.length)
  return model.add(role, material, tint, info, batch => {
    const greenhouse = model.plan.greenhouse
    const verticalTone = point => {
      if (material !== 'glass' && material !== 'film') return 1
      const height = Math.max(0, Math.min(1, (point.y - greenhouse.floorY) / (greenhouse.crownY - greenhouse.floorY)))
      // A restrained sky wash gives translucent panels a readable height gradient.
      return (material === 'glass' ? .88 : .94) + height * (material === 'glass' ? .16 : .08)
    }
    const triangle = (a, b, c, uvA, uvB, uvC) => {
      const n = normalFor(a, b, c)
      const ia = batch.vertex(a, n, uvA[0], uvA[1], verticalTone(a))
      const ib = batch.vertex(b, n, uvB[0], uvB[1], verticalTone(b))
      const ic = batch.vertex(c, n, uvC[0], uvC[1], verticalTone(c))
      batch.indices.push(ia, ib, ic)
    }
    triangle(corners[0], corners[1], corners[2], [0, 0], [u, 0], [u, v])
    triangle(corners[0], corners[2], corners[3], [0, 0], [u, v], [0, v])
    // Opaque plinths need a real inside face, unlike the two-sided glazing.
    if (role === 'plinth-panel') backAndEdges(batch, corners, area1.normalize().multiplyScalar(-.045))
  })
}

function addMember(model, role, material, color, centers, across, width, height, info = {}) {
  const sections = centers.map(center => ({ center, across: across.clone(), vertical: up.clone() }))
  return member(model, role, material, color, sections, width, height, { info, bevel: model.full ? .006 : 0 })
}

function frameMembers(model, s, frame) {
  const { width, profile, plinthHeight } = s
  const metalFrame = profile !== 'gable'
  const frameMaterial = metalFrame ? 'metal' : 'wood'
  const frameColor = metalFrame ? metal : timber
  const across = vec(frame.rx, 0, frame.rz)
  const stations = frame.stations

  // Footings and independent cross frames follow the actual terrain at each leg.
  for (const station of stations) {
    for (const side of [-1, 1]) {
      const acrossValue = side * width / 2
      const ground = frame.groundAt(station, acrossValue)
      const p = frame.world(station, acrossValue, ground)
      const footing = beam(model, 'footing', 'stone', stone,
        p.clone().addScaledVector(up, -.18), p, .22, .22,
        { info: { station, side, embed: .18 } })
      model.plan.footings.push({ id: footing.id, position: xyz(p), embed: .18 })
      const sill = frame.world(station, acrossValue, ground + plinthHeight)
      if (profile === 'gable') {
        beam(model, 'frame-post', frameMaterial, frameColor, sill,
          frame.world(station, acrossValue, frame.eaveY), .075, .085,
          { info: { station, side } })
      } else {
        const ribBase = frame.world(station, acrossValue, ground + plinthHeight)
        if (plinthHeight > .035)
          beam(model, 'arch-post', frameMaterial, frameColor, p, ribBase, .055, .055,
            { info: { station, side } })
      }
    }
    const ring = crossProfile(s, frame, station).map(p => p.point)
    if (profile === 'gable') {
      const left = frame.world(station, -width / 2, frame.eaveY)
      const ridge = frame.world(station, 0, frame.crownY)
      const right = frame.world(station, width / 2, frame.eaveY)
      const ridgeInset = .04
      const leftEnd = ridge.clone().add(left.clone().sub(ridge).normalize().multiplyScalar(ridgeInset))
      const rightEnd = ridge.clone().add(right.clone().sub(ridge).normalize().multiplyScalar(ridgeInset))
      beam(model, 'gable-rafter', 'wood', timberLight, left, leftEnd, .09, .065,
        { info: { station, side: 'left' } })
      beam(model, 'gable-rafter', 'wood', timberLight, rightEnd, right, .09, .065,
        { info: { station, side: 'right' } })
      beam(model, 'tie-beam', 'wood', timber, left, right, .12, .10,
        { info: { station } })
    } else {
      const path = ring.map(p => p.clone())
      strand(model, 'arch-rib', frameColor, path, metalFrame ? .055 : .065,
        { material: frameMaterial, stripe: false, sides: model.full ? 10 : 6,
          info: { station, profile } })
    }
  }

  // Longitudinal members are single planned parts, with measured support elevations.
  for (const side of [-1, 1]) {
    const z = side * width / 2
    for (let i = 0; i < stations.length - 1; i++) {
      const a = stations[i] + .015, b = stations[i + 1] - .015
      const baseCenters = [a, b].map(station => frame.world(station, z, frame.groundAt(station, z) + plinthHeight))
      // Recess the side faces at the post joint to avoid coplanar patches.
      addMember(model, 'base-rail', frameMaterial, frameColor, baseCenters, across, .07, .075,
        { side, bay: i })
    }
    const midCenters = stations.map(station => {
      const base = frame.groundAt(station, z) + plinthHeight
      return frame.world(station, z, base + (frame.eaveY - base) * .54)
    })
    if (profile !== 'tunnel') {
      addMember(model, 'side-rail', frameMaterial, frameColor, midCenters, across, .052, .05, { side, fraction: .54 })
      const eaveCenters = stations.map(station => frame.world(station, z, frame.eaveY))
      addMember(model, 'eave-rail', frameMaterial, frameColor, eaveCenters, across, .07, .065, { side })
    }
    if (profile === 'gable') {
      for (const fraction of [1/3, 2/3]) {
        const centers = stations.map(station => sectionAt(s, frame, station,
          side * width / 2 * (1 - fraction)))
        addMember(model, 'roof-purlin', frameMaterial, frameColor, centers, across, .052, .045,
          { side, fraction })
      }
    }
  }

  if (profile === 'gable') {
    addMember(model, 'ridge-purlin', 'wood', timber, stations.map(station => frame.world(station, 0, frame.crownY)),
      across, .075, .065, { station: 'ridge' })
  } else {
    const divisions = profile === 'tunnel' ? 8 : 10
    for (let i = 1; i < divisions; i++) {
      const acrossValue = -width / 2 + width * i / divisions
      const centers = stations.map(station => sectionAt(s, frame, station, acrossValue))
      addMember(model, 'purlin', frameMaterial, frameColor, centers, across, .045, .045,
        { across: acrossValue })
    }
  }

  // Bracing closes the first and last side bays without crossing the entrance.
  if (stations.length > 2) {
    for (const endIndex of [0, stations.length - 1]) {
      const neighbor = endIndex === 0 ? 1 : endIndex - 1
      for (const side of [-1, 1]) {
        let a, b
        if (profile === 'tunnel') {
          // A tunnel has no vertical eave. Set each diagonal on the measured
          // hoop/purlin intersections; the straight brace chord sits inside the arch.
          a = sectionAt(s, frame, stations[endIndex], side * width * .375)
          b = sectionAt(s, frame, stations[neighbor], side * width * .125)
        } else {
          const z = side * width / 2
          a = frame.world(stations[endIndex], z, frame.groundAt(stations[endIndex], z) + plinthHeight + .12)
          b = frame.world(stations[neighbor], z, frame.eaveY - .15)
        }
        beam(model, 'brace', frameMaterial, frameColor, a, b, .045, .045,
          { info: { side, end: endIndex === 0 ? 'start' : 'end' } })
      }
    }
  }
}

function addGlassWall(model, s, frame, stationA, stationB, side) {
  const { width, plinthHeight, skin } = s
  const z = side * width / 2
  const role = skin === 'film' ? 'film-sheet' : 'glass-pane'
  const material = skin === 'film' ? 'film' : 'glass'
  const tint = skin === 'film' ? film : glass
  const cuts = [0, .54, 1]
  for (let row = 0; row < cuts.length - 1; row++) {
    const fractionA = cuts[row], fractionB = cuts[row + 1]
    const baseA = frame.groundAt(stationA, z) + plinthHeight
    const baseB = frame.groundAt(stationB, z) + plinthHeight
    const top = frame.eaveY
    const yA0 = baseA + (top - baseA) * fractionA + .012
    const yA1 = baseA + (top - baseA) * fractionB - .012
    const yB0 = baseB + (top - baseB) * fractionA + .012
    const yB1 = baseB + (top - baseB) * fractionB - .012
    if (Math.min(yA1 - yA0, yB1 - yB0) < .035) continue
    const p0 = frame.world(stationA + .015, z, yA0)
    const p1 = frame.world(stationB - .015, z, yB0)
    const p2 = frame.world(stationB - .015, z, yB1)
    const p3 = frame.world(stationA + .015, z, yA1)
    panel(model, role, material, tint, [p0, p1, p2, p3], [stationB - stationA - .03, Math.max(yA1 - yA0, yB1 - yB0)],
      { side, bay: Math.round(stationA / ((stationB - stationA) || 1)), row })
  }
}

function addGableRoofPanes(model, s, frame, stationA, stationB, side) {
  const { width, skin } = s
  const role = skin === 'film' ? 'film-sheet' : 'glass-pane'
  const material = skin === 'film' ? 'film' : 'glass'
  const tint = skin === 'film' ? film : glass
  const segments = 3
  const bayIndex = Math.round(stationA / (s.length / s.bayCount))
  const ventBay = s.roofVents && side === 1 && bayIndex === s.ventBayIndex
  for (let j = 0; j < segments; j++) {
    // The vent sash replaces this pane. It never sits on top of a second glass layer.
    if (ventBay && j === 1) continue
    const f0 = j / segments, f1 = (j + 1) / segments
    const across0 = side * width / 2 * (1 - f0)
    const across1 = side * width / 2 * (1 - f1)
    const a0 = sectionAt(s, frame, stationA + .025, across0)
    const a1 = sectionAt(s, frame, stationA + .025, across1)
    const b0 = sectionAt(s, frame, stationB - .025, across0)
    const b1 = sectionAt(s, frame, stationB - .025, across1)
    panel(model, role, material, tint, [a0, b0, b1, a1],
      [stationB - stationA - .05, a1.distanceTo(a0)],
      { side, bay: stationA, roofRow: j })
  }
}

function addCurvedPanes(model, s, frame, stationA, stationB) {
  const { profile, width, skin } = s
  const divisions = profile === 'tunnel' ? 8 : 10
  const role = skin === 'film' ? 'film-sheet' : 'glass-pane'
  const material = skin === 'film' ? 'film' : 'glass'
  const tint = skin === 'film' ? film : glass
  const bayIndex = Math.round(stationA / (s.length / s.bayCount))
  const ventBay = s.roofVents && profile === 'arched' && bayIndex === s.ventBayIndex
  for (let j = 0; j < divisions; j++) {
    if (ventBay && j === Math.floor(divisions / 2) - 1) continue
    // Measure to the rail centres. Percentage insets left daylight on
    // every side and a particularly large gap at the vertical spring.
    const t0 = j / divisions, t1 = (j + 1) / divisions
    const z0 = -width / 2 + width * t0, z1 = -width / 2 + width * t1
    const p0 = sectionAt(s, frame, stationA + .015, z0)
    const p1 = sectionAt(s, frame, stationB - .015, z0)
    const p2 = sectionAt(s, frame, stationB - .015, z1)
    const p3 = sectionAt(s, frame, stationA + .015, z1)
    const arcLength = Math.hypot(p3.x - p0.x, p3.y - p0.y, p3.z - p0.z)
    panel(model, role, material, tint, [p0, p1, p2, p3], [stationB - stationA - .03, arcLength],
      { bay: stationA, acrossStart: z0, acrossEnd: z1 })
  }
}

function addPlinthPanes(model, s, frame, stationA, stationB, side) {
  if (s.plinthHeight < .04) return
  const z = side * s.width / 2
  const a0 = frame.groundAt(stationA, z), a1 = frame.groundAt(stationB, z)
  const p0 = frame.world(stationA + .018, z, frame.groundAt(stationA + .018, z) - .015)
  const p1 = frame.world(stationB - .018, z, frame.groundAt(stationB - .018, z) - .015)
  const p2 = frame.world(stationB - .018, z, a1 + s.plinthHeight)
  const p3 = frame.world(stationA + .018, z, a0 + s.plinthHeight)
  const corners = side < 0 ? [p0, p3, p2, p1] : [p0, p1, p2, p3]
  panel(model, 'plinth-panel', 'stone', stone, corners, [stationB - stationA - .036, s.plinthHeight], { side, bay: stationA })
}

function topAtAcross(s, frame, station, across) {
  const w = s.width, normalized = Math.max(-1, Math.min(1, 2 * across / w))
  if (s.profile === 'gable') return frame.eaveY + (frame.crownY - frame.eaveY) * (1 - Math.abs(normalized))
  const arch = Math.sqrt(Math.max(0, 1 - normalized * normalized))
  if (s.profile === 'arched') return Math.abs(normalized) > .999 ? frame.eaveY : frame.eaveY + (frame.crownY - frame.eaveY) * arch
  const t = (normalized + 1) / 2
  const baseA = frame.groundAt(station, -w / 2) + s.plinthHeight
  const baseB = frame.groundAt(station, w / 2) + s.plinthHeight
  const base = baseA * (1 - t) + baseB * t
  return base + (frame.crownY - base) * arch
}

// The leaf is rectangular and swings in a horizontal plane. Survey the
// complete arc once, so changing the pose never moves the jambs or sill.
function swingOpening(s, frame, station, outward) {
  const half=s.doorWidth/2, overlap=.03, hingeAcross=-half-overlap
  const leafStation=station+outward*.094
  let high=-Infinity, low=Infinity
  const span=s.doorWidth+2*overlap, steps=Math.ceil(span/.075)
  for(let i=0;i<=steps;i++){
    const d=span*i/steps
    for(const t of [-.145,0,.145]){
      const ground=frame.groundAt(station+t,hingeAcross+d)
      low=Math.min(low,ground)
      high=Math.max(high,ground)
    }
    for(let n=0;n<=38;n++){
      const a=degrees(95*n/38),u=Math.sin(a),v=Math.cos(a)
      for(const depth of [-.0275,.0275]){
        high=Math.max(high,frame.groundAt(leafStation+outward*(d*u+depth*v),hingeAcross+d*v-depth*u))
      }
    }
  }
  const sillY=high+.015
  const top=Math.min(frame.eaveY,topAtAcross(s,frame,station,-half-.09),topAtAcross(s,frame,station,half+.09))-.1
  const height=Math.min(frame.doorHeight,top-sillY)
  if(height<1.42||sillY-low>.4)
    throw new RangeError('Level the ground in front of the greenhouse door to clear its swing.')
  return {hingeAcross,leafStation,sillY,height,base:low-.065}
}

function addEndPanels(model, s, frame, end) {
  const { width, profile, skin, plinthHeight, door, doorAt, doorWidth } = s
  const station = end === 'start' ? 0 : s.length
  const panelStation = end === 'start' ? .012 : s.length - .012
  const role = skin === 'film' ? 'film-sheet' : 'glass-pane'
  const material = skin === 'film' ? 'film' : 'glass'
  const tint = skin === 'film' ? film : glass
  const doorHere = door !== 'none' && doorAt === end
  const halfDoor = doorWidth / 2
  const outward = end === 'start' ? -1 : 1
  const opening = doorHere && door === 'leaf' ? swingOpening(s,frame,station,outward) : null
  const height = opening?.height ?? frame.doorHeight
  const breaks = new Set([-width / 2, width / 2])
  const divisions = profile === 'gable' ? 8 : profile === 'tunnel' ? 10 : 12
  for (let i = 1; i < divisions; i++) breaks.add(-width / 2 + width * i / divisions)
  if (doorHere) { breaks.add(-halfDoor); breaks.add(halfDoor) }
  const across = [...breaks].sort((a, b) => a - b)
  const mullionMaterial = profile === 'gable' ? 'wood' : 'metal'
  const mullionColor = profile === 'gable' ? timberLight : metal
  if (skin === 'glass') for (const z of across.slice(1, -1)) {
    if (doorHere && Math.abs(z) <= halfDoor + .115) continue
    const bottom = frame.groundAt(station, z) + plinthHeight
    const top = topAtAcross(s, frame, station, z)
    if (top - bottom < .12) continue
    beam(model, 'end-mullion', mullionMaterial, mullionColor,
      frame.world(station, z, bottom), frame.world(station, z, top), .045, .045,
      { info: { end, across: z } })
  }
  for (let i = 0; i < across.length - 1; i++) {
    const z0 = across[i] + (skin === 'glass' || i === 0 ? .012 : 0)
    const z1 = across[i + 1] - (skin === 'glass' || i === across.length - 2 ? .012 : 0)
    if (z1 - z0 < .025) continue
    const mid = (z0 + z1) / 2
    const inDoor = doorHere && Math.abs(mid) < halfDoor - .005
    const floor0 = frame.groundAt(station, z0)
    const floor1 = frame.groundAt(station, z1)
    const base0 = floor0 + plinthHeight, base1 = floor1 + plinthHeight
    const top0 = topAtAcross(s, frame, station, z0)
    const top1 = topAtAcross(s, frame, station, z1)
    const doorTop0 = (opening?.sillY ?? floor0) + height
    const doorTop1 = (opening?.sillY ?? floor1) + height
    const paneBottom0 = inDoor ? Math.max(base0, doorTop0) : base0
    const paneBottom1 = inDoor ? Math.max(base1, doorTop1) : base1
    const a = frame.world(panelStation, z0, paneBottom0)
    const b = frame.world(panelStation, z1, paneBottom1)
    const c = frame.world(panelStation, z1, top1 - .008)
    const d = frame.world(panelStation, z0, top0 - .008)
    if (c.y > b.y + .035 && d.y > a.y + .035) {
      panel(model, role, material, tint, [a, b, c, d], [z1 - z0, Math.max(c.y - b.y, d.y - a.y)],
        { end, acrossStart: z0, acrossEnd: z1, aboveDoor: inDoor })
    }
    if (!inDoor && plinthHeight > .04) {
      const q0 = frame.world(panelStation, z0, frame.groundAt(panelStation, z0) - .015)
      const q1 = frame.world(panelStation, z1, frame.groundAt(panelStation, z1) - .015)
      const q2 = frame.world(panelStation, z1, base1)
      const q3 = frame.world(panelStation, z0, base0)
      const corners = end === 'start' ? [q0, q1, q2, q3] : [q0, q3, q2, q1]
      panel(model, 'plinth-panel', 'stone', stone, corners, [z1 - z0, plinthHeight], { end })
    }
  }
  if (doorHere) {
    const foot = sign => frame.world(station, sign*(halfDoor+.045),frame.groundAt(station,sign*(halfDoor+.045)))
    const left = frame.world(station,-halfDoor,opening?.sillY ?? frame.groundAt(station,-halfDoor))
    const right = frame.world(station,halfDoor,opening?.sillY ?? frame.groundAt(station,halfDoor))
    const topLeft = frame.world(station,-halfDoor,left.y+height)
    const topRight = frame.world(station,halfDoor,right.y+height)
    const jambColor = profile === 'gable' ? timberLight : metal
    const jambMaterial = profile === 'gable' ? 'wood' : 'metal'
    const forward = vec(frame.dx, 0, frame.dz)
    const acrossAxis = vec(frame.rx, 0, frame.rz)
    const posts = []
    for (const sign of [-1,1]) {
      const side=sign<0?'left':'right',position=foot(sign)
      const footing = beam(model, 'footing', 'stone', stone,
        position.clone().addScaledVector(up, -.14), position, .18, .18,
        { across:acrossAxis,info: { station, side: 'door-' + side, embed: .14 } })
      model.plan.footings.push({ id: footing.id, position: xyz(position), embed: .14 })
      const head=position.clone().setY(sign<0?topLeft.y:topRight.y)
      posts.push(head)
      beam(model, 'door-jamb', jambMaterial, jambColor, position, head, .09, .085,
        { across:acrossAxis,info:{end,side} })
    }
    beam(model, 'door-header', jambMaterial, jambColor, posts[0].clone().addScaledVector(up,.055),
      posts[1].clone().addScaledVector(up,.055),.12,.11,{across:forward,info:{end,clearWidth:doorWidth,clearHeight:height}})
    let moving = null
    if (opening) {
      const {leafStation,hingeAcross:leftAcross,sillY,base}=opening
      const axis=vec(0,outward,0), rightAcross=-leftAcross
      const leftBottomY=sillY+.008, rightBottomY=leftBottomY
      const leftTopY=sillY+height-.008, rightTopY=leftTopY
      const sill=beam(model,'door-sill','stone',stone,
        frame.world(station,-halfDoor,(sillY+base)/2),frame.world(station,halfDoor,(sillY+base)/2),
        .29,sillY-base,{across:forward,info:{end}})
      model.plan.surfaces.push({id:sill.id,role:'greenhouse-floor',below:sillY-base,
        points:[[-1,-1],[-1,1],[1,1],[1,-1]].map(([i,j])=>xyz(frame.world(station+i*.145,j*halfDoor,sillY)))})
      const closedCorners = [
        frame.world(leafStation, leftAcross, leftBottomY),
        frame.world(leafStation, rightAcross, rightBottomY),
        frame.world(leafStation, rightAcross, rightTopY),
        frame.world(leafStation, leftAcross, leftTopY),
      ]
      const pivot = closedCorners[0].clone()
      const angle = s.doorAngle
      const corners = closedCorners.map(point => rotatePoint(point, pivot, axis, angle))
      const partIds = [], sockets = []
      const movingBeam = (role, a, b, beamWidth, beamHeight, info = {}, material = jambMaterial, color = jambColor,
        sectionAcross = forward.clone().applyAxisAngle(axis, degrees(angle))) => {
        const part = beam(model, role, material, color,
          rotatePoint(a, pivot, axis, angle), rotatePoint(b, pivot, axis, angle), beamWidth, beamHeight,
          { across: sectionAcross, info: { end, ...info } })
        partIds.push(part.id)
        return part
      }

      // Real stiles and rails surround the moving glazing.
      const stileCenterInset = .0425
      movingBeam('door-stile', frame.world(leafStation, leftAcross + stileCenterInset, leftBottomY),
        frame.world(leafStation, leftAcross + stileCenterInset, leftTopY), .055, .065, { side: 'hinge' })
      movingBeam('door-stile', frame.world(leafStation, rightAcross - stileCenterInset, rightBottomY),
        frame.world(leafStation, rightAcross - stileCenterInset, rightTopY), .055, .065, { side: 'latch' })
      // The rails terminate on the stile inner faces, so their caps meet the
      // stiles without overlapping a full half-section.
      const railStart = leftAcross + stileCenterInset + .0325
      const railEnd = rightAcross - stileCenterInset - .0325
      for (const [rail, fraction, size] of [['bottom', .03, .055], ['middle', .54, .045], ['top', .97, .055]]) {
        const y0 = leftBottomY + (leftTopY - leftBottomY) * fraction
        const y1 = rightBottomY + (rightTopY - rightBottomY) * fraction
        movingBeam('door-rail', frame.world(leafStation, railStart, y0), frame.world(leafStation, railEnd, y1),
          size, .05, { rail })
      }

      const glazingInset = .071
      const glassBottom = .065
      const glassTopInset = .065
      const glassBehind = forward.clone().multiplyScalar(-outward * .008)
      const closedGlazingCorners = [
        frame.world(leafStation, leftAcross + glazingInset, leftBottomY + glassBottom).add(glassBehind),
        frame.world(leafStation, rightAcross - glazingInset, rightBottomY + glassBottom).add(glassBehind),
        frame.world(leafStation, rightAcross - glazingInset, rightTopY - glassTopInset).add(glassBehind),
        frame.world(leafStation, leftAcross + glazingInset, leftTopY - glassTopInset).add(glassBehind),
      ]
      const doorMaterial = skin === 'film' ? 'film' : 'glass'
      const glazingCorners = closedGlazingCorners.map(point => rotatePoint(point, pivot, axis, angle))
      const leafNormal = normalFor(...glazingCorners.slice(0, 3))
      const leaf = panel(model, 'door-leaf', doorMaterial, skin === 'film' ? film : glass, glazingCorners,
        [rightAcross - leftAcross - glazingInset * 2, height - glassBottom - glassTopInset],
        { end, hingeSide: 'left', colliderBounds: colliderBounds(glazingCorners, leafNormal) })
      if (leaf) partIds.push(leaf.id)

      // Hinges have a stationary pin and three straps bonded to the sash.
      const hingeBottom = sillY + .12, hingeTop = sillY + height - .12
      const pin = strand(model, 'door-hinge-pin', metal,
        [frame.world(leafStation, leftAcross, hingeBottom), frame.world(leafStation, leftAcross, hingeTop)],
        .018, { material: 'metal', stripe: false, sides: model.full ? 8 : 6, info: { end } })
      for (const fraction of [.18, .5, .82]) {
        const y = hingeBottom + (hingeTop - hingeBottom) * fraction
        const seat=beam(model,'door-hinge-plate','metal',metal,
          frame.world(station+outward*.0725,leftAcross-.048,y),
          frame.world(station+outward*.0725,leftAcross-.008,y),
          .060,.043,{across:forward,info:{end,hinge:sockets.length}})
        const strap = movingBeam('door-hinge-strap', frame.world(leafStation, leftAcross, y),
          frame.world(leafStation+outward*.030,leftAcross+.071,y), .014, .039, { hinge: sockets.length }, 'metal', metal)
        sockets.push({ id: 'hinge-' + sockets.length,
          pivot: xyz(frame.world(leafStation, leftAcross, y)), axis: xyz(axis),
          fixedPartId: pin.id, seatPartId:seat.id, movingPartId: strap.id })
      }

      // The outside lever and through spindle stay attached to the latch stile.
      const handleAcross = rightAcross - stileCenterInset
      const handleBase = frame.world(leafStation, handleAcross,
        sillY + height * .57)
      const handleOut = forward.clone().multiplyScalar(outward)
      const handlePoints = [
        handleBase.clone().addScaledVector(handleOut, -.012),
        handleBase.clone().addScaledVector(handleOut, .035),
        handleBase.clone().addScaledVector(handleOut, .035).addScaledVector(acrossAxis, -.105),
      ]
      movingBeam('door-handle-spindle', handleBase.clone().addScaledVector(handleOut, -.012),
        handleBase.clone().addScaledVector(handleOut, .035), .024, .024, { side: 'outside' }, 'metal', metal, up.clone())
      movingBeam('door-handle', handleBase.clone().addScaledVector(handleOut, .035),
        handleBase.clone().addScaledVector(handleOut, .035).addScaledVector(acrossAxis, -.105),
        .016, .018, { side: 'outside' }, 'metal', metal)

      const subdivisions = Math.max(1, Math.ceil(angle / 5))
      const sweepAngles = Array.from({ length: subdivisions + 1 }, (_, index) => angle * index / subdivisions)
      const sweep = sweepAngles.map(value => {
        return closedCorners.map(point => rotatePoint(point, pivot, axis, value))
      })
      const leafWidth = Math.hypot(rightAcross - leftAcross, rightBottomY - leftBottomY)
      const clearance = {
        ...updateDoorClearance({ width: doorWidth, leafWidth }, angle),
        sweptBounds: pointBounds([
          ...sweep.flat(), ...sweepAngles.flatMap(value => handlePoints.map(point => rotatePoint(point, pivot, axis, value))),
        ], .045),
        swingPath: sweep.map(atAngle => xyz(atAngle[1])),
      }
      moving = {
        pivot: xyz(pivot), axis: xyz(axis), angle, partIds, corners: corners.map(xyz),
        restCorners: closedCorners.map(xyz), glazingCorners: glazingCorners.map(xyz),
        restGlazingCorners: closedGlazingCorners.map(xyz), leafId: leaf?.id ?? null,
        leafWidth, clearance, sockets, hingePinId: pin.id,
      }
    }
    const threshold = frame.world(station, 0, opening?.sillY ?? frame.groundAt(station, 0) + .015)
    const direction = end === 'start' ? vec(-frame.dx, 0, -frame.dz) : vec(frame.dx, 0, frame.dz)
    model.plan.connectors.push({ id: end, position: xyz(threshold), direction: xyz(direction), width: doorWidth })
    const clearOpening = [xyz(left), xyz(right), xyz(topRight), xyz(topLeft)]
    model.plan.greenhouse.door = {
      end, mode: door, width: doorWidth, height,
      threshold: xyz(threshold), leftJamb: xyz(left), rightJamb: xyz(right),
      topLeft: xyz(topLeft), topRight: xyz(topRight), clearOpening,
      ...(moving ?? { angle: 0, partIds: [], corners: null, pivot: null, axis: null, sockets: [] }),
      obstruction: moving?.leafId ? { id: moving.leafId, bounds: null, colliderBounds: null } : null,
    }
  } else {
    const direction = end === 'start' ? vec(-frame.dx, 0, -frame.dz) : vec(frame.dx, 0, frame.dz)
    model.plan.connectors.push({ id: end, position: xyz(frame.world(station, 0, frame.groundAt(station, 0) + .015)), direction: xyz(direction), width: 0 })
  }
}

function addRoofVents(model, s, frame) {
  if (!s.roofVents) return []
  const vents = []
  const start = s.length * s.ventBayIndex / s.bayCount + .06
  const end = s.length * (s.ventBayIndex + 1) / s.bayCount - .06
  let across0, across1, side = 1
  if (s.profile === 'gable') {
    across0 = s.width / 2 * (1 - (1 / 3 + .015))
    across1 = s.width / 2 * (1 - (2 / 3 - .015))
  } else {
    const divisions = 10
    const j = Math.floor(divisions / 2) - 1
    across0 = -s.width / 2 + s.width * j / divisions + .012 * s.width
    across1 = -s.width / 2 + s.width * (j + 1) / divisions - .012 * s.width
  }
  const acrossSign = Math.sign(across1 - across0)
  const axis = vec(frame.dx, 0, frame.dz).multiplyScalar(-acrossSign).normalize()
  const rawPoint = (station, across) => sectionAt(s, frame, station, across)
  const normalAt = (station, across) => {
    const ds = Math.min(.01, Math.max(.001, s.length - station))
    const da = Math.min(.01, Math.max(.001, s.width / 2 - Math.abs(across)))
    const center = rawPoint(station, across)
    const along = rawPoint(Math.min(s.length, station + ds), across).sub(center)
    let cross = rawPoint(station, Math.min(s.width / 2, across + da)).sub(center)
    if (cross.lengthSq() < 1e-8) cross = center.clone().sub(rawPoint(station, Math.max(-s.width / 2, across - da)))
    let normal = along.cross(cross).normalize()
    if (normal.y < 0) normal.negate()
    return normal
  }
  const onSkin = (station, across, lift = .012) => {
    const point = rawPoint(station, across)
    return point.addScaledVector(normalAt(station, across), lift)
  }
  const seatInset = .024
  const seatStart = start + .008, seatEnd = end - .008
  const seatAcross0 = across0 + acrossSign * .006
  const seatAcross1 = across1 - acrossSign * .006
  const fixedPartIds = [], hingeSockets = []
  const seatRails = [
    strand(model, 'roof-vent-seat', metal, [onSkin(seatStart, across0), onSkin(seatEnd, across0)], .018,
      { material: 'metal', stripe: false, sides: model.full ? 8 : 6, info: { edge: 'hinge' } }),
    strand(model, 'roof-vent-seat', metal, [onSkin(seatStart, across1), onSkin(seatEnd, across1)], .018,
      { material: 'metal', stripe: false, sides: model.full ? 8 : 6, info: { edge: 'latch' } }),
  ]
  const endRailPoints = station => Array.from({ length: 5 }, (_, i) =>
    onSkin(station, seatAcross0 + (seatAcross1 - seatAcross0) * i / 4))
  seatRails.push(
    strand(model, 'roof-vent-seat', metal, endRailPoints(seatStart), .018,
      { material: 'metal', stripe: false, sides: model.full ? 8 : 6, info: { edge: 'start' } }),
    strand(model, 'roof-vent-seat', metal, endRailPoints(seatEnd), .018,
      { material: 'metal', stripe: false, sides: model.full ? 8 : 6, info: { edge: 'end' } }),
  )
  fixedPartIds.push(...seatRails.map(part => part.id))

  const leafStart = start + seatInset, leafEnd = end - seatInset
  const leafAcross0 = across0 + acrossSign * seatInset
  const leafAcross1 = across1 - acrossSign * seatInset
  const restCorners = [
    onSkin(leafStart, leafAcross0, .027),
    onSkin(leafEnd, leafAcross0, .027),
    onSkin(leafEnd, leafAcross1, .027),
    onSkin(leafStart, leafAcross1, .027),
  ]
  const pivot = restCorners[0].clone()
  const angle = s.ventAngle
  const corners = restCorners.map(point => rotatePoint(point, pivot, axis, angle))
  const partIds = []
  const movingStrand = (role, points, diameter, info = {}) => {
    const moved = points.map(point => rotatePoint(point, pivot, axis, angle))
    const part = strand(model, role, metal, moved, diameter,
      { material: 'metal', stripe: false, sides: model.full ? 8 : 6, info,
        radial: up.clone().applyAxisAngle(axis, degrees(angle)) })
    partIds.push(part.id)
    return part
  }
  movingStrand('roof-vent-sash', [
    onSkin(leafStart, leafAcross0, .027), onSkin(leafEnd, leafAcross0, .027),
  ], .018, { edge: 'hinge' })
  movingStrand('roof-vent-sash', [
    onSkin(leafStart, leafAcross1, .027), onSkin(leafEnd, leafAcross1, .027),
  ], .018, { edge: 'latch' })
  movingStrand('roof-vent-sash', Array.from({ length: 5 }, (_, i) =>
    onSkin(leafStart, leafAcross0 + (leafAcross1 - leafAcross0) * i / 4, .027)), .018, { edge: 'start' })
  movingStrand('roof-vent-sash', Array.from({ length: 5 }, (_, i) =>
    onSkin(leafEnd, leafAcross0 + (leafAcross1 - leafAcross0) * i / 4, .027)), .018, { edge: 'end' })

  // The pin sticks out through the two end eyes. Coaxial barrel and
  // hinge caps cannot share the same end plane.
  const along = restCorners[1].clone().sub(restCorners[0]).normalize()
  const hingeStart = restCorners[0].clone().addScaledVector(along,-.015)
  const hingeEnd = restCorners[1].clone().addScaledVector(along,.015)
  const hinge = strand(model, 'roof-vent-hinge', metal, [hingeStart, hingeEnd], .014,
    { material: 'metal', stripe: false, sides: model.full ? 8 : 6 })
  fixedPartIds.push(hinge.id)
  for (const fraction of [.2, .5, .8]) {
    const station = leafStart + (leafEnd - leafStart) * fraction
    const moving = onSkin(station, leafAcross0, .027)
    const strapEnd = onSkin(station, leafAcross0 + acrossSign * .052, .027)
    const strap = movingStrand('roof-vent-hinge-strap', [moving, strapEnd], .012, { station })
    const fixed = onSkin(station, across0, .012)
    const support = strand(model, 'roof-vent-hinge-support', metal, [fixed, moving], .012,
      { material: 'metal', stripe: false, sides: model.full ? 8 : 6, info: { station } })
    fixedPartIds.push(support.id)
    hingeSockets.push({ id: 'hinge-' + hingeSockets.length, pivot: xyz(moving), axis: xyz(axis),
      fixedPartId: support.id, pinPartId: hinge.id, seatPartId: seatRails[0].id, movingPartId: strap.id })
  }

  const paneInsetAlong = .006
  const paneInsetAcross = .005
  const paneAcross0 = leafAcross0 + acrossSign * paneInsetAcross
  const paneAcross1 = leafAcross1 - acrossSign * paneInsetAcross
  const glassCorners = [
    onSkin(leafStart + paneInsetAlong, paneAcross0, .027),
    onSkin(leafEnd - paneInsetAlong, paneAcross0, .027),
    onSkin(leafEnd - paneInsetAlong, paneAcross1, .027),
    onSkin(leafStart + paneInsetAlong, paneAcross1, .027),
  ].map(point => rotatePoint(point, pivot, axis, angle))
  const leafNormal = normalFor(...glassCorners.slice(0, 3))
  const leaf = panel(model, 'roof-vent-leaf', 'glass', glass, glassCorners,
    [leafEnd - leafStart - paneInsetAlong * 2, Math.abs(paneAcross1 - paneAcross0)],
    { side, stationStart: leafStart, stationEnd: leafEnd,
      colliderBounds: colliderBounds(glassCorners, leafNormal) })
  if (leaf) partIds.push(leaf.id)

  const widthAt = points => {
    const hingeCenter = points[0].clone().add(points[1]).multiplyScalar(.5)
    const freeCenter = points[2].clone().add(points[3]).multiplyScalar(.5)
    return Math.hypot(freeCenter.x - hingeCenter.x, freeCenter.z - hingeCenter.z)
  }
  const clearanceHeight = Math.max(corners[2].y - restCorners[2].y, corners[3].y - restCorners[3].y)
  const vent = {
    id: leaf?.id, hingeId: hinge.id, from: xyz(hingeStart), to: xyz(hingeEnd),
    pivot: xyz(pivot), axis: xyz(axis), angle, partIds, fixedPartIds, corners: corners.map(xyz),
    restCorners: restCorners.map(xyz), glazingCorners: glassCorners.map(xyz),
    restGlazingCorners: [
      onSkin(leafStart + paneInsetAlong, paneAcross0, .027),
      onSkin(leafEnd - paneInsetAlong, paneAcross0, .027),
      onSkin(leafEnd - paneInsetAlong, paneAcross1, .027),
      onSkin(leafStart + paneInsetAlong, paneAcross1, .027),
    ].map(xyz),
    sockets: hingeSockets,
    clearance: {
      angle,
      height: clearanceHeight,
      horizontalInset: Math.max(0, widthAt(restCorners) - widthAt(corners)),
      bounds: pointBounds(corners, .018),
      aperture: { stationStart: start, stationEnd: end, acrossStart: across0, acrossEnd: across1 },
    },
  }
  vents.push(vent)
  return vents
}

export function buildGreenhouse(kind, points, options = {}, heightAt = () => 0, site) {
  const s = settings(kind, points, options, heightAt)
  const frame = measureFrame(s)
  const { width, length, profile, skin } = s
  frame.sections = frame.sections.map(section => ({
    ...section,
    profile: crossProfile(s, frame, section.station).map(point => ({
      ...(point.name ? { name: point.name } : {}), across: point.across, point: xyz(point.point),
    })),
  }))
  const model = new Assembly({
    kind, anchors: points, closed: false, axisLength: length, seed: s.seed, detail: s.detail,
    width, parts: [], footings: [], connectors: [], surfaces: [],
    greenhouse: {
      profile, skin, length, width, bay: length / frame.bayCount, bayCount: frame.bayCount,
      eaveY: frame.eaveY, crownY: frame.crownY, floorY: frame.datum,
      doorAngle: s.doorAngle, ventAngle: s.ventAngle,
      door: null, sections: frame.sections, vents: [],
    },
  })
  frameMembers(model, s, frame)
  for (let i = 0; i < frame.stations.length - 1; i++) {
    const a = frame.stations[i], b = frame.stations[i + 1]
    if (profile === 'gable') {
      for (const side of [-1, 1]) {
        addPlinthPanes(model, s, frame, a, b, side)
        addGlassWall(model, s, frame, a, b, side)
        addGableRoofPanes(model, s, frame, a, b, side)
      }
    } else {
      addCurvedPanes(model, s, frame, a, b)
      for (const side of [-1, 1]) {
        addPlinthPanes(model, s, frame, a, b, side)
        if (profile === 'arched') addGlassWall(model, s, frame, a, b, side) // the arch starts at the eave
      }
    }
  }
  addEndPanels(model, s, frame, 'start')
  addEndPanels(model, s, frame, 'end')
  model.plan.greenhouse.vents = addRoofVents(model, s, frame)

  const floor = [
    frame.world(0, -width / 2, frame.groundAt(0, -width / 2)),
    frame.world(length, -width / 2, frame.groundAt(length, -width / 2)),
    frame.world(length, width / 2, frame.groundAt(length, width / 2)),
    frame.world(0, width / 2, frame.groundAt(0, width / 2)),
  ].map(xyz)
  const floorSections = []
  const floorRows = 4
  for (let i = 0; i < frame.stations.length - 1; i++) {
    for (let row = 0; row < floorRows; row++) {
      const z0 = -width / 2 + width * row / floorRows
      const z1 = -width / 2 + width * (row + 1) / floorRows
      const a = frame.stations[i], b = frame.stations[i + 1]
      const points = [
        frame.world(a, z0, frame.groundAt(a, z0)),
        frame.world(b, z0, frame.groundAt(b, z0)),
        frame.world(b, z1, frame.groundAt(b, z1)),
        frame.world(a, z1, frame.groundAt(a, z1)),
      ].map(xyz)
      const surface = { id: `greenhouse-floor-${i}-${row}`, role: 'greenhouse-floor', points }
      model.plan.surfaces.push(surface)
      floorSections.push(surface)
    }
  }
  model.plan.greenhouse.floor = floor
  model.plan.greenhouse.floorSections = floorSections

  const { group, plan } = model.compile()
  if (plan.greenhouse.door?.obstruction?.id) {
    const door = plan.greenhouse.door
    const leaf = plan.parts.find(part => part.id === door.obstruction.id)
    if (leaf) {
      door.obstruction.bounds = leaf.bounds
      door.obstruction.colliderBounds = leaf.colliderBounds ?? leaf.bounds
    }
    const movingParts = plan.parts.filter(part => door.partIds.includes(part.id))
    if (door.clearance) {
      door.clearance.bounds = unionBounds(movingParts.map(part => part.bounds))
      door.clearance.colliderBounds = unionBounds(movingParts.map(part => part.colliderBounds ?? part.bounds))
    }
  }
  for (const vent of plan.greenhouse.vents) {
    const leaf = plan.parts.find(part => part.id === vent.id)
    if (leaf) vent.obstruction = { id: leaf.id, bounds: leaf.bounds, colliderBounds: leaf.colliderBounds ?? leaf.bounds }
    const movingParts = plan.parts.filter(part => vent.partIds.includes(part.id))
    vent.clearance.bounds = unionBounds(movingParts.map(part => part.bounds))
    vent.clearance.colliderBounds = unionBounds(movingParts.map(part => part.colliderBounds ?? part.bounds))
  }
  for (const mesh of group.children) {
    if (mesh.name === 'glass' || mesh.name === 'film') {
      mesh.material.transparent = true
      mesh.material.opacity = mesh.name === 'film' ? .38 : .38
      mesh.material.depthWrite = false
      mesh.material.side = DoubleSide
      mesh.material.roughness = mesh.name === 'film' ? .72 : .3
      mesh.material.metalness = 0
      mesh.material.needsUpdate = true
      // Glass and film do not cast an opaque shadow. The frame carries the structure shadow.
      mesh.castShadow = false
      mesh.receiveShadow = false
    }
  }
  return { group, plan }
}
