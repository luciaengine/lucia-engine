import { BufferAttribute, Box3 } from 'three'
import { stageNodes, sortedNodes, isLightField } from './schema.js'
import { compileStage } from './compiler.js'

// The two index streams for detailed species can reference the same leaf.
// Use its recorded base for both to keep shoots attached in each LOD.
function enlarge(g, span, profile, env, scale, frames) {
  const p = g.attributes.position.array
  const rows = g.leafFrames,
    count = (rows?.length ?? 0) / 11
  const stride = g.userData.bladeStride ?? p.length / 3 / count
  if (!count || !Number.isInteger(stride)) return p
  const out = p.slice(),
    gain = new Float32Array(count)
  function patch(id, first, last) {
    const k = id * 11 + 1,
      f = gain[id]
    for (let j = first * 3; j < last * 3; j += 3) {
      for (let c = 0; c < 3; c++) out[j + c] = rows[k + c] + (p[j + c] - rows[k + c]) * f
    }
  }
  for (let i = 0; i < count; i++) {
    env.h = Math.max(0, Math.min(1, rows[i * 11 + 2] / span))
    profile.run()
    const f = (gain[i] = Math.min(4, Math.max(0.1, profile.r[scale])))
    if (frames) {
      frames[i * 11 + 8] *= f
      frames[i * 11 + 9] *= f
    }
    patch(i, i * stride, (i + 1) * stride)
  }
  const detail = g.rigDetails
  for (let j = 0; j < (detail?.length ?? 0); j += 2)
    patch(detail[j + 1], detail[j], detail[j + 2] ?? g.userData.hostVertices ?? p.length / 3)
  return out
}

// Integrate light from 13 directions above the horizon. The ray through
// each cell continues through a known neighbour on the plane above it.
// A top-down sweep therefore avoids marching every vertex through the crown.
function skylight(density, light, X, Y, Z, extinction) {
  const plane = X * Z
  const column = new Float32Array(plane * 2)
  let total = 0
  for (let dz = -2; dz <= 2; dz++)
    for (let dx = -2; dx <= 2; dx++) {
      if (Math.abs(dx) + Math.abs(dz) > 2) continue
      const distance = Math.hypot(dx, 1, dz)
      const weight = 1 / distance
      total += weight
      column.fill(0)
      for (let y = Y - 1; y >= 0; y--) {
        const top = ((y + 1) % 2) * plane
        const here = (y % 2) * plane
        for (let z = 0, j = 0; z < Z; z++)
          for (let x = 0; x < X; x++, j++) {
            const i = y * plane + j
            const clear = x + dx < 0 || z + dz < 0 || x + dx >= X || z + dz >= Z
            const above = clear ? 0 : column[top + j + dx + X * dz]
            const opticalDepth = density[i] * distance * extinction
            column[here + j] = above + opticalDepth
            light[i] += weight * Math.exp(-above - 0.5 * opticalDepth)
          }
      }
    }
  for (let i = 0; i < light.length; i++) light[i] /= total
}

// Project a smoothed 3D crown into its own lighting field. The gradient of
// foliage density describes the outside of each tuft. Looking up density
// towards the light keeps lower tiers and the interiors of forks in shadow.
// This works in model space, independently of the observer and the seed.
function sunlight(wood, crown, params, sky) {
  if (sky && (!crown.length || !params.density)) return () => 1
  const { radius } = params
  const box = new Box3().setFromArray(crown.length ? crown : wood)
  if (sky && wood.length) box.union(new Box3().setFromArray(wood))
  const { min, max } = box
  const span = Math.max(0.01, max.x - min.x, max.y - min.y, max.z - min.z)
  const s = 1 / (span * radius * 0.55)
  const X = Math.ceil(s * (max.x - min.x)) + 10,
    Y = Math.ceil(s * (max.y - min.y)) + 10,
    Z = Math.ceil(s * (max.z - min.z)) + 10
  const plane = X * Z,
    total = plane * Y
  let density = new Float32Array(total),
    tmp = new Float32Array(total)
  const u = (v) => (v - min.x) * s + 4.5,
    v = (t) => (t - min.y) * s + 4.5,
    w = (z) => (z - min.z) * s + 4.5
  for (let i = 0; i < crown.length; i += 3)
    density[
      Math.round(u(crown[i])) + Math.round(v(crown[i + 1])) * plane + Math.round(w(crown[i + 2])) * X
    ]++
  // Compress dense needles before the separable blur, so a high-detail sprig
  // does not turn the whole region black.
  for (let i = 0; i < total; i++) density[i] = Math.sqrt(density[i])
  for (const step of [1, X, plane]) {
    for (let i = 2 * step; i < total - 2 * step; i++)
      tmp[i] =
        (density[i - 2 * step] +
          4 * density[i - step] +
          6 * density[i] +
          4 * density[i + step] +
          density[i + 2 * step]) /
        16
    ;[tmp, density] = [density, tmp]
    tmp.fill(0)
  }
  let average = 0
  for (let i = 0; i < crown.length; i += 3)
    average +=
      density[
        Math.round(u(crown[i])) + Math.round(v(crown[i + 1])) * plane + Math.round(w(crown[i + 2])) * X
      ]
  average = (3 * average) / Math.max(3, crown.length) || 1
  function sample(a, b, c) {
    if (a < 0 || b < 0 || c < 0 || a >= X - 1 || b >= Y - 1 || c >= Z - 1) return 0
    const x = a | 0,
      y = b | 0,
      z = c | 0,
      i = x + y * plane + z * X
    const r = a - x,
      t = b - y,
      q = c - z,
      j = i + plane
    return (
      ((density[i] * (1 - r) + density[i + 1] * r) * (1 - q) +
        (density[i + X] * (1 - r) + density[i + X + 1] * r) * q) *
        (1 - t) +
      ((density[j] * (1 - r) + density[j + 1] * r) * (1 - q) +
        (density[j + X] * (1 - r) + density[j + X + 1] * r) * q) *
        t
    )
  }
  // Cache the directional transmittance on the same grid as the density.
  const light = tmp
  if (sky) skylight(density, light, X, Y, Z, params.density / average)
  else {
    const { azimuth, elevation, shade } = params
    const az = (azimuth * Math.PI) / 180,
      el = (elevation * Math.PI) / 180
    const dx = Math.sin(az) * Math.cos(el),
      dy = Math.sin(el),
      dz = Math.cos(az) * Math.cos(el)
    for (let y = 0, i = 0; y < Y; y++)
      for (let z = 0; z < Z; z++)
        for (let x = 0; x < X; x++, i++) {
          let occ = 0
          for (let d = 1.5; d < Math.max(X, Y, Z); d += 1.9) {
            const a = x + d * dx,
              b = y + d * dy,
              c = z + d * dz
            if (a < 0 || b < 0 || c < 0 || a >= X - 1 || b >= Y - 1 || c >= Z - 1) break
            occ += sample(a, b, c)
          }
          const nx = (density[i - 1] || 0) - (density[i + 1] || 0),
            ny = (density[i - plane] || 0) - (density[i + plane] || 0),
            nz = (density[i - X] || 0) - (density[i + X] || 0)
          const facing =
            (nx * dx + ny * dy + nz * dz) /
            Math.sqrt(nx * nx + ny * ny + nz * nz + average * average * 0.014)
          const exposure = Math.exp((-shade * occ) / average)
          light[i] = 0.07 + 0.56 * exposure + 0.35 * facing + (0.13 * y) / Y
        }
  }
  density = light
  return (p, i) => Math.min(1, Math.max(0, sample(u(p[i]), v(p[i + 1]), w(p[i + 2]))))
}

// Optional geometry inputs for both the GLSL preview and portable mesh bake.
// Hosts using the GLSL functions can prepare them from the same original tree.
export function shaderAttributes(graph, wood, foliage, span, frames) {
  const rows = stageNodes(graph, 'vertex'),
    env = {}
  const profile = compileStage('vertex', rows, env).profile
  const gain = profile.port('blade')
  const bark = wood.attributes.position.array
  const leaf = gain
    ? enlarge(foliage, span, profile, env, gain, frames)
    : foliage.attributes.position.array
  const lights = sortedNodes('vertex', rows).filter(isLightField)
  const result = [bark, leaf].map((position) => ({
    position: new BufferAttribute(position, 3),
    field: lights.length ? new BufferAttribute(new Float32Array((position.length / 3) * 4), 4) : null,
  }))
  for (const [channel, { params, type }] of lights.entries()) {
    const get = sunlight(bark, leaf, params, type === 'sky')
    for (const { position, field } of result) {
      const p = position.array
      for (let i = 0, k = channel; i < p.length; i += 3, k += 4) field.array[k] = get(p, i)
    }
    const count = (foliage.leafFrames?.length ?? 0) / 11
    const stride = foliage.userData.bladeStride ?? leaf.length / (3 * count)
    if (count && Number.isInteger(stride) && params.grouping) {
      const a = result[1].field.array,
        levels = new Float32Array(count)
      for (let id = 0; id < count; id++) {
        const k = id * stride
        for (let j = k; j < k + stride; j++) levels[id] += a[4 * j + channel] / stride
      }
      function tone(first, last, id) {
        for (let v = first; v < last; v++) {
          const i = 4 * v + channel
          a[i] += (levels[id] - a[i]) * params.grouping
        }
      }
      for (let id = 0; id < count; id++) tone(id * stride, (id + 1) * stride, id)
      const detail = foliage.rigDetails
      for (let j = 0; j < (detail?.length ?? 0); j += 2)
        tone(detail[j], detail[j + 2] ?? foliage.userData.hostVertices ?? leaf.length / 3, detail[j + 1])
    }
  }
  return result
}
