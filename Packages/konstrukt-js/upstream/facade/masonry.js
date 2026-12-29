import { counts, measures } from '../limits.js'
// Walls laid from single dressed stones. A plan lists the stones of a wall as outlines [s, y] on its front, `layStones` builds them.
import { grow } from './mesh.js'

const random = seed => { let a = seed >>> 0; return () => { a = a + 0x6d2b79f5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296 } }
const area = p => p.reduce((sum, a, i) => { const b = p[(i + 1) % p.length]; return sum + a[0] * b[1] - b[0] * a[1] }, 0) / 2
const least = 8e-4 // smaller cuttings are left out, square metres
function clean(p) {
  const q = p.filter((a, i) => { const b = p[(i + p.length - 1) % p.length]; return Math.hypot(a[0] - b[0], a[1] - b[1]) > 1e-4 })
  return q.filter((v, i) => { const a = q[(i + q.length - 1) % q.length], b = q[(i + 1) % q.length]; return Math.abs((v[0] - a[0]) * (b[1] - v[1]) - (v[1] - a[1]) * (b[0] - v[0])) > 1e-7 })
}
/** Part of an outline where nx * s + ny * y <= c. The same list comes back when nothing is cut. */
function clip(p, [nx, ny, c]) {
  const side = p.map(([x, y]) => nx * x + ny * y - c), out = []
  if (side.every(v => v <= 1e-6)) return p
  p.forEach((v, i) => { const k = (i + 1) % p.length, q = p[k]; if (side[i] <= 0) out.push(v); if (side[i] <= 0 !== side[k] <= 0) { const t = side[i] / (side[i] - side[k]); out.push([v[0] + (q[0] - v[0]) * t, v[1] + (q[1] - v[1]) * t]) } })
  return clean(out)
}

/** Head of an opening { s, y, w, h, head, rise }: its springing line, crown and half width at a height, -1 outside. */
function shape({ s, y, w, h, head = 'flat', rise }) {
  if (!['flat', 'round', 'segment'].includes(head)) throw new RangeError('Stones are cut to flat, round and segment heads.')
  if (![s, y, w, h].every(Number.isFinite) || !(w > 0 && h > 0)) throw new RangeError('An opening needs s, y and a positive w and h.')
  const half = w / 2, up = head === 'flat' ? 0 : head === 'round' ? half : rise ?? w * .2, top = y + h, spring = top - up
  if (!(up >= 0 && up <= half + 1e-9 && spring >= y - 1e-9)) throw new RangeError('The head of the opening does not fit its height.')
  const R = up ? (half * half + up * up) / (2 * up) : 0, c = top - R
  return { s, y, half, spring, top, up, at: v => v < y || v > top ? -1 : v <= spring ? half : up ? Math.sqrt(Math.max(0, R * R - (v - c) ** 2)) : -1 }
}
/** Outlines that remain of the rectangle a..b, y0..y1 when the openings are taken out. */
function around(a, b, y0, y1, openings, steps = 7) {
  const hit = openings.filter(o => o.s + o.half > a && o.s - o.half < b && o.top > y0 && o.y < y1), e = 1e-5
  if (!hit.length) return [[[a, y0], [b, y0], [b, y1], [a, y1]]]
  const cuts = new Set([y0, y1]), add = v => { if (v > y0 && v < y1) cuts.add(v) }
  for (const o of hit) {
    for (const v of [o.y - e, o.y + e, o.spring, o.top - e, o.top + e]) add(v)
    if (o.up) for (let i = 1; i < steps * 2; i++) add(o.spring + o.up * Math.sin(i / steps / 4 * Math.PI))
  }
  const Y = [...cuts].sort((p, q) => p - q)
  let parts = [{ l: Y.map(() => a), r: Y.map(() => b) }]
  for (const o of hit) parts = parts.flatMap(p => {
    if (o.s - o.half >= Math.max(...p.r) || o.s + o.half <= Math.min(...p.l)) return [p]
    const h = Y.map(y => Math.max(0, o.at(y)))
    return [{ l: p.l, r: p.r.map((v, i) => Math.max(p.l[i], Math.min(v, o.s - h[i]))) }, { r: p.r, l: p.l.map((v, i) => Math.min(p.r[i], Math.max(v, o.s + h[i]))) }]
  })
  return parts.map(({ l, r }) => clean([...Y.map((y, i) => [r[i], y]), ...Y.map((y, i) => [l[i], y]).reverse()])).filter(p => p.length > 2 && Math.abs(area(p)) > least)
}

const positive = (o, names) => { for (const n of names) if (!(o[n] > 0)) throw new RangeError(`${n} must be positive.`) }
const ascending = levels => { if (!Array.isArray(levels) || levels.length < 2 || levels.some((v, i) => !Number.isFinite(v) || i && !(v > levels[i - 1]))) throw new RangeError('Levels rise from the lowest bed joint to the top.') }

/**
 * Stones of a coursed wall between s0 and s1. `levels` are the bed joints from bottom to top; walls that share them meet at the corners.
 * Every other course is shifted by `bond`, a share of the mean `length`; `vary` moves the upright joints. `planes` cut the wall along slopes.
 */
export function planCourses({ s0, s1, levels, length = .7, bond = .5, vary = .18, joint = .004, openings = [], planes = [], seed = 1 } = {}) {
  measures({ s0, s1, bond, vary, joint })
  if (typeof length !== 'number' || !(length > 0)) throw new RangeError('Choose length above zero.')
  if ((s1 - s0) / length > 10000) throw new RangeError('Choose length for at most 10000 blocks per course.')
  ascending(levels); positive({ width: s1 - s0, length }, ['width', 'length'])
  if (!(joint >= 0)) throw new RangeError('The joint cannot be negative.')
  const W = s1 - s0, j = joint / 2, open = openings.map(shape), stones = []
  for (let course = 0; course + 1 < levels.length; course++) {
    const r = random(seed * 7919 + course * 101), y0 = levels[course], y1 = levels[course + 1], n = Math.max(1, Math.round(W / length)), L = W / n, cuts = [s0]
    for (let i = 0, off = course % 2 ? bond : 1; i < n + 1 && n > 1; i++) { const s = s0 + (i + off) * L + (r() - .5) * vary * L; if (s > s0 + L * .3 && s < s1 - L * .3) cuts.push(s) }
    cuts.push(s1)
    for (let i = 0; i + 1 < cuts.length; i++) {
      const a = cuts[i] + (i ? j : 0), b = cuts[i + 1] - (i + 2 < cuts.length ? j : 0), tone = r(), warm = r(), wild = r(), high = y1 - y0 - joint
      for (const cut of around(a, b, y0 + j, y1 - j, open)) {
        const outline = planes.reduce((p, q) => p.length > 2 ? clip(p, q) : p, cut); if (outline.length < 3 || Math.abs(area(outline)) < least) continue
        const whole = outline === cut && cut.length === 4, size = Math.min(high, b - a), x = outline.map(p => p[0])
        // a cut stone takes a margin that fits its narrow part
        stones.push({ outline, course, joint, tone, warm, wild, size: whole ? size : Math.min(size, Math.abs(area(outline)) / (b - a), Math.max(...x) - Math.min(...x)) * .55 })
      }
    }
  }
  return stones
}

/**
 * Wedge stones round an arch with its centre at (s, y), between the radii r0 and r1. Angles are in radians, from the left springing to the right one.
 * `top` ends the stones level at that height where the sine of their angle passes `steep`; `limit` ends them upright at that distance from the axis.
 */
export function planVoussoirs({ s = 0, y = 0, r0, r1, from = Math.PI, to = 0, count = 9, joint = .004, top, steep = 0, limit = Infinity, seed = 3 } = {}) {
  counts({ count }, 1, 10000)
  measures({ s, y, r0, r1, joint, steep })
  measures({ from, to }, -100, 100)
  positive({ r0, ring: r1 - r0, count, arch: Math.abs(to - from) }, ['r0', 'ring', 'count', 'arch'])
  if (!Number.isInteger(count)) throw new RangeError('count must be a whole number.')
  const r = random(seed), turn = Math.sign(to - from), gap = joint / 2 / r0, stones = [], fine = Math.max(2, Math.ceil(Math.abs(to - from) / count / .09))
  const at = (q, t) => [s + q * Math.cos(t), y + q * Math.sin(t)], level = top !== undefined || limit < Infinity
  const reach = t => { const up = Math.sin(t), high = top !== undefined && up > steep ? (top - y) / Math.max(1e-6, up) : Infinity; return Math.min(high < Infinity || limit < Infinity ? Math.min(high, r1 * 1.6) : r1, limit / Math.max(1e-6, Math.abs(Math.cos(t)))) }
  for (let i = 0; i < count; i++) {
    const a = from + (to - from) * i / count + turn * gap, b = from + (to - from) * (i + 1) / count - turn * gap, row = f => Array.from({ length: fine + 1 }, (_, k) => f(k / fine))
    const outline = clean([...row(t => at(r0, a + (b - a) * t)), ...(level ? [at(reach(b), b), at(reach(a), a)] : row(t => at(r1, b + (a - b) * t)))])
    stones.push({ outline, course: i, joint, tone: r(), warm: r(), wild: r(), size: Math.min(r1 - r0, r0 * Math.abs(b - a)) })
  }
  return stones
}

const dress = {
  plain: (o, { edge = .006 }) => [[edge, 0], [edge * .35, edge * .3], [0, edge]],
  // flat cushion behind a broad bevel
  cushion: (o, { bevel = .022, rise = .028 }) => [[bevel * 1.7, 0], [bevel * 1.25, rise * .12], [bevel * .6, rise * .72], [bevel * .45, rise - .001], [.004, rise], [0, rise + .004]],
  // quarry-faced: a drafted margin round a swelling boss
  boss: ({ size, wild }, { rise = .02, wide = Math.min(size * .42, .075) }) => { const r = rise * (1 + wild); return [[wide * 1.15, 0], [wide * .75, r * .1], [wide * .35, r * .45], [.006, r + .013], [0, r + .02]] }
}
/** Section of a dressed stone as [inset, depth below its highest point], from the face to the side: `plain`, `cushion` or `boss`. */
export function dressing(kind, stone = {}, options = {}) {
  if (options.edge !== undefined) measures({ edge: options.edge })
  if (!Object.hasOwn(dress, kind)) throw new RangeError('Choose plain, cushion or boss stones.')
  return dress[kind]({ size: .3, wild: .5, ...stone }, options)
}

/**
 * The outline moved inwards by q, one point for every point of the outline. Edges that are used up shrink to a point,
 * so that a wide margin does not fold over beside a fine curve. Null when nothing is left.
 */
export function inset(outline, q) {
  const p = area(outline) < 0 ? [...outline].reverse() : outline, n = p.length
  if (q <= 0) return grow(p, -q)
  const line = p.map((a, i) => { const b = p[(i + 1) % n], l = Math.hypot(b[0] - a[0], b[1] - a[1]), d = [(b[0] - a[0]) / l, (b[1] - a[1]) / l]; return { d, o: [a[0] - d[1] * q, a[1] + d[0] * q], a, b } })
  const live = line.map((_, i) => i)
  const meet = (e, f) => {
    const c = e.d[0] * f.d[1] - e.d[1] * f.d[0]
    if (Math.abs(c) < .02) return [(e.b[0] + f.a[0]) / 2 - (e.d[1] + f.d[1]) / 2 * q, (e.b[1] + f.a[1]) / 2 + (e.d[0] + f.d[0]) / 2 * q]
    const t = ((f.o[0] - e.o[0]) * f.d[1] - (f.o[1] - e.o[1]) * f.d[0]) / c
    return [e.o[0] + e.d[0] * t, e.o[1] + e.d[1] * t]
  }
  for (;;) {
    if (live.length < 3) return null
    const at = live.map((e, i) => meet(line[live[(i + live.length - 1) % live.length]], line[e]))
    let worst = -1, low = -1e-9
    live.forEach((e, i) => { const a = at[i], b = at[(i + 1) % at.length], { d, a: s, b: t } = line[e], left = ((b[0] - a[0]) * d[0] + (b[1] - a[1]) * d[1]) / Math.hypot(t[0] - s[0], t[1] - s[1]); if (left < low) { low = left; worst = i } })
    if (worst >= 0) { live.splice(worst, 1); continue }
    if (!(area(at) > 0)) return null
    // a point of the outline goes to where the next remaining edge begins
    let k = 0; return p.map((_, i) => { while (k < live.length && live[k] < i) k++; return at[k % live.length] })
  }
}

function hull(points) {
  const s = [...points].sort((a, b) => a[0] - b[0] || a[1] - b[1]), side = list => { const h = []; for (const p of list) { while (h.length > 1 && (h.at(-1)[0] - h.at(-2)[0]) * (p[1] - h.at(-2)[1]) - (h.at(-1)[1] - h.at(-2)[1]) * (p[0] - h.at(-2)[0]) <= 1e-9) h.pop(); h.push(p) } return h.slice(0, -1) }
  return clean([...side(s), ...side([...s].reverse())])
}
/** Faces of a hipped stone inside a flat margin: one plane rises from every edge until they meet in ridges. Points are [s, y, height], `blunt` 0..1 cuts the top off. */
export function planHip(outline, { rise = .14, margin = .022, blunt = 0 } = {}) {
  measures({ rise, margin, blunt })
  positive({ rise }, ['rise']); if (!(margin >= 0 && blunt >= 0 && blunt < 1)) throw new RangeError('margin and blunt cannot be negative, blunt stays below one.')
  const base = hull(outline), edges = base.map((a, i) => { const b = base[(i + 1) % base.length], l = Math.hypot(b[0] - a[0], b[1] - a[1]), n = [-(b[1] - a[1]) / l, (b[0] - a[0]) / l]; return [...n, n[0] * a[0] + n[1] * a[1]] })
  const inside = k => edges.reduce((p, [nx, ny, c]) => p.length > 2 ? clip(p, [-nx, -ny, -c - k]) : p, base)
  let lo = 0, hi = Math.max(...base.map(p => Math.hypot(p[0] - base[0][0], p[1] - base[0][1])))
  for (let i = 0; i < 40; i++) { const k = (lo + hi) / 2, p = inside(k); if (p.length > 2 && Math.abs(area(p)) > 1e-9) lo = k; else hi = k }
  margin = Math.min(margin, lo * .4); for (const e of edges) e[2] += margin; lo -= margin // a small stone takes a narrow margin
  const reach = Math.max(1e-4, lo * (1 - blunt)), high = ([x, y]) => rise * Math.min(1, Math.max(0, Math.min(...edges.map(([nx, ny, c]) => nx * x + ny * y - c))) / reach), foot = inside(0)
  // every face holds the points that are nearer to its edge than to any other
  const faces = edges.map((e, i) => { let p = foot; for (let k = 0; k < edges.length && p.length > 2; k++) if (k !== i) p = clip(p, [e[0] - edges[k][0], e[1] - edges[k][1], e[2] - edges[k][2]]); return blunt && p.length > 2 ? clip(p, [e[0], e[1], e[2] + reach]) : p })
  if (blunt) faces.push(inside(reach))
  return { base, foot, faces: faces.filter(p => p.length > 2 && Math.abs(area(p)) > 1e-9).map(p => p.map(q => [...q, high(q)])) }
}

/**
 * Builds the stones of a plan on a front, from depth `d0` to the highest point `d1`. `dress` is plain, cushion, boss or diamond.
 * `tone` is how much single stones differ in lightness, `warm` in hue: that needs a material with `vertexColors`.
 * `ground` closes the joints that deep below the edges. Other options go to the dressing.
 */
export function layStones(mesh, frame, stones, { d0 = -.12, d1 = 0, dress: kind = 'plain', zone = 'stone', tone = .3, warm = .15, uneven = .003, ground = .014, ...options } = {}) {
  if (kind !== 'diamond') dressing(kind)
  if (!(d1 > d0 && tone >= 0 && tone < 2 && warm >= 0 && warm < 1)) throw new RangeError('Stones need d1 above d0 and a tone and warmth from zero.')
  for (const stone of stones) {
    const { outline, joint, size, wild } = stone, j = joint / 2, high = d1 + (wild - .5) * uneven, light = 1 - tone / 2 + tone * stone.tone, w = (stone.warm - .5) * warm
    const bed = z => j ? [[0, z + ground], [-j, z + ground]] : []
    mesh.paint([light * (1 + w), light, light * (1 - w * 1.5)], [stone.tone * 7.3, stone.warm * 5.1], () => {
      if (kind === 'diamond') {
        const rise = options.rise ?? .14, { base, foot, faces } = planHip(outline, { ...options, rise }), level = high - rise, deep = Math.max(d0, level - .004 - ground)
        for (const face of faces) mesh.polygon(face.map(([s, y, h]) => frame.at(s, y, level + h)), zone)
        const rings = [[base, level], [base, level - .004], [base, deep], [grow(base, j), deep], [grow(base, j), d0]]
        if (area(foot) < area(base) - 1e-9) mesh.face(frame, base, zone, { d: level, holes: [foot] })
        mesh.loft(base.map((_, i) => rings.map(([p, d]) => frame.at(p[i][0], p[i][1], d)).reverse()), zone, { wrap: true })
        return
      }
      // slivers beside an arch stay plain and keep behind the dressed faces
      const small = size < .03, section = small ? dressing('plain', stone, { edge: .002 }) : dressing(kind, stone, options), front = small ? high - (options.rise ?? .006) : high
      const deep = section.at(-1)[1], widest = section[0][0], round = area(outline) < 0 ? [...outline].reverse() : outline, outer = frame.split ? frame.split(round) : round
      // a stone too narrow for the whole margin takes the part of it that fits
      let k = 1; while (!inset(outer, widest * k) && k > .05) k *= .7
      const rows = [...section.map(([c, t]) => [inset(outer, c * k), front - t]), ...bed(deep).map(([c, t]) => [inset(outer, c), front - t]), [grow(outer, j), d0]].filter(([p, z], i, all) => p && (z > d0 || i === all.length - 1))
      mesh.loft(outer.map((_, i) => rows.map(([p, z]) => frame.at(p[i][0], p[i][1], z)).reverse()), zone, { wrap: true })
      mesh.face(frame, clean(rows[0][0]), zone, { d: front })
    })
  }
  return stones.length
}
