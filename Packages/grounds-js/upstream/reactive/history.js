// GroundsJS, https://github.com/maxliebscher/GroundsJS
// SPDX-FileCopyrightText: 2026 Max Liebscher
// SPDX-License-Identifier: Apache-2.0
import { lattice } from './terrain.js'

const { abs, floor, max, min, round } = Math
const block = 12, area = block * block

// A bounded second ring. Keep full resting samples in recently vacated
// blocks, and just one byte per 3 × 3 cells for distant colour and slope.
// The sparse pages never participate in the hot relaxation loop.
export function makeHistory(n, depth, drawable) {
  const capacity = n * 2, cells = capacity * area
  const samples = new Float32Array(4 * cells), owner = new Int32Array(capacity).fill(-1)
  const ink = drawable ? new Uint8Array(n * n) : null
  const pages = lattice(n / 4, block, null, 1, discard)
  let cursor = 0, refill = 0, remainder = 0, revision = 0, marks = 0

  function erase(key) {
    if (!marks) return
    const x = (key % pages.size) * 4, y = floor(key / pages.size) * 4
    const before = marks
    for (let j = y; j < y + 4; j++) {
      const row = j * n + x
      for (let k = row; k < row + 4; k++) if (ink[k]) { ink[k] = 0; marks-- }
    }
    if (marks !== before) revision++
  }
  function discard(key) {
    const id = pages.data[key] - 1
    if (id >= 0) owner[id] = -1
    erase(key)
  }
  function move(i, j) {
    pages.move(floor(i / block), floor(j / block))
  }
  function allocate(key) {
    const id = cursor
    cursor = (cursor + 1) % capacity
    const old = owner[id]
    if (old >= 0) {
      pages.data[old] = 0
      erase(old)
    }
    owner[id] = key
    pages.data[key] = id + 1
    samples.fill(0, id * area * 4, (id + 1) * area * 4)
    return id
  }
  function save(i, j, data, p) {
    const x = floor(i / block), z = floor(j / block)
    if (abs(x - pages.x) >= pages.size / 2 || abs(z - pages.z) >= pages.size / 2) return
    const key = pages.index(x, z)
    const id = pages.data[key] ? pages.data[key] - 1 : allocate(key)
    const k = 4 * (id * area + i - block * x + (j - block * z) * block)
    samples[k] = data[p + 1]; samples[k + 1] = data[p + 2]
    samples[k + 2] = data[p + 3]; samples[k + 3] = refill
  }
  function read(i, j, data, p) {
    const x = floor(i / block), z = floor(j / block)
    const id = pages.data[pages.index(x, z)] - 1
    if (id < 0) return false
    const k = 4 * (id * area + i - block * x + (j - block * z) * block)
    const amount = max(0, refill - samples[k + 3]), h = samples[k]
    const y = h < 0 ? min(0, h + amount) : max(0, h - amount * 0.44)
    const pack = max(0, samples[k + 1] - amount / depth)
    data[p + 1] = y; data[p + 2] = pack; data[p + 3] = min(max(0, -y), samples[k + 2])
    samples[k] = samples[k + 1] = samples[k + 2] = 0
    return y !== 0 || pack !== 0
  }

  function trace(i, j, delta) {
    if (!ink || i % 3 || j % 3) return
    const x = (i / 3) % n, z = (j / 3) % n
    const k = (z < 0 ? z + n : z) * n + (x < 0 ? x + n : x)
    const value = min(255, max(0, round(-delta / depth * 255)))
    if (ink[k] === value) return
    if (!ink[k]) marks++
    if (!value) marks--
    ink[k] = value; revision++
  }
  function weather(amount) {
    refill += amount
    if (!marks) return false
    remainder += amount * 255 / depth
    if (remainder < 1) return false
    const change = floor(remainder)
    remainder -= change
    // Age the distant marks only when a whole shade has accumulated.
    for (let i = 0; i < ink.length; i++) if (ink[i]) {
      ink[i] = max(0, ink[i] - change)
      if (!ink[i]) marks--
    }
    revision++
    return true
  }
  function clear() {
    pages.data.fill(0); owner.fill(-1); ink?.fill(0)
    refill = remainder = cursor = marks = 0; revision++
  }
  const bytes = samples.byteLength + pages.data.byteLength + owner.byteLength + (ink?.byteLength ?? 0)
  return { move, save, read, trace, weather, clear, bytes, ink, get revision() { return revision } }
}
