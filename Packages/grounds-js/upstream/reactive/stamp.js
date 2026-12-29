// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { grain, noise, saturate } from './terrain.js'

const { abs, ceil, floor, max, min, sqrt } = Math
function cubic(t) { return t * t * (3 - 2 * t) }
const shapes = Object.freeze({
  foot: [0.145, 0.305, 0.77], body: [0.52, 1.65, 0.46],
  tyre: [0.285, 0.36, 0.65], sledge: [0.085, 1.12, 0.49]
})

// The first pass yields a cut volume. The second redistributes its loose
// fraction over exposed shoulders. A glazed or already cut floor accepts
// no new lip, even on a crossing path. The balance stays compressed.
export function stampWriter(grid, soil, depth, material, seed, wake) {
  const { size: n, cell, index, data } = grid
  const rimIndex = new Int32Array(n * n), rimWeight = new Float32Array(n * n)
  const snow = material === 'snow', sand = material === 'sand'
  const wall = snow ? 0.052 : sand ? 0.031 : 0.027
  // Lay out a contact once per stamp. Samples reuse the same three
  // rounded rectangles for heel, ball and arch, or just the first one.
  // Each rectangle holds the two offsets, half extents and corner radius.
  const parts = new Float64Array(15)
  function apply(mark) {
    const { x, z, fromX = x, fromZ = z, dx = 0, dz = -1, kind = 'foot', side = 1,
      pressure = 1, impact = 0, slip = 0, travel = 0, drag = false } = mark
    if (!Object.hasOwn(shapes, kind)) throw new RangeError('Unknown stamp kind')
    const shape = shapes[kind], w = (mark.width ?? shape[0]) * 0.5, l = (mark.length ?? shape[1]) * 0.5
    const norm = sqrt(dx * dx + dz * dz), sx = x - fromX, sz = z - fromZ
    const span2 = sx * sx + sz * sz
    if (!(w > 0 && l > 0 && norm > 0 && slip >= 0 &&
      Number.isFinite(x + z + fromX + fromZ + norm + w + l + pressure + impact + slip + travel + side + span2)))
      throw new RangeError('Invalid contact')
    if (pressure <= 0) return false
    const fx = dx / norm, fz = dz / norm, foot = kind === 'foot', wheel = kind === 'tyre'
    const sole = foot && !drag
    if (sole) {
      parts[0] = 0; parts[1] = -l * 0.62
      parts[2] = w * 0.81; parts[3] = l * 0.38; parts[4] = min(w * 0.7, l * 0.36)
      parts[5] = side * w * 0.025; parts[6] = l * 0.43
      parts[7] = w; parts[8] = l * 0.57; parts[9] = min(w * 0.88, l * 0.5)
      parts[10] = side * w * 0.23; parts[11] = -l * 0.18
      parts[12] = w * 0.64; parts[13] = l * 0.35; parts[14] = min(w * 0.42, l * 0.26)
    } else {
      parts[0] = parts[1] = 0
      parts[2] = w; parts[3] = l; parts[4] = min(w, l) * (wheel ? 0.24 : kind === 'sledge' ? 0.46 : 0.85)
    }
    const end = sole ? 15 : 5, toe = 0.74 * min(w, l)
    const lugStart = wheel ? -0.4 : -0.45, lugSpan = (wheel ? 0.3 : 0.18) - lugStart
    const edgeStart = wheel ? 0.72 : 0.11, edgeSpan = (wheel ? 0.96 : 0.67) - edgeStart
    const power = saturate(pressure), rake = wheel ? saturate(slip * 3) : 0
    const load = min(0.98, power * (shape[2] + 0.15 * saturate(impact) + 0.28 * rake))
    const lip = (snow ? 0.117 : sand ? 0.095 : 0.067) + 0.05 * load + 0.04 * rake
    const shoulder = snow ? depth * load * (drag ? 0.16 : 0.104) : 0
    const margin = lip + shoulder + 0.03
    const rx = abs(fz) * w + abs(fx) * l + margin, rz = abs(fx) * w + abs(fz) * l + margin
    const left = max(grid.x - n / 2, ceil((min(x, fromX) - rx) / cell))
    const right = min(grid.x + n / 2 - 1, floor((max(x, fromX) + rx) / cell))
    const back = max(grid.z - n / 2, ceil((min(z, fromZ) - rz) / cell))
    const front = min(grid.z + n / 2 - 1, floor((max(z, fromZ) + rz) / cell))
    const blur = max(wall, cell * 0.78)
    let cut = 0, weights = 0, count = 0
    for (let j = back; j <= front; j++) for (let i = left; i <= right; i++) {
      const px = i * cell - x, pz = j * cell - z
      const t = span2 > 1e-12 ? saturate(-(px * sx + pz * sz) / span2) : 0
      const ax = px + t * sx, az = pz + t * sz
      const u = fx * az - fz * ax, v = fx * ax + fz * az
      let gap = Infinity
      for (let b = 0; b < end; b += 5) {
        const r = parts[b + 4]
        const a = abs(u - parts[b]) - parts[b + 2] + r
        const c = abs(v - parts[b + 1]) - parts[b + 3] + r
        gap = min(gap, min(0, max(a, c)) + sqrt(max(0, a) ** 2 + max(0, c) ** 2) - r)
      }
      if (gap > margin) continue
      // Anchor fracture sizes in metres, including on lower quality grids.
      const wx = i * cell, wz = j * cell
      const fleck = grain(floor(wx * 47), floor(wz * 47), seed + 13)
      const block = noise(wx * 12.7, wz * 12.7, seed + 31) + 0.5
      const fracture = 0.39 * (fleck - 0.5) + 1.26 * (block - 0.5)
      const shelf = snow ? noise(wx * 5.2, wz * 5.2, seed + 97) : 0
      // Keep the sole bed continuous. Only a free edge can break.
      gap += (fracture * (snow ? 0.049 : 0.024) + shelf * 0.042) * cubic(saturate((gap + toe) / (0.008 + toe)))
      const k = index(i, j), p = k * 4, old = data[p + 1], pack = data[p + 2]
      const contact = 1 - cubic(saturate((gap + blur * 0.45) / (blur + shoulder * (1 + shelf * 0.96) + blur * 0.45)))
      if (contact > 0.002) {
        let tread = 0
        if (wheel || sole) {
          const phase = wheel
            ? (travel + fx * px + fz * pz - abs(u) * 0.72 + (u < 0 ? 0.021 : 0)) * 49.5
            : (v - 0.53 * abs(u) + (u > 0 ? 0.008 : 0)) * 84
          const lug = cubic(max(0, min(1, (Math.sin(phase) - lugStart) / lugSpan)))
          const edge = cubic(max(0, min(1, (abs(u) / w - edgeStart) / edgeSpan)))
          tread = wheel ? (0.25 + 0.75 * lug) * (1 - 0.78 * edge) : 0.86 * lug + 0.14 * edge
        }
        const target = load * (0.984 + 0.016 * fleck + (wheel ? 0.095 : 0.024) * (block - 0.5)) * contact
        const groove = (wheel ? 0.022 : sole ? 0.011 : 0) * (tread - 0.5) * contact * power
        const deepen = pack * (wheel ? 0.11 : 0.08) + rake * 0.12
        const next = min(old, -min(depth, depth * target * (1 + deepen) + groove))
        if (next < old) {
          cut += old - next
          data[p + 1] = next
          const pattern = (sole || wheel) && !snow
            ? 1 - (material === 'wetSand' ? 0.37 : 0.16) * (1 - tread) : 1
          data[p + 2] = max(pack, min(1, target * pattern + 0.24 * pack * contact))
          data[p + 3] *= 1 - contact * 0.85
          wake(k, soil.ticks)
        }
      }
      if (gap > shoulder + blur * 0.65 && gap < shoulder + lip && old >= 0 && pack < 0.05) {
        const d = (gap - shoulder) / lip, bank = 1 - cubic(min(1, abs(d - 0.42) / 0.57))
        const crumb = snow ? max(0.075, 0.62 + fracture * 1.18 + shelf * 0.62) : 0.85 + fracture * 0.68
        const weight = bank * crumb * (1 - 0.32 * v / (l + lip))
        rimIndex[count] = k; rimWeight[count++] = weight; weights += weight
      }
    }
    if (cut < 1e-10) return false
    const scale = weights > 0 ? cut * soil.rim / weights : 0
    for (let h = 0; h < count; h++) {
      const k = rimIndex[h], p = k * 4
      if (data[p + 1] < 0) continue
      const limit = depth * (snow ? 0.174 : 0.37)
      data[p + 1] = min(limit, data[p + 1] + rimWeight[h] * scale * saturate(1 - data[p + 1] / limit))
      wake(k, soil.ticks)
    }
    return true
  }
  return { apply, bytes: parts.byteLength + rimIndex.byteLength + rimWeight.byteLength }
}
