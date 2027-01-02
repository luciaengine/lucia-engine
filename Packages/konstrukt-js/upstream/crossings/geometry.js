import {
  BufferAttribute, BufferGeometry, Color, Group, Mesh, MeshStandardMaterial, Vector3
} from 'three'
import { outletSection } from '../outlet.js'

export const vec = (x, y, z) => new Vector3(x, y, z)
export const xyz = ({ x, y, z }) => ({ x, y, z })
export const up = vec(0, 1, 0)
export const tau = Math.PI * 2
export const along = (a, b) => new Vector3().subVectors(b, a).normalize()
export const lerp = (a, b, t) => a.clone().lerp(b, t)
export function random(key) {
  key = Math.imul(key ^ key >>> 16, 0x7feb352d)
  key = Math.imul(key ^ key >>> 15, 0x846ca68b)
  return ((key ^ key >>> 16) >>> 0) / 4294967296
}

// Batch offsets keep narrow rope sections representable in Float32 far from
// the origin. Plans, bounds and connection points remain in world metres.
class Batch {
  constructor(name, offset) {
    this.name = name
    this.offset = offset
    this.positions = []
    this.normals = []
    this.colors = []
    this.uvs = []
    this.indices = []
    this.tint = new Color()
  }

  vertex(p, n, u, v, tone = 1) {
    const { r, g, b } = this.tint
    const index = this.positions.length / 3
    this.positions.push(p.x - this.offset.x, p.y - this.offset.y, p.z - this.offset.z)
    this.normals.push(n.x, n.y, n.z)
    this.colors.push(r * tone, g * tone, b * tone)
    this.uvs.push(u, v)
    this.box.min.min(p)
    this.box.max.max(p)
    return index
  }

  quad(a, b, c, d) {
    this.indices.push(a, b, c, a, c, d)
  }

  // The cut has its own normals and planar UVs, independent of the side.
  cap(ring, center, axis, reverse, tone = 1) {
    const n = reverse ? axis.clone().negate() : axis
    const u = along(center, ring[0]).projectOnPlane(n).normalize()
    const v = n.clone().cross(u)
    const first = this.vertex(center, n, 0, 0, tone)
    for (const p of ring) {
      const q = p.clone().sub(center)
      this.vertex(p, n, q.dot(u), q.dot(v), tone)
    }
    for (let i = 0; i < ring.length; i++) {
      const a = first + 1 + i, b = first + 1 + (i + 1) % ring.length
      if (reverse) this.indices.push(first, b, a)
      else this.indices.push(first, a, b)
    }
  }

  finish() {
    const geometry = new BufferGeometry()
    const attributes = [['position', this.positions, 3], ['normal', this.normals, 3],
      ['color', this.colors, 3], ['uv', this.uvs, 2]]
    for (const [key, values, width] of attributes) {
      geometry.setAttribute(key, new BufferAttribute(new Float32Array(values), width))
    }
    geometry.setIndex(this.indices)
    geometry.computeBoundingBox()
    geometry.computeBoundingSphere()
    const material = new MeshStandardMaterial({
      name: this.name, vertexColors: true, roughness: this.name === 'metal' ? .53 : .88,
      metalness: this.name === 'metal' ? .42 : 0
    })
    const mesh = new Mesh(geometry, material)
    mesh.position.copy(this.offset)
    mesh.name = this.name
    mesh.castShadow = mesh.receiveShadow = true
    return mesh
  }
}

// Register dimensioned axes and sections first, emit each member into one
// material batch afterwards. The part's triangle range is local to that batch.
export class Assembly {
  constructor(plan) {
    this.plan = plan
    this.full = plan.detail === 'full'
    this.queue = []
    this.counts = new Map()
  }

  add(role, material, color, data, emit) {
    // Dropping decorative members for a low-detail build keeps the same
    // footing, hanger and attachment IDs for consumers that reference them.
    const index = this.counts.get(role) ?? 0
    this.counts.set(role, index + 1)
    const id = role + '-' + index
    const part = { id, role, material, ...data }
    this.plan.parts.push(part)
    this.queue.push({ part, color, emit })
    return part
  }

  compile() {
    const plan = this.plan
    const origin = plan.anchors[0]
    const first = plan.parts[0]
    const offset = vec(origin.x, first.from?.y ?? first.center?.y ?? 0, origin.z).round()
    if (offset.lengthSq() < 256 ** 2) offset.set(0, 0, 0)
    const batches = new Map()
    for (const { part, color, emit } of this.queue) {
      if (!batches.has(part.material)) batches.set(part.material, new Batch(part.material, offset))
      const batch = batches.get(part.material)
      batch.tint.set(color)
      const min = vec(Infinity, Infinity, Infinity), max = vec(-Infinity, -Infinity, -Infinity)
      batch.box = { min, max }
      part.triangleStart = batch.indices.length / 3
      emit(batch)
      part.triangleCount = batch.indices.length / 3 - part.triangleStart
      part.bounds = { min: xyz(min), max: xyz(max) }
    }
    const group = new Group()
    group.name = plan.kind
    for (const batch of batches.values()) group.add(batch.finish())
    return { group, plan }
  }
}

function polygon(width, height, bevel) {
  const x = width / 2, y = height / 2, r = Math.min(bevel, x * .45, y * .45)
  return r > 0 ? [
    [-x + r, -y], [-x, -y + r], [-x, y - r], [-x + r, y],
    [x - r, y], [x, y - r], [x, -y + r], [x - r, -y]
  ] : [[-x, -y], [-x, y], [x, y], [x, -y]]
}

// Each ring is a real timber section with its own mitre plane. Adjacent spans
// share the ring, never a row of overlapping boxes. U follows the timber axis.
export function member(model, role, material, color, sections, width, height, options = {}) {
  const { bevel = .006, info = {}, grainAcross = false } = options
  const from = sections[0].center, to = sections.at(-1).center
  const shape = polygon(width, height, model.full ? bevel : 0)
  const rings = sections.map(({ center, across, vertical = up }) =>
    shape.map(([x, y]) => center.clone().addScaledVector(across, x).addScaledVector(vertical, y)))
  const starts = [0]
  for (let i = 1; i < sections.length; i++) {
    starts.push(starts[i - 1] + sections[i].center.distanceTo(sections[i - 1].center))
  }
  const axes = sections.map(({ across, vertical = up }) => vertical.clone().cross(across).normalize())
  const data = { from: xyz(from), to: xyz(to), width, height, length: starts.at(-1), ...info }
  return model.add(role, material, color, data, batch => {
    const tone = .90 + random(model.plan.seed ^ Math.round((from.x + from.z * 13 + from.y * 59) * 241)) * .16
    const phase = random(Math.round(from.x * 17 + from.y * 731 + from.z * 37)) * 3
    batch.cap(rings[0], from, axes[0], true, tone * .83)
    batch.cap(rings.at(-1), to, axes.at(-1), false, tone * .83)
    for (let i = 0; i < shape.length; i++) {
      const j = (i + 1) % shape.length
      const sideLength = Math.hypot(shape[j][0] - shape[i][0], shape[j][1] - shape[i][1])
      let left, right
      for (let k = 0; k < rings.length; k++) {
        const a = rings[k][i], b = rings[k][j]
        const prev = rings[Math.max(k - 1, 0)], next = rings[Math.min(k + 1, rings.length - 1)]
        const axis = along(prev[i], next[i])
        const n = along(a, b).cross(axis).normalize()
        if (n.lengthSq() < .99 || axis.dot(axes[k]) < .02) {
          throw new RangeError('This member folds on the inside of the turn. Use a broader bend.')
        }
        const u = starts[k] + phase, v = sideLength
        const currentLeft = batch.vertex(a, n, grainAcross ? 0 : u, grainAcross ? u : 0, tone)
        const currentRight = batch.vertex(b, n, grainAcross ? v : u, grainAcross ? u : v, tone)
        if (k) batch.quad(left, right, currentRight, currentLeft)
        left = currentLeft
        right = currentRight
      }
    }
  })
}

export function beam(model, role, material, color, a, b, width, height, options = {}) {
  const axis = along(a, b)
  const across = options.across?.clone().projectOnPlane(axis) ?? vec(-axis.z, 0, axis.x)
  if (across.lengthSq() < 1e-8) across.set(0, 0, 1).projectOnPlane(axis)
  across.normalize()
  const vertical = across.clone().cross(axis).normalize()
  return member(model, role, material, color,
    [a, b].map(center => ({ center, across, vertical })), width, height, options)
}

// Parallel transport prevents a tube from spinning as it passes through a
// vertical tangent. Wrapped rope, a straight hanger and a curved cable share
// one section compiler. A shallow helical relief colours the three lays.
export function strand(model, role, color, path, diameter, options = {}) {
  const { material = 'rope', info = {} } = options
  const from = path[0], to = path.at(-1)
  let length = 0
  for (let i = 1; i < path.length; i++) length += path[i].distanceTo(path[i - 1])
  return model.add(role, material, color, { from: xyz(from), to: xyz(to), diameter, length, ...info }, batch =>
    layStrand(batch, path, diameter, options, model.full))
}

// A changing line can write the same vertex stream to an owned section
// of a motion rig. Its index buffer and the original batches stay fixed.
export function layStrand(batch, path, diameter, options, full) {
  const { info = {}, sides = full ? 9 : 5, stripe = true, startSocket, endSocket, heightScale = 1 } = options
  // A rotating frame can supply its own first radial direction. The
  // following sections transport it instead of re-seeding from world up.
  let u = options.radial?.clone(), last, distance = 0
  const radial = vec(0, 0, 0), vertex = vec(0, 0, 0)
  for (let i = 0; i < path.length; i++) {
    const center = path[i]
    // Span and wrap use exactly the same section at a tie. Avoid extra
    // internal caps and the visible wedge between two different tangents.
    const joint = i === 0 ? startSocket : i === path.length - 1 ? endSocket : null
    const axis = joint ?? along(path[Math.max(0, i - 1)], path[Math.min(path.length - 1, i + 1)])
    if (i) distance += center.distanceTo(path[i - 1])
    // Transport around a non-planar loop accumulates a small roll. Close
    // the final socket with the first section's exact radial orientation.
    if (i === path.length - 1 && options.closed && options.radial && endSocket && startSocket?.equals(endSocket) &&
        center.distanceToSquared(path[0]) < 1e-14) u.copy(options.radial)
    if (!u || heightScale !== 1 || (!options.closed && (joint || (startSocket && endSocket)))) u = Math.abs(axis.y) < .95 ? up.clone() : vec(1, 0, 0)
    u.projectOnPlane(axis).normalize()
    if (u.lengthSq() < .9) throw new RangeError('A cable reverses too sharply at a joint.')
    const v = axis.clone().cross(u)
    const ring = [], cap = []
    const width = diameter * (options.taper?.(i / (path.length - 1)) ?? 1)
    for (let k = 0; k <= sides; k++) {
      const angle = k % sides * tau / sides
      const x = Math.cos(angle), y = Math.sin(angle)
      radial.copy(u).multiplyScalar(x * heightScale).addScaledVector(v, y)
      const lay = stripe && full && !joint ? Math.cos(3 * angle - distance * tau / (diameter * 4)) : 0
      vertex.copy(center).addScaledVector(radial, width * (.5 + .018 * lay))
      if (heightScale !== 1) radial.copy(u).multiplyScalar(x / heightScale).addScaledVector(v, y).normalize()
      if (k < sides && !joint && (!i || i === path.length - 1)) cap.push(vertex.clone())
      ring.push(batch.vertex(vertex, radial, distance, k * Math.PI * diameter / sides, .94 + .10 * lay))
    }
    if (last) for (let k = 0; k < sides; k++) batch.quad(last[k], last[k + 1], ring[k + 1], ring[k])
    if (cap.length && i && info.boreDiameter) {
      const {lip, back, depth} = outletSection(cap, center, axis, diameter / 2,
        info.boreDiameter, center.distanceTo(path[i - 1]))
      for (let k = 0; k < sides; k++) {
        const j = (k + 1) % sides, step = cap[k].distanceTo(cap[j])
        const first = batch.vertex(cap[k], axis, 0, 0, .88)
        batch.vertex(cap[j], axis, step, 0, .88)
        batch.vertex(lip[j], axis, step, (diameter - info.boreDiameter) / 2, .88)
        batch.vertex(lip[k], axis, 0, (diameter - info.boreDiameter) / 2, .88)
        batch.quad(first, first + 1, first + 2, first + 3)
        const a = along(lip[k], center), b = along(lip[j], center)
        const inner = batch.vertex(lip[k], a, 0, 0, .14)
        batch.vertex(lip[j], b, step, 0, .14)
        batch.vertex(back[j], b, step, depth, .14)
        batch.vertex(back[k], a, 0, depth, .14)
        batch.quad(inner, inner + 1, inner + 2, inner + 3)
      }
      batch.cap(back, center.clone().addScaledVector(axis, -depth), axis, false, .017)
    } else if (cap.length) batch.cap(cap, center, axis, !i, .88)
    last = ring
  }
}
