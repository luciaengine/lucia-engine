import { Vector3 } from 'three'
import { prepareConstructionCenterline } from '../timber/construction-centerline.js'
import { closestSegmentApproach, createArcTable, sampleArc, tangentArc } from '../timber/path-layout.js'

export const clamp = (x, lo, hi) => Math.min(hi, Math.max(lo, x))
export const mix = (x, y, t) => x + (y - x) * t
export const tau = Math.PI * 2
export const point = ({x, y, z}) => ({x, y, z})
const distance = (a, b) => Math.hypot(a.x - b.x, a.z - b.z)

export function random(seed) {
  let state = seed | 0
  return (lo = 0, hi = 1) => {
    state = (state + 0x6d2b79f5) | 0
    let x = Math.imul(state ^ state >>> 15, state | 1)
    x ^= x + Math.imul(x ^ x >>> 7, x | 61)
    return mix(lo, hi, ((x ^ x >>> 14) >>> 0) / 4294967296)
  }
}

// Round only the immediate neighbourhood of an authored corner. Sparse long
// sections stay straight. A closed run uses the same fillet across its seam.
function easeCorners(anchors, width) {
  const end = anchors.length - 1
  const loop = distance(anchors[0], anchors[end]) < 1e-6
  if (end < 2) return anchors
  const result = []
  for (let i = 0; i < (loop ? end : end + 1); i++) {
    const p = anchors[i]
    if (!loop && (i === 0 || i === end)) { result.push(p); continue }
    const a = anchors[i - 1] ?? anchors[end - 1], b = anchors[i + 1]
    const before = distance(p, a), after = distance(p, b)
    const dot = (a.x - p.x) * (b.x - p.x) + (a.z - p.z) * (b.z - p.z)
    if (dot > .83 * before * after || before < 1e-5 || after < 1e-5) {
      throw new RangeError('The path reverses. Widen the turn to fit the branches.')
    }
    const r = Math.min(before * .46, after * .46, Math.max(.45, width * 1.65))
    const count = Math.max(4, Math.ceil(r / .065))
    for (let j = 0; j <= count; j++) {
      const t = j / count, u = (1 - t) ** 2 * r / before, v = t ** 2 * r / after
      result.push({ x: p.x + (a.x - p.x) * u + (b.x - p.x) * v,
        z: p.z + (a.z - p.z) * u + (b.z - p.z) * v })
    }
  }
  if (loop) result.push({...result[0]})
  return result
}

export function prepareTrack(points, width, heightAt) {
  const path = prepareConstructionCenterline(points, {
    widthM: Math.max(.3, width), allowClosure: true, densify: a => easeCorners(a, width)
  })
  const { authoredPoints: anchors, closed } = path
  const end = anchors.length - 1
  for (let i = 0; i < end; i++) for (let j = i + 2; j < end; j++) {
    if (closed && !i && j === end - 1) continue
    const a = anchors[i], b = anchors[i + 1], c = anchors[j], d = anchors[j + 1]
    if (closestSegmentApproach(a, b, c, d).distance < .065) {
      throw new RangeError('Branches would cross another section. Open the loop or move an anchor.')
    }
  }
  const table = createArcTable(path.compilerReadyPoints)
  const length = table.totalLength
  if (length < .42 || length > 100.001 || (closed && end < 3)) {
    throw new RangeError('Use a path between 0.5 and 100 metres.')
  }
  table.closed = closed
  const probe = Math.min(length * .2, clamp(width * .48, .15, .38))
  function frame(s) {
    const station = closed ? (s % length + length) % length : clamp(s, 0, length)
    const p = sampleArc(table, station)
    const {x: tx, z: tz} = tangentArc(table, station, probe)
    const extension = closed ? 0 : s - station
    return { x: p.x + tx * extension, z: p.z + tz * extension, tx, tz, nx: -tz, nz: tx }
  }
  const height = (x, z) => {
    const h = heightAt(x, z)
    if (!Number.isFinite(h)) throw new TypeError('heightAt must return a finite elevation in metres.')
    return h
  }
  function at(station, offset = 0, rise = 0) {
    const f = frame(station)
    const x = f.x + f.nx * offset, z = f.z + f.nz * offset
    return new Vector3(x, height(x, z) + rise, z)
  }
  return { anchors, closed, length, at, frame, height }
}

export function support(track, station, offset, radius, depth) {
  const p = track.at(station, offset)
  let min = p.y, max = p.y
  for (let i = 0; i < 8; i++) {
    const a = i * tau / 8
    const y = track.height(p.x + Math.cos(a) * radius, p.z + Math.sin(a) * radius)
    min = Math.min(min, y)
    max = Math.max(max, y)
  }
  return { station, offset, x: p.x, z: p.z, groundY: p.y, minimumY: min,
    maximumY: max, footY: min - depth, embedM: depth }
}
