import {
  BufferAttribute, BufferGeometry, InterleavedBuffer, InterleavedBufferAttribute, Mesh, StreamDrawUsage,
} from 'three'
import { looseFraction, tile, tileArea, vertexHeight } from './soil.js'
import { clamp, smooth } from './profiles.js'
import { fringe } from './pools.js'

// A tile occupies a contiguous vertex block. Scrolling recycles strips of
// blocks, so a world-space vertex in the overlap keeps its GPU address.
function block(g, x, z) {
  return ((z + g.ringZ) % g.rows) * g.tiles + (x + g.ringX) % g.tiles
}

function vertex(g, i, j) {
  return g.start + block(g, i >> 3, j >> 3) * tileArea + (j % tile) * tile + i % tile
}

function corner(g, i, j) {
  if (g.coarse && (i === 0 || j === 0 || i === g.n || j === g.m) && i % 3 === 0 && j % 3 === 0)
    return vertex(g.coarse, g.parentX + i / 3, g.parentZ + j / 3)
  return vertex(g, i, j)
}

function triangle(indices, k, a, b, c) {
  indices[k] = a
  indices[k + 1] = b
  indices[k + 2] = c
}

// Each visible tile of quads has one packed index block. Keep extra seam
// triangles at the end so moving the hole never shifts the following rows.
function fan(indices, k, tail, anchor, a, b, c, d) {
  triangle(indices, k, anchor, a, b)
  triangle(indices, tail, anchor, b, c)
  triangle(indices, tail + 3, anchor, c, d)
  return tail + 6
}

const indexBlock = tileArea * 6
function topology(g, child, index, start) {
  const count = (g.n * g.m - (child ? child.n * child.m / 9 : 0)) / tileArea
  const length = count * indexBlock + (child ? 4 * (child.n + child.m) : 0)
  const slots = new Int32Array(g.dirty.length).fill(-1)
  const boundary = new Uint8Array(count), spare = new Uint32Array(count)
  const changed = new Uint8Array(count + (child ? 1 : 0))
  let free = count
  for (let t = 0; t < count; t++) spare[t] = count - 1 - t

  function join() {
    const x0 = child ? child.parentX : -2, z0 = child ? child.parentZ : -2
    const x1 = x0 + (child ? child.n / 3 : 0), z1 = z0 + (child ? child.m / 3 : 0)
    const indices = index.array
    let tail = start + count * indexBlock
    // Nested windows align with whole 8x8 tiles. Free departing blocks
    // before assigning the entering strips, even on a diagonal jump.
    for (let z = 0; z < g.rows; z++) for (let x = 0; x < g.tiles; x++) {
      if (x * tile < g.n && z * tile < g.m &&
        !(x * tile >= x0 && x * tile < x1 && z * tile >= z0 && z * tile < z1)) continue
      const t = block(g, x, z)
      if (slots[t] >= 0) {
        spare[free++] = slots[t]
        slots[t] = -1
      }
    }
    for (let y = 0; y < g.m; y += tile) for (let x = 0; x < g.n; x += tile) {
      if (x >= x0 && x < x1 && y >= z0 && y < z1) continue
      const t = block(g, x >> 3, y >> 3)
      const edge = (g.coarse && (!x || !y || x + tile === g.n || y + tile === g.m)) ||
        (y >= z0 && y < z1 && (x + tile === x0 || x === x1)) ||
        (x >= x0 && x < x1 && (y + tile === z0 || y === z1))
      if (slots[t] < 0) slots[t] = spare[--free]
      else if (!edge && !boundary[slots[t]]) continue
      const slot = slots[t]
      changed[slot] = 1
      boundary[slot] = edge ? 1 : 0
      let k = start + slot * indexBlock
      for (let j = y; j < y + tile; j++) for (let i = x; i < x + tile; i++, k += 6) {
        const row = j >= z0 && j < z1, col = i >= x0 && i < x1
        const a = corner(g, i, j), b = corner(g, i, j + 1)
        const c = corner(g, i + 1, j + 1), d = corner(g, i + 1, j)
        if (row && i === x1)
          tail = fan(indices, k, tail, d, a, vertex(child, child.n, (j - z0) * 3 + 1),
            vertex(child, child.n, (j - z0) * 3 + 2), b)
        else if (col && j === z1)
          tail = fan(indices, k, tail, b, d, vertex(child, (i - x0) * 3 + 2, child.m),
            vertex(child, (i - x0) * 3 + 1, child.m), a)
        else triangle(indices, k, a, b, d)
        if (row && i + 1 === x0)
          tail = fan(indices, k + 3, tail, b, c, vertex(child, 0, (j - z0) * 3 + 2),
            vertex(child, 0, (j - z0) * 3 + 1), d)
        else if (col && j + 1 === z0)
          tail = fan(indices, k + 3, tail, d, b, vertex(child, (i - x0) * 3 + 1, 0),
            vertex(child, (i - x0) * 3 + 2, 0), c)
        else triangle(indices, k + 3, b, c, d)
      }
    }
    if (child) changed[count] = 1
    g.joins = false
  }

  function publish(pool) {
    for (let i = 0; i < changed.length;) {
      if (!changed[i]) { i++; continue }
      const range = pool[index.updateRanges.length]
      range.start = start + i * indexBlock
      do i++; while (i < changed.length && changed[i])
      range.count = start + (i > count ? length : i * indexBlock) - range.start
      index.updateRanges.push(range)
    }
  }

  return { length, join, changed, publish, bytes: slots.byteLength + boundary.byteLength + spare.byteLength + changed.byteLength }
}

// A changing parent can move the stitched edge even when a contact missed
// the fine grid. Invalidate the affected edge and its normal halo only.
function edges(g) {
  const parent = g.coarse
  if (!parent) return
  const { tiles, rows } = g
  for (let j = 0; j < rows; j++) for (let i = 0; i < tiles; i++) {
    if (i > 1 && j > 1 && i < tiles - 2 && j < rows - 2) continue
    const l = g.parentX + Math.floor(i * tile / 3), r = l + 3
    const b = g.parentZ + Math.floor(j * tile / 3), t = b + 3
    for (let z = b >> 3; z <= t >> 3; z++) for (let x = l >> 3; x <= r >> 3; x++) {
      const p = z * parent.tiles + x
      if (!(parent.dirty[p] & 1)) continue
      const box = parent.bounds[p]
      if (x * tile + (box & 15) > r || x * tile + ((box >> 8) & 15) < l ||
        z * tile + ((box >> 4) & 15) > t || z * tile + (box >> 12) < b) continue
      g.dirty[j * tiles + i] |= 1
      g.bounds[j * tiles + i] = 0x7700
    }
  }
}

function heights(g, from = 0, to = g.dirty.length) {
  const { n, m, w, tiles, top } = g
  for (let t = from; t < to; t++) {
    if (!(g.dirty[t] & 1)) continue
    const x = t % tiles * tile, z = Math.floor(t / tiles) * tile, box = g.bounds[t]
    const i0 = x + (box & 15), j0 = z + ((box >> 4) & 15)
    const i1 = Math.min(n, x + ((box >> 8) & 15)), j1 = Math.min(m, z + (box >> 12))
    for (let j = j0; j <= j1; j++) for (let i = i0; i <= i1; i++)
      top[j * w + i] = vertexHeight(g, i, j, true, true)
  }
}

// The shore is where the filtered solid and liquid surfaces meet.
// Use their exact difference at seams, including the parent blend.
// Inside a level the common base cancels, leaving just the water kernel.
function waterDepth(g, i, j, k) {
  const { w, liquid } = g
  if (Math.min(i, j, g.n - i, g.m - j) < tile && (!g.basin || g.coarse && !g.coarse.basin))
    return Math.max(0, vertexHeight(g, i, j, true) - vertexHeight(g, i, j, false))
  if (g.basin) {
    if (liquid[k] > 0) return liquid[k]
    // Continue the water table up the wall, including the first
    // uncompressed samples at the boundary of a catchment.
    const film = g.offset[k] < -.00045 && g.pressure[k] > .035 ? g.fringe[k] : 0
    let head = g.top[k] - (255 - film) * (fringe / 255)
    if (i && liquid[k - 1]) head = Math.max(head, g.top[k - 1])
    if (i < g.n && liquid[k + 1]) head = Math.max(head, g.top[k + 1])
    if (j && liquid[k - w]) head = Math.max(head, g.top[k - w])
    if (j < g.m && liquid[k + w]) head = Math.max(head, g.top[k + w])
    return Math.min(0, head - g.top[k])
  }
  const cross = liquid[k - 1] + liquid[k + 1] + liquid[k - w] + liquid[k + w]
  if (!g.wideFilter || g.step >= .009) return .61 * liquid[k] + .0975 * cross
  const corners = liquid[k - w - 1] + liquid[k - w + 1] + liquid[k + w - 1] + liquid[k + w + 1]
  return .25 * liquid[k] + .125 * cross + .0625 * corners
}

function buildTile(bed, g, t, data, blockIndex, stride) {
  const { n, m, w, tiles, step, top, liquid, offset, pressure, damage, crust } = g
  const tx = t % tiles * tile, tz = Math.floor(t / tiles) * tile, box = g.bounds[t]
  const i0 = tx + (box & 15), j0 = tz + ((box >> 4) & 15)
  const i1 = Math.min(n, tx + ((box >> 8) & 15)), j1 = Math.min(m, tz + (box >> 12))
  const start = (blockIndex * tileArea + i0 - tx) * stride
  let first = tileArea, last = -1, left = i1, right = i0
  for (let j = j0; j <= j1; j++) {
    let v = start + (j - tz) * tile * stride
    for (let i = i0, k = j * w + i; i <= i1; i++, k++, v += stride) {
      const x = g.x - bed.origin.x + i * step, z = g.z - bed.origin.z + j * step
      const a = i ? top[k - 1] : top[k], b = i < n ? top[k + 1] : top[k]
      const c = j ? top[k - w] : top[k], d = j < m ? top[k + w] : top[k]
      const ny = 2 * step, nx = a - b, nz = c - d
      const q = 1 / Math.sqrt(nx * nx + ny * ny + nz * nz)
      const depth = -offset[k] / bed.sink
      // Keep the public support normal on the free surface. The two
      // additional clay slopes describe the underlying filtered solid.
      // In particular a level pool must not round off its vertical bank.
      let sx = nx, sz = nz, bend = .25 * (a + b + c + d) - top[k]
      if (g.basin && i && i < n && j && j < m) {
        sx -= liquid[k - 1] - liquid[k + 1]
        sz -= liquid[k - w] - liquid[k + w]
        bend += liquid[k] - .25 * (liquid[k - 1] + liquid[k + 1] + liquid[k - w] + liquid[k + w])
      }
      const curve = bend / step
      const open = bed.kind === 'mud' ? 1 - .203 * clamp(curve * 1.43) - .226 * clamp(depth) :
        g.snow ? 1 - .168 * clamp(curve * 1.48) - .242 * clamp(depth) :
        1 - .39 * clamp(curve * 1.74) - .29 * clamp(depth)
      // Snow scatters light around and through overlapping fragments.
      const shadow = .008 * (g.clodShade?.[k] ?? 0)
      const occlusion = open / (1 + .009 * (g.shade?.[k] ?? 0) + (g.snow ? Math.min(.14, shadow) : shadow))
      const water = !liquid ? 0 : bed.kind === 'mud' ? waterDepth(g, i, j, k) :
        smooth(.00145, .0057, step < .009 && i && i < n && j && j < m ?
          .48 * liquid[k] + .13 * (liquid[k - 1] + liquid[k + 1] + liquid[k - w] + liquid[k + w]) : liquid[k])
      // The rectangular normal halo is conservative. Trim unchanged ends
      // and skip whole blocks after the data is rounded for the GPU.
      if ((!bed.external || data[v + stride - 2] === (g.retained?.[k] ?? 0)) &&
        data[v + 1] === top[k] && data[v + 6] === Math.fround(pressure[k]) && data[v + 11] === Math.fround(damage[k]) &&
        data[v + 7] === Math.fround(depth) && data[v + 8] === Math.fround(water) &&
        data[v + 3] === Math.fround(nx * q) && data[v + 4] === Math.fround(ny * q) &&
        data[v + 5] === Math.fround(nz * q) && data[v + 9] === Math.fround(occlusion) &&
        (!bed.pools || data[v + 14] === Math.fround(sx / ny) && data[v + 15] === Math.fround(sz / ny)) &&
        data[v] === Math.fround(x) && data[v + 2] === Math.fround(z) && data[v + 12] === crust[k]) continue
      last = (j - tz) * tile + i - tx
      if (first === tileArea) first = last
      if (bed.onReliefChange) {
        left = Math.min(left, i)
        right = Math.max(right, i)
      }
      data[v] = x
      data[v + 1] = top[k]
      data[v + 2] = z
      data[v + 3] = nx * q
      data[v + 4] = ny * q
      data[v + 5] = nz * q
      data[v + 6] = pressure[k]
      data[v + 7] = depth
      data[v + 8] = water
      data[v + 9] = occlusion
      data[v + 10] = smooth(.79, 1.16, -offset[k] / bed.cover + crust[k] * .32)
      data[v + 11] = damage[k]
      data[v + 12] = crust[k]
      const moisture = bed.kind === 'mud' ? smooth(.00021, .0036, water) : data[v + 8]
      data[v + 13] = clamp(pressure[k] * bed.wetness + moisture)
      if (bed.pools) { data[v + 14] = sx / ny; data[v + 15] = sz / ny }
      if (bed.external) {
        data[v + stride - 2] = g.retained?.[k] ?? 0
        data[v + stride - 1] = looseFraction(bed, offset[k], pressure[k], damage[k])
      }
    }
  }
  // Bit 2 tracks raw debris coverage, including changes hidden by the
  // material's occlusion cap. Only vertex differences need a mesh upload.
  if (bed.onReliefChange) {
    if (g.dirty[t] & 2) bed.onReliefChange(g.x + i0 * step, g.z + j0 * step, g.x + i1 * step, g.z + j1 * step, step)
    else if (last >= 0) bed.onReliefChange(g.x + left * step, g.z + (tz + Math.floor(first / tile)) * step,
      g.x + right * step, g.z + (tz + Math.floor(last / tile)) * step, step)
  }
  if (last < 0) return 0
  return first | ((last + 1) << 8)
}

export function * createReliefMesh(bed, material) {
  const { levels } = bed
  let count = 0, faces = 0
  for (let l = 0; l < levels.length; l++) {
    const g = levels[l]
    g.start = count * tileArea
    count += g.dirty.length
    faces += g.n * g.m
    if (l > 0) {
      const child = levels[l - 1]
      faces += 2 * (child.n + child.m) / 3 - child.n * child.m / 9
    }
  }
  // Signed height already lives in tmBed.y in units of -bed.sink.
  // Two extra channels keep external snow vertices within one 64-byte line.
  const stride = (bed.pools ? 16 : 14) + (bed.external ? 2 : 0)
  const data = new Float32Array(count * tileArea * stride)
  // DynamicDrawUsage would force a full update in Three's common renderer
  // on quiet frames. Stream usage keeps the version and range checks.
  const buffer = new InterleavedBuffer(data, stride).setUsage(StreamDrawUsage)
  const index = new BufferAttribute(new Uint32Array(6 * faces), 1)
  const geometry = new BufferGeometry()
  geometry.setIndex(index)
  geometry.setAttribute('position', new InterleavedBufferAttribute(buffer, 3, 0))
  geometry.setAttribute('normal', new InterleavedBufferAttribute(buffer, 3, 3))
  geometry.setAttribute('tmBed', new InterleavedBufferAttribute(buffer, 4, 6))
  geometry.setAttribute('groundState', new InterleavedBufferAttribute(buffer, 4, 10))
  if (bed.external) geometry.setAttribute('tmContact', new InterleavedBufferAttribute(buffer, 2, stride - 2))
  if (bed.pools) geometry.setAttribute('tmClay', new InterleavedBufferAttribute(buffer, 2, 14))
  const mesh = new Mesh(geometry, material)
  mesh.name = 'Treadmarks relief'
  mesh.frustumCulled = false
  mesh.castShadow = mesh.receiveShadow = true
  mesh.onAfterRender = () => { buffer.clearUpdateRanges(); index.clearUpdateRanges() }
  const pending = new Uint16Array(count)
  const pool = () => Array.from({ length: count }, () => ({ start: 0, count: 0 }))
  const ranges = pool(), indexRanges = pool(), sections = []
  let offset = 0, tileBytes = pending.byteLength
  for (let l = 0; l < levels.length; l++) {
    const g = levels[l]
    g.top = new Float32Array(g.base.length)
    yield
    const section = topology(g, levels[l - 1], index, offset)
    sections.push(section)
    tileBytes += section.bytes
    offset += section.length
  }
  // The first publication writes every vertex. Later ones follow the contacts.
  function * publish() {
    for (let l = levels.length - 2; l >= 0; l--) edges(levels[l])
    for (let l = 0; l < levels.length; l++) if (levels[l].joins) { sections[l].join(); yield }
    bed.stats.uploadBytes = index.array.byteLength
    bed.stats.changedTiles = 0
    index.needsUpdate = true
    bed.reindex = false
    for (let l = levels.length - 1; l >= 0; l--) {
      const g = levels[l]
      for (let t = 0; t < g.dirty.length; t += g.tiles) {
        heights(g, t, t + g.tiles)
        yield
      }
      for (let t = 0; t < g.dirty.length; t++) {
        const k = g.start / tileArea + block(g, t % g.tiles, Math.floor(t / g.tiles))
        const range = buildTile(bed, g, t, data, k, stride)
        g.dirty[t] = 0
        if (t % 24 === 23) yield
        if (!range) continue
        pending[k] = range
        bed.stats.uploadBytes += ((range >> 8) - (range & 255)) * stride * 4
        bed.stats.changedTiles++
      }
    }
    buffer.updateRanges.length = 0
    buffer.needsUpdate = true
  }
  function sync() {
    const { stats } = bed
    stats.changedTiles = 0
    stats.uploadBytes = 0
    if (bed.reindex) {
      const consumed = index.updateRanges.length === 0
      index.updateRanges.length = 0
      for (let l = 0; l < levels.length; l++) {
        const section = sections[l]
        if (consumed) section.changed.fill(0)
        if (levels[l].joins) section.join()
        section.publish(indexRanges)
      }
      index.needsUpdate = true
      for (let j = 0; j < index.updateRanges.length; j++)
        stats.uploadBytes += index.updateRanges[j].count * 4
      bed.reindex = false
    }
    const updates = buffer.updateRanges
    if (updates.length === 0) pending.fill(0)
    for (let l = levels.length - 2; l >= 0; l--) edges(levels[l])
    for (let l = levels.length - 1; l >= 0; l--) {
      const g = levels[l]
      heights(g)
      for (let t = 0; t < g.dirty.length; t++) {
        if (!g.dirty[t]) continue
        const k = g.start / tileArea + block(g, t % g.tiles, Math.floor(t / g.tiles))
        const range = buildTile(bed, g, t, data, k, stride)
        g.dirty[t] = 0
        if (!range) continue
        const prev = pending[k]
        pending[k] = prev ? Math.min(prev & 255, range & 255) | Math.max(prev & 0xff00, range & 0xff00) : range
        stats.changedTiles++
      }
    }
    if (!stats.changedTiles) return
    // Preserve unconsumed ranges across multiple simulation steps per draw.
    updates.length = 0
    for (let i = 0; i < count;) {
      if (!pending[i]) { i++; continue }
      const start = i * tileArea + (pending[i] & 255)
      // Join adjacent dirty blocks across at most one row of padding.
      // Never bridge a clean tile, even with many simultaneous contacts.
      while (pending[i + 1] && tileArea - (pending[i] >> 8) + (pending[i + 1] & 255) <= tile) i++
      const end = i * tileArea + (pending[i] >> 8)
      i++
      const range = ranges[updates.length]
      range.start = start * stride
      range.count = (end - start) * stride
      stats.uploadBytes += range.count * 4
      updates.push(range)
    }
    if (bed.batch?.write(updates)) {
      updates.length = 0
      return
    }
    buffer.needsUpdate = true
  }
  let done = false
  try { yield * publish(); done = true } finally { if (!done) geometry.dispose() }
  return { mesh, sync, publish, buffer, index, tileBytes }
}
