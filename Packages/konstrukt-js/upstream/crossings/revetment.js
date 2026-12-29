import { preparePath } from '../stone/path.js'
import { Assembly, beam, member, random, up, vec, xyz } from './geometry.js'

const cedar = 0xc28b52
const oak = 0x996238
const walnut = 0x713e28
const steel = 0x515a60

const limits = {
  height: [.45, 3],
  bay: [.7, 2.4],
  freeboard: [0, .8],
  embedDepth: [.25, 2]
}

function finite(value, name) {
  if (!Number.isFinite(value)) throw new TypeError(name + ' must be finite.')
  return value
}

function ranged(input, name, fallback) {
  const [min, max] = limits[name]
  const value = input[name] === undefined ? fallback : finite(input[name], name)
  if (value < min || value > max) {
    throw new RangeError(name + ' must be from ' + min + ' to ' + max + ' m.')
  }
  return value
}

function settings(input = {}) {
  if (!input || typeof input !== 'object' || Array.isArray(input)) {
    throw new TypeError('Expected an options object.')
  }
  const o = {
    detail: input.detail ?? 'full',
    seed: input.seed ?? 7,
    height: ranged(input, 'height', 1.15),
    bay: ranged(input, 'bay', 1.5),
    freeboard: ranged(input, 'freeboard', .15),
    embedDepth: ranged(input, 'embedDepth', .55),
    waterSide: input.waterSide ?? 'right',
    pileShape: input.pileShape ?? 'round'
  }
  if (!['full', 'low'].includes(o.detail)) throw new RangeError('Choose detail from full, low.')
  if (!Number.isInteger(o.seed) || o.seed < 0 || o.seed > 0xffffffff) {
    throw new RangeError('Use an unsigned 32-bit seed.')
  }
  if (!['left', 'right'].includes(o.waterSide)) {
    throw new RangeError('Choose waterSide from left, right.')
  }
  if (!['round', 'square'].includes(o.pileShape)) {
    throw new RangeError('Choose pileShape from round, square.')
  }
  if (input.topY !== undefined) {
    if (input.height !== undefined) throw new RangeError('Choose either absolute topY or relative height, not both.')
    finite(input.topY, 'topY')
    if (Math.abs(input.topY) > 1e5) throw new RangeError('topY must be a local elevation.')
    o.topY = input.topY
  }
  return o
}

function waterSampler(site) {
  const value = site?.water
  if (value === undefined || value === null) return () => null
  if (typeof value !== 'function' && !Number.isFinite(value)) {
    throw new TypeError('site.water must be a function, finite elevation, or null.')
  }
  return (x, z) => {
    const level = typeof value === 'function' ? value.call(site, x, z) : value
    if (level == null) return null
    if (!Number.isFinite(level) || Math.abs(level) > 1e5) {
      throw new TypeError('waterAt must return a finite local elevation or null.')
    }
    return level
  }
}

function pathFrame(path, probe, s) {
  const before = path.at(Math.max(0, s - probe))
  const after = path.at(Math.min(path.length, s + probe))
  let dx = after.x - before.x
  let dz = after.z - before.z
  let length = Math.hypot(dx, dz)
  if (length < 1e-8) {
    const a = path.at(Math.max(0, s - .01))
    const b = path.at(Math.min(path.length, s + .01))
    dx = b.x - a.x
    dz = b.z - a.z
    length = Math.hypot(dx, dz)
  }
  if (length < 1e-8) throw new RangeError('The revetment path has no stable tangent.')
  const tangent = vec(dx / length, 0, dz / length)
  return { tangent, across: vec(-tangent.z, 0, tangent.x) }
}

function intervalSamples(start, end, spacing) {
  const count = Math.max(1, Math.ceil((end - start) / spacing))
  return Array.from({ length: count + 1 }, (_, index) =>
    index === count ? end : start + (end - start) * index / count)
}

function pathSamples(stations, spacing) {
  const result = [stations[0]]
  for (let i = 0; i < stations.length - 1; i++) {
    const a = stations[i], b = stations[i + 1]
    const count = Math.max(1, Math.ceil((b - a) / spacing))
    for (let j = 1; j <= count; j++) result.push(j === count ? b : a + (b - a) * j / count)
  }
  return result
}

function triangle(batch, points, outward, uv, tone) {
  let [a, b, c] = points
  let [ua, ub, uc] = uv
  let normal = b.clone().sub(a).cross(c.clone().sub(a))
  if (normal.lengthSq() < 1e-16) return
  if (outward && normal.dot(outward) < 0) {
    ;[b, c] = [c, b]
    ;[ub, uc] = [uc, ub]
    normal.negate()
  }
  normal.normalize()
  const ia = batch.vertex(a, normal, ua[0], ua[1], tone)
  const ib = batch.vertex(b, normal, ub[0], ub[1], tone)
  const ic = batch.vertex(c, normal, uc[0], uc[1], tone)
  batch.indices.push(ia, ib, ic)
}

function quad(batch, points, outward, uv, tone) {
  triangle(batch, [points[0], points[1], points[2]], outward,
    [uv[0], uv[1], uv[2]], tone)
  triangle(batch, [points[0], points[2], points[3]], outward,
    [uv[0], uv[2], uv[3]], tone)
}

function emitLagging(model, path, frameAt, profileAt, side, bayIndex,
  start, end, course, courses) {
  const postHalf = .085
  const structuralLap = .02
  const a = start + postHalf - structuralLap
  const b = end - postHalf + structuralLap
  if (b - a < .22) return null
  const sampleSpacing = model.full ? .3 : .62
  const samples = intervalSamples(a, b, sampleSpacing)
  const thickness = .055
  const boardOffset = side * .05
  const palette = [cedar, oak, 0xad7846, 0xa97749, 0xb88a59]
  const toneKey = model.plan.seed ^ Math.imul(bayIndex + 1, 0x45d9f3b) ^ Math.imul(course + 3, 0x119de1f3)
  const color = palette[Math.floor(random(toneKey) * palette.length)]
  const edgesAt = profile => {
    const clearHeight = profile.topY - .14 - profile.baseY
    const step = clearHeight / courses
    const low = course === 0
      ? profile.baseY - .012
      : profile.baseY + step * course + .002
    // House the upper board in a deeper rebate than the pile bearing.
    // This also keeps their end grain distinct during the assembly animation.
    const high = course === courses - 1
      ? profile.topY - .14 + .008
      : profile.baseY + step * (course + 1) - .002
    return { low, high }
  }
  const startEdges = edgesAt(profileAt(a)), endEdges = edgesAt(profileAt(b))
  const mid = edgesAt(profileAt((a + b) / 2))
  const boardHeight = mid.high - mid.low
  const startXZ = path.at(a, boardOffset), endXZ = path.at(b, boardOffset)
  const from = vec(startXZ.x, (startEdges.low + startEdges.high) / 2, startXZ.z)
  const to = vec(endXZ.x, (endEdges.low + endEdges.high) / 2, endXZ.z)
  const data = {
    from: xyz(from), to: xyz(to), width: thickness, height: boardHeight,
    length: from.distanceTo(to),
    bay: bayIndex, course, courses, stationStart: a, stationEnd: b,
    thickness, boardHeight, waterSide: side > 0 ? 'right' : 'left'
  }
  return model.add('lagging', 'wood', color, data, batch => {
    const panels = samples.map(s => {
      const profile = profileAt(s)
      const { low, high } = edgesAt(profile)
      if (high - low < .025) throw new RangeError('The surveyed revetment course became too thin.')
      const xz = path.at(s, boardOffset)
      const across = frameAt(s).across
      const center = vec(xz.x, 0, xz.z)
      const edge = thickness / 2
      const negativeLow = center.clone().addScaledVector(across, -edge).setY(low)
      const negativeHigh = center.clone().addScaledVector(across, -edge).setY(high)
      const positiveLow = center.clone().addScaledVector(across, edge).setY(low)
      const positiveHigh = center.clone().addScaledVector(across, edge).setY(high)
      return {
        s, across,
        waterLow: side > 0 ? positiveLow : negativeLow,
        waterHigh: side > 0 ? positiveHigh : negativeHigh,
        landLow: side > 0 ? negativeLow : positiveLow,
        landHigh: side > 0 ? negativeHigh : positiveHigh,
        negativeLow, negativeHigh, positiveLow, positiveHigh,
        low, high
      }
    })
    const tone = .96 + random(toneKey + 19) * .08
    for (let i = 0; i < panels.length - 1; i++) {
      const p = panels[i], q = panels[i + 1]
      const waterNormal = frameAt((p.s + q.s) / 2).across.clone().multiplyScalar(side)
      const u0 = p.s - a, u1 = q.s - a
      const lowV0 = p.low - profileAt(a).baseY, lowV1 = q.low - profileAt(a).baseY
      const highV0 = p.high - profileAt(a).baseY, highV1 = q.high - profileAt(a).baseY
      quad(batch, [p.waterLow, q.waterLow, q.waterHigh, p.waterHigh], waterNormal,
        [[u0, lowV0], [u1, lowV1], [u1, highV1], [u0, highV0]], tone)
      quad(batch, [p.landHigh, q.landHigh, q.landLow, p.landLow], waterNormal.clone().negate(),
        [[u0, highV0], [u1, highV1], [u1, lowV1], [u0, lowV0]], tone)
      quad(batch, [p.negativeHigh, p.positiveHigh, q.positiveHigh, q.negativeHigh], up,
        [[u0, -thickness / 2], [u0, thickness / 2], [u1, thickness / 2], [u1, -thickness / 2]], tone)
      quad(batch, [p.negativeLow, p.positiveLow, q.positiveLow, q.negativeLow], up.clone().negate(),
        [[u0, thickness / 2], [u0, -thickness / 2], [u1, -thickness / 2], [u1, thickness / 2]], tone)
    }
    const first = panels[0], last = panels.at(-1)
    const firstTangent = frameAt(first.s).tangent.clone().negate()
    const lastTangent = frameAt(last.s).tangent
    const endUv = [[0, 0], [thickness, 0], [thickness, first.high - first.low], [0, first.high - first.low]]
    quad(batch, [first.negativeLow, first.positiveLow, first.positiveHigh, first.negativeHigh], firstTangent, endUv, tone)
    const lastUv = [[0, 0], [thickness, 0], [thickness, last.high - last.low], [0, last.high - last.low]]
    quad(batch, [last.positiveLow, last.negativeLow, last.negativeHigh, last.positiveHigh], lastTangent, lastUv, tone)
  })
}

function addRoundPile(model, center, topY, groundY, embed, frame, station, index, waterSide) {
  const diameter = .17
  const radius = diameter / 2
  const bottomY = groundY - embed
  const data = {
    from: { x: center.x, y: bottomY, z: center.z },
    to: { x: center.x, y: topY, z: center.z },
    width: diameter, height: diameter, diameter,
    length: topY - bottomY, station, pileIndex: index,
    groundY, embed, waterSide, shape: 'round'
  }
  return model.add('pile', 'wood', walnut, data, batch => {
    const sides = model.full ? 10 : 7
    const tone = .88 + random(model.plan.seed ^ Math.imul(index + 1, 0x27d4eb2d)) * .2
    const lower = [], upper = []
    const tangent = frame.tangent
    const across = frame.across
    for (let i = 0; i < sides; i++) {
      const angle = -Math.PI * 2 * i / sides
      const p = center.clone().addScaledVector(tangent, Math.cos(angle) * radius)
        .addScaledVector(across, Math.sin(angle) * radius)
      lower.push(p.clone().setY(bottomY))
      upper.push(p.clone().setY(topY))
    }
    for (let i = 0; i < sides; i++) {
      const j = (i + 1) % sides
      const middle = -Math.PI * 2 * (i + .5) / sides
      const radial = tangent.clone().multiplyScalar(Math.cos(middle))
        .addScaledVector(across, Math.sin(middle)).normalize()
      const distance = radius * Math.PI * 2 * i / sides
      quad(batch, [lower[i], lower[j], upper[j], upper[i]], radial,
        [[distance, 0], [distance + radius * Math.PI * 2 / sides, 0],
          [distance + radius * Math.PI * 2 / sides, topY - bottomY], [distance, topY - bottomY]], tone)
    }
    const topCenter = center.clone().setY(topY)
    const bottomCenter = center.clone().setY(bottomY)
    for (let i = 0; i < sides; i++) {
      const j = (i + 1) % sides
      const uv = [[0, 0], [radius * Math.cos(-Math.PI * 2 * i / sides), radius * Math.sin(-Math.PI * 2 * i / sides)],
        [radius * Math.cos(-Math.PI * 2 * j / sides), radius * Math.sin(-Math.PI * 2 * j / sides)]]
      triangle(batch, [topCenter, upper[i], upper[j]], up, uv, tone * .84)
      triangle(batch, [bottomCenter, lower[j], lower[i]], up.clone().negate(),
        [uv[0], uv[2], uv[1]], tone * .84)
    }
  })
}

export function buildRevetment(kind, points, options = {}, heightAt = () => 0, site) {
  if (kind !== 'revetment') throw new RangeError('Unknown revetment kind.')
  if (typeof heightAt !== 'function') throw new TypeError('heightAt must be a function.')
  if (site != null && (typeof site !== 'object' || Array.isArray(site))) {
    throw new TypeError('site must be an object when supplied.')
  }
  const o = settings(options)
  const path = preparePath(points, .42)
  if (path.closed) throw new RangeError('A revetment needs an open path with two ends.')
  const side = o.waterSide === 'right' ? 1 : -1
  const probe = Math.min(path.length * .23, Math.max(.18, .42 * .41))
  const frameAt = s => pathFrame(path, probe, s)
  const waterAt = waterSampler(site)
  const ground = (x, z) => {
    const value = heightAt.call(site, x, z)
    if (!Number.isFinite(value) || Math.abs(value) > 1e5) {
      throw new TypeError('heightAt must return a finite local elevation.')
    }
    return value
  }
  const pileOffset = .12
  const waleOffset = side * .22
  const capHeight = .14
  const capWidth = .42
  const pileSize = .17
  const bayCount = Math.max(1, Math.ceil(path.length / o.bay))
  const stations = Array.from({ length: bayCount + 1 }, (_, i) => path.length * i / bayCount)
  const cache = new Map()
  const profileAt = inputS => {
    const s = Math.min(path.length, Math.max(0, inputS))
    const key = s.toFixed(7)
    if (cache.has(key)) return cache.get(key)
    const center = path.at(s)
    const baseY = ground(center.x, center.z)
    const pile = path.at(s, side * pileOffset)
    const pileGroundY = ground(pile.x, pile.z)
    const waterY = waterAt(pile.x, pile.z)
    const wet = waterY !== null && waterY > pileGroundY + 1e-5
    let topY = o.topY ?? baseY + o.height
    if (o.topY === undefined && wet) topY = Math.max(topY, waterY + o.freeboard)
    if (o.topY !== undefined && wet && waterY + o.freeboard > topY + 1e-6) {
      throw new RangeError('Absolute topY does not provide the requested freeboard at station ' + s.toFixed(2) + ' m.')
    }
    const wallHeight = topY - baseY
    if (wallHeight < limits.height[0] - 1e-7 || wallHeight > limits.height[1] + 1e-7) {
      throw new RangeError('The surveyed wall height at station ' + s.toFixed(2) + ' m must be from .45 to 3 m.')
    }
    const profile = { s, baseY, topY, pileGroundY, waterY, wet }
    cache.set(key, profile)
    return profile
  }

  const samples = pathSamples(stations, .32)
  const profiles = samples.map(profileAt)
  const plan = {
    kind, length: path.length, anchors: path.anchors, closed: false,
    detail: o.detail, seed: o.seed, parts: [], connectors: [], surfaces: [], footings: [],
    guides: [],
    profile: {
      topMode: o.topY === undefined ? 'relative' : 'absolute',
      height: o.topY === undefined ? o.height : undefined,
      topY: o.topY, bay: o.bay, freeboard: o.freeboard,
      embedDepth: o.embedDepth, waterSide: o.waterSide, pileShape: o.pileShape
    }
  }
  const model = new Assembly(plan)
  const pileParts = []
  for (let i = 0; i < stations.length; i++) {
    const s = stations[i]
    const frame = frameAt(s)
    const xz = path.at(s, side * pileOffset)
    const footingY = ground(xz.x, xz.z)
    const profile = profileAt(s)
    const pileTop = profile.topY - capHeight + .002
    if (pileTop <= footingY + .02)
      throw new RangeError('Pile ground reaches the cap. Move the wet face onto the exposed bank.')
    const center = vec(xz.x, 0, xz.z)
    const pile = o.pileShape === 'round'
      ? addRoundPile(model, center, pileTop, footingY, o.embedDepth, frame, s, i, o.waterSide)
      : beam(model, 'pile', 'wood', walnut,
        vec(xz.x, footingY - o.embedDepth, xz.z), vec(xz.x, pileTop, xz.z), pileSize, pileSize,
        { across: frame.tangent, bevel: model.full ? .008 : 0,
          info: { station: s, pileIndex: i, groundY: footingY, embed: o.embedDepth,
            waterSide: o.waterSide, shape: 'square' } })
    pileParts.push(pile)
    plan.footings.push({
      id: pile.id, position: { x: xz.x, y: footingY, z: xz.z }, embed: o.embedDepth,
      waterY: profile.waterY
    })
  }

  const capSections = pathSamples(stations, .34).map(s => {
    const frame = frameAt(s), center = path.at(s), profile = profileAt(s)
    return { center: vec(center.x, profile.topY - capHeight / 2, center.z),
      across: frame.across, vertical: up }
  })
  const cap = member(model, 'cap', 'wood', oak, capSections, capWidth, capHeight,
    { bevel: model.full ? .009 : 0,
      info: { stationStart: 0, stationEnd: path.length, topStartY: profileAt(0).topY,
        topEndY: profileAt(path.length).topY, bearing: 'pile-tops' } })

  const minimumClearHeight = Math.min(...profiles.map(p => p.topY - capHeight - p.baseY))
  const waleFractions = minimumClearHeight < .82 ? [.52] : [.34, .70]
  const wales = []
  for (let i = 0; i < waleFractions.length; i++) {
    const fraction = waleFractions[i]
    const sections = pathSamples(stations, model.full ? .36 : .72).map(s => {
      const frame = frameAt(s), xz = path.at(s, waleOffset), profile = profileAt(s)
      const clearHeight = profile.topY - capHeight - profile.baseY
      const centerY = profile.baseY + clearHeight * fraction
      return { center: vec(xz.x, centerY, xz.z), across: frame.across, vertical: up }
    })
    // Leave timber around the two terminal bolt holes.
    sections[0].center.addScaledVector(frameAt(0).tangent,-.065)
    sections.at(-1).center.addScaledVector(frameAt(path.length).tangent,.065)
    const wale = member(model, 'wale', 'wood', i ? walnut : cedar, sections, .14, .10,
      { bevel: model.full ? .006 : 0,
        info: { waleIndex: i, fraction, stationStart: 0, stationEnd: path.length,
          pileIds: pileParts.map(part => part.id) } })
    wales.push({ fraction, part: wale })
  }

  for (let bay = 0; bay < bayCount; bay++) {
    const start = stations[bay], end = stations[bay + 1]
    const bayProfileSamples = intervalSamples(start, end, .3).map(profileAt)
    const maximumClearHeight = Math.max(...bayProfileSamples.map(p => p.topY - capHeight - p.baseY))
    const courses = Math.max(1, Math.ceil(maximumClearHeight / .145))
    for (let course = 0; course < courses; course++) {
      emitLagging(model, path, frameAt, profileAt, side, bay, start, end, course, courses)
    }
  }

  if (model.full) {
    const waleOffsetMagnitude = .22
    const waleDepth = .14
    for (const [stationIndex, s] of stations.entries()) {
      const frame = frameAt(s)
      const profile = profileAt(s)
      const clearHeight = profile.topY - capHeight - profile.baseY
      for (const [waleIndex, { fraction, part }] of wales.entries()) {
        const y = profile.baseY + clearHeight * fraction
        const headStart = path.at(s, side * (pileOffset - .055))
        const headCenter = path.at(s, side * (waleOffsetMagnitude + waleDepth / 2 + .017))
        const a = vec(headStart.x, y, headStart.z)
        const b = vec(headCenter.x, y, headCenter.z)
        beam(model, 'bolt', 'metal', steel, a, b, .036, .036,
          { across: frame.tangent, bevel: .005,
            info: { station: s, pileId: pileParts[stationIndex].id, waleIds: [part.id],
              waleIndex, elevation: y,
              fastening: 'through-pile-and-wale' } })
      }
    }
  }

  const guidePoints = capSections.map(({ center }) =>
    ({ x: center.x, y: center.y + capHeight / 2, z: center.z }))
  plan.guides.push({ id: 'copingEdge', radius: capWidth / 2, points: guidePoints, partId: cap.id })
  for (const [index, s] of [0, path.length].entries()) {
    const frame = frameAt(s), center = path.at(s)
    const outward = frame.tangent.multiplyScalar(index ? 1 : -1)
    plan.connectors.push({
      id: index ? 'end' : 'start',
      position: { x: center.x, y: profileAt(s).topY, z: center.z },
      direction: xyz(outward), width: capWidth
    })
  }
  return model.compile()
}
