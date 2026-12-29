import { tree } from './avenue.js'
import { battery } from './battery.js'
import { garrison } from './garrison.js'
import { beds, revetment } from './revetment.js'
import { rng } from './textures.js'
import { counts } from '../limits.js'
import { offset, planeMap, roundMap } from './stonework.js'
import { ridgedHouse, ring, stairs } from './parts.js'
import { point, starFortPlan } from './star-plan.js'

const up = [0, 1, 0]
const xyz = ([x, z], h) => [x, h, z]
const between = (a, b, t) => a.map((v, i) => v + (b[i] - v) * t)

// Join two mitred courses. The same corner is shared by both adjoining fronts.
function strip(s, mat, a, b, c, d, low, high, normal = up, foot = -2) {
  const P = [xyz(a, low), xyz(b, low), xyz(c, high), xyz(d, high)]
  const L = Math.hypot(a[0] - b[0], a[1] - b[1])
  const uv = normal === up ? P.map(([x, , z]) => [x, z]) : [[0, low], [L, low], [L, high], [0, high]]
  const wear = P.map(([, y]) => [y - foot, 6 - y])
  s.quad(mat, P, uv, wear, [normal])
}

// End sections follow the bisectors so the banquette cannot project beyond
// the scarp at a narrow salient. The gate returns stay square.
function mitred(map, left, right) {
  const L = map.length
  const wall = (u, y, d = 0) => map(u + d * (left + (right - left) * u / L), y, d)
  Object.defineProperty(wall, 'length', { value: L })
  return Object.assign(wall, { normal: map.normal, tangent: map.tangent, du: Infinity })
}

function parapet(s, map, h, full, far) {
  const L = map.length
  s.box('earth', map, 0, L, h - .08, h + (far ? 1.8 : .85), 0, 3)
  if (far) return
  s.box('paving', map, 0, L, h - .03, h + .42, 3, 4.3)
  const n = Math.max(1, Math.round(L / 13))
  for (let k = 0; k <= n; k++) {
    const a = k ? (k - .5) * L / n + .65 : 0, b = k < n ? (k + .5) * L / n - .65 : L
    s.extrude('earth', map, a, b, [[0, h + .85], [.24, h + 1.61], [2.77, h + 1.77], [3, h + .85]])
    s.extrude('grass', map, a, b, [[.18, h + 1.59], [.29, h + 1.79], [2.73, h + 1.98], [2.84, h + 1.74]])
    if (full) for (const u of [a, b - .32]) s.box('brick', map, u, u + .32, h + .85, h + 1.81, -.07, 3.08)
    if (k === Math.floor(n / 2) && L > 29 && h === 6) battery(s, map, (k + .5) * L / n, h, full)
  }
}

function turret(s, c, full) {
  const m = roundMap(c, 1.15, 0, 2 * Math.PI, { segment: full ? .32 : .65 })
  const openings = Array.from({ length: 4 }, (_, i) => ({ u: (i + .5) * m.length / 4, w: .26, v: 8.3, h: .68 }))
  s.extrude('dressed', m, 0, m.length, [[.95, 4.2], [-.15, 6.4], [-.15, 6.7], [1.15, 6.7]], { caps: false })
  s.panel('dressed', m, 0, m.length, 6.7, 9.65, { openings })
  if (full) {
    for (const y of [6.8, 8.15, 9.5]) s.string('dressed', m, 0, m.length, y, { project: .12, height: .14 })
    const finial = roundMap(c, .09, 0, Math.PI * 2, { segment: .08 })
    s.panel('iron', finial, 0, finial.length, 10.95, 11.6)
    s.cap('iron', ring(c, .09, 8), 11.6)
  }
  s.extrude('slate', m, 0, m.length, [[-.21, 9.65], [-.21, 9.8], [.25, 10.55], [1.15, 11.1]], { caps: false })
}

function reeds(s, m, random, gate) {
  for (let u = 5; u < m.length - 4; u += 9 + random() * 24) {
    if (gate && Math.abs(u + 3 - m.length / 2) < 9) continue
    for (let k = 0; k < 64; k++) {
      const x = u + random() * 6, z = .15 + random() ** 2 * 1.8, h = .35 + random() * 1.12
      const w = .045 + random() * .048
      s.tri('leaf', [m(x - w, -2.12, z), m(x + w, -2.12, z), m(x + .42 * random(), h - 2, z + .3)],
        [[0, 0], [1, 0], [.5, 1]], [[0, 0], [0, 0], [1, 1]])
    }
  }
}

function palisade(s, a, b, random) {
  const m = planeMap(a, b)
  s.box('timber', m, 0, m.length, .72, .87, .27, .39)
  for (let u = .18; u < m.length; u += .58 + random() * .1) {
    const top = 1.7 + random() * .31, tip = m(u, top + .32, .16)
    const ring = [[-.115, .04], [.115, .04], [.115, .28], [-.115, .28]]
    for (let k = 0; k < 4; k++) {
      const [x, d] = ring[k], [y, e] = ring[(k + 1) % 4]
      const A = m(u + x, top, d), B = m(u + y, top, e)
      s.quad('timber', [m(u + x, 0, d), A, B, m(u + y, 0, e)], [[u, 0], [u, top], [u + .22, top], [u + .22, 0]])
      s.tri('timber', [A, tip, B], [[u, top], [u + .1, top + .32], [u + .22, top]])
    }
  }
}

function outworks(s, plan, wet, full, far, random) {
  const { counter, islands } = plan
  if (wet) {
    const score = ([x, z]) => x + z * .45
    let best = Infinity
    for (let i = 3; i < counter.length; i++) {
      const a = counter[i], b = counter[(i + 1) % counter.length]
      const cost = score(a) + score(b)
      if (cost < best) {
        best = cost
        plan.inlet = [a, b]
      }
    }
  }
  s.cap(wet ? 'water' : 'earth', counter, wet ? -2 : -4)
  const way = offset(counter, 7), crest = offset(counter, 10), toe = offset(counter, 46)
  for (let i = 0; i < counter.length; i++) {
    const j = (i + 1) % counter.length, a = counter[i], b = counter[j], m = planeMap(a, b)
    const gate = i === 1, w = planeMap(way[i], way[j]), L = w.length
    if (wet && full) reeds(s, m, random, gate)
    const openings = plan.inlet?.[0] === a ? [
      { u: m.length / 2, w: 4.2, v: -2.65, h: 2.39, head: 'segment', rise: 1.16, depth: 8, trim: true }
    ] : []
    s.panel('rubble', planeMap(b, a), 0, m.length, -4, 0, { foot: wet ? -2 : -4, openings })
    const road = [a, b, way[j], way[i]].map(q => xyz(q, 0))
    s.quad('track', road, [[0, 0], [m.length, 0], [m.length, 7], [0, 7]], null, [up])
    if (full) {
      const mid = m.length / 2
      for (const [l, r] of gate ? [[0, mid - 3], [mid + 3, m.length]] : [[0, m.length]])
        s.box('dressed', m, l, r, -.17, .11, -.38, .05)
      for (let x = 1; x < m.length; x += 3 + random() * 5) {
        if (gate && Math.abs(x - m.length / 2) < 6) continue
        const d = random() < .64 ? -6.46 : -.63
        for (let k = 0; k < 18; k++) {
          const u = x + random() * 1.45, z = d + random() * .32
          s.tri('leaf', [m(u, 0, z), m(u + .036, 0, z), m(u + random() * .13, .09 + random() * .26, z + .08)],
            [[0, 0], [1, 0], [.5, 1]])
        }
      }
    }
    // Widen the covered way into a triangular assembly ground.

    const bay = !gate && L > 42 ? 6 : 0
    const edge = (u, depth) => point(w, u * L, -depth)
    const rim = [way[i], edge(.35, 0), edge(.5, bay), edge(.65, 0), way[j]]
    if (bay) s.cap('earth', rim.slice(1, 4), 0)
    const lip = [crest[i], edge(.35, 3), edge(.5, bay + 3), edge(.65, 3), crest[j]]
    const heights = [i === 2 ? 0 : 1.6, 1.6, 1.6, 1.6, j === 1 ? 0 : 1.6]
    if (gate) heights.fill(0)
    for (let k = 0; k < 4; k++) {
      const t = [0, .35, .5, .65, 1], at = v => between(toe[i], toe[j], t[v])
      if (full && !gate) palisade(s, rim[k], rim[k + 1], random)
      const ridge = v => xyz(lip[v], heights[v])
      const turf = P => s.quad('grass', P, P.map(([x, , z]) => [x, z]), null, [up])
      turf([xyz(rim[k], 0), xyz(rim[k + 1], 0), ridge(k + 1), ridge(k)])
      const slope = (v, t) => {
        const height = heights[v], grade = gate ? t : t * (2 - t)
        return xyz(between(lip[v], at(v), t), height - (height + 4) * grade)
      }
      const steps = far ? 1 : 6
      for (let l = 0; l < steps; l++) {
        const a = l / steps, b = (l + 1) / steps
        turf([slope(k, a), slope(k + 1, a), slope(k + 1, b), slope(k, b)])
      }
    }
    if (gate) {
      const road = planeMap(a, b), u = road.length / 2
      const p = (x, d) => point(road, u + x, -d)
      for (const [start, end, h] of [[0, 10, 0], [10, 46, -4]]) {
        const P = [xyz(p(-3.5, start), .035), xyz(p(3.5, start), .035),
          xyz(p(3.5, end), h + .035), xyz(p(-3.5, end), h + .035)]
        s.quad('track', P, [[start, 0], [start, 7], [end, 7], [end, 0]], null, [up])
      }
    }
    if (!far && bay) for (const u of [.27, .73]) {
      s.box('earth', w, L * u - 1, L * u + 1, -.1, 1.45, 0, 5)
      s.box('grass', w, L * u - 1, L * u + 1, 1.45, 1.6, 0, 5)
    }
  }
  for (const q of islands) {
    s.cap('grass', q, 3)
    for (let i = 0; i < 3; i++) {
      const m = planeMap(q[i], q[(i + 1) % 3])
      s.panel('stone', m, 0, m.length, -4, 3)
      if (i < 2) parapet(s, m, 3, full, far)
    }
  }
}

function access(s, map, routes) {
  const mid = map.length / 2
  for (const sign of [-1, 1]) {
    const u = mid + sign * Math.min(20, mid - 5)
    const a = point(map, u, sign < 0 ? 48 : 25), b = point(map, u, 12)
    if (sign < 0) {
      const m = planeMap(a, b, { slope: 6 / 36 })
      s.box('paving', m, 0, 36, -.22, 0, -2.5, 2.5)
      for (const d of [-2.5, 2.5]) {
        s.box('dressed', m, 0, 36, -.23, .21, d - .15, d + .15)
        const p = point(m, 0, d), q = point(m, 36, d)
        s.tri('rubble', [xyz(p, -.22), xyz(q, -.22), xyz(q, 5.8)], [[0, 0], [36, 0], [36, 6]], null, m.normal().map(v => d < 0 ? v : -v))
      }
    } else stairs(s, { a: [...a, 0], b: [...b, 6], width: 3 })
    routes.push({ kind: sign < 0 ? 'ramp' : 'stairs', from: xyz(a, 0), to: xyz(b, 6) })
  }
}

// The round-headed opening carries its intrados, jambs and floor through the
// full thickness. The two half vaults meet at the centre of the passage.
function gatehouse(s, m, full, routes, span) {
  const u = m.length / 2, p = (x, d) => point(m, u + x, d)
  const front = planeMap(p(-7, -2), p(7, -2)), rear = planeMap(p(7, 12), p(-7, 12))
  for (const map of [front, rear]) {
    s.panel('dressed', map, 0, 14, -4, 6, { openings: [
      { u: 7, v: 0, w: 5, h: 5, head: 'round', back: null, depth: 7, trim: true, trimWidth: .45 }
    ] })
    for (const x of [1, 12]) s.box('stone', map, x, x + 1, -4, 6, -.35, 0)
    s.string('dressed', map, -.4, 14.4, 5.75, { project: .55 })
    if (full) {
      for (const x of [1.5, 12.5]) {
        for (let y = .4; y < 5.35; y += .55)
          s.box('dressed', map, x - .58, x + .58, y, y + .48, -.46, -.28)
        s.box('dressed', map, x - .83, x + .83, 5.46, 5.76, -.58, -.27)
      }
      for (let i = 0; i < 17; i++) {
        const a = i * Math.PI / 17, b = a + Math.PI / 17 - .008
        const p = (t, r) => [7 + Math.cos(t) * r, 2.5 + Math.sin(t) * r]
        const centre = i === 8
        s.bar('dressed', map, p(a, 2.74), p(b, 2.74), centre ? .72 : .49, centre ? -.34 : -.18, -.01)
      }
    }
  }
  for (const x of [-7, 7]) {
    const side = x < 0 ? planeMap(p(x, 0), p(x, -2)) : planeMap(p(x, -2), p(x, 0))
    s.panel('stone', side, 0, 2, -4, 6)
  }
  s.box('paving', m, u - 7, u + 7, 5.96, 6, -2, 0)
  const windows = [2, 5, 9, 12].map(x => ({ u: x, v: 7, h: 1.9, w: 1, back: 'glass', lights: 2, trim: true }))
  ridgedHouse(s, { quad: [p(-7, -2), p(7, -2), p(7, 5), p(-7, 5)], base: 6, eaves: 4, wall: 'plaster',
    quoin: full, openings: { 0: windows, 2: windows },
    chimneys: full ? [{ at: .13, mat: 'brick' }, { at: .87, mat: 'brick' }] : [] })
  if (full) {
    for (const o of windows) {
      for (const sign of [-1, 1]) {
        const x = o.u + sign * .82
        s.box('door', front, x - .245, x + .245, 7, 8.9, -.11, .01)
        for (const y of [7.28, 8.54]) s.box('iron', front, x - .21, x + .21, y, y + .06, -.135, -.11)
      }
    }
    s.gablet('dressed', front, 7, 4.65, 5.98, 6.32, 1.37, .68)
    s.box('brick', front, 6.5, 7.5, 5.94, 6.96, -.79, -.58)
    s.box('iron', front, 6.85, 7.15, 6.22, 6.65, -.81, -.74)
    s.string('dressed', front, -.18, 14.18, 9.55, { project: .36, height: .33 })
  }
  s.box('timber', m, u - 2.35, u + 2.35, -.4, full ? -.12 : 0, -span, -2)
  if (full) {
    const deck = planeMap(p(0, -span), p(0, -2))
    const fixed = span - 9
    for (const [a, b, mat] of [[0, fixed, 'timber'], [fixed, span - 2, 'door']]) {
      const count = Math.ceil((b - a) * 3), step = (b - a) / count
      for (let k = 0; k < count; k++) s.box(mat, deck, a + k * step, a + (k + 1) * step, -.12, 0, -2.35, 2.35)
    }
    for (const x of [-1.9, 1.9]) s.box('iron', m, u + x - .09, u + x + .09, 0, .023, -9, -2)
  }

  for (const x of [-2.15, 2.15]) {
    for (let d = 9; d < span; d += 4) s.box('timber', m, u + x - .16, u + x + .16, -4, 1, -d - .16, -d + .16)
    s.box('timber', m, u + x - .1, u + x + .1, .9, 1.06, -span, -9)
    if (full) {
      const rail = planeMap(p(x, -span), p(x, -9))
      for (let d = 9; d < span; d += 4) {
        s.box('iron', m, u + x - .18, u + x + .18, .71, .82, -d - .18, -d + .18)
        if (d + 4 < span) s.bar('timber', rail, [span - d - 4, .11], [span - d, .86], .12, -.065, .065)
      }
    }
    const chain = planeMap(p(x, -9), p(x, -2), { slope: 4.5 / 7 })
    s.box('iron', m, u + x - .16, u + x + .16, 4.25, 4.85, -2.12, -1.97)
    s.box('iron', chain, 0, 7, 0, .11, -.05, .05)
  }
  routes.push({ kind: 'gate', from: xyz(p(0, -span - 7), 0), to: xyz(p(0, 18), 0) })
}

function quarters(s, m, full, far) {
  for (const magazine of [false, true]) {
    const x = m.length / 2 + (magazine ? 16 : -34), width = magazine ? 15 : 30
    const p = (u, d) => point(m, x + u, 55 + d)
    const openings = []
    if (!far) for (let u = 1.5; u < width; u += 3) {
      const door = Math.abs(u - width / 2) < 1.6
      openings.push({ u, v: door ? 0 : magazine ? 2.4 : 1, w: door ? 1.55 : magazine ? .45 : 1,
        h: door ? 2.6 : magazine ? .65 : 1.75, head: 'segment', trim: full, back: door ? 'door' : 'glass', bars: magazine ? 2 : 0 })
      if (!magazine) openings.push({ u, v: 4.1, w: 1, h: 1.7, lights: 2, trim: full, back: 'glass' })
    }
    ridgedHouse(s, { quad: [p(0, 0), p(width, 0), p(width, 10), p(0, 10)], base: 0,
      eaves: magazine ? 4 : 7, pitch: .6, wall: magazine ? 'stone' : 'plaster', roof: magazine ? 'slate' : 'tiles',
      quoin: full, openings: { 0: openings, 2: openings } })
  }
}

export function starFort(s, options = {}) {
  const { seed = 1, detail = 'full', wet = true, orillons = false } = options
  counts({ seed }, 0, Number.MAX_SAFE_INTEGER)
  if (!['full', 'low', 'far'].includes(detail)) throw new RangeError('Choose full, low or far detail.')
  const plan = starFortPlan(options), { trace, inner } = plan, routes = []
  const full = detail === 'full', far = detail === 'far', foot = offset(trace, 1.65)
  const shift = s.shift
  let state = seed
  outworks(s, plan, wet, full, far, rng(seed))
  s.cap('grass', inner, 0)
  const verge = offset(trace, -4.5), road = offset(trace, -9.1)
  const bank = offset(trace, -20).map((q, i) => [2, 3].includes(i % 5) ? inner[i] : q)
  const court = garrison(s, plan, options, full, far)
  for (let i = 0; i < trace.length; i++) {
    state = (Math.imul(state, 1664525) + 1013904223) >>> 0
    s.shift = shift + state / 4294967296 * 15
    const j = (i + 1) % trace.length, a = trace[i], b = trace[j], m = planeMap(a, b)
    const rear = planeMap(inner[j], inner[i]), mid = m.length / 2
    const gate = i === 2, curtain = i % 5 === 2
    strip(s, 'grass', a, b, inner[j], inner[i], 6, 6)
    if (!far) {
      const path = [verge[i], verge[j], road[j], road[i]].map(p => xyz(p, 6.023))
      const plants = rng(state ^ 173)
      for (let t = 10; t < rear.length - 9; t += 11) {
        const d = Math.abs(t - rear.length / 2)
        if (d < 7 || curtain && (d < 10 || Math.abs(d - 20) < 6 || gate && Math.abs(d - mid / 2) < 6)) continue
        tree(s, point(rear, t, 1.65), plants, false, .82 + plants() * .28, 6)
      }
      if (full) for (let d = 2; d < rear.length - 2; d += 1.2 + plants() * 4) {
        if (curtain && Math.abs(d - rear.length / 2) < 25) continue
        for (let k = 0; k < 15; k++) {
          const u = d + plants() * 1.65, v = 2.31 + plants() * .66
          s.tri('leaf', [rear(u, 6, v), rear(u + .036, 6, v), rear(u + plants() * .24, 6.05 + plants() * .21, v + .067)],
            [[0, 0], [1, 0], [0, 1]])
        }
      }
      s.quad('track', path, [[0, 0], [m.length, 0], [m.length, 7], [0, 7]], null, [up])
    }
    if (!curtain) strip(s, 'grass', inner[i], inner[j], bank[j], bank[i], 5.99, 0)
    const scarp = (A, B, C, D) => revetment(s, m, A, B, C, D, wet ? -2 : -6, full)
    if (full) {
      // Alternate headers and stretchers on the actual batter at each arris.
      for (let k = 0; k < beds.length - 2; k++) {
        const y = beds[k], top = beds[k + 1] - .02
        for (const end of [0, 1]) {
          const corner = end ? j : i, sign = end ? -1 : 1
          const length = (k + end) % 2 ? .58 : 1.04
          const at = (v, u) => {
            const q = between(foot[corner], trace[corner], (v + 4) / 10)
            const [tx, , tz] = m.tangent()
            return [q[0] + tx * u * sign + tz * .035, q[1] + tz * u * sign - tx * .035]
          }
          strip(s, 'dressed', at(y, 0), at(y, length), at(top, length), at(top, 0), y, top, m.normal())
        }
      }
    }
    if (full) {
      const random = rng(state)
      for (let u = 8; u < m.length - 4; u += 14 + random() * 14) {
        if (gate && Math.abs(mid - u) < 9) continue
        s.box('dressed', m, u - .41, u + .41, 4.65, 5.19, -.74, -.12)
        s.box('void', m, u - .25, u + .25, 4.83, 5.14, -.755, -.74)
        for (let v = 0; v < 3; v++) {
          const length = 6 + Math.floor(random() * 14)
          let x = u - .25 + v * .25
          const at = (u, y, d = 0) => m(u, y, (y - 6) * .165 - .039 - d)
          for (let k = 0; k < length; k++) {
            const y = 4.7 - .14 * k, next = x + random() * .14 - .07
            const dir = k % 2 ? 1 : -1, w = .06 + random() * .14
            s.quad('leaf', [at(x, y), at(x + .018, y), at(next + .018, y - .14), at(next, y - .14)],
              [[0, 0], [1, 0], [1, 1], [0, 1]])
            s.quad('leaf', [at(x, y), at(x + dir * w, y - .032, .04), at(x + dir * w, y - w, .107), at(x, y - w * .6, .05)],
              [[0, 0], [1, 0], [1, 1], [0, 1]])
            x = next
          }
        }
      }
    }
    if (gate) {
      scarp(foot[i], point(m, mid - 7, -1.65), point(m, mid - 7, 0), a)
      scarp(point(m, mid + 7, -1.65), foot[j], b, point(m, mid + 7, 0))
      gatehouse(s, m, full, routes, plan.fronts[0].ditch)
      if (!court.plots.length) quarters(s, m, full, far)
    } else scarp(foot[i], foot[j], b, a)
    const openings = []
    if (!gate && curtain && !far) {
      for (let u = rear.length / 2 - 6; u <= rear.length / 2 + 6; u += 6)
        openings.push({ u, v: 0, w: 4, h: 4.4, head: 'round', depth: 9, set: 9, back: 'brick', trim: full })
    }
    if (gate) {
      s.panel('rubble', rear, 0, rear.length / 2 - 7, 0, 6)
      s.panel('rubble', rear, rear.length / 2 + 7, rear.length, 0, 6)
    } else s.panel('rubble', rear, 0, rear.length, 0, 6, { openings })
    if (full) for (const o of openings) {
      s.panel('brick', rear, o.u - 2, o.u + 2, 0, 4.4, { d: 1.2, openings: [
        { u: o.u, v: .02, h: 3.46, w: 2.65, head: 'round', back: 'door', trim: true }
      ] })
      for (const v of [.52, 2.1]) s.box('iron', rear, o.u - 1.27, o.u + 1.27, v, v + .1, 1.47, 1.54)
    }
    if (curtain && !far) access(s, m, routes)
    const [tx, , tz] = m.tangent()
    const cut = k => ((inner[k][0] - trace[k][0]) * tx + (inner[k][1] - trace[k][1]) * tz) / 12
    for (const [l, r] of gate ? [[0, mid - 7], [mid + 7, m.length]] : [[0, m.length]]) {
      const wall = planeMap(point(m, l, 0), point(m, r, 0))
      if (!far) s.string('dressed', wall, 0, r - l, 5.7, { height: .35, project: .38 })
      parapet(s, mitred(wall, l === 0 ? cut(i) : 0, r === m.length ? cut(j) : 0), 6, full, far)
    }
    if (!far && i % 5 === 0) turret(s, a, full)
    if (orillons && (i % 5 === 1 || i % 5 === 4)) {
      const round = roundMap(a, 5, 0, Math.PI * 2, { segment: full ? .6 : 1.5 })
      s.panel('stone', round, 0, round.length, -4, 6.1)
      s.cap('grass', ring(a, 5, full ? 53 : 21), 6.1)
    }
  }
  s.shift = shift
  return { ...plan, routes, court }
}
