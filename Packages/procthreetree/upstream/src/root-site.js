import {
  Box3,
  BoxGeometry,
  BufferAttribute,
  BufferGeometry,
  CylinderGeometry,
  Euler,
  Matrix4,
  Quaternion,
  Ray,
  SphereGeometry,
  Triangle,
  Vector3,
} from 'three'
import { supportRock } from './rocks/geometry.js'
import { formations, rockPresets } from './rocks/catalog.js'

// Site units are metres. Local Y is gravity-up, the planting point is (0,0,0).
// All three consumers (growth, the editor and export) build the same triangles.
export const siteLimits = Object.freeze({ props: 12, vertices: 60000, triangles: 60000 })
export const propKinds = ['rock', 'box', 'sphere', 'cylinder', 'ramp', 'mesh']
export const siteStones = Object.keys(rockPresets).filter((k) => !formations.includes(k))
const rad = Math.PI / 180
function check(test, message) {
  if (!test) throw new RangeError('Root site: ' + message)
}
function number(value, fallback, lo, hi, name) {
  if (value === undefined) return fallback
  check(
    Number.isFinite(value) && value >= lo && value <= hi,
    name + ' must be between ' + lo + ' and ' + hi,
  )
  return value
}
function validObject(value, fields) {
  check(value && typeof value === 'object' && !Array.isArray(value), 'expected settings')
  for (const key of Object.keys(value)) check(fields.includes(key), 'unknown field ' + key)
}
function pack(view) {
  const bytes = new Uint8Array(view.buffer, view.byteOffset, view.byteLength)
  let raw = ''
  for (let i = 0; i < bytes.length; i += 8192) raw += String.fromCharCode(...bytes.subarray(i, i + 8192))
  return btoa(raw)
}
function unpack(value, Type) {
  check(
    typeof value === 'string' && value.length > 0 && value.length <= 960000 && value.length % 4 === 0,
    'invalid mesh size',
  )
  let raw
  try {
    raw = atob(value)
  } catch {
    throw new RangeError('Root site: invalid mesh encoding')
  }
  check(raw.length % (3 * Type.BYTES_PER_ELEMENT) === 0 && raw.length > 0, 'incomplete triangles')
  const bytes = new Uint8Array(raw.length)
  for (let i = 0; i < raw.length; i++) bytes[i] = raw.charCodeAt(i)
  return new Type(bytes.buffer)
}

// Dragging a prop changes its pose repeatedly. Keep one validated,
// immutable payload per imported mesh, without retaining closed projects.
const parsed = new WeakMap()
function meshData(source) {
  if (parsed.has(source)) return parsed.get(source)
  validObject(source, ['xyz', 'tri'])
  const xyz = unpack(source.xyz, Float32Array),
    tri = unpack(source.tri, Uint16Array)
  check(
    xyz.length <= siteLimits.vertices * 3 && tri.length <= siteLimits.triangles * 3,
    'use a smaller collision mesh',
  )
  check(
    xyz.every((x) => Number.isFinite(x) && Math.abs(x) <= 1e6) && tri.every((i) => i < xyz.length / 3),
    'invalid mesh coordinates or indices',
  )
  const a = new Vector3(),
    b = new Vector3(),
    c = new Vector3()
  let usable = false
  for (let i = 0; i < tri.length && !usable; i += 3) {
    a.fromArray(xyz, tri[i] * 3)
    b.fromArray(xyz, tri[i + 1] * 3).sub(a)
    c.fromArray(xyz, tri[i + 2] * 3).sub(a)
    usable = b.cross(c).lengthSq() > 1e-28
  }
  check(usable, 'empty or degenerate mesh')
  const packed = Object.freeze({ xyz: source.xyz, tri: source.tri })
  const data = { xyz, tri, packed }
  parsed.set(packed, data)
  return data
}

// Save geometry only. No external file handles, URLs or material dependencies.
export function rootMesh(positions, indices, name = 'Imported mesh') {
  check(
    positions.length > 0 && positions.length % 3 === 0 && positions.length <= siteLimits.vertices * 3,
    'limit of 60,000 vertices',
  )
  check(
    indices.length > 0 && indices.length % 3 === 0 && indices.length <= siteLimits.triangles * 3,
    'limit of 60,000 triangles',
  )
  check(
    indices.every((i) => Number.isInteger(i) && i >= 0 && i < positions.length / 3),
    'invalid face',
  )
  const xyz = new Float32Array(positions)
  const size = new Box3().setFromArray(xyz).getSize(new Vector3())
  check(Number.isFinite(size.length()) && size.length() > 1e-6, 'empty mesh')
  const scale = Math.min(1, 200 / Math.max(size.x, size.y, size.z))
  const dimension = (v) => Math.max(0.001, v * scale)
  const source = { xyz: pack(xyz), tri: pack(new Uint16Array(indices)) }
  return rootSiteSettings({
    props: [
      {
        kind: 'mesh',
        name,
        width: dimension(size.x),
        height: dimension(size.y),
        depth: dimension(size.z),
        source,
      },
    ],
  }).props[0]
}

export function rootSiteSettings(input) {
  if (input === true) input = {}
  validObject(input, ['slope', 'heading', 'reach', 'exposure', 'branching', 'props', 'ground'])
  const ground = input.ground
  if (ground) {
    validObject(ground, ['reach', 'heights'])
    check(Number.isFinite(ground.reach) && ground.reach > 0 && ground.reach <= 8192 &&
      Array.isArray(ground.heights) && ground.heights.length === 121 &&
      Array.from(ground.heights).every((h) => Number.isFinite(h) && Math.abs(h) <= 819200), 'invalid ground patch')
  }
  const props = input.props ?? []
  check(Array.isArray(props) && props.length <= siteLimits.props, 'use at most 12 props')
  let vertices = 0,
    triangles = 0
  return {
    ...(ground && { ground: { reach: ground.reach, heights: [...ground.heights] } }),
    slope: number(input.slope, 0, 0, 60, 'slope'),
    heading: number(input.heading, 0, 0, 360, 'heading'),
    reach: number(input.reach, 1, 0.3, 2.5, 'reach'),
    exposure: number(input.exposure, 0.72, 0, 1, 'exposure'),
    branching: number(input.branching, 0.65, 0, 1, 'branching'),
    props: Array.from(props, (p, i) => {
      validObject(p, [
        'kind',
        'name',
        'width',
        'height',
        'depth',
        'x',
        'z',
        'lift',
        'yaw',
        'pitch',
        'roll',
        'seed',
        'source',
        'stone',
      ])
      check(propKinds.includes(p.kind), 'unknown prop')
      if (p.stone != null) check(p.kind === 'rock' && siteStones.includes(p.stone), 'unknown stone')
      const mesh = p.kind === 'mesh'
      check(mesh === !!p.source, 'imported props require a triangle mesh')
      let data
      if (mesh) {
        data = meshData(p.source)
        const { xyz, tri } = data
        vertices += xyz.length / 3
        triangles += tri.length / 3
        check(
          vertices <= siteLimits.vertices && triangles <= siteLimits.triangles,
          'use at most 60,000 vertices and 60,000 triangles across imports',
        )
      }
      const seed = number(p.seed, i + 1, 0, 999999, 'seed')
      check(Number.isInteger(seed), 'invalid seed')
      return {
        kind: p.kind,
        name: typeof p.name === 'string' ? p.name.slice(0, 80) : p.kind,
        seed,
        x: number(p.x, 0, -200, 200, 'X'),
        z: number(p.z, 0, -200, 200, 'Z'),
        lift: number(p.lift, 0, -200, 200, 'elevation'),
        width: number(p.width, 2, 0.001, 200, 'width'),
        height: number(p.height, 0.65, 0.001, 200, 'height'),
        depth: number(p.depth, 1.6, 0.001, 200, 'depth'),
        yaw: number(p.yaw, 0, -360, 360, 'yaw'),
        pitch: number(p.pitch, 0, -360, 360, 'pitch'),
        roll: number(p.roll, 0, -360, 360, 'roll'),
        ...(p.kind === 'rock' ? { stone: p.stone ?? 'Granite Boulder' } : {}),
        ...(mesh ? { source: data.packed } : {}),
      }
    }),
  }
}

function shape(prop) {
  if (prop.kind === 'mesh') {
    const { xyz, tri } = meshData(prop.source)
    const geometry = new BufferGeometry()
    geometry.setAttribute('position', new BufferAttribute(xyz.slice(), 3))
    geometry.setIndex(new BufferAttribute(tri.slice(), 1))
    return geometry
  }
  if (prop.kind === 'box') return new BoxGeometry()
  if (prop.kind === 'ramp') {
    const g = new BufferGeometry()
    g.setAttribute(
      'position',
      new BufferAttribute(new Float32Array([0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 1, 1, 0, 1, 1, 1, 1]), 3),
    )
    g.setIndex([0, 2, 1, 3, 4, 5, 0, 1, 4, 0, 4, 3, 1, 2, 5, 1, 5, 4, 0, 3, 5, 0, 5, 2])
    return g
  }
  if (prop.kind === 'sphere') return new SphereGeometry(1, 40, 24)
  if (prop.kind === 'cylinder') return new CylinderGeometry(1, 1, 1, 40)
  return supportRock({ ...rockPresets[prop.stone], seed: prop.seed })
}

// A BVH over triangle footprints. The top surface of the actual mesh wins,
// including open surfaces, reversed winding, overlapping props and ledges.
function split(faces) {
  let x0 = Infinity,
    z0 = Infinity,
    x1 = -Infinity,
    z1 = -Infinity,
    y = -Infinity,
    y0 = Infinity
  for (const f of faces) {
    x0 = Math.min(x0, f.x0)
    x1 = Math.max(x1, f.x1)
    z0 = Math.min(z0, f.z0)
    z1 = Math.max(z1, f.z1)
    y = Math.max(y, f.y)
    y0 = Math.min(y0, f.y0)
  }
  if (faces.length <= 10) return { x0, z0, x1, z1, y, y0, faces }
  const x = x1 - x0 > z1 - z0
  faces.sort(x ? (a, b) => a.x0 + a.x1 - b.x0 - b.x1 : (a, b) => a.z0 + a.z1 - b.z0 - b.z1)
  const mid = faces.length >> 1
  let a = split(faces.slice(0, mid)),
    b = split(faces.slice(mid))
  if (a.y < b.y) [a, b] = [b, a]
  return { x0, z0, x1, z1, y, y0, a, b }
}
function ceiling(node, x, z, best) {
  if (x < node.x0 || x > node.x1 || z < node.z0 || z > node.z1 || best >= node.y) return best
  if (!node.faces) return ceiling(node.b, x, z, ceiling(node.a, x, z, best))
  for (const f of node.faces) {
    if (f.vertical || best >= f.y || x < f.x0 || x > f.x1 || z < f.z0 || z > f.z1) continue
    const u = (x - f.ax) * f.ux + (z - f.az) * f.uz
    const v = (x - f.ax) * f.vx + (z - f.az) * f.vz
    if (u >= -1e-7 && v >= -1e-7 && u + v <= 1.0000001) best = Math.max(best, f.ay + u * f.by + v * f.cy)
  }
  return best
}
function addFaces(g, list) {
  const p = g.attributes.position,
    idx = g.index?.array
  const a = new Vector3(),
    b = new Vector3(),
    c = new Vector3()
  for (let i = 0; i < (idx?.length ?? p.count); i += 3) {
    a.fromBufferAttribute(p, idx?.[i] ?? i)
    b.fromBufferAttribute(p, idx?.[i + 1] ?? i + 1)
    c.fromBufferAttribute(p, idx?.[i + 2] ?? i + 2)
    const bx = b.x - a.x,
      bz = b.z - a.z,
      cx = c.x - a.x,
      cz = c.z - a.z
    const area = bx * cz - cx * bz,
      vertical = Math.abs(area) < 1e-14,
      det = vertical ? 1 : area
    list.push({
      x0: Math.min(a.x, b.x, c.x),
      x1: Math.max(a.x, b.x, c.x),
      z0: Math.min(a.z, b.z, c.z),
      z1: Math.max(a.z, b.z, c.z),
      y0: Math.min(a.y, b.y, c.y),
      vertical,
      bx,
      bz,
      cx,
      cz,
      y: Math.max(a.y, b.y, c.y),
      ax: a.x,
      ay: a.y,
      az: a.z,
      by: b.y - a.y,
      cy: c.y - a.y,
      ux: cz / det,
      uz: -cx / det,
      vx: -bz / det,
      vz: bx / det,
    })
  }
}

// Find the shortest correction back to a face after a root rounds a corner.
// Restrict the search to a local radius so a nearby prop cannot capture a
// long unsupported span. Winding is immaterial for open meshes.
function closestProbe(spatial, seat) {
  const tri = new Triangle(),
    p = new Vector3(),
    candidate = new Vector3()
  return (point, radius) => {
    p.copy(point)
    p.y += seat
    let best = radius * radius,
      nearest = null
    function visit(node) {
      const dx = Math.max(0, node.x0 - p.x, p.x - node.x1)
      const dy = Math.max(0, node.y0 - p.y, p.y - node.y)
      const dz = Math.max(0, node.z0 - p.z, p.z - node.z1)
      if (dx * dx + dy * dy + dz * dz >= best) return
      if (!node.faces) {
        visit(node.a)
        visit(node.b)
        return
      }
      for (const f of node.faces) {
        tri.a.set(f.ax, f.ay, f.az)
        tri.b.set(f.bx, f.by, f.bz).add(tri.a)
        tri.c.set(f.cx, f.cy, f.cz).add(tri.a)
        tri.closestPointToPoint(p, candidate)
        const d = p.distanceToSquared(candidate)
        if (d < best) {
          best = d
          nearest ??= new Vector3()
          nearest.copy(candidate)
        }
      }
    }
    visit(spatial)
    if (nearest) nearest.y -= seat
    return nearest
  }
}

// A horizontal section through the same BVH. Vertical faces have zero
// projected area in a height query but are critical here. Trace inwards
// from the exposed side, stopping at the first actual triangle.
function sideProbe(spatial, seat) {
  const ray = new Ray(),
    a = new Vector3(),
    b = new Vector3(),
    c = new Vector3(),
    hit = new Vector3()
  return (point, out, front, back) => {
    ray.origin.copy(point).addScaledVector(out, front)
    ray.origin.y += seat
    ray.direction.copy(out).negate()
    const x = point.x - out.x * back,
      z = point.z - out.z * back
    const loX = Math.min(x, ray.origin.x),
      hiX = Math.max(x, ray.origin.x)
    const loZ = Math.min(z, ray.origin.z),
      hiZ = Math.max(z, ray.origin.z)
    let best = Infinity
    function visit(node) {
      if (
        node.y0 > ray.origin.y ||
        node.y < ray.origin.y ||
        hiX < node.x0 ||
        loX > node.x1 ||
        hiZ < node.z0 ||
        loZ > node.z1
      )
        return
      if (!node.faces) {
        visit(node.a)
        visit(node.b)
        return
      }
      for (const f of node.faces) {
        a.set(f.ax, f.ay, f.az)
        b.set(f.bx, f.by, f.bz).add(a)
        c.set(f.cx, f.cy, f.cz).add(a)
        if (ray.intersectTriangle(a, b, c, false, hit)) best = Math.min(best, hit.distanceTo(ray.origin))
      }
    }
    visit(spatial)
    return best <= front + back ? point.clone().addScaledVector(out, front - best) : null
  }
}

export function createRootSite(input) {
  const settings = rootSiteSettings(input)
  const grade = Math.tan(settings.slope * rad)
  const patch = settings.ground
  const gx = patch ? (patch.heights[61] - patch.heights[59]) * 2.5 / patch.reach : grade * Math.cos(settings.heading * rad)
  const gz = patch ? (patch.heights[71] - patch.heights[49]) * 2.5 / patch.reach : grade * Math.sin(settings.heading * rad)
  const ground = (x, z) => {
    if (!patch) return gx * x + gz * z
    const coord = (v) => Math.min(10, Math.max(0, 5 + v * 5 / patch.reach))
    const u = coord(x), v = coord(z)
    const i = Math.min(9, Math.floor(u)), j = Math.min(9, Math.floor(v)), k = j * 11 + i
    const h = patch.heights
    return ((1 - u + i) * h[k] + (u - i) * h[k+1]) * (1 - v + j) +
      ((1 - u + i) * h[k+11] + (u - i) * h[k+12]) * (v - j)
  }
  const faces = []
  const props = settings.props.map((p) => {
    const geometry = shape(p)
    geometry.computeBoundingBox()
    const box = geometry.boundingBox,
      size = box.getSize(new Vector3()),
      base = box.getCenter(new Vector3())
    base.y = box.min.y
    // A flat mesh has no measurable depth along one axis. Give that
    // axis the same unit conversion as its longest edge for round trips.
    const longest = Math.max(size.x, size.y, size.z)
    const uniform = (longest === size.x ? p.width : longest === size.y ? p.height : p.depth) / longest
    const scale = (dim, s) => (s > 1e-8 ? dim / s : uniform)
    const matrix = new Matrix4()
      .compose(
        new Vector3(),
        new Quaternion().setFromEuler(new Euler(p.pitch * rad, p.yaw * rad, p.roll * rad, 'YXZ')),
        new Vector3(scale(p.width, size.x), scale(p.height, size.y), scale(p.depth, size.z)),
      )
      .multiply(new Matrix4().makeTranslation(-base.x, -base.y, -base.z))
    geometry.applyMatrix4(matrix)
    // Seat the rotated bounding box, including after Z-up conversion.
    const pivot = geometry.boundingBox.getCenter(new Vector3())
    pivot.y = geometry.boundingBox.min.y
    const offset = new Vector3(p.x, ground(p.x, p.z) + p.lift, p.z).sub(pivot)
    geometry.translate(offset.x, offset.y, offset.z)
    matrix.premultiply(new Matrix4().makeTranslation(offset))
    addFaces(geometry, faces)
    return { prop: p, geometry, matrix }
  })
  const spatial = split(faces)
  const elevation = (x, z) => ceiling(spatial, x, z, ground(x, z))
  const seat = patch ? 0 : elevation(0, 0)
  const normal = new Vector3(-gx, 1, -gz).normalize()
  for (const { geometry, matrix } of props) {
    geometry.translate(0, -seat, 0)
    if (!geometry.hasAttribute('normal')) geometry.computeVertexNormals()
    matrix.premultiply(new Matrix4().makeTranslation(0, -seat, 0))
  }
  return {
    settings,
    props,
    seat,
    normal,
    gx,
    gz,
    wall: sideProbe(spatial, seat),
    closest: closestProbe(spatial, seat),
    height: (x, z) => elevation(x, z) - seat,
    floor: (x, z) => ground(x, z) - seat,
    dispose() {
      for (const p of props) p.geometry.dispose()
    },
  }
}
