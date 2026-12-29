// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { lattice, packedBed, saturate, smooth, soils, terrain } from './terrain.js'
import { stampWriter } from './stamp.js'
import { makeHistory } from './history.js'

const { abs, floor, max, min, round, sqrt } = Math
const flat = () => 0
const levels = { high: 512, medium: 384, low: 256 }
const fixed = 1 / 60

/** A CPU-only surface. The caller advances time, stamps and moves the window. */
export function createDeformation(options) { return createField(options).api }

export function createField({
  material = 'snow', height = flat, depth = soils[material]?.depth, relief = 1, seed = 815,
  quality = 'high', resolution = levels[quality], size = 12, centre = [0, 0],
  snowfall = 0, wind = 0
} = {}, drawable = false) {
  if (!Object.hasOwn(soils, material)) throw new RangeError('Unknown reactive material')
  if (!Object.hasOwn(levels, quality) || !Number.isInteger(resolution) || resolution < 128 || resolution > 1024 || resolution % 32)
    throw new RangeError('Expected high, medium or low and a resolution divisible by 32 between 128 and 1024')
  if (!(size > 0 && depth > 0 && relief >= 0 && Number.isFinite(size + depth + relief + seed)) || typeof height !== 'function')
    throw new RangeError('Expected a positive size and depth, a non-negative relief and a height function')

  const n = resolution, count = n * n, cell = size / n, half = n / 2
  const soil = soils[material], base = terrain(material, height, relief, seed)
  // Reuse three values for weights and matched heights along the seam.
  const corners = new Float64Array(3)
  const stride = n < 256 ? 8 : 16, radius = half - stride
  const fadeEnd = radius - stride / 2 - 1, fadeStart = fadeEnd - n * 0.105
  // Only moving material participates in the relaxation. Compacted cells
  // stay in the sparse set for weathering, with no neighbour work at rest.
  const active = new Int32Array(count), slot = new Int32Array(count).fill(-1)
  const moving = new Uint8Array(count), flux = new Float32Array(count)
  let used = 0, debt = 0, elapsed = 0, revision = 0, disposed = false, settling = false
  const buffer = drawable ? packedBed(n, depth) : null, write = buffer?.write
  const history = makeHistory(n, depth, drawable)
  let retain = false
  const near = lattice(n, cell, base, 4, retire, arrive), far = lattice(256, cell * stride, base, 1)
  const { data, index } = near
  const snow = material === 'snow', mud = material === 'mud'
  const span = max(1, min(half - 1, round(0.115 / cell)))
  const stats = { active: 0, ticks: 0, stamps: 0, revision: 0, bytes: 0 }

  function absolute(address, centre) {
    return address - floor((address - centre + half) / n) * n
  }
  function retire(k) {
    if (retain && slot[k] >= 0)
      history.save(absolute(k % n, near.x), absolute(floor(k / n), near.z), data, k * 4)
    evict(k)
  }
  function arrive(k, samples, i, j) {
    if (retain && history.read(i, j, samples, k * 4)) {
      wake(k, 0)
      history.trace(i, j, samples[k * 4 + 1])
    }
    write?.(k, samples)
  }
  function publish(k) {
    if (!write) return
    write(k, data)
    history.trace(absolute(k % n, near.x), absolute(floor(k / n), near.z), data[k * 4 + 1])
  }
  function evict(k) {
    const s = slot[k]
    if (s >= 0) {
      const last = active[--used]
      active[s] = last; slot[last] = s; slot[k] = -1
    }
    const p = k * 4
    data[p + 1] = data[p + 2] = data[p + 3] = flux[k] = moving[k] = 0
  }
  function wake(k, ticks) {
    if (slot[k] < 0) { slot[k] = used; active[used++] = k }
    if (ticks > moving[k]) moving[k] = ticks
    settling = true
  }
  function changed() {
    stats.active = used
    stats.revision = ++revision
  }
  function move(x, z) {
    if (disposed) return false
    if (!Number.isFinite(x + z) || max(abs(x), abs(z)) / cell > Number.MAX_SAFE_INTEGER / 2)
      throw new RangeError('Invalid centre')
    const i = round(x / cell), j = round(z / cell)
    if (i === near.x && j === near.z) return false
    retain = abs(i - near.x) < n && abs(j - near.z) < n
    if (!retain) history.clear()
    history.move(i, j)
    near.move(i, j)
    far.move(round(i / stride), round(j / stride))
    changed()
    return true
  }
  function setWeather(options) {
    const fall = options.snowfall ?? snowfall, air = options.wind ?? wind
    if (!(fall >= 0 && air >= 0 && air <= 1 && Number.isFinite(fall))) throw new RangeError('Invalid snowfall or wind')
    snowfall = fall; wind = air
  }
  function clear() {
    if (disposed) return
    while (used) {
      const k = active[used - 1]
      evict(k); write?.(k, data)
    }
    settling = false; history.clear()
    debt = elapsed = stats.ticks = stats.stamps = 0
    changed()
  }
  function influence(i, j) {
    return 1 - smooth(fadeStart, fadeEnd, max(abs(i - near.x), abs(j - near.z)))
  }

  // Compute one conservative material transfer per moving sample, into
  // the steepest lower neighbour. Accumulate first to avoid scan bias.
  function spill(k, ticks) {
    const row = floor(k / n), col = k - row * n
    const x = col - near.x + half, z = row - near.z + half
    const i = x - floor(x / n) * n, j = z - floor(z / n) * n
    if (i <= 0 || j <= 0 || i >= n - 1 || j >= n - 1) return
    const p = k * 4, h = data[p] + data[p + 1]
    // A tall, narrow bridge in powder loses its support between two
    // adjacent cuts. Compress it towards the shallower cut. Look at
    // displacement only so an authored ridge cannot collapse by itself.
    if (snow && i >= span && j >= span && i < n - span && j < n - span) {
      const alongX = max(data[4 * index(col - span, row) + 1], data[4 * index(col + span, row) + 1])
      const alongZ = max(data[4 * index(col, row - span) + 1], data[4 * index(col, row + span) + 1])
      const rib = data[p + 1] - min(alongX, alongZ) - 0.053
      if (rib > 0) flux[k] -= min(cell * 0.54, rib * 0.19)
    }
    let best = -1, excess = 0
    for (let d = 0; d < 4; d++) {
      const to = d === 0 ? (col ? k - 1 : k + n - 1) : d === 1 ? (col === n - 1 ? k - n + 1 : k + 1)
        : d === 2 ? (row ? k - n : k + count - n) : (row === n - 1 ? k - count + n : k + n)
      const q = to * 4
      const slope = data[p + 1] > 0 ? min(soil.repose, snow ? 1.09 : 0.86) : soil.repose
      const drop = h - data[q] - data[q + 1] - slope * cell
      if (drop > excess) { best = to; excess = drop }
    }
    if (excess < 0.00015) return
    const amount = min(excess * (data[p + 1] > 0 ? 0.17 : soil.flow), max(0, depth + data[p + 1]), cell * 0.26)
    flux[k] -= amount; flux[best] += amount
    wake(best, ticks)
  }

  function tick() {
    stats.ticks++
    const fill = fixed * ((snow ? snowfall : 0) + wind * (snow ? 0.003 : material === 'sand' ? 0.0014 : 0.00008))
    if (fill && history.weather(fill)) changed()
    if (!used || (!settling && !fill)) return
    const length = used
    let dirty = false, pending = false
    for (let a = 0; a < length; a++) {
      const k = active[a]
      if (moving[k]) spill(k, --moving[k])
    }
    for (let a = used - 1; a >= 0; a--) {
      const k = active[a], p = k * 4
      let h = data[p + 1], pack = data[p + 2], water = data[p + 3]
      if (flux[k]) {
        h = max(-depth, h + flux[k]); flux[k] = 0
        if (snow) pack = max(pack, -h / depth)
      }
      if (moving[k]) pending = true
      if (fill) {
        h = h < 0 ? min(0, h + fill) : max(0, h - fill * 0.44)
        pack = max(0, pack - fill / depth)
      }
      if (mud) {
        // Saturated clay seeps into the low part of a print. This is a
        // thin film on the solid bed. It never raises the support point.
        const level = max(0, min(0.036, -h - depth * 0.29))
        water = min(max(0, -h), water + (level - water) * 0.021)
        if (abs(level - water) < 0.00001) water = level
        else pending = true
      }
      // Compare at storage precision. A stable 36 mm film otherwise
      // looks dirty forever after conversion to and from float32.
      h = Math.fround(h); pack = Math.fround(pack); water = Math.fround(water)
      if (h !== data[p + 1] || pack !== data[p + 2] || water !== data[p + 3]) {
        data[p + 1] = h; data[p + 2] = pack; data[p + 3] = water
        publish(k)
        dirty = true
      }
      if (!moving[k] && !h && !pack && !water) evict(k)
    }
    settling = pending
    if (dirty || used !== stats.active) changed()
  }
  function step(seconds = fixed) {
    if (disposed) return 0
    if (!(seconds >= 0 && seconds <= 60)) throw new RangeError('Expected 0 to 60 seconds')
    debt += seconds * 60
    const steps = floor(debt + 1e-9)
    debt -= steps
    for (let i = 0; i < steps; i++) tick()
    elapsed += steps
    return steps
  }

  const writer = stampWriter(near, soil, depth, material, seed, (k, ticks) => {
    wake(k, ticks)
    publish(k)
  })
  function stamp(mark) {
    if (disposed || !writer.apply(mark)) return false
    stats.stamps++; changed()
    return true
  }

  function rest(i, j, address, slot) {
    const weight = corners[slot]
    if (weight === 1) { corners[slot] = data[address]; return }
    let x = floor(i / stride), z = floor(j / stride)
    let u = i / stride - x, v = j / stride - z, d = 1
    if (u + v > 1) { x++; z++; u = 1 - u; v = 1 - v; d = -1 }
    const coarse = (1 - u - v) * far.data[far.index(x, z)] +
      u * far.data[far.index(x + d, z)] + v * far.data[far.index(x, z + d)]
    corners[slot] = coarse + (data[address] - coarse) * weight
  }

  // The mesh diagonal runs from (i+1, j) to (i, j+1). The upper triangle
  // uses the opposite origin and edge directions. Bilinear interpolation
  // here would let a foot pass through the side of a deep print.
  // A scalar lookup is also the hot path for each attached fragment.
  // Reuse its input slots to pass back the interpolated height.
  const probe = new Float64Array(2)
  function sample(out) {
    const x = probe[0], z = probe[1]
    if (!Number.isFinite(x + z)) throw new RangeError('Invalid sample position')
    const fine = max(abs(x / cell - far.x * stride), abs(z / cell - far.z * stride)) < radius
    const grid = fine ? near : far, unit = grid.cell
    let i = floor(x / unit), j = floor(z / unit), u = x / unit - i, v = z / unit - j, sign = 1
    if (u + v > 1) { i++; j++; u = 1 - u; v = 1 - v; sign = -1 }
    const w = 1 - u - v
    let a, b, c, offset = 0, pressure = 0, water = 0
    if (fine) {
      const ia = index(i, j) * 4, ib = index(i + sign, j) * 4, ic = index(i, j + sign) * 4
      const wa = influence(i, j), wb = influence(i + sign, j), wc = influence(i, j + sign)
      const da = data[ia + 1] * wa, db = data[ib + 1] * wb, dc = data[ic + 1] * wc
      if (wa === 1 && wb === 1 && wc === 1) {
        a = data[ia] + da; b = data[ib] + db; c = data[ic] + dc
      } else {
        corners[0] = wa; corners[1] = wb; corners[2] = wc
        rest(i, j, ia, 0); rest(i + sign, j, ib, 1); rest(i, j + sign, ic, 2)
        a = corners[0] + da; b = corners[1] + db; c = corners[2] + dc
      }
      offset = w * da + u * db + v * dc
      pressure = w * wa * data[ia + 2] + u * wb * data[ib + 2] + v * wc * data[ic + 2]
      water = w * wa * data[ia + 3] + u * wb * data[ib + 3] + v * wc * data[ic + 3]
    } else if (max(abs(i - far.x), abs(j - far.z)) < far.size / 2 - 1) {
      a = far.data[far.index(i, j)]; b = far.data[far.index(i + sign, j)]; c = far.data[far.index(i, j + sign)]
    } else {
      base(i, j, unit, corners, 0)
      base(i + sign, j, unit, corners, 1)
      base(i, j + sign, unit, corners, 2)
      a = corners[0]; b = corners[1]; c = corners[2]
    }
    const y = w * a + u * b + v * c
    if (out) {
      const nx = sign * (a - b) / unit, nz = sign * (a - c) / unit, slope = sqrt(nx * nx + nz * nz)
      const inv = 1 / sqrt(1 + slope * slope), normal = out.normal ?? (out.normal = [0, 1, 0])
      normal[0] = nx * inv; normal[1] = inv; normal[2] = nz * inv
      out.height = y; out.undisturbed = y - offset; out.sinkDepth = max(0, -offset)
      out.compaction = pressure; out.waterDepth = water; out.hard = false
      out.name = out.material = material; out.kind = material === 'wetSand' ? 'sand' : material
      out.cover = snow ? saturate(1 + min(offset, 0) / depth * 0.7) : 0
      out.wet = saturate(soil.wet + water * 6)
      out.resistance = saturate(soil.drag * (1 - 0.67 * pressure) + 2 * water)
      out.grip = saturate(soil.grip + (snow ? -0.23 : 0.15) * pressure - 5 * water)
      out.slide = smooth(out.grip * 0.56, max(0.55, out.grip * 1.36), slope)
    }
    probe[0] = y
  }
  function surfaceAt(x, z, out = {}) { probe[0] = x; probe[1] = z; sample(out); return out }
  function at(x, z) { probe[0] = x; probe[1] = z; sample(null); return probe[0] }
  function dispose() { if (!disposed) { clear(); disposed = true } }
  stats.bytes = probe.byteLength + corners.byteLength + data.byteLength + far.data.byteLength + slot.byteLength + active.byteLength +
    moving.byteLength + flux.byteLength + writer.bytes + history.bytes + (buffer ? buffer.pixels.byteLength + buffer.dirty.bytes : 0)
  setWeather({ snowfall, wind })
  move(centre[0], centre[1])
  const api = {
    material, depth, size, resolution, quality, cell, move, stamp, step, clear, at, surfaceAt, setWeather, dispose, stats,
    get time() { return elapsed * fixed }, get x() { return near.x * cell }, get z() { return near.z * cell }
  }
  return { api, near, far, stride, radius, fadeStart, fadeEnd, active, history, dirty: buffer?.dirty, pixels: buffer?.pixels }
}
