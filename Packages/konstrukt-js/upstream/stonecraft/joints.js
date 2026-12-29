import { BufferAttribute, BufferGeometry, ShapeUtils, Vector2, Vector3 } from 'three'

const END_NAMES = ['start', 'end']
const SUPPORTS = new Set(['terminal', 'shared', 'none'])
// A surveyed plane is in doubles, while the finished member vertices are
// Float32. Keep ten micrometres of tolerance at the cut, the same precision
// used to weld the cap boundary. A grazing face is already flush.
const EPSILON = 1e-5
const KEY_SCALE = 1e5
const UP = new Vector3(0, 1, 0)
const settings = new WeakMap()

export function configureEndJoints(plan, options = {}) {
  const ends = options.ends ?? {}
  if (!ends || typeof ends !== 'object' || Array.isArray(ends))
    throw new TypeError('Expected ends.start and ends.end settings.')
  for (const key of Object.keys(ends)) if (!END_NAMES.includes(key))
    throw new RangeError('Choose start or end for an end joint.')

  const result = {}
  for (const end of END_NAMES) {
    const entry = ends[end] ?? {}
    if (!entry || typeof entry !== 'object' || Array.isArray(entry))
      throw new TypeError('Expected an end joint settings object.')
    const flushCut = entry.flushCut ?? false
    const support = entry.support ?? 'terminal'
    const copingInset = entry.copingInset ?? 0
    if (typeof flushCut !== 'boolean') throw new TypeError('Expected flushCut to be a boolean.')
    if (!SUPPORTS.has(support)) throw new RangeError('Choose terminal, shared or none for end support.')
    if (!Number.isFinite(copingInset) || copingInset < 0 || copingInset > Math.min(1, plan.length * .45))
      throw new RangeError('Choose a copingInset between 0 and the available end run.')
    result[end] = { flushCut, support, copingInset }
  }
  settings.set(plan, result)
  return result
}

export function endSupport(plan, end) {
  return settings.get(plan)?.[end]?.support ?? 'terminal'
}

export function endCopingInset(plan, end) {
  return settings.get(plan)?.[end]?.copingInset ?? 0
}

function endpointData(plan, end) {
  const anchors = plan.anchors
  if (!Array.isArray(anchors) || anchors.length < 2) throw new RangeError('End joints need two path anchors.')
  const first = end === 'start'
  const a = first ? anchors[0] : anchors.at(-2)
  const b = first ? anchors[1] : anchors.at(-1)
  let dx = b.x - a.x, dz = b.z - a.z
  const length = Math.hypot(dx, dz)
  if (!(length > 1e-8)) throw new RangeError('End joint tangent collapsed.')
  dx /= length
  dz /= length
  return {
    axis: first ? anchors[0] : anchors.at(-1),
    tangent: first ? { x: -dx, y: 0, z: -dz } : { x: dx, y: 0, z: dz },
  }
}

function bearingAt(plan, end) {
  const sections = plan.sections
  if (sections?.length) {
    const section = end === 'start' ? sections[0] : sections.at(-1)
    if (Number.isFinite(section.fieldTopY)) return section.fieldTopY
    if (Number.isFinite(section.topY)) return section.topY
  }
  const bays = plan.balustrade?.bays
  if (bays?.length) return (end === 'start' ? bays[0].from : bays.at(-1).to).y
  const crowns = plan.crowns
  if (crowns?.length) return (end === 'start' ? crowns[0].from : crowns.at(-1).to).y
  const railPosts = plan.rail?.posts
  if (railPosts?.length) return (end === 'start' ? railPosts[0] : railPosts.at(-1)).position.y
  return 0
}

function meshByMaterial(group) {
  return new Map(group.children.filter(child => child.isMesh).map(mesh => [mesh.name, mesh]))
}

function readVertex(geometry, index) {
  const attributes = {}
  for (const [name, attribute] of Object.entries(geometry.attributes)) {
    const offset = index * attribute.itemSize
    attributes[name] = Array.from(attribute.array.subarray(offset, offset + attribute.itemSize))
  }
  return { attributes }
}

function position(vertex) {
  return vertex.attributes.position
}

function vertexDistance(vertex, plane) {
  const p = position(vertex)
  return (p[0] - plane.point.x) * plane.tangent.x +
    (p[1] - plane.point.y) * plane.tangent.y +
    (p[2] - plane.point.z) * plane.tangent.z
}

function interpolate(a, b, t) {
  const attributes = {}
  for (const [name, av] of Object.entries(a.attributes)) {
    const bv = b.attributes[name]
    attributes[name] = av.map((value, i) => value + (bv[i] - value) * t)
  }
  if (attributes.normal) {
    const length = Math.hypot(...attributes.normal)
    if (length > 1e-8) attributes.normal = attributes.normal.map(value => value / length)
  }
  return { attributes }
}

function onPlane(vertex, plane) {
  const p = position(vertex)
  const d = vertexDistance(vertex, plane)
  p[0] -= plane.tangent.x * d
  p[1] -= plane.tangent.y * d
  p[2] -= plane.tangent.z * d
  return vertex
}

function clipPolygon(vertices, plane) {
  const output = []
  let previous = vertices.at(-1)
  let previousDistance = vertexDistance(previous, plane)
  for (const current of vertices) {
    const currentDistance = vertexDistance(current, plane)
    if ((previousDistance < -EPSILON && currentDistance > EPSILON) ||
        (previousDistance > EPSILON && currentDistance < -EPSILON)) {
      const t = previousDistance / (previousDistance - currentDistance)
      output.push(onPlane(interpolate(previous, current, t), plane))
    }
    if (currentDistance <= EPSILON) output.push(Math.abs(currentDistance) <= EPSILON ? onPlane(current, plane) : current)
    previous = current
    previousDistance = currentDistance
  }
  return output
}

function pointKey(vertex) {
  return position(vertex).map(n => Math.round(n * KEY_SCALE)).join('/')
}

function cutSegments(triangle, polygon, plane) {
  const distances = triangle.map(vertex => vertexDistance(vertex, plane))
  if (!(Math.min(...distances) < -EPSILON && Math.max(...distances) > EPSILON)) return []
  const result = []
  for (let i = 0; i < polygon.length; i++) {
    const a = polygon[i], b = polygon[(i + 1) % polygon.length]
    if (Math.abs(vertexDistance(a, plane)) > 2e-7 || Math.abs(vertexDistance(b, plane)) > 2e-7) continue
    if (pointKey(a) !== pointKey(b)) result.push([a, b])
  }
  return result
}

function loopsFromSegments(segments, partId) {
  const vertices = new Map(), edges = new Map(), adjacency = new Map()
  const addEdge = (a, b) => {
    const ka = pointKey(a), kb = pointKey(b)
    if (ka === kb) return
    vertices.set(ka, a); vertices.set(kb, b)
    const key = ka < kb ? ka + '|' + kb : kb + '|' + ka
    if (edges.has(key)) return
    const edge = { key, a: ka, b: kb, used: false }
    edges.set(key, edge)
    for (const point of [ka, kb]) {
      if (!adjacency.has(point)) adjacency.set(point, [])
      adjacency.get(point).push(edge)
    }
  }
  for (const [a, b] of segments) addEdge(a, b)
  const loops = []
  for (const edge of edges.values()) {
    if (edge.used) continue
    edge.used = true
    const start = edge.a, loop = [vertices.get(start)]
    let current = edge.b
    loop.push(vertices.get(current))
    let closed = current === start
    let guard = edges.size + 1
    while (!closed && guard-- > 0) {
      const next = adjacency.get(current)?.find(candidate => !candidate.used)
      if (!next) break
      next.used = true
      current = next.a === current ? next.b : next.a
      if (current === start) closed = true
      else loop.push(vertices.get(current))
    }
    if (!closed) throw new RangeError('The flush cut could not close member ' + partId + '.')
    if (loop.length >= 3) loops.push(loop)
  }
  return loops
}

function capVertex(source, plane, axes) {
  const attributes = Object.fromEntries(Object.entries(source.attributes).map(([name, values]) => [name, [...values]]))
  attributes.normal = [plane.tangent.x, plane.tangent.y, plane.tangent.z]
  if (attributes.uv) {
    const p = position(source)
    const offset = [p[0] - plane.point.x, p[1] - plane.point.y, p[2] - plane.point.z]
    attributes.uv = [offset[0] * axes.u.x + offset[1] * axes.u.y + offset[2] * axes.u.z, p[1]]
  }
  return { attributes }
}

function capLoops(segments, plane, partId) {
  const tangent = new Vector3(plane.tangent.x, plane.tangent.y, plane.tangent.z).normalize()
  const u = new Vector3().crossVectors(UP, tangent).normalize()
  const loops = loopsFromSegments(segments, partId)
  const triangles = []
  for (const sourceLoop of loops) {
    const loop = sourceLoop.map(vertex => capVertex(vertex, plane, { u }))
    const contour = loop.map(vertex => {
      const p = position(vertex)
      return new Vector2(p[0] * u.x + p[1] * u.y + p[2] * u.z, p[1])
    })
    const faces = ShapeUtils.triangulateShape(contour, [])
    for (const face of faces) {
      let triangle = face.map(index => loop[index])
      const a = new Vector3(...position(triangle[0]))
      const b = new Vector3(...position(triangle[1]))
      const c = new Vector3(...position(triangle[2]))
      if (new Vector3().crossVectors(b.sub(a), c.sub(a)).dot(tangent) < 0)
        triangle = [triangle[0], triangle[2], triangle[1]]
      triangles.push(triangle)
    }
  }
  return triangles
}

function clipTriangles(triangles, plane, partId) {
  const result = [], segments = []
  for (const triangle of triangles) {
    const polygon = clipPolygon(triangle, plane)
    if (polygon.length >= 3) {
      for (let i = 1; i < polygon.length - 1; i++) result.push([polygon[0], polygon[i], polygon[i + 1]])
    }
    segments.push(...cutSegments(triangle, polygon, plane))
  }
  result.push(...capLoops(segments, plane, partId))
  return result
}

function partTriangles(mesh, part) {
  const geometry = mesh.geometry, index = geometry.index
  const result = []
  for (let triangle = part.triangleStart; triangle < part.triangleStart + part.triangleCount; triangle++) {
    const offset = triangle * 3
    const indices = index
      ? [index.getX(offset), index.getX(offset + 1), index.getX(offset + 2)]
      : [offset, offset + 1, offset + 2]
    result.push(indices.map(i => readVertex(geometry, i)))
  }
  return result
}

function atJoint(part, end) {
  return part.jointEnd === end || part.jointEnds?.includes(end)
}

// Reject intact members before decoding their triangles. A rotated bounding
// box can straddle the plane, so use actual vertices for the last check.
function crosses(mesh, part, plane) {
  const { max, min } = part.bounds, { point, tangent: n } = plane
  const x = n.x < 0 ? min.x : max.x, z = n.z < 0 ? min.z : max.z
  if ((x - point.x) * n.x + (z - point.z) * n.z <= EPSILON) return false
  return projection(mesh, part, point, n) > EPSILON
}

function buildPartGeometry(entries, source, mesh) {
  const geometry = new BufferGeometry()
  const attributes = source.attributes
  const vertexCount = entries.reduce((sum, entry) => sum +
    (entry.triangles ? entry.triangles.length * 3 : entry.part.triangleCount * 3), 0)
  const arrays = Object.fromEntries(Object.entries(attributes).map(([name, attribute]) =>
    [name, new Float32Array(vertexCount * attribute.itemSize)]))
  let cursor = 0
  for (const entry of entries) {
    const { part, triangles, sourceStart } = entry
    part.triangleStart = cursor / 3
    if (triangles) {
      part.triangleCount = triangles.length
      part.bounds.makeEmpty()
      for (const triangle of triangles) for (const vertex of triangle) {
        const p = position(vertex)
        for (const [name, values] of Object.entries(vertex.attributes)) {
          const itemSize = attributes[name].itemSize
          arrays[name].set(values, cursor * itemSize)
        }
        part.bounds.expandByPoint(new Vector3(p[0] + mesh.position.x, p[1] + mesh.position.y, p[2] + mesh.position.z))
        cursor++
      }
    } else {
      const index = source.index
      const start = sourceStart * 3, end = (sourceStart + part.triangleCount) * 3
      if (!index) {
        for (const [name, attribute] of Object.entries(attributes)) {
          const size = attribute.itemSize
          arrays[name].set(attribute.array.subarray(start * size, end * size), cursor * size)
        }
        cursor += end - start
        continue
      }
      for (let i = start; i < end; i++) {
        const vertex = index.getX(i)
        for (const [name, attribute] of Object.entries(attributes)) {
          const offset = vertex * attribute.itemSize
          arrays[name].set(attribute.array.subarray(offset, offset + attribute.itemSize), cursor * attribute.itemSize)
        }
        cursor++
      }
    }
  }
  for (const [name, attribute] of Object.entries(attributes))
    geometry.setAttribute(name, new BufferAttribute(arrays[name], attribute.itemSize, attribute.normalized))
  geometry.computeBoundingBox()
  geometry.computeBoundingSphere()
  return geometry
}

function clipGeometry(plan, group) {
  const planes = END_NAMES.map(end => {
    const info = plan.endPlanes[end]
    if (!info?.flushCut) return null
    return { end, info, point: info.axisPoint, tangent: info.outwardTangent }
  }).filter(Boolean)
  if (!planes.length) return

  const meshes = meshByMaterial(group)
  for (const [material, mesh] of meshes) {
    const source = mesh.geometry
    const parts = plan.parts.filter(part => part.material === material)
      .sort((a, b) => a.triangleStart - b.triangleStart)
    if (!parts.length) continue
    const entries = []
    let changed = false
    for (const part of parts) {
      const cuts = planes.filter(plane => atJoint(part, plane.end) &&
        !(part.terminalSupport && plane.info.support === 'terminal') && crosses(mesh, part, plane))
      if (!cuts.length) {
        entries.push({ part, triangles: null, sourceStart: part.triangleStart })
        continue
      }
      changed = true
      let triangles = partTriangles(mesh, part)
      for (const plane of cuts) {
        const local = {
          point: {
            x: plane.point.x - mesh.position.x,
            y: plane.point.y - mesh.position.y,
            z: plane.point.z - mesh.position.z,
          },
          tangent: plane.tangent,
        }
        triangles = clipTriangles(triangles, local, part.id)
      }
      entries.push({ part, triangles, sourceStart: part.triangleStart })
    }
    if (!changed) continue
    const kept = entries.filter(entry => entry.triangles === null || entry.triangles.length)
    mesh.geometry = buildPartGeometry(kept, source, mesh)
    source.dispose()
    const keptIds = new Set(kept.map(entry => entry.part))
    if (keptIds.size !== parts.length) plan.parts = plan.parts.filter(part => part.material !== material || keptIds.has(part))
  }
}

function projection(mesh, part, point, tangent) {
  const { index, attributes: { position: p } } = mesh.geometry
  const first = part.triangleStart * 3, last = first + part.triangleCount * 3
  const dx = mesh.position.x - point.x, dz = mesh.position.z - point.z
  let maximum = 0
  for (let i = first; i < last; i++) {
    const vertex = index ? index.getX(i) : i
    maximum = Math.max(maximum, (p.getX(vertex) + dx) * tangent.x + (p.getZ(vertex) + dz) * tangent.z)
  }
  return maximum
}

function projectionOverhang(plan, group, plane, end) {
  const meshes = meshByMaterial(group)
  let maximum = 0
  for (const part of plan.parts) {
    if (!atJoint(part, end)) continue
    const mesh = meshes.get(part.material)
    if (!mesh) continue
    maximum = Math.max(maximum, projection(mesh, part, plane, plane.tangent))
  }
  return maximum > EPSILON ? maximum : 0
}

export function finishEndJoints(model) {
  const { plan, group } = model
  const configured = settings.get(plan) ?? {
    start: { flushCut: false, support: 'terminal' },
    end: { flushCut: false, support: 'terminal' },
  }
  if (plan.closed) {
    plan.endPlanes = { start: null, end: null }
    return model
  }
  const planes = {}
  for (const end of END_NAMES) {
    const { axis, tangent } = endpointData(plan, end)
    const bearingY = bearingAt(plan, end)
    const base = {
      axisPoint: { x: axis.x, y: bearingY, z: axis.z },
      outwardTangent: tangent,
      leftFaceDistance: plan.width / 2,
      rightFaceDistance: plan.width / 2,
      bearingY,
      flushCut: configured[end].flushCut,
      support: configured[end].support,
      supportOwner: configured[end].support === 'terminal' ? 'piece' :
        configured[end].support === 'shared' ? 'assembly' : 'none',
      copingInset: configured[end].copingInset,
      decorativeOverhang: 0,
    }
    base.decorativeOverhang = projectionOverhang(plan, group, {
      x: base.axisPoint.x, y: base.axisPoint.y, z: base.axisPoint.z, tangent,
    }, end)
    planes[end] = base
  }
  plan.endPlanes = planes
  clipGeometry(plan, group)
  return model
}
