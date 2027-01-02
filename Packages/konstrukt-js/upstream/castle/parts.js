import { counts, measures } from '../limits.js'
// Recurring castle parts on top of the Stonework kernel. Generic: no names or data of a particular site.
import { planeMap, roundMap, offset } from './stonework.js'

export const PARAPET = { breast: .95, merlon: 1.05 }                      // together 2 m above the wall walk
const parapetHeight = p => p.breast + p.merlon + .2

/** Alternating long and short corner stones. */
export function quoins(s, A, P, B, v0, v1, { mat = 'dressed', course = .36, long = .62, short = .34, proud = .02 } = {}) {
  measures({ course }, .001, 100000)
  measures({ long, short, proud })
  const a = planeMap(A, P), b = planeMap(P, B)
  for (let v = v0, k = 0; v + course <= v1; v += course, k++) {
    const p = k % 2 ? long : short, q = k % 2 ? short : long, g = .008
    s.box(mat, a, a.length - p, a.length + proud, v + g, v + course - g, -proud, .01, { foot: v0, top: v1 })
    s.box(mat, b, -proud, q, v + g, v + course - g, -proud, .01, { foot: v0, top: v1 })
  }
}

/**
 * Tower on any clockwise outline (square, octagon, ...).
 * top = height of the merlons without coping; sides[i] = extra openings of that side in local coordinates.
 */
export function polygonTower(s, { outline, base, foot = base, ground = null, top, sides = [], skip = [], plinth = .45, plinthHeight = 1.6, strings = [], bare = [], quoin = true, wall = 'stone', trim = 'dressed', roof = 'lead', slits = 2, turret = null, parapet = PARAPET, wallThickness = .7 } = {}) {
  measures({ base, top, foot, plinth, plinthHeight })
  const walk = top - parapet.breast - parapet.merlon, n = outline.length
  const wide = offset(outline, plinth), ph = foot + plinthHeight
  for (let i = 0; i < n; i++) {
    const A = outline[i], B = outline[(i + 1) % n], map = planeMap(A, B), L = map.length
    if (!skip.includes(i)) {
      const g = ground ? u => ground(...[0, 2].map(k => map(u, 0, -.5)[k])) : foot
      s.panel(wall, map, 0, L, base, walk + .1, { openings: sides[i] ?? [], foot: g, top, trim })
      const low = (sides[i] ?? []).filter(o => o.v < ph + .5)
      if (plinth && low.length) {                                        // leave the doorways free
        let a = -plinth; const pr = [[.02, base], [-plinth, base], [-plinth, ph], [.02, ph + plinth * 1.1]]
        for (const o of [...low.sort((x, y) => x.u - y.u), null]) { const b = o ? o.u - o.w / 2 - .3 : L + plinth; if (b > a + .1) s.extrude(wall, map, a, b, pr, { foot, top: 99 }); if (o) a = o.u + o.w / 2 + .3 }
      } else if (plinth && !bare.includes(i)) {
        const m = planeMap(wide[i], wide[(i + 1) % n])
        s.panel(wall, m, 0, m.length, base, ph, { foot: g, top: 99 })
        s.quad(trim, [m(0, ph), m(m.length, ph), map(L, ph + plinth * 1.1), map(0, ph + plinth * 1.1)], [[0, 0], [L, 0], [L, .5], [0, .5]], [[1, 9], [1, 9], [1, 9], [1, 9]], [[map.normal()[0], 1, map.normal()[2]]])
      }
      for (const v of strings) s.string(trim, map, -.12, L + .12, v, { foot, top })
      if (quoin) quoins(s, outline[(i + n - 1) % n], A, B, ph + .6, walk - .1, { mat: trim })
    }
    s.string(trim, map, -.12, L + .12, walk - .12, { project: .16, foot, top })
    s.battlement(wall, map, 0, L, walk + i * .004, { trim, t: wallThickness, slits, ...parapet })
  }
  if (s.cut) brokenCrown(s, outline, { t: s.hollow ? 1 : 2.6, cut: s.cut, bottom: s.inside ?? foot - .5, top: walk })
  s.cap(roof, outline, walk + .05)
  if (turret) roundTurret(s, { wall, trim, roof, base: walk - .2, ...turret })
  return { walk }
}

/** Slim round turret, free standing on a roof or carried by a corbel cone. */
export function roundTurret(s, { c, r = 1.5, base, top, corbel = 0, wall = 'stone', trim = 'dressed', roof = 'lead', openings = [] } = {}) {
  measures({ r }, .0001, 100000)
  measures({ base, top, corbel })
  const parapet = { breast: .6, merlon: .75 }, walk = top - 1.35
  const map = roundMap(c, r, 0, Math.PI * 2, { segment: .3 })
  if (corbel) {
    const steps = 5, h = corbel / steps
    for (let i = 0; i < steps; i++) {
      const q = r * Math.sqrt((i + 1) / steps), m = roundMap(c, q, 0, Math.PI * 2, { segment: .3 })
      s.panel(trim, m, 0, m.length, base - corbel + i * h, base - corbel + (i + 1) * h, { foot: 0, top: base + 4 })
      s.cap(trim, ring(c, q, 20), base - corbel + i * h, { up: -1 })
    }
  }
  s.panel(wall, map, 0, map.length, base, walk + .05, { foot: base - 6, top, openings })
  s.string(trim, map, 0, map.length, walk - .1, { project: .1, height: .18, foot: 0, top })
  s.battlement(wall, map, 0, map.length, walk, { trim, t: .32, pitch: map.length / Math.max(5, Math.round(map.length / 1.35)), gap: .5, phase: 'gap', ...parapet })
  s.cap(roof, ring(c, r - .02, 20), walk + .05)
}
export const ring = ([x, z], r, n = 24, a0 = 0) => {
  counts({ sides: n }, 3, 4096); measures({ radius: r, from: a0 })
  return Array.from({ length: n }, (_, i) => { const a = a0 + i / n * Math.PI * 2; return [x + r * Math.cos(a), z + r * Math.sin(a)] })
}

/** Texture coordinates in metres for a broken face: from above where it is flat, from the side where it is steep, so that stones never stretch. */
function crownUV([a, b, c]) {
  const u = b.map((v, i) => v - a[i]), w = c.map((v, i) => v - a[i]), nx = u[1] * w[2] - u[2] * w[1], ny = u[2] * w[0] - u[0] * w[2], nz = u[0] * w[1] - u[1] * w[0], h = Math.hypot(nx, nz)
  return [a, b, c].map(p => Math.abs(ny) >= h ? [p[0], p[2]] : [(p[0] * nz - p[2] * nx) / h, p[1]])
}

/**
 * Broken crown of a wall: uneven top between the outer line and the inner face, and the inner face itself.
 * line = outer edge, clockwise. Works on closed outlines and on open stretches.
 */
export function brokenCrown(s, line, { t = 2, cut, closed = true, bottom, top = Infinity, mat = 'core', inner = 'rubble', innerFace = true, foot = bottom } = {}) {
  measures({ t })
  if (bottom !== undefined) measures({ bottom })
  if (foot !== undefined) measures({ foot })
  if (typeof cut !== 'function') throw new TypeError('Give a cut function for the broken crown.')
  if (top !== Infinity) measures({ top })
  const keep = s.cut, inn = offset(line, -t, closed), n = closed ? line.length : line.length - 1, y = p => Math.min(top, cut(p[0], p[1])); s.cut = null
  for (let i = 0; i < n; i++) {
    const A = line[i], B = line[(i + 1) % line.length], C = inn[(i + 1) % line.length], D = inn[i], L = Math.hypot(B[0] - A[0], B[1] - A[1]), nu = Math.max(1, Math.ceil(L / .55)), nv = Math.max(1, Math.ceil(t / .7)), P = (u, v) => { const x = (A[0] + (B[0] - A[0]) * u) * (1 - v) + (D[0] + (C[0] - D[0]) * u) * v, z = (A[1] + (B[1] - A[1]) * u) * (1 - v) + (D[1] + (C[1] - D[1]) * u) * v; return [x, y([x, z]), z] }
    const nx = (B[1] - A[1]) / L, nz = -(B[0] - A[0]) / L
    for (let k = 0; k < nu; k++) {
      for (let j = 0; j < nv; j++) { const q = [P(k / nu, j / nv), P((k + 1) / nu, j / nv), P((k + 1) / nu, (j + 1) / nv), P(k / nu, (j + 1) / nv)]; for (const f of [[q[0], q[1], q[2]], [q[0], q[2], q[3]]]) s.tri(mat, f, crownUV(f), [[2, 9], [2, 9], [2, 9]], [0, 1, 0]) }
      if (innerFace) { const a = P(k / nu, 1), b = P((k + 1) / nu, 1); s.quad(inner, [[a[0], bottom, a[2]], [b[0], bottom, b[2]], b, a], [[L * k / nu, bottom], [L * (k + 1) / nu, bottom], [L * (k + 1) / nu, b[1]], [L * k / nu, a[1]]], [[0, 9], [0, 9], [b[1] - foot, 1], [a[1] - foot, 1]], [[-nx, 0, -nz]]) }
    }
    for (const [at, dir] of closed || bottom === undefined ? [] : [[0, -1], [1, 1]]) if (at ? i === n - 1 : i === 0) for (let j = 0; j < nv; j++) {   // open ends are closed off
      const a = P(at, j / nv), b = P(at, (j + 1) / nv), top = [Math.max(bottom, a[1]), Math.max(bottom, b[1])]; if (top[0] + top[1] - 2 * bottom < .02) continue
      s.quad(mat, [[a[0], bottom, a[2]], [b[0], bottom, b[2]], [b[0], top[1], b[2]], [a[0], top[0], a[2]]], [[t * j / nv, bottom], [t * (j + 1) / nv, bottom], [t * (j + 1) / nv, top[1]], [t * j / nv, top[0]]], [[0, 9], [0, 9], [2, 9], [2, 9]], [[(B[0] - A[0]) * dir / L, 0, (B[1] - A[1]) * dir / L]])
    }
  }
  s.cut = keep
}
/** Fallen masonry: an uneven heap with loose blocks. With blocks = 0 a smooth mound with a flat top. */
export function rubbleHeap(s, { c, r = 5, h = 2, ground, seed = 1, blocks = 40, mat = 'core' } = {}) {
  measures({ r }, .0001, 100000)
  measures({ h })
  if (!c || typeof ground !== 'function') throw new TypeError('Give a centre c and ground function for the rubble heap.')
  counts({ blocks }, 0, 10000)
  counts({ seed }, 0, Number.MAX_SAFE_INTEGER)
  const keep = s.cut; s.cut = null; let a = seed % 2147483647 ? seed : 48271; const rnd = () => (a = (a * 16807) % 2147483647) / 2147483647; for (let i = 0; i < 5; i++) rnd()
  const N = 26, R = 7, w = Array.from({ length: N }, () => 1 + rnd() * .16), P = (i, j) => { const t = i / N * 6.2832, k = j / R, q = r * k * (blocks ? w[i % N] : 1 + .08 * Math.sin(t * 3)), x = c[0] + Math.cos(t) * q, z = c[1] + Math.sin(t) * q; return [x, ground(x, z) - .25 * k + h * (blocks ? (1 - k) ** 1.25 * (1 + .16 * Math.sin(i * .9 + j * 1.9) + .06 * Math.sin(i * 2.7 - j * 2.3)) : Math.min(1, 1.7 * (1 - k))) + .05, z] }
  for (let j = 0; j < R; j++) for (let i = 0; i < N; i++) { const q = [P(i, j), P(i, j + 1), P(i + 1, j + 1), P(i + 1, j)]; s.quad(mat, q, q.map(p => [p[0], p[2]]), [[1, 9], [1, 9], [1, 9], [1, 9]], [[0, 1, 0]]) }
  for (let b = 0; b < blocks; b++) {
    const t = rnd() * 6.2832, q = r * 1.15 * Math.sqrt(rnd()), x = c[0] + Math.cos(t) * q, z = c[1] + Math.sin(t) * q, k = Math.min(1, q / r), y = ground(x, z) + h * (1 - k) ** 1.25 * .85, e = [.18 + rnd() * .3, .12 + rnd() * .14, .14 + rnd() * .2], ya = rnd() * 6.28, ti = (rnd() - .5) * 1.1, cy = Math.cos(ya), sy = Math.sin(ya), ct = Math.cos(ti), st = Math.sin(ti)
    const M = (u, v, w2) => { const X = u * e[0] * ct - v * e[1] * st, Y = u * e[0] * st + v * e[1] * ct, Z = w2 * e[2]; return [x + X * cy - Z * sy, y + Y + .05, z + X * sy + Z * cy] }, o = M(0, 0, 0)
    for (const f of [[[-1, 1, -1], [1, 1, -1], [1, 1, 1], [-1, 1, 1]], [[-1, -1, 1], [1, -1, 1], [1, 1, 1], [-1, 1, 1]], [[-1, -1, -1], [1, -1, -1], [1, 1, -1], [-1, 1, -1]], [[1, -1, -1], [1, -1, 1], [1, 1, 1], [1, 1, -1]], [[-1, -1, -1], [-1, -1, 1], [-1, 1, 1], [-1, 1, -1]]]) { const p = f.map(v => M(...v)), m = p.reduce((q2, v) => [q2[0] + v[0] / 4, q2[1] + v[1] / 4, q2[2] + v[2] / 4], [0, 0, 0]); s.quad('dressed', p, [[b, 0], [b + e[0] * 2, 0], [b + e[0] * 2, e[1] * 2], [b, e[1] * 2]], [[1, 9], [1, 9], [1, 9], [1, 9]], [[m[0] - o[0], m[1] - o[1], m[2] - o[2]]]) }
  }
  s.cut = keep
}
/** Earthen bank with a flat top along a line, following the ground. */
export function earthwork(s, { line, closed = false, height = 2, crown = 1.6, slope = 1.3, ground, mat = 'earth' } = {}) {
  if (!line || typeof ground !== 'function') throw new TypeError('Give a line and ground function for the earthwork.')
  measures({ height, crown, slope })
  const pts = []; const n = closed ? line.length : line.length - 1
  for (let i = 0; i < n; i++) { const A = line[i], B = line[(i + 1) % line.length], L = Math.hypot(B[0] - A[0], B[1] - A[1]), k = Math.ceil(L / 2); for (let j = 0; j < k; j++) pts.push([A[0] + (B[0] - A[0]) * j / k, A[1] + (B[1] - A[1]) * j / k]) } if (!closed) pts.push(line.at(-1))
  const w = crown / 2 + slope * height, rows = [w + .6, crown / 2, -crown / 2, -w - .6].map(d => offset(pts, d, closed)), dy = [-.4, height, height, -.4], m = closed ? pts.length : pts.length - 1
  for (let i = 0; i < m; i++) for (let r = 0; r < 3; r++) { const j = (i + 1) % pts.length, V = (a, b) => { const p = rows[a][b]; return [p[0], ground(...p) + dy[a] + (a === 1 || a === 2 ? .18 * Math.sin(b * 1.7 + a) : 0), p[1]] }, q = [V(r, i), V(r, j), V(r + 1, j), V(r + 1, i)]; s.quad(mat, q, q.map(p => [p[0], p[2]]), [[1, 9], [1, 9], [1, 9], [1, 9]], [[0, 1, 0]]) }
  if (!closed) for (const b of [0, pts.length - 1]) { const V = a => [rows[a][b][0], ground(...rows[a][b]) + dy[a], rows[a][b][1]], q = [V(0), V(1), V(2), V(3)], o = b ? pts.length - 2 : 1; s.quad(mat, q, [[0, 0], [1, 1], [2, 1], [3, 0]], null, [[pts[b][0] - pts[o][0], .1, pts[b][1] - pts[o][1]]]) }
}

/** Several round drums grown together. Only the outside of the union is built. */
export function drumCluster(s, { drums, base, ground, foot, parapet = PARAPET, wall = 'stone', trim = 'dressed', roof = 'lead', slits = 2, batter = 1.1, batterHeight = 5 } = {}) {
  measures({ base, foot, batter, batterHeight })
  const inside = (x, z, k) => drums.some((d, j) => j !== k && Math.hypot(x - d.c[0], z - d.c[1]) < d.r - .01)
  const notches = []
  drums.forEach((d, k) => {
    const N = 720, free = Array.from({ length: N }, (_, i) => { const a = i / N * 2 * Math.PI; return !inside(d.c[0] + d.r * Math.cos(a), d.c[1] + d.r * Math.sin(a), k) })
    const arcs = []
    if (free.every(Boolean)) arcs.push([0, N])
    else for (let i = 0; i < N; i++) if (free[i] && !free[(i + N - 1) % N]) { let j = i; while (free[(j + 1) % N]) j++; arcs.push([i, j + 1]) }
    const walk = d.top - parapet.breast - parapet.merlon
    for (const [i0, i1] of arcs) {
      const a0 = i0 / N * 2 * Math.PI, a1 = i1 / N * 2 * Math.PI
      const f = foot + 1, map = roundMap(d.c, d.r, a0, a1, { batter: batterHeight > 0 ? v => v < f + batterHeight ? batter * ((f + batterHeight - v) / batterHeight) ** 1.4 : 0 : null })
      if (map.length < .3) continue
      const g = ground ? u => ground(map(u, f, -.3)[0], map(u, f, -.3)[2]) : foot
      if (s.cut) { const k = Math.max(6, Math.ceil(map.length / 1.2)); brokenCrown(s, Array.from({ length: k + 1 }, (_, i) => { const p = map(map.length * i / k, 90); return [p[0], p[2]] }), { t: 3, cut: s.cut, closed: false, bottom: s.inside ?? foot, top: walk }) }
      // The end of a low batter lies between the fixed rows; they must stay ascending.
      const rows = [base, foot - 1, f, f + 1.2, f + 2.5, f + 3.8, f + batterHeight, walk + .1]
      if (batterHeight < 3.8) rows.splice(2, 5, ...[...new Set(rows.slice(2, 7))].sort((a, b) => a - b))
      const openings = (d.openings ?? []).map(o => ({ ...o, u: ((o.a - a0 + 4 * Math.PI) % (2 * Math.PI)) * d.r }))
      for (let i = 0; i + 1 < rows.length; i++) s.panel(wall, map, 0, map.length, rows[i], rows[i + 1], { openings: openings.filter(o => o.v > rows[i] && o.v + o.h < rows[i + 1]), foot: g, top: d.top, trim })
      for (const v of d.strings ?? []) s.string(trim, map, 0, map.length, v, { foot, top: d.top })
      s.string(trim, map, 0, map.length, walk - .12, { project: .16, foot, top: d.top })
      if (d.hood && map.length > 3 && map.length < 14) hood(s, d, a0, a1, walk, { wall, trim, roof, slits, parapet })
      else s.battlement(wall, map, 0, map.length, walk, { trim, t: .75, slits, ...parapet })
      if (map.length > 3) for (const u of [0, map.length]) notches.push(map(u, walk))
    }
    s.cap(roof, ring(d.c, d.r - .05, 48), walk + .04 + k * .012)
  })
  const re = []; for (const [x, , z] of notches) if (!re.some(p => Math.hypot(p[0] - x, p[1] - z) < 1.6)) re.push([x, z])
  return re                                                              // re-entrant corners, for turrets
}

/** Upper wall between two drums, thrown forward on a wide arch with open space behind it. */
function hood(s, d, a0, a1, walk, { wall, trim, roof, slits, parapet }) {
  const { project, drop } = d.hood, map = roundMap(d.c, d.r + project, a0, a1), L = map.length, w = L - .3, rise = Math.min(w / 2, drop - 1)
  s.panel(wall, map, 0, L, walk - drop, walk + .1, { foot: walk - 30, top: d.top, trim, openings: [{ u: L / 2, v: walk - drop + .001, w, h: rise + .2, head: 'round', depth: project, back: null, reveal: trim, trim: true, trimWidth: .4 }] })
  s.string(trim, map, 0, L, walk - .12, { project: .16, top: d.top }); s.battlement(wall, map, 0, L, walk, { trim, t: .75, slits, ...parapet })
  s.extrude(roof, map, 0, L, [[0, walk], [0, walk + .06], [project + .3, walk + .06], [project + .3, walk]])
}

/**
 * Curtain wall along a centre line, clockwise around the ward. top = one height or one per point.
 * Returns walkable quads.
 */
export function curtainWall(s, { line, t, top, base, ground = null, inner = null, wall = 'stone', trim = 'dressed', slits = 2, parapet = PARAPET, openings = {}, batter = .5, rear = true, buttress = 0, ruin = null, caps = true } = {}) {
  measures({ t, base, batter })
  if (!Array.isArray(top)) measures({ top })
  const tops = Array.isArray(top) ? top : line.map(() => top), out = offset(line, t / 2, false), inn = offset(line, -t / 2, false), pt = parapet.breast + parapet.merlon, walks = []
  for (let i = 0; i + 1 < line.length; i++) {
    const A = out[i], B = out[i + 1], C = inn[i + 1], D = inn[i], L = Math.hypot(B[0] - A[0], B[1] - A[1]), rise = tops[i + 1] - tops[i]
    const map = planeMap(A, B, { slope: rise / L }), walk = tops[i] - pt
    const g = ground ? u => { const p = map(u, 0, -.6); return ground(p[0], p[2]) - map.slope * u } : base
    s.panel(wall, map, 0, L, base - Math.max(0, rise), walk + .05, { foot: g, top: tops[i], openings: openings[i] ?? [], trim })
    s.string(trim, map, 0, L, walk - .1, { project: .1, top: tops[i] })
    s.battlement(wall, map, 0, L, walk, { trim, t: Math.min(.6, t * .4), slits, ruin, ...parapet })
    if (batter && ground) {
      const n = Math.max(1, Math.round(L / 3))
      for (let k = 0; k < n; k++) {
        const u0 = L * k / n, u1 = L * (k + 1) / n, h0 = g(u0) + 1.3, h1 = g(u1) + 1.3, b = base - 1
        s.quad(wall, [map(u0, b, -batter), map(u1, b, -batter), map(u1, h1, -batter), map(u0, h0, -batter)], [[u0, b], [u1, b], [u1, h1 + map.slope * u1], [u0, h0 + map.slope * u0]], [[0, 9], [0, 9], [1.3, 9], [1.3, 9]], [map.normal()])
        s.quad(trim, [map(u0, h0, -batter), map(u1, h1, -batter), map(u1, h1 + .5, 0), map(u0, h0 + .5, 0)], [[u0, 0], [u1, 0], [u1, .6], [u0, .6]], [[1, 9], [1, 9], [1, 9], [1, 9]], [[map.normal()[0], .8, map.normal()[2]]])
      }
    }
    if (buttress) { const n = Math.round(L / buttress); for (let k = 0; k < n; k++) { const u = L * (k + .5) / n, h = walk - 1.4; s.extrude(wall, map, u - .75, u + .75, [[.05, base], [-.75, base], [-.75, h - 1], [.05, h]], { foot: base, top: h }) } }
    if (rear) {
      const back = planeMap(C, D, { slope: -rise / L }), l = back.length, w2 = tops[i + 1] - pt
      const gi = ground ? u => { const p = back(u, 0, -.6); return ground(p[0], p[2]) - back.slope * u } : base
      s.panel(wall, back, 0, l, (inner ?? base) - Math.max(0, -rise) - 1, w2 + .08, { foot: gi, top: tops[i + 1], openings: openings['r' + i] ?? [], trim })
      s.extrude(trim, back, 0, l, [[-.08, w2 - .1], [-.08, w2 + .1], [.35, w2 + .1], [.35, w2 - .1]], { top: tops[i + 1] })
    }
    if (s.cut) brokenCrown(s, [A, B], { t, cut: s.cut, closed: false, bottom: base, top: Math.min(walk, walk + rise), innerFace: false })
    const w0 = tops[i] - pt, w1 = tops[i + 1] - pt, q = [[A[0], w0 + .06, A[1]], [B[0], w1 + .06, B[1]], [C[0], w1 + .06, C[1]], [D[0], w0 + .06, D[1]]]
    s.quad('paving', q, [[0, 0], [L, 0], [L, t], [0, t]], [[9, 9], [9, 9], [9, 9], [9, 9]], [[0, 1, 0]])
    walks.push({ poly: [A, B, C, D], y: [w0, w1, w1, w0] })
  }
  if (caps) for (const [k, P, Q] of [[0, inn[0], out[0]], [line.length - 1, out.at(-1), inn.at(-1)]]) s.panel(wall, planeMap(P, Q), 0, t, base, tops[k] - pt + .05, { foot: base, top: tops[k] })
  return walks
}

/** Low free-standing wall with weathered coping or small battlement, following the ground in steps. */
export function boundaryWall(s, { line, t = .8, height = 3, ground, wall = 'rubble', trim = 'dressed', crenels = false, step = 4, gaps = [] } = {}) {
  if (!line || typeof ground !== 'function') throw new TypeError('Give a line and ground function for the wall.')
  measures({ t, height })
  measures({ step }, .001, 100000)
  let run = 0
  line = line.map(p => [...p]); const last = line.length - 1
  for (let i = 0; i + 1 < line.length; i++) {
    const A = line[i], B = line[i + 1], L = Math.hypot(B[0] - A[0], B[1] - A[1]), n = Math.max(1, Math.round(L / step)), P = k => [A[0] + (B[0] - A[0]) * k / n, A[1] + (B[1] - A[1]) * k / n]
    for (let k = 0; k < n; k++) {
      const p = P(k), q = P(k + 1), g0 = ground(...p), g1 = ground(...q), l = L / n, m = run + (k + .5) * l
      if (gaps.some(([a, b]) => m > a && m < b)) continue
      const map = planeMap(p, q, { slope: (g1 - g0) / l }), o = { foot: g0, top: g0 + height, caps: k === 0 || k === n - 1 || gaps.length > 0 }, a0 = k === 0 && i ? -t * .45 : 0, a1 = k === n - 1 && i + 1 < last ? l + t * .45 : l
      s.extrude(wall, map, a0, a1, [[-t / 2, g0 - 2.5], [-t / 2, g0 + height], [t / 2, g0 + height], [t / 2, g0 - 2.5]], o)
      if (crenels) s.battlement(wall, map, 0, l, g0 + height, { trim, outer: -t / 2, t: Math.min(.5, t * .5), breast: .5, merlon: .8, pitch: l / Math.round(l / 1.9), gap: .7, phase: 'gap' })
      s.extrude(trim, map, a0, a1, [[-t / 2 - .07, g0 + height], [-t / 2 - .07, g0 + height + .08], [0, g0 + height + .28], [t / 2 + .07, g0 + height + .08], [t / 2 + .07, g0 + height]], o)
    }
    const edge = s.cut; if (edge) brokenCrown(s, offset([A, B], t / 2, false), { t, cut: (x, z) => Math.min(edge(x, z), ground(x, z) + height), closed: false, bottom: Math.min(ground(...A), ground(...B)) - 2.5, innerFace: false })
    run += L
  }
}

/** Plain flight of steps from [x, z, y] a to b. */
export function stairs(s, { a, b, width = 1.4, mat = 'dressed', side = 'rubble', down = 1, rise = .19 } = {}) {
  if (!a || !b) throw new TypeError('Give the stair endpoints a and b.')
  measures({ width, down })
  measures({ rise }, .001, 100000)
  const n = Math.max(1, Math.round((b[2] - a[2]) / rise)), L = Math.hypot(b[0] - a[0], b[1] - a[1]), map = planeMap([a[0], a[1]], [b[0], b[1]]), h = (b[2] - a[2]) / n
  for (let k = 0; k < n; k++) s.box(mat, map, L * k / n - .03, L * (k + 1) / n, a[2] + h * k - (k ? .03 : .2), a[2] + h * (k + 1), -width / 2, width / 2, { foot: a[2], top: a[2] + 20 })
  for (const d of [-width / 2 + .02, width / 2 - .02]) for (let k = 0; k < n; k++) {
    const N = map.normal(), sgn = d < 0 ? 1 : -1
    s.quad(side, [map(L * k / n, a[2] - down, d), map(L * (k + 1) / n, a[2] - down, d), map(L * (k + 1) / n, a[2] + h * (k + 1) - .02, d), map(L * k / n, a[2] + h * (k + 1) - .02, d)], [[L * k / n, a[2] - down], [L * (k + 1) / n, a[2] - down], [L * (k + 1) / n, a[2] + h * (k + 1)], [L * k / n, a[2] + h * (k + 1)]], [[0, 9], [0, 9], [h * k, 9], [h * k, 9]], [[N[0] * sgn, 0, N[2] * sgn]])
  }
  s.panel(side, planeMap(...[[L, width / 2 - .02], [L, -width / 2 + .02]].map(([u, d]) => { const p = map(u, 0, d); return [p[0], p[2]] }).reverse()), 0, width - .04, a[2] - down, b[2] - .02, { foot: a[2] })
  const e = d => u => { const p = map(u, 0, d); return [p[0], p[2]] }
  return { poly: [e(-width / 2)(0), e(-width / 2)(L), e(width / 2)(L), e(width / 2)(0)], y: [a[2], b[2], b[2], a[2]], stair: true }
}

/** House or range with a ridged roof on four corners. Long sides are 0 and 2 of the returned outline. */
export function ridgedHouse(s, { quad, base, eaves, pitch = .85, wall = 'rubble', trim = 'dressed', roof = 'slate', openings = {}, overhang = .32, verge = .2, chimneys = [], parapetGables = false, battlement = false, foot = base, ground = null, quoin = true, gableWall = wall, blind = [] } = {}) {
  measures({ base, eaves, foot, pitch, overhang, verge })
  const d = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1]), q = d(quad[0], quad[1]) + d(quad[2], quad[3]) >= d(quad[1], quad[2]) + d(quad[3], quad[0]) ? quad : [quad[1], quad[2], quad[3], quad[0]]
  const mid = (a, b) => [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2], R0 = mid(q[3], q[0]), R1 = mid(q[1], q[2])
  const w0 = d(q[3], q[0]) / 2, w1 = d(q[1], q[2]) / 2, E = foot + eaves, ridge = E + pitch * (w0 + w1) / 2, top = battlement ? E + 1.4 : E
  for (let i = 0; i < 4; i++) {
    const A = q[i], B = q[(i + 1) % 4], map = planeMap(A, B), L = map.length, gable = i % 2 === 1, mat = gable ? gableWall : wall
    const g = ground ? u => { const p = map(u, 0, -.4); return ground(p[0], p[2]) } : foot
    if (!blind.includes(i)) {
      s.panel(mat, map, 0, L, base, E, { openings: openings[i] ?? [], foot: g, top: E + .4, trim })
      if (quoin) quoins(s, q[(i + 3) % 4], A, B, foot + .1, E - .1, { mat: trim, course: .32, long: .5, short: .28 })
      if (gable && !battlement) {
        s.tri(mat, [map(0, E), map(L, E), map(L / 2, ridge - .05)], [[0, E], [L, E], [L / 2, ridge]], [[E - foot, 1], [E - foot, 1], [ridge - foot, 1]], map.normal())
        for (const o of openings['g' + i] ?? []) { const m = planeMap(A, B); s.box(trim, m, o.u - o.w / 2 - .15, o.u + o.w / 2 + .15, o.v - .15, o.v + o.h + .15, -.04, .02); s.box('void', m, o.u - o.w / 2, o.u + o.w / 2, o.v, o.v + o.h, -.05, .02) }
      }
    }
    if (battlement) { s.string(trim, map, -.1, L + .1, E - .05, { project: .15, top }); s.battlement(wall, map, 0, L, E + .1 + i * .004, { trim, t: .5, breast: .5, merlon: .8, gap: .65, pitch: 1.9, slits: 0 }) }
  }
  const inset = battlement ? .45 : 0, o = battlement ? -inset : overhang, v = parapetGables || battlement ? -.1 : verge
  const plane = (A, B, ra, rb, wa, wb) => {                             // one roof slope: eaves A-B, ridge ra-rb
    const L = d(A, B), tx = (B[0] - A[0]) / L, tz = (B[1] - A[1]) / L, nx = tz, nz = -tx
    const y = (dist, w) => E + .1 + pitch * dist, ea = [A[0] + nx * o - tx * v, y(-o), A[1] + nz * o - tz * v], eb = [B[0] + nx * o + tx * v, y(-o), B[1] + nz * o + tz * v]
    const ka = [ra[0] - tx * v, ridge + .1, ra[1] - tz * v], kb = [rb[0] + tx * v, ridge + .1, rb[1] + tz * v]
    const len = Math.hypot(wa + o, pitch * (wa + o)), low = p => [p[0], p[1] - .1, p[2]], W = [[4, 9], [4, 9], [9, 9], [9, 9]]
    s.quad(roof, [ea, eb, kb, ka], [[-v, 0], [L + v, 0], [L + v, len], [-v, len]], W, [[nx * pitch, 1, nz * pitch]])
    s.quad(roof, [low(ea), low(eb), eb, ea], [[0, 0], [L, 0], [L, .1], [0, .1]], W, [[nx, 0, nz]])
    s.quad('timber', [low(ea), low(eb), low(kb), low(ka)], [[0, 0], [0, L], [len, L], [len, 0]], W, [[-nx * pitch, -1, -nz * pitch]])
    s.quad(roof, [low(eb), low(kb), kb, eb], [[0, 0], [len, 0], [len, .1], [0, .1]], W, [[tx, 0, tz]]); s.quad(roof, [low(ea), low(ka), ka, ea], [[0, 0], [len, 0], [len, .1], [0, .1]], W, [[-tx, 0, -tz]])
  }
  if (s.cut) {
    brokenCrown(s, q, { t: .8, cut: s.cut, bottom: foot - .3, top: E, innerFace: !s.hollow })
    if (s.hollow) for (let i = 0; i < 4; i++) { const n = offset(q, -.8), m = planeMap(n[(i + 1) % 4], n[i]), L = d(q[i], q[(i + 1) % 4]); s.panel(wall, m, 0, m.length, foot - .5, E, { foot, top: E + .4, openings: (openings[i] ?? []).map(o => ({ ...o, u: L - .8 - o.u, depth: .3, back: null, trim: false, lights: 1, transom: 0 })) }); if (i % 2 && !battlement) s.tri(wall, [m(-.7, E), m(m.length + .7, E), m(m.length / 2, ridge - .05)], [[0, E], [L, E], [L / 2, ridge]], [[3, 1], [3, 1], [6, 1]], m.normal()) }
  }
  if (s.roofless) return { outline: q, ridge, eaves: E }
  plane(q[0], q[1], R0, R1, w0, w1); plane(q[2], q[3], R1, R0, w1, w0)
  const rm = planeMap(R0, R1); if (!battlement && roof !== 'thatch') s.extrude(trim, rm, -v, rm.length + v, [[-.2, ridge - .02], [-.03, ridge + .2], [.03, ridge + .2], [.2, ridge - .02]])
  if (parapetGables) for (const i of [1, 3]) { const m = planeMap(q[i], q[(i + 1) % 4]), L = m.length; s.bar(trim, m, [-.25, E - .05], [L / 2, ridge + .32], .3, -.12, .32); s.bar(trim, m, [L / 2, ridge + .32], [L + .25, E - .05], .3, -.12, .32); s.box(trim, m, -.3, .25, E - .35, E + .05, -.14, .34); s.box(trim, m, L - .25, L + .3, E - .35, E + .05, -.14, .34) }
  for (const c of chimneys) { const m = planeMap(R0, R1), u = c.at * m.length, w = c.w ?? .55, h = ridge + (c.h ?? 1.2), dd = c.d ?? 0; s.box(c.mat ?? wall, m, u - w, u + w, foot, h, dd - .4, dd + .4, { foot, top: h }); s.box(trim, m, u - w - .08, u + w + .08, h - .12, h + .05, dd - .48, dd + .48); s.box('void', m, u - w + .15, u + w - .15, h + .02, h + .06, dd - .22, dd + .22) }
  return { outline: q, ridge, eaves: E }
}
