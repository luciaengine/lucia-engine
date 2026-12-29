import { counts, measures } from '../limits.js'
// Parts of large churches: rose windows and flying buttresses. Same frames as parts.js.
import { arc, foil } from '../facade/arches.js'
import { openingOutline } from '../facade/ornament.js'
import { prism } from './parts.js'

const tau = Math.PI * 2
const spot = (p, a, b) => { const dx = b[0] - a[0], dy = b[1] - a[1], t = Math.min(1, Math.max(0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / (dx * dx + dy * dy || 1))); return Math.hypot(p[0] - a[0] - dx * t, p[1] - a[1] - dy * t) }
const inside = (p, o) => o.reduce((odd, a, i) => { const b = o[(i + 1) % o.length]; return (a[1] > p[1]) !== (b[1] > p[1]) && p[0] < (b[0] - a[0]) * (p[1] - a[1]) / (b[1] - a[1]) + a[0] ? !odd : odd }, false)

/** Light of a rose, symmetrical about the ray `angle`: `half(q)` is its half width at the distance q from the middle. */
function rayLight(cx, cy, angle, from, to, half, n) {
  const left = [], right = []
  for (let i = 0; i <= n; i++) {
    const q = from + (to - from) * i / n, w = half(q)
    if (!(w > 1e-3)) continue
    const t = Math.asin(Math.min(1, w / q))
    left.push([cx + q * Math.cos(angle + t), cy + q * Math.sin(angle + t)]); right.push([cx + q * Math.cos(angle - t), cy + q * Math.sin(angle - t)])
  }
  return left.length > 2 ? [...right, ...left.reverse()] : null
}

/**
 * Flamboyant rose. Bars leave the hub straight, fork and swing together again, so that `petals` lights round the hub,
 * as many flames between them and small eyes at the rim remain. `o` is an opening of any head that holds the rose at its
 * foot, or { s, y, r } for a round window with its middle at y; free corners of an opening are filled with foils.
 * Returns the circle as { s, y, r } and the outlines of all lights.
 */
export function roseWindow(mesh, f, o, { petals = 12, hub = .17, bar, depth = .3, d = -.3, zone = 'stone', glass = 'glass', inside: back = null, cusps = .34, ring = true, detail = 40 } = {}) {
  counts({ petals }, 1, 256)
  counts({ detail }, 1, 512)
  measures({ hub, depth, d, cusps })
  if (!(petals >= 5)) throw new RangeError('A rose has five petals or more.')
  const round = o.r !== undefined, outline = round ? arc(o.s, o.y, o.r, 0, tau, petals * 6).slice(0, -1) : openingOutline({ n: 24, ...o })
  const edge = p => outline.reduce((best, a, i) => Math.min(best, spot(p, a, outline[(i + 1) % outline.length])), Infinity)
  let R = round ? o.r : 0, cy = o.y
  // largest circle on the axis, as low as possible
  if (!round) for (let k = 1; k < 200; k++) { const y = o.y + o.h * k / 200, r = edge([o.s, y]); if (r > R + 1e-4) { R = r; cy = y } }
  bar ??= R * .036
  const rim = R - bar * (round ? 1.1 : .9), a = tau / petals, h = R * hub, lights = []
  const top = Math.PI / 2, fork = R * .4, meet = R * .655, out = rim + R * .02
  // half angle of a flame at the distance q: ogee out of the fork, widest where the petals close, pointed at the rim
  const flame = q => q <= fork || q >= out ? 0 : a / 2 * (q < meet ? (1 - Math.cos(Math.PI * (q - fork) / (meet - fork))) / 2 : (1 + Math.cos(Math.PI * (q - meet) / (out - meet))) / 2)
  const cusp = (q, at, wide) => 1 - cusps * Math.exp(-Math.abs(q - at) / wide)
  const chord = (t, q) => q * Math.sin(Math.max(0, t)) - bar / 2
  lights.push(foil(o.s, cy, h - bar, { count: Math.max(5, Math.round(petals / 2)), lobe: .5, n: 8 }))
  const round2 = (from, w) => q => Math.min(w(q), Math.sqrt(Math.max(0, (q - from) * bar * 6)))
  for (let i = 0; i < petals; i++) {
    const t = top + i * a
    for (const l of [
      rayLight(o.s, cy, t, h + bar * .5, meet, round2(h + bar * .5, q => chord(a / 2 - flame(q), q) * cusp(q, R * .485, R * .045)), detail),
      rayLight(o.s, cy, t + a / 2, fork, out, q => chord(flame(q), q) * cusp(q, R * .765, R * .05), detail),
      rayLight(o.s, cy, t, meet, rim, q => Math.min(chord(a / 2 - flame(q), q), Math.sqrt(Math.max(0, rim - q) * R * .25)), detail)
    ]) if (l) lights.push(l)
  }
  const corners = []
  if (!round) {
    const xs = outline.map(p => p[0] - o.s), w = Math.max(...xs), hi = Math.max(...outline.map(p => p[1])), n = 26
    for (let k = 0; k < 6; k++) {
      let best = null
      for (let i = 0; i <= n; i++) for (let j = 1; j < n; j++) {
        const dx = w * i / n, p = [o.s + dx, o.y + (hi - o.y) * j / n]; if (!inside(p, outline)) continue
        let r = Math.min(edge(p), Math.hypot(dx, p[1] - cy) - R, ...corners.map(c => Math.hypot(p[0] - c[0], p[1] - c[1]) - c[2])) - bar * .5
        if (i) r = Math.min(r, dx - bar * .3)
        if (r > (best?.[2] ?? 0)) best = [...p, r, dx]
      }
      if (!best || best[2] < bar * 1.1) break
      for (const x of best[3] ? [o.s + best[3], o.s - best[3]] : [o.s]) { corners.push([x, best[1], best[2]]); lights.push(foil(x, best[1], best[2], { count: best[2] > bar * 3 ? 4 : 3, lobe: .54, n: 8 })) }
    }
  }
  mesh.slab(f, outline, d - depth, d, zone, { holes: lights, back: true })
  // rounded bars: a thin roll along every light, a stronger one round the hub and the rim
  const b = bar * .36, roll = (q, k) => [[-q, d], [-q * .6, d + q * k * .75], [0, d + q * k], [q * .6, d + q * k * .75], [q, d]]
  const grow = (p, e) => p.map((v, i) => { const l = p[(i + p.length - 1) % p.length], r = p[(i + 1) % p.length], x = r[0] - l[0], y = r[1] - l[1], m = Math.hypot(x, y) || 1; return [v[0] + y / m * e, v[1] - x / m * e] })
  for (const l of lights) mesh.strip(f, grow(l, b), roll(b, 1), zone, { closed: true, crease: 60 })
  if (ring) for (const r of [h, rim + bar * .45]) mesh.strip(f, arc(o.s, cy, r, 0, tau, petals * 8).slice(0, -1), roll(bar * .5, 1.5), zone, { closed: true, crease: 60 })
  mesh.face(f, outline, glass, { d: d - depth * .5 })
  if (back) mesh.polygon([...outline].reverse().map(([s, y]) => f.at(s, y, d - depth * .55)), back)
  return { circle: { s: o.s, y: cy, r: R }, lights }
}

/**
 * Flying buttress in the plane of the front `f`: rises from the pier at [s0, y0] to the wall at [s1, y1], both on its upper edge.
 * `drop` is the depth at the pier where the arch springs, `crown` the depth at the wall. `open` pierces the web with foils.
 */
export function flyer(mesh, f, [s0, y0], [s1, y1], { width = .55, drop = 2.2, crown = .7, zone = 'stone', coping = .1, open = false, n = 20 } = {}) {
  counts({ n })
  measures({ width, drop, crown, coping })
  const L = s1 - s0, foot = y0 - drop, w = width / 2, top = s => y0 + (y1 - y0) * (s - s0) / L
  if (!L || !(drop > crown) || !(y1 > y0)) throw new RangeError('A flying buttress rises to the wall and is deeper at the pier than at the wall.')
  // leaves the pier upright and runs out parallel to the upper edge
  const q = s0 + L * .1, bend = [q, top(q) - crown]
  const under = Array.from({ length: n + 1 }, (_, i) => { const t = i / n, u = 1 - t; return [u * u * s0 + 2 * u * t * bend[0] + t * t * s1, u * u * foot + 2 * u * t * bend[1] + t * t * (y1 - crown)] })
  const below = s => { const k = under.findIndex(p => (p[0] - s) * L >= 0), a = under[Math.max(0, k - 1)], b = under[k]; return a[1] + (b[1] - a[1]) * (s - a[0]) / (b[0] - a[0] || 1) }
  const holes = []
  if (open) {
    for (let s = .2; s < .88;) { const x = s0 + L * s, low = below(x), r = .4 * (top(x) - low) - coping; if (r > .1) holes.push(foil(x, (top(x) + low) / 2 + .04, r, { count: 4, lobe: .54, n: 5 })); s += Math.max(.08, 2.3 * Math.max(r, 0) / Math.abs(L)) }
  }
  mesh.slab(f, [[s0, y0], ...under, [s1, y1]], -w, w, zone, { holes, back: true })
  // roll along both edges of the arch and a gabled coping on the slope
  const flat = .06, dir = L > 0 ? 1 : -1
  mesh.strip(f, dir > 0 ? [[s0, y0], [s1, y1]] : [[s1, y1], [s0, y0]], [[-.02, -w - coping], [-.02, w + coping], [flat, w + coping], [flat + width * .45, 0], [flat, -w - coping]], zone, { caps: true, crease: 20 })
}

/** Row of steps in front of a door: `profile` runs down from [out, top] by `count` risers, with returns at both ends. */
export function perron(mesh, f, s0, s1, y, { count = 3, rise = .15, tread = .34, zone = 'stone' } = {}) {
  counts({ count })
  measures({ rise, tread })
  for (let i = 0; i < count; i++) { const e = tread * i; prism(mesh, f, s0 - e, s1 + e, [[-.02, y - rise * (i + 1)], [tread * (i + 1), y - rise * (i + 1)], [tread * (i + 1), y - rise * i], [-.02, y - rise * i]], zone) }
}
