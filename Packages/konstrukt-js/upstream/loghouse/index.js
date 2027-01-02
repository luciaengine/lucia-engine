import { measures } from '../limits.js'
// Block houses: round logs notched at the corners, a boarded hipped or gabled roof, small windows, a bell on the ridge.
import { Frame } from '../facade/mesh.js'
import { glazedFace } from '../rooms/pane.js'
import { hash, pole, stick, V } from '../timber/sticks.js'

const range = (v, name, min, max, fallback) => { if (v === undefined) return fallback; if (!(v >= min && v <= max)) throw new RangeError(`Choose ${name} between ${min} and ${max}.`); return v }
export const logHouseZones = ['log', 'logEnd', 'chink', 'board', 'window', 'iron']

/**
 * Builds a log house into a FacadeMesh. The front looks along +z of the house before `turn`; its floor lies at `position`.
 * `openings` lists windows and doors by side; `s` is the middle along the wall seen from outside, `y` the sill.
 */
export function logHouse(m, { position: [x0, y0, z0] = [0, 0, 0], turn = 0, width = 5, depth = 4, height = 2.7, log = .22, ends = .2, base = .3, openings = {}, roof = 'hipped', pitch = 32, eaves = .6, hip = .3, board = .2, bell = false, seed = 1, rooms = m.rooms } = {}) {
  measures({ base, turn })
  measures({ board }, .001, 100000)
  range(width, 'width', 2, 16); range(depth, 'depth', 2, 12); range(height, 'height', 1.6, 6); range(log, 'log', .1, .45); range(pitch, 'pitch', 12, 60); range(hip, 'hip', 0, .5); range(eaves, 'eaves', 0, 1.5)
  if (!['hipped', 'gabled'].includes(roof)) throw new RangeError('Choose hipped or gabled for roof.')
  for (const k of Object.keys(openings)) if (!['front', 'right', 'back', 'left'].includes(k)) throw new RangeError('Unknown side ' + k + '.')
  const c = Math.cos(turn), s = Math.sin(turn), P = (x, y, z) => V(x0 + x * c + z * s, y0 + y, z0 - x * s + z * c), W = width / 2, D = depth / 2
  const plan = { front: [[-W, D], [W, D]], right: [[W, D], [W, -D]], back: [[W, -D], [-W, -D]], left: [[-W, -D], [-W, D]] }, h = log * .9
  const flat = ([x, z]) => { const p = P(x, 0, z); return [p.x, p.z] }, rows = Math.max(3, Math.round((height + base) / h)), top = rows * h - base, slope = Math.tan(pitch * Math.PI / 180), rise = D * slope, ridge = top + rise
  const roofAt = (side, u, f) => side ? top + (roof === 'gabled' ? Math.max(0, rise - Math.abs(u - f.length / 2) * slope) : 0) : top
  Object.entries(plan).forEach(([name, line], q) => {
    const f = new Frame(...line.map(flat), y0), side = q % 2, list = openings[name] ?? []
    for (const o of list) if (!(o.w > 0 && o.h > 0 && o.s - o.w / 2 > log && o.s + o.w / 2 < f.length - log && o.y >= -.01 && o.y + o.h < top)) throw new RangeError('An opening of the ' + name + ' does not fit the wall.')
    const extra = side && roof === 'gabled' ? Math.ceil(rise / h) : 0
    for (let i = 0; i < rows + extra; i++) {
      const y = -base + (i + (side ? 1 : .5)) * h; let from = -ends, to = f.length + ends
      if (y > top - h * .3) { const cut = (y - top + h * .3) / slope; if (!side || !extra) { if (side) continue } from = Math.max(0, cut); to = f.length - from; if (to - from < .3) continue }
      let spans = [[from - hash(i, q, seed) * .05, to + hash(i, q, seed + 1) * .05]]
      for (const o of list) if (y > o.y - h * .3 && y < o.y + o.h + h * .3) spans = spans.flatMap(([a, b]) => o.s + o.w / 2 <= a || o.s - o.w / 2 >= b ? [[a, b]] : [[a, o.s - o.w / 2], [o.s + o.w / 2, b]].filter(p => p[1] - p[0] > .05))
      const r = log / 2 * (.97 + hash(i, q, seed + 2) * .08); spans.forEach(([a, b], k) => pole(m, f.at(a, y, -log / 2), f.at(b, y, -log / 2), r, 'log', { end: 'logEnd', turn: hash(i, q * 5 + k, seed + 3) * 6, tip: r * (.94 + hash(i, q, seed + 4) * .06) }))
    }
    const hole = o => [[o.s - o.w / 2, o.y], [o.s + o.w / 2, o.y], [o.s + o.w / 2, o.y + o.h], [o.s - o.w / 2, o.y + o.h]]
    const wall = [[.02, -base], [f.length - .02, -base], [f.length - .02, top], ...(side && roof === 'gabled' ? [[f.length / 2, ridge - .06]] : []), [.02, top]]
    m.slab(f, wall, -log * .62, -log * .3, 'chink', { holes: list.map(hole), back: true }) // moss and clay between the logs
    for (const o of list) {
      const a = o.s - o.w / 2, b = o.s + o.w / 2, t = o.y + o.h, j = .055
      for (const u of [a, b]) m.box(f, u - j, u + j, o.y - (o.door ? 0 : j), t + j, -log, .035, 'board')
      m.box(f, a - j * 2.4, b + j * 2.4, t, t + j * 2, -log, .05, 'board'); if (!o.door) m.box(f, a - j * 2, b + j * 2, o.y - j * 1.6, o.y, -log, .07, 'board')
      if (o.door) {
        const n = Math.max(3, Math.round(o.w / .17)), w = (o.w - 2 * j) / n, d = -log * .55; for (let i = 0; i < n; i++) stick(m, f.at(a + j + (i + .5) * w, o.y + .01, d + hash(i, 4, seed) * .006), f.at(a + j + (i + .5) * w, t, d), w - .006, .04, 'board', f.at(0, 0, 1).sub(f.at(0, 0, 0)), i + q * 9)
        for (const y of [.22, .78]) m.box(f, a + j + .02, b - j - .12, o.y + o.h * y - .025, o.y + o.h * y + .025, d + .02, d + .034, 'iron'); m.box(f, b - j - .1, b - j - .07, o.y + o.h * .46, o.y + o.h * .54, d + .02, d + .06, 'iron')
        m.box(f, a, b, o.y - .1, o.y + .01, -log, .12, 'board')
      } else {
        glazedFace(m, f, o, hole(o), 'window', -log * .5, rooms)
        const n = Math.max(1, Math.round(o.w / .5))
        for (let i = 1; i < n; i++) m.box(f, a + o.w * i / n - .018, a + o.w * i / n + .018, o.y, t, -log * .5, -log * .5 + .03, 'board')
      }
    }
  })
  // roof: sheathing with boards laid down the slope; the weather side stands up over the ridge
  const k = 1 / Math.hypot(1, slope), drop = eaves * slope, over = roof === 'gabled' ? eaves * .7 : eaves, hx = roof === 'hipped' ? Math.min(W, Math.max(.02, D * 2 * hip)) : 0, lift = log * .42, E = [[-W - over, D + eaves], [W + over, D + eaves], [W + over, -D - eaves], [-W - over, -D - eaves]]
  const rx = roof === 'hipped' ? W - hx + .001 : W + over, low = top - drop + lift, high = ridge + lift, A = P(-rx, high, 0), B = P(rx, high, 0), e = E.map(([x, z]) => P(x, low, z))
  const planes = [[e[0], e[1], B, A], [e[2], e[3], A, B]]; if (roof === 'hipped') planes.push([e[1], e[2], B, B], [e[3], e[0], A, A])
  planes.forEach(([a, b, t1, t0], q) => {
    const along = b.clone().sub(a), L = along.length(); along.divideScalar(L); const foot = t0.clone().sub(a), left = foot.dot(along), up = foot.clone().addScaledVector(along, -left), H = up.length(), right = b.clone().sub(t1).dot(along); up.divideScalar(H); const n = along.clone().cross(up).normalize()
    m.polygon([a, b, t1, ...(t0 === t1 ? [] : [t0])], 'board'); m.polygon([a, ...(t0 === t1 ? [] : [t0]), t1, b].map(p => p.clone().addScaledVector(n, -.03)), 'board')
    const count = Math.max(4, Math.round(L / board)), w = L / count
    for (let i = 0; i < count; i++) {
      const u = (i + .5) * w, high = H * Math.min(1, left > .01 ? u / left : 1, right > .01 ? (L - u) / right : 1), crest = q === 0 && high > H - .01 ? .07 + (i % 2) * .05 : 0, from = -hash(i, q, seed + 5) * .05, z = .018 + (i % 2) * .016
      if (high < .12) continue; const at = y => a.clone().addScaledVector(along, u).addScaledVector(up, y).addScaledVector(n, z); stick(m, at(from), at(high + crest), w * (i % 2 ? 1.12 : .98), .024, 'board', n, i + q * 100)
    }
  })
  if (roof === 'hipped') for (const [i, r] of [[0, A], [1, B], [2, B], [3, A]]) stick(m, e[i].clone().add(V(0, .045, 0)), r.clone().add(V(0, .055, 0)), .17, .035, 'board', undefined, i + 60)
  // poles that carry the eaves
  const n = Math.round(width / .62), reach = eaves - .06, poles = (a, b) => pole(m, a, b, log * .24, 'log', { sides: 7, end: 'logEnd' })
  for (const z of [1, -1]) for (let i = 0; i <= n; i++) { const x = -W + .1 + (width - .2) * i / n; poles(P(x, top + .5 * slope * k, z * (D - .5)), P(x, top - reach * slope, z * (D + reach))) }
  if (roof === 'hipped') { const g = Math.round(depth / .62), t = (top + rise - top) / hx; for (const x of [1, -1]) for (let i = 1; i < g; i++) { const z = -D + depth * i / g; poles(P(x * (W - .4), top + Math.min(.4 * t, .3) * .6, z), P(x * (W + reach), top - reach * slope, z)) } }
  let bellAt = null
  if (bell) { // a little open gable on the ridge with bell and vane
    const y = high - .1, w = .27, g = y + .62, t = .3; for (const x of [-w, w]) for (const z of [-.14, .14]) stick(m, P(x, y - .25, z), P(x, g + .02, z), .07, .07, 'board', V(s, 0, c))
    for (const z of [1, -1]) { const a = [P(-w - .16, g - .04, z * .36), P(w + .16, g - .04, z * .36)], b = [P(-w - .16, g + t, 0), P(w + .16, g + t, 0)], N = 5; for (let i = 0; i < N; i++) { const u = (i + .5) / N, mix = q => q[0].clone().lerp(q[1], u); stick(m, mix(a), mix(b), (2 * w + .32) / N - .008, .025, 'board', V(0, 1, 0), i + 80) } }
    stick(m, P(-w, g - .05, 0), P(w, g - .05, 0), .07, .07, 'board'); bellAt = P(0, g - .1, 0)
    m.lathe([bellAt.x, bellAt.y - .3, bellAt.z], [[.145, 0], [.125, .03], [.095, .12], [.08, .2], [.05, .25], [0, .27]], 'iron', { sides: 14 }); pole(m, bellAt.clone().add(V(0, -.36, 0)), bellAt, .012, 'iron', { sides: 6 })
    const v = P(0, g + t - .05, 0), tip = v.clone().add(V(0, 1.35, 0)); pole(m, v, tip, .022, 'iron', { sides: 6, tip: .01 }); stick(m, P(-.16, g + t + 1.05, 0), P(.16, g + t + 1.05, 0), .02, .02, 'iron')
  }
  return { top, ridge: high, bell: bellAt, outline: [[-W, -D], [W, -D], [W, D], [-W, D]].map(flat) }
}
