import { clamp, dimension, hash, random, survey } from './solid.js'
import { measure, seat, archwork, block, field, coping, articulation, sandstone, rubble, ashlar } from './vineyard.js'
import { endSupport } from './joints.js'

const point = (p, y) => ({ x: p.x, y, z: p.z })
const dot = (a, b) => a.x * b.x + a.z * b.z
const mix = (a, b, t) => a + (b - a) * t

// Each opening has a rigid axis, even around a courtyard. Only the side
// piers turn. The two intersecting offset lines meet on their bisector.
function joint(a, b) {
  if (!a || !b) return a ?? b
  const d = 1 + dot(a, b)
  if (d < .32) throw new RangeError('Widen the turn between arcade piers.')
  return { x: (a.x + b.x) / d, z: (a.z + b.z) / d }
}

function chords({ at, plan }) {
  const { closed, length, bay, width } = plan
  const minimum = closed ? 3 : 1
  if (length < minimum * 1.35 - 1e-6) throw new RangeError('Allow at least 1.35 m per arch.')
  const count = clamp(Math.round(length / bay), minimum, Math.floor((length + 1e-6) / 1.35))
  const knots = Array.from({ length: count + 1 }, (_, i) => at(i === count ? length : length * i / count))
  if (closed) knots[count] = knots[0]
  const chords = Array.from({ length: count }, (_, i) => {
    const p = knots[i], q = knots[i + 1]
    const dx = q.x - p.x, dz = q.z - p.z, span = Math.hypot(dx, dz)
    if (span < 1.05) throw new RangeError('Widen the curve or reduce the arcade bay length.')
    return { span, normal: { x: -dz / span, z: dx / span } }
  })
  return chords.map(({ span, normal }, i) => {
    const p = knots[i], q = knots[i + 1]
    const prev = chords[i - 1] ?? (closed ? chords.at(-1) : null)
    const next = chords[i + 1] ?? (closed ? chords[0] : null)
    const front = joint(prev?.normal, normal), back = joint(normal, next?.normal)
    const tangent = { x: normal.z, z: -normal.x }
    const cut = Math.max(Math.abs(dot(front, tangent)), Math.abs(dot(back, tangent))) * (width / 2 + .05)
    const shoulder = Math.max(.15, cut + .075)
    const ring = clamp(span * .079, .13, .25)
    const transition = Math.min(shoulder + ring * .88, Math.max(.22, cut * 1.65 + .1))
    const start = length * i / count, end = length * (i + 1) / count
    const scale = span / (end - start)
    const sample = (s, t = 0) => {
      const u = clamp((s - start) / (end - start), 0, 1)
      const f = clamp(Math.min(u, 1 - u) * span / transition, 0, 1)
      const side = u < .5 ? front : back
      return {
        x: (u === 1 ? q.x : mix(p.x, q.x, u)) + t * mix(side.x, normal.x, f),
        z: (u === 1 ? q.z : mix(p.z, q.z, u)) + t * mix(side.z, normal.z, f)
      }
    }
    return { start, end, normal, span, scale, shoulder, ring, sample }
  })
}

function archBay(site, frame, index, datum) {
  const { plan, at } = site
  const { start, end, scale, normal, span, shoulder, ring } = frame
  const { shape, courseHeight: pitch, capHeight, sill } = plan
  const broken = plan.condition === 'ruin'
  // A second, smaller adjoining light gives a remnant a stepped silhouette.
  const height = plan.height * (broken && index % 2 ? .74 + random(index * 47 + plan.seed)() * .1 : 1)
  const section = measure(site, index, start, end)
  const center = (start + end) / 2
  const lift = shape === 'pointed' ? .48 : 0
  const room = span / 2 - shoulder - ring
  if (room < .25) throw new RangeError('Make the arcade wider or choose a thinner wall for this turn.')
  const ratio = broken ? (index % 2 ? .182 : .246) : .322
  const half = Math.min(room, span * ratio, Math.max(.36, (height - sill) * .44 / Math.sqrt(1 + 2 * lift)))
  const outer = half + ring, a = center - outer / scale, b = center + outer / scale
  const left = center - half / scale, right = center + half / scale
  const { high } = survey(site, left, right, plan.width / 2 + .045)
  const sillY = high + (sill || .015)
  const centerOffset = lift * half
  const radius = half + centerOffset
  const rise = Math.sqrt(radius ** 2 - centerOffset ** 2)
  const head = Math.sqrt((radius + ring) ** 2 - centerOffset ** 2)
  const above = broken ? clamp(height * .23, .38, 1.14) : pitch
  const grade = Math.max(section.left.groundY, section.right.groundY, section.high - height * .16)
  const minimum = sillY + (sill ? .38 : .68) + head + above + capHeight
  const level = Math.max(Math.round((grade - datum) / pitch), Math.ceil((minimum - height - datum) / pitch))
  section.topY = datum + level * pitch + height
  section.fieldTopY = section.topY - capHeight
  section.baseY = datum + Math.floor((section.low - .085 - datum) / pitch) * pitch
  const springY = section.fieldTopY - above - head
  const info = {
    section: index, center, width: 2 * half, depth: plan.width, shape, centerOffset, radius,
    sillY, springY, crownY: springY + rise, centerY: springY, position: point(at(center), sillY),
    direction: point(normal, 0), from: point(at(left), sillY), to: point(at(right), sillY)
  }
  plan.arches.push(info)
  const arch = { ...info, scale, ring, outer, a, b, through: true, top: springY + head }
  seat(plan, section, sill ? null : arch)
  return { site, section, arch }
}

// A damaged wall keeps its whole load-bearing ring. Erosion removes
// courses from the parapet and cuts back the two exposed returns.
function ruin(site, section, arch) {
  const { plan } = site
  const { index, baseY, topY } = section
  const { width, courseHeight: pitch } = plan
  const depth = [-width / 2, width / 2]
  const key = hash(plan.seed + 1879 * index)
  const rng = random(key)
  const palette = plan.finish === 'rubble' ? rubble : sandstone
  const crest = (a, b, y, left, right, seed) => {
    const u = random(seed)
    // Alternate sloped fracture planes with a split upper corner. Carry
    // the surveyed ridge from edge to edge rather than repeating a gable.
    const rock = [[a, y], [b, y], [mix(a, b, .84 + .14 * u()), y + right]]
    if (u() < .46) {
      const f = .31 + .34 * u()
      rock.push([mix(a, b, f), Math.min(topY, y + mix(left, right, f) + .052 * u())])
    }
    rock.push([mix(a, b, .035 + .16 * u()), y + left])
    const loss = width * .18 * u()
    block(site, 'broken-crest', rock, [depth[0] + loss, depth[1] - loss * .6],
      seed, palette, 1, { section: index }, .86)
  }
  const cut = { ...section }
  for (const sign of [-1, 1]) {
    if (plan.closed || (sign < 0 ? index > 0 : index < plan.sections.length - 1)) continue
    const edge = sign < 0 ? section.fromStation : section.toStation
    const length = (arch.a - section.fromStation) * .77
    const count = Math.max(1, Math.round(length / .155))
    for (let i = 0; i < count; i++) {
      const a = edge - sign * length * i / count, b = edge - sign * length * (i + 1) / count
      const y = mix(baseY, arch.top, .23 + .66 * (i + .24 * rng()) / count)
      const l = Math.min(a, b), r = Math.max(a, b)
      field(site, section, l, r, baseY, y)
      crest(l, r, y, pitch * (.93 + sign * .46), pitch * (.93 - sign * .46), hash(key + i * 7 + sign))
    }
    if (sign < 0) cut.fromStation += length
    else cut.toStation -= length
  }
  archwork(site, cut, arch)
  const a = cut.fromStation, b = cut.toStation
  const n = Math.max(3, Math.round((b - a) * arch.scale / .235))
  const dy = pitch * .82
  const cuts = Array.from({ length: n + 1 }, (_, i) =>
    mix(a, b, (i + (i && i < n ? .52 * (rng() - .5) : 0)) / n))
  const relief = topY - arch.top
  const ridge = cuts.map((s, i) => {
    const fall = index % 2 ? i / n : 1 - i / n
    const wear = .17 * Math.cos(3.2 * s + plan.seed) + (rng() - .5) * .31
    return relief * clamp(.16 + .74 * fall + wear, .12, 1)
  })
  ridge[ridge.indexOf(Math.max(...ridge))] = relief
  const profile = ridge.slice(1).map((h, i) => Math.max(0, Math.floor((Math.min(h, ridge[i]) - .065) / dy)))
  const levels = Math.max(...profile)
  for (let row = 0; row < levels; row++) {
    const bottom = arch.top + row * dy
    for (let i = 0; i < n;) {
      if (profile[i] <= row) { i++; continue }
      const start = i
      while (i < n && profile[i] > row) i++
      field(site, section, cuts[start], cuts[i], bottom, bottom + dy)
    }
  }
  for (let i = 0; i < n; i++) {
    const y = arch.top + profile[i] * dy
    crest(cuts[i], cuts[i + 1], y, ridge[i] - profile[i] * dy, ridge[i + 1] - profile[i] * dy, hash(key + 991 * i))
  }
}

// A bonded pilaster covers the joint between neighbouring arches. Both
// faces share the shaft, the spring course and the overhanging capital.
function pilaster(bays, i) {
  const plan = bays[0].site.plan
  const left = bays[i - 1] ?? (plan.closed ? bays.at(-1) : null)
  const right = bays[i]
  const adjacent = [left, right].filter(Boolean)
  const { site } = right ?? left
  const end = adjacent.length === 1
  const strip = Math.min(...adjacent.map(({ section: s, arch }) => (arch.a - s.fromStation) * arch.scale))
  const width = Math.min(.58, strip * (end ? 1.01 : 1.97))
  if (width < .13) return
  const station = !left ? width / 2 : !right ? plan.length - width / 2 : right.section.fromStation
  const p = site.at(station), normal = site.at(station, 1)
  const x = normal.x - p.x, z = normal.z - p.z, r = Math.hypot(x, z)
  const at = (s, t = 0) => ({
    x: p.x + (z * (s - station) + x * t) / r, z: p.z + (-x * (s - station) + z * t) / r
  })
  const frame = { ...site, at }
  const toes = []
  for (const s of [station - width * .56, station + width * .56]) {
    for (const t of [-1, 1]) {
      const foot = at(s, t * (plan.width / 2 + .083))
      toes.push(point(foot, site.ground(foot)))
    }
  }
  // The dressed pier footing steps below the wall bed so both members do
  // not finish on the same exposed soil-facing plane.
  const bottom = Math.min(...adjacent.map(b => b.section.baseY), ...toes.map(p => p.y - .095)) - .035
  for (const p of toes) plan.footings.push({ position: p, embed: p.y - bottom })
  const spring = Math.min(...adjacent.map(b => b.arch.springY))
  const top = Math.min(...adjacent.map(b => b.section.fieldTopY))
  const key = hash(plan.seed + i * 211)
  const springSeat = spring - .012
  const jointEnd = !plan.closed && i === 0 ? 'start' : !plan.closed && i === bays.length ? 'end' : undefined
  const fields = { pier: i, ...(jointEnd ? { jointEnd, terminalSupport: true } : {}) }
  const shaft = (role, from, to, w, projection) => {
    const a = station - w / 2, b = station + w / 2, t = plan.width / 2 + projection
    block(frame, role, [[a, from], [b, from], [b, to], [a, to]], [-t, t],
      hash(key + plan.parts.length), ashlar, .115, fields, .95)
  }
  const start = Math.min(spring - .24, Math.max(...toes.map(p => p.y)) + .29)
  const cap = top - Math.min(.143, (top - spring) * .22)
  shaft('pier-base', bottom, start, width * 1.16, .089)
  shaft('spring-table', spring - .084, springSeat, width * 1.15, .101)
  // Key the capital slightly into the coping bed instead of leaving two
  // broad, coincident bearing faces at the crown.
  shaft('pier-capital', cap, top + .012, width * 1.19, .107)
  for (const [from, to] of [[start, spring - .084], [springSeat, cap]]) {
    const n = Math.max(1, Math.round((to - from) / .32))
    for (let j = 0; j < n; j++)
      shaft('pier-shaft', mix(from, to, j / n), mix(from, to, (j + 1) / n), width, .057)
  }
}

export function arcade(input, options = {}) {
  const { plan } = input
  const { shape = 'round', condition = 'intact', finish = 'sandstone' } = options
  if (!['round', 'pointed'].includes(shape)) throw new RangeError('Choose round or pointed arches.')
  if (!['intact', 'ruin'].includes(condition)) throw new RangeError('Choose intact or ruin.')
  if (!['sandstone', 'rubble'].includes(finish)) throw new RangeError('Choose sandstone or rubble.')
  const bay = dimension(options.bay, 2.85, 1.55, 4.6)
  const sill = dimension(options.sill, 0, 0, 1.45)
  const courseHeight = clamp(plan.height / 14, .16, .265)
  Object.assign(plan, { shape, condition, finish, bay, sill, courseHeight, capHeight: condition === 'intact' ? .14 : 0,
    arches: [], sections: [], footings: [], crowns: [] })
  const datum = input.ground(input.at(0))
  const bays = chords(input).map((frame, i) =>
    archBay({ ...input, at: frame.sample, sign: 1 }, frame, i, datum))
  const quality = articulation(plan)
  for (const { site, section, arch } of bays) {
    Object.assign(site, quality)
    if (condition === 'ruin') ruin(site, section, arch)
    else {
      archwork(site, section, arch)
      coping(site, section)
    }
  }
  if (condition === 'intact')
    for (let i = 0; i < bays.length + (plan.closed ? 0 : 1); i++) {
      const end = !plan.closed && i === 0 ? 'start' : !plan.closed && i === bays.length ? 'end' : null
      if (end && endSupport(plan, end) !== 'terminal') continue
      pilaster(bays, i)
    }
}
