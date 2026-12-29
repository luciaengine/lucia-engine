import { Vector3 } from 'three'
import { assembler, swatch } from './solid.js'

const TAU = Math.PI * 2
const DEG = Math.PI / 180
const palettes = {
  limestone: [0xc1aa87, 0xbca885, 0xd1bea0, 0xa99982, 0xb9a892, 0x9f907c, 0xd5c4aa],
  sandstone: [0xc3ac85, 0xcdb38c, 0xbca987, 0xb69b77, 0xc5ac88],
}
const xyz = ({ x, y, z }) => ({ x, y, z })
const polar = (center, radius, angle, y) => new Vector3(
  center.x + radius * Math.cos(angle), y, center.z + radius * Math.sin(angle))
const clamp = (n, low, high) => Math.max(low, Math.min(high, n))

function value(options, key, initial, low, high, integer = false) {
  const n = options[key] === undefined ? initial : options[key]
  if (!Number.isFinite(n)) throw new TypeError('Expected a finite ' + key + ' in metres or degrees.')
  if (n < low || n > high || (integer && !Number.isInteger(n)))
    throw new RangeError('Choose ' + key + ' between ' + low + ' and ' + high + (integer ? ' as a whole number.' : '.'))
  return n
}

function layout(kind, points, options, heightAt) {
  if (kind !== 'radialSteps') throw new RangeError('Choose the radialSteps generator.')
  if (!options || typeof options !== 'object' || Array.isArray(options))
    throw new TypeError('Choose radial stair options as an object.')
  if (!Array.isArray(points) || points.length !== 2
      || !points.every(p => [p?.x, p?.z].every(n => Number.isFinite(n) && Math.abs(n) <= 1e5)))
    throw new TypeError('Give a centre and one point that marks the entrance direction.')
  const mode = options.mode ?? 'fan'
  if (!['fan', 'amphitheater'].includes(mode)) throw new RangeError('Choose fan or amphitheater mode.')
  const detail = options.detail ?? 'full'
  if (!['low', 'full'].includes(detail)) throw new RangeError('Choose low or full stone detail.')
  const stone = options.stone ?? 'limestone'
  if (!Object.hasOwn(palettes, stone)) throw new RangeError('Choose limestone or sandstone.')
  if (typeof heightAt !== 'function') throw new TypeError('heightAt(x, z) must be a function.')
  const allowed = new Set(['mode', 'detail', 'stone', 'seed', 'radius', 'steps', 'rise', 'tread', 'openingAngle', 'landingDepth'])
  if (Object.keys(options).some(key => !allowed.has(key)))
    throw new TypeError('Choose only mode, detail, stone, seed, radius, steps, rise, tread, openingAngle or landingDepth.')
  const [center, handle] = points
  const dx = handle.x - center.x, dz = handle.z - center.z
  const directionLength = Math.hypot(dx, dz)
  if (!Number.isFinite(directionLength) || directionLength < .05)
    throw new RangeError('Move the entrance direction handle at least 50 mm from the centre.')
  const angle = Math.atan2(dz, dx)
  const fan = mode === 'fan'
  const radius = value(options, 'radius', fan ? .45 : 1.25, fan ? .25 : .75, fan ? 1.5 : 3.2)
  const steps = value(options, 'steps', fan ? 5 : 3, fan ? 3 : 2, fan ? 8 : 6, true)
  const rise = value(options, 'rise', fan ? 1.0 : .9, fan ? .5 : .48, fan ? 1.6 : 1.8)
  const tread = value(options, 'tread', fan ? .34 : .54, .28, .64)
  const openingAngle = value(options, 'openingAngle', fan ? 125 : 60,
    fan ? 80 : 30, fan ? 170 : 190) * DEG
  const landingDepth = value(options, 'landingDepth', fan ? .7 : .85, .45, 1.3)
  const seed = options.seed ?? 1
  if (!Number.isInteger(seed) || !Number.isFinite(seed)) throw new TypeError('Choose an integer radial stair seed.')
  const riser = rise / steps
  const innerRadius = radius
  const stairOuter = fan ? innerRadius + landingDepth + steps * tread : innerRadius + steps * tread
  const outerRadius = fan ? stairOuter + landingDepth : stairOuter
  const entryRadius = fan ? outerRadius : outerRadius + landingDepth
  if (entryRadius > 8.5) throw new RangeError('The complete radial stair must fit inside an 8.5 m radius.')
  return { mode, fan, detail, stone, seed, center: { x: center.x, z: center.z }, angle,
    innerRadius, outerRadius, stairOuter, entryRadius, steps, rise, tread, riser, openingAngle,
    landingDepth, heightAt, cheekHeight: fan ? .44 : .34 }
}

function arcAngles(start, end, outerRadius, detail) {
  const maxArc = detail === 'full' ? .24 : .48
  const count = clamp(Math.ceil((end - start) * outerRadius / maxArc), 2, 384)
  return Array.from({ length: count + 1 }, (_, i) => start + (end - start) * i / count)
}

function radialNodes(inner, outer, detail) {
  const maxRun = detail === 'full' ? .30 : .52
  const count = Math.max(1, Math.ceil((outer - inner) / maxRun))
  return Array.from({ length: count + 1 }, (_, i) => inner + (outer - inner) * i / count)
}

function pointAt(site, radius, angle, y) {
  return polar(site.center, radius, angle, y)
}

function ground(site, radius, angle) {
  const p = pointAt(site, radius, angle, 0)
  const y = site.heightAt(p.x, p.z)
  if (!Number.isFinite(y) || Math.abs(y) > 1e5)
    throw new TypeError('heightAt(x, z) must return a finite local height in metres.')
  return y
}

function addContact(site, p) {
  const key = Math.round(p.x * 1e4) + ':' + Math.round(p.z * 1e4)
  if (site.contactKeys.has(key)) return
  site.contactKeys.add(key)
  site.plan.footings.push({ position: { x: p.x, y: p.y + .025, z: p.z }, embed: .025 })
}

function measureBand(site, inner, outer, angles, record = true) {
  const radii = radialNodes(inner, outer, site.detail)
  const bottoms = angles.map(angle => radii.map(radius => {
    const y = ground(site, radius, angle) - .025
    const p = pointAt(site, radius, angle, y)
    if (record) addContact(site, p)
    return p
  }))
  let low = Infinity, high = -Infinity
  for (const row of bottoms) for (const p of row) {
    low = Math.min(low, p.y)
    high = Math.max(high, p.y + .025)
  }
  return { radii, bottoms, low, high }
}

function makeMember(site, role, fields, tone = 1) {
  const color = swatch(palettes[site.stone], site.seed + site.plan.parts.length * 991, tone)
  return site.builder.member(role, fields, color)
}

function band(site, { role, surfaceRole, inner, outer, level, angles, label, closeInner = false,
  closeOuter = false, closeStart = false, closeEnd = false, tone = 1, surfaceFilter = null }) {
  const measured = measureBand(site, inner, outer, angles)
  const thickness = level - measured.low
  if (thickness > 3.5) throw new RangeError('The ground bank needs more than 3.5 m of fill under a tread.')
  const part = makeMember(site, role, { radiusStart: inner, radiusEnd: outer, topY: level,
    bottomY: measured.low, stationStart: angles[0], stationEnd: angles.at(-1), ...label }, tone)
  const { radii, bottoms } = measured, bottomAt = (i, j) => bottoms[i][j]
  const topAt = (radius, angle) => pointAt(site, radius, angle, level)
  for (let i = 1; i < angles.length; i++) {
    const a = angles[i - 1], b = angles[i]
    const top = [topAt(inner, a), topAt(inner, b), topAt(outer, b), topAt(outer, a)]
    part.quad(...top, tone)
    if (surfaceRole && (!surfaceFilter || surfaceFilter(top)))
      site.plan.surfaces.push({ id: part.part.id, role: surfaceRole, points: top.map(xyz), below: thickness })
    for (let j = 1; j < radii.length; j++) {
      const bottom = [bottomAt(i - 1, j - 1), bottomAt(i - 1, j), bottomAt(i, j), bottomAt(i, j - 1)]
      part.quad(...bottom, .62 * tone)
    }
  }
  const wall = points => part.quad(...points, .82 * tone)
  if (closeStart) for (let j = 1; j < radii.length; j++) {
    wall([topAt(radii[j - 1], angles[0]), topAt(radii[j], angles[0]),
      bottomAt(0, j), bottomAt(0, j - 1)])
  }
  if (closeEnd) for (let j = 1; j < radii.length; j++) {
    wall([topAt(radii[j - 1], angles.at(-1)), bottomAt(angles.length - 1, j - 1),
      bottomAt(angles.length - 1, j), topAt(radii[j], angles.at(-1))])
  }
  if (closeInner) for (let i = 1; i < angles.length; i++) {
    wall([topAt(inner, angles[i]), topAt(inner, angles[i - 1]),
      bottomAt(i - 1, 0), bottomAt(i, 0)])
  }
  if (closeOuter) for (let i = 1; i < angles.length; i++) {
    wall([topAt(outer, angles[i - 1]), topAt(outer, angles[i]),
      bottomAt(i, radii.length - 1), bottomAt(i - 1, radii.length - 1)])
  }
  return part.part.id
}

function riser(site, radius, lowerY, upperY, angles, outward, label) {
  if (Math.abs(upperY - lowerY) < 1e-8) return
  const part = makeMember(site, 'riser', { radius, bottomY: Math.min(lowerY, upperY),
    topY: Math.max(lowerY, upperY), stationStart: angles[0], stationEnd: angles.at(-1), ...label }, .91)
  for (let i = 1; i < angles.length; i++) {
    const a = angles[i - 1], b = angles[i]
    const lowA = pointAt(site, radius, a, lowerY), lowB = pointAt(site, radius, b, lowerY)
    const highA = pointAt(site, radius, a, upperY), highB = pointAt(site, radius, b, upperY)
    if (outward) part.quad(highA, highB, lowB, lowA, .91)
    else part.quad(lowA, lowB, highB, highA, .91)
  }
}

function sidePoint(site, theta, radius, centerOffset, across, y) {
  const tangentX = -Math.sin(theta), tangentZ = Math.cos(theta)
  const p = pointAt(site, radius, theta, y)
  p.x += tangentX * (centerOffset + across)
  p.z += tangentZ * (centerOffset + across)
  return p
}

function cheek(site, side, theta, inner, outer, treadY, step, { first = false, last = false } = {}) {
  const width = .20, wallHeight = .44, capThickness = .12, capWidth = .30
  const centerOffset = side < 0 ? -width / 2 : width / 2
  const point = (r, across, y) => sidePoint(site, theta, r, centerOffset, across, y)
  const floor = (r, across) => {
    const p = point(r, across, 0), y = site.heightAt(p.x, p.z)
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return a finite height in metres.')
    const q = new Vector3(p.x, y - .025, p.z)
    addContact(site, q)
    return q
  }
  const wallTop = treadY + wallHeight
  const wallCorners = [
    point(inner, -width / 2, wallTop), point(inner, width / 2, wallTop),
    point(outer, width / 2, wallTop), point(outer, -width / 2, wallTop)
  ]
  const bottomCorners = [floor(inner, -width / 2), floor(inner, width / 2),
    floor(outer, width / 2), floor(outer, -width / 2)]
  const wall = makeMember(site, 'cheek', { side, step, radiusStart: inner, radiusEnd: outer,
    bottomY: Math.min(...bottomCorners.map(p => p.y)), topY: wallTop })
  wall.quad(...wallCorners, 1.02)
  wall.quad(bottomCorners[0], bottomCorners[3], bottomCorners[2], bottomCorners[1], .64)
  wall.quad(wallCorners[0], wallCorners[3], bottomCorners[3], bottomCorners[0], .84)
  wall.quad(wallCorners[1], bottomCorners[1], bottomCorners[2], wallCorners[2], .84)
  if (first) wall.quad(wallCorners[1], wallCorners[0], bottomCorners[0], bottomCorners[1], .8)
  if (last) wall.quad(wallCorners[3], wallCorners[2], bottomCorners[2], bottomCorners[3], .8)

  const capPoint = (r, across, y) => point(r, side * (capWidth - width) / 2 + across * capWidth / width, y)
  const capBottom = [capPoint(inner, -width / 2, wallTop), capPoint(inner, width / 2, wallTop),
    capPoint(outer, width / 2, wallTop), capPoint(outer, -width / 2, wallTop)]
  const capTop = capBottom.map(p => p.clone().setY(p.y + capThickness))
  const cap = makeMember(site, 'cheek-cap', { side, step, radiusStart: inner, radiusEnd: outer,
    bottomY: wallTop, topY: wallTop + capThickness }, 1.06)
  cap.quad(...capTop, 1.08)
  cap.quad(capBottom[0], capBottom[3], capBottom[2], capBottom[1], .9)
  cap.quad(capTop[0], capTop[3], capBottom[3], capBottom[0], .96)
  cap.quad(capTop[1], capBottom[1], capBottom[2], capTop[2], .96)
  if (first) cap.quad(capTop[1], capTop[0], capBottom[0], capBottom[1], .9)
  if (last) cap.quad(capTop[3], capTop[2], capBottom[2], capBottom[3], .9)
}

// The pier is a separate stone beside the flight. Its inner face rests
// on the radial cut; adjoining cheek walls stop at its two end planes.
function abutment(site, side, theta, radius, baseTop, sideIndex) {
  const width = .38, depth = .34, capThickness = .12
  const centerOffset = side * width / 2
  const corner = (r, across, y) => sidePoint(site, theta, r, centerOffset, across, y)
  const r0 = radius - depth / 2, r1 = radius + depth / 2
  const a = corner(r0, -width / 2, 0), b = corner(r0, width / 2, 0)
  const c = corner(r1, width / 2, 0), d = corner(r1, -width / 2, 0)
  const ground = point => {
    const y = site.heightAt(point.x, point.z)
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return a finite height in metres.')
    const p = point.clone().setY(y - .025)
    addContact(site, p)
    return p
  }
  const bottom = [ground(a), ground(b), ground(c), ground(d)]
  const topY = baseTop + .68
  const top = [a.clone().setY(topY), b.clone().setY(topY), c.clone().setY(topY), d.clone().setY(topY)]
  const block = makeMember(site, 'abutment', { side, end: sideIndex, radius, bottomY: Math.min(...bottom.map(p => p.y)), topY })
  block.quad(...top, 1.01)
  block.quad(bottom[0], bottom[3], bottom[2], bottom[1], .65)
  block.quad(top[0], top[3], bottom[3], bottom[0], .83)
  block.quad(top[1], bottom[1], bottom[2], top[2], .83)
  block.quad(top[1], top[0], bottom[0], bottom[1], .83)
  block.quad(top[3], top[2], bottom[2], bottom[3], .83)
  const inset = -width / 2 - (side < 0 ? .018 : 0), outset = width / 2 + (side > 0 ? .018 : 0)
  const capTop = [corner(r0-.018,inset,topY+capThickness), corner(r0-.018,outset,topY+capThickness),
    corner(r1+.018,outset,topY+capThickness), corner(r1+.018,inset,topY+capThickness)]
  const cap = makeMember(site, 'abutment-cap', { side, end: sideIndex, radius,
    bottomY: topY, topY: topY + capThickness }, 1.09)
  cap.quad(...capTop, 1.1)
  cap.quad(top[0], top[3], top[2], top[1], .88)
  for (let i = 0; i < 4; i++) cap.quad(top[i], top[(i + 1) % 4], capTop[(i + 1) % 4], capTop[i], .94)
}

function disk(site, radius, level, angles) {
  const radial = radialNodes(0, radius, site.detail)
  const bottomRows = angles.map(angle => radial.map(r => {
    const y = ground(site, r, angle) - .025, p = pointAt(site, r, angle, y)
    addContact(site, p)
    return p
  }))
  const centerY = ground(site, 0, 0) - .025
  const center = pointAt(site, 0, 0, centerY)
  addContact(site, center)
  let low = centerY
  for (const row of bottomRows) for (const p of row) low = Math.min(low, p.y)
  const thickness = level - low
  if (thickness > 3.5) throw new RangeError('The ground bank needs more than 3.5 m of fill under the floor.')
  const part = makeMember(site, 'floor', { radius, topY: level, bottomY: low }, 1.02)
  const topCenter = pointAt(site, 0, 0, level)
  for (let i = 1; i < angles.length; i++) {
    const a = angles[i - 1], b = angles[i]
    const inner = [topCenter, pointAt(site, radius, b, level), pointAt(site, radius, a, level)]
    part.tri(...inner, 1.02)
    site.plan.surfaces.push({ id: part.part.id, role: 'floor', points: inner.map(xyz), below: thickness })
    const bottom = [center, bottomRows[i - 1][1], bottomRows[i][1]]
    part.tri(...bottom, .62)
    for (let j = 1; j < radial.length - 1; j++) {
      part.quad(bottomRows[i - 1][j], bottomRows[i - 1][j + 1], bottomRows[i][j + 1], bottomRows[i][j], .62)
    }
  }
  return part.part.id
}

function connector(site, id, radius, angle, y, width, direction) {
  return { id, position: xyz(pointAt(site, radius, angle, y)),
    direction: { x: direction * Math.cos(angle), y: 0, z: direction * Math.sin(angle) }, width }
}

function routeWidth(radius, angle) {
  return 2 * radius * Math.sin(angle / 2)
}

function fan(site) {
  const { innerRadius, landingDepth, steps, tread, rise, riser: risePerStep,
    angle, openingAngle, detail } = site
  const start = angle - openingAngle / 2, end = angle + openingAngle / 2
  const angles = arcAngles(start, end, site.entryRadius, detail)
  const topY = base => base + rise
  const boundaries = [innerRadius, innerRadius + landingDepth]
  for (let i = 1; i <= steps; i++) boundaries.push(innerRadius + landingDepth + i * tread)
  boundaries.push(boundaries.at(-1) + landingDepth)
  const levels = [rise, ...Array.from({ length: steps }, (_, i) => rise - (i + 1) * risePerStep), 0]
  const bottomY = 0
  // Solve the common floor datum from every step's own terrain sample.
  let datum = -Infinity
  for (let i = 0; i < levels.length; i++) {
    const measured = measureBand(site, boundaries[i], boundaries[i + 1], angles)
    datum = Math.max(datum, measured.high + .035 - levels[i])
  }
  const floorY = datum, top = topY(floorY)
  site.plan.radialSteps = { mode: 'fan', center: { x: site.center.x, y: floorY, z: site.center.z },
    direction: { x: Math.cos(angle), y: 0, z: Math.sin(angle) }, innerRadius,
    outerRadius: site.stairOuter, entryRadius: site.entryRadius, openingAngle: openingAngle / DEG,
    steps, rise, riser: risePerStep, going: tread, landingDepth, baseY: floorY, topY: top,
    openingWidth: routeWidth(site.entryRadius, openingAngle) }
  for (let i = 0; i < levels.length; i++) {
    const first = i === 0, last = i === levels.length - 1
    const role = first || last ? 'landing' : 'tread'
    const surfaceRole = role
    band(site, { role, surfaceRole, inner: boundaries[i], outer: boundaries[i + 1],
      level: floorY + levels[i], angles, label: { mode: 'fan', step: first ? -1 : last ? steps : i - 1 },
      closeInner: first, closeOuter: last,
      tone: first || last ? 1.03 : .97 })
    if (i > 0 && Math.abs(levels[i - 1] - levels[i]) > 1e-8)
      riser(site, boundaries[i], floorY + levels[i], floorY + levels[i - 1], angles, true,
        { mode: 'fan', step: i - 1 })
  }
  const edges = [[-1, start], [1, end]]
  for (const [side, theta] of edges) {
    for (let i = 0; i < levels.length; i++) {
      const from = boundaries[i] + (i === 1 ? .17 : 0)
      const to = boundaries[i + 1] - (i === 0 || i === levels.length - 1 ? .17 : 0)
      cheek(site, side, theta, from, to, floorY + levels[i], i, { first: true, last: true })
    }
    abutment(site, side, theta, boundaries[1], floorY + levels[0], 'upper')
    abutment(site, side, theta, boundaries.at(-1), floorY + levels.at(-1), 'entry')
  }
  const midRadius = (innerRadius + boundaries[1]) / 2
  const entryMid = site.entryRadius - landingDepth / 2
  site.plan.connectors.push(connector(site, 'landing', midRadius, angle, top,
    routeWidth(midRadius, openingAngle), -1))
  site.plan.connectors.push(connector(site, 'entry', entryMid, angle, floorY,
    routeWidth(entryMid, openingAngle), 1))
}

function amphitheater(site) {
  const { innerRadius, steps, tread, rise, riser: risePerStep,
    angle, openingAngle, landingDepth, detail } = site
  const openStart = angle - openingAngle / 2, openEnd = angle + openingAngle / 2
  const outer = innerRadius + steps * tread
  const openAngles = arcAngles(openStart, openEnd, outer + 6 * tread + landingDepth, detail)
  const arcAnglesList = arcAngles(openEnd, openStart + TAU, outer, detail)
  const circle = [...openAngles, ...arcAnglesList.slice(1)]
  const levels = Array.from({ length: steps }, (_, i) => rise * (i + 1) / steps)
  let datum = -Infinity
  const floorMeasure = measureBand(site, 0, innerRadius, circle, false)
  datum = Math.max(datum, floorMeasure.high + .035)
  const walkwayMeasure = measureBand(site, innerRadius, outer, openAngles, false)
  datum = Math.max(datum, walkwayMeasure.high + .035)
  for (let i = 0; i < steps; i++) {
    const inner = innerRadius + i * tread, outerBand = inner + tread
    const maxGround = measureBand(site, inner, outerBand, arcAnglesList, false).high
    datum = Math.max(datum, maxGround + .035 - levels[i])
  }

  // Keep the passage flat through the ring. A separate low flight drops from
  // that walk to a small outside landing, so the seats never close the entry.
  let entrySteps = 1, baseY, entryY, entryStart, entryEnd
  for (let pass = 0; pass < 8; pass++) {
    entryStart = outer + entrySteps * tread
    entryEnd = entryStart + landingDepth
    const entryGround = measureBand(site, outer, entryEnd, openAngles, false).high
    entryY = entryGround + .035
    baseY = Math.max(datum, entryY + .16)
    const nextSteps = Math.max(1, Math.ceil((baseY - entryY) / .18))
    if (nextSteps > 6) throw new RangeError('The entrance bank needs more than six low steps.')
    if (nextSteps === entrySteps) break
    entrySteps = nextSteps
    if (pass === 7) throw new RangeError('The entrance landing does not fit the surveyed terrain.')
  }
  const entryRise = baseY - entryY, entryRiser = entryRise / entrySteps
  const top = baseY + rise
  const floorId = disk(site, innerRadius, baseY, circle)
  site.plan.radialSteps = { mode: 'amphitheater', center: { x: site.center.x, y: baseY, z: site.center.z },
    direction: { x: Math.cos(angle), y: 0, z: Math.sin(angle) }, innerRadius, outerRadius: outer,
    entryRadius: entryEnd, openingAngle: openingAngle / DEG, rankAngle: 360 - openingAngle / DEG,
    steps, rise, riser: risePerStep, going: tread, landingDepth, baseY, topY: top,
    entrySteps, entryRise, entryRiser, entryY, entryStart, entryEnd,
    openingWidth: routeWidth(outer, openingAngle), floorPartId: floorId }

  for (let i = 0; i < steps; i++) {
    const r0 = innerRadius + i * tread, r1 = r0 + tread, level = baseY + levels[i]
    band(site, { role: 'tier', surfaceRole: 'tread', inner: r0, outer: r1, level,
      angles: arcAnglesList, label: { mode: 'amphitheater', tier: i, sector: 'ranks' },
      closeOuter: i === steps - 1, closeStart: true, closeEnd: true, tone: 1.01 - i * .025 })
    riser(site, r0, i === 0 ? baseY : baseY + levels[i - 1], level, arcAnglesList, false,
      { mode: 'amphitheater', tier: i })
  }
  band(site, { role: 'landing', surfaceRole: 'landing', inner: innerRadius, outer,
    level: baseY, angles: openAngles, label: { mode: 'amphitheater', sector: 'floor-walk' }, tone: 1.02 })
  for (let i = 0; i < entrySteps; i++) {
    const r0 = outer + i * tread, r1 = r0 + tread
    const level = baseY - entryRiser * (i + 1)
    band(site, { role: 'entry-tread', surfaceRole: 'tread', inner: r0, outer: r1, level,
      angles: openAngles, label: { mode: 'amphitheater', entryStep: i }, closeStart: true, closeEnd: true, tone: .97 })
    riser(site, r0, level, i === 0 ? baseY : baseY - entryRiser * i, openAngles, true,
      { mode: 'amphitheater', entryStep: i })
  }
  band(site, { role: 'landing', surfaceRole: 'landing', inner: entryStart, outer: entryEnd,
    level: entryY, angles: openAngles, label: { mode: 'amphitheater', sector: 'entry-landing' },
    closeOuter: true, closeStart: true, closeEnd: true, tone: 1.05 })
  const walkRadius = (innerRadius + outer) / 2
  site.plan.connectors.push(connector(site, 'landing', walkRadius, angle, baseY,
    routeWidth(walkRadius, openingAngle), 1))
  site.plan.connectors.push(connector(site, 'entry', (entryStart + entryEnd) / 2, angle,
    entryY, routeWidth((entryStart + entryEnd) / 2, openingAngle), 1))
}

function collisions(plan, meshes) {
  for (const mesh of meshes ?? []) for (const surface of plan.surfaces) {
    if (mesh.lift(surface.points, { above: .015 }) > 0)
      throw new RangeError('A rock intersects a stair tread or landing. Move the radial steps or adjust their elevation.')
  }
}

export function buildRadialSteps(kind, points, options = {}, heightAt = () => 0, site) {
  const shape = layout(kind, points, options, heightAt)
  const plan = { kind, mode: shape.mode, anchors: points.map(({ x, z }) => ({ x, z })), closed: false,
    detail: shape.detail, seed: shape.seed, parts: [], surfaces: [], connectors: [], footings: [],
    radialSteps: null }
  const centerY = shape.mode === 'fan' ? ground(shape, shape.innerRadius, shape.angle)
    : ground(shape, 0, shape.angle)
  shape.plan = plan
  shape.contactKeys = new Set()
  shape.builder = assembler(plan, new Vector3(shape.center.x, centerY, shape.center.z))
  if (shape.fan) fan(shape)
  else amphitheater(shape)
  const result = shape.builder.finish()
  collisions(plan, site?.meshes)
  return result
}
