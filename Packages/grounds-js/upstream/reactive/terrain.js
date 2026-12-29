// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
// The surface before contact. Distances and heights are in metres.
// The same samples feed the CPU queries, the fine mesh and the outer apron.
export const soils = Object.freeze({
  snow:    Object.freeze({ depth: 0.46, wet: 0.08, grip: 0.54, drag: 0.76, rim: 0.093, repose: 3.25, flow: 0.089, ticks: 14 }),
  mud:     Object.freeze({ depth: 0.155, wet: 0.91, grip: 0.38, drag: 0.68, rim: 0.41, repose: 1.46, flow: 0.065, ticks: 16 }),
  sand:    Object.freeze({ depth: 0.124, wet: 0.04, grip: 0.63, drag: 0.52, rim: 0.69, repose: 0.61, flow: 0.19, ticks: 35 }),
  wetSand: Object.freeze({ depth: 0.074, wet: 0.72, grip: 0.78, drag: 0.33, rim: 0.33, repose: 1.4, flow: 0.09, ticks: 12 })
})

export const saturate = x => Math.max(0, Math.min(1, x))
export function smooth(a, b, x) {
  const t = saturate((x - a) / (b - a))
  return t * t * (3 - 2 * t)
}
export function grain(x, z, seed) {
  let h = Math.imul(x, 0x5f356495) ^ Math.imul(z, 0x2c1b3c6d) ^ seed
  h = Math.imul(h ^ h >>> 16, 0x7feb352d)
  h = Math.imul(h ^ h >>> 15, 0x846ca68b)
  return ((h ^ h >>> 16) >>> 0) / 4294967296
}

// Reuse two numeric slots for octave coordinates and the result. This
// small entry point can inline without cloning the full hash four times
// at each call site. The kernel is synchronous and has no callbacks.
const xy = new Float64Array(2)
export function noise(x, z, seed) {
  xy[0] = x; xy[1] = z
  interpolate(seed)
  return xy[0]
}
function interpolate(seed) {
  const x = xy[0], z = xy[1]
  const i = Math.floor(x), j = Math.floor(z), u = smooth(0, 1, x - i), v = smooth(0, 1, z - j)
  xy[0] = (grain(i, j, seed) * (1 - u) + grain(i + 1, j, seed) * u) * (1 - v) +
    (grain(i, j + 1, seed) * (1 - u) + grain(i + 1, j + 1, seed) * u) * v - 0.5
}

export function terrain(material, height, relief, seed) {
  const snow = material === 'snow', mud = material === 'mud'
  // Integer lattice coordinates cross the function boundary. Write
  // directly to the destination to avoid boxing three floats per vertex.
  return function elevation(i, j, unit, out, p) {
    const x = i * unit, z = j * unit
    if (relief === 0) { out[p] = height(x, z); return }
    const u = x * 0.84 + z * 0.54, v = z * 0.84 - x * 0.54
    const bank = noise(u * 0.23 + 31.7, v * 0.43 + 4.3, seed)
    const wind = noise(u * 0.55, v * 1.4 + bank, seed + 13)
    const crust = noise(x * 3.6, z * 4.3, seed + 37)
    const bed = snow ? bank * 0.31 + wind * 0.087 + crust * 0.014
      : mud ? bank * 0.073 + wind * 0.044 + crust * 0.025 + noise(x * 9.1, z * 9.1, seed + 49) * 0.011
        : bank * 0.09 + wind * 0.032 + crust * 0.006
    out[p] = height(x, z) + relief * bed
  }
}

// Render transfer only. Keep the final height as a full float. The
// displacement, packed fraction and water film fit into the second word.
// Every changed sample writes directly into this persistent staging buffer.
export function packedBed(size, depth) {
  const pixels = new Uint32Array(2 * size * size)
  const heights = new Float32Array(pixels.buffer), dirty = dirtyTiles(size)
  function write(k, samples) {
    const p = k * 4, delta = samples[p + 1]
    dirty.mark(k)
    heights[k * 2] = samples[p] + delta
    const signed = Math.max(0, Math.min(65535, Math.round(delta * 32767 / depth) + 32768))
    const packed = Math.round(samples[p + 2] * 255)
    const water = Math.min(255, Math.round(samples[p + 3] * (255 / 0.036)))
    pixels[k * 2 + 1] = signed | packed << 16 | water << 24
  }
  return { pixels, write, dirty }
}

// Track edits in a 32 × 32 bitmap of texture tiles. A move usually
// changes one row, one column and a small area around the contacts.
// Transfer those strips first, then bound the remaining edits in each
// quadrant. This keeps a stamp that wraps over zero in small rectangles.
function dirtyTiles(size) {
  const scale = size / 32
  const rows = new Int32Array(32), regions = new Uint16Array(12 * 4)
  let dirty = false, count = 0, area = 0
  function mark(k) {
    rows[Math.floor(k / (size * scale))] |= 1 << (k % size / scale)
    dirty = true
  }
  function clear() { rows.fill(0); dirty = false }
  function add(x, y, endX, endY) {
    area += (endX - x) * (endY - y)
    if (count === regions.length) { area = 1024; return }
    regions[count++] = x * scale; regions[count++] = y * scale
    regions[count++] = endX * scale; regions[count++] = endY * scale
  }
  function upload(copy) {
    if (!dirty) return true
    count = area = 0
    let columns = -1
    for (let y = 0; y < 32; y++) columns &= rows[y]
    for (let y = 0; y < 32;) {
      if (rows[y] !== -1) { y++; continue }
      const start = y
      while (y < 32 && rows[y] === -1) rows[y++] = 0
      add(0, start, 32, y)
    }
    for (let x = 0; x < 32;) {
      if (!(columns & (1 << x))) { x++; continue }
      const start = x
      while (x < 32 && (columns & (1 << x))) x++
      add(start, 0, x, 32)
    }
    for (let y = 0; y < 32; y += 16) for (let x = 0; x < 32; x += 16) {
      let top = y + 16, bottom = y, bits = 0
      for (let j = y; j < y + 16; j++) {
        const part = ((rows[j] & ~columns) >>> x) & 65535
        if (!part) continue
        top = Math.min(top, j); bottom = j + 1; bits |= part
      }
      if (bits) add(x + 31 - Math.clz32(bits & -bits), top, x + 32 - Math.clz32(bits), bottom)
    }
    clear()
    if (area > 512) return false
    for (let i = 0; i < count; i += 4) copy(regions[i], regions[i + 1], regions[i + 2], regions[i + 3])
    return true
  }
  return { mark, clear, upload, bytes: rows.byteLength + regions.byteLength }
}

// A fixed-size torus. An integer world sample has the same address for as
// long as it is resident. A diagonal move visits the exposed corner once.
export function lattice(size, cell, height, channels, evict, write) {
  const half = size / 2, data = new Float32Array(size * size * channels)
  let cx = Infinity, cz = Infinity, revision = 0
  function index(i, j) {
    const x = i % size, z = j % size
    return (x < 0 ? x + size : x) + (z < 0 ? z + size : z) * size
  }
  function load(x0, z0, x1, z1) {
    for (let j = z0; j < z1; j++) for (let i = x0; i < x1; i++) {
      const k = index(i, j)
      if (evict) evict(k)
      if (height) height(i, j, cell, data, k * channels)
      else data[k * channels] = 0
      write?.(k, data, i, j)
    }
  }
  function move(i, j) {
    if (i === cx && j === cz) return false
    const x = i - half, z = j - half, endX = i + half, endZ = j + half
    if (Math.abs(i - cx) >= size || Math.abs(j - cz) >= size) {
      load(x, z, endX, endZ)
    } else {
      if (i > cx) load(cx + half, z, endX, endZ)
      if (i < cx) load(x, z, cx - half, endZ)
      const l = Math.max(x, cx - half), r = Math.min(endX, cx + half)
      if (j > cz) load(l, cz + half, r, endZ)
      if (j < cz) load(l, z, r, cz - half)
    }
    cx = i; cz = j; revision++
    return true
  }
  return { data, index, move, size, cell, get revision() { return revision }, get x() { return cx }, get z() { return cz } }
}
