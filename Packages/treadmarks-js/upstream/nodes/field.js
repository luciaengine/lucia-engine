import { DataTexture, LinearFilter, Vector2 } from 'three/webgpu'
import { imprintFromContact, imprintRegion, mudLife } from '../imprints.js'
import { regionWriter } from './upload.js'

// A page spans 16 bilinear intervals. Duplicate its last sample on the next
// page so that every filtered lookup uses four texels with the SAME clock.
// One linear RGBA8 texture contains dents | film, then one clock per page.
export const stride = 16, side = stride + 1
const period = 2 ** 24

function scratchTile(x, z) {
  const pixels = new Uint8Array(side * side * 4)
  return { x, z, pixels, words: new Uint32Array(pixels.buffer) }
}

function historyRecord() {
  // Shape every history slot during construction, before the first tick.
  return imprintFromContact({}, {
    u: 0, v: 0, ax: 0, az: 0, bx: 0, bz: 0,
    born: 0, x0: 0, z0: 0, x1: 0, z1: 0,
  })
}

function remember(out, mark, time) {
  out.born = time - mark.age
  out.u = mark.u
  out.v = mark.v
  out.ax = mark.ax
  out.az = mark.az
  out.bx = mark.bx
  out.bz = mark.bz
  out.side = mark.side
  out.pressure = mark.pressure
  out.water = mark.water
  out.mud = mark.mud
  out.snow = mark.snow
  out.leaves = mark.leaves ?? 0
  out.heel = mark.heel
  out.breadth = mark.breadth
  out.tyre = mark.tyre
  out.pitch = mark.pitch
  out.length = mark.length
  out.profile = mark.profile
  out.wheelId = mark.wheelId
  out.sector = mark.sector
  out.reverse = mark.reverse
}

export function createImprintField({ x = 0, z = 0, edge = 258, rate = 64, traceDuration = 60, capacity = 256 } = {}) {
  if (!Number.isSafeInteger(edge) || edge < 3 || !Number.isSafeInteger(capacity) || capacity < 1 ||
      !(rate > 0 && traceDuration > 0 && traceDuration < period) || !Number.isFinite(rate + x + z + traceDuration))
    throw RangeError('Expected finite tile coordinates, positive rate, duration and capacity, and an edge including two border pixels')

  const blocks = Math.ceil((edge - 1) / stride), span = blocks * side
  const width = span * 2, height = span + blocks
  const pixels = new Uint8Array(width * height * 4), words = new Uint32Array(pixels.buffer)
  const texture = new DataTexture(pixels, width, height)
  texture.magFilter = texture.minFilter = LinearFilter
  texture.source.dataReady = false // allocate zero-initialized storage without uploading a blank atlas
  texture.needsUpdate = true
  const clock = new Vector2()
  const dents = scratchTile(x, z), film = scratchTile(x, z)
  const marks = Array.from({ length: capacity }, historyRecord)
  const projected = historyRecord(), flags = new Uint8Array(blocks * blocks), filled = new Uint8Array(flags.length)
  const queue = new Uint32Array(flags.length)
  const stats = { writes: 0, bytes: 0, pages: 0 }
  let now = 0, count = 0, head = 0, pending = 0, owner, writer, disposed = false

  function enqueue(i) {
    if (flags[i]) return
    flags[i] = 1
    queue[pending++] = i
  }
  function invalidate(mark) {
    for (let j = mark.z0; j <= mark.z1; j++)
      for (let i = mark.x0; i <= mark.x1; i++) enqueue(j * blocks + i)
  }

  function stamp(mark) {
    if (disposed || !(mark.age >= 0)) return false
    const hasFilm = mark.water > 0 || mark.mud > 0 || mark.snow > 0 || mark.leaves > 0
    if (!(hasFilm && mark.age < mudLife) && !(mark.pressure > 0 && mark.age < traceDuration)) return false
    const { u, v, ax, az, bx, bz, tyre } = mark
    if (!Number.isFinite(u + v + ax + az + bx + bz) || (tyre && !(mark.pitch > 0 && mark.breadth > 0 && mark.length > 0)))
      throw RangeError('Expected an imprint chart and valid tread dimensions')
    // Invert the two chart rows to bound the actual tread and its displaced
    // lip. Clamp to the classic kernel's window even for a singular chart.
    const across = tyre ? mark.breadth + .055 : .12
    const forward = tyre ? mark.length + .055 : .207
    const det = Math.abs(ax * bz - az * bx), reach = tyre ? .46 : .332
    const rx = det ? (Math.abs(bz) * across + Math.abs(az) * forward) / det : Infinity
    const rz = det ? (Math.abs(bx) * across + Math.abs(ax) * forward) / det : Infinity
    // imprintTile rounds the finite search window outwards BEFORE its
    // half-pixel centre offset. The first and last samples can lie outside
    // the nominal reach on a compressed chart or an oversized tread.
    const left = Math.max(Math.floor((u - x - reach) * rate), (u - x - rx) * rate + .5)
    const top = Math.max(Math.floor((v - z - reach) * rate), (v - z - rz) * rate + .5)
    const right = Math.min(Math.ceil((u - x + reach) * rate), (u - x + rx) * rate + .5)
    const bottom = Math.min(Math.ceil((v - z + reach) * rate), (v - z + rz) * rate + .5)
    if (right < 0 || bottom < 0 || left > edge - 1 || top > edge - 1) return false
    const record = marks[head]
    if (count < capacity) ++count
    else if (now - record.born < Math.max(mudLife, traceDuration)) invalidate(record)
    head = (head + 1) % capacity
    remember(record, mark, now)
    record.x0 = Math.max(0, Math.ceil(left / stride) - 1)
    record.z0 = Math.max(0, Math.ceil(top / stride) - 1)
    record.x1 = Math.min(blocks - 1, Math.floor(right / stride))
    record.z1 = Math.min(blocks - 1, Math.floor(bottom / stride))
    invalidate(record)
    return true
  }

  // The optional mapping is the same two-row chart as imprintFromContact.
  // For a flat XZ chart the stream's world frame supplies all six scalars.
  function contact(hit, chart) {
    if (hit.submerged) return false
    projected.u = chart ? chart.u : hit.position.x
    projected.v = chart ? chart.v : hit.position.z
    projected.ax = chart ? chart.ax : hit.right.x
    projected.az = chart ? chart.az : hit.right.z
    projected.bx = chart ? chart.bx : hit.forward.x
    projected.bz = chart ? chart.bz : hit.forward.z
    return stamp(imprintFromContact(hit, projected))
  }

  function update(dt) {
    if (!Number.isFinite(dt) || dt < 0) throw RangeError('Invalid time step')
    now += dt
    if (now >= period) {
      // Rebase after 194 days. Previously expired pixels must not reappear.
      const offset = now - now % period
      now -= offset
      for (let i = 0; i < count; ++i) marks[i].born -= offset
      for (let i = 0; i < filled.length; ++i) if (filled[i]) enqueue(i)
    }
    clock.set(Math.floor(now / 256), now % 256)
  }

  function write(x, y, w, h) {
    writer.write(x, y, w, h)
    stats.writes++
    stats.bytes += w * h * 4
  }

  // Compare whole RGBA words before issuing a bounded subimage. A repeated
  // strike with identical bytes or a page outside the sole costs no transfer.
  function publish(tile, x, y) {
    let x0 = side, y0 = side, x1 = -1, y1 = -1, nonzero = 0
    for (let j = 0, k = 0; j < side; ++j) {
      let dest = (y + j) * width + x
      for (let i = 0; i < side; ++i, ++k, ++dest) {
        const word = tile.words[k]
        nonzero |= word
        if (words[dest] === word) continue
        words[dest] = word
        x0 = Math.min(i, x0)
        x1 = Math.max(i, x1)
        y0 = Math.min(j, y0)
        y1 = j
      }
    }
    if (x1 >= 0) write(x + x0, y + y0, x1 - x0 + 1, y1 - y0 + 1)
    return nonzero
  }

  function paint(index) {
    const col = index % blocks, row = Math.floor(index / blocks)
    const firstX = col * stride, firstZ = row * stride
    dents.words.fill(0)
    film.words.fill(0)
    for (let n = 0; n < count; ++n) {
      const mark = marks[(head + capacity - count + n) % capacity]
      if (col < mark.x0 || col > mark.x1 || row < mark.z0 || row > mark.z1) continue
      mark.age = now - mark.born
      if (mark.pressure > 0) imprintRegion(dents, mark, false, side, rate, traceDuration, firstX, firstZ)
      if (mark.water || mark.mud || mark.snow || mark.leaves) imprintRegion(film, mark, true, side, rate, traceDuration, firstX, firstZ)
    }
    const a = publish(dents, col * side, row * side)
    const b = publish(film, span + col * side, row * side)
    filled[index] = (a | b) === 0 ? 0 : 1
    if (filled[index]) {
      const k = (span + row) * width + col
      const old = words[k], ticks = Math.floor(now * 256)
      pixels[k * 4] = ticks >>> 24
      pixels[k * 4 + 1] = ticks >>> 16
      pixels[k * 4 + 2] = ticks >>> 8
      pixels[k * 4 + 3] = ticks
      if (words[k] !== old) write(col, span + row, 1, 1)
    }
  }

  function flush(renderer) {
    if (disposed) throw Error('Imprint field disposed')
    if (owner && owner !== renderer) throw Error('Use one renderer per imprint field')
    if (!writer) {
      writer = regionWriter(renderer, texture)
      owner = renderer
    }
    stats.writes = stats.bytes = stats.pages = 0
    if (!pending) return stats
    writer.begin()
    try {
      for (let i = 0; i < pending; ++i) {
        const index = queue[i]
        paint(index)
        flags[index] = 0
      }
      stats.pages = pending
      pending = 0
    } finally { writer.end() }
    return stats
  }

  function clear() {
    count = head = 0
    for (let i = 0; i < filled.length; ++i) if (filled[i]) enqueue(i)
    now = 0
    clock.set(0, 0)
  }

  function dispose() {
    if (disposed) return
    disposed = true
    texture.dispose()
    owner = writer = null
  }

  return { x, z, edge, rate, traceDuration, texture, clock, stats, stamp, contact, update, flush, clear, dispose }
}
