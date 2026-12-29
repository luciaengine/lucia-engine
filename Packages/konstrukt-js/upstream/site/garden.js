import { measures } from '../limits.js'
import { Vector3 } from 'three'

const flat = () => 0, mix = (a, b, t) => a + (b - a) * t
const paint = (tint, k) => typeof tint === 'number' ? tint * k : tint.map(v => v * k)
const need = (name, v, min) => { if (!(Number.isFinite(v) && v >= min)) throw new RangeError(`${name} must be at least ${min}`) }
const ROOFS = ['felt', 'boards', 'metal'], METAL = [9, 9.4, 9.8], RUST = [10, 5.2, 2.7]

/**
 * Hut of an allotment or a yard: boarded walls with battens over the joints, a ledged door and a window in the front, a low roof.
 * The front runs along x at `z`, the body reaches back by `depth`. `eave` is the lower edge of the roof at the wall.
 */
export function gardenHut(s, { x = 0, y = 0, z = 0, length = 3.6, depth = 2.8, eave = 2.05, rise = 0.65, form = 'gable', roof = 'felt', door = 0.3, window = 0.72, overhang = 0.22, board = 0.16, tint = 1, trim = tint, pipe = false, ground = flat, detail = 'full' } = {}) {
  measures({ x, y, z, length, depth, eave, rise, overhang })
  if (door !== false) measures({ door })
  if (window !== false) measures({ window })
  need('length', length, 1.6); need('depth', depth, 1); need('eave', eave, 1.95); need('rise', rise, 0.05); need('board', board, 0.05); need('overhang', overhang, 0)
  if (!['gable', 'lean'].includes(form)) throw new RangeError('Choose gable or lean as the form.')
  if (!ROOFS.includes(roof)) throw new RangeError('Choose felt, boards or metal as the roof.')
  const { r } = s, half = depth / 2, gable = form === 'gable'
  // Underside of the roof over the depth, also beyond the walls. A lean-to is high in front.
  const under = d => y + eave + (gable ? rise - Math.abs(d - half) * rise / half : rise * (1 - d / depth))
  // Walls as seen from outside: `at(t, up, out)` with t to the right, `d(t)` the depth below the roof.
  const sides = [
    { w: length, at: (t, up, out = 0) => [x + t, up, z + out], in: [0, 0, -1], d: () => 0 },
    { w: depth, at: (t, up, out = 0) => [x + length + out, up, z - t], in: [-1, 0, 0], d: t => t },
    { w: length, at: (t, up, out = 0) => [x + length - t, up, z - depth - out], in: [0, 0, 1], d: () => depth },
    { w: depth, at: (t, up, out = 0) => [x - out, up, z - depth + t], in: [1, 0, 0], d: t => depth - t }
  ]
  const foot = (W, t) => { const [a, , b] = W.at(t, 0); return y + ground(a, b) }, cap = (W, t) => under(W.d(t))
  const piece = (W, t0, t1, y0, y1, out, thick, material = 'plank', o = {}) => s.slab(material, [W.at(t0, y0, out), W.at(t1, y0, out), W.at(t1, y1, out), W.at(t0, y1, out)], W.in.map(v => v * thick), o)
  // Both openings keep to the joints of the boards.
  const count = Math.max(4, Math.round(length / board)), b = length / count, snap = (middle, wide) => { const n = Math.max(2, Math.round(wide / b)), i = Math.min(count - n - 1, Math.max(1, Math.round(middle * count - n / 2))); return [i * b, (i + n) * b] }
  const sill = foot(sides[0], length / 2), holes = [], leaf = door !== false && snap(door, 0.8), light = window !== false && snap(window, 0.62)
  if (leaf) holes.push([...leaf, sill + 0.06, sill + 1.82])
  if (light && !(leaf && light[0] < leaf[1] + b && light[1] > leaf[0] - b)) holes.push([...light, sill + 1.0, sill + 1.62])
  const glass = holes.find(h => h[2] > sill + 0.5), o = overhang, from = x - o, to = x + length + o, planes = gable ? [[-o, half], [half, depth + o]] : [[-o, depth + o]]
  const P = (a, d, lift = 0) => [a, under(d) + lift, z - d], tone = (lo, hi) => paint(tint, r.range(lo, hi))
  if (detail === 'low') return far()

  for (const [k, W] of sides.entries()) {
    const n = k % 2 ? Math.max(3, Math.round(W.w / board)) : count, c = W.w / n, open = k ? [] : holes
    const run = (t0, t1, out, thick, gap, tones) => {
      const mid = (t0 + t1) / 2, hole = open.find(h => mid > h[0] + 1e-6 && mid < h[1] - 1e-6), g = foot(W, mid) + gap, top = t => cap(W, t) - 0.004, opt = { tint: tones, grain: [0, 1, 0] }
      if (hole && hole[2] - g > 0.02) piece(W, t0, t1, g, hole[2], out, thick, 'plank', opt)
      const low = hole ? hole[3] : g, peak = gable && k % 2 && t0 < half && t1 > half ? [W.at(half, top(half), out)] : []
      s.slab('plank', [W.at(t0, low, out), W.at(t1, low, out), W.at(t1, top(t1), out), ...peak, W.at(t0, top(t0), out)], W.in.map(v => v * thick), opt)
    }
    for (let i = 0; i < n; i++) run(i * c + 0.003, (i + 1) * c - 0.003, 0, 0.022, r.range(0.02, 0.05), tone(0.55, 0.92))
    for (let i = 1; i < n; i++) run(i * c - 0.022, i * c + 0.022, 0.014, 0.014, r.range(0.02, 0.07), tone(0.6, 1))
    // Corner boards, and stones below the sill.
    for (const [a, e] of [[-0.016, 0.075], [W.w - 0.075, W.w + 0.016]]) piece(W, a, e, foot(W, Math.max(0, a)) + 0.02, Math.min(cap(W, Math.max(0, a)), cap(W, Math.min(W.w, e))) - 0.005, 0.03, 0.03, 'plank', { tint: paint(trim, r.range(0.7, 0.95)), grain: [0, 1, 0] })
    for (let t = 0.1; t < W.w - 0.05; t += r.range(0.7, 0.95)) { const g = foot(W, t); piece(W, t, Math.min(W.w - 0.05, t + r.range(0.22, 0.34)), g - 0.1, g + r.range(0.03, 0.055), 0.035, 0.18, 'concrete', { tint: r.range(0.6, 1) }) }
  }

  const front = sides[0], bar = (t0, t1, y0, y1, out, thick, k = 1, material = 'plank') => piece(front, t0, t1, y0, y1, out, thick, material, { tint: material === 'plank' ? paint(trim, k * r.range(0.8, 1.05)) : k })
  for (const [a, e, y0, y1] of holes) {
    for (const [p, q] of [[a - 0.07, a + 0.008], [e - 0.008, e + 0.07]]) bar(p, q, y0 - (y0 > sill + 0.5 ? 0.03 : 0.04), y1 + 0.008, 0.036, 0.04)
    bar(a - 0.09, e + 0.09, y1, y1 + 0.085, 0.042, 0.046)
    if (y0 < sill + 0.5) {
      const n = Math.round((e - a) / 0.15), c = (e - a - 0.02) / n
      for (let i = 0; i < n; i++) piece(front, a + 0.01 + i * c + 0.002, a + 0.01 + (i + 1) * c - 0.002, y0, y1 - 0.012, 0.004, 0.022, 'plank', { tint: paint(trim, r.range(0.65, 0.95)), grain: [0, 1, 0] })
      const [l0, l1] = [y0 + 0.2, y1 - 0.32]
      for (const l of [l0, l1]) { bar(a + 0.02, e - 0.02, l, l + 0.11, 0.026, 0.022); piece(front, a - 0.03, a + (e - a) * 0.62, l + 0.035, l + 0.072, 0.031, 0.005, 'iron', { tint: 1.2 }) }
      // The brace carries the leaf from its lower hinge.
      { const p0 = front.at(a + 0.08, l0 + 0.11, 0.026), p1 = front.at(e - 0.08, l1, 0.026), q = 0.1; s.slab('plank', [p0, [p0[0] + q, p0[1], p0[2]], [p1[0], p1[1], p1[2]], [p1[0] - q, p1[1], p1[2]]], [0, 0, -0.022], { tint: paint(trim, r.range(0.75, 0.95)) }) }
      piece(front, e - 0.11, e - 0.075, y0 + 0.93, y0 + 1.07, 0.034, 0.012, 'iron', { tint: 1.4 }); s.pole('iron', front.at(e - 0.093, y0 + 1.0, 0.034), front.at(e - 0.093, y0 + 1.0, 0.075), 0.014, 0.02, { tint: 1.6 })
      piece(front, a - 0.05, e + 0.05, foot(front, a) - 0.12, y0 - 0.012, 0.34, 0.36, 'concrete', { tint: r.range(0.7, 0.95) })
    } else {
      bar(a - 0.1, e + 0.1, y0 - 0.045, y0, 0.075, 0.1)
      piece(front, a, e, y0, y1, -0.03, 0.004, 'iron', { tint: 1.1 })
      for (const [p, q, u, v] of [[a, a + 0.04, y0, y1], [e - 0.04, e, y0, y1], [a + 0.04, e - 0.04, y0, y0 + 0.045], [a + 0.04, e - 0.04, y1 - 0.04, y1]]) bar(p, q, u, v, 0, 0.034, 1.15)
      const m = (a + e) / 2, h = (y0 + y1) / 2; bar(m - 0.011, m + 0.011, y0 + 0.045, y1 - 0.04, -0.004, 0.026, 1.15); bar(a + 0.04, e - 0.04, h - 0.011, h + 0.011, -0.006, 0.024, 1.15)
    }
  }

  const layer = (d0, d1, a0, a1, lift0, lift1, thick, material, opt) => s.slab(material, [P(a0, d0, lift0), P(a1, d0, lift0), P(a1, d1, lift1), P(a0, d1, lift1)], [0, -thick, 0], opt)
  for (const [k, plane] of planes.entries()) {
    // `up(t)` leads from the eave to the ridge.
    const back = k === 1, [d0, d1] = plane, run = d1 - d0, up = t => back ? d1 - t * run : gable ? d0 + t * run : d1 - t * run, slope = Math.hypot(run, rise * run / (gable ? half : depth))
    const strip = (t0, t1, a0, a1, l0, l1, thick, material, opt) => { const p = up(t0), q = up(t1); return p < q ? layer(p, q, a0, a1, l0, l1, thick, material, opt) : layer(q, p, a0, a1, l1, l0, thick, material, opt) }
    const rafters = Math.max(2, Math.ceil(length / 0.85)); for (let i = 0; i <= rafters; i++) { const a = mix(from + 0.05, to - 0.05, i / rafters); s.beam('timber', P(a, up(0.01), 0.045), P(a, up(gable ? 0.98 : 0.99), 0.045), 0.06, 0.09, { tint: r.range(0.6, 0.85) }) }
    const top = 0.112, k2 = Math.ceil(slope / 0.17); for (let j = 0; j < k2; j++) strip(j / k2, (j + 0.97) / k2, from, to, top, top, 0.022, 'plank', { tint: r.range(0.5, 0.75), grain: [1, 0, 0] })
    if (roof === 'felt') {
      // Strips along the eave, each lying over the one below, held by battens up the slope.
      const n = Math.max(1, Math.ceil(slope / 0.9)), lap = 0.09 / slope
      for (let j = 0; j < n; j++) strip(Math.max(-0.01, j / n - lap), (j + 1) / n, from - 0.015, to + 0.015, top + (j ? 0.014 : 0.007), top + 0.006, 0.005, 'felt', { tint: tone(0.8, 1.25) })
      const m = Math.max(2, Math.round((to - from) / 0.75)); for (let i = 0; i <= m; i++) { const a = mix(from + 0.02, to - 0.02, i / m); strip(0, 0.985, a - 0.02, a + 0.02, top + 0.034, top + 0.034, 0.024, 'plank', { tint: r.range(0.5, 0.8) }) }
    } else if (roof === 'boards') {
      const n = Math.round((to - from) / 0.2), c = (to - from) / n
      for (let i = 0; i < n; i++) strip(-r.range(0, 0.02), 1, from + i * c + 0.012, from + (i + 1) * c - 0.012, top + 0.024, top + 0.024, 0.022, 'plank', { tint: tone(0.5, 0.75) })
      for (let i = 1; i < n; i++) strip(-r.range(0, 0.025), 1, from + i * c - 0.05, from + i * c + 0.05, top + 0.046, top + 0.046, 0.02, 'plank', { tint: tone(0.55, 0.85) })
    } else {
      // Corrugated sheets, laid with one wave over the next one, rust creeping up from the edges.
      const wave = 0.076, sheets = Math.max(1, Math.round((to - from) / 0.76)), w = (to - from) / sheets, n = Math.round(w / wave) * 6, slant = (under(up(1)) - under(up(0))) / (run * (up(1) > up(0) ? -1 : 1))
      for (let i = 0; i < sheets; i++) {
        const lift = top + 0.016 + (i % 2) * 0.004, rust = r.range(0.1, 0.55)
        const row = t => Array.from({ length: n + 1 }, (_, q) => { const a = from + (i + q / n * 1.05 - 0.025) * w, f = a / wave * Math.PI * 2; return [new Vector3(...P(a, up(t), lift + 0.009 * Math.sin(f))), new Vector3(-0.009 * Math.cos(f) * Math.PI * 2 / wave, 1, -slant).normalize(), a, t * slope] })
        const T = [-0.02, 0.06, 0.4, 1], turned = up(1) > up(0) ? 1 : -1
        for (let j = 0; j < 3; j++) { const e = [Math.min(1, rust + 0.45), rust, rust * 0.6][j], c = METAL.map((v, q) => mix(v, RUST[q], e) * r.range(0.85, 1.05)), rows = [row(T[j]), row(T[j + 1])].map(q => turned > 0 ? q : q.reverse()); s.skin('iron', rows, c) }
      }
    }
    // Barge boards and the boards below the eave, with a lean-to also at its high edge.
    for (const a of [from - 0.012, to + 0.012]) s.beam('plank', P(a, up(0), 0.07), P(a, up(1), 0.07), 0.022, 0.13, { tint: paint(trim, r.range(0.7, 0.95)) })
    for (const t of gable ? [0] : [0, 1]) { const e = up(t) + (up(t) < up(1 - t) ? -0.012 : 0.012), h = t ? 0.17 : 0.11; s.box('plank', (from + to) / 2, under(up(t)) + h / 2, z - e, to - from, h, 0.02, { tint: paint(trim, r.range(0.7, 0.9)) }) }
  }
  if (gable) for (const e of [-1, 1]) { const q = [P(from - 0.02, half, 0.175), P(to + 0.02, half, 0.175), P(to + 0.02, half + e * 0.14, 0.168), P(from - 0.02, half + e * 0.14, 0.168)]; s.slab(roof === 'metal' ? 'iron' : roof === 'felt' ? 'felt' : 'plank', e > 0 ? q : q.reverse(), [0, -0.008, 0], { tint: roof === 'metal' ? METAL.map((v, i) => mix(v, RUST[i], 0.35)) : tone(0.7, 0.95) }) }
  if (pipe) { const a = x + length * 0.82, d = depth * 0.72, h = under(d); s.pole('iron', P(a, d, 0), [a, h + 0.85, z - d], 0.055, 0.055, { sides: 12, tint: 2.2 }); s.pole('iron', [a, h + 0.88, z - d], [a, h + 0.98, z - d], 0.11, 0.015, { sides: 12, tint: 2.4 }); for (const q of [-0.04, 0.04]) s.box('iron', a + q, h + 0.87, z - d, 0.006, 0.06, 0.02, { tint: 2 }) }

  function far() {
    const wood = r.range(0.62, 0.82)
    for (const [k, W] of sides.entries()) {
      const g = Math.min(foot(W, 0), foot(W, W.w)), peak = gable && k % 2 ? [W.at(half, under(half))] : []
      s.face('plank', [W.at(0, g), W.at(W.w, g), W.at(W.w, cap(W, W.w)), ...peak, W.at(0, cap(W, 0))], { tint: paint(tint, wood * [1, 0.94, 0.9, 1.04][k]), grain: [0, 1, 0] })
    }
    for (const h of holes) { const f = (a, e, u, v, out, m, t) => s.face(m, [[a, u], [e, u], [e, v], [a, v]].map(([p, q]) => sides[0].at(p, q, out)), { tint: t }); f(h[0] - 0.07, h[1] + 0.07, h[2], h[3] + 0.08, 0.02, 'plank', paint(trim, 0.9)); if (h === glass) f(h[0] + 0.03, h[1] - 0.03, h[2] + 0.03, h[3] - 0.03, 0.03, 'iron', 1.1) }
    const skin = roof === 'metal' ? ['iron', METAL.map((v, i) => mix(v, RUST[i], 0.35))] : [roof === 'felt' ? 'felt' : 'plank', paint(tint, roof === 'felt' ? 1 : 0.65)]
    for (const [d0, d1] of planes) s.slab(skin[0], [P(from, d0, 0.13), P(to, d0, 0.13), P(to, d1, 0.13), P(from, d1, 0.13)], [0, -0.13, 0], { tint: skin[1] })
    if (pipe) { const d = depth * 0.72; s.pole('iron', P(x + length * 0.82, d), [x + length * 0.82, under(d) + 0.95, z - d], 0.06, 0.06, { sides: 4, tint: 2.2 }) }
  }
}

/** Light fence of round posts with woven wire along x at `z`, open between `gate` = [from, to]. `mesh` is the width of a mesh, 0 leaves the straight wires only. */
export function wireFence(s, { from = 0, to, z = 0, height = 1.25, bay = 2.6, mesh = 0.07, gate, ground = flat, tint = 1, detail = 'full' } = {}) {
  measures({ from, to, z, height })
  need('to', to, from + 0.5); need('height', height, 0.4); need('bay', bay, 0.5); need('mesh', mesh, 0); if (mesh && mesh < 0.025) throw new RangeError('mesh must be 0 or at least 0.025')
  const { r } = s, low = detail === 'low', rust = () => [1, 0.8, 0.62].map(v => v * r.range(4.5, 7))
  for (const [a, b] of gate ? [[from, gate[0]], [gate[1], to]] : [[from, to]]) {
    if (b - a < 0.3) continue
    const n = Math.max(1, Math.round((b - a) / bay)), X = i => a + (b - a) * i / n, Y = i => ground(X(i), z), H = height - 0.06
    for (let i = 0; i <= n; i++) {
      const g = Y(i), lean = low ? 0 : r.range(-0.025, 0.025), top = [X(i) + lean, g + height + (low ? 0 : r.range(-0.03, 0.05)), z - 0.05 + (low ? 0 : r.range(-0.02, 0.02))]
      s.pole('pole', [X(i), g - 0.15, z - 0.05], top, 0.048, 0.04, { sides: low ? 4 : 9, bow: low ? 0 : r.range(0, 0.012), tint: r.range(0.7, 1.05) * (typeof tint === 'number' ? tint : tint[1]) })
      if (!low && (i === 0 || i === n)) { const e = i ? -1 : 1; s.pole('pole', [X(i) + e * 0.85, ground(X(i) + e * 0.85, z) - 0.05, z - 0.05], [X(i) + e * 0.03, g + height * 0.8, z - 0.05], 0.036, 0.032, { sides: 7, tint: r.range(0.7, 0.95) }) }
    }
    for (let i = 0; i < n; i++) {
      const x0 = X(i), w = X(i + 1) - x0, wire = (u0, v0, u1, v1, k) => { const P = (u, v) => [x0 + u, mix(Y(i), Y(i + 1), u / w) + 0.05 + v, z]; s.pole('iron', P(u0, v0), P(u1, v1), k, k, { sides: 3, tint: rust() }) }
      for (const v of low ? [H - 0.05] : [0, (H - 0.05) / 2, H - 0.05]) wire(0, v, w, v, low ? 0.004 : 0.0019)
      if (low || !mesh) continue
      // Both directions of the weave, clipped to the bay.
      const h = H - 0.05, step = mesh * Math.SQRT2
      for (let c = Math.ceil(-h / step) * step; c < w; c += step) { const u0 = Math.max(0, c), u1 = Math.min(w, c + h); if (u1 - u0 > 0.004) { wire(u0, u0 - c, u1, u1 - c, 0.0011); wire(u0, h - u0 + c, u1, h - u1 + c, 0.0011) } }
    }
  }
}
