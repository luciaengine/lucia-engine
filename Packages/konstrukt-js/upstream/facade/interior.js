import { counts, measures } from '../limits.js'
import { Matrix4 } from 'three'
import { Frame } from './mesh.js'
import { profiles, ledge } from './ornament.js'

const tau = Math.PI * 2, clamp = (x, a, b) => Math.min(b, Math.max(a, x))

/**
 * Flattened barrel vault with cross vaults ("lunettes") cut into it above the windows. The frame stands on the axis of the
 * room: `s` runs along it, `d` across it. `spring` is the height of the springing line, `rise` the height above it.
 * bays: [{ s, w, rise, slope, sides }] are the lunettes; slope lets them climb towards the middle of the room.
 * Returns the geometry other parts need: point(s, l, off) at arc length l from the crown and off below the surface, normal,
 * reach (arc length from crown to springing), lunette(bay) as the arch line on the wall.
 */
export function vault(mesh, axis, { from, to, span, spring, rise, bays = [], zone = 'stucco', lunetteZone = zone, detail = 'full' } = {}) {
  measures({ from, to, span, spring, rise })
  if (!(to > from && span > 0 && rise > 0)) throw new RangeError('Choose to above from and positive span and rise.')
  const half = span / 2, low = detail === 'low', M = low ? 14 : 36, T = low ? 8 : 24, K = low ? 3 : 8
  const barrel = d => spring + rise * Math.sqrt(Math.max(0, 1 - (d / half) ** 2))
  const edge = (bay, t) => spring + bay.rise * Math.sqrt(Math.max(0, 1 - t * t))
  const ceiling = (bay, t, d) => edge(bay, t) + (bay.slope ?? 0) * (half - Math.abs(d)) * Math.sqrt(Math.max(0, 1 - t * t))
  const groin = (bay, t) => { let a = 0, b = half; for (let i = 0; i < 40; i++) { const d = (a + b) / 2; if (barrel(d) > ceiling(bay, t, d)) a = d; else b = d } return b }
  const at = s => { const o = [half, half]; for (const b of bays) { const t = (s - b.s) / (b.w / 2); if (Math.abs(t) < 1) for (const k of [0, 1]) if (!b.sides || b.sides.includes(k ? 1 : -1)) o[k] = groin(b, t) } return o }
  const stations = new Set([from, to])
  for (const b of bays) for (let i = 0; i <= T; i++) stations.add(+(b.s - b.w / 2 * Math.cos(Math.PI * i / T)).toFixed(6))
  const list = [...stations].filter(s => s >= from && s <= to).sort((a, b) => a - b)
  mesh.loft(list.map(s => { const [l, r] = at(s), a = -Math.asin(l / half), b = Math.asin(r / half); return Array.from({ length: M + 1 }, (_, i) => { const d = half * Math.sin(a + (b - a) * i / M); return axis.at(s, barrel(d), d) }) }), zone, { crease: 40 })
  for (const b of bays) for (const k of b.sides ?? [-1, 1]) {
    mesh.loft(Array.from({ length: T + 1 }, (_, i) => {
      const t = -Math.cos(Math.PI * i / T), g = groin(b, clamp(t, -1, 1)), row = Array.from({ length: K + 1 }, (_, j) => { const d = g + (half - g) * j / K; return axis.at(b.s + t * b.w / 2, ceiling(b, t, d), k * d) })
      return k > 0 ? row : row.reverse()
    }), lunetteZone, { crease: 40 })
  }
  // Arc length table from the crown to the springing
  const N = 400, table = [0]
  for (let i = 1; i <= N; i++) { const a = Math.PI / 2 * (i - 1) / N, b = Math.PI / 2 * i / N; table.push(table[i - 1] + Math.hypot(half * (Math.sin(b) - Math.sin(a)), rise * (Math.cos(b) - Math.cos(a)))) }
  const angle = l => { const a = Math.abs(l); let i = 1; while (i < N && table[i] < a) i++; return Math.sign(l) * Math.PI / 2 * (i - 1 + (a - table[i - 1]) / (table[i] - table[i - 1])) / N }
  const inward = l => { const a = angle(l), x = Math.sin(a) / half, y = Math.cos(a) / rise, n = Math.hypot(x, y); return [-x / n, -y / n] }
  return {
    reach: table[N], barrel,
    point(s, l, off = 0) { const a = angle(l), [d, y] = inward(l); return axis.at(s, spring + rise * Math.cos(a) + y * off, half * Math.sin(a) + d * off) },
    normal(l) { const [d, y] = inward(l), o = axis.at(0, 0, 0); return axis.at(0, y, d).sub(o) },
    /** Wall arch below a lunette as [[s, y], ...] from +s to -s. */
    lunette: (b, n = T) => Array.from({ length: n + 1 }, (_, i) => { const t = Math.cos(Math.PI * i / n); return [b.s + t * b.w / 2, edge(b, t)] })
  }
}

/** Moulding that follows the vault across the room between two arc lengths. Profile [[s, off], ...], off counts downwards. */
export function vaultStrip(mesh, shape, l0, l1, profile, zone, n = Math.max(2, Math.ceil(Math.abs(l1 - l0) / .3))) {
  counts({ n }, 1, 4096)
  mesh.loft(Array.from({ length: n + 1 }, (_, i) => profile.map(([s, off]) => shape.point(s, l0 + (l1 - l0) * i / n, off))), zone, { crease: 25, caps: true })
}

/** Oval field on the vault (painting) with a moulded frame. rs along the room, rl across it. */
export function vaultOval(mesh, shape, s, l, rs, rl, { field = 'fresco', zone = 'stucco', width = .18, depth = .12, sides = 48, rows = 6 } = {}) {
  counts({ sides }, 3, 512)
  counts({ rows }, 1, 256)
  measures({ width, depth })
  const at = (q, a, off) => shape.point(s + q * rs * Math.cos(a), l + q * rl * Math.sin(a), off)
  const map = (q, a) => [q * rs * Math.cos(a), q * rl * Math.sin(a)], normal = a => shape.normal(l + a)
  for (let i = 0; i < sides; i++) for (let j = 0; j < rows; j++) { // even UVs in metres, so that a picture is not drawn towards the centre
    const [a, b] = [tau * i / sides, tau * (i + 1) / sides], [p, q] = [j / rows, (j + 1) / rows], c = [[p, a], [q, a], [q, b], [p, b]], P = c.map(([q, a]) => at(q, a, .025)), U = c.map(([q, a]) => map(q, a)), N = U.map(u => normal(u[1]))
    for (const t of j ? [[0, 1, 2], [0, 2, 3]] : [[0, 1, 2]]) { const flip = P[t[1]].clone().sub(P[t[0]]).cross(P[t[2]].clone().sub(P[t[0]])).dot(N[0]) < 0, o = flip ? [t[0], t[2], t[1]] : t; mesh.tri(field, o.map(x => P[x]), o.map(x => N[x]), o.map(x => U[x])) }
  }
  const k = w => 1 + w / Math.min(rs, rl)
  mesh.loft(Array.from({ length: sides }, (_, i) => [[width, 0], [width, depth * .5], [width * .6, depth], [width * .2, depth * .8], [0, 0]].map(([w, o]) => at(k(w), tau * i / sides, o))), zone, { wrap: true, crease: 50 })
}

/** Transverse arch below the vault with a row of framed coffers, long and square in turn, and beaded edges. */
export function coffered(mesh, shape, s, width, { drop = .16, from = 0, to = shape.reach, long = 1.7, square = .62, gap = .16, zone = 'stucco', frame = 'gilt', bead = frame, rosette = frame } = {}) {
  measures({ width, drop, from, to, gap })
  measures({ long, square }, .001, 100000)
  if (!((long + square + 2 * gap) > 0) || (to - from - gap) / (long + square + 2 * gap) > 4096) throw new RangeError('Choose long, square and gap for 1 to 4096 coffers.')
  const a = s - width / 2, b = s + width / 2
  for (const k of [-1, 1]) {
    vaultStrip(mesh, shape, k * from, k * to, k > 0 ? [[b, 0], [b, drop], [a, drop], [a, 0]] : [[a, 0], [a, drop], [b, drop], [b, 0]], zone)
    const n = Math.max(1, Math.round((to - from - gap) / (long + square + 2 * gap))), f = (to - from - gap) / (n * (long + square + 2 * gap))
    let l = from + gap * f
    for (let i = 0; i < 2 * n; i++) {
      const len = (i % 2 ? long : square) * f, w = width / 2 - .27, t = .07, box = (s0, s1, l0, l1) => vaultStrip(mesh, shape, k * l0, k * l1, k > 0 ? [[s1, drop], [s1, drop + .05], [s0, drop + .05], [s0, drop]] : [[s0, drop], [s0, drop + .05], [s1, drop + .05], [s1, drop]], frame)
      box(s - w, s - w + t, l, l + len); box(s + w - t, s + w, l, l + len); box(s - w, s + w, l, l + t); box(s - w, s + w, l + len - t, l + len)
      if (!(i % 2)) mesh.repeat('rosette-' + rosette, q => q.lathe([0, 0, 0], [[.17, 0], [.19, .04], [.12, .07], [.13, .1], [.05, .12], [0, .15]], rosette, { sides: 10 }), onVault(shape, s, k * (l + len / 2), drop))
      l += len + gap * f
    }
    for (const e of [a + .1, b - .1]) for (let q = from + .07; q < to; q += .15) mesh.repeat('bead-' + bead, m => m.lathe([0, 0, 0], [[.055, 0], [.05, .04], [.028, .062], [0, .07]], bead, { sides: 7 }), onVault(shape, e, k * q, drop))
  }
}
/** Matrix that stands an object, modelled upright, head down on the vault. */
export function onVault(shape, s, l, off = 0) {
  measures({ off })
  const y = shape.normal(l), p = shape.point(s, l, off), x = shape.point(s + 1, l, off).sub(p).normalize()
  return new Matrix4().makeBasis(x, y, x.clone().cross(y)).setPosition(p)
}

/** Framed wall panelling between two heights, `cols` a number or the edges of the fields. */
export function panelling(mesh, frame, s0, s1, y0, y1, { cols = Math.max(1, Math.round((s1 - s0) / .8)), rows = [.28], d = 0, depth = .05, stile = .11, base = .16, cap = .1, zone = 'oak', field = zone } = {}) {
  if (!Array.isArray(cols)) counts({ cols })
  measures({ d, depth, stile, base, cap })
  const xs = Array.isArray(cols) ? cols : Array.from({ length: cols + 1 }, (_, i) => s0 + (s1 - s0) * i / cols), top = y1 - (cap ? .05 : 0), ys = [y0 + base, ...rows.map(r => y0 + (y1 - y0) * r), top]
  mesh.face(frame, [[s0, y0], [s1, y0], [s1, y1], [s0, y1]], field, { d: d + .005 })
  mesh.box(frame, s0, s1, y0, y0 + base, d, d + depth + .025, zone)
  for (const x of xs) mesh.box(frame, Math.max(s0, x - stile / 2), Math.min(s1, x + stile / 2), y0 + base, top, d, d + depth, zone)
  for (let r = 1; r < ys.length; r++) mesh.box(frame, s0, s1, ys[r] - stile, ys[r], d, d + depth - .002, zone)
  for (let r = 1; r < ys.length; r++) for (let i = 1; i < xs.length; i++) {
    const a = xs[i - 1] + stile / 2 + .05, b = xs[i] - stile / 2 - .05, p = (r === 1 ? ys[0] : ys[r - 1]) + .05, q = ys[r] - stile - .05
    if (b - a < .08 || q - p < .08) continue
    const e = Math.min(.05, (b - a) / 4, (q - p) / 4), ring = (u, w) => [[a + u, p + u], [b - u, p + u], [b - u, q - u], [a + u, q - u]].map(([s, y]) => [s, y, w])
    const rows3 = [ring(0, d + .006), ring(e, d + depth * .62)]
    mesh.loft([0, 1, 2, 3].map(j => rows3.map(o => frame.at(...o[j]))), field, { wrap: true, crease: 10 }); mesh.face(frame, rows3[1].map(([s, y]) => [s, y]), field, { d: d + depth * .62 })
  }
  if (cap) ledge(mesh, frame, s0, s1, y1 - .06, profiles.cornice(cap, .1), zone, d)
}

/** Hanging cloth with folds. `head(s)` gives the upper edge, for example below an arch. */
export function curtain(mesh, frame, s0, s1, y0, { head = () => y0 + 2, folds = Math.max(1, Math.round((s1 - s0) / .28)), depth = .09, d = 0, zone = 'drape', gather = 0, rows = 7 } = {}) {
  counts({ folds, rows }, 1, 512)
  measures({ depth, d, gather })
  const n = folds * 6, wave = i => Math.sin(tau * i * folds / n) + .35 * Math.sin(tau * i * folds / n * .37 + 1.3)
  mesh.loft(Array.from({ length: n + 1 }, (_, i) => {
    const s = s0 + (s1 - s0) * i / n, y1 = head(s)
    return Array.from({ length: rows + 1 }, (_, j) => { const t = j / rows, pull = gather * Math.sin(Math.PI * t) * (i / n - .5); return frame.at(s - pull, y0 + (y1 - y0) * t, d + depth * (1.05 + wave(i) * (1 - .55 * t))) })
  }), zone, { crease: 80 })
}
/** Festoon of cloth between two points of a front. */
export function swag(mesh, frame, a, b, { sag = .5, height = .5, depth = .22, d = 0, zone = 'drape', folds = 5, n = 18 } = {}) {
  counts({ folds, n }, 1, 512)
  measures({ sag, height, depth, d })
  const m = folds * 4
  mesh.loft(Array.from({ length: n + 1 }, (_, i) => {
    const t = i / n, x = a[0] + (b[0] - a[0]) * t, y = a[1] + (b[1] - a[1]) * t, belly = 4 * t * (1 - t)
    return Array.from({ length: m + 1 }, (_, j) => { const q = 1 - j / m; return frame.at(x, y - belly * sag * (.25 + .75 * q) - height * q * (.35 + .65 * belly), d + depth * belly * Math.sin(Math.PI * q) + .03 * (1 + Math.sin(tau * q * folds))) })
  }), zone, { crease: 80 })
}

/**
 * Hanging crown with curled arms. p is the lowest point, `rod` the length from the crown to the ceiling.
 * tiers: [{ r, y, arms, lights }], height counted from p. Zones: metal, candle, flame.
 */
export function chandelier(mesh, p, { tiers = [{ r: 1.5, y: .85, arms: 12 }, { r: .95, y: 1.6, arms: 8 }, { r: .5, y: 2.3, arms: 6 }], height = 3.2, rod = 4, zone = 'bronze', candle = 'candle', flame = 'flame', thickness = .035 } = {}) {
  measures({ height, rod, thickness })
  const h = height
  mesh.lathe([p.x, p.y, p.z], [[0, 0], [.05, .03], [.03, .08], [.12, .16], [.24, .3], [.26, .42], [.16, .56], [.07, .66], [.07, h * .32], [.16, h * .36], [.17, h * .42], [.07, h * .48], [.05, h * .62], [.13, h * .67], [.12, h * .72], [.04, h * .78], [.09, h * .9], [.03, h], [.025, h + rod]], zone, { sides: 14 })
  for (const { r, y, arms, lights = 1, turn = 0 } of tiers) {
    const key = 'arm' + [r, y, lights, zone, candle, flame, thickness].join(), f = new Frame([0, 0], [1, 0])
    for (let i = 0; i < arms; i++) mesh.repeat(key, m => {
      const line = [], q = r * .34
      for (let j = 0; j <= 20; j++) { const t = j / 20; line.push([.06 + (r - .06) * t, -Math.sin(Math.PI * t * 1.02) * q * (1 - .25 * t) + t * q * .1]) }
      m.strip(f, line, [[-thickness / 2, -thickness / 2], [-thickness / 2, thickness / 2], [thickness / 2, thickness / 2], [thickness / 2, -thickness / 2], [-thickness / 2, -thickness / 2]], zone, { crease: 40 })
      for (const [cx, cy, a, b, c] of [[r * .42, -q * .42, q * .4, 2.4, -3.6], [r * .8, -q * .3, q * .26, .2, 5.2]]) { // scrolls inside and outside of the arm
        const s = []; for (let j = 0; j <= 16; j++) { const t = j / 16, g = b + (c - b) * t, w = a * (1 - .7 * t); s.push([cx + w * Math.cos(g), cy + w * Math.sin(g)]) }
        const e = thickness * .36; m.strip(f, s, [[-e, -e], [-e, e], [e, e], [e, -e], [-e, -e]], zone, { crease: 40 })
      }
      for (let k = 0; k < lights; k++) {
        const x = r - k * r * .3, lift = k * .02
        m.lathe([x, lift, 0], [[0, -.03], [.03, -.02], [.09, .02], [.1, .04], [.03, .035], [.03, .07]], zone, { sides: 9 })
        m.lathe([x, lift, 0], [[.018, .06], [.018, .24], [0, .245]], candle, { sides: 7 }); m.lathe([x, lift, 0], [[0, .24], [.02, .27], [.016, .31], [0, .36]], flame, { sides: 6 })
      }
    }, new Matrix4().makeRotationY(turn + tau * i / arms).setPosition(p.x, p.y + y, p.z))
  }
}

/** Turned standing or hanging lamp shade over a work place, with its cord. */
export function shadeLamp(mesh, p, { radius = .2, cord = 2, zone = 'enamel', flame = 'flame' } = {}) {
  measures({ radius, cord })
  mesh.lathe([p.x, p.y, p.z], [[radius, 0], [radius * .98, .015], [.05, radius * .72], [.035, radius * .72 + .08], [0, radius * .72 + .09]], zone, { sides: 18 })
  mesh.lathe([p.x, p.y, p.z], [[.05, radius * .7], [radius * .97, .012]], zone, { sides: 18 }) // inside of the shade
  mesh.lathe([p.x, p.y, p.z], [[0, .02], [.035, .04], [.04, .08], [.015, .13]], flame, { sides: 8 }); mesh.lathe([p.x, p.y, p.z], [[.006, radius * .72 + .08], [.006, cord]], zone, { sides: 4 })
}
