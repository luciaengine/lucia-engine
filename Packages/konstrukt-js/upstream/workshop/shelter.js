import { Assembly, beam, member, random, strand, vec, xyz } from '../crossings/geometry.js'
import { backAndEdges, face } from '../paths/strip.js'

const timber = 0x725039
const timberLight = 0x92704d
const metal = 0x52615d
const stone = 0x89877e
const paving = 0x9b9b91
const up = vec(0, 1, 0)
const EPS = 1e-8
const clamp = (value, min, max) => Math.max(min, Math.min(max, value))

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

function boolean(value, name, fallback) {
  const resolved = value === undefined ? fallback : value
  if (typeof resolved !== 'boolean') throw new TypeError('Expected a boolean for ' + name + '.')
  return resolved
}

function settings(kind, points, options, heightAt) {
  if (kind !== 'shelter') throw new RangeError('Choose shelter as the structure kind.')
  if (!options || typeof options !== 'object' || Array.isArray(options))
    throw new TypeError('Expected an options object.')
  if (!Array.isArray(points) || points.length !== 2)
    throw new RangeError('A shelter needs two end-centres on one straight axis.')
  const [a, b] = points
  if (![a?.x, a?.z, b?.x, b?.z].every(Number.isFinite))
    throw new TypeError('Use finite shelter end-centres.')
  const length = Math.hypot(b.x - a.x, b.z - a.z)
  if (length < 2.4 - EPS || length > 18 + EPS)
    throw new RangeError('Choose a shelter axis between 2.4 and 18 m.')
  if (typeof heightAt !== 'function') throw new TypeError('Expected a terrain height function.')

  const profile = options.profile ?? 'shed'
  if (!['cycle', 'stop', 'shed', 'market'].includes(profile))
    throw new RangeError('Choose cycle, stop, shed or market for the profile.')
  const widthDefault = profile === 'market' ? Math.min(5.2, length - .2)
    : profile === 'cycle' ? 3.25 : profile === 'stop' ? 3.4 : 3.6
  const width = range(options.width, 'width', 1.8, 8, widthDefault)
  const bay = range(options.bay, 'bay', .9, 4, profile === 'market' ? 2.8 : 2.4)
  const eaveHeight = range(options.eaveHeight, 'eaveHeight', 1.7, 4.2, 2.35)
  const height = range(options.height, 'height', 2.3, 6, 3.25)
  if (height - eaveHeight < .35) throw new RangeError('Keep at least 0.35 m between eave and crown.')
  const roofShape = options.roofShape ?? (profile === 'market' ? 'hipped' : 'gabled')
  if (!['gabled', 'hipped'].includes(roofShape)) throw new RangeError('Choose gabled or hipped for roofShape.')
  if (roofShape === 'hipped' && width > length - .12)
    throw new RangeError('Keep the hipped roof at least 0.12 m narrower than its long axis.')
  const roof = options.roof ?? 'clay'
  if (!['timber', 'clay', 'slate'].includes(roof)) throw new RangeError('Choose timber, clay or slate for the roof.')
  const stoneBases = boolean(options.stoneBases, 'stoneBases', profile === 'market')
  const plinthHeight = range(options.plinthHeight, 'plinthHeight', 0, .65,
    stoneBases ? .32 : .10)
  const weatherboard = boolean(options.weatherboard, 'weatherboard', profile !== 'market')
  const sideWalls = boolean(options.sideWalls, 'sideWalls', profile === 'shed')
  const pavingEnabled = boolean(options.paving, 'paving', true)
  const racks = boolean(options.racks, 'racks', profile === 'cycle')
  if (racks && profile !== 'cycle') throw new RangeError('Integrated bicycle racks are available on the cycle profile.')
  const rackSpacing = range(options.rackSpacing, 'rackSpacing', .75, 1.35, .98)
  const detail = options.detail ?? 'full'
  if (!['full', 'low'].includes(detail)) throw new RangeError('Choose full or low detail.')
  const seed = options.seed ?? 41
  if (!Number.isInteger(seed) || seed < 0 || seed > 0xffffffff)
    throw new RangeError('Use an unsigned 32-bit seed.')
  return {
    a, b, length, profile, width, bay, eaveHeight, height, roofShape, roof,
    stoneBases, plinthHeight, weatherboard, sideWalls, pavingEnabled, racks,
    rackSpacing, detail, seed, heightAt,
    bayCount: Math.max(1, Math.ceil(length / bay)),
  }
}

function measure(s) {
  const { a, b, length, width, bayCount, heightAt } = s
  const dx = (b.x - a.x) / length, dz = (b.z - a.z) / length
  const rx = -dz, rz = dx
  const world = (station, across, y) => vec(a.x + station * dx + across * rx, y, a.z + station * dz + across * rz)
  const groundAt = (station, across) => {
    const p = world(station, across, 0)
    const y = heightAt(p.x, p.z)
    if (!Number.isFinite(y)) throw new TypeError('heightAt(x, z) must return finite elevations.')
    return y
  }
  const stations = Array.from({ length: bayCount + 1 }, (_, i) => length * i / bayCount)
  const samples = []
  for (const station of stations) for (const across of [-width / 2, 0, width / 2])
    samples.push(groundAt(station, across))
  for (let i = 0; i < bayCount; i++) {
    const station = (stations[i] + stations[i + 1]) / 2
    for (const across of [-width / 2, -width / 4, 0, width / 4, width / 2])
      samples.push(groundAt(station, across))
  }
  const datum = Math.max(...samples)
  const eaveY = datum + s.eaveHeight
  const crownY = datum + s.height
  const postSize = s.profile === 'market' ? .22 : s.profile === 'cycle' ? .13 : .15
  const embed = s.profile === 'market' ? .26 : .22
  const padRaise = s.pavingEnabled ? .028 : .012
  const sections = stations.map(station => ({
    station,
    leftGround: xyz(world(station, -width / 2, groundAt(station, -width / 2))),
    rightGround: xyz(world(station, width / 2, groundAt(station, width / 2))),
    leftEave: xyz(world(station, -width / 2, eaveY)),
    crown: xyz(world(station, 0, crownY)),
    rightEave: xyz(world(station, width / 2, eaveY)),
  }))
  return { dx, dz, rx, rz, world, groundAt, stations, datum, eaveY, crownY,
    postSize, embed, padRaise, sections }
}

function seededTone(color, seed, index, spread = .06) {
  const tone = 1 - spread + random(seed ^ Math.imul(index + 1, 8191)) * spread * 2
  const channel = shift => Math.min(255, Math.round(((color >> shift) & 255) * tone))
  return (channel(16) << 16) | (channel(8) << 8) | channel(0)
}

function surface(model, role, material, color, points, info = {}, thickness = 0) {
  if (points.length < 3) return null
  const normal = points[1].clone().sub(points[0]).cross(points[2].clone().sub(points[0])).normalize()
  if (normal.lengthSq() < 1e-10) return null
  const tone = seededTone(color, model.plan.seed, model.plan.parts.length, material === 'roof' ? .035 : .06)
  return model.add(role, material, tone, info, batch => {
    if (thickness) {
      face(batch, ...points, 1, 1, 1)
      backAndEdges(batch, points, vec(0, -thickness, 0))
      return
    }
    const ids = points.map((point, i) => batch.vertex(point, normal,
      i === 1 || i === 2 ? 1 : 0, i >= 2 ? 1 : 0))
    for (let i = 1; i < ids.length - 1; i++) batch.indices.push(ids[0], ids[i], ids[i + 1])
  })
}

function roofPanel(model, s, role, material, color, source, info, { thickness = .02, offset = 0, crown = 0 } = {}) {
  if (source.length < 3) return null
  let corners = source.map(p => p.clone())
  let normal = corners[1].clone().sub(corners[0])
    .cross(corners[2].clone().sub(corners[0])).normalize()
  if (normal.lengthSq() < 1e-10) return null
  if (normal.y < 0) {
    corners.reverse()
    normal.negate()
  }
  const bottom = corners.map(p => p.clone().addScaledVector(normal, offset))
  const top = corners.map(p => p.clone().addScaledVector(normal, offset + thickness))
  const bottomCenter = bottom.reduce((sum, p) => sum.add(p), vec(0, 0, 0)).multiplyScalar(1 / bottom.length)
  const topCenter = top.reduce((sum, p) => sum.add(p), vec(0, 0, 0))
    .multiplyScalar(1 / top.length).addScaledVector(normal, crown)
  const tone = seededTone(color, s.seed, model.plan.parts.length, .065)
  const part = model.add(role, material, tone, { from: xyz(corners[0]), to: xyz(corners.at(-1)),
    finish: s.roof, thickness, surfaceCorners: corners.length,
    topTriangles: model.full ? corners.length : corners.length - 2, ...info }, batch => {
    const triangle = (a, b, c, shade = 1) => {
      const n = b.clone().sub(a).cross(c.clone().sub(a)).normalize()
      if (n.lengthSq() < 1e-12) throw new RangeError('Degenerate roof panel.')
      const i = batch.vertex(a, n, 0, 0, shade)
      batch.vertex(b, n, 1, 0, shade)
      batch.vertex(c, n, 1, 1, shade)
      batch.indices.push(i, i + 1, i + 2)
    }
    if (model.full) {
      for (let i = 0; i < top.length; i++) triangle(top[i], top[(i + 1) % top.length], topCenter)
      for (let i = 0; i < bottom.length; i++) triangle(bottom[(i + 1) % bottom.length], bottom[i], bottomCenter, .72)
    } else {
      for (let i = 1; i < top.length - 1; i++) {
        triangle(top[0], top[i], top[i+1])
        triangle(bottom[i+1], bottom[i], bottom[0], .72)
      }
    }
    for (let i = 0; i < top.length; i++) {
      const j = (i + 1) % top.length
      triangle(bottom[i], bottom[j], top[j], .86)
      triangle(bottom[i], top[j], top[i], .86)
    }
  })
  return part
}

function addMember(model, role, material, color, centers, across, width, height, info = {}) {
  return member(model, role, material, color,
    centers.map(center => ({ center, across: across.clone(), vertical: up.clone() })),
    width, height, { info, bevel: model.full ? .006 : 0 })
}

function roofColor(roof) {
  if (roof === 'timber') return 0x795b3e
  if (roof === 'slate') return 0x515c62
  return 0x984f35
}

function roofPoint(frame, station, across, y) { return frame.world(station, across, y) }

function roofUnderColor(roof) {
  const color = roofColor(roof)
  const shade = c => Math.round(((color >> c) & 255) * .68)
  return (shade(16) << 16) | (shade(8) << 8) | shade(0)
}

function addRoofFinish(model, s, f, bounds) {
  const { start, end, halfWidth, ridgeStart, ridgeEnd } = bounds
  const { world, eaveY, crownY } = f
  const roofRise = crownY - eaveY
  const skinY = across => eaveY + roofRise * (1 - Math.abs(across) / halfWidth) + .025
  const spec = s.roof === 'timber'
    ? { run: .84, depth: .38, gap: .014, thickness: .032, crown: .002, role: 'roof-board', material: 'wood' }
    : s.roof === 'slate'
      ? { run: .55, depth: .43, gap: .014, thickness: .026, crown: .003, role: 'roof-slate', material: 'roof' }
      : { run: .44, depth: .36, gap: .012, thickness: .022, crown: .003, role: 'roof-tile', material: 'roof' }
  const color = s.roof === 'timber' ? timberLight : roofColor(s.roof)
  // Lay each course on a rectangular grid in roof coordinates. The two
  // hip lines clip the actual tile polygon, including the staggered end
  // pieces. Cutting only at a course's upper edge leaves sawtooth gaps.
  function clip(polygon, distance) {
    const out = []
    let prev = polygon.at(-1), before = distance(...prev)
    for (const point of polygon) {
      const after = distance(...point)
      if (before * after < 0 && Math.min(Math.abs(before), Math.abs(after)) > 1e-8) {
        const t = before / (before - after)
        out.push(prev.map((q, i) => q + t * (point[i] - q)))
      }
      if (after >= -1e-8) out.push(point)
      prev = point
      before = after
    }
    return out
  }
  const hipped = s.roofShape === 'hipped'
  let tileIndex = 0
  function cover(left, right, position, info) {
    const rows = Math.max(1, Math.round((halfWidth - .043 + spec.gap) / (spec.depth + spec.gap)))
    const pitch = (halfWidth - .043 + spec.gap) / rows
    const columns = Math.max(1, Math.round((right(halfWidth) - left(halfWidth)) / (spec.run + spec.gap)))
    const run = (right(halfWidth) - left(halfWidth) + spec.gap) / columns
    for (let course = 0; course < rows; course++) {
      const a = .035 + course * pitch, b = a + pitch - spec.gap
      const origin = left(halfWidth) - (course % 2 ? run / 2 : 0)
      for (let i = 0; i < columns + course % 2; i++) {
        const x = origin + run * i, z = x + run - spec.gap
        let poly = clip([[x, a], [x, b], [z, b], [z, a]], (u, v) => u - left(v))
        if (poly.length < 3) continue
        poly = clip(poly, (u, v) => right(v) - u)
        if (poly.length < 3) continue
        const area = poly.reduce((sum, [u, v], j) => {
          const [p, q] = poly[(j + 1) % poly.length]
          return sum + u * q - v * p
        }, 0)
        if (Math.abs(area) < .0006) continue
        const points = poly.map(([u, v]) => position(u, v))
        roofPanel(model, s, spec.role, spec.material, color, points,
          { ...info, course, tile: tileIndex++, measured: true, edgeGap: spec.gap }, spec)
      }
    }
  }
  for (const side of [-1, 1]) {
    const edge = d => hipped ? halfWidth - d + .012 : .012
    cover(d => start + edge(d), d => end - edge(d),
      (u, d) => world(u, side * d, skinY(d)), { side })
  }
  if (hipped) {
    for (const far of [false, true]) {
      const ridge = far ? ridgeEnd : ridgeStart
      cover(d => .012 - d, d => d - .012,
        (u, d) => world(ridge + (far ? d : -d), u, skinY(d)), { end: far ? 'end' : 'start' })
    }
  }

  // Fold each ridge cap over both slopes. A horizontal tile at the
  // shoulder elevation would disappear below the ridge on steep roofs.
  const ridgeRun = ridgeEnd - ridgeStart
  const caps = s.roof === 'timber' ? 1 : Math.max(1, Math.round(ridgeRun / .39))
  const seat = spec.thickness * Math.hypot(1, roofRise / halfWidth) - .005
  const half = .125, capDepth = .026
  for (let i = 0; i < caps; i++) {
    const a = ridgeStart + ridgeRun * i / caps + (i ? .004 : 0)
    const b = ridgeStart + ridgeRun * (i + 1) / caps - (i + 1 < caps ? .004 : 0)
    const row = (station, lift) => [-half, 0, half].map(d => world(station, d, skinY(d) + seat + lift))
    const p = row(a, capDepth), q = row(b, capDepth), u = row(a, 0), v = row(b, 0)
    const info = { station: a, finish: s.roof, measured: true, from: xyz(p[1]), to: xyz(q[1]) }
    model.add('ridge-cap', spec.material, seededTone(color, s.seed, i, .04), info, batch => {
      for (let j = 0; j < 2; j++) {
        const k = j + 1, depth = p[j].distanceTo(p[k])
        face(batch, p[j], p[k], q[k], q[j], depth, b-a, 1)
        face(batch, u[k], u[j], v[j], v[k], depth, b-a, .7)
        face(batch, p[k], p[j], u[j], u[k], depth, capDepth, .86)
        face(batch, q[j], q[k], v[k], v[j], depth, capDepth, .86)
      }
      face(batch, p[0], q[0], v[0], u[0], b-a, capDepth, .82)
      face(batch, q[2], p[2], u[2], v[2], b-a, capDepth, .82)
    })
  }

  if (s.roofShape === 'hipped' && s.roof !== 'timber') {
    const capWidth = .14, capRun = .42
    for (const endIndex of [0, 1]) for (const side of [-1, 1]) {
      const eaveStation = endIndex ? end : start
      const ridgeStation = endIndex ? ridgeEnd : ridgeStart
      const hipLength = Math.hypot(ridgeStation - eaveStation, halfWidth, roofRise)
      const count = Math.max(2, Math.ceil(hipLength / capRun))
      const gap = .008 / hipLength
      const hipPoint = u => {
        const station = eaveStation + (ridgeStation - eaveStation) * u
        const across = halfWidth * (1 - u)
        return world(station, side * across, skinY(across) + .022)
      }
      for (let i = 0; i < count; i++) {
        const u0 = i / count + gap / 2, u1 = (i + 1) / count - gap / 2
        if (u1 <= u0) continue
        beam(model, 'hip-cap', 'roof', color, hipPoint(u0), hipPoint(u1), capWidth * 1.55, .045,
          { info: { end: endIndex ? 'end' : 'start', side, course: i, finish: s.roof, measured: true } })
      }
    }
  }

  const overhang = halfWidth - s.width / 2
  for (const side of [-1, 1]) {
    beam(model, 'eave-fascia', 'wood', timber, world(start, side * halfWidth, eaveY - .017),
      world(end, side * halfWidth, eaveY - .017), .12, .09,
      { info: { side, measured: true, overhang } })
  }
  if (s.roofShape === 'gabled') {
    for (const station of [start, end]) for (const side of [-1, 1]) {
      const ridgeGap = .085
      beam(model, 'gable-trim', 'wood', timberLight,
        world(station, side * halfWidth, eaveY - .018),
        world(station, side * ridgeGap, skinY(ridgeGap) - .025), .075, .04,
        { info: { end: station === start ? 'start' : 'end', side, measured: true } })
    }
    for (const station of [start, end]) beam(model, 'gable-apex', 'wood', timber,
      world(station, -.085, crownY - .025), world(station, .085, crownY - .025), .065, .04,
      { info: { end: station === start ? 'start' : 'end', measured: true } })
  } else if (ridgeRun > .08) {
    for (const endIndex of [0, 1]) for (const side of [-1, 1]) {
      const ridgeStation = endIndex ? ridgeEnd : ridgeStart
      const supportStation = endIndex ? s.length : 0
      const supportAcross = side * s.width / 2
      const supportY = eaveY + roofRise * (overhang / halfWidth) + .025 - .048
      beam(model, 'hip-trim', 'wood', timberLight,
        world(supportStation, supportAcross, supportY), world(ridgeStation, 0, crownY - .048), .075, .045,
        { info: { end: endIndex ? 'end' : 'start', side, measured: true } })
    }
  }
}

// Measure to the outside shoulder of the 120 mm ridge. The vertical
// projection of a sloping cut grows with pitch. Seat the purlins on the
// actual rafters, whose feet stop at the wall instead of the overhang.
function roofSeats(s, f) {
  const overhang = s.roofShape === 'hipped' ? .22 : .18
  const pitch = (f.crownY - f.eaveY) / (s.width / 2 + overhang)
  const ridgeY = f.crownY + .025 - .06 * pitch - .046 * Math.hypot(1, pitch)
  const gap = .045
  const seat = z => f.eaveY + (ridgeY - f.eaveY) * (s.width / 2 - Math.abs(z)) / (s.width / 2 - gap)
  return { overhang, ridgeY, gap, seat }
}

function roofAssembly(model, s, f) {
  const { length, width, roofShape, roof, profile } = s
  const { world, eaveY, crownY, stations } = f
  const { overhang, ridgeY, gap, seat } = roofSeats(s, f)
  const roofWidth = width + overhang * 2
  const halfRoofWidth = roofWidth / 2
  const start = -overhang, end = length + overhang
  const skinColor = roofUnderColor(roof)
  if (roofShape === 'gabled') {
    for (const side of [-1, 1]) {
      const eave = side * halfRoofWidth
      const corners = side > 0
        ? [world(start, eave, eaveY + .025), world(end, eave, eaveY + .025),
          world(end, 0, crownY + .025), world(start, 0, crownY + .025)]
        : [world(start, eave, eaveY + .025), world(start, 0, crownY + .025),
          world(end, 0, crownY + .025), world(end, eave, eaveY + .025)]
      surface(model, 'roof-cover', 'roof', skinColor, corners, { side, shape: 'gabled', finish: roof })
    }
    addMember(model, 'ridge-beam', 'wood', timber, [world(0, 0, ridgeY), world(length, 0, ridgeY)],
      vec(f.rx, 0, f.rz), .12, .07, { profile, shape: 'gabled' })
    for (const side of [-1, 1]) for (const fraction of [.45]) {
      const across = side * halfRoofWidth * (1 - fraction)
      const y = seat(across)
      addMember(model, 'purlin', 'wood', timberLight, [world(0, across, y), world(length, across, y)],
        vec(f.rx, 0, f.rz), .08, .075, { side, fraction })
    }
    addRoofFinish(model, s, f, { start, end, halfWidth: halfRoofWidth, ridgeStart: start, ridgeEnd: end })
    return
  }

  const ridgeStart = Math.min(end, start + halfRoofWidth)
  const ridgeEnd = Math.max(start, end - halfRoofWidth)
  const ridgePoint = (station, y = crownY) => world(station, 0, y)
  const sideSurfacesAreTris = ridgeEnd - ridgeStart < .04
  for (const side of [-1, 1]) {
    const across = side * halfRoofWidth
    const eaveStart = roofPoint(f, start, across, eaveY + .025)
    const eaveEnd = roofPoint(f, end, across, eaveY + .025)
    const r0 = ridgePoint(sideSurfacesAreTris ? (start + end) / 2 : ridgeStart, crownY + .025)
    const r1 = ridgePoint(sideSurfacesAreTris ? (start + end) / 2 : ridgeEnd, crownY + .025)
    const corners = side > 0
      ? sideSurfacesAreTris ? [eaveStart, eaveEnd, r0] : [eaveStart, eaveEnd, r1, r0]
      : sideSurfacesAreTris ? [eaveStart, r0, eaveEnd] : [eaveStart, r0, r1, eaveEnd]
    surface(model, 'roof-cover', 'roof', skinColor, corners, { side, shape: 'hipped', finish: roof })
  }
  const ridgeMid = (ridgeStart + ridgeEnd) / 2
  const frontRidge = ridgePoint(sideSurfacesAreTris ? ridgeMid : ridgeStart, crownY + .025)
  const backRidge = ridgePoint(sideSurfacesAreTris ? ridgeMid : ridgeEnd, crownY + .025)
  surface(model, 'roof-cover', 'roof', skinColor,
    [world(start, -halfRoofWidth, eaveY + .025), world(start, halfRoofWidth, eaveY + .025), frontRidge],
    { end: 'start', shape: 'hipped', finish: roof })
  surface(model, 'roof-cover', 'roof', skinColor,
    [world(end, halfRoofWidth, eaveY + .025), world(end, -halfRoofWidth, eaveY + .025), backRidge],
    { end: 'end', shape: 'hipped', finish: roof })
  if (!sideSurfacesAreTris) {
    beam(model, 'ridge-beam', 'wood', timber, ridgePoint(ridgeStart, ridgeY), ridgePoint(ridgeEnd, ridgeY),
      .12, .07, { info: { profile, shape: 'hipped' } })
  }
  for (const endIndex of [0, 1]) for (const side of [-1, 1]) {
    const station = endIndex ? length : 0
    const across = side * width / 2
    const toe = world(station, across, eaveY)
    const tip = ridgePoint(endIndex ? ridgeEnd : ridgeStart, ridgeY)
    beam(model, 'hip-rafter', 'wood', timberLight, toe, tip, .09, .06,
      { info: { end: endIndex ? 'end' : 'start', side } })
  }
  const ridgeLength = Math.max(0, ridgeEnd - ridgeStart)
  if (ridgeLength > .12) for (const side of [-1, 1]) {
    const across = side * halfRoofWidth * .5
    const y = seat(across)
    const run = Math.abs(across)
    addMember(model, 'purlin', 'wood', timberLight,
      [world(ridgeStart - run, across, y), world(ridgeEnd + run, across, y)], vec(f.rx, 0, f.rz), .075, .07,
      { side, fraction: .5 })
  }
  // Cross rafters sit under the roof skin at the actual measured roof section.
  for (const station of stations.slice(1, -1)) {
    const t = Math.max(0, Math.min(1, (station - ridgeStart) / Math.max(ridgeLength, .001)))
    const isRidgeStation = station >= ridgeStart && station <= ridgeEnd
    if (!isRidgeStation) continue
    for (const side of [-1, 1]) {
      const a = world(station, side * width / 2, eaveY)
      const b = world(station, side * gap, ridgeY)
      beam(model, 'rafter', 'wood', timberLight, a, b, .09, .065,
        { info: { station, side, roofShape, fraction: t } })
    }
  }
  addRoofFinish(model, s, f, { start, end, halfWidth: halfRoofWidth, ridgeStart, ridgeEnd })
}

function frameMembers(model, s, f) {
  const { length, width, profile, plinthHeight } = s
  const { stations, world, groundAt, eaveY, postSize, embed, rx, rz } = f
  const across = vec(rx, 0, rz)
  const market = profile === 'market'
  const postMaterial = 'wood'
  const postColor = market ? timberLight : timber
  const railHeight = .15
  const railCenterY = eaveY - railHeight / 2
  const footingSize = market ? .38 : .29
  for (const station of stations) {
    for (const side of [-1, 1]) {
      const z = side * width / 2
      const ground = groundAt(station, z)
      const groundPoint = world(station, z, ground)
      const foot = beam(model, 'footing', 'stone', stone,
        groundPoint.clone().addScaledVector(up, -embed), groundPoint, footingSize, footingSize,
        { info: { station, side, embed, measured: true } })
      model.plan.footings.push({ id: foot.id, position: xyz(groundPoint), embed })
      if (plinthHeight > .025) {
        const plinth = beam(model, 'stone-plinth', 'stone', stone,
          groundPoint, world(station, z, ground + plinthHeight),
          postSize + (market ? .12 : .08), postSize + (market ? .12 : .08),
          { info: { station, side, height: plinthHeight, footId: foot.id } })
        if (market) beam(model, 'post-cap', 'stone', stone,
          world(station, z, ground + plinthHeight - .035), world(station, z, ground + plinthHeight + .005),
          postSize + .035, .05, { info: { station, side, plinthId: plinth.id } })
      }
      const postBottom = ground + (plinthHeight > .025 ? plinthHeight + (market ? .005 : 0) : 0)
      const postTop = railCenterY - railHeight / 2
      beam(model, 'post', postMaterial, postColor, world(station, z, postBottom), world(station, z, postTop),
        postSize, postSize, { info: { station, side, groundY: ground, topY: postTop } })
    }
  }

  // Eaves span from post centre to post centre. Their underside is the post top.
  for (const side of [-1, 1]) {
    const z = side * width / 2
    const centers = stations.map(station => world(station, z, railCenterY))
    addMember(model, 'eave-beam', 'wood', timber, centers, across, .16, railHeight,
      { side, eaveY, measured: true })
  }
  // Every frame station receives a bearing tie below the eaves.
  for (const station of stations) {
    const tieInset = .08 // half the width of the eave beam
    beam(model, 'tie-beam', 'wood', timber,
      world(station, -width / 2 + tieInset, railCenterY), world(station, width / 2 - tieInset, railCenterY), .14, railHeight,
      { info: { station, width } })
  }

  if (s.roofShape === 'gabled') {
    const { gap, ridgeY } = roofSeats(s, f)
    for (const station of stations) {
      for (const side of [-1, 1]) {
        const a = world(station, side * width / 2, eaveY)
        const b = world(station, side * gap, ridgeY)
        beam(model, 'rafter', 'wood', timberLight, a, b, .105, .07,
          { info: { station, side, profile } })
      }
    }
  }

  if (stations.length > 1) {
    const braceRun = Math.min(.48, length / (s.bayCount * 2))
    for (const endIndex of [0, stations.length - 1]) {
      const station = stations[endIndex]
      const toward = endIndex ? -1 : 1
      const anchorStation = station + toward * braceRun
      if (anchorStation < .05 || anchorStation > length - .05) continue
      for (const side of [-1, 1]) {
        const z = side * width / 2
        beam(model, 'knee-brace', 'wood', timberLight,
          world(station, z, eaveY - .56), world(anchorStation, z, eaveY - .12), .075, .075,
          { info: { end: endIndex ? 'end' : 'start', side, bay: endIndex ? s.bayCount - 1 : 0 } })
      }
    }
  }
}

function addWeatherboards(model, s, f) {
  if (!s.weatherboard) return
  const { length, width, bayCount, plinthHeight, sideWalls, profile } = s
  const { stations, world, groundAt, eaveY, postSize, rx, rz } = f
  const backAcross = -width / 2 - .025
  const boardHeight = profile === 'stop' ? .145 : .16
  const gap = .015
  const courses = Math.max(1, Math.floor((eaveY - f.datum - plinthHeight - .32) / (boardHeight + gap)))
  const frontNormal = vec(-rx, 0, -rz)
  const inset = postSize / 2 - .004
  for (let bay = 0; bay < bayCount; bay++) {
    const a = stations[bay] + inset
    const b = stations[bay + 1] - inset
    if (b - a < .1) continue
    for (let row = 0; row < courses; row++) {
      const yOffset = plinthHeight + row * (boardHeight + gap)
      const yA = groundAt(a, -width / 2) + yOffset + boardHeight / 2
      const yB = groundAt(b, -width / 2) + yOffset + boardHeight / 2
      const p0 = world(a, backAcross, yA), p1 = world(b, backAcross, yB)
      member(model, 'weatherboard', 'wood', seededTone(timberLight, s.seed, bay * 71 + row),
        [{ center: p0, across: up, vertical: frontNormal }, { center: p1, across: up, vertical: frontNormal }],
        boardHeight, .027, { info: { wall: 'back', bay, course: row, thickness: .027 }, bevel: model.full ? .004 : 0 })
    }
  }
  if (!sideWalls) return
  for (const endIndex of [0, 1]) {
    const station = endIndex ? length : 0
    const outside = station + (endIndex ? .025 : -.025)
    const wallAcrossStart = -width / 2 + inset
    const wallAcrossEnd = width / 2 - inset
    const span = wallAcrossEnd - wallAcrossStart
    const count = Math.max(1, Math.ceil(span / 1.2))
    for (let row = 0; row < courses; row++) {
      const yOffset = plinthHeight + row * (boardHeight + gap)
      // Interior terrain samples are bends in one board. Cutting the run
      // into short lengths here left unsupported ends between the posts.
      const normal = vec(f.dx, 0, f.dz)
      const sections = Array.from({ length: count + 1 }, (_, i) => {
        const z = wallAcrossStart + span * i / count
        const y = groundAt(station, z) + yOffset + boardHeight / 2
        return { center: world(outside, z, y), across: up, vertical: normal }
      })
      member(model, 'weatherboard', 'wood', seededTone(timberLight, s.seed, (endIndex + 1) * 991 + row * 31),
        sections, boardHeight, .027, { info: { wall: endIndex ? 'end' : 'start', bay: 0, course: row }, bevel: model.full ? .004 : 0 })
    }
  }
}

function addPaving(model, s, f) {
  if (!s.pavingEnabled) return
  const { length, width, bayCount, seed } = s
  const { world, groundAt, padRaise } = f
  const over = .22
  const alongStart = -over, alongEnd = length + over
  const acrossStart = -width / 2 - over, acrossEnd = width / 2 + over
  const columns = Math.max(1, Math.ceil((alongEnd - alongStart) / .72))
  const rows = Math.max(1, Math.ceil((acrossEnd - acrossStart) / .72))
  const floorSections = []
  for (let i = 0; i < columns; i++) for (let j = 0; j < rows; j++) {
    const a0 = alongStart + (alongEnd - alongStart) * i / columns + .008
    const a1 = alongStart + (alongEnd - alongStart) * (i + 1) / columns - .008
    const z0 = acrossStart + (acrossEnd - acrossStart) * j / rows + .008
    const z1 = acrossStart + (acrossEnd - acrossStart) * (j + 1) / rows - .008
    const points = [
      world(a0, z0, groundAt(a0, z0) + padRaise), world(a0, z1, groundAt(a0, z1) + padRaise),
      world(a1, z1, groundAt(a1, z1) + padRaise), world(a1, z0, groundAt(a1, z0) + padRaise),
    ]
    const below = .055
    const part = surface(model, 'pad-paver', 'stone', seededTone(paving, seed, i * rows + j, .075), points,
      { column: i, row: j, measured: true }, below)
    const record = { id: part.id, role: 'shelter-floor', points: points.map(xyz), below }
    model.plan.surfaces.push(record)
    floorSections.push(record)
  }
  model.plan.shelter.floorSections = floorSections
  model.plan.shelter.pad = { length: length + over * 2, width: width + over * 2, overhang: over, raise: padRaise }
}

function addCycleRacks(model, s, f) {
  if (!s.racks) return []
  const { length, width, bayCount, rackSpacing, seed } = s
  const { world, groundAt, padRaise, rx, rz } = f
  const rackData = []
  let index = 0
  for (let bay = 0; bay < bayCount; bay++) {
    const a = f.stations[bay] + .42, b = f.stations[bay + 1] - .42
    if (b <= a) continue
    const count = Math.max(1, Math.floor((b - a) / rackSpacing) + 1)
    for (let slot = 0; slot < count; slot++) {
      const station = count === 1 ? (a + b) / 2 : a + (b - a) * slot / (count - 1)
      const across = -width * .02
      const base = (offset, elevation = 0) => groundAt(station, offset) + padRaise + elevation
      const left = -0.34, right = 0.34, spring = .62, radius = .34
      const path = [world(station, left, base(left)), world(station, left, base(left, spring))]
      for (let i = 1; i < 8; i++) {
        const angle = Math.PI - Math.PI * i / 8
        const sideAcross = radius * Math.cos(angle)
        const upOffset = spring + radius * Math.sin(angle)
        path.push(world(station, sideAcross, base(sideAcross, upOffset)))
      }
      path.push(world(station, right, base(right, spring)), world(station, right, base(right)))
      const rack = strand(model, 'bike-rack', metal, path, .044,
        { material: 'metal', stripe: false, sides: model.full ? 10 : 7, info: { rack: index, bay, station, usableWidth: .74, clearHeight: spring + radius } })
      const anchorIds = []
      for (const side of [-1, 1]) {
        const p0 = world(station, side < 0 ? left - .055 : right - .055, base(side < 0 ? left : right, .015))
        const p1 = world(station, side < 0 ? left + .055 : right + .055, base(side < 0 ? left : right, .015))
        const plate = beam(model, 'rack-anchor', 'metal', metal, p0, p1, .10, .025,
          { info: { rackId: rack.id, side: side < 0 ? 'back' : 'front' } })
        anchorIds.push(plate.id)
      }
      rackData.push({ id: rack.id, anchorIds, bay, station, feet: [xyz(path[0]), xyz(path.at(-1))],
        clearHeight: spring + radius, usableWidth: .74, seed: seed ^ index })
      index++
    }
  }
  return rackData
}

function entrances(model, s, f) {
  const { width, bayCount, profile, length } = s
  const { stations, world, groundAt, eaveY, postSize, padRaise, rx, rz } = f
  // Boards close the back, and with side walls the ends too.
  const sides = profile === 'market' && !s.weatherboard ? [1, -1] : [1]
  const result = []
  for (const side of sides) for (let bay = 0; bay < bayCount; bay++) {
    const stationA = stations[bay] + postSize / 2
    const stationB = stations[bay + 1] - postSize / 2
    if (stationB <= stationA) continue
    const across = side * width / 2
    const middle = (stationA + stationB) / 2
    const floorA = groundAt(stationA, across) + padRaise
    const floorB = groundAt(stationB, across) + padRaise
    const ceiling = eaveY - .18
    const innerA = world(stationA, across, floorA)
    const innerB = world(stationB, across, floorB)
    const topA = world(stationA, across, ceiling)
    const topB = world(stationB, across, ceiling)
    const direction = vec(rx * side, 0, rz * side)
    const thresholdAcross = across + side * .22
    const thresholdY = groundAt(middle, thresholdAcross) + padRaise
    const id = (side > 0 ? 'front-' : 'back-') + bay
    const leftPost = model.plan.parts.find(part => part.role === 'post' && part.station === stations[bay] && part.side === side)?.id
    const rightPost = model.plan.parts.find(part => part.role === 'post' && part.station === stations[bay + 1] && part.side === side)?.id
    const clearWidth = stationB - stationA
    const clearHeight = ceiling - Math.max(floorA, floorB)
    result.push({ id, side: side > 0 ? 'front' : 'back', bay, clearWidth, clearHeight,
      threshold: xyz(world(middle, thresholdAcross, thresholdY)), direction: xyz(direction),
      corners: [xyz(innerA), xyz(innerB), xyz(topB), xyz(topA)],
      obstructionIds: [leftPost, rightPost].filter(Boolean) })
    model.plan.connectors.push({ id, position: xyz(world(middle, thresholdAcross, thresholdY)),
      direction: xyz(direction), width: clearWidth, clearHeight, role: 'shelter-entrance' })
  }
  // Axis-end thresholds support a continuous through-route on fully open forms.
  if ((profile === 'cycle' || profile === 'market') && !(s.weatherboard && s.sideWalls)) for (const endIndex of [0, 1]) {
    const station = endIndex ? length + .22 : -.22
    const across = 0
    const floor = groundAt(station, across) + padRaise
    const direction = vec(f.dx * (endIndex ? 1 : -1), 0, f.dz * (endIndex ? 1 : -1))
    const id = endIndex ? 'end' : 'start'
    const threshold = xyz(world(station, across, floor))
    result.push({ id, side: id, bay: endIndex ? bayCount - 1 : 0,
      clearWidth: width - postSize * 2, clearHeight: eaveY - .18 - floor, threshold,
      direction: xyz(direction), corners: [], obstructionIds: [] })
    model.plan.connectors.push({ id, position: threshold, direction: xyz(direction),
      width: width - postSize * 2, clearHeight: eaveY - .18 - floor, role: 'shelter-entrance' })
  }
  return result
}

export function buildShelter(kind, points, options = {}, heightAt = () => 0, site) {
  const s = settings(kind, points, options, heightAt)
  const f = measure(s)
  const { width, length, profile, bayCount, plinthHeight } = s
  const { stations, world, groundAt, datum, eaveY, crownY, postSize, embed, padRaise } = f
  const planShelter = {
    profile, length, width, bay: length / bayCount, bayCount, eaveY, crownY, floorY: datum,
    frontSide: 1, roof: { shape: s.roofShape, finish: s.roof, overhang: s.roofShape === 'hipped' ? .22 : .18 },
    stoneBases: s.stoneBases, plinthHeight, weatherboard: s.weatherboard, sideWalls: s.weatherboard && s.sideWalls,
    sections: f.sections, entrances: [], racks: [], accessClearance: [], floorSections: [],
  }
  const model = new Assembly({
    kind, anchors: points, closed: false, axisLength: length, seed: s.seed, detail: s.detail,
    width, parts: [], footings: [], connectors: [], surfaces: [], shelter: planShelter,
  })
  frameMembers(model, s, f)
  roofAssembly(model, s, f)
  addWeatherboards(model, s, f)
  addPaving(model, s, f)
  model.plan.shelter.entrances = entrances(model, s, f)
  model.plan.shelter.racks = addCycleRacks(model, s, f)
  model.plan.shelter.accessClearance = model.plan.shelter.entrances.map(entry => ({
    id: 'clear-' + entry.id, threshold: entry.threshold, direction: entry.direction,
    width: entry.clearWidth, height: entry.clearHeight, obstructionIds: entry.obstructionIds,
  }))
  const { group, plan } = model.compile()
  // Expose the frame shape as surveyed points, including local-to-world slope.
  plan.shelter.sections = stations.map(station => ({
    station,
    leftFoot: xyz(world(station, -width / 2, groundAt(station, -width / 2))),
    rightFoot: xyz(world(station, width / 2, groundAt(station, width / 2))),
    leftEave: xyz(world(station, -width / 2, eaveY)),
    crown: xyz(world(station, 0, crownY)),
    rightEave: xyz(world(station, width / 2, eaveY)),
  }))
  plan.shelter.floorY = datum
  plan.shelter.padRaise = padRaise
  plan.shelter.postSize = postSize
  plan.shelter.embed = embed
  return { group, plan }
}
