import {
  BufferAttribute, BufferGeometry, Color, DoubleSide, FrontSide, Group,
  Mesh, MeshStandardMaterial, Vector3
} from 'three'
import { point, tau } from './track.js'

class Batch {
  constructor(name) {
    this.name = name
    this.vertices = this.triangles = this.v = this.t = 0
  }
  reserve(vertices, triangles) {
    this.vertices += vertices
    this.triangles += triangles
  }
  allocate() {
    this.positions = new Float32Array(this.vertices * 3)
    this.colors = new Float32Array(this.vertices * 3)
    this.uvs = new Float32Array(this.vertices * 2)
    this.normals = new Float32Array(this.vertices * 3)
    const Index = this.vertices > 65535 ? Uint32Array : Uint16Array
    this.indices = new Index(this.triangles * 3)
  }
  vertex(p, normal, color, shade, u, v, bounds) {
    const k = this.v * 3
    const { min, max } = bounds
    this.positions[k] = p.x
    this.positions[k + 1] = p.y
    this.positions[k + 2] = p.z
    this.normals[k] = normal.x
    this.normals[k + 1] = normal.y
    this.normals[k + 2] = normal.z
    this.colors[k] = color.r * shade
    this.colors[k + 1] = color.g * shade
    this.colors[k + 2] = color.b * shade
    this.uvs[this.v * 2] = u
    this.uvs[this.v * 2 + 1] = v
    this.v++
    min.x = Math.min(min.x, this.positions[k])
    min.y = Math.min(min.y, this.positions[k + 1])
    min.z = Math.min(min.z, this.positions[k + 2])
    max.x = Math.max(max.x, this.positions[k])
    max.y = Math.max(max.y, this.positions[k + 1])
    max.z = Math.max(max.z, this.positions[k + 2])
  }
  tri(a, b, c) {
    this.indices[this.t * 3] = a
    this.indices[this.t * 3 + 1] = b
    this.indices[this.t * 3 + 2] = c
    this.t++
  }
  finish(group) {
    if (this.v !== this.vertices || this.t !== this.triangles) throw new Error('Wildwood batch count mismatch.')
    const g = new BufferGeometry()
    g.setAttribute('position', new BufferAttribute(this.positions, 3))
    g.setAttribute('color', new BufferAttribute(this.colors, 3))
    g.setAttribute('normal', new BufferAttribute(this.normals, 3))
    g.setAttribute('uv', new BufferAttribute(this.uvs, 2))
    g.setIndex(new BufferAttribute(this.indices, 1))
    // Folds share a midrib. Timber sides and cuts have explicit normals.
    if (this.name === 'foliage') g.computeVertexNormals()
    g.computeBoundingBox()
    g.computeBoundingSphere()
    const steel = this.name === 'metal'
    const material = new MeshStandardMaterial({
      name: this.name, vertexColors: true, roughness: steel ? .65 : .89,
      metalness: steel ? .48 : 0, side: this.name === 'foliage' ? DoubleSide : FrontSide
    })
    const mesh = new Mesh(g, material)
    mesh.name = this.name
    mesh.castShadow = mesh.receiveShadow = true
    group.add(mesh)
  }
}

function blankBounds() {
  return { min: {x: Infinity, y: Infinity, z: Infinity}, max: {x: -Infinity, y: -Infinity, z: -Infinity} }
}

// Propagate the section around the axis without a world-up singularity. A
// binding loop returns to the first frame after its accumulated twist is removed.
function frames(line, closed) {
  const end = line.length - 1
  const frames = []
  let length = 0
  for (let i = 0; i <= end; i++) {
    if (i) length += line[i].distanceTo(line[i - 1])
    const a = line[i - 1] ?? (closed ? line[end - 1] : line[0])
    const b = line[i + 1] ?? (closed ? line[1] : line[end])
    const tangent = new Vector3().subVectors(b, a).normalize()
    const across = i ? frames.at(-1).across.clone() :
      Math.abs(tangent.y) > .9 ? new Vector3(1, 0, 0) : new Vector3(0, 1, 0)
    across.projectOnPlane(tangent)
    if (across.lengthSq() < 1e-10) across.crossVectors(tangent, frames.at(-1).tangent)
    across.normalize()
    frames.push({ tangent, across, length })
  }
  if (closed) {
    const a = frames.at(-1).across, b = frames[0].across
    const angle = Math.atan2(new Vector3().crossVectors(a, b).dot(frames[0].tangent), a.dot(b))
    for (const f of frames) f.across.applyAxisAngle(f.tangent, angle * f.length / length)
  }
  return frames
}

function emitRod(spec) {
  const { line, radii, sides, closed, part, skin, cuts, color, endColor, roughness, phase } = spec
  const axes = frames(line, closed)
  const end = line.length - 1
  const p = new Vector3(), radial = new Vector3(), normal = new Vector3(), up = new Vector3()
  // The hexagonal switch reaches sin(60°) of its radius across the weave.
  // Preserve that shoulder in the four-sided distance section.
  const breadth = sides === 4 && part.role === 'weaver' ? Math.sqrt(3) / 2 : 1
  const profile = Array.from({length: sides}, (_, j) => {
    const theta = tau * j / sides
    return {
      x: Math.cos(theta), y: Math.sin(theta) * breadth,
      radius: 1 + roughness * (.68 * Math.cos(3 * theta + phase) + .32 * Math.sin(5 * theta - phase)),
      tint: 1 + roughness * Math.sin(4 * theta + phase) * 2.2
    }
  })
  part.triangleStart = skin.t
  part.length = axes[end].length
  if (cuts && cuts !== skin) part.cutStart = cuts.t
  let previous = 0
  for (let i = 0; i <= end; i++) {
    const { tangent, across, length } = axes[i]
    up.crossVectors(tangent, across)
    const before = Math.max(i - 1, 0), after = Math.min(i + 1, end)
    const slope = (radii[after] - radii[before]) / (axes[after].length - axes[before].length)
    const ring = skin.v, hand = i === 0 ? -1 : 1
    const atCut = cuts && (i === 0 || i === end)
    const tone = 1 + roughness * .9 * Math.sin(phase + tau * length / axes[end].length)
    for (let j = 0; j <= sides; j++) {
      const q = profile[j % sides]
      radial.copy(across).multiplyScalar(q.x).addScaledVector(up, q.y)
      const r = radii[i] * q.radius
      p.copy(line[i]).addScaledVector(radial, r)
      normal.copy(radial).addScaledVector(tangent, -slope).normalize()
      skin.vertex(p, normal, color, tone * q.tint, length + phase,
        tau * radii[0] * j / sides + phase * .27, part.bounds)
    }
    if (i) for (let j = 0; j < sides; j++) {
      const b = ring + j, a = previous + j
      skin.tri(a, a + 1, b + 1)
      skin.tri(a, b + 1, b)
    }
    previous = ring
    if (atCut) {
      const center = cuts.v
      normal.copy(tangent).multiplyScalar(hand)
      cuts.vertex(line[i], normal, endColor, 1, 0, 0, part.bounds)
      for (let j = 0; j < sides; j++) {
        const q = profile[j], r = radii[i] * q.radius
        p.copy(line[i]).addScaledVector(across, q.x * r).addScaledVector(up, q.y * r)
        cuts.vertex(p, normal, endColor, .88, q.x * r, q.y * r, part.bounds)
      }
      for (let j = 0; j < sides; j++) {
        const a = center + 1 + j, b = center + 1 + (j + 1) % sides
        cuts.tri(center, i ? a : b, i ? b : a)
      }
    }
  }
  part.triangleCount = skin.t - part.triangleStart
  if (cuts && cuts !== skin) part.cutCount = cuts.t - part.cutStart
}

function emitLeaves({ leaves, skin, part }) {
  part.triangleStart = skin.t
  const uv = [[0,.5],[.4,0],[.44,.5],[.4,1],[1,.5]]
  const tone = [.62,.86,.98,.92,1.08]
  const n = new Vector3()
  for (const { points, color } of leaves) {
    const k = skin.v
    for (let i = 0; i < 5; i++) {
      skin.vertex(points[i], n, color, tone[i], uv[i][0], uv[i][1], part.bounds)
    }
    skin.tri(k, k + 1, k + 2)
    skin.tri(k + 1, k + 4, k + 2)
    skin.tri(k, k + 2, k + 3)
    skin.tri(k + 2, k + 4, k + 3)
  }
  part.triangleCount = skin.t - part.triangleStart
}

// The planners enqueue complete axes and joints. Only finish() allocates GPU
// buffers, once per material, and emits every part into its measured range.
export function assembly(kind, track, settings) {
  const parts = [], contacts = [], queue = [], batches = new Map()
  const low = settings.detail === 'low'
  function batch(name) {
    if (!batches.has(name)) batches.set(name, new Batch(name))
    return batches.get(name)
  }
  function rod(id, role, line, radius, options = {}) {
    const { color = 0x826042, endColor = 0xd9b47e, material = 'wood',
      roughness = .045, sides = 6, closed = false, data = {} } = options
    const k = Math.max(3, low ? Math.ceil(sides * .62) : sides)
    const radii = line.map((p, i) => typeof radius === 'function' ? radius(i / (line.length - 1), i) : radius)
    if (line.length < 2 || radii.some(r => !Number.isFinite(r) || r <= 0)) throw new Error('Invalid branch profile.')
    const skin = batch(material)
    const cuts = closed ? null : material === 'wood' ? batch('endgrain') : skin
    const part = { id, role, material, from: point(line[0]), to: point(line.at(-1)),
      startRadius: radii[0], endRadius: radii.at(-1), bounds: blankBounds(), ...data }
    const phase = ((parts.length * .618033989 + settings.seed * .017) % 1) * tau
    parts.push(part)
    skin.reserve(line.length * (k + 1), (line.length - 1) * k * 2)
    cuts?.reserve((k + 1) * 2, k * 2)
    queue.push({ line, radii, closed, part, sides: k, skin, cuts, roughness, phase,
      color: new Color(color), endColor: new Color(material === 'wood' ? endColor : color) })
    return part
  }
  function leaves(id, list, parent) {
    if (!list.length) return
    const skin = batch('foliage')
    const part = { id, role: 'leaves', material: 'foliage', bounds: blankBounds(), parent, count: list.length }
    parts.push(part)
    skin.reserve(list.length * 5, list.length * 4)
    queue.push({ part, skin, leaves: list })
  }
  function finish(extra = {}) {
    const group = new Group()
    group.name = kind
    for (const b of batches.values()) b.allocate()
    for (const spec of queue) {
      if (spec.leaves) emitLeaves(spec)
      else emitRod(spec)
    }
    for (const b of batches.values()) b.finish(group)
    const footings = parts.filter(p => p.seat).map(({ id, seat }) => ({
      id, position: { x: seat.x, y: seat.groundY, z: seat.z }, embed: seat.embedM
    }))
    return { group, plan: { kind, settings, anchors: track.anchors, closed: track.closed,
      runningM: track.length, parts, contacts, footings, ...extra } }
  }
  return { rod, leaves, contacts, finish, low }
}
