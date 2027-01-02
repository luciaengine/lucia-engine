import { workshop, clamp, stations, signs, xyz, cedar, walnut, ash, cord, granite } from './frame.js'

const limits = { swing: [2.4, 6], net: [1.8, 8], arch: [2, 12] }
const deg = Math.PI / 180

export function playFrameLimits(mode='swing') {
  if(typeof mode!=='string'||!Object.hasOwn(limits,mode))throw new RangeError('Choose swing, net or arch play-frame mode.')
  return [...limits[mode]]
}

function readOptions(kind, input) {
  if (kind !== 'playFrame') throw new RangeError('Unknown play-frame kind.')
  if (!input || typeof input !== 'object' || Array.isArray(input)) throw new TypeError('Expected play-frame options.')
  const mode = input.mode ?? 'swing'
  const range = playFrameLimits(mode)
  const detail = input.detail ?? 'full'
  if (!['full', 'low'].includes(detail)) throw new RangeError('Choose full or low detail.')
  function number(key, initial, low, high) {
    const n = input[key] === undefined ? initial : input[key]
    if (!Number.isFinite(n) || n < low || n > high)
      throw new RangeError('Choose ' + key + ' between ' + low + ' and ' + high + '.')
    return n
  }
  const out = { ...input, mode, detail, range }
  if (mode === 'swing') {
    const seatCount = input.seatCount ?? 1
    if (!Number.isInteger(seatCount) || seatCount < 1 || seatCount > 2)
      throw new RangeError('Choose one or two swing seats.')
    return Object.assign(out, {
      seatCount, topHeight: number('topHeight', 2.25, 1.8, 2.8), frameDepth: number('frameDepth', 2, 1.4, 2.8),
      seatWidth: number('seatWidth', .48, .32, .7), seatDepth: number('seatDepth', .28, .2, .4),
      ropeLength: number('ropeLength', 1.55, .9, 2.2), angle: number('angle', 0, -45, 45),
      seatSpacing: number('seatSpacing', 1.35, 1.05, 2), braceHeight: number('braceHeight', .72, .45, 1.1)
    })
  }
  if (mode === 'net') {
    Object.assign(out, {
      width: number('width', 1.5, .8, 2.8), deckHeight: number('deckHeight', .88, .45, 1.3),
      railHeight: number('railHeight', 1.55, 1.1, 2.1), ropeSpacing: number('ropeSpacing', .25, .15, .4),
      sag: number('sag', .12, 0, .3), frameBay: number('frameBay', 2, 1.1, 2.8)
    })
    if (out.railHeight - out.deckHeight < .2 - 1e-9) throw new RangeError('Choose railHeight at least 0.2 m above deckHeight.')
    return out
  }
  return Object.assign(out, {
    width: number('width', .95, .65, 1.6), rise: number('rise', .9, .3, 1.7),
    rungSpacing: number('rungSpacing', .24, .16, .34), railRadius: number('railRadius', .12, .08, .18)
  })
}

function finiteGround(heightAt) {
  if (typeof heightAt !== 'function') throw new TypeError('heightAt must be a function.')
  return (x, z) => {
    const y = heightAt(x, z)
    if (!Number.isFinite(y) || Math.abs(y) > 1e5)
      throw new TypeError('heightAt(x, z) must return a finite local height in metres.')
    return y
  }
}

function supportPad(f, x, z, role = 'support-footing', embed = .18, size = .28) {
  const groundY = f.ground(x, z)
  const part = f.beam(role, [x, groundY - embed, z], [x, groundY + .02, z], size, size,
    granite, 'stone')
  f.plan.footings.push({ id: part.id, position: xyz(f.world([x, groundY, z])), embed })
  return groundY + .02
}

function addAFrame(f, station, width, topY, prefix = 'frame', tieRise = .62, topInset = .08) {
  const grounds = []
  for (const side of signs) {
    const z = side * width / 2
    const footY = supportPad(f, station, z, 'support-footing', .18, .30)
    grounds.push(footY)
    f.beam(prefix + '-leg', [station, footY, z], [station, topY - topInset, side * .07], .14, .14, cedar)
  }
  const tieY = Math.min(topY - .42, Math.max(...grounds) + tieRise)
  const tieEnd = (side, footY) => {
    const t = clamp((tieY - footY) / (topY - topInset - footY), 0, 1)
    return side * (width / 2 + (side * .07 - side * width / 2) * t)
  }
  f.beam(prefix + '-tie', [station, tieY, tieEnd(-1, grounds[0])],
    [station, tieY, tieEnd(1, grounds[1])], .09, .09, walnut)
}

function swing(f, o) {
  const { L } = f
  const supportX = L / 2 - .12
  const ground = [-supportX, supportX].flatMap(x => signs.map(side => f.ground(x, side * o.frameDepth / 2)))
  const topY = Math.max(...ground) + o.topHeight
  for (const x of [-supportX, supportX]) addAFrame(f, x, o.frameDepth, topY, 'swing-frame', o.braceHeight)
  f.beam('top-beam', [-L / 2, topY, 0], [L / 2, topY, 0], .18, .18, cedar)

  const stations = o.seatCount === 1 ? [0] : [-o.seatSpacing / 2, o.seatSpacing / 2]
  if (stations.some(s => Math.abs(s) + o.seatWidth / 2 + .2 > L / 2))
    throw new RangeError('The swing seats do not fit between the A-frames. Widen the play-frame axis.')
  const seats = []
  for (const [i, x] of stations.entries()) {
    const seatId = 'seat-' + i, theta = o.angle * deg, pivotY = topY - .09
    const centerY = pivotY - o.ropeLength * Math.cos(theta)
    const centerZ = -o.ropeLength * Math.sin(theta)
    const depthAxis = [0, -Math.sin(theta), Math.cos(theta)]
    const seatUp = [0, Math.cos(theta), Math.sin(theta)]
    // Future animation may swing through the whole allowed arc. Reject a set
    // whose lowest seat edge would touch the surveyed ground at either extreme.
    for (let sweep = -45; sweep <= 45; sweep += 5) {
      const a = sweep * deg, zCenter = -o.ropeLength * Math.sin(a)
      const yCenter = pivotY - o.ropeLength * Math.cos(a)
      for (const dx of [-o.seatWidth / 2, 0, o.seatWidth / 2]) for (const dz of [-o.seatDepth / 2, 0, o.seatDepth / 2]) {
        const z = zCenter + Math.cos(a) * dz - .0325 * Math.sin(a)
        const y = yCenter - Math.sin(a) * dz - .0325 * Math.cos(a)
        if (y <= f.ground(x + dx, z) + .28)
          throw new RangeError('The swing seat reaches the surveyed ground. Raise the beam or shorten the ropes.')
      }
    }
    const partIds = []
    const inset = Math.min(.04, o.seatWidth * .1)
    const attachments = [
      { offset: -o.seatWidth / 2 + inset, depth: -o.seatDepth / 2 },
      { offset: -o.seatWidth / 2 + inset * 3, depth: o.seatDepth / 2 },
      { offset: o.seatWidth / 2 - inset * 3, depth: -o.seatDepth / 2 },
      { offset: o.seatWidth / 2 - inset, depth: o.seatDepth / 2 }
    ]
    for (const { offset, depth } of attachments) {
      const bottom = [x + offset, centerY + depthAxis[1] * depth, centerZ + depthAxis[2] * depth]
      const rope = f.tube('suspension-rope', [[x + offset, pivotY, 0], bottom], .014,
        cord, 'rope', f.low ? 4 : 7, .014, [1, 0, 0])
      rope.parent = seatId
      partIds.push(rope.id)
    }
    const a = [x - o.seatWidth / 2, centerY, centerZ]
    const b = [x + o.seatWidth / 2, centerY, centerZ]
    const seat = f.beam('swing-seat', a, b, .065, o.seatDepth, ash, 'wood', seatUp)
    seat.parent = seatId
    partIds.push(seat.id)
    seats.push({ id: seatId, station: x,
      pivot: xyz(f.world([x, pivotY, 0])), axis: xyz(f.rotate([1, 0, 0]).normalize()),
      angle: o.angle, ropeLength: o.ropeLength, seatWidth: o.seatWidth,
      ropeSegmentLength: Math.hypot(o.ropeLength, o.seatDepth / 2), seatDepth: o.seatDepth, partIds })
  }
  f.connector('start', [-L / 2, topY, 0], [-1, 0, 0], .18)
  f.connector('end', [L / 2, topY, 0], [1, 0, 0], .18)
  f.plan.width = o.frameDepth
  f.plan.playFrame = { mode: o.mode, axisLength: L, topY, frameDepth: o.frameDepth,
    seatCount: o.seatCount, seatWidth: o.seatWidth, ropeLength: o.ropeLength,
    angle: o.angle, seats }
}

function net(f, o) {
  const { L } = f, half = o.width / 2
  const frameCount = Math.max(1, Math.ceil(L / o.frameBay))
  const frameStations = stations(-L / 2, L / 2, frameCount)
  const baseAt = x => Math.max(...[-half, -half / 2, 0, half / 2, half].map(z => f.ground(x, z)))
  const deckAt = x => baseAt(x) + o.deckHeight
  const railAt = x => baseAt(x) + o.railHeight
  const frameFootOffset = .42
  for (const x of frameStations) for (const side of signs) {
    const z = side * (half + .20), feet = []
    for (const runSide of signs) {
      const footX = x + runSide * frameFootOffset
      const groundY = f.ground(footX, z)
      const padTop = supportPad(f, footX, z, 'support-footing', .18, .28)
      const top = [x, railAt(x) - .06, side * half]
      f.beam('net-frame-leg', [footX, padTop, z], top, .12, .13, cedar)
      feet.push({ x: footX, y: groundY + .02, z })
    }
    const tieY = Math.max(...feet.map(p => p.y)) + .42
    f.beam('net-frame-tie', [feet[0].x, tieY, z], [feet[1].x, tieY, z], .09, .09, walnut)
  }
  const railStations = stations(-L / 2, L / 2, Math.max(frameCount, Math.ceil(L / .5)))
  for (const side of signs) {
    const z = side * half
    for (let i = 1; i < railStations.length; i++) {
      const a = railStations[i - 1], b = railStations[i]
      f.beam('net-rail', [a, railAt(a), z], [b, railAt(b), z], .09, .10, cedar)
    }
  }
  const at = (t, v) => [
    -L / 2 + t * L,
    deckAt(-L / 2 + t * L) - o.sag * 16 * t * (1 - t) * v * (1 - v),
    half * (2 * v - 1)
  ]
  const rows = Math.max(2, Math.ceil(L / o.ropeSpacing)), cols = Math.max(2, Math.ceil(o.width / o.ropeSpacing))
  const u = stations(0, 1, rows), v = stations(0, 1, cols)
  for (const across of v) f.tube('net-warp', u.map(t => at(t, across)), .012, cord, 'rope', f.low ? 4 : 6)
  for (const along of u) f.tube('net-weft', v.map(t => at(along, t)), .012, cord, 'rope', f.low ? 4 : 6)
  for (const side of signs) {
    const z = side * (half - .035)
    const zVertical = z + side * .016, zHorizontal = z - side * .016
    const wallLevels = stations(0, 1, Math.max(2, Math.ceil((o.railHeight - o.deckHeight) / o.ropeSpacing)))
    const uprights = stations(-L / 2, L / 2, rows)
    for (const x of uprights) f.tube('side-net-vertical', wallLevels.map(t => [x, deckAt(x) + t * (railAt(x) - deckAt(x)), zVertical]), .012, cord, 'rope', f.low ? 4 : 6)
    for (const t of wallLevels.slice(1, -1)) f.tube('side-net-horizontal', uprights.map(x => [x, deckAt(x) + t * (railAt(x) - deckAt(x)), zHorizontal]), .012, cord, 'rope', f.low ? 4 : 6)
  }
  f.connector('start', [-L / 2, deckAt(-L / 2), 0], [-1, 0, 0], o.width)
  f.connector('end', [L / 2, deckAt(L / 2), 0], [1, 0, 0], o.width)
  f.plan.width = o.width + .4
  f.plan.playFrame = { mode: o.mode, axisLength: L, width: o.width, deckHeight: o.deckHeight,
    railHeight: o.railHeight, ropeSpacing: o.ropeSpacing, sag: o.sag,
    frames: frameStations.map(x => ({ station: x, deck: xyz(f.world([x, deckAt(x), 0])),
      rail: xyz(f.world([x, railAt(x), 0])) })), seats: [] }
}

function arch(f, o) {
  const { L } = f, half = o.width / 2 - .12, endpoints = new Map()
  for (const x of [-L / 2, L / 2]) for (const side of signs) {
    const z = side * half
    const footY = supportPad(f, x, z, 'arch-seat', .24, .34)
    endpoints.set(x + ',' + side, footY)
  }
  const position = (t, side) => {
    const x = -L / 2 + t * L, z = side * half
    const y0 = endpoints.get(-L / 2 + ',' + side), y1 = endpoints.get(L / 2 + ',' + side)
    return [x, y0 + (y1 - y0) * t + 4 * o.rise * t * (1 - t), z]
  }
  const segmentCount = Math.max(12, Math.ceil(L / .12))
  for (const side of signs) {
    const curve = stations(0, 1, segmentCount).map(t => position(t, side))
    f.tube('arch-rail', curve, o.railRadius, walnut, 'wood', f.low ? 6 : 10)
  }
  const rungCount = Math.max(5, Math.ceil((L + 1.5 * o.rise) / o.rungSpacing))
  const rungDepth = Math.min(.13, L / rungCount * .82)
  for (const t of stations(0, 1, rungCount)) {
    const x = -L / 2 + t * L
    const left = position(t, -1), right = position(t, 1), y = (left[1] + right[1]) / 2
    const a = [x, y, -half + .09], b = [x, y, half - .09]
    f.beam('arch-rung', a, b, .055, rungDepth, ash)
    f.surface('tread', [
      [x - rungDepth / 2, y + .0275, -half + .09],
      [x + rungDepth / 2, y + .0275, -half + .09],
      [x + rungDepth / 2, y + .0275, half - .09],
      [x - rungDepth / 2, y + .0275, half - .09]
    ])
  }
  const startY = (position(0, -1)[1] + position(0, 1)[1]) / 2
  const endY = (position(1, -1)[1] + position(1, 1)[1]) / 2
  f.connector('start', [-L / 2, startY, 0], [-1, 0, 0], o.width)
  f.connector('end', [L / 2, endY, 0], [1, 0, 0], o.width)
  f.plan.width = o.width
  f.plan.playFrame = { mode: o.mode, axisLength: L, width: o.width, rise: o.rise,
    rungSpacing: o.rungSpacing, railRadius: o.railRadius,
    crown: xyz(f.world([0, (startY + endY) / 2 + o.rise, 0])), seats: [] }
}

export function buildPlayFrame(kind, points, options = {}, heightAt = () => 0, site) {
  const o = readOptions(kind, options), [min, max] = o.range
  if (!Array.isArray(points) || points.length !== 2)
    throw new TypeError('A play frame needs two points defining a straight axis.')
  const ground = finiteGround(heightAt)
  const f = workshop(kind, points, o, ground)
  if (f.L < min - 1e-6 || f.L > max + 1e-6)
    throw new RangeError('Choose a ' + o.mode + ' axis between ' + min + ' and ' + max + ' m.')
  f.plan.seed = Number.isFinite(o.seed) ? o.seed | 0 : 13
  f.plan.detail = o.detail
  if (o.mode === 'swing') swing(f, o)
  else if (o.mode === 'net') net(f, o)
  else arch(f, o)
  f.plan.playFrame = { ...f.plan.playFrame, detail: o.detail, seed: o.seed ?? 13 }
  return f.finish()
}
