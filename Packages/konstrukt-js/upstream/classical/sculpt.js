// Carved forms: volumes that melt into each other or are cut out, turned into one clean surface.
// Distances are signed, negative inside. `fold` maps mirrored parts of space onto one that is modelled.
import { Euler, Matrix4 } from 'three'

const B = 6                                          // grid nodes per block; blocks far from the surface are skipped

export class Clay {
  constructor({ fold } = {}) { this.fold = fold; this.ops = [] }

  // `k` is the width of the blend, `cut` removes instead of adding. centre and reach bound the volume.
  solid(d, centre, reach, { k = 0.05, cut = false } = {}) { this.ops.push({ d, c: centre, R: reach, k, cut }); return this }

  // ellipsoid with half axes r, turned by Euler angles
  ball([cx, cy, cz], r, { turn, ...rest } = {}) {
    const [a, b, c] = typeof r === 'number' ? [r, r, r] : r, e = new Matrix4()
    if (turn) e.makeRotationFromEuler(new Euler(...turn))
    const m = e.elements                             // rotation: the inverse is the transpose
    return this.solid((x, y, z) => {
      x -= cx; y -= cy; z -= cz
      const u = (m[0] * x + m[1] * y + m[2] * z) / a, v = (m[4] * x + m[5] * y + m[6] * z) / b, w = (m[8] * x + m[9] * y + m[10] * z) / c
      const k0 = Math.sqrt(u * u + v * v + w * w), k1 = Math.sqrt((u / a) ** 2 + (v / b) ** 2 + (w / c) ** 2)
      return k1 < 1e-9 ? -Math.min(a, b, c) : k0 * (k0 - 1) / k1
    }, [cx, cy, cz], Math.max(a, b, c), rest)
  }

  // tube through points with a radius at each of them
  limb(p, r, options) {
    const n = p.length, R = typeof r === 'number' ? p.map(() => r) : r, c = [0, 1, 2].map(i => p.reduce((s, q) => s + q[i], 0) / n)
    const seg = Float64Array.from(p.slice(1).flatMap((b, i) => { const a = p[i], d = [b[0] - a[0], b[1] - a[1], b[2] - a[2]]; return [...a, ...d, 1 / (d[0] ** 2 + d[1] ** 2 + d[2] ** 2 || 1), R[i], R[i + 1] - R[i]] }))
    return this.solid((x, y, z) => {
      let best = Infinity
      for (let i = 0; i < seg.length; i += 9) {
        const ax = seg[i], ay = seg[i + 1], az = seg[i + 2], dx = seg[i + 3], dy = seg[i + 4], dz = seg[i + 5], il = seg[i + 6], r0 = seg[i + 7], dr = seg[i + 8]
        const X = x - ax, Y = y - ay, Z = z - az, t = Math.max(0, Math.min(1, (X * dx + Y * dy + Z * dz) * il))
        const d = Math.sqrt((X - dx * t) ** 2 + (Y - dy * t) ** 2 + (Z - dz * t) ** 2) - r0 - dr * t
        if (d < best) best = d
      }
      return best
    }, c, Math.max(...p.map((q, i) => Math.hypot(q[0] - c[0], q[1] - c[1], q[2] - c[2]) + R[i])), options)
  }

  value(ops, x, y, z) {
    if (this.fold) [x, y, z] = this.fold(x, y, z)
    let v = 1e3
    for (const { d, c, R, k, cut } of ops) {
      const X = x - c[0], Y = y - c[1], Z = z - c[2], far = R + k + (cut ? -v : v)      // too far away to change anything
      if (v < 1e3 && (far < 0 || X * X + Y * Y + Z * Z > far * far)) continue
      const w = cut ? -d(x, y, z) : d(x, y, z), h = Math.max(0, k - Math.abs(v - w)) / (k || 1)
      v = cut ? Math.max(v, w) + h * h * k / 4 : Math.min(v, w) - h * h * k / 4
    }
    return v
  }
  // the few volumes that matter within `reach` of a point
  near(x, y, z, reach) {
    if (this.fold) [x, y, z] = this.fold(x, y, z)
    return this.ops.filter(({ c, R, k }) => Math.hypot(x - c[0], y - c[1], z - c[2]) - R - k < reach)
  }

  // Surface inside the box lo..hi, open where the box cuts it. `cavity` is the size of the hollows that get darker.
  // `mirror` lists axes across which the form is symmetric: only the positive side is worked out. `error` thins the flat parts.
  mesh(lo, hi, step, { cavity = step * 5, mirror = [], error = 0 } = {}) {
    lo = lo.map((v, a) => mirror.includes(a) ? -step / 2 : v)
    const N = lo.map((v, i) => Math.ceil((hi[i] - v) / step) + 1), [nx, ny, nz] = N, f = new Float32Array(nx * ny * nz).fill(1), id = (i, j, k) => i + nx * (j + ny * k)
    const blocks = N.map(n => Math.ceil(n / B)), lists = [], half = step * (B - 1) / 2 * Math.sqrt(3), P = (i, a) => lo[a] + i * step
    const block = (i, j, k) => Math.floor(i / B) + blocks[0] * (Math.floor(j / B) + blocks[1] * Math.floor(k / B))
    for (let c = 0; c < nz; c += B) for (let b = 0; b < ny; b += B) for (let a = 0; a < nx; a += B) {
      const o = [P(a + (B - 1) / 2, 0), P(b + (B - 1) / 2, 1), P(c + (B - 1) / 2, 2)], ops = this.near(...o, half + cavity + step), q = block(a, b, c)
      lists[q] = ops
      if (!ops.some(p => !p.cut)) continue
      const mid = this.value(ops, ...o), far = Math.abs(mid) > half * 3
      for (let k = c; k < Math.min(c + B, nz); k++) for (let j = b; j < Math.min(b + B, ny); j++) for (let i = a; i < Math.min(a + B, nx); i++) f[id(i, j, k)] = far ? mid : this.value(ops, P(i, 0), P(j, 1), P(k, 2))
    }
    // surface nets: one vertex in every cell that the surface crosses
    const cell = new Int32Array(nx * ny * nz).fill(-1), position = [], normal = [], shade = [], index = [], e = step * 0.35
    for (let k = 0; k + 1 < nz; k++) for (let j = 0; j + 1 < ny; j++) for (let i = 0; i + 1 < nx; i++) {
      let x = 0, y = 0, z = 0, n = 0
      const v = (a, b, c) => f[id(i + a, j + b, k + c)], s = v(0, 0, 0) < 0
      if (s === v(1, 0, 0) < 0 && s === v(0, 1, 0) < 0 && s === v(1, 1, 0) < 0 && s === v(0, 0, 1) < 0 && s === v(1, 0, 1) < 0 && s === v(0, 1, 1) < 0 && s === v(1, 1, 1) < 0) continue
      for (const [a, b, c, u, w, q] of EDGES) {
        const p = v(a, b, c), r = v(u, w, q)
        if (p < 0 !== r < 0) { const t = p / (p - r); x += a + (u - a) * t; y += b + (w - b) * t; z += c + (q - c) * t; n++ }
      }
      let p = [P(i + x / n, 0), P(j + y / n, 1), P(k + z / n, 2)]
      const ops = lists[block(i, j, k)], val = q => this.value(ops, ...q)
      const own = [i, j, k], seam = () => { for (const a of mirror) if (own[a] === 0) p[a] = 0 }; seam()
      const grad = () => { const g = [0, 1, 2].map(a => { const q = [...p], r = [...p]; q[a] += e; r[a] -= e; return val(q) - val(r) }), l = Math.hypot(...g) || 1; return g.map(v => v / l) }
      let g = grad(); const d = Math.max(-step, Math.min(step, val(p)))
      p = p.map((v, a) => v - g[a] * d * 0.8); seam(); g = grad(); for (const a of mirror) if (own[a] === 0) g[a] = 0
      let dark = 0; for (const t of [0.2, 0.5, 1]) dark += Math.max(0, 1 - val(p.map((v, a) => v + g[a] * cavity * t)) / (cavity * t)) / 3
      cell[id(i, j, k)] = shade.length; position.push(p); normal.push(g); shade.push(Math.max(0.28, 1 - 0.95 * dark))
    }
    const D = [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
    for (let k = 1; k + 1 < nz; k++) for (let j = 1; j + 1 < ny; j++) for (let i = 1; i + 1 < nx; i++) for (let a = 0; a < 3; a++) {
      const [x, y, z] = D[a], s = f[id(i, j, k)] < 0
      if (s === f[id(i + x, j + y, k + z)] < 0) continue
      const u = D[(a + 1) % 3], w = D[(a + 2) % 3], at = (p, q) => cell[id(i - u[0] * p - w[0] * q, j - u[1] * p - w[1] * q, k - u[2] * p - w[2] * q)]
      const c = [at(1, 1), at(0, 1), at(0, 0), at(1, 0)]; if (Math.min(...c) < 0) continue
      if (!s) c.reverse()
      const len = (p, q) => Math.hypot(...position[p].map((v, m) => v - position[q][m]))
      index.push(...len(c[0], c[2]) < len(c[1], c[3]) ? [c[0], c[1], c[2], c[0], c[2], c[3]] : [c[1], c[2], c[3], c[1], c[3], c[0]])
    }
    let out = { position, normal, shade, index }
    if (error) out = thin(out, error)
    for (const a of mirror) out = reflect(out, a)
    return out
  }
}
const EDGES = [[0, 0, 0, 1, 0, 0], [0, 1, 0, 1, 1, 0], [0, 0, 1, 1, 0, 1], [0, 1, 1, 1, 1, 1], [0, 0, 0, 0, 1, 0], [1, 0, 0, 1, 1, 0], [0, 0, 1, 0, 1, 1], [1, 0, 1, 1, 1, 1], [0, 0, 0, 0, 0, 1], [1, 0, 0, 1, 0, 1], [0, 1, 0, 0, 1, 1], [1, 1, 0, 1, 1, 1]]

function reflect({ position, normal, shade, index }, axis) {
  const n = position.length, turn = p => p.map((v, a) => a === axis ? -v : v), more = []
  for (let i = 0; i < index.length; i += 3) more.push(index[i] + n, index[i + 2] + n, index[i + 1] + n)
  return { position: [...position, ...position.map(turn)], normal: [...normal, ...normal.map(turn)], shade: [...shade, ...shade], index: index.concat(more) }
}

// Fewer triangles where the surface is even: vertices move onto a neighbour while the distance to the old planes stays below `error`.
export function thin({ position, normal, shade, index }, error) {
  const n = position.length, tri = [...index], Q = new Float64Array(n * 10), fixed = new Uint8Array(n), edges = new Map(), alias = Int32Array.from({ length: n }, (_, i) => i)
  const face = (a, b, c) => { const [p, q, r] = [a, b, c].map(i => position[i]), u = q.map((v, i) => v - p[i]), w = r.map((v, i) => v - p[i]); return [u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]] }
  for (let t = 0; t < tri.length; t += 3) {
    const v = tri.slice(t, t + 3), f = face(...v), l = Math.hypot(...f) || 1, [a, b, c] = f.map(x => x / l), d = -(a * position[v[0]][0] + b * position[v[0]][1] + c * position[v[0]][2])
    const q = [a * a, a * b, a * c, a * d, b * b, b * c, b * d, c * c, c * d, d * d]
    for (const i of v) for (let k = 0; k < 10; k++) Q[i * 10 + k] += q[k]
    for (let k = 0; k < 3; k++) { const i = v[k], j = v[(k + 1) % 3], key = i < j ? i * n + j : j * n + i; edges.set(key, (edges.get(key) ?? 0) + 1) }
  }
  for (const [key, count] of edges) if (count !== 2) { fixed[key % n] = 1; fixed[Math.floor(key / n)] = 1 }   // open rims and seams stay
  const cost = (i, [x, y, z]) => { const q = i * 10; return Q[q] * x * x + 2 * Q[q + 1] * x * y + 2 * Q[q + 2] * x * z + 2 * Q[q + 3] * x + Q[q + 4] * y * y + 2 * Q[q + 5] * y * z + 2 * Q[q + 6] * y + Q[q + 7] * z * z + 2 * Q[q + 8] * z + Q[q + 9] }
  let live = Array.from({ length: tri.length / 3 }, (_, i) => i * 3)
  for (let pass = 0; pass < 14; pass++) {
    const limit = (error * Math.min(1, (pass + 1) / 9)) ** 2, ring = new Map(), touched = new Uint8Array(n); let moved = 0
    for (const t of live) for (let k = 0; k < 3; k++) { const v = tri[t + k]; ring.has(v) ? ring.get(v).push(t) : ring.set(v, [t]) }
    for (const t of live) for (let k = 0; k < 3; k++) {
      const a = tri[t + k], b = tri[t + (k + 1) % 3]
      if (a === b || fixed[a] || touched[a] || touched[b]) continue
      const na = normal[a], nb = normal[b]
      if (na[0] * nb[0] + na[1] * nb[1] + na[2] * nb[2] < 0.86 || cost(a, position[b]) > limit) continue
      const around = ring.get(a), next = new Set(around.flatMap(u => [tri[u], tri[u + 1], tri[u + 2]])), other = new Set(ring.get(b).flatMap(u => [tri[u], tri[u + 1], tri[u + 2]]))
      let shared = 0; for (const v of next) if (v !== a && v !== b && other.has(v)) shared++
      if (shared !== 2) continue
      const flips = around.some(u => {
        const v = [tri[u], tri[u + 1], tri[u + 2]]; if (v.includes(b)) return false
        const f = face(...v), g = face(...v.map(i => i === a ? b : i)), l = Math.hypot(...f) * Math.hypot(...g)
        return f[0] * g[0] + f[1] * g[1] + f[2] * g[2] < 0.6 * l || l < 1e-16
      })
      if (flips) continue
      for (const u of around) for (let m = 0; m < 3; m++) if (tri[u + m] === a) tri[u + m] = b
      for (const v of next) touched[v] = 1
      for (let m = 0; m < 10; m++) Q[b * 10 + m] += Q[a * 10 + m]
      moved++
    }
    live = live.filter(t => tri[t] !== tri[t + 1] && tri[t + 1] !== tri[t + 2] && tri[t] !== tri[t + 2])
    if (moved < n * 0.002 && pass > 8) break
  }
  const keep = [], out = []
  alias.fill(-1); for (const t of live) for (let k = 0; k < 3; k++) { const v = tri[t + k]; if (alias[v] < 0) { alias[v] = keep.length; keep.push(v) } out.push(alias[v]) }
  return { position: keep.map(i => position[i]), normal: keep.map(i => normal[i]), shade: keep.map(i => shade[i]), index: out }
}
