import { clockwise, offset } from '../castle/stonework.js'
import { blocks } from '../crossings/masonry.js'
import { random, up, xyz } from '../crossings/geometry.js'
import { noise3 } from '../ruin/index.js'
import { box, frame, place } from '../workshop/mill-parts.js'
import { face } from './parts.js'

const stone = [0x989487, 0x978e7b, 0x88877b, 0xad9f89, 0x918d7e, 0xa39a8b, 0x848071, 0xb0a58d]
export const trim = 0xb4a38c, ring = 0xc3b49b
export const elevation = f => frame(f.at(0, 0), f.u, up, f.v)
export const planView = f => frame(f.at(0, 0), f.u, f.v.clone().negate(), up)
export const slab = (x, X, z, Z) => box(x, X, -Z, -z)

// A solid block keeps a full bearing between the two recessed arrises.
// The same cutter handles voussoirs, horizontal courses and raking flanks.
export function ashlar(m, role, plane, shape, from, to, info = {}, color, relief = .045) {
  const polygon = clockwise(shape)
  const n = polygon.length, seed = m.plan.seed ^ Math.imul(m.plan.parts.length + 37, 1277)
  const stoneColor = color ?? stone[Math.floor(random(seed) * stone.length)]
  const at = plane.project ?? ((p, d) => place(plane, ...p, d))
  const center = polygon.reduce((a, p) => [a[0] + p[0] / n, a[1] + p[1] / n], [0, 0])
  const thickness = to - from
  const length = Math.min(...polygon.map(([x, y], i) => {
    const [X, Y] = polygon[(i + 1) % n]
    return Math.hypot(X - x, Y - y)
  }))
  const cut = m.full ? Math.min(relief, length * .09, thickness * .15) : 0
  const tone = .86 + .24 * random(seed + 47)
  const mid = at(center, (from + to) / 2)
  return m.add(role, 'stone', stoneColor, { center: xyz(mid), ...info }, batch => {
    const outer = d => polygon.map(p => at(p, d))
    const base = outer(from + cut), top = outer(to - cut)
    for (const [sign, edge, d] of [[-1, base, from], [1, top, to]]) {
      const normal = plane.n.clone().multiplyScalar(sign)
      if (!cut) {
        face(batch, edge, normal, tone)
        continue
      }
      const inset = offset(polygon, -cut)
      const inner = [], corners = []
      const ruin = /broken|fallen|fracture|masonry-chip/.test(role)
      for (let i = 0; i < n; i++) {
        const [x, y] = inset[i], [X, Y] = polygon[i]
        const loss = .57 + .83 * noise3(x * 2.92, y * 1.83, seed % 253 + sign)
        const p = [X + (x - X) * loss, Y + (y - Y) * loss]
        const size = cut * (ruin ? 3.8 : 1.75) * random(seed + i * 31 + sign)
        const ends = [-1, 1].map(side => {
          const [a, b] = inset[(i + n + side) % n]
          const t = Math.min(.28, size / Math.max(.001, Math.hypot(a - x, b - y)))
          return at([p[0] + (a - x) * t, p[1] + (b - y) * t], d)
        })
        if (size < .019) ends[0] = ends[1] = at(p, d)
        corners.push(ends)
        if (ends[0] !== ends[1]) inner.push(ends[0])
        inner.push(ends[1])
      }
      if (sign < 0 || !plane.dress?.(batch, inner, normal, tone)) face(batch, inner, normal, tone)
      for (let i = 0; i < n; i++) {
        const j = (i + 1) % n, [a, b] = corners[i]
        const stain = tone * (.6 + random(seed + i) * .27)
        // The back corner of a mitred quay block can move farther sideways
        // than the chamfer is deep. Orient the bevel along that cut instead
        // of the normal of the straight wall.
        const out = plane.project ? at(polygon[i], d).sub(edge[i]) : normal
        if (a !== b) face(batch, [edge[i], a, b], out, stain * .83)
        face(batch, [edge[i], edge[j], corners[j][0], b], out, stain)
      }
    }
    // Each transverse joint retreats on a shared inset ring. Moving
    // adjacent faces independently would push the corners of a wedge
    // out through the bed joint and into the next course.
    const tuck = cut && thickness > 1.94 ? offset(polygon, -Math.min(.023, length * .048)) : null
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n
      const outward = base[j].clone().sub(base[i]).cross(plane.n)
      const joints = cut ? Math.round((thickness - cut * 2) / 1.32) : 1
      if (joints <= 1) {
        face(batch, [base[i], base[j], top[j], top[i]], outward, tone * .89)
        continue
      }
      const retreat = (k, t) => at(tuck[k], from + cut + t * (thickness - cut * 2))
      const section = (k, t) => base[k].clone().lerp(top[k], t)
      let a = base[i], b = base[j]
      for (let k = 1; k <= joints; k++) {
        const t = k / joints, h = k === joints ? 0 : .021 / thickness
        const c = section(i, t - h), d = section(j, t - h)
        face(batch, [a, b, d, c], outward, tone * (.74 + random(seed + k) * .24))
        if (h) {
          const l = retreat(i, t), r = retreat(j, t)
          a = section(i, t + h)
          b = section(j, t + h)
          face(batch, [c, d, r, l], outward, tone * .55)
          face(batch, [l, r, b, a], outward, tone * .65)
        }
      }
    }
  })
}

// Alternate full and half headers without moving a common end plane.
export function courses(m, f, role, a, b, z, Z, bottom, top, row, fields = {}, pitch = 1.24, color) {
  const divisions = m.full || role === 'foundation' ? Math.max(1, Math.round((b - a) / pitch)) : 1
  const plane = elevation(f), parts = []
  for (const [i, j] of blocks(2 * divisions, divisions, m.full && divisions > 1 && row % 2)) {
    const x = t => a + (b - a) * t / (2 * divisions)
    const shape = box(x(i), x(j), bottom, top)
    parts.push(ashlar(m, role, plane, shape, z, Z, { course: row, ...fields }, color))
  }
  return parts
}
