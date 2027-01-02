import { offset } from '../castle/stonework.js'
import { polygonsOverlap } from '../timber/path-layout.js'
import { Assembly, beam, member, random, up, xyz } from '../crossings/geometry.js'
import { blocks } from '../crossings/masonry.js'
import { box, clip } from '../workshop/mill-parts.js'
import { ashlar, elevation, planView, trim } from './ashlar.js'
import { axes, bar, eye, finish, gauge, heart, iron, measure, timber } from './parts.js'

const recess = .8, going = .312, landing = .97, lip = .115

// The survey follows the river face. Measure the back corners once, then
// use the same end cuts for the foundations, every course and the coping.
function reaches(points, width) {
  const back = offset(points.map(p => [p.x, p.z]), width, false)
  const envelopes = []
  return points.slice(1).map((p, index) => {
    const a = points[index], f = axes([a, p], [1.4, 100])
    const { u, v, length } = f
    const cut = (i, end) => {
      const dx = back[i][0] - points[i].x, dz = back[i][1] - points[i].z
      if (Math.abs(dx * v.x + dz * v.z + width) > 1e-5)
        throw new RangeError('Use a more open quay corner.')
      return d => end + (dx * u.x + dz * u.z) * d / width
    }
    const start = cut(index, 0), end = cut(index + 1, length)
    const first = Math.max(0, start(width)), last = Math.min(length, end(width))
    if (last - first < .55) throw new RangeError('Lengthen the quay face between the corners.')
    const at = (x, z, y) => f.at(x - length / 2, z, y)
    // Carry the mitre forward as far as the fender pins. A short
    // return must clear both earlier courses and their ironwork.
    const inset = start(-.35), outset = end(-.35)
    if (outset - inset < .3) throw new RangeError('Leave more room for fenders at the quay corner.')
    const outline = [at(inset, .35), at(outset, .35), at(end(width), -width), at(start(width), -width)]
    if (envelopes.some((e, i) => i + 1 < index && polygonsOverlap(e, outline)))
      throw new RangeError('The quay overlaps itself. Widen the return.')
    envelopes.push(outline)
    return { ...f, at, index, width, start, end, first, last, inset, outset }
  })
}

function foundation(m, f, heightAt) {
  const { start, end, width, waterY, length, at, index } = f
  const n = Math.ceil(Math.max(length, end(width) - start(width)) / .46)
  let bottom = waterY - .54
  const samples = []
  for (let j = 0; j <= n; j++) for (let k = 0; k <= 4; k++) {
    const d = width * k / 4
    const p = at(start(d) + j * (end(d) - start(d)) / n, -d)
    const ground = heightAt ? heightAt(p.x, p.z) : waterY - 1.08
    bottom = Math.min(bottom, ground)
    if ((j % 4 === 0 || j === n) && (k === 0 || k === 4)) samples.push(p.setY(ground))
  }
  if (bottom < waterY - 20) throw new RangeError('Choose a shallower bed for the quay.')
  const base = bottom - .47
  const piece = ashlar(m, 'quay-foot', f.plane, [[0, 0], [length, 0], [end(width), width], [start(width), width]],
    base, waterY - .26, { segment: index }, 0x777368, .025)
  for (const p of samples)
    m.plan.footings.push({ id: piece.id, position: xyz(p), embed: p.y - base, waterY })
  return base
}

// Split the exposed face below each washer. Rust runs down from the
// fixing, fading out before the splash line, on the stone's own vertices.
function ironStain(f, batch, points, normal, tone) {
  const org = f.at(0, 0)
  const shape = points.map(p => [p.clone().sub(org).dot(f.u), p.y])
  const a = Math.min(...shape.map(p => p[0])), b = Math.max(...shape.map(p => p[0]))
  const y = f.topY - .417
  const x = f.bolts.find(s => s > a - .16 && s < b + .16)
  if (x === undefined || points.every(p => p.y > y + .09 || p.y < y - .78)) return false
  let rest = shape
  for (const edge of [-.16, -.081, -.049, .04, .062, .149, b - x + 1]) {
    const limit = x + edge
    const polygon = clip(rest, u => limit - u)
    rest = clip(rest, u => u - limit)
    const ids = polygon.map(([s, h]) => {
      const t = Math.max(0, 1 - Math.abs(y - h - .187) * 1.94)
      const stain = t * Math.max(0, 1 - Math.abs(s - x) / .16) * (.8 + .23 * Math.sin(s * 161))
      const id = batch.vertex(f.at(s, 0, h), normal, s, h, tone)
      batch.colors[id * 3] *= 1 - .27 * stain
      batch.colors[id * 3 + 1] *= 1 - .52 * stain
      batch.colors[id * 3 + 2] *= 1 - .68 * stain
      return id
    })
    for (let k = 2; k < ids.length; k++) batch.indices.push(ids[0], ids[k - 1], ids[k])
  }
  return true
}

// A running bond between two end planes. The back of a corner can be
// several metres longer than the front. Each bed joint still closes.
function wall(m, f, left, right, inset) {
  const { plane, at, width, topY, waterY, index } = f
  const divisions = Math.max(1, Math.round((topY - waterY - .46) / .362))
  const levels = [waterY - .26, waterY + .23]
  if (m.full) for (let j = 1; j < divisions; j++)
    levels.push(waterY + .23 + (topY - waterY - .46) * j / divisions)
  levels.push(topY - .23, topY)
  const x = (t, d) => left(d) * (1 - t) + right(d) * t
  const panel = (a, b, d, D) => [[x(a, d), d], [x(b, d), d], [x(b, D), D], [x(a, D), D]]
  for (let j = 1; j < levels.length; j++) {
    const coping = j === levels.length - 1, strips = m.full && coping ? Math.ceil((width - inset) / .78) : 1
    for (let k = 0; k < strips; k++) {
      const d = inset + (width - inset) * k / strips, D = inset + (width - inset) * (k + 1) / strips
      const length = x(1, (d + D) / 2) - x(0, (d + D) / 2)
      const n = m.full ? Math.max(1, Math.round(length / (coping ? 1.17 : .94))) : 1
      for (const [a, b] of blocks(2 * n, n, n > 1 && (j + k) % 2)) {
        const shape = panel(a / (2 * n), b / (2 * n), d, D)
        const fields = { segment: index, course: j }
        if (coping) {
          ashlar(m, 'quay-coping', plane, shape, levels[j - 1], levels[j], fields, !k ? trim : undefined, .019)
        } else {
          const [[l], [r], [R], [L]] = shape, face = elevation(f)
          face.project = ([x, y], z) => {
            const t = (x - l) / (r - l)
            return at(x - (z + d) / (D - d) * ((L - l) * (1 - t) + (R - r) * t), z, y)
          }
          if (!inset) face.dress = (...args) => ironStain(f, ...args)
          ashlar(m, 'quay-course', face, box(l, r, levels[j - 1], levels[j]), -D, -d, fields, undefined, .021)
        }
      }
    }
  }
  m.plan.surfaces.push({ id: 'coping-' + m.plan.surfaces.length, role: 'coping', below: .23,
    points: panel(0, 1, inset, width).map(([s, d]) => xyz(at(s, -d, topY))) })
  if (!inset) wet(m, f, left(0), right(0), topY)
}

function wet(m, f, x, X, y) {
  const { waterY, at, v } = f, band = m.plan.quay.wetBand
  const low = band.bottomY, high = Math.min(y, band.topY)
  band.faces.push({ normal: xyz(v), points: [at(x, 0, low), at(X, 0, low), at(X, 0, high), at(x, 0, high)].map(xyz) })
}

function stairs(m, f) {
  const { at, plane, waterY, topY, first, last, index } = f, foot = waterY + lip
  const count = Math.ceil((topY - foot) / .179), rise = (topY - foot) / count
  const run = (count - 1) * going + landing
  if (last - first < run + 2.4) throw new RangeError('The stair needs a longer straight quay face.')
  const a = (first + last - run) / 2, b = a + run
  wall(m, f, f.start, () => a, 0)
  wall(m, f, () => a, () => b, recess)
  // Lay each backing course under the steps above it, reducing the
  // bond by one going at a time. The long bottom stone carries the landing.
  for (let i = count; i > 0; i--) {
    const length = i === count ? run : i * going
    const y = topY - (i + 1) * rise
    const n = m.full ? Math.max(1, Math.round(length / .78)) : 1
    for (const [j, k] of blocks(2 * n, n, n > 1 && i % 2)) {
      const p = box(a + length * j / (2 * n), a + length * k / (2 * n), i === count ? waterY - .26 : y - rise, y)
      ashlar(m, 'quay-backing', elevation(f), p, -recess, 0, { segment: index, course: i }, undefined, .012)
    }
  }
  for (let j = 0; j < count; j++) {
    const x = a + j * going, last = j === count - 1
    const X = last ? b : a + (j + 1) * going
    const y = topY - (j + 1) * rise, shape = [[x, 0], [X, 0], [X, recess], [x, recess]]
    const fields = { segment: index, step: j }
    const stone = ashlar(m, last ? 'quay-landing' : 'quay-step', plane, shape, y - rise, y, fields,
      j % 3 === 1 ? 0xb9ac94 : 0xaea08a, .019)
    m.plan.surfaces.push({ id: stone.id, role: last ? 'landing' : 'tread', below: rise,
      points: shape.map(([s, d]) => xyz(at(s, -d, y))) })
    wet(m, f, x, X, y)
  }
  wall(m, f, () => b, f.end, 0)
  m.plan.quay.stairs.push({ segment: index, count, rise, going, width: recess,
    top: xyz(at(a, -recess / 2, topY)), foot: xyz(at(b - landing / 2, -recess / 2, foot)) })
  return [[0, a], [b, f.length]]
}

// A hanging ring and an eye bolt at right angles. The bolt head bears
// on a square washer and the two rings touch at the lower inside edge.
function mooring(m, f, x) {
  const { at, u, v, topY } = f, y = topY - .417
  f.bolts.push(x)
  const plate = at(x, 0, y), centre = at(x, .099, y - .174)
  beam(m, 'ring-plate', 'metal', iron, plate, at(x, .019, y), .168, .18, { across: u })
  bar(m, 'ring-bolt', at(x, .019, y), at(x, .045, y), .053)
  eye(m, 'bolt-eye', at(x, .099, y), v, up, .054, .026)
  const ring = eye(m, 'mooring-ring', centre, u, up, .15, .034)
  m.plan.quay.rings.push({ id: ring.id, position: xyz(centre), direction: xyz(v) })
}

function fender(m, f, x, heightAt) {
  const { at, u, topY, waterY } = f
  const top = topY - .066 - .079 * random(m.plan.seed + Math.floor(x * 91))
  const p = at(x, .202), h = heightAt ? heightAt(p.x, p.z) : waterY - 1.08
  const bottom = Math.min(h, waterY - .37) - .47
  const levels = m.full ? [bottom, waterY - .18, waterY + .12, waterY + .336, top - .31, top - .073, top] : [bottom, top]
  const sections = levels.map(y => {
    const head = m.full && y === top, rub = m.full && y === waterY + .336
    const scale = head ? .72 : rub ? .956 : 1
    return { center: at(x, rub ? .197 : .202, y), across: u.clone().multiplyScalar(scale),
      vertical: f.v.clone().multiplyScalar(scale) }
  })
  const pile = member(m, 'quay-fender', 'wood', 0x855e44, sections, .225, .214, { bevel: .024 })
  m.plan.footings.push({ id: pile.id, position: xyz(p.setY(h)), embed: h - bottom, waterY })
  m.plan.quay.fenders.push({ id: pile.id, from: pile.from, to: pile.to })
  for (const y of [waterY - .054, top - .217]) {
    timber(m, 'fender-block', at(x - .134, .0475, y), at(x + .134, .0475, y), .095, .163, f.v, heart)
    if (!m.full) continue
    for (const sign of [-1, 1])
      beam(m, 'fender-strap', 'metal', iron, at(x + sign * .12, .095, y), at(x + sign * .12, .309, y),
        .015, .068, { across: u })
    beam(m, 'fender-band', 'metal', iron, at(x - .128, .316, y), at(x + .128, .316, y), .014, .068, { across: f.v })
    bar(m, 'fender-pin', at(x, .323, y), at(x, .341, y), .045, 'metal', 0x715341)
  }
}

export function buildQuay(kind, points, o, heightAt, site) {
  const width = measure(o.width, 'width', 1.6, 3.2, 2.1)
  const survey = reaches(points, width), first = survey[0], last = survey.at(-1)
  const waterY = gauge(o, site, first.at(first.length / 2, .07), 0)
  const topY = waterY + measure(o.height, 'height', .85, 2.4, 1.5)
  const selected = o.stairs ?? false
  if (typeof selected !== 'boolean' && (!Array.isArray(selected) || selected.some(i => !Number.isInteger(i) || !survey[i])))
    throw new RangeError('Use a boolean or an array of quay segment indices for stairs.')
  const longest = survey.reduce((a, b) => a.last - a.first >= b.last - b.first ? a : b)
  const quay = { width, waterY, topY, stairs: [], rings: [], fenders: [], sections: [],
    wetBand: { bottomY: waterY - .26, topY: waterY + .285, faces: [] } }
  const m = new Assembly({ kind, anchors: points, closed: false, detail: o.detail ?? 'full', seed: o.seed ?? 73,
    parts: [], footings: [], connectors: [], surfaces: [], width, quay, waterline: points.map(({ x, z }) => ({ x, z, y: waterY })) })
  for (const f of survey) {
    Object.assign(f, { topY, waterY, bolts: [], plane: planView(f) })
    const { index, length, start, end, at } = f
    const foundationY = foundation(m, f, heightAt)
    quay.sections.push({ front: [xyz(at(0, 0, topY)), xyz(at(length, 0, topY))],
      back: [xyz(at(start(width), -width, topY)), xyz(at(end(width), -width, topY))], foundationY })
    const cut = selected === true ? f === longest : selected && selected.includes(index)
    const runs = cut ? stairs(m, f) : [[0, length]]
    if (!cut) wall(m, f, start, end, 0)
    for (const [a, b] of runs) {
      const n = Math.max(1, Math.round((b - a) / 3.34))
      const l = Math.max(a + .66, f.inset + .14), r = Math.min(b - .66, f.outset - .14)
      const x = t => l + (r - l) * t / n
      if (b - a > 2.33 && r - l > .7) {
        for (let i = 0; i <= n; i++) fender(m, f, x(i), heightAt)
        for (let i = 0; i < n; i++) mooring(m, f, x(i + .5))
      } else fender(m, f, Math.min(f.outset - .14, Math.max(f.inset + .14, (a + b) / 2)), heightAt)
    }
  }
  for (const [f, sign, x] of [[first, -1, 0], [last, 1, last.length]])
    m.plan.connectors.push({ id: sign < 0 ? 'start' : 'end', width, position: xyz(f.at(x, -width / 2, topY)),
      direction: xyz(f.u.clone().multiplyScalar(sign)) })
  return finish(m, waterY)
}
