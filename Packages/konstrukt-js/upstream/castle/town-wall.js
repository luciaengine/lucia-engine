import { counts, measures } from '../limits.js'
// Brick walls round a town and their half-round towers. Generic: no names or data of a particular site.
import { rng } from './textures.js'
import { offset, planeMap, roundMap } from './stonework.js'

const mix = (a, b, t) => a + (b - a) * t
const level = g => typeof g === 'function' ? g : () => g ?? 0

/** A roof plane: handed to `tiles` for laid tiles, else one textured face. `P` runs along the lower edge first. */
function slope(s, tiles, P, seed) {
  if (tiles) return tiles(P[2] === P[3] ? P.slice(0, 3) : P, { seed })
  const l = Math.hypot(...P[1].map((v, i) => v - P[0][i])), h = Math.hypot(...P[3].map((v, i) => v - P[0][i]))
  s.quad('tiles', P, [[0, 0], [l, 0], [l, h], [0, h]], null, [[0, 1, 0]])
}

/**
 * Town wall along a line of [x, z], the field on the left of the walker (outside of a clockwise ring). It climbs with the ground.
 * Outside: loopholes in two rows below a saddle of tiles. Inside: blind arches between small buttresses carry the wall walk.
 * Returns the walk as { poly, y } per bay, like `curtainWall`.
 */
export function townWall(s, { line, ground = 0, height = 7, t = 1.4, bay = 4.6, parapet = {}, arch = {}, buttress = {}, loops = {}, coping = {}, plinth = {}, deep = 1, wall = 'brick', trim = wall, foot = 'rubble', floor = 'paving', tiles = null, seed = 1 } = {}) {
  if (!line) throw new TypeError('Give a line for the town wall.')
  measures({ t, height, deep })
  measures({ bay }, .01, 100000)
  if (typeof ground !== 'function') measures({ ground })
  if (!Array.isArray(line) || line.length < 2) throw new RangeError('A town wall needs a line of at least two points')
  parapet = { t: .7, h: 2.1, ...parapet }
  const walk = height - parapet.h
  if (!(walk > 1) || !(t > parapet.t + .3)) throw new RangeError('A town wall needs room for its walk: height above parapet.h + 1, t above parapet.t + .3')
  const r = rng(seed), y = level(ground), pts = [line[0]], walks = []
  for (let i = 1; i < line.length; i++) { const [a, b] = [line[i - 1], line[i]], n = Math.max(1, Math.round(Math.hypot(b[0] - a[0], b[1] - a[1]) / bay)); for (let k = 1; k <= n; k++) pts.push([mix(a[0], b[0], k / n), mix(a[1], b[1], k / n)]) }
  const z = pts.map(p => y(...p)), rows = new Map(), row = d => { const k = d.toFixed(4); if (!rows.has(k)) rows.set(k, offset(pts, t / 2 - d, false)); return rows.get(k) }
  const A = arch && { w: 3.2, rise: 1.15, depth: .45, ring: .24, crown: .55, ...arch }, B = buttress && { w: .75, d: .45, every: 2, drop: 1.2, ...buttress }, L = loops && { w: .14, h: .75, high: 1.55, low: 2.6, ...loops }
  const C = coping && { rise: .42, over: .14, ...coping }, F = plinth && { h: .45, d: .07, ...plinth }, last = pts.length - 2
  const shift = s.shift // the caller's offset of the textures along the wall
  let run = 0
  for (let i = 0; i <= last; i++) {
    const O = row(0), I = row(t), out = planeMap(O[i], O[i + 1], { slope: 0 }), rise = z[i + 1] - z[i], l = out.length, back0 = Math.hypot(I[i][0] - I[i + 1][0], I[i][1] - I[i + 1][1])
    const face = planeMap(O[i], O[i + 1], { slope: rise / l }), back = planeMap(I[i + 1], I[i], { slope: -rise / back0 }), a = z[i], b = z[i + 1]
    const at = (d, h, k) => { const p = row(d)[i + k]; return [p[0], (k ? b : a) + h, p[1]] }
    /** Strip along the bay between two edges at depth and height, both measured on the mitred lines. */
    const strip = (mat, d0, h0, d1, h1, hint, wear = [9, 9]) => { const h = Math.hypot(d1 - d0, h1 - h0), n = [face.normal()[0] * hint[0], hint[1], face.normal()[2] * hint[0]]; s.quad(mat, [at(d0, h0, 0), at(d0, h0, 1), at(d1, h1, 1), at(d1, h1, 0)], [[run, 0], [run + l, 0], [run + l, h], [run, h]], [wear, wear, wear, wear], [n]) }
    s.shift = shift + run
    // towards the field
    const slits = L && l > 2.4 ? [[l * .27, L.high], [l * .73, L.low]].map(([u, v]) => ({ u: u + (r() - .5) * .4, v: a + height - v, w: L.w, h: L.h, depth: .5, back: 'void' })) : []
    s.panel(wall, face, 0, l, a - deep, a + height, { openings: slits, foot: a, top: a + height + .6 })
    if (F) { strip(foot, -F.d, -deep, -F.d, F.h, [1, 0], [.2, 9]); strip(foot, -F.d, F.h, 0, F.h + F.d * .8, [.6, .8], [.5, 9]) }
    // towards the town
    const w = A ? Math.min(A.w, back0 - (B ? B.w : 0) - .5) : 0, h = walk - A?.crown, niche = w > 1.1 && h > 1.2, mid = back0 / 2
    s.shift = shift - run
    s.panel(wall, back, 0, back0, b - deep, b + walk, { foot: b, top: b + walk + 1.4, openings: niche ? [{ u: mid, v: b - deep + .001, w, h: h + deep, head: 'segment', rise: Math.min(A.rise, w / 2, h - .6), depth: A.depth, set: A.depth, back: wall }] : [] })
    if (niche && A.ring) archRing(s, trim, back, { u: mid, w, top: b + h, rise: Math.min(A.rise, w / 2, h - .6), ring: A.ring, foot: b, high: b + walk + 1.4 })
    if (B && i < last && (i + 1) % B.every === 0) { // stands astride the joint of two bays
      const top = b + walk - B.drop, e = planeMap(I[i + 1], I[i])
      s.extrude(wall, e, -B.w / 2, B.w / 2, [[.05, b - deep], [-B.d, b - deep], [-B.d, top], [.05, top + B.d * 1.15]], { foot: b, top: top + 2 })
      const E = (u, d, v) => e(u, v, d), q = B.w / 2 + .05, p = B.d + .07
      slope(s, tiles, [E(-q, -p, top - .06), E(q, -p, top - .06), E(q, .02, top - .06 + (p + .02) * 1.15), E(-q, .02, top - .06 + (p + .02) * 1.15)], seed + i)
    }
    // walk with a course of headers at its edge, parapet, saddle of tiles
    strip(floor, t, walk + .02, parapet.t, walk + .02, [0, 1]); strip(trim, t + .1, walk - .12, t + .1, walk + .02, [-1, 0], [5, .1]); strip(trim, t, walk - .12, t + .1, walk - .12, [0, -1], [5, .1]); strip(trim, t + .1, walk + .02, t, walk + .02, [0, 1], [5, .1])
    strip(wall, parapet.t, walk, parapet.t, height, [-1, 0], [walk, .6]); strip(trim, 0, height - .16, -.06, height - .16, [0, -1]); strip(trim, -.06, height - .16, -.06, height, [1, 0], [9, 1.8])
    strip(trim, parapet.t, height - .16, parapet.t + .06, height - .16, [0, -1]); strip(trim, parapet.t + .06, height - .16, parapet.t + .06, height, [-1, 0], [9, 1.8])
    strip(trim, -.06, height, parapet.t + .06, height, [0, 1])
    if (C) {
      const m = parapet.t / 2, drop = C.over * C.rise / (m + C.over), low = height + .02
      slope(s, tiles, [at(-.06 - C.over, low, 0), at(-.06 - C.over, low, 1), at(m, low + C.rise + drop, 1), at(m, low + C.rise + drop, 0)], seed + i * 3)
      slope(s, tiles, [at(parapet.t + .06 + C.over, low, 1), at(parapet.t + .06 + C.over, low, 0), at(m, low + C.rise + drop, 0), at(m, low + C.rise + drop, 1)], seed + i * 3 + 1)
      for (const [k, out] of [[0, i === 0], [1, i === last]]) if (out) { const dir = face.tangent(), sg = k ? 1 : -1, q = [at(-.06, height, k), at(parapet.t + .06, height, k), at(m, low + C.rise, k)]; s.tri(wall, q, [[0, 0], [.8, 0], [.4, .4]], null, [dir[0] * sg, 0, dir[2] * sg]) }
    }
    for (const [k, end] of [[0, i === 0], [1, i === last]]) if (end) { // closed ends
      const dir = face.tangent(), sg = k ? 1 : -1, hint = [[dir[0] * sg, 0, dir[2] * sg]]
      for (const [d0, d1, v] of [[0, parapet.t, height], [parapet.t, t, walk]]) s.quad(wall, [at(d0, -deep, k), at(d1, -deep, k), at(d1, v, k), at(d0, v, k)], [[d0, -deep], [d1, -deep], [d1, v], [d0, v]], [[0, v], [0, v], [v, 1], [v, 1]], hint)
    }
    const P = row(parapet.t); walks.push({ poly: [P[i], P[i + 1], I[i + 1], I[i]], y: [a + walk + .02, b + walk + .02, b + walk + .02, a + walk + .02] })
    run += l
  }
  s.shift = shift
  return walks
}

/** Voussoirs round a segmental head, a little proud of the wall. */
function archRing(s, mat, map, { u, w, top, rise, ring, foot, high }) {
  const R = (w * w / 4 + rise * rise) / (2 * rise), cy = top - R, half = Math.asin(Math.min(1, w / 2 / R)), long = 2 * half * R, n = Math.max(7, Math.round(long / .125)), e = .03, wear = v => [v - foot, high - v]
  for (let k = 0; k < n; k++) {
    const a0 = -half + 2 * half * (k + .06) / n, a1 = -half + 2 * half * (k + .94) / n, P = (q, a) => [u + q * Math.sin(a), cy + q * Math.cos(a)], c = [P(R, a0), P(R, a1), P(R + ring, a1), P(R + ring, a0)], shade = k * .31
    const uv = [[shade, 0], [shade + .1, 0], [shade + .1, ring], [shade, ring]], W = c.map(([, v]) => wear(v))
    s.quad(mat, c.map(([x, v]) => map(x, v, -e)), uv, W, [map.normal(u)])
    for (let i = 0; i < 4; i++) { const [p, q] = [c[i], c[(i + 1) % 4]], m = [(p[0] + q[0]) / 2, (p[1] + q[1]) / 2], o = [(c[0][0] + c[2][0]) / 2, (c[0][1] + c[2][1]) / 2], g = map(...m, 0), f = map(...o, 0); s.quad(mat, [map(...p, -e), map(...q, -e), map(...q, .01), map(...p, .01)], [[0, 0], [.2, 0], [.2, .04], [0, .04]], null, [[g[0] - f[0], g[1] - f[1], g[2] - f[2]]]) }
  }
}

/**
 * Half-round tower that stands out of a wall towards the field, its flat side to the town. `facing` is the direction of the field in radians, 0 = +x, a quarter turn = +z.
 * Slits below, a storey of arched lights under bands of trim, half a cone of tiles on top.
 */
export function halfTower(s, { c, r = 4, facing = 0, ground = 0, height = 15, roof = {}, rows = 2, slits = 3, lights = 4, bands = true, door = true, deep = 1.5, wall = 'brick', trim = wall, tiles = null, seed = 1 } = {}) {
  if (!c) throw new TypeError('Give a centre c for the half tower.')
  measures({ r, facing, height, deep })
  counts({ rows, slits, lights }, 0, 256)
  if (typeof ground !== 'function') measures({ ground })
  if (!(r > 1.5) || !(height > 7)) throw new RangeError('A half tower needs r above 1.5 and a height above 7')
  const y = level(ground), z = y(...c), top = z + height, map = roundMap(c, r, facing - Math.PI / 2, facing + Math.PI / 2, { segment: .2 }), l = map.length, gun = z + height - 2.7
  const spread = n => Array.from({ length: n }, (_, i) => l * (i + .5) / n), openings = []
  // Slits end below the cut under the lights; a row that would run into the one beneath is left out.
  const taken = []
  for (let k = 0; k < rows; k++) for (const [i, u] of spread(slits).entries()) {
    const v = Math.min(gun - .7 - 1.1 - .05, z + 2.4 + (gun - z - 4.4) * k / Math.max(1, rows - 1) * .85 + (i % 2) * .8)
    if (taken[i] !== undefined && v < taken[i] + 1.2) continue
    taken[i] = v; openings.push({ u, v, w: .16, h: 1.1, depth: .7, back: 'void' })
  }
  for (const u of spread(lights)) openings.push({ u, v: gun, w: .85, h: 1.55, head: 'segment', rise: .28, depth: .5, back: 'void' })
  // Courses of openings are cut one after the other, so that the round wall keeps few faces.
  const cuts = [z - deep, gun - .7, top]; for (let i = 0; i < 2; i++) s.panel(wall, map, 0, l, cuts[i], cuts[i + 1], { foot: z, top: top + 1, openings: openings.filter(o => o.v > cuts[i] && o.v < cuts[i + 1]) })
  const side = [Math.cos(facing - Math.PI / 2), Math.sin(facing - Math.PI / 2)], left = [c[0] - side[0] * r, c[1] - side[1] * r], right = [c[0] + side[0] * r, c[1] + side[1] * r], flat = planeMap(left, right)
  s.panel(wall, flat, 0, 2 * r, z - deep, top, { foot: z, top: top + 1, openings: [...(door ? [{ u: r, v: z - deep + .001, w: 1.2, h: deep + 2.2, head: 'segment', rise: .3, depth: .45, back: 'door' }] : []), { u: r, v: z + height * .55, w: .9, h: 1.5, head: 'segment', rise: .25, depth: .45, back: 'void' }] })
  if (bands) for (const m of [map, flat]) { s.string(trim, m, 0, m.length, gun - .55, { project: .09, height: .2, foot: z, top: top + 1 }); for (let k = 0; k < 3; k++) s.extrude(trim, m, 0, m.length, [[-.05 * (k + 1), top - .36 + k * .12], [-.05 * (k + 1), top - .24 + k * .12], [.02, top - .24 + k * .12], [.02, top - .36 + k * .12]], { foot: z, top: top + 1 }) }
  if (roof) {
    const { rise = r * .95, over = .32, sides = 14 } = roof, q = r + over, low = top - over * rise / r + .1, tip = [c[0], top + rise, c[1]], E = a => [c[0] + q * Math.cos(a), low, c[1] + q * Math.sin(a)], b = facing + Math.PI
    for (let i = 0; i < sides; i++) { const a = facing + Math.PI / 2 - Math.PI * i / sides, a2 = a - Math.PI / sides; slope(s, tiles, [E(a), E(a2), tip, tip], seed + i) }
    const dx = Math.cos(b), dz = Math.sin(b), g = over * .3 // the flat side ends in a brick gable
    const G = [[...left], [...right]].map(p => [p[0], top - .01, p[1]]); s.tri(wall, [G[0], G[1], [tip[0], top + rise - .03, tip[2]]], [[0, top], [2 * r, top], [r, top + rise]], [[height, 1], [height, 1], [height + rise, 1]], [dx, 0, dz])
    for (const p of [facing - Math.PI / 2, facing + Math.PI / 2]) { const e = E(p); slope(s, null, [e, [e[0] + dx * g, low, e[2] + dz * g], [tip[0] + dx * g, tip[1], tip[2] + dz * g], tip], 0) }
  }
  return { gun, top }
}
