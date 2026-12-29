import { Assembly, beam, member, up, vec, xyz } from './geometry.js'
import { distance } from '../terrain/site.js'

const cedar = 0xc28b52
const oak = 0x996238
const walnut = 0x713e28
const finite = (value, name) => {
  if (!Number.isFinite(value)) throw new TypeError(name + ' must be finite.')
  return value
}

function settings(input = {}) {
  if (!input || typeof input !== 'object' || Array.isArray(input)) {
    throw new TypeError('Expected an options object.')
  }
  const {detail='full',seed=7,width=1.6,maxGrade=.2,railing='both',railingHeight=.94,headroom=1.9}=input
  const o = {detail,seed,width,maxGrade,railing,railingHeight,headroom:distance(headroom,'headroom')}
  if (!['full', 'low'].includes(o.detail)) throw new RangeError('Choose detail from full, low.')
  if (!Number.isInteger(o.seed) || o.seed < 0 || o.seed > 0xffffffff) {
    throw new RangeError('Use an unsigned 32-bit seed.')
  }
  if (!Number.isFinite(o.width) || o.width < 0.8 || o.width > 3) {
    throw new RangeError('Choose a width from 0.8 to 3 m.')
  }
  if (!Number.isFinite(o.maxGrade) || o.maxGrade <= 0 || o.maxGrade > 0.5) {
    throw new RangeError('Choose maxGrade in (0, 0.5].')
  }
  if (!['both', 'left', 'right', 'none'].includes(o.railing)) {
    throw new RangeError('Choose railing from both, left, right, none.')
  }
  if (!Number.isFinite(o.railingHeight) || o.railingHeight < 0.65 || o.railingHeight > 1.3) {
    throw new RangeError('Choose a railingHeight from 0.65 to 1.3 m.')
  }
  for (const key of ['startY', 'endY']) {
    if (input[key] !== undefined) {
      finite(input[key], key)
      if (Math.abs(input[key]) > 1e5) throw new RangeError(key + ' must be a local elevation.')
      o[key] = input[key]
    }
  }
  return o
}

function endpoints(points) {
  if (!Array.isArray(points) || points.length !== 2) {
    throw new RangeError('A shore ramp needs exactly two end centres.')
  }
  const [a, b] = points.map((point, i) => {
    if (!point || !Number.isFinite(point.x) || !Number.isFinite(point.z)
      || Math.max(Math.abs(point.x), Math.abs(point.z)) > 1e5) {
      throw new TypeError('Use finite local x and z coordinates for endpoint ' + i + '.')
    }
    return vec(point.x, 0, point.z)
  })
  const axis = b.clone().sub(a)
  const length = Math.hypot(axis.x, axis.z)
  if (length < 1-1e-8 || length > 12+1e-8) throw new RangeError('A shore ramp run must be from 1 to 12 m.')
  const forward = vec(axis.x / length, 0, axis.z / length)
  const across = vec(-forward.z, 0, forward.x)
  return { a, b, length, forward, across }
}

export function buildShoreRamp(kind, points, options = {}, heightAt = () => 0, site) {
  if (kind !== 'shoreRamp') throw new RangeError('Unknown shore ramp kind.')
  if (typeof heightAt !== 'function') throw new TypeError('heightAt must be a function.')
  const o = settings(options)
  const path = endpoints(points)
  const { a, length, forward, across } = path
  const ground = (x, z) => {
    const y = heightAt(x, z)
    if (!Number.isFinite(y) || Math.abs(y) > 1e5) {
      throw new TypeError('heightAt must return a finite local elevation.')
    }
    return y
  }
  const waterSource = site?.waterAt ?? site?.water
  const waterAt = (x, z) => {
    if (waterSource === undefined) return null
    const value = typeof waterSource === 'function'
      ? waterSource.call(site, x, z)
      : waterSource
    if (value == null) return null
    if (!Number.isFinite(value) || Math.abs(value) > 1e5) {
      throw new TypeError('waterAt must return a finite elevation or null.')
    }
    return value
  }
  const acrossSteps = 2 * Math.ceil(o.width / 0.48)
  const acrossSamples = Array.from({ length: acrossSteps + 1 }, (_, i) =>
    -o.width / 2 + o.width * i / acrossSteps)
  const highestGround = s => Math.max(...acrossSamples.map(offset => {
    const p = a.clone().addScaledVector(forward, s).addScaledVector(across, offset)
    return ground(p.x, p.z)
  }))

  const shoreY = highestGround(0)
  const dockY = highestGround(length)
  const startY = o.startY ?? shoreY + 0.035
  const endY = o.endY ?? Math.max(
    startY + Math.min(0.45, length * o.maxGrade),
    dockY + 0.035
  )
  const grade = (endY - startY) / length
  if (Math.max(Math.abs(startY),Math.abs(endY))>1e5)
    throw new RangeError('The fitted ramp exceeds local elevation limits.')
  if (Math.abs(grade) > o.maxGrade + 1e-8) {
    throw new RangeError('The requested rise exceeds maxGrade for this run.')
  }
  const rampTangent = vec(forward.x, grade, forward.z).normalize()
  const topY = s => startY + grade * s
  const point = (s, offset, y = topY(s)) => a.clone()
    .addScaledVector(forward, s).addScaledVector(across, offset).setY(y)

  // Sample the whole width, not just the painted centreline. A wet start is
  // invalid; water and earth under the remaining span are valid when below deck.
  const alongSteps = Math.max(8, Math.ceil(length / 0.2))
  for (let i = 0; i <= alongSteps; i++) {
    const s = length * i / alongSteps
    const y = topY(s)
    for (const offset of acrossSamples) {
      const p = point(s, offset)
      const g = ground(p.x, p.z)
      if (g >= y - 1e-5) {
        throw new RangeError('The site ground covers the ramp deck. Raise the ramp or clear the route.')
      }
      const water = waterAt(p.x, p.z)
      if (s <= 1e-8 && water !== null && water > g + 1e-5) {
        throw new RangeError('The shore ramp must start on dry ground.')
      }
      if (water !== null && water > y - 1e-5) {
        throw new RangeError('Water would overtop the ramp deck.')
      }
    }
  }

  const plan = {
    kind, width: o.width, length,
    anchors: [{ x: a.x, z: a.z }, { x: path.b.x, z: path.b.z }], closed: false,
    detail: o.detail, seed: o.seed, parts: [], connectors: [], surfaces: [], footings: [],
    profile: { startY, endY, grade, maxGrade: o.maxGrade }
  }
  const model = new Assembly(plan)
  for (const [i, s] of [0, length].entries()) {
    const center = point(s, 0)
    plan.connectors.push({
      id: i ? 'end' : 'start', position: xyz(center),
      direction: xyz(forward.clone().multiplyScalar(i ? 1 : -1)), width: o.width
    })
  }

  const plankThickness = 0.036
  const stringerHeight = 0.12
  const stringerWidth = 0.13
  const seatHeight = 0.07
  const seatDepth = 0.07
  const below = plankThickness + stringerHeight + seatHeight
  const stringerOffsets = o.width > 2.05
    ? [-o.width / 2 + 0.14, 0, o.width / 2 - 0.14]
    : [-o.width / 2 + 0.14, o.width / 2 - 0.14]

  // Each cross-plank is one semantic part. Its top face follows the measured
  // ramp plane, and adjacent walking surfaces reuse the exact same edge points.
  const plankCount = Math.max(4, Math.ceil(length / 0.18))
  for (let i = 0; i < plankCount; i++) {
    const aS = length * i / plankCount
    const bS = length * (i + 1) / plankCount
    const middle = (aS + bS) / 2
    const runWidth = (bS - aS) / Math.cos(Math.atan(grade))
    const center = point(middle, 0, topY(middle) - plankThickness / 2)
    const plank = member(model, 'deck-plank', 'wood', cedar,
      [center.clone().addScaledVector(across, -o.width / 2),
        center.clone().addScaledVector(across, o.width / 2)].map(center => ({
        center, across: rampTangent.clone().negate(), vertical: up
      })), runWidth, plankThickness, {
        bevel: 0, grainAcross: true,
        info: { stationStart: aS, stationEnd: bS }
      })
    const points = [point(aS, -o.width / 2), point(bS, -o.width / 2),
      point(bS, o.width / 2), point(aS, o.width / 2)].map(xyz)
    // Narrow ledges may lie between every height sample. Both landings
    // are already seated, so a collision must never silently lift the run.
    for (const mesh of site?.meshes ?? []) {
      if (mesh.lift(points,{above:o.headroom})>0)
        throw new RangeError('Rock intersects the shore ramp or its headroom. Reroute the ramp or change the end heights.')
    }
    plan.surfaces.push({ id: plank.id, role: 'deck', points, below })
  }

  // Continuous stringers sit immediately under the decking. Their end cuts
  // meet the connector planes exactly and cannot intrude into an attached deck.
  for (const offset of stringerOffsets) {
    member(model, 'stringer', 'wood', walnut,
      [0, length].map(s => ({
        center: point(s, offset, topY(s) - plankThickness - stringerHeight / 2),
        across, vertical: up
      })), stringerWidth, stringerHeight, { bevel: 0.006, info: { offset } })
  }

  function seat(s, role, depth = seatDepth) {
    const center = point(s, 0, topY(s) - plankThickness - stringerHeight - seatHeight / 2)
    return member(model, role, 'wood', oak,
      [center.clone().addScaledVector(across, -o.width / 2),
        center.clone().addScaledVector(across, o.width / 2)].map(center => ({
        center, across: rampTangent.clone().negate(), vertical: up
      })), depth / Math.cos(Math.atan(grade)), seatHeight,
      { bevel: 0.004, info: { station: s } })
  }

  // Keep the shore sill wholly on dry ground, moving it inward when the water
  // line begins close to the landing. The dock seat leaves room for host piles.
  const sillDepth = 0.08
  const sillDry = station => {
    for (const s of [station - sillDepth / 2, station, station + sillDepth / 2]) {
      for (const offset of acrossSamples) {
        const p = point(s, offset)
        const water = waterAt(p.x, p.z)
        if (water !== null && water > ground(p.x, p.z) + 1e-5) return false
      }
    }
    return true
  }
  let sillStation = Math.min(0.22, length / 4)
  const minSillStation = sillDepth / 2 + 0.01
  while (sillStation > minSillStation && !sillDry(sillStation)) {
    sillStation = Math.max(minSillStation, sillStation - 0.01)
  }
  if (!sillDry(sillStation)) throw new RangeError('The shore sill must bear on dry ground.')
  function pilesAt(s, support) {
    const seatBottom = support.from.y - seatHeight / 2
    for (const offset of stringerOffsets) {
      const p = point(s, offset)
      const soil = ground(p.x, p.z)
      if (soil >= seatBottom - 1e-5) continue
      if (seatBottom - (soil - 0.18) > 30) {
        throw new RangeError('A support pile would exceed 30 m. Raise the ground or lower the ramp.')
      }
      const pile = beam(model, 'pile', 'wood', walnut,
        vec(p.x, soil - 0.18, p.z), vec(p.x, seatBottom, p.z), 0.09, 0.09,
        { across: forward, info: { station: s, offset, groundY: soil } })
      plan.footings.push({ id: pile.id, position: { x: p.x, y: soil, z: p.z }, embed: 0.18 })
    }
  }

  const shoreSill = seat(sillStation, 'shore-sill', sillDepth)
  pilesAt(sillStation, shoreSill)
  const endSeat = seat(length - 0.20, 'end-seat')
  pilesAt(length - 0.20, endSeat)

  const supportBays = Math.max(1, Math.ceil(length / 2.1))
  for (let i = 1; i < supportBays; i++) {
    const s = length * i / supportBays
    const support = seat(s, 'support-seat')
    pilesAt(s, support)
  }

  if (o.railing !== 'none') {
    const postInset = 0.18
    const postCount = Math.max(1, Math.ceil((length - 2 * postInset) / 1.35))
    const posts = Array.from({ length: postCount + 1 }, (_, i) =>
      postInset + (length - 2 * postInset) * i / postCount)
    const sides = o.railing === 'both' ? [-1, 1] : [o.railing === 'left' ? -1 : 1]
    for (const side of sides) {
      const offset = side * (o.width / 2 - 0.055)
      for (const [i, s] of posts.entries()) {
        const base = point(s, offset)
        beam(model, 'guard-post', 'wood', walnut,
          base, base.clone().addScaledVector(up, o.railingHeight + 0.035), 0.075, 0.075,
          { across: forward, info: { station: s, side } })
        if (i === 0) continue
        const previous = posts[i - 1]
        const rail = (role, level, width, height, color) => member(model, role, 'wood', color,
          [previous, s].map(station => ({
            center: point(station, offset, topY(station) + level),
            across, vertical: up
          })), width, height, { bevel: 0.008, info: { side, stationStart: previous, stationEnd: s } })
        rail('handrail', o.railingHeight - 0.04, 0.09, 0.08, oak)
        if (o.detail === 'full') {
          rail('lower-rail', 0.22, 0.065, 0.055, walnut)
          const count = Math.ceil((s - previous) / 0.24)
          for (let j = 1; j < count; j++) {
            const station = previous + (s - previous) * j / count
            const baseAt = point(station, offset, topY(station) + 0.22)
            beam(model, 'baluster', 'wood', oak,
              baseAt, baseAt.clone().addScaledVector(up, o.railingHeight - 0.26),
              0.035, 0.035, { across: forward, info: { station, side } })
          }
        }
      }
    }
  }

  plan.shoreSill = shoreSill.id
  return model.compile()
}
