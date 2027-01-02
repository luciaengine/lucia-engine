import { ClampToEdgeWrapping, DataTexture, LinearFilter, RepeatWrapping, Vector2 } from 'three'
import { regionWriter } from './nodes/upload.js'
import { roadTread, treadHeight } from './terrain/tread.js'
import { clamp, grain, hash, smooth } from './terrain/profiles.js'

// What contact leaves on ground too hard to dent. Each texel of one linear
// RGBA8 map holds four shares: rubber, soil, water and scratch. All of them
// follow from the same quantity, the distance that a point of the tread slides
// over a point of the ground. A rolling tyre slides almost nowhere and prints
// what it carries. A locked, spinning or turning one drags its blocks along and
// wears off on the way, so its lanes, curves and smears need no special case.

const bins = 96, phases = 64
// Rubber softens while it slides. A skid starts faint and gains over this path.
const warmUp = .34, coolDown = .7
// Metres of sliding under full load that cover a point to 63 per cent.
const wear = .036

const treads = new Map()
function treadTable(kind) {
  let table = treads.get(kind)
  if (table) return table
  table = new Float32Array(bins * phases)
  for (let i = 0; i < bins; i++) {
    const u = (i + .5) / bins * 2 - 1
    for (let j = 0; j < phases; j++) {
      const t = (j + .5) / phases
      let h = 1
      // Only the tops of the blocks reach a hard floor.
      if (kind === 'truck') h = smooth(.0118, .0158, treadHeight(u, t))
      else if (kind === 'road') h = smooth(.55, .9, roadTread(u, t))
      table[i * phases + j] = h
    }
  }
  treads.set(kind, table)
  return table
}

/**
 * Marks on a hard surface, for any receiver that can map itself to a plane.
 * `x` and `z` are the centre of the covered rectangle in metres.
 */
export function createSurfaceMarks({
  x = 0, z = 0, width = 3.6, length = 3.6, cell = .0025, contacts = 4, seed = 1,
  drying = 14, fading = 180, rubber = 1, loop = 0, history = 6000,
} = {}) {
  const w = Math.round(width / cell), h = Math.round(length / cell)
  if (!(cell > 0 && w > 1 && h > 1 && w * h <= 2 ** 24 && Number.isFinite(x + z)))
    throw RangeError('Expected a finite rectangle with at most 16 million cells')
  if (!(drying > 0 && fading > 0 && rubber >= 0 && Number.isInteger(contacts) && contacts > 0))
    throw RangeError('Expected positive times and a whole number of contacts')
  if (loop && !(loop > length && Number.isInteger(history) && history > 0))
    throw RangeError('Expected a loop longer than the map and a whole number of strokes')
  const data = new Uint8Array(w * h * 4)
  const texture = new DataTexture(data, w, h)
  texture.name = 'Surface marks'
  texture.magFilter = texture.minFilter = LinearFilter
  texture.wrapS = ClampToEdgeWrapping
  texture.wrapT = RepeatWrapping
  texture.needsUpdate = true
  const left = x - width / 2, lap = Math.round(loop / cell)
  // Rows count from z = 0 and the map holds h of them, each at its remainder.
  // So it can wander along z without moving any texel.
  let top = Math.round((z - length / 2) / cell)
  const ring = j => ((j % h) + h) % h, extent = new Vector2(top * cell, (top + h) * cell)
  // Changed rows per band of 32, as the first and last column touched.
  const band = 32, bands = Math.ceil(h / band)
  const from = new Int32Array(bands).fill(w), to = new Int32Array(bands).fill(-1)
  const moist = new Uint8Array(bands), low = new Int32Array(bands).fill(w), high = new Int32Array(bands).fill(-1)
  const slots = Array.from({ length: contacts }, () => ({ live: false, x: 0, z: 0, dx: 0, dz: 1, travel: 0, heat: 0, run: 0 }))
  const lanes = new Float32Array(bins)
  for (let i = 0; i < bins; i++) {
    // Braking throws the load onto the shoulders of the carcass.
    const edge = Math.abs((i + .5) / bins * 2 - 1), share = .5 + .72 * smooth(.38, .9, edge) * smooth(1, .955, edge)
    lanes[i] = share * clamp(.86 + .62 * grain(i * .9, 3, seed + 5) + .5 * grain(i * .31, 9, seed + 6), .3, 1.25)
  }
  const out = { slip: 0, heat: 0, rubber: 0, x: 0, z: 0, dirX: 0, dirZ: 0 }
  let random = (seed * 7919 | 1) >>> 0, row = 0, debt = 0, writer

  // Round up or down by chance. Tiny shares then add up to the right total
  // instead of vanishing, and leave the fine grain of a real deposit.
  function round(value) {
    random = Math.imul(random, 1664525) + 1013904223 >>> 0
    return Math.min(255, Math.floor(value + random / 4294967296))
  }
  function touch(i0, i1, j0, j1) {
    for (let j = j0; j <= j1;) {
      const r = ring(j), b = Math.floor(r / band)
      if (i0 < from[b]) from[b] = i0
      if (i1 > to[b]) to[b] = i1
      if (i0 < low[b]) low[b] = i0
      if (i1 > high[b]) high[b] = i1
      j += Math.min(h, (b + 1) * band) - r
    }
  }

  // One short step of a contact. ux, uz is the travel of its centre, turn the
  // change of heading and roll the length of tread that came round meanwhile.
  function press(s, c, ux, uz, turn, roll, load, start = top, stop = top + h - 1) {
    const { half, reach, kind, table } = c
    const rx = -s.dz, rz = s.dx
    const ex = Math.abs(rx) * half + Math.abs(s.dx) * reach, ez = Math.abs(rz) * half + Math.abs(s.dz) * reach
    const i0 = Math.max(0, Math.ceil((s.x - ex - left) / cell - .5)), i1 = Math.min(w - 1, Math.floor((s.x + ex - left) / cell - .5))
    const j0 = Math.max(start, Math.ceil((s.z - ez) / cell - .5)), j1 = Math.min(stop, Math.floor((s.z + ez) / cell - .5))
    if (i0 > i1 || j0 > j1) return
    touch(i0, i1, j0, j1)
    // Blocks catch and release. The chatter follows the path of the slide.
    const hop = .82 + .5 * grain(s.run * 16, 1, seed + 71) + .36 * grain(s.run * 61, 2, seed + 72)
    const hot = .2 + .8 * s.heat, lay = 255 * rubber * load * hop * hot / wear
    let laid = 0
    for (let j = j0; j <= j1; j++) {
      const pz = (j + .5) * cell - s.z, row = ring(j) * w
      for (let i = i0; i <= i1; i++) {
        const px = left + (i + .5) * cell - s.x
        const a = (px * rx + pz * rz) / half, v = px * s.dx + pz * s.dz, edge = Math.abs(a)
        if (edge >= 1) continue
        const e = Math.abs(v) / (reach * (1 - .22 * edge * edge * edge))
        if (e >= 1) continue
        // Sliding of this point: the hub, the yaw about it, less the rolling.
        const gx = ux - turn * pz - s.dx * roll, gz = uz + turn * px - s.dz * roll
        const slide = Math.sqrt(gx * gx + gz * gz)
        const k = (row + i) * 4, rim = e < .8 ? 1 : smooth(1, .8, e)
        if (kind === 'runner') {
          // Steel on stone. A few hard grains carry the load and cut lines.
          const lane = (a * .5 + .5) * 6, along = s.run + v, n = Math.floor(lane), bite = hash(n, c.grit, seed + 9)
          // Each grain wanders a little, lifts off now and then and digs in again.
          const off = Math.abs(lane - n - .5 - .5 * grain(along * 13, n, seed + 11)), width = .16 + .36 * bite
          const cut = smooth(width, width * .35, off) * smooth(-.22, .12, grain(along * (5 + 9 * bite), n, seed + 10) + .5 * bite) * load * rim * (.35 + .65 * bite)
          data[k + 3] = Math.min(255, Math.max(data[k + 3], round(255 * cut * Math.min(1, slide * 180))))
          data[k + 1] -= round(data[k + 1] * .1 * rim)
          continue
        }
        const bin = Math.min(bins - 1, Math.floor((a * .5 + .5) * bins))
        let phase = (s.travel + v) / c.pitch
        phase -= Math.floor(phase)
        const block = table ? table[bin * phases + Math.min(phases - 1, Math.floor(phase * phases))] : rim
        if (block > 0) {
          if (slide > 1e-6 && c.rubber) {
            const gain = lay * c.rubber * block * lanes[bin] * slide * (1 - data[k] / 255)
            const add = round(gain)
            if (add) { data[k] = Math.min(255, data[k] + add); laid += add }
          }
          // Carried soil sticks where a block stands on the ground. Sliding
          // wipes it thin along the way.
          const print = rim * block, wipe = Math.min(1, slide / .003)
          const soil = c.soil * print * (1 - .45 * wipe) * (.62 + .8 * blot(i, j))
          const mud = data[k + 1]
          if (soil * 255 > mud) data[k + 1] = mud + round((Math.min(1, soil) * 255 - mud) * .5)
          else if (mud) data[k + 1] = mud - round(mud * (.004 + .05 * wipe + .02 * c.pick) * print)
        }
        // Water also runs out of the grooves and closes over a slide.
        if (!c.water) continue
        const wet = c.water * rim * (.1 + .9 * block) * (.75 + .5 * blot(j, i))
        if (wet * 255 > data[k + 2]) data[k + 2] = Math.min(255, round(wet * 255))
      }
    }
    out.rubber += laid * cell * cell / 255
  }

  // Broken cover of a wet or earthy print, once for every 4 mm.
  const patches = new Float32Array(128 * 128)
  for (let j = 0, k = 0; j < 128; j++) for (let i = 0; i < 128; i++, k++)
    patches[k] = grain(i * .184, j * .184, seed + 31) + .6 * grain(i * .56, j * .56, seed + 32) + .5
  const blot = (i, j) => patches[(j >> 1 & 127) * 128 + (i >> 1 & 127)]
  const strokes = loop ? new Float64Array(history * 20) : null, drawn = loop ? new Array(history) : null, places = new Map()
  let serial = 0, age = 0, kept = 0
  // Kept strokes hold their places. The others take turns in the rest.
  const place = v => v < kept ? v : kept + (v - kept) % (history - kept)
  const known = v => v < kept || v >= serial - (history - kept)
  const spot = z => Math.floor(((z % loop) + loop) % loop)
  const pen = { x: 0, z: 0, dx: 0, dz: 0, travel: 0, run: 0, heat: 0 }, tip = {}
  // Keeps one stroke that can be seen, so that it can be drawn again when the
  // map comes back to this place.
  function remember(s, c, steps, ux, uz, da, dr, slip, load) {
    const n = place(serial++)
    strokes.set([age, s.x, s.z, s.dx, s.dz, s.travel, s.run, s.heat, steps, ux, uz, da, dr, slip, load], n * 20)
    drawn[n] = { ...c }
    const near = Math.abs(uz) * steps + c.reach + c.half, a = Math.floor(s.z - near), b = Math.floor(s.z + near)
    for (let p = a; p <= b; p++) {
      const key = spot(p)
      let list = places.get(key)
      if (!list) places.set(key, list = [])
      if (list.length > 400) list.splice(0, list.length, ...list.filter(known))
      if (list.at(-1) !== serial - 1) list.push(serial - 1)
    }
  }
  function advance(s, c, steps, ux, uz, da, dr, slip, load, start, stop) {
    const cs = Math.cos(da), sn = Math.sin(da), part = slip / steps, grip = Math.abs(dr) + 1e-9
    for (let n = 0; n < steps; n++) {
      s.x += ux
      s.z += uz
      s.travel += dr
      const a = s.dx * cs - s.dz * sn
      s.dz = s.dx * sn + s.dz * cs
      s.dx = a
      s.run += part
      s.heat += (1 - s.heat) * (1 - Math.exp(-part / warmUp))
      if (part < .2 * grip) s.heat *= Math.exp(-grip / coolDown)
      press(s, c, ux, uz, da, dr, load, start, stop)
    }
  }
  function redraw(start, stop) {
    const found = new Set()
    for (let p = Math.floor(start * cell) - 1; p <= Math.floor(stop * cell) + 1; p++)
      for (const v of places.get(spot(p)) ?? []) if (known(v)) found.add(v)
    const middle = (start + stop) / 2
    for (const v of [...found].sort((a, b) => a - b)) {
      const n = place(v), k = n * 20, gone = age - strokes[k], left = 1 - gone / fading
      if (left <= 0) continue
      const around = Math.round((middle - strokes[k + 2] / cell) / lap) * lap * cell
      pen.x = strokes[k + 1]
      pen.z = strokes[k + 2] + around
      pen.dx = strokes[k + 3]
      pen.dz = strokes[k + 4]
      pen.travel = strokes[k + 5]
      pen.run = strokes[k + 6]
      pen.heat = strokes[k + 7]
      Object.assign(tip, drawn[n])
      tip.rubber *= left
      tip.soil *= Math.max(0, 1 - 1.6 * gone / fading)
      tip.water *= Math.max(0, 1 - 1.3 * gone / drying)
      // Half as many steps, each twice as long, look the same and cost half.
      const steps = Math.ceil(strokes[k + 8] / 2), by = strokes[k + 8] / steps
      advance(pen, tip, steps, strokes[k + 9] * by, strokes[k + 10] * by, strokes[k + 11] * by, strokes[k + 12] * by, strokes[k + 13], strokes[k + 14], start, stop)
    }
  }
  function follow(z) {
    if (!loop) throw Error('Only a map with a loop can follow')
    if (!Number.isFinite(z)) throw RangeError('Expected a finite place')
    const next = Math.round((z - length / 2) / cell), by = next - top
    if (!by) return
    const count = Math.min(h, Math.abs(by)), start = by > 0 ? next + h - count : next, stop = start + count - 1
    top = next
    extent.set(top * cell, (top + h) * cell)
    for (let j = start; j <= stop; j++) {
      const r = ring(j)
      if (r % band === 0) { low[r / band] = w; high[r / band] = -1 }
      data.fill(0, r * w * 4, (r + 1) * w * 4)
    }
    // Clear the whole width on the card, but scan only what gets drawn.
    for (let j = start; j <= stop; j++) { const b = Math.floor(ring(j) / band); from[b] = 0; to[b] = w - 1 }
    redraw(start, stop)
  }

  const stroke = { half: 0, reach: 0, kind: 'tyre', table: null, pitch: 1, soil: 0, water: 0, rubber: 1, pick: 0, grit: 0 }

  /**
   * Moves a contact to its new place and marks the ground on the way.
   * The returned record is reused: metres of sliding, warmth of the rubber,
   * square metres of new rubber and the place and direction of the slide.
   */
  function drag(slot, mark, end = false) {
    const s = slots[slot]
    if (!s) throw RangeError('Invalid contact slot')
    out.slip = out.rubber = out.heat = out.dirX = out.dirZ = 0
    const { x, z, dx = 0, dz = -1, load = 1 } = mark, size = Math.hypot(dx, dz)
    if (!Number.isFinite(x + z + load + size) || !size) throw RangeError('Expected finite contact data')
    out.x = x
    out.z = z
    const path = Math.hypot(x - s.x, z - s.z), hx = dx / size, hz = dz / size
    const along = s.live ? (x - s.x) * hx + (z - s.z) * hz : 0
    // With no reading from the wheel, a share of slip stands in for it.
    const kind = mark.kind ?? 'tyre'
    const travel = mark.travel ?? s.travel + along * (1 - (mark.slip ?? (kind === 'runner' ? 1 : 0)))
    if (!s.live || path > 1 || !(load > 0)) {
      s.heat = 0
      s.run = 0
      Object.assign(s, { live: load > 0 && !end, x, z, dx: hx, dz: hz, travel })
      return out
    }
    stroke.kind = kind
    stroke.half = (mark.width ?? (kind === 'runner' ? .024 : .2)) / 2
    stroke.reach = (mark.length ?? (kind === 'runner' ? .03 : .15)) / 2
    stroke.pitch = mark.pitch || (mark.tread === 'truck' ? .112 : .0324)
    stroke.table = kind === 'tyre' ? treadTable(mark.tread ?? 'road') : null
    stroke.rubber = kind === 'tyre' ? 1 : 0
    stroke.soil = clamp(mark.soil ?? 0)
    stroke.water = clamp(mark.water ?? 0)
    stroke.pick = kind === 'ball' ? 6 : 1
    stroke.grit = slot
    const turn = Math.atan2(s.dx * hz - s.dz * hx, s.dx * hx + s.dz * hz), roll = travel - s.travel
    const slideX = x - s.x - hx * roll, slideZ = z - s.z - hz * roll
    const slide = Math.hypot(slideX, slideZ) + Math.abs(turn) * stroke.half * .6
    const steps = Math.min(96, Math.ceil(Math.max(path, Math.abs(roll), Math.abs(turn) * stroke.half) / Math.min(.006, 2.4 * cell)))
    if (!steps) return out
    const ux = (x - s.x) / steps, uz = (z - s.z) / steps, da = turn / steps, dr = roll / steps
    if (loop && (slide > 2e-4 || stroke.soil > .02 || stroke.water > .04)) remember(s, stroke, steps, ux, uz, da, dr, slide, load)
    advance(s, stroke, steps, ux, uz, da, dr, slide, load)
    Object.assign(s, { x, z, dx: hx, dz: hz, travel, live: !end })
    out.slip = slide
    out.heat = s.heat
    const flat = Math.hypot(slideX, slideZ) || 1
    out.dirX = slideX / flat
    out.dirZ = slideZ / flat
    return out
  }

  // Thin films dry first, so a print shrinks from its edges. Work through the
  // map a few rows at a time and only where something can change.
  function update(seconds) {
    if (!(seconds >= 0 && Number.isFinite(seconds))) throw RangeError('Expected elapsed seconds')
    age += seconds
    debt += h * Math.min(.25, seconds) * 4
    while (debt >= 1) {
      debt--
      const j = row, at = j * w * 4
      if (j % band === 0) moist[j / band] = 0
      row = (row + 1) % h
      // Each row comes up four times a second.
      const dry = 255 / drying / 4, wash = 255 / fading / 4
      let a = w, b = -1
      const near = Math.floor(j / band), up = (j ? j - 1 : h - 1) * w * 4 - at, down = (j < h - 1 ? j + 1 : 0) * w * 4 - at
      for (let i = low[near], k = at + 4 * i; i <= high[near]; i++, k += 4) {
        const water = data[k + 2], dust = data[k], soil = data[k + 1]
        if (!(water | dust | soil)) continue
        if (water) {
          moist[near] = 1
          const wet = ((i ? data[k - 2] : 0) + (i < w - 1 ? data[k + 6] : 0) +
            data[k + 2 + up] + data[k + 2 + down]) / 4
          const gone = round(dry * (.5 + 3.4 * Math.max(0, water - wet) / (water + 8) + .9 * (1 - wet / 255)))
          if (gone) { data[k + 2] = Math.max(0, water - gone); a = Math.min(a, i); b = i }
        }
        if (dust && round(wash)) { data[k] = dust - 1; a = Math.min(a, i); b = i }
        if (soil && round(wash * 1.6)) { data[k + 1] = soil - 1; a = Math.min(a, i); b = i }
      }
      if (b >= 0) touch(a, b, j, j)
    }
  }

  return {
    texture, x, z, width, length: h * cell, cell, loop, extent, drag, update,
    /** Moves the map along z. Strokes that come into it again are drawn again. */
    follow,
    /** Strokes that can still be drawn again. */
    get strokes() { return Math.min(serial, history) * !!loop },
    /** Sets the map from a function of place, for example dust on a shoulder. */
    fill(paint) {
      const cellOut = { rubber: 0, soil: 0, water: 0, scratch: 0 }
      for (let j = top; j < top + h; j++) for (let i = 0, k = ring(j) * w * 4; i < w; i++, k += 4) {
        cellOut.rubber = cellOut.soil = cellOut.water = cellOut.scratch = 0
        paint(left + (i + .5) * cell, (j + .5) * cell, cellOut)
        data[k] = 255 * clamp(cellOut.rubber)
        data[k + 1] = 255 * clamp(cellOut.soil)
        data[k + 2] = 255 * clamp(cellOut.water)
        data[k + 3] = 255 * clamp(cellOut.scratch)
      }
      touch(0, w - 1, top, top + h - 1)
    },
    read(px, pz, to = { rubber: 0, soil: 0, water: 0, scratch: 0 }) {
      const i = Math.floor((px - left) / cell), j = Math.floor(pz / cell)
      if (i < 0 || j < top || i >= w || j >= top + h) return null
      const k = (ring(j) * w + i) * 4
      to.rubber = data[k] / 255
      to.soil = data[k + 1] / 255
      to.water = data[k + 2] / 255
      to.scratch = data[k + 3] / 255
      return to
    },
    /** True while water or a fading mark still needs `update`. */
    get drying() { return moist.some(Boolean) },
    get active() { return moist.some(Boolean) || to.some(v => v >= 0) },
    /** Uploads the changed part of the map. Call it once per picture, before drawing. */
    flush(renderer) {
      if (!to.some(v => v >= 0)) return 0
      let bytes = 0
      if (renderer.backend && !writer) writer = regionWriter(renderer, texture)
      writer?.begin()
      for (let b = 0; b < bands; b++) {
        if (to[b] < 0) continue
        const y = b * band, rows = Math.min(band, h - y), columns = to[b] - from[b] + 1
        if (writer) writer.write(from[b], y, columns, rows)
        // WebGLRenderer takes ranges of whole rows.
        else texture.addUpdateRange(y * w * 4, rows * w * 4)
        bytes += (writer ? columns : w) * rows * 4
        from[b] = w
        to[b] = -1
      }
      if (writer) writer.end()
      else texture.needsUpdate = true
      return bytes
    },
    /** What has been drawn so far stays through `clear`, as fresh as now. With false the map forgets all strokes. */
    keep(on = true) {
      if (!loop || on && serial >= history) throw Error('Only a map with a loop and room in its history can keep strokes')
      if (!on) { serial = 0; places.clear() }
      kept = serial
    },
    clear() {
      data.fill(0)
      for (const s of slots) s.live = false
      serial = kept
      for (const [key, list] of places) places.set(key, list.filter(v => v < kept))
      for (let n = 0; n < kept; n++) strokes[n * 20] = age
      if (kept) redraw(top, top + h - 1)
      touch(0, w - 1, top, top + h - 1)
    },
    dispose() { writer = null; texture.dispose() },
  }
}

// For classic materials. Pass the texel of the map and the relief of the
// surface, from 0 in a pore to 1 on top of a stone.
export const surfaceMarksGLSL = /* glsl */`
void applySurfaceMarks(inout vec3 colour, inout float roughness, vec4 marks, float relief) {
  float pore = 1. - relief;
  float rubber = .94 * smoothstep(.03, .62, 1.24 * marks.r - .86 * pore);
  float soil = smoothstep(.04, .42, 1.25 * marks.g - .2 * relief);
  float water = smoothstep(.05, .26, marks.b + .1 * pore - .07);
  float cut = smoothstep(.08, .6, 1.2 * marks.a - .55 * pore);
  colour = mix(colour, vec3(.0125, .0122, .0125), rubber);
  colour = mix(colour, vec3(.4, .395, .385), .88 * cut);
  colour = mix(colour, colour * (colour + .3), water);
  colour = mix(colour, mix(vec3(.245, .172, .104), vec3(.07, .041, .021), water), soil);
  roughness = mix(roughness, .86, rubber);
  roughness = mix(roughness, mix(.19, .05, pore), water);
  roughness = mix(roughness, mix(.92, .42, water), soil);
}
`
