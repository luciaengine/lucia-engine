const EPS = 1e-8

const xyz = p => [p?.x, p?.y, p?.z]
const finite3 = p => Array.isArray(p) && p.length === 3 && p.every(Number.isFinite)
const cross2 = (a, b, c) => (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])

function hull(points) {
  const sorted = points.filter(p => p.every(Number.isFinite))
    .sort((a, b) => a[0] - b[0] || a[1] - b[1])
    .filter((p, i, all) => !i || Math.hypot(p[0] - all[i - 1][0], p[1] - all[i - 1][1]) > EPS)
  if (sorted.length < 3) return []
  const half = ps => {
    const result = []
    for (const p of ps) {
      while (result.length > 1 && cross2(result.at(-2), result.at(-1), p) <= EPS) result.pop()
      result.push(p)
    }
    result.pop()
    return result
  }
  const polygon = [...half(sorted), ...half(sorted.slice().reverse())]
  return Math.abs(area2(polygon)) > EPS ? polygon : []
}

function area2(polygon) {
  return polygon.reduce((sum, p, i) => {
    const next = polygon[(i + 1) % polygon.length]
    return sum + p[0] * next[1] - next[0] * p[1]
  }, 0) / 2
}

function corners(collider) {
  const elements = collider?.matrix?.elements
  if (elements?.length === 16 && Array.from(elements).every(Number.isFinite)) {
    return Array.from({length: 8}, (_, i) => {
      const x = i & 1 ? .5 : -.5, y = i & 2 ? .5 : -.5, z = i & 4 ? .5 : -.5
      const w = elements[3] * x + elements[7] * y + elements[11] * z + elements[15]
      const inverseW = Math.abs(w) > EPS ? 1 / w : 1
      return [
        (elements[0] * x + elements[4] * y + elements[8] * z + elements[12]) * inverseW,
        (elements[1] * x + elements[5] * y + elements[9] * z + elements[13]) * inverseW,
        (elements[2] * x + elements[6] * y + elements[10] * z + elements[14]) * inverseW
      ]
    })
  }
  const center = xyz(collider?.center), size = xyz(collider?.size)
  if (!finite3(center) || !finite3(size)) return []
  return Array.from({length: 8}, (_, i) => [0, 1, 2].map(axis =>
    center[axis] + (i & (1 << axis) ? 1 : -1) * Math.abs(size[axis]) / 2))
}

function colliderInfo(collider) {
  const points = corners(collider)
  if (points.length !== 8) return null
  const polygon = hull(points.map(p => [p[0], p[2]]))
  if (!polygon.length) return null
  return {
    polygon,
    minY: Math.min(...points.map(p => p[1])),
    maxY: Math.max(...points.map(p => p[1])),
    center: [
      points.reduce((sum, p) => sum + p[0], 0) / points.length,
      points.reduce((sum, p) => sum + p[1], 0) / points.length,
      points.reduce((sum, p) => sum + p[2], 0) / points.length
    ]
  }
}

// Outlines keep their own point order, so notches and bends stay open. A loop
// that crosses itself or covers nothing falls back to its convex hull.
function outline(points) {
  const loop = points.filter(p => p.every(Number.isFinite))
    .filter((p, i, all) => !i || Math.hypot(p[0] - all[i - 1][0], p[1] - all[i - 1][1]) > EPS)
  if (loop.length > 1 && Math.hypot(loop[0][0] - loop.at(-1)[0], loop[0][1] - loop.at(-1)[1]) <= EPS) loop.pop()
  const crossed = loop.some((a, i) => loop.some((c, j) => {
    const b = loop[(i + 1) % loop.length], d = loop[(j + 1) % loop.length]
    return cross2(a, b, c) * cross2(a, b, d) < -EPS && cross2(c, d, a) * cross2(c, d, b) < -EPS
  }))
  return loop.length >= 3 && !crossed && Math.abs(area2(loop)) > EPS ? loop : hull(points)
}

function surfaceNormal(points) {
  const normal = [0, 0, 0]
  for (let i = 0; i < points.length; i++) {
    const a = xyz(points[i]), b = xyz(points[(i + 1) % points.length])
    if (!finite3(a) || !finite3(b)) return null
    normal[0] += (a[1] - b[1]) * (a[2] + b[2])
    normal[1] += (a[2] - b[2]) * (a[0] + b[0])
    normal[2] += (a[0] - b[0]) * (a[1] + b[1])
  }
  const length = Math.hypot(...normal)
  if (length < EPS) return null
  const unit = normal.map(v => v / length)
  if (unit[1] < 0) return unit.map(v => -v)
  return unit
}

function surfaceArea(surface) {
  const points = surface?.points
  if (!Array.isArray(points) || points.length < 3 || !points.every(p => finite3(xyz(p)))) return null
  const normal = surfaceNormal(points)
  const area = outline(points.map(p => [p.x, p.z]))
  if (!normal || Math.abs(normal[1]) < .08 || !area.length) return null
  return {area, normal, y: points.reduce((sum, p) => sum + p.y, 0) / points.length}
}

function inside(point, polygon) {
  let contained = false
  for (let i = 0, j = polygon.length - 1; i < polygon.length; j = i++) {
    const a = polygon[i], b = polygon[j]
    if ((a[1] > point[1]) !== (b[1] > point[1]) &&
      point[0] < (b[0] - a[0]) * (point[1] - a[1]) / (b[1] - a[1]) + a[0]) contained = !contained
  }
  return contained
}

function supportsCollider(info, collider, surface, grade) {
  if (!/(tabletop|seat|deck)/i.test(surface.role ?? '') || info.minY < grade + .12) return false
  if (Math.abs(info.maxY - surface.y) > .065) return false
  return inside([info.center[0], info.center[2]], surface.area)
}

function asSocket(source, fallbackId = 'connector', fallbackRole = 'connector') {
  if (!finite3(xyz(source?.position))) return null
  const id = typeof source.id === 'string' && source.id ? source.id : fallbackId
  const label = `${source.role ?? ''} ${id}`.toLowerCase()
  // A role that names a water fitting counts as water. Without a role the id decides too.
  const water = source.role == null
    ? /(tap|spout|bibcock|faucet|outlet|water|hose|irrigat)/.test(label)
    : /(^|[-_ ])(tap|spout|bibcock|faucet|outlet|water)($|[-_ ])/.test(String(source.role).toLowerCase())
  const role = water ? 'water' : source.role ?? fallbackRole
  const socket = {id, role, position: xyz(source.position)}
  if (finite3(xyz(source.direction))) socket.direction = xyz(source.direction)
  if (Number.isFinite(source.width)) socket.width = source.width
  if (Number.isFinite(source.boreDiameter)) socket.boreDiameter = source.boreDiameter
  return socket
}

function corridor(center, direction, width, depth, id) {
  if (!finite3(center) || !finite3(direction) || !Number.isFinite(width) || width <= 0) return null
  const length = Math.hypot(direction[0], direction[2])
  if (length < EPS) return null
  const dx = direction[0] / length, dz = direction[2] / length
  const halfDepth = Math.max(.36, Math.min(1, depth ?? .56)) / 2
  const halfWidth = width / 2
  const along = [dx * halfDepth, dz * halfDepth], across = [-dz * halfWidth, dx * halfWidth]
  const area = [
    [center[0] - along[0] - across[0], center[2] - along[1] - across[1]],
    [center[0] + along[0] - across[0], center[2] + along[1] - across[1]],
    [center[0] + along[0] + across[0], center[2] + along[1] + across[1]],
    [center[0] - along[0] + across[0], center[2] - along[1] + across[1]]
  ]
  return {id, area}
}

// One convex piece between each pair of neighbouring cross sections.
const strip = (left, right) => left.slice(1)
  .map((p, i) => hull([left[i], p, right[i + 1], right[i]]))
  .filter(area => area.length)

function corridorForLine(points, width, id) {
  if (!Array.isArray(points) || points.length < 2 || !Number.isFinite(width) || width <= 0) return []
  const left = [], right = []
  points.forEach((p, i) => {
    const before = points[Math.max(0, i - 1)], after = points[Math.min(points.length - 1, i + 1)]
    const dx = after[0] - before[0], dz = after[1] - before[1], length = Math.hypot(dx, dz)
    if (length < EPS) return
    const nx = -dz / length * width / 2, nz = dx / length * width / 2
    left.push([p[0] + nx, p[1] + nz])
    right.push([p[0] - nx, p[1] - nz])
  })
  return strip(left, right).map(area => ({id, area}))
}

function pointsArea(points) {
  if (!Array.isArray(points)) return null
  const flat = points.map(p => Array.isArray(p)
    ? (p.length >= 3 ? [p[0], p[2]] : [p[0], p[1]])
    : [p?.x, p?.z])
    .filter(p => Number.isFinite(p[0]) && Number.isFinite(p[1]))
  const area = outline(flat)
  return area.length ? area : null
}

function pathRows(placement) {
  const paths = []
  const add = (id, points) => {
    const area = pointsArea(points)
    if (area) paths.push({id, area})
  }
  for (const [index, passage] of (placement.passages ?? []).entries()) {
    const pts = passage.points ?? []
    const center = pts.length ? [
      pts.reduce((sum, p) => sum + p.x, 0) / pts.length,
      pts.reduce((sum, p) => sum + p.y, 0) / pts.length,
      pts.reduce((sum, p) => sum + p.z, 0) / pts.length
    ] : null
    const path = corridor(center, xyz(passage.direction), passage.width, .56, passage.id ?? `passage-${index + 1}`)
    if (path) paths.push(path)
  }

  for (const [index, opening] of (placement.openings ?? []).entries()) {
    const width = opening.clearWidth ?? opening.widthM ?? opening.width
    const path = corridor(xyz(opening.position), xyz(opening.direction), width, opening.clearance ?? .56,
      opening.id ?? `opening-${index + 1}`)
    if (path) paths.push(path)
  }

  const road = placement.road
  if (Array.isArray(road?.sections) && road.sections.length > 1) {
    const edges = road.sections.flatMap(section => {
      const center = xyz(section.center), across = xyz(section.across)
      if (!finite3(center) || !finite3(across)) return []
      const length = Math.hypot(across[0], across[2])
      if (length < EPS) return []
      const radius = (road.overallWidth ?? road.width ?? 0) / 2
      const axis = [across[0] / length * radius, across[2] / length * radius]
      return [[[center[0] + axis[0], center[2] + axis[1]], [center[0] - axis[0], center[2] - axis[1]]]]
    })
    for (const area of strip(edges.map(e => e[0]), edges.map(e => e[1]))) paths.push({id: 'road', area})
  }

  const stone = placement.stonePath
  if (Array.isArray(stone?.sections) && stone.sections.length > 1) {
    const sections = stone.sections.map(s => [xyz(s.left), xyz(s.right)]).filter(s => s.every(finite3))
      .map(s => s.map(p => [p[0], p[2]]))
    for (const area of strip(sections.map(s => s[0]), sections.map(s => s[1]))) paths.push({id: 'stone-path', area})
  }

  const driveway = placement.driveway
  if (Array.isArray(driveway?.sections) && driveway.sections.length > 1) {
    for (const side of ['left', 'right']) {
      const line = driveway.sections.map(s => xyz(s[side])).filter(finite3).map(p => [p[0], p[2]])
      paths.push(...corridorForLine(line, driveway.trackWidth ?? .24, `driveway-${side}`))
    }
  }

  const roundabout = placement.roundabout
  if (Array.isArray(roundabout?.ring)) add('roundabout', roundabout.ring)
  for (const [index, approach] of (roundabout?.approaches ?? []).entries()) add(`roundabout-approach-${index + 1}`, approach)
  if (Array.isArray(placement.culvert?.deckPanels))
    for (const [index, panel] of placement.culvert.deckPanels.entries()) add(panel.id ?? `culvert-deck-${index + 1}`, panel.points)
  if (placement.plaza?.outline) add('plaza', placement.plaza.outline)
  for (const [index, access] of (placement.shelter?.accessClearance ?? []).entries())
    add(access.id ?? `shelter-access-${index + 1}`, access.points)
  return paths
}

function wallRows(colliders, infos) {
  const walls = []
  for (let i = 0; i < colliders.length; i++) {
    const collider = colliders[i], info = infos[i], elements = collider?.matrix?.elements
    if (!info || !/(wall|panel|cladding|fence|masonry|brick|rubble)/i.test(collider.role ?? '')) continue
    // A collider given as center and size is axis aligned.
    const framed = elements?.length === 16 && Array.from(elements).every(Number.isFinite)
    const xAxis = framed ? [elements[0], elements[2]] : [Math.abs(collider.size.x), 0]
    const zAxis = framed ? [elements[8], elements[10]] : [0, Math.abs(collider.size.z)]
    const xLength = Math.hypot(...xAxis), zLength = Math.hypot(...zAxis)
    const major = xLength >= zLength ? xAxis : zAxis
    const majorLength = Math.max(xLength, zLength), minorLength = Math.min(xLength, zLength)
    if (majorLength < .65 || minorLength > .4 || info.maxY - info.minY < .65 || Math.hypot(...major) < EPS) continue
    // The line runs along the face that leaning tools stand against, a
    // centimetre clear of the footprint the wall itself occupies.
    const half = major.map(v => v / 2), off = (minorLength / 2 + .01) / majorLength
    const x = info.center[0] - major[1] * off, z = info.center[2] + major[0] * off
    walls.push({
      id: typeof collider.id === 'string' && collider.id ? collider.id : `wall-${walls.length + 1}`,
      a: [x - half[0], z - half[1]], b: [x + half[0], z + half[1]],
      height: info.maxY - info.minY
    })
  }
  return walls
}

// Adapt Konstrukt's structural placement data without importing its renderer or math package.
export function fromKonstrukt(placement, {id = 'structure'} = {}) {
  if (!placement || typeof placement !== 'object') throw new TypeError('Expected Konstrukt placement data')
  if (typeof id !== 'string' || !id) throw new TypeError('Site needs a stable id')

  const colliders = Array.isArray(placement.colliders) ? placement.colliders : []
  const infos = colliders.map(colliderInfo)
  const footings = (placement.footings ?? []).map(f => xyz(f?.position)).filter(finite3)
  const lowestCollider = infos.filter(Boolean).map(info => info.minY)
  const grade = footings.length
    ? Math.min(...footings.map(p => p[1]))
    : lowestCollider.length ? Math.min(...lowestCollider) : 0
  const surfaces = [], reserved = []
  for (const [index, source] of (placement.surfaces ?? []).entries()) {
    const converted = surfaceArea(source)
    if (!converted) continue
    const role = source.role ?? 'surface'
    if (/clearance/i.test(role)) {
      reserved.push(converted.area)
      continue
    }
    if (/planting|waterline|water|soil/i.test(role)) continue
    surfaces.push({
      id: source.id ?? `${role}-${index + 1}`,
      role,
      area: converted.area,
      y: converted.y,
      origin: xyz(source.points[0]),
      normal: converted.normal
    })
  }

  const occupied = [...reserved]
  colliders.forEach((collider, index) => {
    const info = infos[index]
    if (!info || info.minY > grade + .32) return
    if (surfaces.some(surface => supportsCollider(info, collider, surface, grade))) return
    occupied.push(info.polygon)
  })

  const sockets = []
  for (const [index, connector] of (placement.connectors ?? []).entries()) {
    const socket = asSocket(connector, `connector-${index + 1}`)
    if (socket) sockets.push(socket)
  }
  for (const [index, anchor] of (placement.wallAnchors ?? []).entries()) {
    const socket = asSocket(anchor, `anchor-${index + 1}`, 'anchor')
    if (socket) sockets.push({...socket, role: anchor.role ?? 'anchor'})
  }

  return {
    id,
    sockets,
    surfaces,
    occupied,
    paths: pathRows(placement).map(path => path.area),
    walls: wallRows(colliders, infos)
  }
}
