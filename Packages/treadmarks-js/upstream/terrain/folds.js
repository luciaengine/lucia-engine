import {
  BufferAttribute, BufferGeometry, InterleavedBuffer, InterleavedBufferAttribute, Mesh, StreamDrawUsage,
} from 'three'
import { bedHeight, containing, sample } from './soil.js'
import { clamp, smooth } from './profiles.js'

// Rigid halves can bridge a hollow, but cannot lie against a lug or wrap a
// bank. Replace a small number of nearby wings with movable vertices. Keep
// the same outline, UVs and colours through the handoff and the shadow pass.
export function folds(bed, group, count, template, surface) {
  const capacity = Math.min(96, count)
  // Four extra samples across the blade prevent a long triangle from
  // bridging an entire tread rib. Keep the narrow return at either edge.
  const sourceCols = 4, rows = template.attributes.position.count / sourceCols
  const cols = 8, wing = rows * cols
  const indices = (rows - 1) * (cols - 1) * 6
  const vertices = wing * 2, stride = 11, span = vertices * stride
  const owner = new Uint16Array(capacity), slot = new Int16Array(count).fill(-1)
  const dirty = new Uint8Array(capacity), ranges = Array.from(dirty, () => ({ start: 0, count: 0 }))
  const data = new Float32Array(span * capacity)
  const index = new Uint16Array(indices * 2 * capacity)
  for (let i = 0, k = 0; i < 2 * capacity; i++) {
    for (let j = 0; j < wing - cols; j++) {
      if (j % cols === cols - 1) continue
      const u = i * wing + j
      index[k++] = u
      index[k++] = u + cols
      index[k++] = u + 1
      index[k++] = u + 1
      index[k++] = u + cols
      index[k++] = u + cols + 1
    }
  }
  const geo = new BufferGeometry()
  const buffer = new InterleavedBuffer(data, stride).setUsage(StreamDrawUsage)
  geo.setAttribute('position', new InterleavedBufferAttribute(buffer, 3, 0))
  geo.setAttribute('normal', new InterleavedBufferAttribute(buffer, 3, 3))
  geo.setAttribute('color', new InterleavedBufferAttribute(buffer, 3, 6))
  geo.setAttribute('uv', new InterleavedBufferAttribute(buffer, 2, 9))
  geo.setIndex(new BufferAttribute(index, 1))
  // No blade has claimed a slot yet. Three's default count is Infinity.
  geo.setDrawRange(0, 0)
  const mesh = new Mesh(geo, new bed.InstanceMaterial({
    ...surface, vertexColors: true, roughness: .78 - .348 * bed.wetness,
  }))
  mesh.name = 'Pressed leaves'
  mesh.frustumCulled = mesh.visible = false
  mesh.castShadow = mesh.receiveShadow = true
  mesh.onAfterRender = () => { buffer.clearUpdateRanges(); dirty.fill(0) }
  group.add(mesh)
  let used = 0, changed = false

  function claim(id, wanted) {
    let n = slot[id]
    if (wanted && n < 0 && used < capacity) {
      n = slot[id] = used++
      owner[n] = id
      dirty[n] = 1
      changed = true
    } else if (!wanted && n >= 0) {
      // Compact only the vacated slot so a new flight leaves no ghost.
      slot[id] = -1
      if (n < --used) {
        owner[n] = owner[used]
        slot[owner[n]] = n
        data.copyWithin(n * span, used * span, (used + 1) * span)
        dirty[n] = 1
      }
      dirty[used] = 0
      changed = true
      return -1
    }
    return n
  }

  function seat(start, id, source, m, flat, pile, right) {
    const pos = source.geometry.attributes.position.array
    const rgb = source.instanceColor.array, uv = source.geometry.attributes.uv.array
    let edit = false
    for (let i = 0, k = start; i < wing; i++, k += stride) {
      const col = i % cols, row = Math.floor(i / cols)
      const lane = right ? (col === 7 ? 3 : col / 3) : (col === 0 ? 0 : 1 + (col - 1) / 3)
      const whole = Math.min(2, Math.floor(lane)), t = lane - whole
      const a = row * sourceCols + whole, j = a * 3
      const u = pos[j] + t * (pos[j + 3] - pos[j])
      const v = pos[j + 1] + t * (pos[j + 4] - pos[j + 1])
      const w = pos[j + 2] + t * (pos[j + 5] - pos[j + 2])
      const x = Math.fround(m[12] + m[0] * u + m[4] * v + m[8] * w)
      const z = Math.fround(m[14] + m[2] * u + m[6] * v + m[10] * w)
      const rest = m[13] + m[1] * u + m[5] * v + m[9] * w
      const wx = x + bed.origin.x, wz = z + bed.origin.z
      const g = containing(bed, wx, wz)
      const ground = g ? bedHeight(g, wx, wz) : rest
      const pressure = g ? sample(g, g.pressure, wx, wz) : 0
      const pressed = Math.max(flat, smooth(.02, .38, pressure))
      const support = pile * (1 - pressed)
      const fold = clamp(rest - ground - support, 0, .0043) * (.76 - .67 * pressed)
      const y = Math.fround(ground + .00057 + Math.min(.006, support + fold))
      const texU = Math.fround(uv[2 * a] + t * (uv[2 * a + 2] - uv[2 * a]))
      const texV = uv[2 * a + 1]
      if (data[k] !== x || data[k + 1] !== y || data[k + 2] !== z || data[k + 6] !== rgb[id * 3] ||
        data[k + 9] !== texU || data[k + 10] !== texV) edit = true
      data[k] = x
      data[k + 1] = y
      data[k + 2] = z
      data[k + 6] = rgb[id * 3]
      data[k + 7] = rgb[id * 3 + 1]
      data[k + 8] = rgb[id * 3 + 2]
      data[k + 9] = texU
      data[k + 10] = texV
    }
    return edit
  }

  function shape(n, id, left, right, a, b, flat, pile) {
    const start = n * span
    const l = seat(start, id, left, a, flat, pile, false)
    const r = seat(start + wing * stride, id, right, b, flat, pile, true)
    if (!l && !r) return
    dirty[n] = 1
    changed = true
    for (let k = start; k < start + span; k += stride) data[k + 3] = data[k + 4] = data[k + 5] = 0
    const first = n * indices * 2
    for (let t = first; t < first + indices * 2; t += 3) {
      const h = index[t] * stride, i = index[t + 1] * stride, j = index[t + 2] * stride
      const ax = data[i] - data[h], ay = data[i + 1] - data[h + 1], az = data[i + 2] - data[h + 2]
      const bx = data[j] - data[h], by = data[j + 1] - data[h + 1], bz = data[j + 2] - data[h + 2]
      for (let c = 0; c < 3; c++) {
        const k = index[t + c] * stride
        data[k + 3] += ay * bz - az * by
        data[k + 4] += az * bx - ax * bz
        data[k + 5] += ax * by - ay * bx
      }
    }
    for (let k = start + 3; k < start + span; k += stride) {
      const size = Math.sqrt(data[k] ** 2 + data[k + 1] ** 2 + data[k + 2] ** 2)
      if (!size) data[k + 1] = 1
      else { data[k] /= size; data[k + 1] /= size; data[k + 2] /= size }
    }
  }

  function flush() {
    if (!changed) return 0
    changed = false
    mesh.visible = used > 0
    geo.setDrawRange(0, used * indices * 2)
    const list = buffer.updateRanges
    list.length = 0
    let bytes = 0
    for (let i = 0; i < used;) {
      if (!dirty[i]) { i++; continue }
      const start = i
      while (i < used && dirty[i]) i++
      const range = ranges[list.length]
      range.start = start * span
      range.count = (i - start) * span
      bytes += range.count * 4
      list.push(range)
    }
    if (bytes) buffer.needsUpdate = true
    return bytes
  }

  return {
    claim, shape, flush,
    reset() { slot.fill(-1); dirty.fill(0); used = 0; changed = true },
    bytes: owner.byteLength + slot.byteLength + dirty.byteLength + data.byteLength + index.byteLength,
    dispose() { mesh.removeFromParent(); geo.dispose(); mesh.material.dispose() },
  }
}
