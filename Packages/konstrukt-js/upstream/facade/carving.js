import { counts, measures } from '../limits.js'
import { Matrix4, Vector3 } from 'three'
import { Frame } from './mesh.js'
import { ring, sphere, volute } from './ornament.js'

/** Carved foliage, wreaths and scrollwork of the Renaissance and its revivals. Sizes in metres; everything lies on a front and rises by `depth` from `d`. */
const mix = (a, b, t) => a + (b - a) * t
/** Smooth curve through points. */
const through = (points, n = 6, closed = false) => {
  const p = i => closed ? points[(i + points.length) % points.length] : points[Math.max(0, Math.min(points.length - 1, i))], out = [], last = closed ? points.length : points.length - 1
  for (let i = 0; i < last; i++) for (let j = 0; j < n; j++) { const t = j / n, [a, b, c, d] = [p(i - 1), p(i), p(i + 1), p(i + 2)]; out.push([0, 1].map(k => .5 * (2 * b[k] + (c[k] - a[k]) * t + (2 * a[k] - 5 * b[k] + 4 * c[k] - d[k]) * t * t + (3 * b[k] - a[k] - 3 * c[k] + d[k]) * t ** 3))) }
  if (!closed) out.push(points.at(-1)); return out
}

/** Carved leaf with a wavy edge, from (x, y) in direction `a`. `lift` raises the tip off the ground. */
export function leaf(m, f, x, y, a, l, { d = 0, depth = .05, wide = .5, zone = 'stone', lift = 0 } = {}) {
  measures({ d, depth, wide, lift, l })
  const M = f.matrix(x, y, d).multiply(new Matrix4().makeRotationZ(a - Math.PI / 2)).multiply(new Matrix4().makeRotationX(lift)).multiply(new Matrix4().makeScale(l * wide, l, depth))
  m.repeat('carved' + zone, q => { q.loft(Array.from({ length: 15 }, (_, i) => { const t = i / 14, w = .5 * Math.sin(Math.PI * t ** .8) ** .75 * (.72 + .28 * Math.abs(Math.cos(t * 9.4))); return [1, .7, .35, .08, 0, -.08, -.35, -.7, -1].map((u, j) => new Vector3(u * w, t, [0, .55, .8, .62, .95, .62, .8, .55, 0][j] * Math.sin(Math.PI * Math.min(1, t * .9 + .12)) + (j % 8 ? .25 * t * t : 0))) }), zone, { crease: 50 }) }, M)
}

/** Stem along a curve with leaves on both sides that ends in a scroll. */
export function vine(m, f, pts, { d = 0, depth = .06, size = .16, pitch = size * .42, width = size * .3, zone = 'stone', scroll = 1, sides = [1, -1], spread = .85, fine = 6 } = {}) {
  measures({ d, depth, width, spread })
  measures({ size, pitch }, .0001, 100000)
  counts({ fine }, 1, 256)
  const c = through(pts, fine), L = [0]; for (let i = 1; i < c.length; i++) L.push(L[i - 1] + Math.hypot(c[i][0] - c[i - 1][0], c[i][1] - c[i - 1][1]))
  if (L.at(-1) / pitch > 4096) throw new RangeError('Choose pitch for at most 4096 vine leaves.')
  const total = L.at(-1), n = Math.max(2, Math.round(total / pitch)), end = c.at(-1), pre = c.at(-3), A = Math.atan2(end[1] - pre[1], end[0] - pre[0])
  m.strip(f, c, [[-width / 2, d], [-width * .4, d + depth * .8], [0, d + depth], [width * .4, d + depth * .8], [width / 2, d]], zone, { crease: 60, scale: t => 1 - .45 * t })
  for (let i = 0; i < n; i++) { const t = (i + .5) / n * total, j = Math.max(1, L.findIndex(l => l >= t)), u = (t - L[j - 1]) / (L[j] - L[j - 1]), [p, q] = [c[j - 1], c[j]], a = Math.atan2(q[1] - p[1], q[0] - p[0]), k = sides[i % sides.length]; leaf(m, f, mix(p[0], q[0], u), mix(p[1], q[1], u), a + k * spread, size * (1.05 - .4 * i / n), { d: d + depth * .2, depth: depth * .9, zone, lift: .12, wide: .66 }) }
  if (scroll) { const r = size * .42, side = scroll > 0 ? 1 : -1; volute(m, f, { cx: end[0] - side * Math.sin(A) * r, cy: end[1] + side * Math.cos(A) * r, r, dir: side, start: A - side * Math.PI / 2, d, depth: depth * .9, zone }) }
}

/** Scroll of a stem with leaves on its outer side and a rosette in the middle. `a` is the angle where it starts, `dir` 1 turns to the left. */
export function curl(m, f, cx, cy, r, a = 0, dir = 1, { d = 0, depth = .07, turns = 1.3, size = r * .5, zone = 'stone' } = {}) {
  measures({ r, a, dir, d, depth, turns })
  measures({ size }, .0001, 100000)
  const pts = Array.from({ length: 14 }, (_, i) => { const t = i / 13, q = r * (1 - .72 * t ** .9), e = a + dir * 2 * Math.PI * turns * t; return [cx + q * Math.cos(e), cy + q * Math.sin(e)] })
  vine(m, f, pts, { d, depth, size, width: r * .16, pitch: size * .62, zone, scroll: 0, sides: [dir, dir, -dir], spread: .7, fine: 3 }); for (let i = 0; i < 6; i++) leaf(m, f, cx, cy, a + i * Math.PI / 3, r * .3, { d: d + depth * .35, depth: depth * .8, wide: .6, zone, lift: .25 }); sphere(m, f.at(cx, cy, d + depth * .6), r * .09, zone, 8)
}

/** Running foliage between two heights: a waving stem that throws a scroll into every bay. `mirror` makes both halves run away from the middle. */
export function rinceau(m, f, a, b, y0, y1, { d = 0, depth = .07, mirror = true, zone = 'stone' } = {}) {
  measures({ d, depth })
  if (mirror) { const c = (a + b) / 2; rinceau(m, f, c, b, y0, y1, { d, depth, mirror: false, zone }); rinceau(m, f, c, a, y0, y1, { d, depth, mirror: false, zone }); return }
  const L = Math.abs(b - a), k = Math.sign(b - a), h = y1 - y0, n = Math.max(1, Math.round(L / h / .95)), w = L / n, y = (y0 + y1) / 2, r = Math.min(w * .42, h * .4), P = (u, v) => [a + k * u, y + v]
  for (let i = 0; i < n; i++) {
    const up = i % 2 ? -1 : 1, c = (i + .5) * w, s = Array.from({ length: 7 }, (_, j) => { const t = j / 6; return P(c - w / 2 + w * t, -up * h * .43 * Math.sin(Math.PI * t) ** .8) })
    vine(m, f, s, { d, depth, size: r * .45, width: r * .16, zone, scroll: 0 }); curl(m, f, ...P(c, up * h * .06), r * .84, k > 0 ? -up * 2.2 : Math.PI + up * 2.2, up * k, { d, depth, zone, size: r * .42 })
  }
}

/** Foliage in both corners above an arch: the largest scroll that fits, a tendril to the crown and one down the side. */
export function spandrelLeaves(m, f, s, y, R, a, b, top, { d = 0, depth = .08, low = y, zone = 'stone' } = {}) {
  measures({ d, depth, low })
  for (const k of [-1, 1]) {
    const w = (k > 0 ? b - s : s - a) - .05, T = top - y - .05; let r = .05; while (r < w && Math.hypot(w - r, T - r) > R + r + .05) r += .01
    if (r < .09) continue; const X = x => s + k * x, cx = w - r, cy = T - r, z = Math.min(r * .5, .24); curl(m, f, X(cx), y + cy, r * .8, k > 0 ? 2.4 : Math.PI - 2.4, -k, { d, depth, zone })
    const run = (e0, e1, off) => Array.from({ length: 6 }, (_, i) => { const e = e0 + (e1 - e0) * i / 5; return [Math.min(w - .04, (R + off(i / 5)) * Math.cos(e)), Math.min(T - .03, (R + off(i / 5)) * Math.sin(e))] }), e = Math.atan2(cy, cx), g = r * .55
    for (const [t, side] of [[Math.min(1.32, e + .75), 1], [Math.max(.08, e - .75), -1]]) { const p = run(e + (t - e) * .22, t, u => g * (1 - .8 * u) + .05).map(([x, q]) => [X(x), y + q]); if (p.at(-1)[1] >= low) vine(m, f, p, { d, depth: depth * .85, size: z, scroll: 0, zone }) }
  }
}

/** Wreath of leaves in two rows with four ties. */
export function wreath(m, f, cx, cy, r, { d = 0, depth = .1, zone = 'stone' } = {}) {
  measures({ r, d, depth })
  ring(m, f, cx, cy, r * .9, { width: r * .16, depth: depth * .5, d, zone, sides: 32 })
  const n = 26; for (let i = 0; i < n; i++) for (const k of [-1, 1]) { const a = 2 * Math.PI * (i + .25 * k) / n; leaf(m, f, cx + r * .82 * Math.cos(a), cy + r * .82 * Math.sin(a), a + Math.PI / 2 - k * .55, r * .34, { d: d + depth * .3, depth: depth * .7, wide: .5, zone, lift: .1 }) }
  for (let i = 0; i < 4; i++) { const a = Math.PI * (.25 + i / 2); m.slab(f, [[-.05, -.14], [.05, -.14], [.05, .14], [-.05, .14]].map(([u, v]) => [cx + r * ((.83 + v) * Math.cos(a) - u * Math.sin(a)), cy + r * ((.83 + v) * Math.sin(a) + u * Math.cos(a))]).reverse(), d, d + depth * 1.1, zone) }
}

/** Shell of raised loops round a palmette, like the half-rounds on gables of the German Renaissance revival. */
export function lobedShell(m, f, s, y, r, { lobes = 9, depth = .12, d = 0, ry = 1, zone = 'stone' } = {}) {
  counts({ lobes }, 1, 256)
  measures({ r, depth, d, ry })
  const at = (a, q) => [s + q * r * Math.cos(a), y + q * r * ry * Math.sin(a)], edge = Array.from({ length: lobes * 6 + 1 }, (_, i) => at(Math.PI * i / lobes / 6, .93 + .07 * Math.abs(Math.sin(Math.PI * i / 6))))
  m.slab(f, edge, d, d + depth * .2, zone)
  for (let i = 0; i < lobes; i++) {
    const a = Math.PI * (i + .5) / lobes, [x, z] = at(a, .3), [u, v] = at(a, .97), l = Math.hypot(u - x, v - z), w = 2 * Math.tan(Math.PI / lobes / 2) * r * mix(1, ry, .4)
    m.repeat('lobe' + zone, q => {
      const g = new Frame([0, 0], [1, 0]), loop = Array.from({ length: 25 }, (_, j) => { const t = 2 * Math.PI * j / 24, h = .5 - .5 * Math.cos(t); return [Math.sign(Math.sin(t)) * -.44 * Math.sin(Math.PI * h ** 1.35) ** .8, h * .94 + .03] })
      q.strip(g, loop, [[-.07, .2], [-.07, .72], [-.03, 1], [.03, 1], [.07, .72], [.07, .2]], zone, { crease: 60 })
      q.loft([[.13, .25], [.09, .55], [.04, .72], [0, .78]].map(([w, z]) => Array.from({ length: 13 }, (_, j) => { const t = -2 * Math.PI * j / 12; return new Vector3(w * Math.cos(t), .52 + w * 2.6 * Math.sin(t), z) })), zone, { wrap: true, crease: 60 })
    }, f.matrix(x, z, d).multiply(new Matrix4().makeRotationZ(Math.atan2(v - z, u - x) - Math.PI / 2)).multiply(new Matrix4().makeScale(w, l, depth)))
  }
  for (const [a, l] of [[.12, .3], [.32, .34], [.5, .38], [.68, .34], [.88, .3]]) leaf(m, f, s, y + .02 * r, Math.PI * a, l * r, { d: d + depth * .35, depth: depth * .8, wide: .42, zone, lift: .15 })
  sphere(m, f.at(s, y + r * .06, d + depth * .7), r * .075, zone, 12)
}

/** Heraldic achievement as an ornament with a blank field: curved shield, closed helmet, wreath, a pair of wings, leaves on both sides, ribbon. */
export function achievement(m, f, cx, cy, w, h, { d = 0, depth = .16, ribbon = true, wings = true, zone = 'stone' } = {}) {
  measures({ w, h, d, depth })
  const half = [[0, .5], [.2, .43], [.4, .5], [.52, .42], [.43, .28], [.47, 0], [.4, -.26], [.2, -.44], [0, -.52]], sw = w * .5, sh = h * .4, sy = cy - h * .17
  const line = through([...half, ...half.slice(1, -1).reverse().map(([x, y]) => [-x, y])], 5, true), ring = (k, q) => [...line, line[0]].map(([x, y]) => f.at(cx + x * sw * k, sy + y * sh * k, d + q)), edge = line.map(([x, y]) => [cx + x * sw, sy + y * sh])
  m.loft([ring(1, 0), ring(1, depth * .55), ring(.93, depth * .75), ring(.89, depth * .6)], zone, { wrap: true, crease: 35 }); m.slab(f, line.map(([x, y]) => [cx + x * sw * .9, sy + y * sh * .9]).reverse(), d, d + depth * .6, zone)
  // Helmet with bars, collar and wreath
  const hr = Math.min(w * .13, h * .085), hy = sy + sh * .5 + hr * .9, H = f.at(cx, hy, d + depth * .7)
  m.lathe([H.x, H.y, H.z], [[hr * 1.15, -hr * 1.2], [hr * .8, -hr * .8], [hr * .98, -hr * .3], [hr, hr * .15], [hr * .8, hr * .68], [hr * .4, hr * .98], [0, hr * 1.05]], zone, { sides: 18 })
  for (const k of [-.55, -.28, 0, .28, .55]) m.strip(f, [[cx + k * hr, hy - hr * .5], [cx + k * hr * 1.1, hy], [cx + k * hr * .8, hy + hr * .5]], [[-.1, .55], [-.1, 1.12], [.1, 1.12], [.1, .55]].map(([a, b]) => [a * hr, d + depth * .7 + hr * b * Math.cos(k * 1.1)]), zone)
  const wy = hy + hr * 1.08; for (let i = -3; i <= 3; i++) sphere(m, f.at(cx + i * hr * .28, wy, d + depth * .8 + hr * .25 * Math.cos(i * .5)), hr * .22, zone, 8)
  // Crest: two spread wings of three rows of feathers
  const room = cy + h * .5 - wy
  if (wings) for (const k of [-1, 1]) {
    // The arm of the wing rises in a bow; flight feathers spread from its tip to its root, short ones cover their roots
    const W = w * .46, arm = through([[.03, .02], [.2, .27], [.46, .5], [.66, .62]].map(([x, y]) => [x * W, y * room]), 6), n = arm.length
    for (const [m0, l, q, wide] of [[11, .62, 0, .3], [11, .4, .4, .4], [10, .22, .75, .6]]) for (let i = 0; i < m0; i++) { const t = i / (m0 - 1), p = arm[Math.round(t * (n - 1))], a = mix(-.5, 1.35, t ** .8), len = l * Math.min(room, W) * mix(.8, 1.05, t); leaf(m, f, cx + k * p[0], wy + p[1], k > 0 ? a : Math.PI - a, len, { d: d + depth * (.1 + .3 * q), depth: depth * .35, wide, zone, lift: .08 }) }
    m.strip(f, arm.map(([x, y]) => [cx + k * x, wy + y]), [[-.05, d], [-.05, d + depth * .6], [0, d + depth * .8], [.05, d + depth * .6], [.05, d]].map(([a, b]) => [a * W * .9, b]), zone, { crease: 60 })
  }
  sphere(m, f.at(cx, wy + hr * .55, d + depth * .8), hr * .48, zone, 12)
  // Leaves that roll out from the helmet and run down both sides of the shield
  const g = Math.min(w, h) * .19
  for (const k of [-1, 1]) {
    const P = (x, y) => [cx + k * x * w, sy + y * sh]
    vine(m, f, [P(.1, .72), P(.24, .82), P(.36, .72), P(.4, .55)], { d, depth: depth * .55, size: g, scroll: -k, zone })
    vine(m, f, [P(.2, .62), P(.34, .4), P(.38, .15), P(.42, -.02)], { d, depth: depth * .5, size: g, scroll: k, zone })
    vine(m, f, [P(.31, .1), P(.36, -.2), P(.3, -.44), P(.36, -.58)], { d, depth: depth * .5, size: g * .95, scroll: k, zone })
    vine(m, f, [P(.2, -.48), P(.16, -.62), P(.24, -.72)], { d, depth: depth * .4, size: g * .7, scroll: k, zone })
  }
  if (ribbon) { const rh = h * .075, n = 40; m.loft(Array.from({ length: n + 1 }, (_, i) => { const t = i / n * 2 - 1, x = cx + t * w * .43, y = cy - h * .455 + h * .035 * Math.cos(t * 6), q = d + depth * (.42 + .3 * Math.cos(t * 9)); return [f.at(x, y - rh / 2, q - depth * .2), f.at(x, y - rh / 2, q), f.at(x, y + rh / 2, q), f.at(x, y + rh / 2, q - depth * .2)] }), zone, { crease: 30, caps: true }) }
}

/** Pierced field of overlapping scales with small rosettes, for balustrades. */
export function scales(m, f, a, b, y0, y1, { d = 0, thickness = .13, cols = 2, rows = 2, zone = 'stone' } = {}) {
  counts({ cols, rows }, 1, 256)
  measures({ d, thickness })
  const w = (b - a) / cols, h = (y1 - y0) / rows, t = thickness / 2, band = [[-.026, d - t], [-.026, d + t * .7], [0, d + t], [.026, d + t * .7], [.026, d - t]]
  for (let j = 0; j < rows; j++) for (let i = 0; i < cols + (j % 2); i++) {
    const c = a + (i + (j % 2 ? 0 : .5)) * w, y = y0 + j * h, bow = q => Array.from({ length: 15 }, (_, k) => { const u = Math.PI * k / 14; return [c + w / 2 * q * Math.cos(u), y + h * q * Math.sin(u)] }).filter(([x]) => x > a - 1e-6 && x < b + 1e-6)
    for (const q of [1, .5]) { const l = bow(q); if (l.length > 2) m.strip(f, l, band, zone, { crease: 60 }) }
    for (const u of [.25, .5, .75]) { const p = q => [c + w / 2 * q * Math.cos(Math.PI * u), y + h * q * Math.sin(Math.PI * u)], [e, g] = [p(.5), p(1)]; if (g[0] > a && g[0] < b && e[0] > a && e[0] < b) m.strip(f, [e, g], band, zone, { crease: 60 }) }
  }
  for (let i = 0; i < cols; i++) sphere(m, f.at(a + (i + .5) * w, y0 + h, d + t * .8), .035, zone, 8)
}

/**
 * Strapwork panel: a flat plate with a round or oval opening, a moulded ring held by four clasps, a sunk notch in every corner,
 * scrolls below and a shell between scrolls on top. (cx, cy) is the middle of the plate, `opening` the share of the smaller side the opening takes.
 * `field` closes the opening with a flat face, null leaves it free for a wall, a relief or a portrait.
 */
export function strapFrame(mesh, frame, cx, cy, w, h, { opening = .76, depth = .28, d = 0, zone = 'stone', sunk = 'room', field = null, crest = true, foot = true, oval = false } = {}) {
  measures({ w, h, depth, d })
  if (!(w > 0 && h > 0 && opening > 0 && opening < .95)) throw new RangeError('strapFrame needs a width, a height and an opening between 0 and .95')
  const a = w / 2, b = h / 2, m = Math.min(a, b), r = (oval ? a : m) * opening, ry = oval ? b * opening / r : 1, k = m / .9, t = q => d + depth * q
  const line = (c, n) => Array.from({ length: n + 1 }, (_, i) => { const e = 2 * Math.PI * i / n; return [cx + (r + c) * Math.cos(e), cy + (r * ry + c) * Math.sin(e)] })
  const plate = [[cx - a, cy - b], [cx + a, cy - b], [cx + a, cy + b], [cx - a, cy + b]], rim = .09 * k
  mesh.face(frame, plate, zone, { holes: [line(0, 48).slice(0, -1)], d: t(.36) })
  mesh.loft([...plate, plate[0]].map(([s, y]) => [frame.at(s, y, t(.36)), frame.at(s, y, d)]), zone, { crease: 20 })
  if (field) mesh.face(frame, line(.03 * k, 48).slice(0, -1), field, { d: t(.05) })
  const edge = rim / 2, bead = [[cx - a + edge, cy - b + edge], [cx + a - edge, cy - b + edge], [cx + a - edge, cy + b - edge], [cx - a + edge, cy + b - edge]]
  mesh.strip(frame, [...bead, bead[0]], [[-edge, t(.3)], [-edge, t(.5)], [edge * .5, t(.5)], [edge, t(.36)]], zone, { crease: 20 })
  mesh.strip(frame, line(0, 56), [[-.13 * k, t(0)], [-.13 * k, t(.6)], [-.09 * k, t(.72)], [-.05 * k, t(.6)], [-.02 * k, t(.82)], [.03 * k, t(.82)], [.05 * k, t(.36)]], zone, { crease: 35 })
  // Notches where the corner leaves room for them
  for (const i of [-1, 1]) for (const j of [-1, 1]) {
    const q = .085 * k, x = cx + i * (a - .2 * k), y = cy + j * (b - .2 * k), l = [[x - q, y - q * .8], [x + q, y - q * .8], [x, y + q]]
    if (Math.hypot((x - cx) / (r + .1 * k), (y - cy) / (r * ry + .1 * k)) < 1.08) continue
    mesh.face(frame, l, sunk, { d: t(.36) + .002 }); mesh.strip(frame, [...l, l[0]], [[-.02 * k, t(.36)], [-.02 * k, t(.47)], [.02 * k, t(.47)], [.02 * k, t(.36)]], zone)
  }
  const clasp = (s, y, u, v, q) => { mesh.box(frame, s - u, s + u, y - v, y + v, t(.3), t(q), zone); sphere(mesh, frame.at(s, y, t(q)), Math.min(u, v) * .7, zone, 10) }
  for (const e of [-1, 1]) { clasp(cx + e * (r + .06 * k), cy, .12 * k, .075 * k, .96); clasp(cx, cy + e * (r * ry + .06 * k), .1 * k, .09 * k, 1) }
  if (foot) {
    for (const e of [-1, 1]) volute(mesh, frame, { cx: cx + e * .16 * k, cy: cy - b - .05 * k, r: .12 * k, dir: e, start: Math.PI / 2, depth: depth * .43, d: t(.14), zone })
    for (const e of [-.6, 0, .6]) leaf(mesh, frame, cx, cy - b - .04 * k, -Math.PI / 2 + e, .22 * k, { d: t(.14), depth: depth * .36, zone })
  }
  if (crest) {
    lobedShell(mesh, frame, cx, cy + b + .02 * k, .23 * k, { d: t(.2), depth: depth * .57, ry: 1.15, lobes: 7, zone })
    for (const e of [-1, 1]) {
      volute(mesh, frame, { cx: cx + e * .27 * k, cy: cy + b + .1 * k, r: .17 * k, dir: -e, start: Math.PI / 2, depth: depth * .5, d: t(.2), zone })
      volute(mesh, frame, { cx: cx + e * .5 * k, cy: cy + b - .1 * k, r: .1 * k, dir: e, start: Math.PI / 2, depth: depth * .29, d: t(.46), zone })
    }
  }
}
