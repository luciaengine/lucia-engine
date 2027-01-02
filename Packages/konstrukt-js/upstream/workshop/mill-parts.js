import { random, xyz } from '../crossings/geometry.js'

const oak = 0x674c36, framing = 0x5b4231, plank = 0x7b6148, wet = 0x5d4a39, glass = 0x1b2325

export const tones = (seed, i, spread = .08) => 1 - spread + 2 * spread * random(seed ^ Math.imul(i + 1, 8191))
export const box = (x0, x1, y0, y1) => [[x0, y0], [x1, y0], [x1, y1], [x0, y1]]

// Cut a convex outline where the signed distance turns negative.
export function clip(outline, distance) {
  const out = []
  for (const [i, p] of outline.entries()) {
    const q = outline[(i + 1) % outline.length], a = distance(...p), b = distance(...q)
    if (a >= 0) out.push(p)
    if (a * b < 0) out.push([0, 1].map(k => p[k] + (q[k] - p[k]) * a / (a - b)))
  }
  return out.filter((p, i) => {
    const q = out[(i + 1) % out.length]
    return Math.hypot(p[0] - q[0], p[1] - q[1]) > 1e-5
  })
}

// A diagonal timber, cut to the clear field between its posts and rails.
export function strut([ax, ay], [bx, by], width, [x0, x1, y0, y1]) {
  const l = Math.hypot(bx - ax, by - ay), dx = (bx - ax) / l, dy = (by - ay) / l, w = width / 2
  const from = [ax - dx * width * 2, ay - dy * width * 2], to = [bx + dx * width * 2, by + dy * width * 2]
  let shape = [[from[0] + dy * w, from[1] - dx * w], [to[0] + dy * w, to[1] - dx * w],
    [to[0] - dy * w, to[1] + dx * w], [from[0] - dy * w, from[1] + dx * w]]
  for (const f of [x => x - x0, x => x1 - x, (x, y) => y - y0, (x, y) => y1 - y]) shape = clip(shape, f)
  return shape
}

export const frame = (o, e, y, n) => ({ o, e, y, n })
export const place = (f, x, y, d) => f.o.clone().addScaledVector(f.e, x).addScaledVector(f.y, y).addScaledVector(f.n, d)

// A flat piece with a convex, anticlockwise outline in the plane of its frame.
// `grain` runs along x, y, the thickness n or an angle in that plane.
export function piece(model, role, material, color, f, outline, front, back, { grain = 'x', info = {}, tone = 1, loose = true } = {}) {
  const depth = grain === 'n', angle = grain === 'y' ? Math.PI / 2 : typeof grain === 'number' ? grain : 0
  const c = Math.cos(angle), s = Math.sin(angle), count = outline.length
  // Loose timbers start anywhere in the grain. Render runs on across a seam.
  const shift = loose ? random(model.plan.seed ^ model.plan.parts.length) * 2 : 0
  const mid = outline.reduce((m, p) => [m[0] + p[0] / count, m[1] + p[1] / count], [0, 0])
  return model.add(role, material, color, { from: xyz(place(f, ...mid, back)), to: xyz(place(f, ...mid, front)), ...info }, batch => {
    const uv = (x, y) => depth ? [x, y] : [x * c + y * s + shift, y * c - x * s]
    for (const [d, sign] of [[front, 1], [back, -1]]) {
      const n = f.n.clone().multiplyScalar(sign)
      const ids = outline.map(([x, y]) => batch.vertex(place(f, x, y, d), n, ...uv(x, y), tone))
      for (let i = 2; i < count; i++) batch.indices.push(ids[0], ids[sign > 0 ? i - 1 : i], ids[sign > 0 ? i : i - 1])
    }
    for (let i = 0; i < count; i++) {
      const p = outline[i], q = outline[(i + 1) % count], l = Math.hypot(q[0] - p[0], q[1] - p[1])
      const n = f.e.clone().multiplyScalar((q[1] - p[1]) / l).addScaledVector(f.y, (p[0] - q[0]) / l)
      const along = Math.abs((q[0] - p[0]) * c + (q[1] - p[1]) * s) > l * .5
      const map = ([x, y], d, run) => {
        if (depth) return [d + shift, run]
        const [g, h] = uv(x, y)
        return along ? [g, h + d] : [g + d, h]
      }
      batch.quad(...[[p, back, 0], [q, back, l], [q, front, l], [p, front, 0]]
        .map(([r, d, run]) => batch.vertex(place(f, ...r, d), n, ...map(r, d, run), tone * .96)))
    }
  })
}

export function glaze(model, plane, [x0, x1, y0, y1], info, inset) {
  const t = .065, a = x0 + t, b = x1 - t, low = y0 + t, high = y1 - t
  const put = (role, outline, front, back, grain, material = 'wood', color = framing) =>
    piece(model, role, material, color, plane, outline, front, back, { grain, info })
  put('window-frame', box(x0, x1, y0, low), .035, -.12, 'x')
  put('window-frame', box(x0, x1, high, y1), .02, -.12, 'x')
  put('window-frame', box(x0, a, low, high), .012, -.12, 'y')
  put('window-frame', box(b, x1, low, high), .012, -.12, 'y')
  put('window-pane', box(a, b, low, high), -.07, -.08, 'x', 'metal', glass)
  if (!model.full) return
  const mx = (a + b) / 2, my = low + (high - low) * .58
  put('window-bar', box(mx - .016, mx + .016, low, high), -.04, -.07, 'y')
  put('window-bar', box(a, mx - .016, my - .014, my + .014), -.044, -.07, 'x')
  put('window-bar', box(mx + .016, b, my - .014, my + .014), -.044, -.07, 'x')
}

// Axial sections share the same rotation, including the drive in the house.
export function rotor(model, plane, turn, ids) {
  const spin = (outline, angle) => {
    const c = Math.cos(angle + turn), d = Math.sin(angle + turn)
    return outline.map(([x, y]) => [x * c - y * d, x * d + y * c])
  }
  const disc = (r, sides) => Array.from({ length: sides }, (_, i) => {
    const a = (i + .5) * 2 * Math.PI / sides
    return [r / Math.cos(Math.PI / sides) * Math.cos(a), r / Math.cos(Math.PI / sides) * Math.sin(a)]
  })
  const part = (role, material, color, outline, angle, d0, d1, options) =>
    ids.push(piece(model, role, material, color, plane, spin(outline, angle), d1, d0, options).id)
  return { part, disc }
}

export function floats(part, s, shaft, turn, wide = false) {
  const { wheelRadius: R, wheelWidth: W, paddles } = s, half = W / 2
  const depth = Math.min(wide ? .56 : .45, Math.max(.2, R * .3)), outer = R - depth, rim = outer - .11, step = 2 * Math.PI / paddles
  const rings = wide && s.detail === 'low' ? [-1, 1] : W > 1.3 ? [-1, 0, 1] : [-1, 1], offset = half - Math.min(.14, W * .2)
  const arms = wide ? paddles : 6, spoke = i => wide ? i * step : i * Math.PI / 3, w = wide ? .066 : .045
  for (const [ring, side] of rings.entries()) {
    const d = side * offset, chord = Math.cos(step / 2)
    for (let i = 0; i < arms; i++) part('wheel-arm', 'wood', plank, box(shaft, rim * chord, -w, w), spoke(i),
      d - (wide ? .047 : .03), d + (wide ? .047 : .03), { grain: spoke(i) + turn, info: { ring } })
    for (let i = 0; i < paddles; i++) {
      const corner = (r, a) => [r * Math.cos(a), r * Math.sin(a)]
      part('wheel-felloe', 'wood', oak, [corner(rim, -step / 2), corner(outer, -step / 2), corner(outer, step / 2), corner(rim, step / 2)],
        i * step, d - (wide ? .055 : .04), d + (wide ? .055 : .04), { grain: i * step + turn + Math.PI / 2, tone: tones(s.seed, i + ring * 40), info: { ring } })
      part('wheel-start', 'wood', oak, box(outer * chord, R - .05, -.035, .035), i * step,
        d - .035, d + .035, { grain: i * step + turn, info: { ring, paddle: i } })
    }
  }
  // Wide floats use two edge-joined boards. The outer one carries the wet edge.
  if (wide && s.detail === 'full') {
    for (let i = 0; i < paddles; i++) {
      const mid = R - .245
      part('wheel-board', 'wood', 0x886644, box(outer + .015, mid, .035, .071), i * step,
        -half, half, { grain: 'n', tone: tones(s.seed, i + 120), info: { paddle: i } })
    }
  }
  const tip = Math.sqrt(R * R - .07 ** 2)
  for (let i = 0; i < paddles; i++) part('wheel-paddle', 'wood', wet, box(wide && s.detail === 'full' ? R - .245 : outer + .02, tip, .035, .07), i * step,
    -half, half, { grain: 'n', tone: tones(s.seed, i + 90), info: { paddle: i } })
}
