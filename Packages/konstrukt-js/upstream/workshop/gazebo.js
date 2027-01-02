import { Assembly, beam, member, random, vec, xyz } from '../crossings/geometry.js'

const tau = Math.PI * 2
const up = vec(0, 1, 0)
const timber = 0x755137
const timberLight = 0x97724b
const stoneColors = { limestone: 0xc3b89f, sandstone: 0xb9926e }
const roofColors = { clay: 0x9e4e34, slate: 0x515c64, shingle: 0x71604a }

function finite(value, name) {
  if (!Number.isFinite(value)) throw new TypeError('Expected a finite ' + name + '.')
  return value
}

function range(value, name, min, max, fallback) {
  const resolved = value === undefined ? fallback : finite(value, name)
  if (resolved < min || resolved > max) throw new RangeError(`Choose ${name} between ${min} and ${max}.`)
  return resolved
}

function settings(kind, points, options, heightAt) {
  if (kind !== 'gazebo') throw new RangeError('Choose gazebo as the structure kind.')
  if (!options || typeof options !== 'object' || Array.isArray(options)) throw new TypeError('Expected a gazebo options object.')
  if (!Array.isArray(points) || points.length !== 2 || !points.every(p => [p?.x, p?.z].every(Number.isFinite)))
    throw new TypeError('Give a centre and one point that marks the entrance direction.')
  if (typeof heightAt !== 'function') throw new TypeError('Expected a terrain height function.')
  const [center, handle] = points
  const dx = handle.x - center.x, dz = handle.z - center.z
  if (Math.hypot(dx, dz) < .05) throw new RangeError('Move the orientation handle at least 0.05 m from the centre.')
  const shape = options.shape ?? 'octagon'
  if (!['octagon', 'square', 'hexagon'].includes(shape)) throw new RangeError('Choose octagon, square or hexagon for shape.')
  const roof = options.roof ?? 'clay'
  if (!Object.hasOwn(roofColors, roof)) throw new RangeError('Choose clay, slate or shingle for roof.')
  const stone = options.stone ?? 'limestone'
  if (!Object.hasOwn(stoneColors, stone)) throw new RangeError('Choose limestone or sandstone for stone.')
  const infill = options.infill ?? 'lattice'
  if (!['lattice', 'baluster', 'none'].includes(infill)) throw new RangeError('Choose lattice, baluster or none for infill.')
  const detail = options.detail ?? 'full'
  if (!['full', 'low'].includes(detail)) throw new RangeError('Choose low or full detail.')
  const steps = range(options.steps, 'steps', 1, 6, 3)
  if (!Number.isInteger(steps)) throw new RangeError('Choose a whole number of steps.')
  const radius = range(options.radius, 'radius', 1.8, 5, 2.8)
  const baseRise = range(options.baseRise, 'baseRise', .35, 1.2, .58)
  const height = range(options.height, 'height', 2.1, 3.8, 2.55)
  const roofRise = range(options.roofRise, 'roofRise', .55, 1.7, 1.05)
  const stairWidth = range(options.stairWidth, 'stairWidth', 1, 3.2, 1.7)
  const freeboard = range(options.freeboard, 'freeboard', .15, 1.2, .38)
  const seed = options.seed ?? 11
  if (!Number.isInteger(seed) || seed < 0 || seed > 0xffffffff) throw new RangeError('Use an unsigned 32-bit seed.')
  return { center, angle: Math.atan2(dz, dx), shape, sides: shape === 'square' ? 4 : shape === 'hexagon' ? 6 : 8,
    roof, stone, infill, detail, steps, radius, baseRise, height, roofRise, stairWidth, freeboard, seed, heightAt,
    wallThickness: .36, courseHeight: detail === 'full' ? .22 : .3, postSize: shape === 'octagon' ? .19 : .21 }
}

function colorTone(color, seed, spread = .07) {
  const tone = 1 - spread + random(seed) * spread * 2
  const channel = shift => Math.min(255, Math.round(((color >> shift) & 255) * tone))
  return (channel(16) << 16) | (channel(8) << 8) | channel(0)
}

function polyPoint(center, radius, angle, y = 0) {
  return vec(center.x + radius * Math.cos(angle), y, center.z + radius * Math.sin(angle))
}

function lerp(a, b, t) { return a.clone().lerp(b, t) }
function normalOf(points) { return points[1].clone().sub(points[0]).cross(points[2].clone().sub(points[0])).normalize() }

function addFaces(model, role, material, color, faces, info = {}) {
  const stableColor = colorTone(color, model.plan.seed ^ Math.imul(model.plan.parts.length + 1, 8191), material === 'stone' ? .10 : .045)
  return model.add(role, material, stableColor, info, batch => {
    for (const { points, normal: expected } of faces) {
      let polygon = points.slice()
      if (polygon.length < 3) continue
      let normal = normalOf(polygon)
      if (expected && normal.dot(expected) < 0) {
        polygon.reverse()
        normal.negate()
      }
      if (normal.lengthSq() < 1e-10) continue
      const indices = polygon.map((point, i) => batch.vertex(point, normal, i === 1 || i === 2 ? 1 : 0, i >= 2 ? 1 : 0))
      for (let i = 1; i < indices.length - 1; i++) batch.indices.push(indices[0], indices[i], indices[i + 1])
    }
  })
}

function addSurface(model, role, material, color, points, info = {}, expected = up, planRole = null, below = 0) {
  const part = addFaces(model, role, material, color, [{ points, normal: expected }], info)
  if (planRole) model.plan.surfaces.push({ id: part.id, role: planRole, points: points.map(xyz), below })
  return part
}

function addSolidBlock(model, role, color, top, bottom, directions, info = {}) {
  const [tangent, outward] = directions
  const [oa, ob, ib, ia] = top
  const [boa, bob, bib, bia] = bottom
  return addFaces(model, role, 'stone', color, [
    { points: [oa, ob, ib, ia], normal: up },
    { points: [boa, bia, bib, bob], normal: up.clone().negate() },
    { points: [boa, bob, ob, oa], normal: outward },
    { points: [bib, bia, ia, ib], normal: outward.clone().negate() },
    { points: [bia, boa, oa, ia], normal: tangent.clone().negate() },
    { points: [bob, bib, ib, ob], normal: tangent },
  ], info)
}

function orientedRing(center, tangent, outward, tangentHalf, normalHalf, y) {
  const c = center.clone().setY(y)
  return [
    c.clone().addScaledVector(tangent, -tangentHalf).addScaledVector(outward, normalHalf),
    c.clone().addScaledVector(tangent, tangentHalf).addScaledVector(outward, normalHalf),
    c.clone().addScaledVector(tangent, tangentHalf).addScaledVector(outward, -normalHalf),
    c.clone().addScaledVector(tangent, -tangentHalf).addScaledVector(outward, -normalHalf),
  ]
}

function measure(model, s, frame) {
  const { center, radius, wallThickness, sides, cornerAngles, outer, inner, deckY, courseHeight, stoneColor } = frame
  const groundSamples = []
  const ground = point => {
    const y = s.heightAt(point.x, point.z)
    if (!Number.isFinite(y) || Math.abs(y) > 1e5) throw new TypeError('heightAt(x, z) must return a finite local height.')
    return y
  }
  for (const p of [...outer, ...inner]) groundSamples.push(ground(p))
  for (let i = 0; i < sides; i++) {
    groundSamples.push(ground(lerp(outer[i], outer[(i + 1) % sides], .5)))
    groundSamples.push(ground(lerp(inner[i], inner[(i + 1) % sides], .5)))
  }
  const wallBase = Math.min(...groundSamples) - .10
  const rowCount = Math.ceil(Math.max(0, deckY - .16 - wallBase) / courseHeight)
  const tileLength = s.detail === 'full' ? .58 : .92
  // The corner piers project along each adjacent wall because their bearing
  // centres sit inboard from the outer vertices. Stop the coursing just past
  // that measured projection, leaving a fine, intentional mortar joint.
  const inset = (wallThickness - .015) * .5 + wallThickness * .5 * Math.sin(Math.PI / sides) + .018
  for (let side = 0; side < sides; side++) {
    const next = (side + 1) % sides
    const edgeLength = outer[side].distanceTo(outer[next])
    const usable = Math.max(.1, edgeLength - inset * 2)
    const blocks = Math.max(1, Math.ceil(usable / tileLength))
    const tangent = outer[next].clone().sub(outer[side]).normalize()
    const midpoint = lerp(outer[side], outer[next], .5)
    const outward = vec(midpoint.x - center.x, 0, midpoint.z - center.z).normalize()
    for (let row = 0; row < rowCount; row++) {
      const topY = deckY - .16 - row * courseHeight
      const bottomY = topY - courseHeight
      if (topY <= wallBase + .02) continue
      const stagger = row % 2 ? .5 : 0
      for (let block = 0; block < blocks + stagger; block++) { // a half block closes a staggered row
        const t0 = inset + usable * Math.max(0, (block - stagger) / blocks) + .006
        const t1 = inset + usable * Math.min(1, (block + 1 - stagger) / blocks) - .006
        if (t1 - t0 < .1) continue
        const a = lerp(outer[side], outer[next], t0 / edgeLength)
        const b = lerp(outer[side], outer[next], t1 / edgeLength)
        const ia = lerp(inner[side], inner[next], t0 / edgeLength)
        const ib = lerp(inner[side], inner[next], t1 / edgeLength)
        const oaGrade = ground(a), obGrade = ground(b), iaGrade = ground(ia), ibGrade = ground(ib)
        const ba = Math.max(bottomY, oaGrade - .06), bb = Math.max(bottomY, obGrade - .06)
        const bia = Math.max(bottomY, iaGrade - .06), bib = Math.max(bottomY, ibGrade - .06)
        if (topY - Math.max(ba, bb, bia, bib) < .07) continue
        const top = [a.clone().setY(topY), b.clone().setY(topY), ib.clone().setY(topY), ia.clone().setY(topY)]
        const bottom = [a.clone().setY(ba), b.clone().setY(bb), ib.clone().setY(bib), ia.clone().setY(bia)]
        addSolidBlock(model, 'stone-course', stoneColor, top, bottom, [tangent, outward], { side, row, block, measured: true })
      }
    }
    // A continuous top stone ring becomes the bearing for the timber deck.
    const capBottomY = deckY - .16, capTopY = deckY
    const cap = [outer[side].clone().setY(capTopY), outer[next].clone().setY(capTopY),
      inner[next].clone().setY(capTopY), inner[side].clone().setY(capTopY)]
    const capUnder = cap.map(p => p.clone().setY(capBottomY))
    const bearing = addSolidBlock(model, 'stone-cap', stoneColor, cap, capUnder, [tangent, outward], { side, measured: true })
    model.plan.surfaces.push({ id: bearing.id, role: 'coping', points: cap.map(xyz), below: .16 })
  }
  // Corner pier stones meet the side courses and bear directly on a local footing.
  for (let i = 0; i < sides; i++) {
    const tangent = outer[(i + 1) % sides].clone().sub(outer[i]).normalize()
    const outward = vec(Math.cos(cornerAngles[i]), 0, Math.sin(cornerAngles[i]))
    const support = lerp(outer[i], inner[i], .5)
    const grade = ground(support)
    const courseCount = Math.max(1, Math.ceil((deckY - .16 - grade) / courseHeight))
    const blockWidth = wallThickness - .015
    for (let row = 0; row < courseCount; row++) {
      const topY = Math.min(deckY - .16, grade + (row + 1) * ((deckY - .16 - grade) / courseCount))
      const bottomY = grade + row * ((deckY - .16 - grade) / courseCount)
      if (topY - bottomY < .06) continue
      const top = orientedRing(support, tangent, outward, blockWidth / 2, wallThickness / 2, topY)
      const bottom = orientedRing(support, tangent, outward, blockWidth / 2, wallThickness / 2, bottomY)
      addSolidBlock(model, 'stone-pier', stoneColor, top, bottom, [tangent, outward], { corner: i, row, support: true })
    }
  }
}

function addRoof(model, s, frame) {
  const { eave, ridgeY, eaveY, eaveRadius, cornerAngles, center, sides, roofColor } = frame
  const ridge = vec(center.x, ridgeY, center.z)
  const rowCount = s.detail === 'full' ? 6 : 3
  const columns = s.detail === 'full' ? 5 : 3
  for (let side = 0; side < sides; side++) {
    const a = eave[side], b = eave[(side + 1) % sides]
    const roofNormal = b.clone().sub(a).cross(ridge.clone().sub(a)).normalize()
    if (roofNormal.y < 0) roofNormal.negate()
    const soffit = [a.clone().addScaledVector(up, -.065), b.clone().addScaledVector(up, -.065), ridge.clone().addScaledVector(up, -.065)]
    addSurface(model, 'roof-soffit', 'wood', timberLight, soffit, { side }, roofNormal.clone().negate())
    // A vertical lift intersects both offset planes on the same hip line.
    // Moving each facet along its own normal opened a seam at every hip.
    const underlay = [a, b, ridge].map(p => p.clone().addScaledVector(up, .008 / roofNormal.y))
    addFaces(model, 'roof-sheathing', 'roof', roofColor, [
      { points: underlay, normal: roofNormal },
      { points: [underlay[0], underlay[1], soffit[1], soffit[0]], normal: roofNormal.clone().setY(0) },
    ], { side, finish: s.roof })
    const point = (v, u) => lerp(lerp(a, b, u), ridge, v).addScaledVector(roofNormal, .018)
    for (let row = 0; row < rowCount; row++) for (let col = 0; col < columns; col++) {
      const v0 = row / rowCount + .009, v1 = (row + 1) / rowCount - .009
      const taper = 1 - v1
      const u0 = col / columns + .012 / Math.max(.08, taper)
      const u1 = (col + 1) / columns - .012 / Math.max(.08, taper)
      if (u1 - u0 < .08) continue
      const corners = [point(v0, u0), point(v0, u1), point(v1, u1), point(v1, u0)]
      addSurface(model, 'roof-tile', 'roof', colorTone(roofColor, s.seed ^ (side * 7919 + row * 113 + col * 29), .085),
        corners, { side, row, column: col, finish: s.roof }, roofNormal)
    }
  }
  // Build the fascia as a mitred polygon ring so adjacent sides meet on an edge
  // instead of laying two coplanar timber tops over one another.
  const halfPitch = Math.PI / sides
  const halfFascia = .075 / Math.cos(halfPitch)
  const outerRadius = eaveRadius + halfFascia, innerRadius = eaveRadius - halfFascia
  const fasciaTop = eaveY + .01, fasciaBottom = eaveY - .11
  for (let i = 0; i < sides; i++) {
    const next = (i + 1) % sides
    const a0 = cornerAngles[i], a1 = cornerAngles[next]
    const oa = polyPoint(center, outerRadius, a0, fasciaTop)
    const ob = polyPoint(center, outerRadius, a1, fasciaTop)
    const ib = polyPoint(center, innerRadius, a1, fasciaTop)
    const ia = polyPoint(center, innerRadius, a0, fasciaTop)
    const boa = oa.clone().setY(fasciaBottom), bob = ob.clone().setY(fasciaBottom)
    const bib = ib.clone().setY(fasciaBottom), bia = ia.clone().setY(fasciaBottom)
    // The last side crosses the angle seam. Averaging its two stored
    // angles turns both vertical faces inward.
    const midAngle = a0 + halfPitch
    const outward = vec(Math.cos(midAngle), 0, Math.sin(midAngle))
    addFaces(model, 'eave-fascia', 'wood', timber, [
      { points: [oa, ob, ib, ia], normal: up },
      { points: [boa, bia, bib, bob], normal: up.clone().negate() },
      { points: [boa, bob, ob, oa], normal: outward },
      { points: [bib, bia, ia, ib], normal: outward.clone().negate() },
    ], { side: i, mitered: true })
    const hipStart = eave[i].clone().addScaledVector(roofNormalToCenter(eave[i], ridge), .016)
    const hipTarget = ridge.clone().addScaledVector(up, -.035)
    const hipEnd = lerp(hipStart, hipTarget, Math.max(0, 1 - .13 / hipStart.distanceTo(hipTarget)))
    beam(model, 'hip-trim', 'wood', timberLight, hipStart, hipEnd, .11, .08,
      { info: { corner: i } })
  }
  // A compact timber boss covers the joined hip trims beneath the finial.
  const capY = ridgeY + .02, capRadius = .105, seatY = capY - .012
  beam(model, 'roof-hub', 'wood', timberLight,
    vec(center.x, ridgeY - frame.rafterDrop - .06, center.z), vec(center.x, seatY, center.z), .26, .26,
    { info: { crown: true } })
  const capCenter = vec(center.x, capY, center.z)
  for (let i = 0; i < 8; i++) {
    const a = i * tau / 8, b = (i + 1) * tau / 8
    const p0 = vec(center.x + capRadius * Math.cos(a), capY, center.z + capRadius * Math.sin(a))
    const p1 = vec(center.x + capRadius * Math.cos(b), capY, center.z + capRadius * Math.sin(b))
    const q0 = p0.clone().setY(seatY), q1 = p1.clone().setY(seatY)
    addFaces(model, 'roof-peak-cap', 'roof', roofColor, [
      { points: [capCenter, p0, p1], normal: up },
      { points: [capCenter.clone().setY(seatY), q0, q1], normal: up.clone().negate() },
      { points: [p0, p1, q1, q0], normal: p0.clone().sub(capCenter) },
    ], { facet: i })
  }
  const finialBase = vec(center.x, capY, center.z)
  beam(model, 'finial-stem', 'wood', timberLight, finialBase, finialBase.clone().addScaledVector(up, .20), .065, .065,
    { info: { detail: 'turned-wood' } })
  const basePoints = Array.from({ length: 6 }, (_, i) => vec(center.x + .095 * Math.cos(i * tau / 6), ridgeY + .22, center.z + .095 * Math.sin(i * tau / 6)))
  const tip = vec(center.x, ridgeY + .48, center.z)
  const underside = vec(center.x, basePoints[0].y, center.z)
  for (let i = 0; i < basePoints.length; i++) {
    const a = basePoints[i], b = basePoints[(i + 1) % basePoints.length]
    addFaces(model, 'finial', 'wood', timber, [
      { points: [a, b, tip], normal: vec(Math.cos(i * tau / 6), .3, Math.sin(i * tau / 6)) },
      { points: [a, b, underside], normal: up.clone().negate() }
    ], { facet: i })
  }
}

function roofNormalToCenter(point, center) {
  return vec(center.x - point.x, 0, center.z - point.z).normalize()
}

function addDeck(model, s, frame) {
  const { center, deckY, deckRadius, cornerAngles, sides } = frame
  const centerPoint = vec(center.x, deckY, center.z)
  for (let i = 0; i < sides; i++) {
    const a = polyPoint(center, deckRadius, cornerAngles[i], deckY)
    const b = polyPoint(center, deckRadius, cornerAngles[(i + 1) % sides], deckY)
    // The soffit rests on the joists. Close the perimeter and radial cuts
    // so the deck also reads from below and during assembly.
    const top = [centerPoint, a, b], thickness = .065
    const bottom = top.map(p => p.clone().addScaledVector(up, -thickness))
    const faces = [{ points: top, normal: up }, { points: bottom, normal: up.clone().negate() }]
    for (let j = 0; j < 3; j++) {
      const k = (j + 1) % 3
      faces.push({ points: [top[j], top[k], bottom[k], bottom[j]],
        normal: up.clone().cross(top[k].clone().sub(top[j])) })
    }
    const part = addFaces(model, 'deck-board', 'wood', colorTone(timber, s.seed ^ (i * 4871), .07),
      faces, { sector: i })
    model.plan.surfaces.push({ id: part.id, role: 'deck', points: top.map(xyz), below: thickness })
    frame.deckParts.push(part.id)
    const joistA = polyPoint(center, .25, cornerAngles[i], deckY - .12)
    const joistB = polyPoint(center, deckRadius + .05, cornerAngles[i], deckY - .12)
    beam(model, 'deck-joist', 'wood', timber, joistA, joistB, .09, .11, { info: { sector: i } })
  }
}

function addStairs(model, s, frame) {
  const { center, angle, stairStartRadius, deckY, stairRise, stairWidth, stepDepth, actualSteps, outerGrade, heightAt } = frame
  const direction = vec(Math.cos(angle), 0, Math.sin(angle))
  const lateral = vec(-Math.sin(angle), 0, Math.cos(angle))
  const treads = []
  const point = (station, across, y) => vec(center.x + direction.x * station + lateral.x * across, y,
    center.z + direction.z * station + lateral.z * across)
  const gradePoint = (station, across, inset = .06) => {
    const p = point(station, across, 0), grade = heightAt(p.x, p.z)
    if (!Number.isFinite(grade)) throw new TypeError('heightAt(x, z) must return a finite local height.')
    return p.setY(grade - inset)
  }
  const gradeAt = p => {
    const grade = heightAt(p.x, p.z)
    if (!Number.isFinite(grade)) throw new TypeError('heightAt(x, z) must return a finite local height.')
    return grade
  }
  for (let i = 0; i < actualSteps; i++) {
    const width = Math.min(stairWidth + i * .12, stairWidth + .55)
    const a = stairStartRadius + i * stepDepth, b = a + stepDepth
    const topY = deckY - i * stairRise
    const top = [point(a, -width / 2, topY), point(a, width / 2, topY),
      point(b, width / 2, topY), point(b, -width / 2, topY)]
    const bottom = [gradePoint(a, -width / 2), gradePoint(a, width / 2),
      gradePoint(b, width / 2), gradePoint(b, -width / 2)]
    const faces = [
      { points: top, normal: up },
      { points: bottom.slice().reverse(), normal: up.clone().negate() },
      { points: [bottom[0], bottom[1], top[1], top[0]], normal: direction.clone().negate() },
      { points: [bottom[1], bottom[2], top[2], top[1]], normal: lateral },
      { points: [bottom[2], bottom[3], top[3], top[2]], normal: direction },
      { points: [bottom[3], bottom[0], top[0], top[3]], normal: lateral.clone().negate() },
    ]
    const part = addFaces(model, 'step-tread', 'stone', stoneColors[s.stone], faces,
      { step: i, width, rise: stairRise, tread: stepDepth, seated: true, measuredBottom: bottom.map(xyz) })
    model.plan.surfaces.push({ id: part.id, role: 'step', points: top.map(xyz),
      below: Math.min(...top.map(p => p.y)) - Math.min(...bottom.map(p => p.y)) })
    treads.push({ id: part.id, step: i, topY, bottom: bottom.map(xyz), width, inner: a, outer: b, points: top.map(xyz) })
  }
  const landingDepth = .34
  const finalOuter = stairStartRadius + actualSteps * stepDepth
  const landingWidth = stairWidth + Math.min(.55, actualSteps * .12)
  const landingTop = [
    point(finalOuter, -landingWidth / 2, 0), point(finalOuter, landingWidth / 2, 0),
    point(finalOuter + landingDepth, landingWidth / 2, 0), point(finalOuter + landingDepth, -landingWidth / 2, 0),
  ].map(p => p.setY(gradeAt(p) + .025))
  const landingBottom = landingTop.map(p => p.clone().setY(gradeAt(p) - .06))
  const landingFaces = [
    { points: landingTop, normal: up },
    { points: landingBottom.slice().reverse(), normal: up.clone().negate() },
    { points: [landingBottom[0], landingBottom[1], landingTop[1], landingTop[0]], normal: direction.clone().negate() },
    { points: [landingBottom[1], landingBottom[2], landingTop[2], landingTop[1]], normal: lateral },
    { points: [landingBottom[2], landingBottom[3], landingTop[3], landingTop[2]], normal: direction },
    { points: [landingBottom[3], landingBottom[0], landingTop[0], landingTop[3]], normal: lateral.clone().negate() },
  ]
  const landing = addFaces(model, 'approach-landing', 'stone', stoneColors[s.stone], landingFaces,
    { measured: true, width: landingWidth, bottom: landingBottom.map(xyz) })
  model.plan.surfaces.push({ id: landing.id, role: 'landing', points: landingTop.map(xyz),
    below: Math.max(...landingTop.map((p, i) => p.y - landingBottom[i].y)) })
  frame.treads = treads
  const thresholdBase = point(finalOuter + landingDepth, 0, 0)
  const landingCenter = thresholdBase.setY(gradeAt(thresholdBase) + .025)
  frame.landing = { id: landing.id, width: landingWidth, depth: landingDepth, elevation: landingCenter.y,
    threshold: xyz(landingCenter), points: landingTop.map(xyz) }
}

function addFrame(model, s, frame) {
  const { support, cornerAngles, center, sides, deckY, eaveY, postTopY, postSize, postIds } = frame
  for (let i = 0; i < sides; i++) {
    const p = support[i]
    const base = vec(p.x, deckY, p.z), seat = vec(p.x, deckY + .14, p.z)
    beam(model, 'post-shoe', 'wood', timberLight,
      base, seat, postSize + .11, .08,
      { info: { support: i, station: i } })
    const post = beam(model, 'timber-post', 'wood', timber,
      seat, vec(p.x, postTopY, p.z), postSize, postSize,
      { info: { support: i, station: i, measuredFooting: p } })
    beam(model, 'post-cap', 'wood', timberLight, vec(p.x, postTopY, p.z), vec(p.x, eaveY - .15, p.z),
      postSize + .07, .11, { info: { support: i, postId: post.id } })
    postIds.push(post.id)
  }
  // The roof extends beyond the columns. The underside of each pitched
  // rafter must land on the ring at the column line, even at maximum rise.
  const pitch = (frame.ridgeY - eaveY) / frame.eaveRadius
  const hipDepth = .0425 * Math.hypot(1, pitch)
  const commonDepth = .035 * Math.hypot(1, pitch / Math.cos(Math.PI / sides))
  const drop = Math.max(.085, hipDepth + .06 * pitch * Math.tan(Math.PI / sides) + .012)
  frame.rafterDrop = drop
  const bearing = pitch * (frame.eaveRadius - frame.supportRadius) - drop - Math.min(hipDepth, commonDepth)
  const lift = Math.max(0, bearing + .012)
  const eaveYCenter = eaveY - .075 + lift / 2
  for (let i = 0; i < sides; i++) {
    const j = (i + 1) % sides
    beam(model, 'eave-beam', 'wood', timberLight,
      vec(support[i].x, eaveYCenter, support[i].z), vec(support[j].x, eaveYCenter, support[j].z),
      .16, .15 + lift, { info: { side: i, fromSupport: i, toSupport: j } })
    const m = support[i].clone().lerp(support[j], .5)
    const tangent = support[j].clone().sub(support[i]).normalize()
    const inward = vec(Math.cos(cornerAngles[i] + Math.PI / sides), 0,
      Math.sin(cornerAngles[i] + Math.PI / sides))
    for (const end of [0, 1]) {
      const post = support[end ? j : i]
      const toward = end ? -1 : 1
      const a = vec(post.x, eaveY - .18, post.z)
      const b = vec(post.x + tangent.x * toward * .24, eaveY - .02, post.z + tangent.z * toward * .24)
      beam(model, 'knee-bracket', 'wood', timber,
        a, b, .075, .075, { info: { side: i, support: end ? j : i } })
    }
    const clearEntrySide = i === 0
    if (s.infill === 'none' || clearEntrySide) continue
    const bottomY = deckY + .18, waistY = deckY + .53, railY = deckY + .94
    beam(model, 'balustrade-rail', 'wood', timberLight,
      vec(support[i].x, bottomY, support[i].z), vec(support[j].x, bottomY, support[j].z), .07, .08,
      { info: { side: i, level: 'lower' } })
    beam(model, 'balustrade-rail', 'wood', timberLight,
      vec(support[i].x, waistY, support[i].z), vec(support[j].x, waistY, support[j].z), .085, .09,
      { info: { side: i, level: 'waist' } })
    beam(model, 'balustrade-rail', 'wood', timberLight,
      vec(support[i].x, railY, support[i].z), vec(support[j].x, railY, support[j].z), .11, .1,
      { info: { side: i, level: 'top' } })
    const count = Math.max(2, Math.ceil(support[i].distanceTo(support[j]) / (s.detail === 'full' ? .17 : .32)))
    for (let k = 1; k < count; k++) {
      const t = k / count
      const q = lerp(support[i], support[j], t)
      if (s.infill === 'baluster') {
        beam(model, 'baluster', 'wood', timberLight, vec(q.x, bottomY, q.z), vec(q.x, railY, q.z), .044, .044,
          { info: { side: i, index: k } })
      } else {
        beam(model, 'baluster', 'wood', timberLight, vec(q.x, bottomY, q.z), vec(q.x, waistY, q.z), .042, .042,
          { info: { side: i, index: k } })
      }
    }
    if (s.infill === 'lattice') {
      const latticePitch = s.detail === 'full' ? .46 : .84
      const cells = Math.max(2, Math.ceil(support[i].distanceTo(support[j]) / latticePitch))
      const outward = inward.clone().negate()
      for (let k = 0; k < cells; k++) {
        const t0 = k / cells + .012, t1 = (k + 1) / cells - .012
        const a = lerp(support[i], support[j], t0), b = lerp(support[i], support[j], t1)
        for (const sign of [-1, 1]) {
          const low = sign > 0 ? a : b, high = sign > 0 ? b : a
          const offset = outward.clone().multiplyScalar(sign * .018)
          beam(model, 'lattice', 'wood', timberLight,
            vec(low.x + offset.x, waistY + .035, low.z + offset.z),
            vec(high.x + offset.x, railY - .04, high.z + offset.z), .031, .031,
            { info: { side: i, cell: k, layer: sign } })
        }
      }
    }
  }

  // Radial hip rafters bear at every post and meet over the central finial axis.
  const ridge = vec(center.x, frame.ridgeY - drop, center.z)
  for (let i = 0; i < sides; i++) {
    const start = vec(frame.eave[i].x, eaveY - drop, frame.eave[i].z)
    beam(model, 'rafter', 'wood', timber, start, ridge, .12, .085,
      { info: { corner: i, measured: true } })
    const mid = lerp(frame.eave[i], frame.eave[(i + 1) % sides], .5)
    beam(model, 'rafter', 'wood', timberLight, vec(mid.x, eaveY - drop, mid.z), ridge, .09, .07,
      { info: { side: i, location: 'edge-centre' } })
  }
  const purlinFraction = .47
  const ring = frame.eave.map(point => lerp(point, ridge, purlinFraction).setY(eaveY + (frame.ridgeY - eaveY) * purlinFraction - drop - .03))
  for (let i = 0; i < sides; i++) beam(model, 'purlin', 'wood', timberLight,
    ring[i], ring[(i + 1) % sides], .085, .075, { info: { side: i, fraction: purlinFraction } })
}

export function buildGazebo(kind, points, options = {}, heightAt = () => 0, site) {
  const s = settings(kind, points, options, heightAt)
  const { center, angle, radius, sides, wallThickness, height, roofRise, baseRise, shape } = s
  const pitch = tau / sides
  const cornerAngles = Array.from({ length: sides }, (_, i) => angle - pitch / 2 + i * pitch)
  const outer = cornerAngles.map(a => polyPoint(center, radius, a))
  const innerRadius = radius - wallThickness
  const inner = cornerAngles.map(a => polyPoint(center, innerRadius, a))
  const supportRadius = radius - wallThickness / 2
  const support = cornerAngles.map(a => polyPoint(center, supportRadius, a))
  const stairStartRadius = radius * Math.cos(Math.PI / sides)
  const water = typeof site?.water === 'function' ? site.water : typeof site?.waterAt === 'function' ? site.waterAt : null
  const stairWidth = Math.min(s.stairWidth, 2 * radius * Math.sin(pitch / 2) - .28)
  const stepDepth = .34, landingDepth = .34
  const stairDatumPoints = [
    polyPoint(center, stairStartRadius + s.steps * stepDepth + landingDepth, angle),
    polyPoint(center, stairStartRadius + s.steps * stepDepth + landingDepth, angle).add(vec(-Math.sin(angle), 0, Math.cos(angle)).multiplyScalar(stairWidth / 2)),
    polyPoint(center, stairStartRadius + s.steps * stepDepth + landingDepth, angle).add(vec(Math.sin(angle), 0, -Math.cos(angle)).multiplyScalar(stairWidth / 2)),
  ]
  const samples = [...outer, ...inner, ...support, polyPoint(center, 0, angle), ...stairDatumPoints]
  for (let i = 0; i < sides; i++) {
    samples.push(lerp(outer[i], outer[(i + 1) % sides], .5), lerp(inner[i], inner[(i + 1) % sides], .5))
  }
  let datum = Math.max(...samples.map(p => {
    const y = heightAt(p.x, p.z)
    if (!Number.isFinite(y) || Math.abs(y) > 1e5) throw new TypeError('heightAt(x, z) must return a finite local height.')
    return y
  }))
  let waterY = null
  if (water) for (const p of samples) {
    const level = water(p.x, p.z)
    if (level != null) {
      if (!Number.isFinite(level)) throw new TypeError('water(x, z) must return a finite level or null.')
      waterY = Math.max(waterY ?? -Infinity, level)
    }
  }
  const deckY = Math.max(datum + baseRise, waterY == null ? -Infinity : waterY + s.freeboard)
  const eaveY = deckY + height
  const ridgeY = eaveY + roofRise
  const eaveRadius = supportRadius + .48
  const eave = cornerAngles.map(a => polyPoint(center, eaveRadius, a, eaveY))
  const deckRadius = innerRadius
  let actualSteps = s.steps, stairEndRadius = 0, outsideGrade = 0
  for (let iteration = 0; iteration < 6; iteration++) {
    stairEndRadius = stairStartRadius + actualSteps * stepDepth + landingDepth
    const outside = polyPoint(center, stairEndRadius, angle)
    outsideGrade = heightAt(outside.x, outside.z)
    if (!Number.isFinite(outsideGrade)) throw new TypeError('heightAt(x, z) must return a finite local height.')
    const required = Math.max(s.steps, Math.ceil((deckY - outsideGrade) / .24))
    if (required === actualSteps) break
    actualSteps = required
  }
  if (actualSteps > 8) throw new RangeError('The site elevation needs more than eight entrance steps.')
  stairEndRadius = stairStartRadius + actualSteps * stepDepth + landingDepth
  const outside = polyPoint(center, stairEndRadius, angle)
  outsideGrade = heightAt(outside.x, outside.z)
  const stairRise = (deckY - outsideGrade) / actualSteps
  const footingEmbed = .24
  const plan = {
    kind, anchors: points, closed: false, axisLength: radius * 2, width: radius * 2, seed: s.seed, detail: s.detail,
    parts: [], footings: [], connectors: [], surfaces: [],
    gazebo: {
      shape, sides, radius, center: { x: center.x, y: deckY, z: center.z }, orientation: angle,
      deckY, deckRadius, baseRise: deckY - datum, datum, eaveY, ridgeY, height, roof: s.roof,
      stone: s.stone, infill: s.infill, sections: [], steps: [], entrance: null, waterY,
    }
  }
  const model = new Assembly(plan)
  const frame = { center, angle, radius, wallThickness, sides, cornerAngles, outer, inner, support, supportRadius,
    deckY, deckRadius, eaveY, ridgeY, eaveRadius, eave, postSize: s.postSize, postTopY: eaveY - .27, postIds: [],
    actualSteps, stairRise, stairWidth, stairStartRadius, stairEndRadius, stepDepth, outerGrade: outsideGrade,
    heightAt, deckParts: [], treads: [], stoneColor: stoneColors[s.stone],
    roofColor: roofColors[s.roof] }

  // Terrain-measured pier support points also anchor the stair landing and base walls.
  for (let i = 0; i < sides; i++) {
    const p = support[i]
    const y = heightAt(p.x, p.z)
    const footing = beam(model, 'footing', 'stone', stoneColors[s.stone],
      vec(p.x, y - footingEmbed, p.z), vec(p.x, y, p.z), .42, .42,
      { info: { support: i, embed: footingEmbed, measured: true } })
    plan.footings.push({ id: footing.id, position: xyz(vec(p.x, y, p.z)), embed: footingEmbed })
  }
  measure(model, s, { ...frame, center, radius, wallThickness, sides, cornerAngles, outer, inner, deckY,
    courseHeight: s.courseHeight, stoneColor: stoneColors[s.stone] })
  addDeck(model, s, frame)
  addStairs(model, s, frame)
  addFrame(model, s, frame)
  addRoof(model, s, frame)

  const entranceSide = 0
  const leftPost = support[0], rightPost = support[1]
  const leftJamb = vec(leftPost.x, deckY, leftPost.z), rightJamb = vec(rightPost.x, deckY, rightPost.z)
  const clearWidth = leftPost.distanceTo(rightPost) - s.postSize
  const thresholdData = frame.landing.threshold
  const threshold = vec(thresholdData.x, thresholdData.y, thresholdData.z)
  const direction = vec(Math.cos(angle), 0, Math.sin(angle))
  plan.connectors.push({ id: 'entrance', position: xyz(threshold), direction: xyz(direction), width: stairWidth, clearHeight: height - .15 })
  plan.gazebo.sections = support.map((p, i) => {
    const groundY = heightAt(p.x, p.z)
    return { index: i, angle: cornerAngles[i], footing: xyz(vec(p.x, groundY, p.z)),
      deckBearing: xyz(vec(p.x, deckY, p.z)), eave: xyz(vec(p.x, eaveY, p.z)), ridge: xyz(vec(center.x, ridgeY, center.z)) }
  })
  plan.gazebo.steps = frame.treads.map(tread => ({ ...tread }))
  plan.gazebo.entrance = {
    side: entranceSide, direction: xyz(direction), threshold: xyz(threshold), clearWidth, clearHeight: height - .15,
    stairWidth, stairStartRadius, stepDepth, landingDepth: .34, stepCount: actualSteps, riser: stairRise,
    leftJamb: xyz(leftJamb), rightJamb: xyz(rightJamb),
    corners: [xyz(leftJamb), xyz(rightJamb),
      xyz(vec(rightPost.x, eaveY - .15, rightPost.z)), xyz(vec(leftPost.x, eaveY - .15, leftPost.z))],
    openingPostIds: [frame.postIds?.[0], frame.postIds?.[1]].filter(Boolean), landing: frame.landing,
  }
  plan.gazebo.deck = cornerAngles.map(a => xyz(polyPoint(center, deckRadius, a, deckY)))
  plan.gazebo.roofSections = eave.map((p, i) => ({ index: i, eave: xyz(p), ridge: { x: center.x, y: ridgeY, z: center.z } }))
  plan.gazebo.accessClearance = { width: clearWidth, height: height - .15, points: plan.gazebo.entrance.corners }
  const compiled = model.compile()
  return { ...compiled, plan }
}
