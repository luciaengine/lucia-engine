import { Color, Vector3 } from 'three'
import { clamp, dimension, hash, random, survey, swatch } from './solid.js'
import { endCopingInset, endSupport } from './joints.js'

const sandstone = [0xc19d6b, 0xb69b77, 0xcbb390, 0xd1bb93, 0xb19a79, 0x9d8c72, 0xc1aa86,
  0xc6a069, 0xa99980, 0xb89569, 0xd0b077, 0xa68862, 0x887965, 0xbda989, 0xc5ac84]
const rubble = [0x6b6154, 0x746e64, 0x645d54, 0x938270, 0x786952, 0x827766, 0x918574,
  0x736b5b, 0x8e7c68, 0x867159, 0x988976, 0xb19f84, 0x5d564b]
const ashlar = [0xccb38d, 0xbba17f, 0xd2bf9e, 0xbfa783, 0xc9ae87, 0xc7b394]
const patina = [0x675d4d, 0x665d54, 0x73654d, 0x79705e, 0x796c56]
export { block, sandstone, rubble, ashlar }
const mix = (a, b, t) => a + (b - a) * t
const between = (p, q, t) => [mix(p[0], q[0], t), mix(p[1], q[1], t)]
const box = (a, b, y, top) => [[a, y], [b, y], [b, top], [a, top]]
const point = (p, y) => ({ x: p.x, y, z: p.z })
const span = (p, q) => Math.hypot(q.x - p.x, q.z - p.z)
const shifted = (p, v, t) => ({ x: p.x + t * v.x, z: p.z + t * v.z })
const offset = (at, s) => {
  const p = at(s), q = at(s, 1)
  return { x: q.x - p.x, z: q.z - p.z }
}

// Host pigments replace the palette of the finish. Each stone picks one and
// keeps its own small change of tone.
function pigments(name, list) {
  if (list === undefined) return
  if (!Array.isArray(list) || !list.length || list.length > 32) throw new RangeError('Give ' + name + ' 1 to 32 colors.')
  return list.map(value => {
    if (!value?.isColor && !(Number.isInteger(value) && value >= 0 && value <= 0xffffff))
      throw new TypeError('Expected ' + name + ' as Three.js colors or 24-bit numbers.')
    return new Color(value)
  })
}

function optionsFor(plan, options) {
  const { finish = 'sandstone', side = 'right', niches = 'single', buttresses = true, passage = false } = options
  if (!['sandstone', 'rubble'].includes(finish)) throw new RangeError('Choose sandstone or rubble.')
  if (!['left', 'right'].includes(side)) throw new RangeError('Choose left or right for the show face.')
  if (!['none', 'single', 'each'].includes(niches)) throw new RangeError('Choose none, single or each for blind arches.')
  if (typeof buttresses !== 'boolean' || typeof passage !== 'boolean')
    throw new TypeError('Expected boolean buttresses and passage settings.')
  const bay = dimension(options.bay, 3.1, 1.8, 5.5)
  const target = dimension(options.courseHeight, .19, .14, .32)
  const openingWidth = dimension(options.openingWidth, 1.4, .75, 2.5)
  const openingHeight = dimension(options.openingHeight, 2.15, 1.4, 3)
  const capHeight = clamp(target * .74, .11, .185)
  const courses = Math.max(4, Math.round((plan.height - capHeight) / target))
  const courseHeight = (plan.height - capHeight) / courses
  Object.assign(plan, { bay, courseHeight, capHeight, side, finish, crowns: [], footings: [],
    sections: [], niches: [], buttresses: [] })
  return { buttresses, passage, openingWidth, openingHeight, niches, openingAt:options.openingAt }
}

// Make a chord just across the opening. This keeps both jambs square and
// parallel on a winding route, so the very same chord can carry a rigid gate.
function portalFrame(site, center, width, available) {
  const { at } = site
  const half = Math.min(available / 2, width / 2 + .4)
  const a = at(center - half), b = at(center + half), length = span(a, b)
  if (length < width + .48)
    throw new RangeError('Widen the turn at the passage or use a narrower opening.')
  const axis = { x: (b.x - a.x) / length, z: (b.z - a.z) / length }
  const normal = { x: -axis.z, z: axis.x }
  const scale = length / (2 * half)
  // Extend the transition past the opening. A sudden change of normal on
  // a narrow strip can invert the inside of a thick, curved wall.
  const clear = (width / 2 + .012) / scale
  const outer = Math.min(center, site.plan.length-center, clear + Math.max(.54, site.plan.width * 1.35))
  const left = offset(at, center - outer), right = offset(at, center + outer)
  const atGate = (s, t = 0) => {
    const u = s - center, d = Math.abs(u)
    if (d >= outer) return at(s, t)
    const p = d < half ? shifted(a, axis, (u + half) * scale) : at(s)
    if (d <= clear || !t) return shifted(p, normal, t)
    const edge = u < 0 ? left : right, f = (d - clear) / (outer - clear)
    return shifted(p, { x: mix(normal.x, edge.x, f), z: mix(normal.z, edge.z, f) }, t)
  }
  return { at: atGate, scale }
}

export function measure(site, index, a, b) {
  const { plan, at, ground } = site
  const section = { index, fromStation: a, toStation: b }
  const n = Math.max(2, 2 * Math.ceil((b - a) / .32))
  const { low, high } = survey(site, a, b, plan.width / 2)
  section.low = low
  section.high = high
  for (const [side, sign] of [['left', -1], ['right', 1]]) {
    const samples = []
    for (let i = 0; i <= n; i++) {
      const station = mix(a, b, i / n)
      const p = at(station, sign * plan.width / 2)
      samples.push({ station, ...p, groundY: ground(p) })
    }
    const levels = samples.map(p => p.groundY)
    section[side] = {
      samples, groundY: samples[n / 2].groundY,
      groundMin: Math.min(...levels), groundMax: Math.max(...levels)
    }
    section.low = Math.min(section.low, ...levels)
    section.high = Math.max(section.high, ...levels)
  }
  return section
}

function opening(site, section, options, through) {
  const { plan, at, sign } = site
  const { fromStation: a, toStation: b, index } = section
  const center = (a + b) / 2
  const scale = through ? site.scale : 1
  const width = through ? options.openingWidth :
    Math.min((b - a) * .54, plan.height * .89, 2.55)
  const half = width / 2
  const h = through ? options.openingHeight : Math.min(plan.height * .52, width * .83)
  const rise = through ? Math.min(h * .31, width * .39) : width * .35
  const radius = (half * half + rise * rise) / (2 * rise)
  const maxRing = Math.hypot((b - a) * scale / 2 - .09, radius - rise) - radius
  const ring = Math.min(maxRing, through ? clamp(width * .136, .14, .224) : clamp(width * .128, .12, .28))
  const outer = Math.sqrt((radius + ring) ** 2 - (radius - rise) ** 2)
  const from = center - half / scale, to = center + half / scale
  const grade = through ? survey(site, from, to, plan.width / 2 + .04).high :
    Math.max(...section[plan.side].samples.filter(p => p.station >= from && p.station <= to).map(p => p.groundY))
  const sillY = grade + (through ? .015 : clamp(plan.height * .074, .1, .2))
  const crownY = sillY + h, springY = crownY - rise
  const depth = through ? plan.width : plan.width * .61
  const n = offset(at, center)
  const info = {
    section: index, center, width, depth, sillY, springY, crownY, radius, centerY: crownY - radius,
    direction: { x: sign * n.x, y: 0, z: sign * n.z },
    position: point(at(center, through ? 0 : sign * plan.width / 2), sillY),
    from: point(at(from), sillY), to: point(at(to), sillY)
  }
  if (through) plan.portal = info
  else plan.niches.push(info)
  return { ...info, through, scale, outer, ring, top: crownY + ring, a: center - outer / scale, b: center + outer / scale }
}

export function seat(plan, section, opening) {
  if (section.fieldTopY - section.baseY > 9) throw new RangeError('Reduce the grade change within each wall bay.')
  for (const side of ['left', 'right']) {
    const face = section[side]
    face.baseY = section.baseY
    face.exposedHeight = section.topY - face.groundY
    for (const sample of face.samples) sample.exposedHeight = section.topY - sample.groundY
    for (const p of face.samples) {
      if (opening && Math.abs(p.station - opening.center) < opening.width / (2 * opening.scale)) continue
      plan.footings.push({ position: point(p, p.groundY), embed: p.groundY - section.baseY })
    }
  }
  plan.sections.push(section)
}

// A passage occupies one complete bay. Split each side independently so a
// station near either end never produces a sliver of detached masonry.
function passageCuts(site, options, minimum) {
  const {length,bay,closed}=site.plan
  const p=options.openingAt
  if(!Number.isFinite(p))throw new TypeError('Expected openingAt in metres along the wall.')
  const near=2*Math.min(p,length-p),long=2*Math.max(p,length-p)
  if(near<minimum-1e-7)throw new RangeError('Move the passage inward to fit both jambs.')
  let span=Math.min(near,Math.max(minimum,bay))
  if(near-span<1.3)span=near
  if(long-span<1.3 && long-span>1e-7)span=long-1.3
  if(span<minimum-1e-7||near-span>1e-7&&near-span<1.3-1e-7)span=near-1.3
  if(span<minimum-1e-7)throw new RangeError('Move the passage or extend the wall to leave at least 0.65 m per wing.')
  const cuts=[0],left=p-span/2,right=p+span/2
  function fill(a,b){
    if(b-a<1e-7)return
    const n=Math.max(1,Math.round((b-a)/bay))
    for(let i=1;i<=n;i++)cuts.push(i===n?b:a+(b-a)*i/n)
  }
  fill(0,left)
  const middle=cuts.length-1
  cuts.push(right)
  fill(right,length)
  if(closed&&(middle===0||right>=length-1e-7))
    throw new RangeError('Leave a return bay on each side of a passage in an enclosure.')
  Object.assign(site,portalFrame(site,p,options.openingWidth,span))
  return {cuts,middle}
}

function bayCuts(site, options, minimum) {
  const {plan}=site,{length,bay}=plan
  if(options.openingAt!==undefined){
    if(!options.passage)throw new RangeError('openingAt requires a passage.')
    if(options.openingAt!==length/2)return passageCuts(site,options,minimum)
  }
  let count = Math.max(plan.closed ? 3 : 1, Math.round(length / bay))
  if (options.passage) {
    const wings = Math.max(plan.closed ? 1 : 0, Math.round((length - Math.max(minimum, bay)) / (2 * bay)))
    count = 2 * wings + 1
  }
  const middle = Math.floor(count / 2)
  const centerLength = options.passage ? Math.max(minimum, length / count) : length / count
  if (count > 1 && length - centerLength < (count - 1) * .65)
    throw new RangeError('Use a larger enclosure for this opening.')
  if (options.passage) Object.assign(site, portalFrame(site, length / 2, options.openingWidth, centerLength))
  const stride = options.passage && count > 1 ? (length - centerLength) / (count - 1) : length / count
  const cuts = [0]
  for (let i = 0; i < count; i++) cuts.push(i === count - 1 ? length : cuts[i] + (i === middle ? centerLength : stride))
  return {cuts,middle}
}

function layout(site, options) {
  const { plan } = site, { length, courseHeight: pitch } = plan
  const minimum = options.openingWidth + (options.buttresses ? 1.15 : .68)
  if (options.passage && length < minimum - 1e-6)
    throw new RangeError('Extend the wall to at least ' + minimum.toFixed(2) + ' m for this passage.')
  const {cuts,middle}=bayCuts(site,options,minimum)
  const count=cuts.length-1
  const bays = []
  let datum
  for (let i = 0; i < count; i++) {
    const section = measure(site, i, cuts[i], cuts[i + 1])
    const portal = options.passage && middle === i
    const niche = (options.niches === 'each' || (options.niches === 'single' && middle === i)) &&
      cuts[i + 1] - cuts[i] >= 1.45
    const arch = portal || niche ? opening(site, section, options, portal) : null
    const grade = Math.max(section.left.groundY, section.right.groundY, section.high - plan.height * .16)
    datum ??= grade
    const level = Math.round((grade - datum) / pitch)
    const needed = arch ? Math.ceil((arch.top + .09 + plan.capHeight - plan.height - datum) / pitch) : level
    section.topY = datum + plan.height + Math.max(level, needed) * pitch
    section.baseY = datum + Math.floor((section.low - .085 - datum) / pitch) * pitch
    section.fieldTopY = section.topY - plan.capHeight
    seat(plan, section, portal ? arch : null)
    bays.push({ section, arch })
  }
  return bays
}

// All outlines are counterclockwise in (station, elevation). The bearing
// faces remain fitted at the inner arrises. Only the two exposed lips are
// chipped back, giving each joint a real floor instead of a painted line.
function block(site, role, outline, depths, seed, palette, rough, fields, value = 1) {
  const { at, plan, sign } = site
  const low = plan.detail === 'low'
  const fractured = !low && !site.compact && rough > .22
  const center = [0, 0]
  const rim = []
  for (const [i, p] of outline.entries()) {
    center[0] += p[0] / outline.length
    center[1] += p[1] / outline.length
    rim.push(p)
    if (fractured)
      rim.push(between(p, outline[(i + 1) % outline.length], .34 + .32 * random(seed + i * 631)()))
  }
  const stationStart = Math.min(...outline.map(p => p[0]))
  const stationEnd = Math.max(...outline.map(p => p[0]))
  const bottomY = Math.min(...outline.map(p => p[1])), topY = Math.max(...outline.map(p => p[1]))
  const jointWindow = Math.max(.6, Math.min(1.25, plan.width * 2))
  const jointEnds = fields.jointEnd ? [] : [
    ...(!plan.closed && stationStart <= jointWindow ? ['start'] : []),
    ...(!plan.closed && stationEnd >= plan.length - jointWindow ? ['end'] : []),
  ]
  const jointFields = fields.jointEnd ? {} : jointEnds.length > 1 ? { jointEnds } :
    jointEnds.length ? { jointEnd: jointEnds[0] } : {}
  const batch = site.member(role, { stationStart, stationEnd, bottomY, topY, ...jointFields, ...fields }, swatch(palette, seed, value))
  const normal = offset(at, center[0])
  const scale = Math.min(stationEnd - stationStart, topY - bottomY, .23)
  function face(side) {
    const show = side === sign
    const simple = low || (site.dense && !show)
    const rng = random(hash(seed + side * 1777))
    const depth = show ? depths[1] : depths[0]
    const relief = Math.min(scale / 3, .007 + .031 * rough)
    const shift = (rng() - .54) * relief
    const n = new Vector3(normal.x * side, 0, normal.z * side).normalize()
    const vertex = ([s, y], d, tone) => {
      const t = typeof depth === 'function' ? depth(y) : depth
      const p = at(s, sign * t + side * d)
      const v = new Vector3(p.x, y, p.z)
      v.normal = n
      v.tone = tone
      return v
    }
    const core = [], lip = [], skin = [], inner = []
    const eroded = fractured && !site.coarse && rough >= .4
    const middle = vertex(center, shift + relief * .46, .95 + .19 * rng())
    for (const [i, p] of rim.entries()) {
      const corner = rim.length === outline.length || !(i & 1)
      const chip = .004 + rough * (corner ? .014 + rng() * .033 : .003 + rng() * .009)
      const recession = Math.min(.39, chip / Math.hypot(p[0] - center[0], p[1] - center[1]))
      const q = between(p, center, recession)
      core.push(vertex(p, simple ? shift - relief * .45 : -relief, simple ? .77 : .65 - rough * .23))
      if (simple) continue
      skin.push(vertex(q, shift + (rng() - .49) * relief * .7, .82 + rng() * .26))
      if (eroded) {
        lip.push(vertex(between(p, q, .31), shift - relief * (.37 + rng() * .12), .59 + .2 * rng()))
        inner.push(vertex(between(q, center, .28 + .32 * rng()), shift + relief * (.04 + .45 * rng()),
          .83 + .34 * rng()))
      }
    }
    for (let i = 0; i < rim.length; i++) {
      const j = (i + 1) % rim.length
      const a = side > 0 ? i : j, b = side > 0 ? j : i
      if (eroded) {
        batch.quad(core[a], core[b], lip[b], lip[a])
        batch.quad(lip[a], lip[b], skin[b], skin[a])
        batch.quad(skin[a], skin[b], inner[b], inner[a], 1, .44)
      } else if (!simple) batch.quad(core[a], core[b], skin[b], skin[a])
      const face = simple ? core : eroded ? inner : skin
      batch.tri(middle, face[a], face[b], 1, .47)
    }
    return core
  }
  const back = face(-1), front = face(1)
  for (let i = 0; i < rim.length; i++) {
    const j = (i + 1) % rim.length
    batch.quad(back[i], back[j], front[j], front[i])
  }
}

// Different beds can run through the same patch. Smaller packing stones and
// shared slant cuts interrupt the horizontal joints without opening cracks.
export function field(site, section, a, b, bottom, top, recess = false) {
  const { plan } = site
  const rubbleWork = plan.finish === 'rubble'
  const depth = plan.width / 2
  const depths = [-depth, recess ? depth - plan.width * .61 : depth]
  const count = Math.max(1, Math.round((top - bottom) / plan.courseHeight))
  const pitch = (top - bottom) / count
  const key = hash(plan.seed + section.index * 7907 + Math.round(a * 97) + Math.round((bottom - section.baseY) * 171))
  const jitter = random(key)
  const beds = Array.from({ length: count + 1 }, (_, i) =>
    i === 0 ? bottom : i === count ? top : bottom + pitch * (i + (jitter() - .5) * .32))
  for (let row = 0; row < count; row++) {
    const y = beds[row], y1 = beds[row + 1]
    const seed = hash(key + row * 5197)
    const rng = random(seed)
    const size = clamp(plan.courseHeight * (rubbleWork ? 1.88 : 2.24), site.dense ? .47 : .32, .62)
    const n = Math.max(1, Math.round((b - a) / (size * (.8 + .44 * rng()))))
    const weights = Array.from({ length: n }, () => .48 + rng() * 1.02)
    const norm = (b - a) / weights.reduce((s, w) => s + w, 0)
    let left = a, tilt = 0
    for (let i = 0; i < n; i++) {
      const right = i + 1 === n ? b : left + weights[i] * norm
      const skew = i + 1 === n ? 0 : (rng() - .5) * Math.min(weights[i], weights[i + 1]) * norm * (rubbleWork ? .53 : .27)
      const p = [left, y], q = [right, y], r = [right + skew, y1], s = [left + tilt, y1]
      const id = hash(seed + i * 271)
      const meta = { section: section.index, course: row }
      const level = y - section.topY
      const age = Math.sin(.99 * left + .55 * level + plan.seed) + Math.cos(2.4 * level - left * .49)
      const dark = age + rng() * 1.6 > 2.5
      const palette = site.colors?.stone ?? (dark ? patina : rubbleWork ? rubble : sandstone)
      const tone = recess ? .44 : .83 + .17 * clamp((y1 - section.low) / .64, 0, 1)
      const put = (corners, sub) => block(site, recess ? 'niche-backing' : sub ? 'packing' : 'wall-stone',
        corners, depths, hash(id + sub), palette, rubbleWork ? 1 : .72, meta, tone)
      if (rng() < (site.dense ? .13 : rubbleWork ? .4 : .18) && right - left > .27 && y1 - y > .115) {
        const l = between(p, s, .32 + .3 * rng()), m = between(q, r, .32 + .3 * rng())
        put([p, q, m, l], 1)
        if (rng() < .47 && right - left > .36) {
          const v = between(l, m, .33 + .3 * rng()), w = between(s, r, .33 + .3 * rng())
          put([l, v, w, s], 2)
          put([v, m, r, w], 3)
        } else put([l, m, r, s], 0)
      } else put([p, q, r, s], 0)
      left = right
      tilt = skew
    }
  }
}

export function archwork(site, section, arch) {
  const { plan } = site
  const { a, b, center, width, scale, radius, ring, centerY, springY, crownY, sillY, through } = arch
  const half = plan.width / 2, trim = site.colors?.trim ?? ashlar
  const start = center - width / (2 * scale), end = center + width / (2 * scale)
  const seed = hash(plan.seed + section.index * 3617)
  const meta = { section: section.index }
  const broken = plan.condition === 'ruin'
  const front = half + (through && !broken ? .036 : .018)
  const back = through ? -half - .012 : half - arch.depth - .032

  // The field stops at the outer jambs. Only a blind arch has a back leaf
  // and a continuous sill. An open passage has no buried cross-wall either.
  field(site, section, section.fromStation, a, section.baseY, broken ? arch.top : section.fieldTopY)
  field(site, section, b, section.toStation, section.baseY, broken ? arch.top : section.fieldTopY)
  if (!broken) field(site, section, a, b, arch.top, section.fieldTopY)
  const sill = !through || plan.sill > 0
  if (sill) {
    const h = Math.min(.13, plan.courseHeight * .74, (sillY - section.baseY) * .52)
    field(site, section, a, b, section.baseY, sillY - h)
    if (!through) field(site, section, start + .004, end - .004, sillY, arch.top, true)
    const n = Math.ceil((b - a) / .64)
    for (let i = 0; i < n; i++) {
      block(site, through ? 'window-sill' : 'niche-sill', box(mix(a, b, i / n), mix(a, b, (i + 1) / n), sillY - h, sillY),
        [-half, front + .036], hash(seed + i), trim, .17, meta, .81)
    }
  }
  const base = sill ? sillY : section.baseY
  const rows = Math.max(1, Math.round((springY - base) / (through ? .34 : plan.courseHeight)))
  for (const [j, [l, r]] of [[a, start], [end, b]].entries()) {
    for (let i = 0; i < rows; i++) {
      const top = mix(base, springY, (i + 1) / rows)
      const y = mix(base, springY, i / rows)
      const impost = through && i === rows - 1
      const split = impost ? top - Math.min(.085, (top - y) * .42) : top
      block(site, 'jamb', box(l, r, y, split), [back, front], hash(seed + j * 79 + i * 19),
        trim, broken ? .51 : through ? .09 : .24, meta, broken ? .8 : 1)
      if (impost) block(site, 'impost', box(j ? l : l - .035, j ? r + .035 : r, split, top),
        [back - .025, front + .046], seed + j, trim, .06, meta, 1.15)
    }
  }

  // Inner and outer arcs meet the horizontal spring bed exactly. An odd
  // number of wedges leaves one keystone straddling the crown.
  const n = 2 * clamp(Math.round(width * 3.8), 3, 10) + 1
  const mid = (n - 1) / 2
  // A pointed opening uses the same wedge cuts on two circles. Their
  // centres are displaced equally on opposite sides of the spring line.
  const shift = arch.centerOffset ?? 0
  const arc = (r, half, t) => {
    const angle = mix(Math.asin(shift / r), Math.atan2(half + shift, springY - centerY), Math.abs(t))
    return [center + Math.sign(t) * (r * Math.sin(angle) - shift) / scale, centerY + r * Math.cos(angle)]
  }
  const intrados = [], extrados = []
  for (let i = 0; i <= n; i++) {
    const t = 2 * i / n - 1
    const inner = arc(radius, width / 2, t)
    const outer = arc(radius + ring, arch.outer, t)
    if (i === mid || i === mid + 1) outer[1] = arch.top
    intrados.push(i === 0 ? [start, springY] : i === n ? [end, springY] : inner)
    extrados.push(i === 0 ? [a, springY] : i === n ? [b, springY] : outer)
  }
  for (let i = 0; i < n; i++) {
    const key = i === mid, p = intrados[i], q = intrados[i + 1], r = extrados[i + 1], s = extrados[i]
    const polygon = key ? [p, [center, crownY], q, r, s] : [p, q, r, s]
    block(site, key ? 'keystone' : 'voussoir', polygon, [back, front + (key ? .035 : 0)],
      hash(seed + i * 557), trim, broken ? .52 : through ? .065 : .22, { ...meta, wedge: i },
      key ? 1.13 : broken ? .86 : 1)
    if (through && !key && !broken && arch.shape !== 'round') {
      const bead = [between(p, s, .23), between(q, r, .23), between(q, r, .46), between(p, s, .46)]
      block(site, 'arch-moulding', bead, [front - .009, front + .018], seed + i * 41, trim, 0, meta, 1.14)
    }
  }

  // Cut the haunch blocks directly against the same extrados breakpoints.
  // The top pair of facets forms one stone to avoid a thin horizontal sliver.
  for (const side of [-1, 1]) {
    const boundary = side < 0 ? a : b
    const arc = side < 0 ? extrados : [...extrados].reverse()
    for (let i = 0; i < mid;) {
      const next = i === mid - 2 ? mid : i + 1
      const polygon = arc.slice(i, next + 1)
      if (i) polygon.unshift([boundary, arc[i][1]])
      polygon.push([boundary, arc[next][1]])
      if (side > 0) polygon.reverse()
      const palette = site.colors?.stone ?? (plan.finish === 'rubble' ? rubble : sandstone)
      block(site, 'spandrel', polygon, [back, through && !broken ? front - .012 : half],
        hash(seed + side * 251 + i * 31), through && !broken ? trim : palette, broken ? .73 : .22, meta)
      i = next
    }
  }
}

function buttress(site, station, width, adjacent, index, jointEnd) {
  const { plan, sign, ground } = site
  const normal = offset(site.at, station)
  const anchor = site.at(station)
  const axis = { x: normal.z, z: -normal.x }
  const at = (s, t = 0) => shifted(shifted(anchor, axis, s - station), normal, t)
  const half = plan.width / 2
  const projection = clamp(plan.height * .25, .31, .82)
  let low = Infinity
  const feet = []
  for (const delta of [-width / 2, 0, width / 2]) {
    for (const t of [half, half + projection * .5, half + projection]) {
      const p = at(station + delta, sign * t)
      const y = ground(p)
      low = Math.min(low, y)
      feet.push(point(p, y))
    }
  }
  // Buttresses carry a deeper toe than the wall beds they strengthen.
  const baseY = Math.min(low - .104, ...adjacent.map(s => s.baseY)) - .035
  const topY = Math.min(...adjacent.map(s => s.fieldTopY)) - .084
  if (topY - baseY > 10) throw new RangeError('Reduce the height difference at the buttress.')
  for (const p of feet) plan.footings.push({ position: p, embed: p.y - baseY })
  plan.buttresses.push({ station, width, projection, baseY, topY })
  const count = Math.max(3, Math.round((topY - baseY) / (plan.courseHeight * 1.15)))
  const face = y => half + mix(projection, .098, (y - baseY) / (topY - baseY))
  const support = { ...site, at }, trim = site.colors?.trim ?? ashlar
  const reach = i => width * mix(.5, .325, i / count)
  const key = hash(plan.seed + index * 149)
  for (let i = 0; i < count; i++) {
    const y = mix(baseY, topY, i / count), top = mix(baseY, topY, (i + 1) / count)
    const cap = i === count - 1
    const jitter = cap ? .022 : (random(key + i * 19)() - .5) * .022
    const lo = reach(i) + jitter, hi = reach(i + 1) + jitter
    const corners = [[station - lo, y], [station + lo, y], [station + hi, top], [station - hi, top]]
    const palette = cap ? trim : site.colors?.stone ?? (plan.finish === 'rubble' ? rubble : sandstone)
    block(support, cap ? 'buttress-cap' : 'buttress', corners, [half - .082, cap ? h => face(h) + .038 : face],
      hash(key + i * 2729), palette, cap ? .12 : .72,
      { buttress: index, course: i, ...(jointEnd ? { jointEnd } : {}) }, cap ? 1 : .84)
  }
}

// Keep a genuinely horizontal seat along the whole coping centreline.
// Piers and rails can follow the identical short chords without guessing
// a grade from the endpoints of the original path.
export function coping(site, section) {
  const { plan, at } = site
  const { index, fromStation, toStation, fieldTopY: base, topY: top } = section
  const trimStart = !plan.closed && fromStation <= 1e-8 ? endCopingInset(plan, 'start') : 0
  const trimEnd = !plan.closed && toStation >= plan.length - 1e-8 ? endCopingInset(plan, 'end') : 0
  const a = fromStation + trimStart, b = toStation - trimEnd
  if (b - a < .12) throw new RangeError('Leave at least .12 m of coping between end cuts.')
  const width = plan.width + .09
  const n = Math.max(1, Math.round((b - a) / .62))
  const bevel = plan.detail === 'low' ? 0 : .012
  for (let i = 0; i < n; i++) {
    const l = i ? mix(a, b, i / n) : a
    const r = i === n - 1 ? b : mix(a, b, (i + 1) / n)
    const jointEnd = !plan.closed && l <= 1e-8 ? 'start' :
      !plan.closed && r >= plan.length - 1e-8 ? 'end' : undefined
    const from = at(l), to = at(r)
    plan.crowns.push({ from: point(from, top), to: point(to, top), width })
    const batch = site.member('coping', { section: index, stationStart: l, stationEnd: r, bottomY: base, topY: top,
      ...(jointEnd ? { jointEnd } : {}) },
      swatch(site.colors?.trim ?? ashlar, hash(plan.seed + index * 1129 + i * 13), .92))
    function ring(y, cut, tone) {
      const h = width / 2 - cut
      return [[l, -h], [l, h], [r, h], [r, -h]].map(([s, t]) => {
        const p = at(s, t)
        const v = new Vector3(p.x, y, p.z)
        v.tone = tone
        return v
      })
    }
    let prev = ring(base, bevel, .66)
    batch.quad(prev[3], prev[2], prev[1], prev[0])
    const rows = bevel ? [[base + bevel, 0, .88], [top - bevel, 0, .98], [top, bevel, 1]] : [[top, 0, 1]]
    for (const args of rows) {
      const next = ring(...args)
      for (let k = 0; k < 4; k++) {
        const j = (k + 1) % 4
        batch.quad(prev[k], prev[j], next[j], next[k])
      }
      prev = next
    }
    batch.quad(prev[0], prev[1], prev[2], prev[3])
  }
}

export function articulation(plan) {
  // Keep the heavily articulated front on normal runs. For very long walls
  // use longer stretchers and reserve the finer bevels for the show face.
  const density = plan.sections.reduce((sum, s) =>
    sum + (s.toStation - s.fromStation) * (s.topY - s.baseY) / plan.courseHeight, 0)
  return { compact: density > 930, coarse: density > 425, dense: density > 1620 }
}

export function vineyardWall(input, options = {}) {
  const { plan } = input
  const recipe = optionsFor(plan, options)
  const site = { ...input, sign: plan.side === 'right' ? 1 : -1,
    colors: { stone: pigments('stoneColors', options.stoneColors), trim: pigments('trimColors', options.trimColors) } }
  const bays = layout(site, recipe)
  Object.assign(site, articulation(plan))
  for (const { section, arch } of bays) {
    if (arch) archwork(site, section, arch)
    else field(site, section, section.fromStation, section.toStation, section.baseY, section.fieldTopY)
    coping(site, section)
  }
  if (!recipe.buttresses || plan.length < .9) return site
  for (let i = 0; i < bays.length + (plan.closed ? 0 : 1); i++) {
    const left = bays[i - 1] ?? (plan.closed ? bays.at(-1) : null)
    const right = bays[i]
    const end = !plan.closed && i === 0 ? 'start' : !plan.closed && i === bays.length ? 'end' : null
    if (end && endSupport(plan, end) !== 'terminal') continue
    const adjacent = [left, right].filter(Boolean)
    const target = clamp(.25 * plan.height, .32, .72)
    const limit = Math.min(...adjacent.map(({ section: s, arch }) => {
      const bay = s.toStation - s.fromStation
      const margin = arch ? arch.a - s.fromStation : bay / 2
      return Math.min(bay * .3, margin * (adjacent.length === 2 ? 1.68 : .9))
    }))
    const width = Math.min(target, limit)
    if (width < .14) continue
    const station = !left ? width / 2 : !right ? plan.length - width / 2 : right.section.fromStation
    buttress(site, station, width, adjacent.map(b => b.section), i, end)
  }
  return site
}
