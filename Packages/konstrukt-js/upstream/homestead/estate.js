import { compileFence, gateSettings, range } from './fence.js'
import { pier, plinth, profile, seat } from './estate-masonry.js'

const iron = 0x333632, forge = 0x444740, brass = 0xa28450, oak = 0x9c663b
const mix = (a, b, t) => a + (b - a) * t

function settings(o) {
  function choose(key, fallback, allowed) {
    const value = o[key] ?? fallback
    if (!allowed.includes(value)) throw new RangeError('Choose ' + key + ' from ' + allowed.join(', ') + '.')
    return value
  }
  return {
    ...gateSettings(o, 1.2, 3.2, .9, 4.8),
    style: choose('style', 'scroll', ['scroll', 'plain', 'timber']),
    masonry: choose('masonry', 'stone', ['stone', 'brick', 'none']),
    finial: choose('finial', 'ball', ['ball', 'pyramid', 'flat']),
    height: range(o, 'height', 1.65, 1.15, 2.4), plinth: range(o, 'plinth', .46, .18, .65),
    spacing: range(o, 'spacing', .15, .10, .22), bay: range(o, 'bay', 2.45, 1.3, 3.2)
  }
}

// A scroll springs from one upright, kisses the underside of the top rail,
// then tightens towards its tip. Adjacent pairs turn in opposite directions.
const curl = [[0,1],[.025,.68],[.105,.4],[.245,.19],[.42,.065],[.57,.026],[.72,.05],
  [.846,.14],[.895,.276],[.865,.398],[.76,.483],[.625,.5],[.52,.451],[.473,.36],
  [.498,.277],[.581,.241],[.66,.27],[.681,.33]]

function scroll(f, pos, normal, x, pitch, top, drop, parent, support) {
  const size = Math.min(.009, Math.abs(pitch) * .056, drop * .046)
  const path = curl.map(([dx, dy]) => {
    // Paired curls start on opposite sides of the 24 mm upright.
    const d = x + pitch * dx + Math.sign(pitch) * .009 * (1 - dx)
    return pos(d, top(d) - .014 - dy * drop)
  })
  const member = f.tube('scroll', path, size, forge, 'metal', 5, size * .72, normal)
  member.parent = parent
  member.supports = [support]
}

function bud(f, pos, y, large, parent, normal) {
  const s = large ? 1 : .79
  const head = f.low
    ? [[0, .012], [.034, .024], [.115, .002]]
    : [[0, .015], [.015,.018], [.038,.009], [.076,.021], [.123,.002]]
  profile(f, 'leaf-tip', pos, head.map(([h, r]) => [y + h * s, r * s]), forge, 'metal').parent = parent
  if (!f.low && large && normal) {
    for (const side of [-1, 1]) {
      const path = [[.004,.021],[.014,.042],[.025,.053],[.035,.053],[.044,.045],[.048,.033]]
      f.tube('petal', path.map(([u, h]) => pos(side * u, y + h, 0)),
        .0085, forge, 'metal', 4, .003, normal).parent = parent
    }
  }
}

// Uprights are plumb in the closed frame. A gate and its skewed crown then
// rotate as one piece. The same panel can be seated on a level coping.
function bars(f, o, local, pos, sign, x0, x1, bottom, top, space, parent, rails, gate) {
  const timber = o.style === 'timber', ornate = o.style === 'scroll'
  const sections = (x1 - x0) / o.spacing
  const n = Math.max(2, ornate && sections >= 4 ? Math.round(sections / 2) * 2 : Math.round(sections))
  const pitch = (x1 - x0) / n
  const ids = []
  for (let i = 1; i < n; i++) {
    const x = x0 + pitch * i, y = top(x)
    const large = i % 2 === 1
    const width = timber ? pitch * .78 : large ? .024 : .019
    const role = timber ? 'board' : 'bar'
    const a = pos(x, bottom(x) - (timber ? .055 : .023))
    const b = pos(x, y + (timber ? .036 : ornate ? .055 : .031))
    const bar = f.beam(gate ? 'gate-' + role : role, a, b, width, timber ? .033 : .021,
      timber ? oak : iron, timber ? 'wood' : 'metal', local.tangent)
    bar.parent = parent
    bar.supports = rails
    ids.push(bar.id)
    if (!ornate || pitch < .075) continue
    const tip = (u, h, v) => pos(x + sign * u, h, v)
    bud(f, tip, y + .048, large, parent, local.normal)
    if (f.low || !large) continue
    const drop = Math.min(pitch * 1.22, space * .79)
    if (drop >= .109) {
      if (i > 1) scroll(f, pos, local.normal, x, -pitch, top, drop, parent, bar.id)
      if (i + 1 < n) scroll(f, pos, local.normal, x, pitch, top, drop, parent, bar.id)
      const h = y - drop - .014
      profile(f, 'collar', tip, [[h - .018,.014],[h - .009,.021],[h + .009,.021],[h + .018,.014]],
        brass, 'metal').parent = parent
    }
  }
  return ids
}

function panel(f, o, bay) {
  const {id, frame, a, b, span, slope} = bay
  const x0 = seat(frame, a, .024), x1 = span - seat(frame, b, .024)
  const masonry = o.masonry !== 'none'
  let low = Infinity, high = -Infinity, lift = 0
  const samples = Math.ceil(span / .22)
  for (let i = 0; i <= samples; i++) for (const z of [-.11, 0, .11]) {
    const x = span * i / samples, p = frame.pos(x, 0, z)
    const ground = f.ground(p[0], p[2])
    low = Math.min(ground, low)
    high = Math.max(ground, high)
    lift = Math.max(lift, ground - a.groundY - x * slope)
  }
  const base = masonry ? plinth(f, o, bay, low, high) : {courses: 0}
  const grade = x => masonry ? base.plinthTop : a.groundY + slope * x + lift
  const h = o.height - (masonry ? o.plinth : 0)
  const bottom = () => .104
  const top = () => h - (o.style === 'scroll' ? .164 : .071)
  const pos = (x, y, z = 0) => frame.pos(x, grade(x) + y, z)
  // The higher neighbouring step owns the final height of a shared pier.
  a.topY = Math.max(a.topY, grade(0) + h + .037)
  b.topY = Math.max(b.topY, grade(span) + h + .037)
  const rails = [bottom, top].map(level => {
    const rail = f.beam('rail', pos(x0, level(x0)), pos(x1, level(x1)), .037, .043, iron, 'metal')
    rail.parent = id
    rail.supports = [a.id, b.id]
    return rail.id
  })
  const members = bars(f, o, frame, pos, 1, x0 + .026, x1 - .026, bottom, top,
    top() - bottom() - .02, id, rails, false)
  return {id, from: a.id, to: b.id, length: span, slope, rails, members, ...base}
}

export function estateLeaf(f, o, leaf, local, pos) {
  const {sign, width, id} = leaf
  const start = .028, stile = .05
  const low = .188, high = o.height - .39
  const ornate = o.style === 'scroll'
  const rise = Math.min(.335, width * .246) * (ornate ? 1 : .6)
  const x0 = start + stile / 2, x1 = width - stile / 2
  const top = x => {
    const t = (x - x0) / (x1 - x0)
    const crest = o.gate === 'double' ? t * t * (3 - 2 * t) : Math.sin(t * Math.PI)
    return o.height - (ornate ? .156 : .061) + rise * crest
  }
  for (const d of [x0, x1]) {
    f.beam('gate-stile', pos(d, .017), pos(d, top(d) + .064), stile, .06, iron, 'metal', local.tangent)
    if (ornate) bud(f, (u,h,v) => pos(d + sign * u,h,v), top(d) + .057, true, id)
  }
  const rails = [low, high].map(y => f.beam('gate-rail', pos(x0, y), pos(x1, y), .053, .061, iron, 'metal').id)
  const count = f.low ? 6 : Math.max(12, Math.ceil(width / .085))
  const path = Array.from({length: count + 1}, (_, i) => {
    const x = mix(x0, x1, i / count)
    return pos(x, top(x))
  })
  const crest = f.tube('gate-crown', path, .021, iron, 'metal', f.low ? 5 : 8, .021, local.normal)
  rails.push(crest.id)
  if (ornate) {
    // House the kick plate in the lower rail and shoe. Stop its ends
    // within the stiles, clear of the two rails' end faces.
    const bottom=.038+.031/2-.002, top=low-.053/2+.002, middle=(bottom+top)/2
    f.beam('kick-plate', pos(x0+.006, middle), pos(x1-.006, middle), top-bottom, .018, forge, 'metal')
    f.beam('gate-foot', pos(x0, .038), pos(x1, .038), .031, .035, iron, 'metal')
  }
  bars(f, o, local, pos, sign, x0, x1, () => low, top, top(x0) - high - .025, id, rails, true)
  return {low, high, face: .033}
}

export function build(kind, points, options = {}, heightAt = () => 0) {
  const o = settings(options)
  const masonry = o.masonry !== 'none'
  let span = 0
  for (let i = 1; i < points.length && span < .7; i++) {
    span += Math.hypot(points[i].x - points[i - 1].x, points[i].z - points[i - 1].z)
  }
  // Past 90 degrees the hinge strap passes the corner of the pier. On a
  // very narrow pair the projecting handle must also clear that corner.
  const handleNearPier = o.gate === 'double' && o.gateWidth < 1.36
  const offset = .227 * Math.tan(Math.PI / 12) + (handleNearPier ? .09 : .045) / Math.cos(Math.PI / 12) + .008
  return compileFence(kind, points, o, heightAt, {
    regular: true, jamb: masonry ? .454 : .14,
    pivotOffset: masonry ? offset : undefined,
    postSize: masonry ? Math.min(.39, span * .57) : .094,
    minBay: masonry ? Math.min(.64, span) : .32,
    courseHeight: o.masonry === 'brick' ? .077 : masonry ? .146 : 0,
    emitPost: pier, emitBay: panel, emitLeafFrame: estateLeaf
  })
}
