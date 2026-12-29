import { Assembly, random, vec, xyz } from '../crossings/geometry.js'
import { preparePath } from '../stone/path.js'
import { face, point, rowAt, verifyRoute } from './strip.js'

const trackNames = new Map([[-1, 'left'], [1, 'right']])

function settings(kind, options) {
  if (kind !== 'driveway') throw new RangeError('Unknown driveway kind.')
  if (!options || typeof options !== 'object' || Array.isArray(options))
    throw new TypeError('Expected driveway options.')
  function number(key, initial, low, high) {
    const value = options[key] === undefined ? initial : options[key]
    if (!Number.isFinite(value) || value < low || value > high)
      throw new RangeError('Choose ' + key + ' between ' + low + ' and ' + high + '.')
    return value
  }
  const detail = options.detail ?? 'full'
  if (detail !== 'full' && detail !== 'low') throw new RangeError('Choose full or low driveway detail.')
  const trackWidth = number('trackWidth', .62, .4, 1)
  const trackSpacing = number('trackSpacing', 1.42, 1.1, 2)
  if (trackSpacing < trackWidth + .2)
    throw new RangeError('Keep at least 0.20 m of open ground between the wheel tracks.')
  const slabLength = number('slabLength', 1.25, .55, 2.5)
  const jointGap = number('jointGap', .014, .004, .04)
  const thickness = number('thickness', .14, .07, .3)
  const clearance = number('clearance', .012, .006, .06)
  const maxGrade = number('maxGrade', .22, .02, .5)
  const maxCrossSlope = number('maxCrossSlope', .12, 0, .25)
  for (const key of ['startY', 'endY']) {
    if (options[key] !== undefined && (!Number.isFinite(options[key]) || Math.abs(options[key]) > 1e5))
      throw new RangeError('Choose ' + key + ' as a finite elevation in metres.')
  }
  const seed = Number.isFinite(options.seed) ? options.seed | 0 : 7
  return { detail, trackWidth, trackSpacing, slabLength, jointGap, thickness,
    clearance, maxGrade, maxCrossSlope, seed, startY: options.startY, endY: options.endY }
}

function fitLane(row, side, options, heightAt) {
  const half = options.trackWidth / 2
  const centerOffset = side * options.trackSpacing / 2
  const samples = Array.from({ length: 5 }, (_, i) => (i / 4 - .5) * options.trackWidth)
    .map(offset => {
      const p = point(row, centerOffset + offset, 0)
      const y = heightAt(p.x, p.z)
      if (!Number.isFinite(y) || Math.abs(y) > 1e5)
        throw new TypeError('heightAt(x, z) must return a finite local height in metres.')
      return { offset, y }
    })
  const denominator = samples.reduce((sum, p) => sum + p.offset * p.offset, 0)
  const crossfall = denominator
    ? samples.reduce((sum, p) => sum + p.offset * p.y, 0) / denominator
    : 0
  if (Math.abs(crossfall) > options.maxCrossSlope + 1e-7)
    throw new RangeError('The ground across a wheel track exceeds maxCrossSlope.')
  let base = Math.max(...samples.map(p => p.y + options.clearance - crossfall * p.offset))
  return { base, crossfall, samples, half, centerOffset }
}

function survey(path, options, heightAt) {
  if (typeof heightAt !== 'function') throw new TypeError('heightAt must be a function.')
  const slabCount = Math.max(1, Math.round(path.length / options.slabLength))
  const pitch = path.length / slabCount
  const sampleStep = .18
  const count = Math.max(1, Math.ceil(path.length / sampleStep))
  const joints = []
  for (let i = 1; i < slabCount; i++) {
    joints.push(i * pitch - options.jointGap / 2, i * pitch + options.jointGap / 2)
  }
  // Give exact joint edges precedence over a nearly coincident regular sample.
  // This keeps the gap width stable and avoids degenerate micro-sections.
  const stations = [
    0, path.length,
    ...Array.from({ length: count - 1 }, (_, i) => path.length * (i + 1) / count)
      .filter(s => !joints.some(j => Math.abs(j - s) < 1e-7)),
    ...joints
  ].sort((a, b) => a - b).filter((s, i, all) => i === 0 || s - all[i - 1] > 1e-7)
  const rows = stations.map(station => {
    const row = rowAt(path, station)
    row.left = fitLane(row, -1, options, heightAt)
    row.right = fitLane(row, 1, options, heightAt)
    return row
  })
  verifyRoute(rows, (options.trackSpacing + options.trackWidth) / 2)
  for (const key of ['left', 'right']) {
    const fixedStart = options.startY, fixedEnd = options.endY
    for (const [index, elevation] of [[0, fixedStart], [rows.length - 1, fixedEnd]]) {
      if (elevation !== undefined && rows[index][key].base > elevation + 1e-7)
        throw new RangeError('The fixed driveway end is below the surveyed ground.')
    }
    for (const row of rows) {
      if (fixedStart !== undefined && fixedEnd !== undefined) {
        const design = fixedStart + (fixedEnd - fixedStart) * row.s / path.length
        row[key].base = Math.max(row[key].base, design)
      }
    }
    if (fixedStart !== undefined) {
      if (rows[0][key].base > fixedStart + 1e-7) throw new RangeError('The fixed driveway start conflicts with terrain or maxGrade.')
      rows[0][key].base = fixedStart
    }
    if (fixedEnd !== undefined) {
      if (rows.at(-1)[key].base > fixedEnd + 1e-7) throw new RangeError('The fixed driveway end conflicts with terrain or maxGrade.')
      rows.at(-1)[key].base = fixedEnd
    }
    for (const row of rows) {
      const lane = row[key]
      const undersideGap = Math.max(...lane.samples.map(p =>
        lane.base + lane.crossfall * p.offset - p.y - options.thickness))
      if (undersideGap > .02 + 1e-7)
        throw new RangeError('The driveway grade would leave slabs unsupported above the terrain.')
    }
  }
  const crossLimit = options.maxCrossSlope * options.trackSpacing
  for (let i = 0; i < rows.length; i++) {
    if (Math.abs(rows[i].left.base - rows[i].right.base) > crossLimit + 1e-6)
      throw new RangeError('The ground between the wheel tracks exceeds maxCrossSlope.')
  }
  for (let i = 1; i < rows.length; i++) {
    const a = rows[i - 1], b = rows[i], ds = b.s - a.s
    for (const side of [-1, 1]) {
      const before = side < 0 ? a.left : a.right
      const after = side < 0 ? b.left : b.right
      if (Math.abs(after.base - before.base) > options.maxGrade * ds + 1e-6)
        throw new RangeError('The driveway exceeds maxGrade along a wheel track.')
    }
  }
  return { rows, slabCount, pitch }
}

function pointAt(row, side, offset, lane, options, bottom = false) {
  const y = lane.base + lane.crossfall * offset - (bottom ? options.thickness : 0)
  return point(row, side * options.trackSpacing / 2 + offset, y)
}

function appendSurface(plan, part, points, below) {
  plan.surfaces.push({ id: part.id, role: 'slab', points: points.map(xyz), below })
}

function emitSlab(model, rows, side, slabIndex, options) {
  const name = trackNames.get(side), laneKey = side < 0 ? 'left' : 'right'
  const half = options.trackWidth / 2
  const first = rows[0], last = rows.at(-1)
  const center = row => point(row, side * options.trackSpacing / 2, row[laneKey].base)
  const tone = .94 + random(options.seed ^ (slabIndex * 131 + (side < 0 ? 17 : 7919))) * .1
  const meshRows = options.detail === 'low' && rows.length > 3
    ? rows.filter((_, i) => i === 0 || i === rows.length - 1 || i % 2 === 0)
    : rows
  const part = model.add('driveway-slab', 'stone', 0xb5b7b3, {
    track: name, side, slabIndex, from: xyz(center(first)), to: xyz(center(last)),
    stationStart: first.s, stationEnd: last.s, targetLength: last.s - first.s
  }, batch => {
    const topRows = meshRows.map(row => ({
      row,
      low: pointAt(row, side, -half, row[laneKey], options),
      high: pointAt(row, side, half, row[laneKey], options),
      lowBottom: pointAt(row, side, -half, row[laneKey], options, true),
      highBottom: pointAt(row, side, half, row[laneKey], options, true)
    }))
    for (let i = 1; i < topRows.length; i++) {
      const a = topRows[i - 1], b = topRows[i]
      const run = b.row.s - a.row.s
      face(batch, a.low, a.high, b.high, b.low, options.trackWidth, run, tone,
        side * options.trackSpacing / 2 - half, a.row.s)
      face(batch, a.lowBottom, b.lowBottom, b.highBottom, a.highBottom,
        run, options.trackWidth, tone * .66, a.row.s, -half)
      face(batch, a.low, b.low, b.lowBottom, a.lowBottom,
        run, options.thickness, tone * .82, a.row.s, a.low.y)
      face(batch, b.high, a.high, a.highBottom, b.highBottom,
        -run, options.thickness, tone * .82, b.row.s, b.high.y)
    }
    const a = topRows[0], b = topRows.at(-1)
    face(batch, a.low, a.lowBottom, a.highBottom, a.high,
      options.trackWidth, options.thickness, tone * .78)
    face(batch, b.low, b.high, b.highBottom, b.lowBottom,
      options.trackWidth, options.thickness, tone * .78)
  })
  // The collision plan always uses the full survey, even when the mesh is
  // compiled at low detail. This keeps placement and walking stable by tier.
  for (let i = 1; i < rows.length; i++) {
    const a = rows[i - 1], b = rows[i]
    const aLow = pointAt(a, side, -half, a[laneKey], options)
    const aHigh = pointAt(a, side, half, a[laneKey], options)
    const bLow = pointAt(b, side, -half, b[laneKey], options)
    const bHigh = pointAt(b, side, half, b[laneKey], options)
    appendSurface(model.plan, part, [aLow, aHigh, bHigh], options.thickness)
    appendSurface(model.plan, part, [aLow, bHigh, bLow], options.thickness)
  }
  return part
}

export function buildDriveway(kind, points, options = {}, heightAt = () => 0) {
  const o = settings(kind, options)
  const width = o.trackSpacing + o.trackWidth
  const path = preparePath(points, width)
  if (path.closed) throw new RangeError('A driveway needs two open ends.')
  const { rows, slabCount, pitch } = survey(path, o, heightAt)
  const plan = {
    kind, anchors: path.anchors, closed: false, length: path.length, width,
    seed: o.seed, detail: o.detail, parts: [], connectors: [], surfaces: [],
    driveway: {
      trackWidth: o.trackWidth, trackSpacing: o.trackSpacing, slabLength: o.slabLength,
      jointGap: o.jointGap, thickness: o.thickness, clearance: o.clearance,
      maxGrade: o.maxGrade, maxCrossSlope: o.maxCrossSlope,
      sections: rows.map(row => ({
        station: row.s,
        left: xyz(point(row, -o.trackSpacing / 2, row.left.base)),
        right: xyz(point(row, o.trackSpacing / 2, row.right.base))
      }))
    }
  }
  const model = new Assembly(plan)
  for (let i = 0; i < slabCount; i++) {
    const from = i === 0 ? 0 : i * pitch + o.jointGap / 2
    const to = i === slabCount - 1 ? path.length : (i + 1) * pitch - o.jointGap / 2
    const first = rows.findIndex(row => Math.abs(row.s - from) < 1e-8)
    const last = rows.findIndex(row => Math.abs(row.s - to) < 1e-8)
    if (first < 0 || last <= first)
      throw new RangeError('Could not resolve a stable slab joint station.')
    const slabRows = rows.slice(first, last + 1)
    for (const side of [-1, 1]) emitSlab(model, slabRows, side, i, o)
  }
  for (const row of [rows[0], rows.at(-1)]) {
    const start = row.s === 0, end = !start
    const tangent = vec(row.across.z, 0, -row.across.x).multiplyScalar(start ? -1 : 1)
    for (const side of [-1, 1]) {
      const name = trackNames.get(side), lane = side < 0 ? row.left : row.right
      plan.connectors.push({
        id: name + (start ? '-start' : '-end'), track: name, side,
        position: xyz(point(row, side * o.trackSpacing / 2, lane.base)),
        direction: xyz(tangent), width: o.trackWidth,
        driveway: { trackWidth: o.trackWidth, trackSpacing: o.trackSpacing,
          slabLength: o.slabLength, jointGap: o.jointGap }
      })
    }
  }
  return model.compile()
}
