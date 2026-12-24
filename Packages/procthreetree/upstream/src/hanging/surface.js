// Ray and closest-point queries on a soup of world-space triangles. Hanging plants
// use it to paint on imported models, to lie on walls and to fall over ledges.
const leafSize = 6

export function createSurface(positions) {
  const count = Math.floor(positions.length / 9)
  const order = new Uint32Array(count),
    centre = new Float32Array(count * 3)
  for (let i = 0; i < count; i++) {
    order[i] = i
    for (let k = 0; k < 3; k++)
      centre[3 * i + k] = (positions[9 * i + k] + positions[9 * i + 3 + k] + positions[9 * i + 6 + k]) / 3
  }
  // Each node stores its box and either a leaf range or the index of its second child.
  let boxes = new Float32Array(Math.max(1, count) * 6),
    links = new Int32Array(Math.max(1, count) * 2),
    used = 0
  function build(first, end) {
    if (used * 2 >= links.length) {
      boxes = Float32Array.from({ length: boxes.length * 2 }, (_, i) => boxes[i] ?? 0)
      links = Int32Array.from({ length: links.length * 2 }, (_, i) => links[i] ?? 0)
    }
    const node = used++,
      lo = [Infinity, Infinity, Infinity],
      hi = [-Infinity, -Infinity, -Infinity],
      from = [Infinity, Infinity, Infinity],
      to = [-Infinity, -Infinity, -Infinity]
    for (let i = first; i < end; i++) {
      const t = order[i]
      for (let k = 0; k < 9; k++) {
        const v = positions[9 * t + k]
        if (v < lo[k % 3]) lo[k % 3] = v
        if (v > hi[k % 3]) hi[k % 3] = v
      }
      for (let k = 0; k < 3; k++) {
        const v = centre[3 * t + k]
        if (v < from[k]) from[k] = v
        if (v > to[k]) to[k] = v
      }
    }
    boxes.set(lo, node * 6)
    boxes.set(hi, node * 6 + 3)
    if (end - first <= leafSize) {
      links[2 * node] = first
      links[2 * node + 1] = -(end - first)
      return node
    }
    let axis = 0
    for (let k = 1; k < 3; k++) if (to[k] - from[k] > to[axis] - from[axis]) axis = k
    const plane = (from[axis] + to[axis]) / 2
    let mid = first
    for (let i = first; i < end; i++) {
      if (centre[3 * order[i] + axis] >= plane) continue
      const swap = order[i]
      order[i] = order[mid]
      order[mid++] = swap
    }
    if (mid === first || mid === end) mid = (first + end) >> 1
    build(first, mid)
    links[2 * node + 1] = build(mid, end)
    return node
  }
  if (count) build(0, count)

  const stack = new Int32Array(256)
  function normalOf(t, out) {
    const o = 9 * t
    const ax = positions[o + 3] - positions[o],
      ay = positions[o + 4] - positions[o + 1],
      az = positions[o + 5] - positions[o + 2]
    const bx = positions[o + 6] - positions[o],
      by = positions[o + 7] - positions[o + 1],
      bz = positions[o + 8] - positions[o + 2]
    const x = ay * bz - az * by,
      y = az * bx - ax * bz,
      z = ax * by - ay * bx,
      l = Math.hypot(x, y, z) || 1
    out.nx = x / l
    out.ny = y / l
    out.nz = z / l
  }

  // Double sided. The normal always faces the start of the ray.
  function raycast(x, y, z, dx, dy, dz, far = Infinity) {
    if (!count) return null
    const ix = 1 / dx,
      iy = 1 / dy,
      iz = 1 / dz
    let best = far,
      hit = -1,
      top = 0
    stack[top++] = 0
    while (top) {
      const node = stack[--top],
        b = node * 6
      const x0 = (boxes[b] - x) * ix,
        x1 = (boxes[b + 3] - x) * ix
      const y0 = (boxes[b + 1] - y) * iy,
        y1 = (boxes[b + 4] - y) * iy
      const z0 = (boxes[b + 2] - z) * iz,
        z1 = (boxes[b + 5] - z) * iz
      // Math.min ignores the axis when a ray runs exactly along a box face.
      const near = Math.max(0, Math.min(x0, x1) || 0, Math.min(y0, y1) || 0, Math.min(z0, z1) || 0)
      const end = Math.min(best, over(x0, x1), over(y0, y1), over(z0, z1))
      if (near > end + 1e-7) continue
      const size = links[2 * node + 1]
      if (size > 0) {
        stack[top++] = size
        stack[top++] = node + 1
        continue
      }
      const first = links[2 * node]
      for (let i = first; i < first - size; i++) {
        const t = order[i],
          o = 9 * t
        const ax = positions[o],
          ay = positions[o + 1],
          az = positions[o + 2]
        const ux = positions[o + 3] - ax,
          uy = positions[o + 4] - ay,
          uz = positions[o + 5] - az
        const vx = positions[o + 6] - ax,
          vy = positions[o + 7] - ay,
          vz = positions[o + 8] - az
        const px = dy * vz - dz * vy,
          py = dz * vx - dx * vz,
          pz = dx * vy - dy * vx
        const det = ux * px + uy * py + uz * pz
        if (Math.abs(det) < 1e-14) continue
        const inv = 1 / det,
          sx = x - ax,
          sy = y - ay,
          sz = z - az
        const u = (sx * px + sy * py + sz * pz) * inv
        if (u < -1e-6 || u > 1 + 1e-6) continue
        const qx = sy * uz - sz * uy,
          qy = sz * ux - sx * uz,
          qz = sx * uy - sy * ux
        const v = (dx * qx + dy * qy + dz * qz) * inv
        if (v < -1e-6 || u + v > 1 + 1e-6) continue
        const d = (vx * qx + vy * qy + vz * qz) * inv
        if (d > 1e-6 && d < best) {
          best = d
          hit = t
        }
      }
    }
    if (hit < 0) return null
    const out = { distance: best, x: x + dx * best, y: y + dy * best, z: z + dz * best }
    normalOf(hit, out)
    if (out.nx * dx + out.ny * dy + out.nz * dz > 0) {
      out.nx *= -1
      out.ny *= -1
      out.nz *= -1
    }
    return out
  }

  // The closest point within reach. The normal faces the query point.
  function nearest(x, y, z, reach) {
    if (!count) return null
    let best = reach * reach,
      hit = -1,
      hx = 0,
      hy = 0,
      hz = 0,
      top = 0
    stack[top++] = 0
    while (top) {
      const node = stack[--top],
        b = node * 6
      const ex = Math.max(boxes[b] - x, 0, x - boxes[b + 3]),
        ey = Math.max(boxes[b + 1] - y, 0, y - boxes[b + 4]),
        ez = Math.max(boxes[b + 2] - z, 0, z - boxes[b + 5])
      if (ex * ex + ey * ey + ez * ez >= best) continue
      const size = links[2 * node + 1]
      if (size > 0) {
        stack[top++] = size
        stack[top++] = node + 1
        continue
      }
      const first = links[2 * node]
      for (let i = first; i < first - size; i++) {
        closest(positions, 9 * order[i], x, y, z)
        const d = (cx - x) ** 2 + (cy - y) ** 2 + (cz - z) ** 2
        if (d >= best) continue
        best = d
        hit = order[i]
        hx = cx
        hy = cy
        hz = cz
      }
    }
    if (hit < 0) return null
    const out = { distance: Math.sqrt(best), x: hx, y: hy, z: hz }
    normalOf(hit, out)
    if ((x - hx) * out.nx + (y - hy) * out.ny + (z - hz) * out.nz < 0) {
      out.nx *= -1
      out.ny *= -1
      out.nz *= -1
    }
    return out
  }
  return { count, raycast, nearest }
}

const over = (a, b) => {
  const v = Math.max(a, b)
  return Number.isNaN(v) ? Infinity : v
}

let cx = 0,
  cy = 0,
  cz = 0
// Closest point on a triangle, after Ericson, Real-Time Collision Detection.
function closest(p, o, x, y, z) {
  const ax = p[o],
    ay = p[o + 1],
    az = p[o + 2]
  const ux = p[o + 3] - ax,
    uy = p[o + 4] - ay,
    uz = p[o + 5] - az
  const vx = p[o + 6] - ax,
    vy = p[o + 7] - ay,
    vz = p[o + 8] - az
  const at = (s, t) => {
    cx = ax + ux * s + vx * t
    cy = ay + uy * s + vy * t
    cz = az + uz * s + vz * t
  }
  const d1 = ux * (x - ax) + uy * (y - ay) + uz * (z - az),
    d2 = vx * (x - ax) + vy * (y - ay) + vz * (z - az)
  if (d1 <= 0 && d2 <= 0) return at(0, 0)
  const uu = ux * ux + uy * uy + uz * uz,
    uv = ux * vx + uy * vy + uz * vz,
    vv = vx * vx + vy * vy + vz * vz
  const d3 = d1 - uu,
    d4 = d2 - uv
  if (d3 >= 0 && d4 <= d3) return at(1, 0)
  const vc = d1 * d4 - d3 * d2
  if (vc <= 0 && d1 >= 0 && d3 <= 0) return at(d1 / (d1 - d3 || 1), 0)
  const d5 = d1 - uv,
    d6 = d2 - vv
  if (d6 >= 0 && d5 <= d6) return at(0, 1)
  const vb = d5 * d2 - d1 * d6
  if (vb <= 0 && d2 >= 0 && d6 <= 0) return at(0, d2 / (d2 - d6 || 1))
  const va = d3 * d6 - d5 * d4
  if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) {
    const t = (d4 - d3) / (d4 - d3 + (d5 - d6) || 1)
    return at(1 - t, t)
  }
  const sum = va + vb + vc
  if (!sum) return at(0, 0)
  at(vb / sum, vc / sum)
}
