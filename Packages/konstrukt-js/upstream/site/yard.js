import { counts, measures } from '../limits.js'
import { Vector3 } from 'three'

const flat = () => 0, mix = (a, b, t) => a + (b - a) * t
const paint = (tint, k) => typeof tint === 'number' ? tint * k : tint.map(v => v * k)
/** Sawn wood turns grey in the rain. */
const grey = (tint, k) => [0.86, 0.95, 1.1].map((v, i) => v * k * (typeof tint === 'number' ? tint : tint[i]))

/** Long shed on posts, open to the front: length along x from `x`, front posts at `z`, body towards -z. `eave` is the top of the wall plate, the ridge lies `rise` above it. */
export function openShed(s, { x = 0, y = 0, z = 0, length = 18, depth = 9, eave = 3.6, rise = depth * 0.16, bay = 4.4, roof = 'felt', back = 'boards', ends = 'boards', overhang = 0.7, stock = 0, ground = flat, tint = 1, detail = 'full' } = {}) {
  measures({ x, y, z, eave, rise, overhang, stock })
  measures({ length, depth }, .01, 1000)
  measures({ bay }, .01, 100000)
  const { r } = s, low = detail === 'low', n = Math.max(1, low ? Math.min(12, Math.round(length / bay)) : Math.round(length / bay)), w = length / n, half = depth / 2, pitch = rise / half, long = Math.hypot(half, rise) / half, X = i => x + i * w, wall = Array.isArray(ends) ? ends : [ends, ends]
  // Height of the rafter tops over the depth, and the ground below a point.
  const top = d => y + eave + 0.16 + rise - Math.abs(d - half) * pitch, foot = (a, d) => y + ground(a, z - d), P = (a, d, up = 0) => [a, top(d) + up, z - d], side = 0.35
  if (low) return farShed()
  const middle = depth > 10, rows = [0.1, ...middle ? [half] : [], depth - 0.1], wood = () => r.range(0.62, 0.95)
  for (let i = 0; i <= n; i++) {
    const a = Math.min(x + length - 0.1, Math.max(x + 0.1, X(i)))
    for (const d of rows) {
      const g = foot(a, d), head = y + eave - (d === half ? 0 : 0.2)
      s.box('concrete', a, g + 0.06, z - d, 0.42, 0.42, 0.42, { tint: r.range(0.75, 1) }); s.beam('timber', [a, g + 0.26, z - d], [a, head, z - d], 0.18, 0.18, { tint: wood() })
      // Knee braces to the wall plate and to the tie beam.
      if (d !== half) for (const e of [-1, 1]) if ((e < 0 && i > 0) || (e > 0 && i < n)) s.beam('timber', [a + e * 0.05, head - 0.82, z - d], [a + e * 0.85, head + 0.03, z - d], 0.1, 0.12, { tint: wood() })
      for (const e of d === half ? [-1, 1] : [d < half ? -1 : 1]) s.beam('timber', [a, y + eave - 0.95, z - d + e * 0.05], [a, y + eave + 0.05, z - d + e * 0.85], 0.1, 0.12, { tint: wood() })
    }
    // Truss: tie beam, principal rafters, king post with two struts, and posts under the purlins.
    const t = y + eave, tie = wood(), q = half * 0.5, up = d => top(d) - 0.22
    s.box('timber', a, t + 0.1, z - half, 0.16, 0.2, depth - 0.02, { tint: tie })
    s.beam('timber', [a, t + 0.2, z - half], [a, up(half), z - half], 0.15, 0.15, { tint: wood() })
    for (const e of [-1, 1]) if (rise > 0.7) s.beam('timber', [a, t + 0.24, z - half - e * 0.08], [a, up(half + e * q), z - half - e * q], 0.1, 0.12, { tint: wood() })
  }
  for (const d of [0.1, depth - 0.1]) for (let i = 0; i < n; i++) s.beam('timber', [X(i), y + eave - 0.1, z - d], [X(i + 1), y + eave - 0.1, z - d], 0.18, 0.2, { tint: wood() })
  for (const d of [half, ...half > 3 ? [half * 0.5, half * 1.5] : []]) for (let i = 0; i < n; i++) s.beam('timber', [X(i) - (i ? 0 : side), top(d) - 0.22, z - d], [X(i + 1) + (i < n - 1 ? 0 : side), top(d) - 0.22, z - d], 0.14, 0.16, { tint: wood() })
  const edge = [-overhang, depth + overhang], m = Math.ceil((length + side * 1.4) / 0.95)
  for (let i = 0; i <= m; i++) for (const e of [0, 1]) { const a = mix(x - side * 0.7, x + length + side * 0.7, i / m); s.beam('timber', P(a, edge[e], -0.07), P(a, half, -0.07), 0.08, 0.14, { tint: wood() }) }

  const from = x - side, to = x + length + side, run = half + overhang
  // `t` runs up the slope from the eave to the ridge, `lift` stands square to it.
  const at = (e, a, t, lift = 0) => new Vector3(a, top(e ? edge[1] : edge[0]) + t * run * pitch + lift / long, z - (e ? edge[1] - t * run : edge[0] + t * run) + (e ? -1 : 1) * lift * pitch / long)
  const plank = (e, a0, a1, t0, t1, lift, thick, o) => {
    const c = at(e, (a0 + a1) / 2, (t0 + t1) / 2, lift), up = at(e, 0, 1).sub(at(e, 0, 0)).normalize(), out = at(e, 0, 0, 1).sub(at(e, 0, 0))
    s.block(o.material ?? 'plank', c, new Vector3((a1 - a0) / 2, 0, 0), up.multiplyScalar((t1 - t0) * run * long / 2), out.multiplyScalar(thick / 2), o)
  }
  const slope = run * long
  if (roof === 'boards') {
    // Laths on the rafters, then boards from eave to ridge whose joints are covered by a second layer. Long slopes take two courses.
    const laths = Math.ceil(slope / 1.1), courses = slope > 5.2 ? 2 : 1, k = Math.round((to - from) / 0.25), b = (to - from) / k
    for (const e of [0, 1]) {
      for (let j = 0; j <= laths; j++) { const t = mix(0.04 / slope, 1 - 0.1 / slope, j / laths); plank(e, from, to, t, t + 0.07 / slope, 0.02, 0.04, { tint: wood(), material: 'timber' }) }
      for (let c = 0; c < courses; c++) { const t0 = c / courses, t1 = Math.min(1, (c + 1) / courses), lap = c ? 0.12 / slope : 0, lift = 0.052 + c * 0.05
        for (let i = 0; i < k; i++) plank(e, from + (i + 0.04) * b, from + (i + 0.96) * b, t0 - lap - r.range(0, 0.05) / slope, t1, lift, 0.022, { tint: grey(tint, r.range(0.5, 0.78)) })
        for (let i = 1; i < k; i++) plank(e, from + (i - 0.24) * b, from + (i + 0.24) * b, t0 - lap - r.range(0, 0.07) / slope, t1, lift + 0.023, 0.022, { tint: grey(tint, r.range(0.55, 0.9)) }) }
    }
    for (const e of [0, 1]) for (let i = 0; i < n; i++) plank(e, mix(from, to, i / n), mix(from, to, (i + 1) / n), 1 - 0.2 / slope, 1 + 0.03 / slope, courses * 0.05 + 0.05, 0.026, { tint: grey(tint, r.range(0.5, 0.75)) })
  } else {
    // Boarding along the building, seen from below.
    const k = Math.ceil(slope / 0.24)
    for (const e of [0, 1]) for (let j = 0; j < k; j++) for (let i = 0; i < n; i++) plank(e, i ? X(i) : from, i < n - 1 ? X(i + 1) : to, j / k, (j + 0.97) / k, 0.011, 0.022, { tint: r.range(0.55, 0.85) })
    // Tarred felt in strips from eave to ridge, turned up at three-edged battens that carry caps of felt.
    const strips = Math.max(1, Math.round((to - from) / 1.02)), b = (to - from) / strips, steps = Math.max(3, Math.ceil(slope / 0.9))
    for (const e of [0, 1]) for (let i = 0; i < strips; i++) {
      const tone = r.range(0.82, 1.18), sag = Array.from({ length: steps + 1 }, () => r.range(-0.004, 0.012)), lift = (u, j) => 0.032 + sag[j] * Math.sin(u * Math.PI)
      const row = j => { const a = [0, 0.2, 0.5, 0.8, 1].map(u => { const p = at(e, from + (i + u) * b, j / steps * (1 + 0.02 / slope), lift(u, j)), d = 0.02, nrm = at(e, 0, 0, 1).sub(at(e, 0, 0)); nrm.x = -(lift(Math.min(1, u + d), j) - lift(Math.max(0, u - d), j)) / (2 * d * b); return [p, nrm.normalize(), u * b + i * 1.37, j / steps * slope + i * 0.7] }); return e ? a.reverse() : a }
      s.skin('felt', Array.from({ length: steps + 1 }, (_, j) => row(j)), paint(tint, tone))
      // Its underside keeps the sun out of the joints of the boarding.
      const under = [[i, 0], [i + 1, 0], [i + 1, 1], [i, 1]].map(([u, t]) => at(e, from + u * b, t, 0.024)); s.face('felt', e ? under : under.reverse(), { tint: 0.5 })
      const p0 = at(e, from + i * b, 0, 0.034), p1 = at(e, from + (i + 1) * b, 0, 0.034), drop = [0, -0.09, 0], lo = p => [p.x, p.y + drop[1], p.z], q = [p0.toArray(), lo(p0), lo(p1), p1.toArray()]
      s.face('felt', e ? q.reverse() : q, { tint: paint(tint, tone * 0.9) })
      if (r() < 0.16) { const t = r.range(0.1, 0.75), a = from + (i + r.range(0.1, 0.4)) * b; plank(e, a, a + r.range(0.35, 0.55), t, t + r.range(0.5, 1.1) / slope, 0.045, 0.006, { material: 'felt', tint: paint(tint, r.range(0.55, 1.5)) }) }
    }
    for (const e of [0, 1]) for (let i = 0; i <= strips; i++) {
      const a = from + i * b, tone = paint(tint, r.range(0.7, 1)), h = 0.075, v = 0.045, c = [at(e, a - v, -0.02 / slope, 0.03), at(e, a, -0.02 / slope, h), at(e, a + v, -0.02 / slope, 0.03)], d = [at(e, a - v, 1, 0.03), at(e, a, 1, h), at(e, a + v, 1, 0.03)], put = q => s.face('felt', e ? q.reverse() : q, { tint: tone })
      put([c[0], c[1], d[1], d[0]]); put([c[1], c[2], d[2], d[1]]); put([c[0], c[2], c[1]])
    }
    // Cap along the ridge.
    for (const e of [0, 1]) for (let i = 0; i < n; i++) plank(e, mix(from, to, i / n), mix(from, to, (i + 1) / n), 1 - 0.26 / slope, 1 + 0.02 / slope, 0.08, 0.01, { material: 'felt', tint: paint(tint, r.range(0.75, 1.05)) })
  }
  // Barge boards.
  for (const a of [from - 0.014, to + 0.014]) for (const e of [0, 1]) plank(e, a - 0.014, a + 0.014, -0.01, 1, -0.05, 0.21, { tint: grey(1, wood()) })

  if (back === 'boards') {
    const k = Math.round(length / 0.2), b = length / k, d = depth + 0.02
    for (let i = 0; i < k; i++) { const a = x + (i + 0.5) * b, g = foot(a, d) + r.range(0.03, 0.12), h = y + eave - 0.02 - g; s.box('plank', a, g + h / 2, z - d, b - r.range(0.004, 0.022), h, 0.024, { tint: grey(1, r.range(0.42, 0.78)) }) }
    for (const h of [0.45, eave * 0.52]) for (let i = 0; i < n; i++) s.box('timber', X(i) + w / 2, y + h, z - depth + 0.05, w - 0.18, 0.12, 0.08, { tint: wood() })
  }
  for (const e of [0, 1]) {
    const kind = wall[e], out = e ? 1 : -1, face = x + (e ? length : 0) + out * 0.02, line = (d, up) => [face, up, z - d]
    // The outline is anticlockwise seen from outside at the right end, and turned round at the left.
    const put = (material, q, t, o) => s.slab(material, e ? q : q.reverse(), [-out * t, 0, 0], o)
    if (kind === 'boards' || kind === 'gable') {
      const k = Math.round(depth / 0.2), b = depth / k
      for (let i = 0; i < k; i++) { const c = r.range(0.003, 0.011), d0 = i * b + c, d1 = (i + 1) * b - c, g = kind === 'gable' ? y + eave - 0.16 - r.range(0, 0.03) : foot(face, (d0 + d1) / 2) + r.range(0.03, 0.12), cap = d => top(d) - 0.03, mid = d0 < half && d1 > half; put('plank', [line(d0, g), line(d1, g), line(d1, cap(d1)), ...mid ? [line(half, cap(half))] : [], line(d0, cap(d0))], 0.024, { tint: grey(1, r.range(0.42, 0.78)), grain: [0, 1, 0] }) }
      if (kind === 'boards') for (const h of [0.45, eave * 0.52]) s.box('timber', face - out * 0.07, y + h, z - half, 0.08, 0.12, depth - 0.3, { tint: wood() })
    } else if (kind === 'render') {
      const g = Math.min(foot(face, 0), foot(face, depth)) - 0.3, cap = d => top(d) - 0.02
      put('render', [line(0, g), line(depth, g), line(depth, cap(depth)), line(half, cap(half)), line(0, cap(0))], 0.27, { tint: r.range(0.9, 1.05), grain: [0, 1, 0] })
      s.box('render', face + out * 0.012, (g + foot(face, half) + 0.45) / 2, z - half, 0.05, foot(face, half) + 0.45 - g, depth + 0.03, { tint: 0.62 })
    }
  }
  if (stock) for (let i = 0; i < n; i++) if (r() < stock) lumberStack(s, { x: X(i) + w / 2, y: y + ground(X(i) + w / 2, z - half), z: z - depth * (middle ? 0.72 : 0.55), length: Math.min(w - 0.7, 4.6), width: Math.min(depth * (middle ? 0.34 : 0.6), 1.8), layers: Math.floor(r.range(0.35, 0.72) * (eave - 0.4) / 0.055), cover: false })

  function farShed() {
    const { r } = s, from = x - side, to = x + length + side, e0 = -overhang, e1 = depth + overhang, dark = 0.5, name = roof === 'boards' ? 'plank' : 'felt'
    const bar = (a, d, y0, y1, k) => { for (const [px, pz] of [[1, 0], [0, 1], [-1, 0], [0, -1]]) { const c = new Vector3(a + px * k, 0, z - d + pz * k), t = new Vector3(pz * k, 0, -px * k), A = c.clone().sub(t), B = c.clone().add(t); s.face('timber', [[A.x, y0, A.z], [B.x, y0, B.z], [B.x, y1, B.z], [A.x, y1, A.z]], { tint: 0.6 }) } }
    for (let i = 0; i <= n; i++) { const a = Math.min(to - side - 0.1, Math.max(x + 0.1, X(i))); for (const d of back === 'boards' ? [0.1] : [0.1, depth - 0.1]) bar(a, d, foot(a, d), y + eave, 0.1)
      for (const q of [-1, 1]) if ((q < 0 && i) || (q > 0 && i < n)) s.face('timber', q > 0 ? [[a, y + eave - 1, z - 0.1], [a + 0.9, y + eave - 0.15, z - 0.1], [a + 0.75, y + eave - 0.1, z - 0.1], [a, y + eave - 0.8, z - 0.1]] : [[a, y + eave - 1, z - 0.1], [a, y + eave - 0.8, z - 0.1], [a - 0.75, y + eave - 0.1, z - 0.1], [a - 0.9, y + eave - 0.15, z - 0.1]], { tint: 0.6 }) }
    s.box('timber', x + length / 2, y + eave - 0.1, z - 0.1, length, 0.2, 0.18, { tint: 0.6 })
    for (let i = 0; i < n; i++) {
      const a = mix(from, to, i / n), b = mix(from, to, (i + 1) / n), tone = () => name === 'plank' ? grey(tint, r.range(0.55, 0.8)) : paint(tint, r.range(0.85, 1.12))
      s.face(name, [P(a, e0, 0.04), P(b, e0, 0.04), P(b, half, 0.04), P(a, half, 0.04)], { tint: tone() }).face(name, [P(b, e1, 0.04), P(a, e1, 0.04), P(a, half, 0.04), P(b, half, 0.04)], { tint: tone() })
      s.face('timber', [P(b, e0, -0.14), P(a, e0, -0.14), P(a, half, -0.14), P(b, half, -0.14)], { tint: dark }).face('timber', [P(a, e1, -0.14), P(b, e1, -0.14), P(b, half, -0.14), P(a, half, -0.14)], { tint: dark })
      if (back === 'boards') { const c = X(i), d = X(i + 1), g = Math.min(foot(c, depth), foot(d, depth)), h = y + eave + 0.1; s.face('plank', [[d, g, z - depth], [c, g, z - depth], [c, h, z - depth], [d, h, z - depth]], { tint: grey(1, r.range(0.45, 0.7)) }).face('plank', [[c, g, z - depth + 0.02], [d, g, z - depth + 0.02], [d, h, z - depth + 0.02], [c, h, z - depth + 0.02]], { tint: 0.35 }) }
    }
    s.face('timber', [P(from, e0, -0.14), P(to, e0, -0.14), P(to, e0, 0.04), P(from, e0, 0.04)], { tint: 0.7 }).face('timber', [P(to, e1, -0.14), P(from, e1, -0.14), P(from, e1, 0.04), P(to, e1, 0.04)], { tint: 0.7 })
    for (const e of [0, 1]) {
      const a = e ? to : from, face = x + (e ? length : 0), turn = q => e ? q : q.reverse(), kind = wall[e]
      s.face('timber', turn([P(a, e0, -0.14), P(a, half, -0.14), P(a, half, 0.04), P(a, e0, 0.04)]), { tint: 0.7 }).face('timber', turn([P(a, half, -0.14), P(a, e1, -0.14), P(a, e1, 0.04), P(a, half, 0.04)]), { tint: 0.7 })
      if (kind === 'open') continue
      const g = kind === 'gable' ? y + eave - 0.16 : Math.min(foot(face, 0), foot(face, depth)), poly = [[face, g, z], [face, g, z - depth], P(face, depth, -0.1), P(face, half, -0.1), P(face, 0, -0.1)], o = kind === 'render' ? { material: 'render', tint: 1 } : { material: 'plank', tint: 0.6 }
      s.face(o.material, turn(poly.slice()), { tint: kind === 'render' ? 1 : grey(1, o.tint), grain: [0, 1, 0] }); s.face(o.material, turn(poly.map(([, b, c]) => [face - (e ? 0.05 : -0.05), b, c])).reverse(), { tint: o.tint * 0.5, grain: [0, 1, 0] })
    }
    if (stock) for (let i = 0; i < n; i++) if (r() < stock) { const h = r.range(0.35, 0.7) * eave, a = X(i) + w / 2, g = y + ground(a, z - half); s.box('plank', a, g + h / 2 + 0.1, z - depth * 0.55, w * 0.8, h, Math.min(1.8, depth * 0.5), { tint: r.range(0.7, 1) }) }
  }
}

/** Stack of sawn boards that dries in the open: bearers, layers parted by crosswise stickers, a sloping cover of loose boards. Centred at `x`, `z`, boards along x. Returns the height without the cover. */
export function lumberStack(s, { x = 0, y = 0, z = 0, length = 4.5, width = 1.6, layers = 22, board = [0.18, 0.03], sticker = [0.04, 0.025], cover = true, leaning = 0, tint = 1, detail = 'full' } = {}) {
  measures({ x, y, z, length, width, leaning })
  counts({ layers }, 0, 1024)
  measures({ board: board[0] }, .001, 1000)
  const { r } = s, [b, h] = board, [q, gap] = sticker, step = h + gap, base = y + 0.34, tall = base + layers * step - gap, age = r.range(0.78, 1.05), tone = (a, c) => paint(tint, age * r.range(a, c)), worn = (a, c) => grey(tint, age * r.range(a, c)), over = 0.35
  if (detail === 'low') {
    const slabs = Math.max(2, Math.min(7, Math.round(layers / 3))), part = (tall - base) / slabs
    s.box('timber', x, (base + tall) / 2, z, length - 0.3, tall - base - 0.04, width - 0.3, { tint: 0.22 })
    for (const e of [-0.36, 0.36]) s.box('timber', x + e * length, y + 0.16, z, 0.22, 0.36, width, { tint: 0.5 })
    for (let i = 0; i < slabs; i++) s.box('plank', x + r.range(-0.05, 0.05), base + (i + 0.36) * part, z, length, part * 0.72, width, { tint: tone(0.72, 1.05) })
    if (cover) s.block('plank', new Vector3(x, tall + 0.2, z), new Vector3(length / 2 + over, 0.12, 0), new Vector3(-0.004, 0.03, 0), new Vector3(0, 0, width / 2 + 0.12), { tint: worn(0.6, 0.85) })
    return tall - y
  }
  const rows = Math.max(3, Math.round(length / 1.3) + 1), X = i => mix(-length / 2 + 0.12, length / 2 - 0.12, i / (rows - 1)), across = Math.max(2, Math.round(width / (b + 0.03))), pace = width / across
  for (let i = 0; i < rows; i++) { for (const e of [-1, 0, 1]) s.box('concrete', x + X(i), y + 0.07, z + e * (width / 2 - 0.12), 0.26, 0.24, 0.26, { tint: r.range(0.7, 0.95) }); s.box('timber', x + X(i), y + 0.265, z, 0.14, 0.15, width + 0.12, { tint: r.range(0.55, 0.85) }) }
  // Boards of one stack differ in length, so the ends step in and out. The upper layers are often short of a board.
  for (let j = 0; j < layers; j++) {
    const at = base + j * step, slip = r.range(-0.03, 0.03)
    for (let i = 0; i < across; i++) { if (j > layers - 3 && r() < 0.15) continue; const l = length * r.range(0.955, 1.02); s.box('plank', x + slip + r.range(-0.05, 0.05), at + h / 2, z + (i + 0.5 - across / 2) * pace + r.range(-0.006, 0.006), l, h, b * r.range(0.9, 1.02), { tint: tone(0.72, 1.1) }) }
    if (j < layers - 1) for (let i = 0; i < rows; i++) s.box('timber', x + X(i) + r.range(-0.02, 0.02), at + h + gap / 2, z, q, gap, width + r.range(0, 0.12), { tint: r.range(0.75, 1.15) })
  }
  if (cover) {
    // Packings of rising height carry two layers of boards, the upper one over the joints of the lower.
    const lift = i => 0.05 + 0.24 * i / (rows - 1), end = length / 2 + over, k = Math.max(2, Math.round((width + 0.24) / 0.23)), w = (width + 0.24) / k, up = 0.24 / (X(rows - 1) - X(0)), line = a => tall + 0.05 + (a - X(0)) * up
    for (let i = 0; i < rows; i++) s.box('timber', x + X(i), tall + lift(i) / 2, z, 0.12, lift(i), width + 0.1, { tint: r.range(0.6, 0.9) })
    for (const n of [0, 1]) for (let i = 0; i < k - n; i++) { const c = z + (i + 0.5 + n / 2 - k / 2) * w + r.range(-0.012, 0.012), a = -end + r.range(-0.08, 0.1), d = end + r.range(-0.1, 0.08), o = 0.014 + n * 0.026; s.beam('plank', [x + a, line(a) + o, c], [x + d, line(d) + o + r.range(0, 0.01), c + r.range(-0.015, 0.015)], w * (n ? 0.62 : 0.94), 0.024, { tint: worn(0.5, 0.82) }) }
    for (const t of [-0.55, 0.5]) { const a = t * length / 2 + r.range(-0.1, 0.1); s.beam('timber', [x + a, line(a) + 0.095, z - width / 2 - 0.05], [x + a + r.range(-0.1, 0.1), line(a) + 0.095, z + width / 2 + 0.06], 0.13, 0.09, { tint: r.range(0.55, 0.85) }) }
  }
  for (let i = 0; i < leaning; i++) { const a = x + r.range(-0.42, 0.3) * length, up = Math.min(tall - y, r.range(1.5, 2.6)), out = up * 0.28; s.beam('plank', [a, y + 0.01, z + width / 2 + 0.1 + out], [a + r.range(-0.2, 0.2), y + up, z + width / 2 + 0.1], b, h, { tint: tone(0.8, 1.15) }) }
  return tall - y
}

/** Painted panel on posts with raking struts behind, facing +z: left end at `x`, lower edge `up` above the ground. It carries no lettering. */
export function billboard(s, { x = 0, y = 0, z = 0, width = 8, height = 2.4, up = 1.6, tint = 1, ground = flat, detail = 'full' } = {}) {
  measures({ x, y, z, width, height, up })
  const { r } = s, low = detail === 'low', n = Math.max(1, Math.round(width / 2.6)), top = y + up + height, X = i => mix(x + 0.25, x + width - 0.25, i / n)
  for (let i = 0; i <= n; i++) {
    const a = X(i), g = y + ground(a, z - 0.16), back = up + height * 0.62, o = { tint: r.range(0.5, 0.8) }
    s.beam('timber', [a, g - 0.4, z - 0.16], [a, top - 0.05, z - 0.16], 0.16, 0.16, o); s.beam('timber', [a, y + back, z - 0.24], [a, y + ground(a, z - 0.24 - back * 0.6) - 0.2, z - 0.24 - back * 0.6], 0.1, 0.13, o)
  }
  if (low) { s.box('panel', x + width / 2, y + up + height / 2, z - 0.02, width, height, 0.08, { tint }); return }
  for (const t of [0.08, 0.5, 0.92]) s.box('timber', x + width / 2, y + up + height * t, z - 0.055, width - 0.06, 0.1, 0.07, { tint: r.range(0.55, 0.8) })
  // Tongued boards, painted as one, each weathered a little on its own.
  const k = Math.max(1, Math.round(height / 0.17)), b = height / k, cuts = i => [0, ...i % 2 ? [0.34, 0.68] : [0.5], 1].map(t => x + width * t)
  for (let j = 0; j < k; j++) { const c = cuts(j); for (let i = 0; i + 1 < c.length; i++) s.box('panel', (c[i] + c[i + 1]) / 2, y + up + (j + 0.5) * b, z - 0.01 + r.range(-0.0015, 0.0015), c[i + 1] - c[i] - 0.003, b - 0.005, 0.022, { tint: paint(tint, r.range(0.93, 1.03)) }) }
  const rim = paint(tint, 0.6); for (const e of [0, 1]) { s.box('panel', x + width / 2, y + up + e * height, z + 0.012, width + 0.14, 0.1, 0.05, { tint: rim }); s.box('panel', x + e * width, y + up + height / 2, z + 0.012, 0.1, height - 0.1, 0.05, { tint: rim }) }
  s.beam('panel', [x - 0.1, top + 0.075, z - 0.01], [x + width + 0.1, top + 0.075, z - 0.01], 0.16, 0.03, { tint: rim })
}
