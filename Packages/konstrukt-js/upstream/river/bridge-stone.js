import { courseLevels } from '../castle/ashlar.js'
import { archFrame } from '../crossings/masonry.js'
import { random, up, xyz } from '../crossings/geometry.js'
import { heap, noise3 } from '../ruin/index.js'
import { box, clip, frame, place } from '../workshop/mill-parts.js'
import { ashlar, courses, elevation, planView, ring, slab, trim } from './ashlar.js'

const sides = [-1, 1]
const arris = 1.02, count = 23, breadth = 3.78

export function oldCrossing(f, sound, waterY, bed) {
  const end = f.length / 2, bank = 3.35, pier = sound ? 5.2 : 6
  const clear = (f.length - 2 * bank - pier - (sound ? 0 : 5.1)) / (sound ? 2 : 3)
  const c = sound ? 0 : end - bank - clear - pier / 2
  const left = { a: -end, b: -end + bank, id: 'left' }
  const right = { a: end - bank, b: end, id: 'right' }
  const middle = { a: c - pier / 2, b: c + pier / 2, id: 'pier' }
  const old = { a: left.b + clear, b: middle.a - clear, id: 'old-pier' }
  const spring = waterY + .94, r = clear / 2
  const high = sound ? waterY + 6.65 : spring + r + arris + 1.24
  const level = sound ? high : high - .84
  // The change of grade is a butt joint in all five longitudinals.
  // Its low end sits directly over the first short-strut saddle.
  const shortRun = .195 * clear
  const ramp = [old.a + 1.38, old.b + shortRun]
  const deck = x => sound ? level : high - Math.max(0, Math.min(1, (x - ramp[0]) / (ramp[1] - ramp[0]))) * .84
  const width = sound ? 2.65 : breadth
  const shoulder = sound ? waterY + 1.51 : spring + .65 * r
  const supports = sound ? [left, middle, right] : [left, old, middle, right]
  return { ...f, bed, end, sound, c, supports, old, middle, left, right, clear, spring, r, high, level,
    ramp, shortRun, deck, width, shoulder, waterY, seams: [], seats: [], arches: [], fallen: [], bearings: [], spans: [] }
}

function seam(f, kind, a, b, normal = f.v) {
  f.seams.push({ kind, from: xyz(a), to: xyz(b), normal: xyz(normal) })
}

function foundation(m, f, pier) {
  const { a, b, id } = pier, { at, bed, width: w, waterY, spring } = f, mid = (a + b) / 2
  const nose = id === 'pier', reach = nose ? 3.04 : 0
  let y = waterY - .15
  const probes = []
  for (let i = 0; i <= 8; i++) for (let j = 0; j <= 10; j++) {
    const x = a - .56 + (b - a + 1.12) * i / 8
    const z = -w - .56 + (2 * w + 1.12 + (reach ? reach + .224 : 0) * (1 - Math.abs(i / 4 - 1))) * j / 10
    const h = bed(x, z)
    y = Math.min(y, h)
    if (i % 4 === 0 && (j === 0 || j === 10)) probes.push({ index: i / 8, p: at(x, z, h), tip: nose && i === 4 && j === 10 })
  }
  const base = y - .92, levels = [base, waterY - .42, waterY + .26, spring - .19, spring]
  if (base < waterY - 38) throw new RangeError('Choose a shallower bed for the bridge footings.')
  const course = (row, extra, lo, hi) => {
    const x = a - extra, X = b + extra, z = w + extra
    const parts = courses(m, f, row ? 'pier-course' : 'foundation', x, X, -z, z, lo, hi, row, { pier: id }, 1.48,
      row === 3 ? trim : undefined)
    const tip = z + reach + extra * .4
    const cutwater = nose && ashlar(m, 'cutwater', planView(f), [[x, -z], [mid, -tip], [X, -z]], lo, hi,
      { course: row, pier: id }, row === 3 ? trim : undefined)
    if (!row) for (const probe of probes) {
      const { p, index } = probe
      const stone = probe.tip ? cutwater : parts[Math.min(parts.length - 1, Math.floor(index * parts.length))]
      m.plan.footings.push({ id: stone.id, position: xyz(p), embed: p.y - base })
    }
    if (nose && row === 1) {
      f.waterline = [[x, -z], [X, -z], [X, z], [mid, tip], [x, z], [x, -z]].map(([s, t]) => xyz(at(s, t, waterY)))
    }
  }
  for (const [j, extra] of [.56, .28, .04, .13].entries()) course(j, extra, levels[j], levels[j + 1])
  if (nose) {
    // The triangular nose is bonded to the pier below the spring.
    // The upper steps shrink back to the full-width backing wall.
    for (let i = 0; i < 5; i++) {
      const t = 1 - i * .148, half = (b - a) * .5 * t, z = w + reach * t
      const verts = [[mid - half, -w], [mid, -z], [mid + half, -w]]
      ashlar(m, 'cutwater-step', planView(f), verts, spring + i * .548, spring + (i + 1) * .548,
        { course: i }, i === 4 ? trim : undefined)
      if (i === 2) seam(f, 'ledge', at(mid - half, w, spring + 3 * .548), at(mid, z, spring + 3 * .548), up)
    }
    f.pier = { center: xyz(at(mid, 0, waterY)), width: b - a, footWidth: b - a + 1.12,
      foundationY: base, bedY: bed(mid, 0), waterline: f.waterline }
  }
}

function arc(f, start, end) {
  const site = { at: x => f.at(x, 0), frame: () => ({ forward: f.u.clone() }) }
  const a = archFrame(site, start, end, f.spring, f.spring, (end - start) / 2)
  const point = (i, d = 0) => {
    const p = a.point(a.thetaAt(i / count), a.radius + d)
    return [p.s, p.y]
  }
  return { point, radius: a.radius }
}

function wedge(m, f, arch, i, z, Z, role, course, limit, fracture = 0, flush = false) {
  const { point } = arch
  let outline = [point(i), point(i + 1), point(i + 1, arris), point(i, arris)]
  // A snapped inner edge on the last exposed stone. Keep the entire
  // outer bearing against the backing and the bed on the preceding wedge.
  if (fracture) {
    const k = fracture > 0 ? 1 : 0
    const cut = (j, t) => outline[k].map((p, a) => p + (outline[j][a] - p) * t)
    const p = cut(1 - k, .23 + random(83 * i + course) * .44)
    const q = cut(3 - k, .21 + random(59 * i + course) * .52)
    outline.splice(k, 1, ...(k ? [p, q] : [q, p]))
  }
  if (limit !== undefined) outline = clip(outline, (x, y) => limit - y)
  if (outline.length < 3) return
  const key = i === (count - 1) / 2
  const lip = key ? .124 : .055 + .026 * random(i * 35 + m.plan.seed)
  const front = Z === f.width && !flush ? lip : 0
  const piece = ashlar(m, key ? 'keystone' : role, elevation(f), outline,
    z - (z === -f.width ? lip : 0), Z + front,
    { course, wedge: i }, key ? 0xd5c4a4 : ring, .056)
  if (Z === f.width && i % 2 === 0) {
    const P = ([x, y]) => f.at(x, Z + front, y)
    seam(f, 'joint', P(outline[0]), P(outline.at(-1)))
  }
  return piece
}

// Lay a level course out to the exact chord on the back of the ring.
// At a springing the first backing stone is triangular.
function fill(m, f, fixed, p, q, z, Z, row, role) {
  const run = Math.max(Math.abs(fixed - p[0]), Math.abs(fixed - q[0]))
  if (run < .001 || q[1] - p[1] < .001) return
  const n = m.full ? Math.max(1, Math.round(run / 1.27)) : 1
  const delta = Math.min(Math.abs(fixed - p[0]), Math.abs(fixed - q[0]))
  const sign = q[0] > fixed ? 1 : -1
  const root = [[fixed, p[1]], p, q, [fixed, q[1]]]
  const breaks = [0]
  for (let k = 1; k < n; k++) {
    const x = (k - (row % 2 ? .38 : 0)) * run / n
    if (x + .24 < delta) breaks.push(x)
  }
  breaks.push(run)
  for (let j = 1; j < breaks.length; j++) {
    const polygon = clip(clip(root, x => (x - fixed) * sign - breaks[j - 1]), x => breaks[j] - (x - fixed) * sign)
    if (polygon.length >= 3) ashlar(m, role, elevation(f), polygon, z, Z, { course: row })
  }
}

function intact(m, f) {
  const { left, old, width: w, at, high } = f, arch = arc(f, left.b, old.a)
  const { point } = arch, a = left.a, b = old.a + 1.85
  const bands = m.full ? [-w, -w + 1.18, -.56, w - 1.31, w] : [-w, w]
  const soffit = [], ids = []
  for (let i = 0; i < count; i++) {
    for (let k = 1; k < bands.length; k++)
      ids.push(wedge(m, f, arch, i, bands[k - 1], bands[k], 'voussoir', k).id)
    const p = (i, z) => { const [x, y] = point(i); return xyz(at(x, z, y)) }
    soffit.push([p(i, -w), p(i + 1, -w), p(i + 1, w), p(i, w)])
  }
  const half = (count - 1) / 2
  for (let i = 0; i < half; i++) {
    fill(m, f, a, point(i, arris), point(i + 1, arris), -w, w, i, 'spandrel')
    fill(m, f, b, point(count - i, arris), point(count - i - 1, arris), -w, w, i, 'spandrel')
  }
  const crown = point(half, arris)[1]
  courses(m, f, 'cornice', a, b, -w - .128, w + .128, crown, high - .74, 0, {}, 1.52, trim)
  // Two short, damaged returns of the old parapet, outboard of the new route.
  for (const side of sides) {
    let x = a + (side < 0 ? 1.26 : .04)
    const z = side * (w - .28)
    for (let i = 0; i < 12 && x + 1.32 < b; i++) {
      const size = .82 + random(567 + i * 19 + side) * .66
      const height = .38 + random(i + side * 31) * .48
      if (i !== 3 && i !== 8) {
        ashlar(m, 'broken-parapet', elevation(f), box(x, x + size, high - .74, high - .74 + height),
          z - .29, z + .29, { side })
        seam(f, 'fracture', at(x, z, high - .74 + height), at(x + size, z, high - .74 + height), up)
      }
      x += size
    }
  }
  f.arches.push({ type: 'complete', radius: arch.radius, start: xyz(at(left.b, 0, f.spring)),
    end: xyz(at(old.a, 0, f.spring)), partIds: ids })
  f.soffit = soffit
}

function stump(m, f, x, sign, fallen, nose) {
  const arch = arc(f, sign > 0 ? x : x - f.clear, sign > 0 ? x + f.clear : x)
  const { at, width: w, shoulder } = f, ids = []
  const index = i => sign > 0 ? i : count - i
  const point = i => arch.point(index(i), arris)
  const bands = [-w, -2.96, -2.04, 2.04, 2.88, w]
  const ends = fallen ? [3, 5, 6, 4, 3] : sign > 0 ? [4, 6, 6, 7, 6] : [5, 7, 6, 5, 4]
  for (let k = 0; k < bands.length - 1; k++) {
    const limit = k === 2 ? shoulder : undefined
    const n = ends[k], z = bands[k], Z = bands[k + 1]
    for (let i = 0; i < n; i++) {
      const part = wedge(m, f, arch, sign > 0 ? i : count - 1 - i, z, Z, 'broken-voussoir', k, limit,
        i === n - 1 && k !== 2 ? sign : 0, nose && i < 4)
      if (part) ids.push(part.id)
      const p = point(i), q = point(i + 1)
      if (limit !== undefined && p[1] >= limit) continue
      if (limit !== undefined && q[1] > limit) {
        q[0] = p[0] + (q[0] - p[0]) * (limit - p[1]) / (q[1] - p[1])
        q[1] = limit
      }
      fill(m, f, x - sign * arris, p, q, z, Z, i, 'arch-backing')
      if (i === n - 1 && k !== 2)
        seam(f, 'fracture', at(q[0], z, q[1]), at(q[0], Z, q[1]), up)
    }
  }
  const start = xyz(at(x, 0, f.spring))
  const tip = xyz(at(x + sign * .85, 0, shoulder))
  f.arches.push({ type: 'stump', start, end: tip, radius: arch.radius, partIds: ids })
}

function tower(m, f, pier) {
  const { a, b, id } = pier, { width: w, spring, level, sound, at } = f
  let lo = a, hi = b
  if (!sound) {
    lo = id === 'old-pier' ? a + 1.85 : a + arris
    if (id !== 'right') hi -= arris
  }
  const cap = level - .74, core = cap - .45
  const y = courseLevels(spring, core, { height: [.47, .684], seed: m.plan.seed })
  const broken = id === 'right' && !sound
  for (let j = 1; j < y.length; j++) {
    const span = j / (y.length - 1)
    const z = broken ? 1.96 : w
    courses(m, f, 'tower-course', lo, hi, -w, z, y[j - 1], y[j], j, { pier: id })
    if (broken && span < .76) {
      const setback = (hi - lo) * Math.max(0, span - .26) * 1.45
      const edge = w - Math.max(0, span - .22) * 1.35
      courses(m, f, 'fractured-course', lo + setback, hi, z, edge, y[j - 1], y[j], j, { pier: id })
      seam(f, 'fracture', at(lo + setback, z, y[j]), at(lo + setback, edge, y[j]), up)
    }
    if (j % 2) seam(f, 'joint', at(lo, z, y[j]), at(hi, z, y[j]))
  }
  const pad = id === 'pier' ? .34 : .21
  const x = lo - (id === 'left' || id === 'old-pier' ? 0 : pad)
  const X = hi + (id === 'right' ? 0 : pad)
  const z = broken ? 2.06 : w
  courses(m, f, 'pier-cap', x, X, -w - .12, z + .12, core, cap, 0, { pier: id }, 1.18, trim)
  return [x, X]
}

function fallen(m, f, a, b, i) {
  const ridge = heap([[a + 2.32, 3.19, .67, 2.32, .76], [b - 2.72, 4.12, .91, 2.45, .81]], { rough: .7 })
  const sites = [[.175, 4.23], [.36, 2.38], [.487, -2.36], [.57, 5.17], [.79, 4.27],
    [.832, 1.55], [.623, 1.304]].map(([t, z]) => [a + (b - a) * t, z])
  const plane = planView(f)
  for (const [j, [x, z]] of sites.entries()) {
    const angle = 5 * noise3(x, z, f.fallen.length + m.plan.seed % 61), c = Math.cos(angle), s = Math.sin(angle)
    const width = 2 * f.r * Math.sin(Math.PI / (count * 2)), outer = width * (f.r + arris) / f.r
    const outline = [[-width / 2, -.51], [width / 2, -.51], [outer / 2, .51], [-outer / 2, .51]]
      .map(([u, v]) => [x + u * c - v * s, -z + u * s + v * c])
    // Each wedge rests on a different arris. Sink the lowest corner
    // slightly into the bed so the break reads in shallow water.
    const tip = .19 + random(567 + i * 41 + j * 7) * .96
    const axis = f.v.clone().multiplyScalar(c).addScaledVector(f.u, s)
    const lean = frame(f.at(x, z), plane.e.clone().applyAxisAngle(axis, tip),
      plane.y.clone().applyAxisAngle(axis, tip), up.clone().applyAxisAngle(axis, tip))
    const local = outline.map(([u, w]) => [u - x, w + z])
    const d = .37 + .17 * random(i + 39 * j)
    let lift = -Infinity, contact
    for (const [a, b] of local) {
      const p = place(lean, a, b, -d), delta = p.clone().sub(lean.o)
      const y = f.bed(x + delta.dot(f.u), z + delta.dot(f.v)) - p.y
      if (y > lift) { lift = y; contact = p }
    }
    lean.o.y = lift - .219 - .13 * random(76 + j)
    contact.y += lean.o.y
    const rock = ashlar(m, 'fallen-voussoir', lean, local, -d, d,
      { span: i, bedY: f.bed(x, z) }, ring, .096)
    f.fallen.push({ id: rock.id, position: xyz(contact), span: i })
  }
  if (!m.full) return
  for (let k = 0; k < 40; k++) {
    const x = a + 1.3 + (b - a - 2.6) * random(m.plan.seed + k * 213)
    const z = 2.1 + 3.67 * random(m.plan.seed + k * 349)
    const h = ridge(x, z)
    if (h < .1 || sites.some(([u, v]) => Math.hypot(x - u, z - v) < 1.24)) continue
    const w = .094 + .126 * h
    const y = f.bed(x, z) - .085
    ashlar(m, 'masonry-chip', plane, slab(x - w, x + w, z - w, z + w), y, y + .113 + .32 * h)
    sites.push([x, z])
  }
}

export function buildStone(m, f) {
  for (const p of f.supports) foundation(m, f, p)
  if (!f.sound) intact(m, f)
  for (const p of f.supports) {
    if (p === f.left && !f.sound) continue
    p.cap = tower(m, f, p)
  }
  const pairs = [[f.sound ? f.left : f.old, f.middle], [f.middle, f.right]]
  for (const [i, [a, b]] of pairs.entries()) {
    if (!f.sound) {
      stump(m, f, a.b, 1, false, a === f.middle)
      stump(m, f, b.a, -1, b === f.right, b === f.middle)
      fallen(m, f, a.b, b.a, i)
    }
    f.spans.push([a.b, b.a])
  }
}
