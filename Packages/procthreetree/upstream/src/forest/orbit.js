import { createForestModel } from './model.js'

// Use one projection for every candidate. Rasterize bark and leaf cutouts
// separately so a disappearing branch can't be masked by a replacement leaf.
const size = 128
function orbitErrors(levels) {
  const bounds = levels[0].bounds
  const height = Math.max(bounds.max.y - bounds.min.y, 0.001)
  const frame = bounds.clone()
  for (const level of levels.slice(1)) frame.expandByObject(level, true)
  const { min, max } = frame
  const scale = (size - 2) / Math.max(height, max.y - min.y, Math.hypot(max.x - min.x, max.z - min.z))
  const cx = (min.x + max.x) / 2,
    cz = (min.z + max.z) / 2
  const errors = levels.map(() => new Float64Array(levels.length))
  const masks = levels.map(() => new Uint8Array(size * size))
  for (let view = 0; view < 16; view++) {
    const angle = (view * Math.PI) / 8
    const x = Math.cos(angle) * scale,
      z = Math.sin(angle) * scale
    for (const [i, level] of levels.entries()) {
      const mask = masks[i]
      mask.fill(0)
      for (const { geometry, name, material } of level.children) {
        const p = geometry.attributes.position
        const uv = geometry.attributes.uv
        const image = name === 'leaf' && uv && material.map?.image
        const u = new Float32Array(p.count),
          v = new Float32Array(p.count)
        for (let j = 0; j < p.count; j++) {
          u[j] = size / 2 + (p.getX(j) - cx) * x + (p.getZ(j) - cz) * z
          v[j] = 1 + (p.getY(j) - min.y) * scale
        }
        const indices = geometry.index.array
        for (let j = 0; j < indices.length; j += 3) {
          let a = indices[j],
            b = indices[j + 1],
            c = indices[j + 2]
          if (v[a] > v[b]) [a, b] = [b, a]
          if (v[b] > v[c]) [b, c] = [c, b]
          if (v[a] > v[b]) [a, b] = [b, a]
          for (let row = Math.max(0, Math.ceil(v[a] - 0.5)); row < size && row + 0.5 < v[c]; row++) {
            const y = row + 0.5
            const start = y < v[b] ? a : b,
              end = y < v[b] ? b : c
            const left = u[a] + ((u[c] - u[a]) * (y - v[a])) / (v[c] - v[a])
            const right = u[start] + ((u[end] - u[start]) * (y - v[start])) / (v[end] - v[start])
            const lo = Math.max(0, Math.ceil(Math.min(left, right) - 0.5))
            const hi = Math.min(size, Math.ceil(Math.max(left, right) - 0.5))
            if (hi <= lo) continue
            if (!image?.data) {
              mask.fill(1, row * size + lo, row * size + hi)
              continue
            }
            const ta = (y - v[a]) / (v[c] - v[a]),
              tb = (y - v[start]) / (v[end] - v[start])
            const s0 = uv.getX(a) * (1 - ta) + uv.getX(c) * ta,
              t0 = uv.getY(a) * (1 - ta) + uv.getY(c) * ta
            const ds = uv.getX(start) * (1 - tb) + uv.getX(end) * tb - s0
            const dt = uv.getY(start) * (1 - tb) + uv.getY(end) * tb - t0
            for (let col = lo; col < hi; col++) {
              const k = (col + 0.5 - left) / (right - left)
              const ix = Math.max(0, Math.min(image.width - 1, Math.floor((s0 + k * ds) * image.width)))
              const iy = Math.max(
                0,
                Math.min(image.height - 1, Math.floor((t0 + k * dt) * image.height)),
              )
              if (image.data[4 * (iy * image.width + ix) + 3] >= 110) mask[row * size + col] |= 2
            }
          }
        }
      }
      for (let earlier = 0; earlier < i; earlier++) {
        let changed = 0
        for (let j = 0; j < mask.length; j++) if (mask[j] !== masks[earlier][j]) changed++
        errors[earlier][i] = Math.max(errors[earlier][i], changed / (height * scale) ** 2)
      }
    }
  }
  return errors
}

export function bakeLevels(input, { detail, resolution, lod }) {
  const ratios = [0.5, 0.4, 0.3, 0.24, 0.18, 0.11, 0.09, 0.07, 0.055, 0.04]
  const tree = createForestModel(input, { detail, resolution, levels: ratios, meshlets: false })
  try {
    if (!tree.reductions) return null
    const levels = [tree, ...tree.reductions]
    const errors = orbitErrors(levels)
    const triangles = levels.map((level) => level.stats.triangles)
    const mid = ratios.indexOf(0.3) + 1,
      far = ratios.indexOf(0.07) + 1
    let best
    // Minimize geometry within both budgets. If no pair fits, minimize
    // the worst overrun, then move the transition farther away at playback.
    for (let i = 1; i < levels.length - 1; i++) {
      for (let j = i + 1; j < levels.length; j++) {
        if (triangles[i] >= triangles[0] || triangles[j] >= triangles[i]) continue
        const first = errors[0][i],
          second = errors[i][j]
        // A small error budget must not turn the far level into another near mesh.
        if (triangles[i] > triangles[mid] * 1.35 || triangles[j] > triangles[far] * 1.35) continue
        if (first > errors[0][mid] || second > errors[mid][far]) continue
        const over = Math.max(
          1,
          (first * lod.high ** 2) / lod.first,
          (second * lod.low ** 2) / lod.second,
        )
        const cost = triangles[i] + triangles[j]
        if (!best || over < best.over || (over === best.over && cost < best.cost)) {
          best = { over, cost, ratios: [ratios[i - 1], ratios[j - 1]], errors: [first, second] }
        }
      }
    }
    if (!best) return null
    return { ratios: best.ratios, errors: best.errors }
  } finally {
    tree.dispose()
  }
}
