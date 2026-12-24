// Alpha-tested foliage must survive the same 0.43 cutoff at each distance.
// Filter unscaled alpha, then correct each atlas quadrant independently so
// a dense flower head cannot hide a fine leaf on a neighbouring tile.
const cutoff = Math.ceil(255 * 0.43)
export const linear = Float32Array.from({ length: 256 }, (_, i) => {
  const x = i / 255
  return x <= 0.04045 ? x / 12.92 : ((x + 0.055) / 1.055) ** 2.4
})
export const srgb = Uint8Array.from({ length: 4097 }, (_, i) => {
  const x = i / 4096
  return Math.round(255 * (x <= 0.0031308 ? 12.92 * x : 1.055 * x ** (1 / 2.4) - 0.055))
})

function filter(src, n) {
  const out = new Uint8Array(n * n * 4)
  const stride = 8 * n
  for (let y = 0, k = 0; y < n; y++)
    for (let x = 0; x < n; x++, k += 4) {
      const i = y * stride * 2 + x * 8,
        j = i + stride
      const a = src[i + 3],
        b = src[i + 7],
        c = src[j + 3],
        d = src[j + 7],
        weight = a + b + c + d
      for (let ch = 0; ch < 3; ch++) {
        const u = i + ch,
          v = j + ch
        if (!weight) out[k + ch] = (src[u] + src[u + 4] + src[v] + src[v + 4] + 2) >> 2
        else {
          const sum =
            linear[src[u]] * a + linear[src[u + 4]] * b + linear[src[v]] * c + linear[src[v + 4]] * d
          out[k + ch] = srgb[Math.round((sum * 4096) / weight)]
        }
      }
      out[k + 3] = (weight + 2) >> 2
    }
  return out
}

function preserve(data, n, tile, coverage) {
  const side = n / 2
  const start = ((tile % 2) + Math.floor(tile / 2) * n) * side * 4 + 3
  const histogram = new Uint32Array(256)
  for (let y = 0; y < side; y++) {
    const row = start + 4 * y * n
    for (let i = row; i < row + side * 4; i += 4) histogram[data[i]]++
  }
  const target = Math.round(coverage * side * side)
  if (!target) return
  let total = 0,
    threshold = cutoff
  for (let i = 255; i > 0; i--) {
    total += histogram[i]
    if (total >= target) {
      // Choose the closer side of a tied bin. Leave already-opaque
      // texels alone and bound amplification on the last few levels.
      threshold = total - target > target - (total - histogram[i]) ? i + 1 : i
      break
    }
  }
  const scale = Math.min(2.6, cutoff / Math.min(cutoff, threshold))
  if (scale === 1) return
  for (let y = 0; y < side; y++) {
    const row = start + 4 * y * n
    for (let i = row; i < row + side * 4; i += 4) data[i] = Math.min(255, Math.round(data[i] * scale))
  }
}

// Averaging closes the gaps between needles, and restoring the lost area then turns a shoot
// into one solid leaf. Keep one of the four texels instead: the same share of them is opaque,
// and the holes, spikes and light between needles survive.
function pick(src, n) {
  const out = new Uint8Array(n * n * 4)
  for (let y = 0, k = 0; y < n; y++)
    for (let x = 0; x < n; x++, k += 4) {
      const hash = Math.imul(Math.imul(x + 1, 73856093) ^ Math.imul(y + 1, 19349663) ^ n, 0x5bd1e995) >>> 0
      const i = 4 * (2 * n * (2 * y + ((hash >>> 28) & 1)) + 2 * x + ((hash >>> 23) & 1))
      out[k] = src[i]
      out[k + 1] = src[i + 1]
      out[k + 2] = src[i + 2]
      out[k + 3] = src[i + 3]
    }
  return out
}

// Outline length per opaque texel in each quadrant. Broad blades stay near zero and needles
// are mostly edge.
function fineness(data, size) {
  const edges = [0, 0, 0, 0],
    solid = [0, 0, 0, 0],
    half = size / 2
  for (let y = 0, i = 3; y < size; y++)
    for (let x = 0; x < size; x++, i += 4) {
      const tile = Number(x >= half) + 2 * Number(y >= half),
        on = data[i] >= cutoff
      if (on) solid[tile]++
      if (x % half && on !== data[i - 4] >= cutoff) edges[tile]++
    }
  // Compare at a fixed scale, since a larger texture draws the same needle wider.
  const scale = size / 512
  return edges.map((n, tile) =>
    solid[tile] ? 0.85 * Math.max(0, Math.min(1, ((n * scale) / solid[tile] - 0.07) / 0.1)) : 0,
  )
}

export function foliageMips(data, size, tree = false) {
  const fine = tree ? fineness(data, size) : [0]
  const broad = fine.every((amount) => !amount)
  let sharp = data
  const coverage = [0, 0, 0, 0]
  for (let y = 0, i = 3; y < size; y++)
    for (let x = 0; x < size; x++, i += 4)
      if (data[i] >= cutoff) coverage[Number(x >= size / 2) + 2 * Number(y >= size / 2)]++
  const result = []
  for (let n = size / 2; n >= 1; n /= 2) {
    const next = filter(data, n)
    if (!broad && n >= 8) {
      sharp = pick(sharp, n)
      for (let y = 0, i = 0; y < n; y++)
        for (let x = 0; x < n; x++, i += 4) {
          const amount = fine[Number(x >= n / 2) + 2 * Number(y >= n / 2)]
          if (!amount) continue
          // Colour behind a transparent texel is only padding.
          const keep = sharp[i + 3] >= cutoff ? amount : 0
          for (let c = 0; c < 3; c++) next[i + c] += (sharp[i + c] - next[i + c]) * keep
          next[i + 3] += (sharp[i + 3] - next[i + 3]) * amount
        }
    }
    if (result.length && n >= 2)
      for (let tile = 0; tile < 4; tile++)
        preserve(data, n * 2, tile, (4 * coverage[tile]) / (size * size))
    result.push(next)
    data = next
  }
  // Only restore tiles with visible texels after the shader has run.
  if (tree && coverage.some(Boolean)) retainCrown(result, coverage)
  return result
}

// Once a quadrant has only one sample, rounding its target area to zero
// can erase the whole crown. Leave headroom for bilinear filtering at
// 4x4, then lift the final samples just above the cutout threshold.
function retainCrown(mips, coverage) {
  if (mips.at(-1)[3] >= cutoff) return
  const targetPeak = Math.round(cutoff / 0.7)
  const four = mips.at(-3)
  const two = mips.at(-2)
  const one = mips.at(-1)
  // Each tile is down to one sample at 2x2. Use the same gain limit
  // as 1x1 so sparse blades survive the transition.
  const lift = (alpha) => Math.min(cutoff + 12, Math.round(5.2 * alpha))
  for (const [tile, start] of [3, 11, 35, 43].entries()) {
    if (!coverage[tile]) continue
    const index = tile * 4 + 3
    if (two[index] < cutoff) two[index] = lift(two[index])
    const samples = [start, start + 4, start + 16, start + 20]
    const peak = Math.max(...samples.map((i) => four[i]))
    if (peak === 0 || peak >= targetPeak) continue
    const gain = Math.min(1.6, targetPeak / peak)
    for (const i of samples) four[i] = Math.round(four[i] * gain)
  }
  one[3] = lift(one[3])
}
