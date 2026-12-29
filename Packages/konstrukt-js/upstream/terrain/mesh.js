import { Matrix4, Vector3 } from 'three'
import { surveyInverse, updateSurveyWorld } from '../rigid.js'

// Keep the host's materials, buffers and LOD changes out of the collision mesh.
// Transform into the survey frame before rounding any large world coordinates.
function snapshot(source, worldToLocal) {
  const vertices = [], faces = [], bodies = []
  const p = new Vector3(), a = new Vector3(), b = new Vector3(), c = new Vector3()
  function append(geometry, matrix) {
    if (worldToLocal) matrix = new Matrix4().multiplyMatrices(worldToLocal, matrix)
    const position = geometry.attributes.position, index = geometry.index
    if (position?.itemSize !== 3 || !position.getX || (index && index.itemSize !== 1))
      throw new TypeError('Expected readable XYZ terrain geometry.')
    const { start, count } = geometry.drawRange
    const end = Math.min(index?.count ?? position.count, start + count)
    if (!Number.isInteger(start) || start < 0 || !Number.isInteger(end) || (end - start) % 3)
      throw new RangeError('The terrain draw range must contain complete triangles.')
    const det = matrix.determinant()
    if (!Number.isFinite(det) || det === 0) throw new RangeError('Use a finite, non-singular terrain transform.')
    const remap = new Uint32Array(position.count)
    const body = bodies.length
    function vertex(i) {
      const id = index ? index.getX(i) : i
      if (!Number.isInteger(id) || id < 0 || id >= position.count)
        throw new RangeError('Terrain index outside the position buffer.')
      if (!remap[id]) {
        p.fromBufferAttribute(position, id).applyMatrix4(matrix)
        const x = Math.fround(p.x), y = Math.fround(p.y), z = Math.fround(p.z)
        if (!Number.isFinite(x) || !Number.isFinite(y) || !Number.isFinite(z))
          throw new RangeError('Expected finite terrain vertices.')
        vertices.push(x, y, z)
        remap[id] = vertices.length / 3
      }
      return remap[id] - 1
    }
    for (let i = start; i < end; i += 3) {
      const u = vertex(i), v = vertex(i + 1), w = vertex(i + 2)
      a.fromArray(vertices, u * 3)
      b.fromArray(vertices, v * 3).sub(a)
      c.fromArray(vertices, w * 3).sub(a)
      if (!b.cross(c).lengthSq()) continue
      bodies.push(body)
      if (det < 0) faces.push(u, w, v)
      else faces.push(u, v, w)
    }
  }
  function visit(object) {
    if (object.isLOD && object.levels.length) return visit(object.levels[object.getCurrentLevel()].object)
    if (object.isMesh) {
      if (object.isBatchedMesh || object.isSkinnedMesh || object.geometry.morphAttributes.position?.length)
        throw new TypeError('Bake animated or batched terrain to static meshes first.')
      if (object.isInstancedMesh) {
        const matrix = new Matrix4()
        for (let i = 0; i < object.count; i++) {
          object.getMatrixAt(i, matrix)
          append(object.geometry, matrix.premultiply(object.matrixWorld))
        }
      } else append(object.geometry, object.matrixWorld)
    }
    for (const child of object.children) visit(child)
  }
  if (source?.isBufferGeometry) append(source, new Matrix4())
  else if (source?.isObject3D) {
    updateSurveyWorld(source)
    visit(source)
  } else throw new TypeError('Expected a terrain BufferGeometry or Object3D.')
  if (!faces.length) throw new RangeError('Terrain needs at least one non-degenerate triangle.')
  return { positions: new Float32Array(vertices), indices: new Uint32Array(faces), bodies: new Uint32Array(bodies) }
}

export function spatialIndex(positions, indices) {
  // Semantic walks may use doubles right up to a shared polyline endpoint.
  const bounds = new positions.constructor(indices.length / 3 * 4)
  const a = new Vector3(), b = new Vector3(), c = new Vector3()
  function read(i) {
    a.fromArray(positions, indices[i * 3] * 3)
    b.fromArray(positions, indices[i * 3 + 1] * 3)
    c.fromArray(positions, indices[i * 3 + 2] * 3)
  }
  for (let i = 0; i < indices.length / 3; i++) {
    read(i)
    bounds[4 * i]     = Math.min(a.x, b.x, c.x)
    bounds[4 * i + 1] = Math.min(a.z, b.z, c.z)
    bounds[4 * i + 2] = Math.max(a.x, b.x, c.x)
    bounds[4 * i + 3] = Math.max(a.z, b.z, c.z)
  }
  const query = indexBounds(bounds)
  return (x0,z0,x1,z1,visit) => query(x0,z0,x1,z1,i=>{
    read(i)
    visit(a,b,c,i)
  })
}

// Each triangle, socket or segment occupies one leaf regardless of its
// footprint. Partition the indices, so source IDs keep their original order.
export function indexBounds(bounds) {
  const order = new Uint32Array(bounds.length / 4)
  for (let i=0;i<order.length;i++) order[i]=i
  function build(start, end) {
    let x0 = Infinity, z0 = Infinity, x1 = -Infinity, z1 = -Infinity
    for (let j = start; j < end; j++) {
      const k = order[j] * 4
      x0 = Math.min(x0, bounds[k])
      z0 = Math.min(z0, bounds[k + 1])
      x1 = Math.max(x1, bounds[k + 2])
      z1 = Math.max(z1, bounds[k + 3])
    }
    const node = { x0, z0, x1, z1, start, end }
    if (end - start > 8) {
      const axis = x1 - x0 > z1 - z0 ? 0 : 1
      const center = i => bounds[i * 4 + axis] + bounds[i * 4 + axis + 2]
      order.subarray(start, end).sort((i, j) => center(i) - center(j))
      const mid = Math.floor((start + end) / 2)
      node.left = build(start, mid)
      node.right = build(mid, end)
    }
    return node
  }
  const root = build(0, order.length)
  return (x0, z0, x1, z1, visit) => {
    function query(node) {
      if (node.x0 > x1 || node.z0 > z1 || node.x1 < x0 || node.z1 < z0) return
      if (node.left) {
        query(node.left)
        query(node.right)
        return
      }
      for (let j = node.start; j < node.end; j++) {
        const i = order[j], k = 4 * i
        if (bounds[k] > x1 || bounds[k + 1] > z1 || bounds[k + 2] < x0 || bounds[k + 3] < z0) continue
        visit(i)
      }
    }
    query(root)
  }
}

const edge = (a, b, p) => (a.x - p.x) * (b.z - p.z) - (a.z - p.z) * (b.x - p.x)
// For winding counts a ray exactly on a shared edge belongs to one face.
const owns = (a, b) => a.z < b.z || (a.z === b.z && a.x < b.x)
export function crossing(a, b, c, p, halfOpen = false, tolerance = 0) {
  const u = edge(b, c, p), v = edge(c, a, p), w = edge(a, b, p)
  const area = u + v + w
  const limit = -tolerance * area * area
  if (!area || u * area < limit || v * area < limit || w * area < limit) return null
  if (halfOpen && ((!u && owns(b, c) !== (area > 0)) ||
    (!v && owns(c, a) !== (area > 0)) || (!w && owns(a, b) !== (area > 0)))) return null
  return a.y + ((b.y - a.y) * v + (c.y - a.y) * w) / area
}

// Clip rock facets against the three vertical sides of a sloping deck triangle.
// This also catches vertical walls, small spikes and gaps between sample rays.
function clip(poly, a, b) {
  const out = []
  let prev = poly.at(-1), d = edge(a, b, prev)
  for (const p of poly) {
    const e = edge(a, b, p)
    if (d * e < 0) out.push(new Vector3().lerpVectors(prev, p, d / (d - e)))
    if (e >= 0) out.push(p)
    prev = p
    d = e
  }
  return out
}

// Pair the crossings of each mesh/instance independently. In particular, a
// terrain sheet through a rock cannot be the exit face of that rock.
function volumes(events, add) {
  let body, winding = 0, start
  events.sort((p, q) => p.body - q.body || p.y - q.y)
  for (const hit of events) {
    if (hit.body !== body) {
      body = hit.body
      winding = 0
    }
    if (hit.delta > 0 && winding++ === 0) start = hit.y
    if (hit.delta < 0 && winding > 0 && --winding === 0) add(start, hit.y)
  }
}

function intervals(query, bodies, a, b, c, add) {
  const area = edge(a, b, c)
  if (!area) throw new RangeError('A walk surface must span an area in XZ.')
  if (area < 0) return intervals(query, bodies, a, c, b, add)
  const center = { x: (a.x + b.x + c.x) / 3, z: (a.z + b.z + c.z) / 3, y: (a.y + b.y + c.y) / 3 }
  const events = []
  query(Math.min(a.x, b.x, c.x), Math.min(a.z, b.z, c.z),
    Math.max(a.x, b.x, c.x), Math.max(a.z, b.z, c.z), (u, v, w, triangle) => {
      let poly = clip([u, v, w], a, b)
      if (poly.length) poly = clip(poly, b, c)
      if (poly.length) poly = clip(poly, c, a)
      if (!poly.length) return
      let lo = Infinity, hi = -Infinity
      for (const p of poly) {
        const dy = p.y - a.y - ((b.y - a.y) * edge(c, a, p) + (c.y - a.y) * edge(a, b, p)) / area
        lo = Math.min(lo, dy)
        hi = Math.max(hi, dy)
      }
      add(lo, hi)
      const y = crossing(u, v, w, center, true)
      if (y !== null) events.push({ body: bodies[triangle], y: y - center.y, delta: Math.sign(edge(u, v, w)) })
    })
  // Where no boundary crosses the deck, the entire triangle is either inside
  // or outside. One interior ray then suffices, even for nested overhangs.
  volumes(events, add)
}

/** Snapshot outward-wound static meshes. Treat the returned buffers as read-only. */
export function createTerrainMesh(source, {localToWorld} = {}) {
  const { positions, indices, bodies } = snapshot(source, surveyInverse(localToWorld))
  const query = spatialIndex(positions, indices)
  function hitsAt(x, z) {
    if (!Number.isFinite(x) || !Number.isFinite(z)) throw new TypeError('Expected finite terrain coordinates.')
    const hits = [], events = [], point = { x, z }
    query(x, z, x, z, (a, b, c, triangle) => {
      const y = crossing(a, b, c, point, false)
      if (y === null) return
      if (crossing(a, b, c, point, true) !== null)
        events.push({ body: bodies[triangle], y, delta: Math.sign(edge(a, b, c)) })
      const normal = b.sub(a).cross(c.sub(a)).normalize()
      hits.push({ y, normal: { x: normal.x, y: normal.y, z: normal.z }, triangle })
    })
    hits.sort((a, b) => a.y - b.y || b.normal.y - a.normal.y || a.triangle - b.triangle)
    const unique = []
    for (const hit of hits) {
      const prev = unique.at(-1)
      if (!prev || hit.y - prev.y > 1e-8) unique.push(hit)
      else if (hit.normal.y > prev.normal.y) unique[unique.length - 1] = hit
    }
    // Inside describes the interval just above a hit. A shelf trapped in
    // another rock still appears in the ray results but cannot be a footing.
    const spans = []
    volumes(events, (lo, hi) => spans.push({lo, hi}))
    spans.sort((a, b) => a.lo - b.lo)
    let end = -Infinity, i = 0
    for (const hit of unique) {
      while (i < spans.length && spans[i].lo <= hit.y + 1e-8) end = Math.max(end, spans[i++].hi)
      hit.inside = end > hit.y + 1e-8
    }
    return unique
  }
  function heightAt(x, z, ceiling = Infinity) {
    if (!Number.isFinite(ceiling) && ceiling !== Infinity) throw new TypeError('Expected a finite terrain ceiling.')
    const hits = hitsAt(x, z)
    for (let i = hits.length - 1; i >= 0; i--)
      if (!hits[i].inside && hits[i].normal.y > 0 && hits[i].y <= ceiling + 1e-8) return hits[i].y
    return null
  }
  function lift(points, { below = 0, above = 0 } = {}) {
    if (![below, above].every(n => Number.isFinite(n) && n >= 0))
      throw new RangeError('Expected finite non-negative clearance distances.')
    if (!Array.isArray(points) || points.length < 3 || points.some(p => ![p?.x, p?.y, p?.z].every(Number.isFinite)))
      throw new TypeError('Expected a convex walk surface of finite XYZ points.')
    const blocked = []
    const add = (lo, hi) => { if (hi + below >= -1e-9) blocked.push([lo - above, hi + below]) }
    for (let i = 2; i < points.length; i++) intervals(query, bodies, points[0], points[i - 1], points[i], add)
    blocked.sort((a, b) => a[0] - b[0])
    let offset = 0
    for (const [lo, hi] of blocked) {
      if (lo > offset + 1e-9) break
      if (hi >= offset - 1e-9) offset = hi + .00001
    }
    return offset
  }
  return { positions, indices, hitsAt, heightAt, lift, intersects: (points, options) => lift(points, options) > 0 }
}
