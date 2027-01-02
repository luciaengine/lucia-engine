import { counts, measures } from '../limits.js'
import { Vector3 } from 'three'

const flat = () => 0

/** Scaffold of round poles before a front: standards, ledgers, putlogs, boarded lifts, guard rails, braces and ladders. Returns the levels of the decks. */
export function poleScaffold(s, { from = 0, to, height, gap = 0.55, width = 1.15, bay = 2.3, lift = 1.95, ground = flat, boards = 5, missing = 0.08, ladders = true } = {}) {
  measures({ from, to, gap, width, missing })
  measures({ height, bay, lift }, .01, 1000)
  counts({ boards }, 1, 256)
  measures({ to }, from + .01, from + 1000)
  if ((to - from) / bay * height / lift > 4096) throw new RangeError('Choose bay and lift for at most 4096 scaffold sections.')
  const { r } = s, n = Math.max(1, Math.round((to - from) / bay)), w = (to - from) / n, lifts = Math.max(1, Math.floor(height / lift)), rows = [gap, gap + width], decks = [], X = i => from + i * w, joint = 0.095
  for (let i = 0; i <= n; i++) for (const z of rows) {
    const foot = ground(X(i), z), top = height + r.range(0.7, 1.7), thick = r.range(0.058, 0.07), cut = foot + (top - foot) * r.range(0.45, 0.6), long = top - foot > 9
    s.box('plank', X(i), foot + 0.02, z, 0.34, 0.05, 0.3)
    // Tall standards are spliced: the upper pole stands beside the lower one, tied twice.
    if (!long) s.pole('pole', [X(i), foot + 0.03, z], [X(i), top, z], thick, thick * 0.7, { bow: 0.025 })
    else { s.pole('pole', [X(i), foot + 0.03, z], [X(i), cut + 1.3, z], thick, thick * 0.8, { bow: 0.02 }); s.pole('pole', [X(i) + thick * 1.9, cut - 0.1, z], [X(i) + thick * 1.4, top, z], thick * 0.95, thick * 0.65, { bow: 0.02 }); for (const q of [0.2, 1]) s.lash([X(i) + thick * 0.95, cut + q, z], [1, 1, 0], [-1, 1, 0], thick) }
  }
  for (let j = 1; j <= lifts; j++) {
    const y = j * lift; if (y < Math.max(ground(from, gap), ground(to, gap)) + 0.6) continue; decks.push(y + 0.17)
    for (const z of [gap - joint, gap + width + joint]) for (let x = from - 0.4; x < to; x += 4.6) s.pole('pole', [x, y + r.range(-0.03, 0.03), z], [Math.min(x + 5.1, to + 0.45), y + r.range(-0.03, 0.03), z], 0.052, 0.042, { bow: 0.015 })
    s.pole('pole', [from - 0.3, y + 1.12, gap + width + joint], [to + 0.3, y + 1.12, gap + width + joint], 0.042, 0.036, { bow: 0.03 })
    for (let i = 0; i <= n; i++) { s.pole('pole', [X(i) + 0.1, y + 0.09, 0.04], [X(i) + 0.1, y + 0.09, gap + width + 0.4], 0.045, 0.038); s.lash([X(i), y, gap - joint / 2], [1, 0, 0], [0, 1, 0]); s.lash([X(i), y, gap + width + joint / 2], [1, 0, 0], [0, 1, 0]); s.lash([X(i), y + 1.12, gap + width + joint / 2], [1, 0, 0], [0, 1, 0], 0.045) }
    const step = (width - 0.12) / boards, hatch = ladders ? (j * 2 - 1) % n : -1
    for (let i = 0; i < n; i++) for (let k = 0; k < boards; k++) {
      // The ladder comes up through the outer half of its bay.
      if (r() < missing || (i === hatch && k >= boards - 3 && j <= lifts)) { if (i === hatch && k >= boards - 3) s.box('plank', X(i) + w * 0.84, y + 0.16, gap + 0.06 + step * (k + 0.5), w * 0.36, 0.04, step - 0.012, { tint: r.range(0.75, 1.1) }); continue }
      const z = gap + 0.06 + step * (k + 0.5), a = X(i) - r.range(0.08, 0.2), b = X(i + 1) + r.range(0.08, 0.2), e = r.range(-0.012, 0.012), q = i % 2 * 0.004
      s.beam('plank', [a, y + 0.155 + q, z + e], [b, y + 0.155 + q + r.range(0, 0.008), z - e], step - r.range(0.008, 0.03), 0.04, { tint: r.range(0.72, 1.12) })
    }
    s.box('plank', (from + to) / 2, y + 0.26, gap + width - 0.075, to - from + 0.3, 0.17, 0.026, { tint: r.range(0.8, 1.05) })
    if (ladders && y - lift > -0.1) {
      const x = X(hatch) + w * 0.34, z0 = gap + width * 0.83, z1 = gap + width * 0.56, y0 = j > 1 ? y - lift + 0.17 : ground(x, z0), y1 = y + 1.1, at = t => [y0 + (y1 - y0) * t, z0 + (z1 - z0) * t], m = Math.floor((y1 - y0) / 0.29)
      for (const e of [-0.2, 0.2]) s.pole('pole', [x + e, ...at(0)], [x + e, ...at(1)], 0.032, 0.026); for (let k = 1; k < m; k++) s.pole('pole', [x - 0.21, ...at(k / m)], [x + 0.21, ...at(k / m)], 0.016, 0.016, { sides: 5 })
    }
  }
  const zb = gap + width + 0.17; for (let i = 0; i < n; i += 5) for (let j = 0; j < lifts; j += 2) { const a = X(i), b = X(Math.min(n, i + 3)), up = Math.min(lifts, j + 2) * lift; s.pole('pole', [a - 0.2, (j ? j * lift : ground(a, zb)) + 0.05, zb], [b + 0.2, up + 0.15, zb], 0.05, 0.04, { bow: 0.03 }); s.lash([a, j * lift + 0.2, zb - 0.06], [1, 1, 0], [0, 1, 0]); s.lash([b, up, zb - 0.06], [1, 1, 0], [0, 1, 0]) }
  return decks
}

/** Skeleton of cast concrete while it grows. `levels` are the tops of the slabs, `done(bay)` how many of them are cast, `filled` how many storeys have brick walls. */
export function concreteFrame(s, { from = 0, to, depth, bays, rows = 4, levels, done = () => levels.length, filled = 1 } = {}) {
  measures({ from, filled })
  measures({ to }, from + .01, from + 1000)
  measures({ depth }, .01, 1000)
  if (!Array.isArray(levels) || !levels.length) throw new TypeError('Give the floor levels.')
  counts({ bays }, 1, 256)
  counts({ rows }, 2, 256)
  const { r } = s, w = (to - from) / bays, Z = k => -0.3 - k * (depth - 0.6) / (rows - 1), floor = j => j < 0 ? 0 : levels[j], reach = i => Math.max(i > 0 ? done(i - 1) : 0, i < bays ? done(i) : 0)
  for (let i = 0; i <= bays; i++) for (let k = 0; k < rows; k++) {
    const n = reach(i), x = Math.min(to - 0.25, Math.max(from + 0.25, from + i * w)); for (let j = 0; j < n; j++) s.box('concrete', x, (floor(j - 1) + levels[j]) / 2, Z(k), 0.46, levels[j] - floor(j - 1), 0.46)
    // Next storey: some columns still in their boards, everywhere the bare bars with their links.
    const y = floor(n - 1), next = levels[n], h = next ? next - y - 0.5 : 0, bars = next ? 1.4 : 0.7
    if (next && r() < 0.28) { for (const e of [-1, 1]) for (const f of [-1, 0, 1]) { s.box('plank', x + e * 0.25, y + h / 2, Z(k) + f * 0.17, 0.03, h, 0.165, { tint: r.range(0.75, 1.1) }); s.box('plank', x + f * 0.17, y + h / 2, Z(k) + e * 0.25, 0.165, h, 0.03, { tint: r.range(0.75, 1.1) }) } for (let q = 0.35; q < h; q += 0.6) for (const e of [-1, 1]) { s.box('timber', x, y + q, Z(k) + e * 0.31, 0.8, 0.09, 0.08); s.box('timber', x + e * 0.31, y + q + 0.09, Z(k), 0.08, 0.09, 0.8) } }
    for (const [a, b] of [[-1, -1], [1, -1], [1, 1], [-1, 1], [0, -1], [0, 1]]) s.pole('rebar', [x + a * 0.16, y - 0.02, Z(k) + b * 0.16], [x + a * 0.16 + r.range(-0.03, 0.03), y + bars * r.range(0.9, 1.05), Z(k) + b * 0.16 + r.range(-0.03, 0.03)], 0.011, 0.011, { sides: 4 })
    for (const q of next ? [0.25, 0.55, 0.85] : [0.25]) for (const e of [-1, 1]) { s.box('rebar', x, y + q, Z(k) + e * 0.17, 0.35, 0.01, 0.01); s.box('rebar', x + e * 0.17, y + q, Z(k), 0.01, 0.01, 0.35) }
  }
  for (let i = 0; i < bays; i++) for (let j = 0; j < done(i); j++) {
    const c = from + (i + 0.5) * w, y = levels[j], under = floor(j - 1), last = j === done(i) - 1; s.box('concrete', c, y - 0.13, -depth / 2, w, 0.26, depth); for (let k = 0; k < rows; k++) s.box('concrete', c, y - 0.43, Z(k), w - 0.46, 0.36, 0.34)
    s.box('concrete', from + i * w + 0.2, y - 0.4, -depth / 2, 0.3, 0.32, depth - 0.2)
    // The youngest slab still rests on props, joists and boards.
    if (last) { for (let a = 0; a < 3; a++) { const x = c + (a - 1) * w * 0.3; s.box('timber', x, y - 0.36, -depth / 2, 0.1, 0.12, depth - 1); for (let q = 0; q < Math.floor(depth / 2); q++) s.pole('pole', [x, under, -1.2 - q * 2], [x, y - 0.42, -1.2 - q * 2], 0.055, 0.048) } s.box('plank', c, y - 0.28, -depth / 2, w - 0.5, 0.04, depth - 0.8) }
    if (j >= filled) continue
    const h = y - under - 0.6, a = w - 0.46, hole = Math.min(1.5, a * 0.5), sill = Math.min(1, h * 0.3), head = Math.min(h, sill + 2), wall = (z, x, y0, y1, l) => y1 > y0 + 0.02 && s.box('brickwork', c + x, under + (y0 + y1) / 2, z, l, y1 - y0, 0.3, { shift: 0, courses: true })
    for (const z of j ? [-0.22, -depth + 0.22] : [-depth + 0.22]) {
      const side = (a - hole) / 2, up = r() < 0.75 ? h : h * r.range(0.35, 0.8); wall(z, 0, 0, Math.min(sill, up), hole); for (const e of [-1, 1]) wall(z, e * (hole + side) / 2, 0, up, side)
      if (up === h) { wall(z, 0, head, h, hole); s.box('concrete', c, under + head - 0.08, z, hole + 0.5, 0.16, 0.34) }
      // Unfinished walls step down brick by brick.
      else for (const e of [-1, 1]) for (let k = 0; k < side / 0.25 - 1; k++) for (let q = 0; q < 5 - k; q++) s.box('brick', c + e * (hole / 2 + side - 0.125 - k * 0.25), under + up + 0.035 + q * 0.072, z, 0.24, 0.065, 0.28, { tint: r.range(0.72, 1.12) })
    }
  }
  for (const [x, i] of [[from + 0.2, 0], [to - 0.2, bays - 1]]) for (let j = 0; j < Math.min(filled, done(i)); j++) { const y = floor(j - 1), h = levels[j] - y - 0.6; s.box('brickwork', x, y + h / 2, -depth / 2, 0.3, h, depth - 0.8, { shift: 0, courses: true }) }
}

/** Fence of upright boards with rails, posts and struts behind it at `z`, open between `gate` = [from, to]. */
export function hoarding(s, { from = 0, to, z = 0, height = 2.1, gate, ground = flat, board = 0.2 } = {}) {
  measures({ from, z, height })
  measures({ to }, from + .01, from + 1000)
  measures({ board }, .001, 100000)
  const { r } = s
  for (const [a, b] of gate ? [[from, gate[0]], [gate[1], to]] : [[from, to]]) {
    if (gate && b - a < 0.3) continue // a gate at the end of the fence leaves nothing to build there
    const n = Math.max(1, Math.round((b - a) / board)), w = (b - a) / n; for (let i = 0; i < n; i++) { const x = a + (i + 0.5) * w, y = ground(x, z) + r.range(0.01, 0.06), h = height + r.range(-0.07, 0.05), e = r.range(-0.003, 0.003); s.block('plank', new Vector3(x, y + h / 2, z + 0.013 + r.range(0, 0.008)), new Vector3(w / 2 - r.range(0.001, 0.004), 0, 0), new Vector3(e, h / 2, r.range(-0.004, 0.004)), new Vector3(0, 0, 0.013), { tint: r.range(0.68, 1.14) }) }
    const m = Math.max(1, Math.round((b - a) / 2.4)), X = i => Math.min(b - 0.06, Math.max(a + 0.06, a + i * (b - a) / m)), Y = i => ground(X(i), z)
    for (let i = 0; i <= m; i++) { s.box('timber', X(i), Y(i) + height / 2 - 0.2, z - 0.13, 0.11, height + 0.5, 0.11); if (i % 2 === 0) s.beam('timber', [X(i), Y(i) + height * 0.75, z - 0.17], [X(i), ground(X(i), z - 1.3) - 0.1, z - 1.3], 0.08) ; if (i < m) for (const q of [0.45, height - 0.4]) s.beam('timber', [X(i), Y(i) + q, z - 0.045], [X(i + 1), Y(i + 1) + q, z - 0.045], 0.05, 0.1) }
  }
}

/** Stack of bricks laid crosswise, `length` along x and `width` along z, ragged on top. Only bricks that can be seen are built. */
export function brickStack(s, { x = 0, z = 0, y = 0, length = 2, width = 1, layers = 14, brick = [0.25, 0.12, 0.065] } = {}) {
  measures({ x, y, z })
  measures({ length, width }, .001, 1000)
  counts({ layers }, 0, 1024)
  measures({ brick: brick[0] }, .001, 1000); measures({ brick: brick[1] }, .001, 1000)

  const { r } = s, [l, b, h] = brick
  if (length * width * layers / (l * b) > 100000) throw new RangeError('Choose length, width, layers and brick for at most 100000 bricks.')
  for (let j = 0; j < layers; j++) { const turn = j % 2, [a, c] = turn ? [b, l] : [l, b], nx = Math.max(1, Math.round(length / (a + 0.006))), nz = Math.max(1, Math.round(width / (c + 0.006))); for (let i = 0; i < nx; i++) for (let k = 0; k < nz; k++) { if ((j < layers - 3 && i && k && i < nx - 1 && k < nz - 1) || (j > layers - 3 && r() < 0.35 * (j - layers + 3))) continue; const X = x + ((i + 0.5) / nx - 0.5) * length + r.range(-0.006, 0.006), Z = z + ((k + 0.5) / nz - 0.5) * width + r.range(-0.006, 0.006); s.box('brick', X, y + (j + 0.5) * (h + 0.002), Z, a, h, c, { tint: r.range(0.7, 1.14) }) } }
}

/** Boards stacked on bearers. */
export function boardStack(s, { x = 0, z = 0, y = 0, length = 4, across = 5, layers = 9, board = [0.21, 0.04] } = {}) {
  measures({ x, y, z })
  measures({ length }, .001, 100000)
  counts({ across }, 1, 256)
  counts({ layers }, 0, 256)

  const { r } = s, [w, h] = board; for (const e of [-0.38, 0, 0.38]) s.box('timber', x + e * length, y + 0.05, z, 0.1, 0.1, across * (w + 0.02))
  for (let j = 0; j < layers; j++) for (let i = 0; i < across; i++) if (j < layers - 2 || r() < 0.7) s.box('plank', x + r.range(-0.12, 0.12), y + 0.1 + (j + 0.5) * (h + 0.004), z + (i - (across - 1) / 2) * (w + 0.015) + r.range(-0.006, 0.006), length * r.range(0.94, 1.02), h, w, { tint: r.range(0.7, 1.14) })
}

/** Loose heap with an uneven outline. Its flanks stay at or below 40 degrees while `height` is under 0.6 of `radius`. */
export function heap(s, { x = 0, z = 0, radius = 3, height = radius * 0.45, material = 'earth', ground = flat, seed = 0 } = {}) {
  measures({ x, z, radius, height })
  measures({ seed }, -9007199254740991, 9007199254740991)

  const n = 40, k = 14, noise = (a, b) => 0.5 * Math.sin(a * 2.1 + seed) * Math.cos(b * 1.7 - seed) + 0.3 * Math.sin(a * 4.3 - b * 3.1 + seed * 2) + 0.2 * Math.sin(b * 7.7 + a * 5.9)
  const at = (i, j) => { const a = i / n * Math.PI * 2, t = j / k, q = radius * t * (1 + 0.16 * noise(Math.cos(a) * 1.3, Math.sin(a) * 1.3)), X = x + Math.cos(a) * q, Z = z + Math.sin(a) * q, rise = height * (1 - t) ** 1.12 * (1 + 0.1 * noise(X * 1.6, Z * 1.6)) * Math.min(1, 0.86 + t); return new Vector3(X, ground(X, Z) + rise - (t === 1 ? 0.06 : 0), Z) }
  const rows = Array.from({ length: k + 1 }, (_, j) => Array.from({ length: n + 1 }, (_, i) => { const p = at(i, j), du = at(i + 0.5, Math.max(j, 0.3)).sub(at(i - 0.5, Math.max(j, 0.3))), dv = at(i, Math.min(k, j + 0.5)).sub(at(i, Math.max(0, j - 0.5))); return [p, j ? du.cross(dv).normalize().multiplyScalar(-1) : new Vector3(0, 1, 0), p.x, p.z] }))
  for (const row of rows) for (const q of row) if (q[1].y < 0) q[1].negate()
  s.skin(material, rows)
}

/** Timber derrick: mast on crossed sills, slewing jib with tackle and hook, winch and guy ropes. `turn` is the direction of the jib, `load` a pallet of bricks on the hook, `guy` the distance of the pegs. */
export function derrick(s, { x = 0, y = 0, z = 0, height = 11, jib = 9, turn = 0.6, hook = 2.6, guy = height * 0.62, load = false } = {}) {
  measures({ x, y, z, height, jib, turn, hook, guy })

  const c = Math.cos(turn), q = Math.sin(turn), P = (a, b, d) => [x + a, y + b, z + d], top = height - 0.25, reach = jib * 0.72, tip = [c * reach, 1.1 + Math.sqrt(jib * jib - reach * reach), q * reach]
  s.pole('pole', P(0, 0.15, 0), P(0, height, 0), 0.16, 0.12, { bow: 0.02, sides: 10 }); s.pole('pole', P(c * 0.2, 1.1, q * 0.2), P(...tip), 0.11, 0.08, { bow: 0.03, sides: 9 })
  for (const [a, b] of [[1, 0], [0, 1]]) { s.beam('timber', P(-a * 1.7, 0.12 + b * 0.02, -b * 1.7), P(a * 1.7, 0.12 + b * 0.02, b * 1.7), 0.22, 0.22); for (const e of [-1, 1]) s.beam('timber', P(a * 1.5 * e, 0.24, b * 1.5 * e), P(a * 0.12 * e, 2.4, b * 0.12 * e), 0.13, 0.13) }
  for (const h of [1.05, 2.45, top]) s.pole('iron', P(0, h - 0.05, 0), P(0, h + 0.05, 0), 0.172, 0.172, { sides: 10 })
  const line = (a, b, r = 0.012) => s.pole('rope', a, b, r, r, { sides: 5 }), side = [-q * 0.05, c * 0.05]
  for (const e of [-1, 1]) line(P(side[0] * e, top, side[1] * e), P(tip[0] + side[0] * e, tip[1], tip[2] + side[1] * e)); for (const e of [-1, 0, 1]) line(P(tip[0] + side[0] * e, tip[1] - 0.2, tip[2] + side[1] * e), P(tip[0] + side[0] * e, hook + 0.5, tip[2] + side[1] * e))
  for (const h of [tip[1] - 0.18, hook + 0.42]) { s.pole('iron', P(tip[0] - side[0], h, tip[2] - side[1]), P(tip[0] + side[0], h, tip[2] + side[1]), 0.12, 0.12, { sides: 12 }); s.beam('iron', P(tip[0], h - 0.18, tip[2]), P(tip[0], h + 0.18, tip[2]), 0.03, 0.14) }
  const bend = Array.from({ length: 7 }, (_, i) => { const a = -1.57 + i / 6 * 4; return P(tip[0] + Math.cos(a) * 0.1 * c, hook + Math.sin(a) * 0.1, tip[2] + Math.cos(a) * 0.1 * q) }); for (let i = 0; i < 6; i++) s.pole('iron', bend[i], bend[i + 1], 0.02, 0.02, { sides: 6 }); s.pole('iron', bend[6], P(tip[0], hook + 0.26, tip[2]), 0.02, 0.02, { sides: 6 })
  // Winch at the foot, opposite the jib.
  const W = (a, b, d) => P(-c * a - q * d, b, -q * a + c * d); s.pole('timber', W(0.62, 1.1, -0.5), W(0.62, 1.1, 0.5), 0.11, 0.11, { sides: 10 }); s.pole('rope', W(0.62, 1.1, -0.26), W(0.62, 1.1, 0.26), 0.135, 0.135, { sides: 10 }); for (const e of [-1, 1]) { s.beam('timber', W(0.2, 0.2, e * 0.44), W(0.75, 1.25, e * 0.44), 0.09, 0.12); s.beam('iron', W(0.62, 1.1, e * 0.5), W(0.62, 1.1, e * 0.62), 0.035); s.beam('iron', W(0.62, 1.1, e * 0.6), W(0.92, 1.3, e * 0.6), 0.03); s.pole('timber', W(0.92, 1.3, e * 0.58), W(0.92, 1.3, e * 0.86), 0.022, 0.022) }
  line(W(0.62, 1.22, 0), P(0, top, 0))
  for (const a of [0.9, 2.99, 5.08]) { const g = turn + a, f = guy; line(P(0, top + 0.1, 0), P(Math.cos(g) * f, 0.1, Math.sin(g) * f), 0.014); s.pole('pole', P(Math.cos(g) * f, -0.3, Math.sin(g) * f), P(Math.cos(g) * f * 1.03, 0.45, Math.sin(g) * f * 1.03), 0.05, 0.05) }
  if (load) { const o = [x + tip[0], y + hook - 1.75, z + tip[2]]; s.box('plank', ...o, 1.2, 0.05, 0.8); brickStack(s, { x: o[0], y: o[1] + 0.025, z: o[2], length: 1, width: 0.62, layers: 8 }); for (const e of [-1, 1]) for (const f of [-1, 1]) line([o[0] + e * 0.58, o[1], o[2] + f * 0.38], P(tip[0], hook - 0.08, tip[2]), 0.01) }
  return { hook: P(tip[0], hook, tip[2]) }
}
