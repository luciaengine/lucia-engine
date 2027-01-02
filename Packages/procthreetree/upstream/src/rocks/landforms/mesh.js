import { BufferAttribute, BufferGeometry, Color } from 'three'
import { stoneSolid } from './shape.js'

const { abs, ceil, floor, min, max, hypot, sqrt } = Math
const clamp = (x) => (x < 0 ? 0 : x > 1 ? 1 : x)
// Triangles of the full model, before debris and ledges add some.
const budgets = { balanced: 42000, closeup: 130000 }

/** Metres of stone that one repeat of the texture covers. */
export const stoneTile = (p) => min(4, max(0.25, p.height / 2.6))

// Surface nets over the cells that the surface can reach.
function surface(solid, h) {
  const { distance, body, wide } = solid
  const nx = 2 * ceil(wide.x / h) + 4,
    ny = ceil(1.14 / h) + 4,
    nz = 2 * ceil(wide.z / h) + 4
  const ox = (-nx * h) / 2,
    oy = -2 * h,
    oz = (-nz * h) / 2
  const sx = nx + 1,
    sxy = sx * (ny + 1)
  const field = new Float32Array(sxy * (nz + 1)).fill(NaN)
  const value = (i, j, k) => {
    const id = i + j * sx + k * sxy
    let d = field[id]
    if (d !== d) field[id] = d = distance(ox + i * h, oy + j * h, oz + k * h)
    return d
  }
  const B = 6,
    margin = (B * h * sqrt(3)) / 2 + solid.stray
  const cells = new Map(),
    points = []
  const d = new Float64Array(8)
  for (let bk = 0; bk < nz; bk += B)
    for (let bj = 0; bj < ny; bj += B)
      for (let bi = 0; bi < nx; bi += B) {
        const cy = oy + (bj + B / 2) * h
        // Debris lies outside the body, so the lowest blocks are always looked at.
        if (
          abs(body(ox + (bi + B / 2) * h, max(0, cy), oz + (bk + B / 2) * h)) > margin &&
          cy > solid.reach + B * h &&
          abs(cy) > B * h
        )
          continue
        for (let k = bk; k < min(nz, bk + B); k++)
          for (let j = bj; j < min(ny, bj + B); j++)
            for (let i = bi; i < min(nx, bi + B); i++) {
              let mask = 0
              for (let c = 0; c < 8; c++) {
                d[c] = value(i + (c & 1), j + ((c >> 1) & 1), k + (c >> 2))
                if (d[c] < 0) mask |= 1 << c
              }
              if (!mask || mask === 255) continue
              let x = 0,
                y = 0,
                z = 0,
                n = 0
              for (let c = 0; c < 8; c++)
                for (let axis = 1; axis < 8; axis <<= 1) {
                  const e = c | axis
                  if (c & axis || d[c] < 0 === d[e] < 0) continue
                  const t = d[c] / (d[c] - d[e])
                  x += (c & 1) + (axis === 1 ? t : 0)
                  y += ((c >> 1) & 1) + (axis === 2 ? t : 0)
                  z += (c >> 2) + (axis === 4 ? t : 0)
                  n++
                }
              cells.set(i + j * sx + k * sxy, points.length / 3)
              points.push(ox + (i + x / n) * h, oy + (j + y / n) * h, oz + (k + z / n) * h)
            }
      }
  const quads = []
  for (const key of cells.keys()) {
    const k = floor(key / sxy),
      j = floor((key % sxy) / sx),
      i = (key % sxy) % sx
    const inside = value(i, j, k) < 0
    // Each grid edge that crosses the surface joins the four cells around it.
    for (const [a, b, c, one, two] of [
      [1, 0, 0, sx, sxy],
      [0, 1, 0, sxy, 1],
      [0, 0, 1, 1, sx],
    ]) {
      if (value(i + a, j + b, k + c) < 0 === inside) continue
      const p = [key, key - one, key - one - two, key - two].map((q) => cells.get(q))
      if (p.includes(undefined)) continue
      quads.push(...(inside ? p : p.reverse()))
    }
  }
  return { points, quads: attached(points, quads) }
}

// Deep cracks can cut a crumb loose in the air. Keep the formation and what lies on the ground.
function attached(points, quads) {
  const parent = Int32Array.from({ length: points.length / 3 }, (_, i) => i)
  const root = (i) => {
    while (parent[i] !== i) i = parent[i] = parent[parent[i]]
    return i
  }
  for (let q = 0; q < quads.length; q += 4)
    for (let k = 1; k < 4; k++) parent[root(quads[q + k])] = root(quads[q])
  const size = new Map(),
    low = new Map()
  for (let i = 0; i < parent.length; i++) {
    const r = root(i)
    size.set(r, (size.get(r) ?? 0) + 1)
    low.set(r, min(low.get(r) ?? 9, points[i * 3 + 1]))
  }
  const most = max(...size.values())
  const keep = (i) => {
    const r = root(i)
    return size.get(r) === most || (low.get(r) < 0.012 && size.get(r) > 30)
  }
  const out = []
  for (let q = 0; q < quads.length; q += 4) if (keep(quads[q])) out.push(...quads.slice(q, q + 4))
  return out
}

/** The mesh of a formation at a share of its full number of triangles. */
export function landformGeometry(p, factor = 1) {
  const solid = stoneSolid(p)
  const area = 1.25 * (2 * p.width + 2 * p.depth) + 1.6 * p.width * p.depth + 0.5
  const h = sqrt((2.5 * area) / (budgets[p.detail] ?? budgets.balanced) / factor)
  const { points, quads } = surface(solid, h)
  const count = points.length / 3
  const normals = new Float32Array(count * 3),
    tints = new Float32Array(count * 3)
  const { distance, out, noise } = solid
  const e = h * 0.55
  const pale = new Color(p.mineral),
    base = new Color(p.matrix)
  const lift = [pale.r / max(0.02, base.r), pale.g / max(0.02, base.g), pale.b / max(0.02, base.b)].map(
    (v) => min(1.7, max(0.55, v)),
  )
  for (let i = 0; i < count; i++) {
    const x = points[i * 3],
      y = points[i * 3 + 1],
      z = points[i * 3 + 2]
    let a = distance(x + e, y, z) - distance(x - e, y, z),
      b = distance(x, y + e, z) - distance(x, y - e, z),
      c = distance(x, y, z + e) - distance(x, y, z - e)
    const n = hypot(a, b, c) || 1
    a /= n
    b /= n
    c /= n
    normals.set([a, b, c], i * 3)
    // Open sky a little way out from the surface. Cracks and hollows stay dark.
    let open = 0
    for (const r of [0.018, 0.05, 0.11]) open += clamp(distance(x + a * r, y + b * r, z + c * r) / r) / 3
    distance(x, y, z)
    const { tone, crack } = out
    const streak = noise(x * 9, y * 0.8, z * 9) * 0.07 * clamp(1 - abs(b) * 1.5)
    const light = (0.5 + 0.5 * open) * (1 - 0.3 * crack) * (1 + 0.1 * b + streak)
    const warm = clamp(0.3 + tone)
    const moss = p.lichen * clamp(b * 2.2 - 0.7 + 1.1 * noise(x * 5, y * 5, z * 5)) * 0.5
    for (let k = 0; k < 3; k++) {
      const shade = light * (1 + 0.16 * tone) * (1 + (lift[k] - 1) * 0.22 * warm)
      tints[i * 3 + k] =
        shade * (1 - moss) +
        moss * min(1.5, [0.2, 0.25, 0.09][k] / max(0.03, [base.r, base.g, base.b][k])) * light
    }
  }
  // Each side of the stone takes the texture from the direction that it mostly faces.
  const position = [],
    normal = [],
    color = [],
    uv = [],
    index = [],
    made = new Map()
  // Ledges and broken tops change the height a little.
  let top = 0
  for (const i of quads) top = max(top, points[i * 3 + 1])
  const metres = p.height / top,
    scale = metres / stoneTile(p)
  const corner = (i, axis, sign) => {
    const key = i * 6 + axis * 2 + (sign > 0 ? 1 : 0)
    if (made.has(key)) return made.get(key)
    const [x, y, z] = [points[i * 3], points[i * 3 + 1], points[i * 3 + 2]]
    const id = position.length / 3
    position.push(x * metres, y * metres, z * metres)
    normal.push(normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2])
    color.push(tints[i * 3], tints[i * 3 + 1], tints[i * 3 + 2])
    uv.push(
      ...(axis === 0
        ? [-sign * z * scale + 0.37, y * scale]
        : axis === 1
          ? [x * scale, -sign * z * scale + 0.53]
          : [sign * x * scale, y * scale]),
    )
    made.set(key, id)
    return id
  }
  const at = (i, k) => points[i * 3 + k]
  for (let q = 0; q < quads.length; q += 4) {
    const v = quads.slice(q, q + 4)
    const sum = [0, 0, 0]
    for (const i of v) for (let k = 0; k < 3; k++) sum[k] += normals[i * 3 + k]
    // Bedding belongs on the sides, so a slope counts as a side for longer.
    const size = [abs(sum[0]), abs(sum[1]) * 0.82, abs(sum[2])]
    const axis = size.indexOf(max(...size))
    const [a, b, c, d] = v.map((i) => corner(i, axis, sum[axis] < 0 ? -1 : 1))
    // Cut along the shorter diagonal.
    const span = (i, j) => hypot(at(i, 0) - at(j, 0), at(i, 1) - at(j, 1), at(i, 2) - at(j, 2))
    if (span(v[0], v[2]) <= span(v[1], v[3])) index.push(a, b, c, a, c, d)
    else index.push(a, b, d, b, c, d)
  }
  const g = new BufferGeometry()
  const set = (name, list, n) => g.setAttribute(name, new BufferAttribute(new Float32Array(list), n))
  set('position', position, 3)
  set('color', color, 3)
  set('uv', uv, 2)
  set('normal', normal, 3)
  g.setIndex(
    new BufferAttribute(new (position.length / 3 > 65535 ? Uint32Array : Uint16Array)(index), 1),
  )
  return g
}
