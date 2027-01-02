import { deckClearance } from '../terrain/site.js'
import { beam, member, random, up, vec, xyz } from './geometry.js'

const stone = 0xa69b85
const voussoirStone = 0x9b927f
const keystoneStone = 0xb9ae98
const trimStone = 0xb2a78f
const signs = [-1, 1]

function levels(site, s, width) {
  return Math.max(...[-.5, 0, .5].map(t => site.ground(site.at(s, t * width))))
}

function surveyedWater(site) {
  const waterAt = site.terrain?.water
  if (!waterAt) return undefined
  return (x, z) => {
    const level = waterAt(x, z)
    if (level === null || site.ground({ x, z }) >= level) return null
    return level
  }
}

function waterIntervals(site, length, water) {
  if (!water) return []
  const n = Math.max(12, Math.ceil(length / .05))
  const wetAt = s => {
    const p = site.at(s)
    return water(p.x, p.z) !== null
  }
  const boundary = (a, b, firstWet) => {
    for (let i = 0; i < 18; i++) {
      const m = (a + b) / 2
      if (wetAt(m) === firstWet) b = m
      else a = m
    }
    return firstWet ? b : a
  }
  const intervals = []
  let wasWet = wetAt(0), start = wasWet ? 0 : null
  let previous = 0
  for (let i = 1; i <= n; i++) {
    const s = length * i / n, wet = wetAt(s)
    if (wet && !wasWet) start = boundary(previous, s, true)
    if (!wet && wasWet) intervals.push({ start, end: boundary(previous, s, false) })
    wasWet = wet
    previous = s
  }
  if (wasWet) intervals.push({ start, end: length })
  return intervals.filter(x => x.end - x.start > .08)
}

function clearSpan(site, options, water) {
  const { length } = site
  const intervals = waterIntervals(site, length, water).sort((a, b) => (b.end - b.start) - (a.end - a.start))
  const landing = .24
  let start, end
  if (options.clearSpan !== undefined) {
    const span = options.clearSpan
    if (span < .8 || span > length - 2 * landing)
      throw new RangeError('Choose a clearSpan from 0.8 m that leaves two bank landings.')
    const center = intervals.length ? (intervals[0].start + intervals[0].end) / 2 : length / 2
    start = center - span / 2
    end = center + span / 2
  } else if (intervals.length) {
    ({ start, end } = intervals[0])
    if (start < landing || length - end < landing)
      throw new RangeError('A masonry bridge needs dry bank landings beyond the water mask.')
  } else {
    const span = Math.min(length - 2 * landing, Math.max(.8, length - .8))
    start = (length - span) / 2
    end = start + span
  }
  const span = end - start
  if (span < .8 || start < landing || length - end < landing)
    throw new RangeError('The masonry arch needs clear span and dry bank landings within the route.')
  if (options.clearRise >= span / 2)
    throw new RangeError('Use a shallow segmental arch rise below half the clear span.')
  return { start, end, span }
}

function dryStation(site, edge, direction, width, length, water) {
  const dry = s => [-.5, 0, .5].every(t => {
    const p = site.at(s, t * (width - .1))
    return water?.(p.x, p.z) == null
  })
  let s = edge + direction * .22
  while (s >= 0 && s <= length) {
    if (dry(s)) return s
    s += direction * .04
  }
  throw new RangeError('The masonry arch needs dry ground for both abutments.')
}

function emitQuad(batch, points, outward, uv) {
  let corners = points.map(p => p.clone())
  let coords = uv.map(p => p.slice())
  const a = corners[1].clone().sub(corners[0])
  const b = corners[2].clone().sub(corners[0])
  const normal = a.cross(b)
  if (normal.lengthSq() < 1e-14) return
  if (outward && normal.dot(outward) < 0) {
    corners = [corners[0], ...corners.slice(1).reverse()]
    coords = [coords[0], ...coords.slice(1).reverse()]
    normal.negate()
  }
  normal.normalize()
  const indices = corners.map((p, i) => batch.vertex(p, normal, coords[i][0], coords[i][1]))
  batch.quad(...indices)
}

function strip(model, role, color, site, sections, offset, width, info = {}, extendStart = 0, extendEnd = 0) {
  const { frame, at } = site
  const parts = sections.map((section, index) => {
    const edge = width / 2
    const p = (d, y) => {
      const q = at(section.s, offset + d)
      const extension = index === 0 ? -extendStart : index === sections.length - 1 ? extendEnd : 0
      return vec(q.x, y, q.z).addScaledVector(frame(section.s).forward, extension)
    }
    return {
      s: section.s,
      bottomLeft: p(-edge, section.bottom), bottomRight: p(edge, section.bottom),
      topLeft: p(-edge, section.top), topRight: p(edge, section.top)
    }
  })
  const middleY = section => (section.top + section.bottom) / 2
  const centerAt = section => {
    const xz = at(section.s, offset)
    return vec(xz.x, middleY(section), xz.z)
  }
  const from = centerAt(sections[0]), to = centerAt(sections.at(-1))
  const maxHeight = Math.max(...sections.map(section => section.top - section.bottom))
  const data = { from: xyz(from), to: xyz(to), width, height: maxHeight,
    length: from.distanceTo(to), ...info }
  return model.add(role, 'stone', color, data, batch => {
    for (let i = 0; i < sections.length - 1; i++) {
      const a = parts[i], b = parts[i + 1], sectionA = sections[i], sectionB = sections[i + 1]
      const forward = frame((sectionA.s + sectionB.s) / 2).forward
      const across = frame((sectionA.s + sectionB.s) / 2).across
      const u0 = sectionA.s, u1 = sectionB.s
      emitQuad(batch, [a.bottomLeft, b.bottomLeft, b.topLeft, a.topLeft], across.clone().negate(),
        [[u0, sectionA.bottom], [u1, sectionB.bottom], [u1, sectionB.top], [u0, sectionA.top]])
      emitQuad(batch, [a.bottomRight, a.topRight, b.topRight, b.bottomRight], across,
        [[u0, sectionA.bottom], [u0, sectionA.top], [u1, sectionB.top], [u1, sectionB.bottom]])
      emitQuad(batch, [a.topLeft, b.topLeft, b.topRight, a.topRight], up,
        [[u0, -width / 2], [u1, -width / 2], [u1, width / 2], [u0, width / 2]])
      emitQuad(batch, [a.bottomLeft, a.bottomRight, b.bottomRight, b.bottomLeft], up.clone().negate(),
        [[u0, -width / 2], [u0, width / 2], [u1, width / 2], [u1, -width / 2]])
      if (i === 0) {
        const back = forward.clone().negate()
        emitQuad(batch, [a.bottomLeft, a.topLeft, a.topRight, a.bottomRight], back,
          [[-width / 2, sectionA.bottom], [-width / 2, sectionA.top], [width / 2, sectionA.top], [width / 2, sectionA.bottom]])
      }
      if (i === sections.length - 2) {
        emitQuad(batch, [b.bottomLeft, b.bottomRight, b.topRight, b.topLeft], forward,
          [[-width / 2, sectionB.bottom], [width / 2, sectionB.bottom], [width / 2, sectionB.top], [-width / 2, sectionB.top]])
      }
    }
  })
}

export function archFrame(site, start, end, springStart, springEnd, rise) {
  const horizontal = end - start
  const dy = springEnd - springStart
  const chord = Math.hypot(horizontal, dy)
  const dS = horizontal / chord, dY = dy / chord
  const nS = -dY, nY = dS
  const radius = chord * chord / (8 * rise) + rise / 2
  const midS = (start + end) / 2, midY = (springStart + springEnd) / 2
  const centerS = midS - nS * (radius - rise)
  const centerY = midY - nY * (radius - rise)
  const thetaStart = Math.atan2(radius - rise, -chord / 2)
  const thetaEnd = Math.atan2(radius - rise, chord / 2)
  const point = (theta, r) => {
    const cs = Math.cos(theta), sn = Math.sin(theta)
    const radialS = cs * dS + sn * nS
    const radialY = cs * dY + sn * nY
    const s = centerS + r * radialS
    const y = centerY + r * radialY
    const direction = site.frame(s).forward
    return { s, y, radialS, radialY,
      center: vec(site.at(s).x, y, site.at(s).z),
      vertical: direction.multiplyScalar(radialS).addScaledVector(up, radialY).normalize() }
  }
  const thetaAt = t => thetaStart + (thetaEnd - thetaStart) * t
  return { radius, thetaStart, thetaEnd, point, thetaAt }
}

function profileCourse(site, stations, elevation, offset = 0, extendEnds = 0) {
  return stations.map((s, i) => {
    const p = site.at(s, offset), frame = site.frame(s)
    const extension = i === 0 ? -extendEnds : i === stations.length - 1 ? extendEnds : 0
    return { center: vec(p.x, elevation(s), p.z).addScaledVector(frame.forward, extension), across: frame.across }
  })
}

// Bond courses on shared survey stations. The half-stone offset changes
// the joints, never the grade or the seam shared by two adjacent courses.
export function* blocks(segments, count, stagger = false) {
  let start = 0
  for (let i = 1; start < segments; i++) {
    const end = Math.min(segments, Math.round((i - (stagger ? .5 : 0)) * segments / count))
    if (end > start) yield [start, end]
    start = end
  }
}

function pavers(model, site, options, elevation, surfaces) {
  const stations = [surfaces[0].a, ...surfaces.map(surface => surface.b)]
  const rows = Math.max(2, Math.round(options.width / .49)), width = options.width / rows
  const count = Math.max(1, Math.round(site.length / .66))
  // Use the same stone IDs at both levels. A contact query or a save file
  // can refer to an individual slab even after the host swaps its mesh.
  for (let row = 0; row < rows; row++) {
    const offset = (row + .5 - rows / 2) * width
    const frames = profileCourse(site, stations, s => elevation(s) - .04, offset)
    const corners = frames.map(({ center, across }) => signs.map(side =>
      xyz(center.clone().addScaledVector(across, side * width / 2).addScaledVector(up, .04))))
    for (const [a, b] of blocks(surfaces.length, count, row % 2)) {
      const paving = member(model, 'paving', 'stone', trimStone, frames.slice(a, b + 1), width, .08,
        { bevel: 0, info: { row, stationStart: stations[a], stationEnd: stations[b] } })
      for (let i = a; i < b; i++) {
        const panel = surfaces[i]
        model.plan.surfaces.push({ id: paving.id, role: 'deck', a: panel.a, b: panel.b, below: panel.below,
          points: [corners[i][0], corners[i + 1][0], corners[i + 1][1], corners[i][1]] })
      }
    }
  }
}

// Trim a bonded course to the surveyed wall. Split where a bed crosses the
// arch or the grade, so the two sides of the opening never share a block.
function dressFace(model, site, sections, face, side, from, to, role, pitch, datum) {
  const top = Math.max(...sections.map(p => p.top)), bottom = Math.min(...sections.map(p => p.bottom))
  // A deep ground sample on just one bank must not create unbounded work.
  pitch = Math.max(pitch, (top - bottom) / 26)
  const rows = Math.ceil((datum - bottom) / pitch)
  const count = Math.max(1, Math.round((to - from) / (pitch * 2.15)))
  const width = (to - from) / count, gap = .004
  const palette = [0xafa38d, 0xa5957d, 0xad9d87, 0x9f907c, 0xb7aa95, 0xaca18d]
  for (let row = Math.floor((datum - top) / pitch); row < rows; row++) {
    const high = datum - row * pitch - gap, low = high - pitch + 2 * gap
    const shift = (row & 1) && count > 1 ? .5 : 0
    for (let j = 0; j < count + shift; j++) {
      const start = Math.max(from, from + (j - shift) * width) + gap
      const end = Math.min(to, from + (j + 1 - shift) * width) - gap
      const key = model.plan.seed + side * 251 + row * 53 + Math.round(start * 1000)
      const tint = palette[Math.floor(random(key) * palette.length)]
      const depth = .014 + random(key + 19) * .004
      const offset = side * (face + depth / 2)
      let cut = []
      function lay() {
        if (cut.length > 1 && cut.at(-1).s - cut[0].s > .035) {
          const a = cut[0], b = cut.at(-1)
          const info = { side, course: rows - 1 - row, stationStart: a.s, stationEnd: b.s }
          if (site.anchors.length === 2 && cut.every(p => p.top === a.top && p.bottom === a.bottom)) {
            const frames = profileCourse(site, [a.s, b.s], () => (a.top + a.bottom) / 2, offset)
            member(model, role, 'stone', tint, frames, depth, a.top - a.bottom, { bevel: .003, info })
          } else strip(model, role, tint, site, cut, offset, depth, info)
        }
        cut = []
      }
      for (let i = 1; i < sections.length; i++) {
        const a = sections[i - 1], b = sections[i]
        if (a.s >= end) break
        if (b.s <= start || b.s <= a.s) continue
        const ds = b.s - a.s, l = Math.max(0, (start - a.s) / ds), r = Math.min(1, (end - a.s) / ds)
        const stops = [l, r]
        // Keep a minimum 25 mm bed at the cut instead of a zero-area tip.
        for (const [k, y] of [['top', high], ['top', low + .025], ['bottom', low], ['bottom', high - .025]]) {
          const t = (y - a[k]) / (b[k] - a[k])
          if (t > l && t < r) stops.push(t)
        }
        for (const t of stops.sort((x, y) => x - y)) {
          const s = a.s + ds * t
          const top = Math.min(high, a.top + (b.top - a.top) * t)
          const bottom = Math.max(low, a.bottom + (b.bottom - a.bottom) * t)
          if (top - bottom < .025 - 1e-8) lay()
          else if (!cut.length || s - cut.at(-1).s > .0001) cut.push({ s, bottom, top })
        }
      }
      lay()
    }
  }
}

function supportWalls(model, site, options, arch, elevation, startFoot, endFoot, voussoirs, railKnots, water) {
  const { length } = site
  const { start, end, point, thetaAt, radius } = arch
  const deckBottom = s => elevation(s) - .202
  const datum = Math.max(deckBottom(0), deckBottom(length))
  const depth = datum - Math.min(options.springYStart ?? datum, options.springYEnd ?? datum)
  const dress = model.full && depth > .85
  const setback = dress ? .018 : 0
  const pitch = Math.max(.31, (depth + .38) / 26, length / 145)
  for (const [side, from, to, foot] of [
    [-1, 0, start, startFoot], [1, end, length, endFoot]
  ]) {
    const stations = [...new Set([from, to, ...railKnots.filter(s => s > from && s < to)])].sort((a, b) => a - b)
    const samples = stations.map(s => ({ s,
      top: deckBottom(s) + .001,
      bottom: Math.min(...[-.5, 0, .5].map(t => site.ground(site.at(s, t * options.width)))) - .36
    }))
    // A height callback may describe the existing road several metres
    // above the bed. The abutment must support its own measured spring.
    const spring = side < 0 ? options.springYStart : options.springYEnd
    const bearing = spring === undefined ? Infinity : spring - .02
    const baseY = Math.min(bearing - .36, ...samples.map(x => x.bottom))
    const sections = samples.map(x => ({ ...x, bottom: baseY }))
    const width = options.width + .18 - 2 * setback
    const id = strip(model, 'abutment', dress ? 0x776b5a : stone, site, sections, 0, width,
      { bank: side < 0 ? 'start' : 'end', stationStart: from, stationEnd: to },
      side < 0 ? .015 : 0, side > 0 ? .015 : 0)
    if (dress) for (const sign of signs)
      dressFace(model, site, sections, width / 2, sign, from, to, 'abutment-stone', pitch, datum)
    const contactStation = foot
    for (const t of [-.42, 0, .42]) {
      const p = site.at(contactStation, t * options.width)
      const y = Math.min(site.ground(p), bearing)
      if (water && water(p.x, p.z) !== null)
        throw new RangeError('Masonry abutment footings must meet dry ground.')
      model.plan.footings.push({ id: id.id, position: { x: p.x, y, z: p.z }, embed: .36 })
    }
  }

  const sections = Array.from({ length: voussoirs * 2 + 1 }, (_, i) => {
    const theta = arch.thetaAt(i / (voussoirs * 2)), outer = point(theta, radius + arch.ring)
    return { s: outer.s, bottom: outer.y - .005, top: deckBottom(outer.s) + .008 }
  })
  for (const side of signs) {
    const wall = .14 - setback, offset = side * (options.width / 2 - .09 - setback / 2)
    strip(model, 'spandrel', dress ? 0x776b5a : model.full ? voussoirStone : stone, site, sections, offset, wall,
      { side, stationStart: start, stationEnd: end })
    if (dress) dressFace(model, site, sections, Math.abs(offset) + wall / 2, side, start, end,
      'spandrel-stone', pitch, datum)
  }
}

function parapets(model, site, options, elevation, railKnots) {
  const { width, railing, parapet, parapetHeight } = options
  for (const side of signs) {
    const offset = side * (width / 2 + (options.paving ? .02 : .115))
    function course(role, base, height, depth, extra, bevel, info, row = 0) {
      const frames = profileCourse(site, railKnots, s => elevation(s) + base + height / 2, offset, extra)
      const count = model.full ? Math.max(1, Math.round(site.length / (role === 'parapet' ? .55 : .74))) : 1
      for (const [a, b] of blocks(frames.length - 1, count, row % 2)) {
        member(model, role, 'stone', role === 'parapet' ? stone : trimStone, frames.slice(a, b + 1), depth, height,
          { bevel, info: { side, course: row, stationStart: railKnots[a], stationEnd: railKnots[b], ...info } })
      }
    }
    // Each course shares its bearing with the next. Sinking them into
    // each other would leave duplicate end faces at coincident joints.
    // With host paving the entire measured width stays clear. Bring
    // the kerb down to the core instead of leaving it on missing slabs.
    const bed = options.paving ? 0 : -.08
    course('cornice', bed, .07 - bed, .22, .02, .009, { corniceKind: 'edge' })
    if (parapet === 'none' || railing === 'none' ||
      (railing !== 'both' && railing !== (side < 0 ? 'left' : 'right'))) continue

    if (parapet === 'stone') {
      const bodyBottom = .07
      const capBottom = parapetHeight - .11
      const bodyHeight = capBottom - bodyBottom
      const rows = model.full ? Math.max(1, Math.round(bodyHeight / .19)) : 1
      const h = bodyHeight / rows
      for (let row = 0; row < rows; row++)
        course('parapet', bodyBottom + row * h, h, .17, .01, .006, { parapetHeight }, row)
      course('cornice', capBottom, .11, .23, .03, .014, { corniceKind: 'parapet-cap' })
      continue
    }

    const plinthBottom = .07, plinthHeight = .11
    const plinth = profileCourse(site, railKnots,
      s => elevation(s) + plinthBottom + plinthHeight / 2, offset, .01)
    member(model, 'parapet', 'stone', stone, plinth, .17, plinthHeight,
      { bevel: model.full ? .008 : 0, info: { side, height: plinthHeight } })
    const spacing = model.full ? .34 : .62
    const count = Math.max(1, Math.ceil(site.length / spacing))
    const capBottom = parapetHeight - .11
    for (let i = 0; i <= count; i++) {
      const s = .06 + (site.length - .12) * i / count, p = site.at(s, offset), frame = site.frame(s)
      const from = vec(p.x, elevation(s) + plinthBottom + plinthHeight - .003, p.z)
      const to = vec(p.x, elevation(s) + capBottom + .006, p.z)
      beam(model, 'baluster', 'stone', trimStone, from, to, .105, .105,
        { across: frame.across, bevel: model.full ? .009 : 0, info: { side, station: s } })
    }
    course('cornice', capBottom, .11, .23, .03, .014, { corniceKind: 'baluster-cap' })
  }
}

export function masonryBridge(model, site, options) {
  if (site.closed) throw new RangeError('A masonry bridge needs two different landings. Open the path.')
  const { length } = site
  const water = surveyedWater(site)
  const span = clearSpan(site, options, water)
  const bankStart = dryStation(site, span.start, -1, options.width, length, water)
  const bankEnd = dryStation(site, span.end, 1, options.width, length, water)
  const endpoints = [0, length].map((s, i) => {
    const target = i ? options.endY : options.startY
    const level = target ?? levels(site, s, options.width) + options.deckRise
    const frame = site.frame(s), center = site.at(s)
    const direction = frame.forward.clone().multiplyScalar(i ? 1 : -1)
    const connector = { id: i ? 'end' : 'start', position: { x: center.x, y: level, z: center.z },
      direction: xyz(direction), width: options.width }
    model.plan.connectors.push(connector)
    return { level, connector, fixed: target !== undefined }
  })
  // Springers bear at the dry bank edge. Read the dry side of each water
  // boundary so a rounded wet sample cannot lower the arch into the channel bed.
  const springStart = options.springYStart ?? levels(site, bankStart, options.width) + .02
  const springEnd = options.springYEnd ?? levels(site, bankEnd, options.width) + .02
  const surveyed = options.springYStart !== undefined || options.springYEnd !== undefined
  const arch = archFrame(site, span.start, span.end, springStart, springEnd, options.clearRise)
  if (surveyed && [arch.thetaStart, arch.thetaEnd].some(t => arch.point(t, arch.radius).radialY <= 0))
    throw new RangeError('The spring heights fold the arch over a bank. Reduce the rise or the height difference.')
  arch.start = span.start
  arch.end = span.end
  arch.ring = .16
  const ring = arch.ring
  const coreBottom = .202
  const cover = coreBottom
  const grade = .20
  const requiredCount = Math.max(96, Math.ceil(span.span / .04))
  const requiredDeck = Array.from({ length: requiredCount + 1 }, (_, i) => {
    const theta = arch.thetaAt(i / requiredCount)
    const outer = arch.point(theta, arch.radius + ring)
    return { s: outer.s, y: outer.y + cover + .01 }
  }).sort((a, b) => a.s - b.s)
  // The maximum admissible descent from every arch sample is a cone.
  // Its left and right branches have common slopes, so one prefix and
  // one suffix maximum answer a deck height query in logarithmic time.
  const leftEnvelope = [], rightEnvelope = []
  for (let i = 0; i < requiredDeck.length; i++) {
    const p = requiredDeck[i]
    leftEnvelope[i] = Math.max(i ? leftEnvelope[i - 1] : -Infinity, p.y + grade * p.s)
  }
  for (let i = requiredDeck.length - 1; i >= 0; i--) {
    const p = requiredDeck[i]
    rightEnvelope[i] = Math.max(i < requiredDeck.length - 1 ? rightEnvelope[i + 1] : -Infinity, p.y - grade * p.s)
  }
  const archEnvelope = s => {
    let low = 0, high = requiredDeck.length
    while (low < high) {
      const mid = (low + high) >>> 1
      if (requiredDeck[mid].s < s) low = mid + 1
      else high = mid
    }
    const left = low ? leftEnvelope[low - 1] - grade * s : -Infinity
    const right = low < requiredDeck.length ? rightEnvelope[low] + grade * s : -Infinity
    return Math.max(left, right)
  }
  // A fixed socket constrains its own bank. Fit a free opposite bank to
  // the arch and the fixed socket without translating the surveyed end.
  const lifts = endpoints.map(({ level, fixed }, i) => {
    const minY = Math.max(archEnvelope(i * length), endpoints[1 - i].level - grade * length)
    if (fixed && minY > level + 1e-7)
      throw new RangeError('The fixed bridge landing conflicts with the masonry arch and its 20% grade.')
    return fixed ? 0 : Math.max(0, minY - level)
  })
  const fitLift = Math.max(...lifts)
  const [startY, endY] = endpoints.map(({ connector, level }, i) => {
    connector.position.y = level + lifts[i]
    return connector.position.y
  })
  const deckProfile = s => Math.max(startY + (endY - startY) * s / length, archEnvelope(s))
  const below = coreBottom
  const surfaceCount = Math.max(2, Math.ceil(length / .16))
  const surfaces = Array.from({ length: surfaceCount }, (_, i) => {
    const a = length * i / surfaceCount, b = length * (i + 1) / surfaceCount
    const half = options.width / 2
    const at = (s, offset) => {
      const p = site.at(s, offset)
      return { x: p.x, y: deckProfile(s), z: p.z }
    }
    return { a, b, below, points: [at(a, -half), at(b, -half), at(b, half), at(a, half)] }
  })
  let lift = 0
  if (site.terrain) {
    const terrain = water ? { ...site.terrain, water } : site.terrain
    model.plan.clearance = deckClearance(terrain, surfaces, options, below, true,
      surveyed || !options.paving ? 0 : below)
    lift = model.plan.clearance.lift
  }
  for (const connector of model.plan.connectors) connector.position.y += lift
  const elevation = s => deckProfile(s) + lift

  const profileCount = model.full
    ? Math.max(15, Math.ceil(span.span / .22))
    : Math.max(7, Math.ceil(span.span / .52))
  const voussoirs = profileCount % 2 ? profileCount : profileCount + 1
  let keystoneId
  for (let i = 0; i < voussoirs; i++) {
    const thetaA = arch.thetaAt(i / voussoirs), thetaB = arch.thetaAt((i + 1) / voussoirs)
    const samples = [thetaA, (thetaA + thetaB) / 2, thetaB]
    const isKeystone = i === (voussoirs - 1) / 2
    const thickness = isKeystone ? ring + .02 : ring
    const sections = samples.map(theta => {
      const p = arch.point(theta, arch.radius + thickness / 2)
      return { center: p.center, across: site.frame(p.s).across, vertical: p.vertical }
    })
    const part = member(model, isKeystone ? 'keystone' : 'arch-voussoir', 'stone',
      isKeystone ? keystoneStone : voussoirStone, sections, options.width + (isKeystone ? .10 : .06), thickness,
      { bevel: model.full ? .002 : 0,
        info: { voussoirIndex: i, stationStart: arch.point(thetaA, arch.radius).s,
          stationEnd: arch.point(thetaB, arch.radius).s, keystone: isKeystone } })
    if (isKeystone) keystoneId = part.id
  }

  const uniformStations = [0, ...surfaces.map(s => s.b)]
  const landingSections = profileCourse(site, uniformStations, s => elevation(s) - .141)
  member(model, 'deck-core', 'stone', stone, landingSections, options.width + (options.paving ? .04 : .24), .122,
    { bevel: model.full ? .006 : 0 })
  if (options.paving) pavers(model, site, options, elevation, surfaces)

  supportWalls(model, site, options, arch, elevation, bankStart, bankEnd, voussoirs, uniformStations, water)
  parapets(model, site, options, elevation, uniformStations)

  // Keep the keystone centre explicitly sampled for tilted placements.
  const outlineCount = Math.max(32, 2 * Math.ceil(span.span / .2))
  const outlineSamples = Array.from({ length: outlineCount + 1 }, (_, i) => {
    const theta = arch.thetaStart + (arch.thetaEnd - arch.thetaStart) * i / outlineCount
    const p = arch.point(theta, arch.radius)
    const center = site.at(p.s)
    return { s: p.s, point: { x: center.x, y: p.y, z: center.z } }
  })
  const springStartPoint = outlineSamples[0].point
  const springEndPoint = outlineSamples.at(-1).point
  const clearOutline = [...outlineSamples.map(sample => sample.point), { ...springStartPoint }]
  const half = options.width / 2
  const soffit = outlineSamples.slice(0, -1).map((sample, i) => {
    const next = outlineSamples[i + 1]
    const a = site.at(sample.s, -half), b = site.at(next.s, -half)
    const c = site.at(next.s, half), d = site.at(sample.s, half)
    return [
      { x: a.x, y: sample.point.y, z: a.z },
      { x: b.x, y: next.point.y, z: b.z },
      { x: c.x, y: next.point.y, z: c.z },
      { x: d.x, y: sample.point.y, z: d.z }
    ]
  })
  model.plan.arch = {
    profile: 'masonry', clearSpan: span.span, clearRise: options.clearRise, paving: options.paving,
    ...(!options.paving ? {
      deckLine: uniformStations.map(s => ({ ...site.at(s), y: elevation(s) })),
      // The road belongs to the host. These exact sections bound the
      // solid banks without registering a second navigable road.
      deckPanels: surfaces.map(({a,b,points}) => ({
        role: 'deck', a, b, below, points: points.map(p => ({ ...p, y: p.y + lift }))
      }))
    } : {}),
    springY: (springStart + springEnd) / 2, springYStart: springStart, springYEnd: springEnd,
    crownY: arch.point(Math.PI / 2, arch.radius).y,
    springStart: springStartPoint, springEnd: springEndPoint,
    clearOutline, soffit, keystoneId, startStation: span.start, endStation: span.end,
    footingStations: { start: bankStart, end: bankEnd }, fitLift,
    clearanceLift: lift, deckCrownY: elevation(arch.point(Math.PI / 2, arch.radius).s)
  }
  model.plan.profile = { type: 'masonry', startY: startY + lift,
    endY: endY + lift, clearSpan: span.span, clearRise: options.clearRise,
    maxGrade: grade, deckRise: options.deckRise, fitLift }
}
