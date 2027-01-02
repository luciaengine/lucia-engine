import { counts, measures } from '../limits.js'
// Gothic parts for whole buildings: tracery windows, parapets, pinnacles, buttresses, portals, oriels. They draw into a FacadeMesh.
// Fronts are Frames: s from left to right seen from outside, y up, d out of the wall. Metres.
import { Matrix4, Vector3 } from 'three'
import { Frame } from '../facade/mesh.js'
import { arc, foil, ogeeArch, pointedArch, trefoilArch } from '../facade/arches.js'
import { openingOutline } from '../facade/ornament.js'
import { colonnette, hoodMould } from '../facade/gothic.js'
import { bend, copingProfile, crockets, leafFinial, leafRings, stringProfile } from './carving.js'

const local = new Frame([0, 0], [1, 0])
const tau = Math.PI * 2, heads = { pointed: pointedArch, ogee: ogeeArch, trefoil: trefoilArch }
const lerp = (a, b, t) => a + (b - a) * t

/** Plans are listed so that every side looks outwards: south side first, west to east (z = south). */
export const rect = (x0, z0, x1, z1) => [[x0, z1], [x1, z1], [x1, z0], [x0, z0]]
/** Regular polygon, `half` across flats. Side 0 faces south, then anticlockwise seen from above (south-east, east, ...). */
export const ngon = (cx, cz, half, n = 8, turn = 0) => {
  counts({ n }, 3, 4096); measures({ half, turn })
  return Array.from({ length: n }, (_, i) => {
    const a = Math.PI / 2 + Math.PI / n - i * tau / n + turn, r = half / Math.cos(Math.PI / n)
    return [cx + r * Math.cos(a), cz + r * Math.sin(a)]
  })
}
export const sides = plan => plan.map((p, i) => new Frame(p, plan[(i + 1) % plan.length]))
/** The same plan moved outwards by d (mitred). */
export const offset = (plan, d) => plan.map((p, i) => {
  const n = plan.length, dir = (a, b) => { const l = Math.hypot(b[0] - a[0], b[1] - a[1]); return [(b[0] - a[0]) / l, (b[1] - a[1]) / l] }
  const u = dir(plan[(i + n - 1) % n], p), w = dir(p, plan[(i + 1) % n]), a = [-u[1], u[0]], b = [-w[1], w[0]], k = 1 + a[0] * b[0] + a[1] * b[1]
  return [p[0] + d * (a[0] + b[0]) / k, p[1] + d * (a[1] + b[1]) / k]
})

/** Side profile [[d, y], ...] pushed along the front from s0 to s1. */
export function prism(mesh, f, s0, s1, profile, zone = 'stone', { edge = 0 } = {}) {
  let p = f.at(s0, 0, 0), ux = f.ux, uz = f.uz
  if (f.axes) { // a straight block on a curved front stands on the tangent at its middle
    const s = (s0 + s1) / 2, m = f.at(s, 0, 0), half = (s1 - s0) / 2
    ;[ux, uz] = f.axes(s); p = m.set(m.x - ux * half, m.y, m.z - uz * half)
  }
  const g = new Frame([p.x, p.z], [p.x - uz, p.z + ux], f.y)
  mesh.slab(g, profile, -(s1 - s0), 0, zone, { back: true, edge, backEdge: edge, turned: true })
}

/** Horizontal slab over a plan. `up` false turns it into a ceiling. */
export function floor(mesh, plan, y, zone, { up = true, holes = [] } = {}) {
  const v = o => o.map(([x, z]) => new Vector3(x, y, z)), turn = o => up ? v(o) : v([...o].reverse())
  mesh.polygon(turn(plan), zone, holes.map(turn))
}

/** Wall face with openings, each an openingOutline() description. */
export function wall(mesh, f, y0, y1, openings = [], { zone = 'stone', s0 = 0, s1 = f.length, reveal = .3, outline, d = 0, revealZone = zone } = {}) {
  mesh.face(f, outline ?? [[s0, y0], [s1, y0], [s1, y1], [s0, y1]], zone, { d, holes: openings.map(o => openingOutline(o)), reveal, revealZone })
}

const segDist = (p, a, b) => {
  const dx = b[0] - a[0], dy = b[1] - a[1], t = Math.min(1, Math.max(0, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / (dx * dx + dy * dy || 1)))
  return Math.hypot(p[0] - a[0] - dx * t, p[1] - a[1] - dy * t)
}
const toOutline = (p, o, closed = true) => { let best = Infinity; for (let i = 0; i < o.length - (closed ? 0 : 1); i++) best = Math.min(best, segDist(p, o[i], o[(i + 1) % o.length])); return best }
const headAt = (o, x) => {
  if (o.head === 'round' || o.head === 'segment') { // the same arcs as openingOutline
    const rise = o.rise ?? o.w * .18, R = o.head === 'round' ? o.w / 2 : (o.w * o.w / 4 + rise * rise) / (2 * rise)
    return o.y + o.h - R + Math.sqrt(Math.max(0, R * R - x * x))
  }
  if (!heads[o.head]) return o.y + o.h
  const rise = o.rise ?? o.w * .87, pts = heads[o.head](o.w / 2, rise)
  for (let i = 1; i < pts.length; i++) if (pts[i][0] >= x) { const [a, b] = [pts[i - 1], pts[i]]; return o.y + o.h - rise + lerp(a[1], b[1], (x - a[0]) / (b[0] - a[0] || 1)) }
  return o.y + o.h - rise
}

/**
 * Stone window grid for an opening: lights with cusped or plain heads, transoms and foils that fill the head.
 * `transoms` are heights above the sill as shares of the opening. `foils` is true, false or 'packed' for
 * a head filled with small foils. Glass goes to the zones `glass` and, seen from the room, `inside`.
 * Returns the lights as { col, row, cols, rows, s0, s1, y0, y1 } and the foils as [s, y, radius], ready for glaze().
 */
export function traceryWindow(mesh, f, o, { lights = 2, transoms = [], bar = Math.min(.16, o.w * .09), depth = .18, d = -.3, zone = 'stone', glass = 'glass', inside = null, light = 'trefoil', foils = true, bead = true } = {}) {
  counts({ lights }, 1, 256)
  measures({ bar, depth, d })
  const outline = openingOutline(o), pointed = !!heads[o.head], rise = pointed ? (o.rise ?? o.w * .87) : 0, spring = o.y + o.h - rise
  const lw = (o.w - bar * (lights + 1)) / lights, holes = [], arches = [], grid = []
  for (let i = 0; i < lights; i++) {
    const c = -o.w / 2 + bar + lw / 2 + i * (lw + bar), lr = Math.min(lw * (light === 'trefoil' ? 1 : .8), o.h * .3)
    // the light must stay clear of the main arch at both shoulders and at the crown
    let ls = pointed ? spring + rise * (lights > 2 ? .12 : 0) - lr * .35 : o.y + o.h - bar * .7 - lr
    if (pointed) for (const [x, y] of heads[light](lw / 2, lr)) ls = Math.min(ls, headAt(o, c + x) - bar * .75 - y)
    else if (o.head === 'round' || o.head === 'segment') for (const [x, y] of heads[light](lw / 2, lr)) ls = Math.min(ls, headAt(o, c + x) - bar * .7 - y)
    const cuts = [o.y + bar * .6, ...transoms.map(t => o.y + o.h * t), null]
    for (let k = 0; k < cuts.length - 1; k++) {
      const a = o.s + c - lw / 2, b = o.s + c + lw / 2, y0 = cuts[k] + (k ? bar * .4 : 0)
      grid.push({ col: i, row: k, cols: lights, rows: cuts.length - 1, s0: a, s1: b, y0, y1: cuts[k + 1] === null ? ls + lr : cuts[k + 1] - bar * .4 })
      if (cuts[k + 1] !== null) { holes.push([[a, y0], [b, y0], [b, cuts[k + 1] - bar * .4], [a, cuts[k + 1] - bar * .4]]); continue }
      const h = heads[light](lw / 2, lr).map(([x, y]) => [o.s + c + x, ls + y])
      arches.push(h); holes.push([[a, y0], [b, y0], ...[...h].reverse()])
    }
  }
  const eyes = []
  if (pointed && foils) {
    const tops = arches.map(a => Math.max(...a.map(p => p[1])))
    const place = (x, y0, y1) => {
      let best = null
      for (let k = 0; k <= 24; k++) {
        const p = [x, lerp(y0, y1, k / 24)], r = Math.min(toOutline(p, outline), ...arches.map(a => toOutline(p, a, false)), ...eyes.map(e => Math.hypot(p[0] - e[0], p[1] - e[1]) - e[2])) - bar * .55
        if (r > (best?.[2] ?? 0)) best = [...p, r]
      }
      if (best && best[2] > bar * .5) { eyes.push(best); holes.push(foil(best[0], best[1], best[2], { n: 10, lobe: .52 })) }
    }
    const crown = o.y + o.h
    if (foils === 'packed') {
      // largest free circle first, mirrored about the axis, until only slivers are left
      const base = Math.min(...arches.map(a => a[0][1])), nx = 9, ny = 16
      for (let round = 0; round < 7; round++) {
        let best = null
        for (let i = 0; i <= nx; i++) for (let k = 0; k <= ny; k++) {
          const dx = o.w / 2 * i / nx, p = [o.s + dx, lerp(base, crown, k / ny)]
          if (p[1] > headAt(o, dx) || arches.some(a => p[0] > a[0][0] && p[0] < a.at(-1)[0] && p[1] < a[0][1] + .02)) continue
          let r = Math.min(toOutline(p, outline), ...arches.map(a => toOutline(p, a, false)), ...eyes.map(e => Math.hypot(p[0] - e[0], p[1] - e[1]) - e[2])) - bar * .42
          if (dx > 0) r = Math.min(r, dx - bar * .25)
          if (arches.some(a => { const [l, q] = [a[0][0], a.at(-1)[0]]; if (p[0] < l || p[0] > q) return false; const j = a.findIndex(v => v[0] >= p[0]); return p[1] < a[Math.max(j, 0)][1] })) continue
          if (r > (best?.[2] ?? 0)) best = [...p, r, dx]
        }
        if (!best || best[2] < bar * .5) break
        for (const x of best[3] ? [o.s + best[3], o.s - best[3]] : [o.s]) { eyes.push([x, best[1], best[2]]); holes.push(foil(x, best[1], best[2], { n: 9, count: best[2] > bar * 1.6 ? 4 : 3, lobe: .54 })) }
      }
    } else if (lights === 2) place(o.s, spring - rise * .2, crown)
    else if (lights > 2) {
      for (let i = 1; i < lights; i++) place(o.s - o.w / 2 + bar / 2 + i * (lw + bar), Math.min(...tops) - .2, crown)
      place(o.s, Math.max(...tops), crown)
    }
  }
  const c = bar * .15, hollow = [[c, 0], [c * .82, depth * .05], [c * .45, depth * .16], [c * .16, depth * .26], [0, depth * .34]]
  mesh.slab(f, outline, d - depth, d, zone, { holes, back: true, holeEdge: hollow })
  if (bead) {
    // a roll along the middle of the bars: up the mullions, over the lights and round the foils
    const roll = q => bend(0, d - q * .25, q, 194, -14, 8), t = bar * .15, foot = o.y + bar * .6
    for (const a of arches) {
      const [l, e] = [a[0], a.at(-1)], half = (e[0] - l[0]) / 2 + bar / 2, up = Math.max(...a.map(q => q[1])) - l[1] + bar * .42, mid = (l[0] + e[0]) / 2
      const path = heads.pointed(half, up).map(([x, y]) => [mid + x, pointed ? Math.min(l[1] + y, Math.max(l[1], headAt(o, mid + x - o.s) - bar * .3)) : l[1] + y])
      mesh.strip(f, [[path[0][0], foot], ...path, [path.at(-1)[0], foot]], roll(t), zone, { crease: 50 })
    }
    for (const q of transoms) mesh.strip(f, [[o.s - o.w / 2 + bar * .4, o.y + o.h * q], [o.s + o.w / 2 - bar * .4, o.y + o.h * q]], roll(t * .9), zone, { crease: 50 })
    for (const [x, y, q] of eyes) mesh.strip(f, arc(x, y, q + bar * .24, 0, tau, 40).slice(0, -1), roll(t * .62), zone, { closed: true, crease: 50 })
  }
  mesh.face(f, outline, glass, { d: d - depth * .5 })
  if (inside) mesh.polygon([...outline].reverse().map(([s, y]) => f.at(s, y, d - depth * .55)), inside)
  return { lights: grid, eyes }
}

/** Opening with its window, sill, moulded inner order and hood. */
export function window(mesh, f, o, { hood = true, sill = true, zone = 'stone', order = true, label = false, returns = 0, d = -.3, ...rest } = {}) {
  measures({ returns, d })
  const grid = traceryWindow(mesh, f, o, { d, zone, ...rest })
  const k = Math.min(.16, o.w * .1)
  if (order) {
    // from the glass outwards: fillet, roll, deep hollow, small roll on the arris
    const r = openingOutline(o), q = k * .2, line = [[-k * .8, d * .8], [-k * .8, d * .62], ...bend(-k * .62, d * .5, q, 200, 20, 9), ...bend(-k * .05, d * .42, k * .36, 185, 100, 6).map(([x, y]) => [x, Math.min(y, -k * .16)]), [-k * .12, -k * .14], ...bend(k * .05, -k * .02, k * .16, 200, 0, 9), [k * .3, 0]]
    mesh.strip(f, [r[1], ...r.slice(2), r[0]].reverse(), line, zone, { caps: false, crease: 50 })
  }
  if (hood && heads[o.head]) {
    hoodMould(mesh, f, o, { width: k * 1.1, depth: k, gap: k * .45, drop: k * 1.6, returns, zone })
  } else if (label) labelMould(mesh, f, o, { zone })
  if (sill) prism(mesh, f, o.s - o.w / 2 - k, o.s + o.w / 2 + k, [[-.02, o.y - .17], [.03, o.y - .17], [.045, o.y - .155], [.06, o.y - .17], ...bend(.085, o.y - .125, .035, -80, 75, 8), [-.02, o.y + .03]], zone, { edge: .012 })
  return grid
}

/** Square hood over a flat head, with short returns. */
export function labelMould(mesh, f, o, { zone = 'stone', width = .1, depth = .09, drop = .3 } = {}) {
  const a = o.s - o.w / 2 - width, b = o.s + o.w / 2 + width, t = o.y + o.h + width
  mesh.strip(f, [[a - .12, t - drop], [a, t - drop], [a, t], [b, t], [b, t - drop], [b + .12, t - drop]], [[-width / 2, 0], ...bend(-width * .5, depth * .62, width * .42, -90, 0, 6).map(([x, y]) => [x, y]), ...bend(width * .14, depth * .66, depth * .34, 150, 0, 9), [width * .5, depth * .5], [width / 2, 0]], zone, { crease: 50 })
}

/** Embattled parapet along a front: solid wall, coped merlons, optional string at its foot. */
export function battlement(mesh, f, s0, s1, y, { solid = .45, merlon = .55, width = .62, gap = .45, thickness = .32, d = 0, zone = 'stone', string = true, pierced = false } = {}) {
  measures({ solid, merlon, width, gap, thickness, d })
  measures({ pitch: width + gap }, .001, 100000)
  const L = s1 - s0, n = Math.max(2, Math.round((L + gap) / (width + gap))), k = L / (n * width + (n - 1) * gap), w = width * k, g = gap * k, top = y + solid, cap = .1, out = .05, arrisWidth = .014
  const coping = (m, a, b, h) => prism(m, local, a, b, copingProfile(thickness, cap * 1.5, out).map(([x, y]) => [x, y + h]), zone, { edge: a === -g / 2 ? 0 : .012 })
  mesh.box(f, s0, s1, y, top, d - thickness, d, zone)
  if (string) mesh.run([f.at(s0, 0, d), f.at(s1, 0, d)].map(p => [p.x, p.z]), stringProfile(.13), zone, { y: f.y + y })
  mesh.repeat(['merlon', w.toFixed(3), merlon, thickness, zone, pierced].join(), m => {
    const o = [[-w / 2, 0], [w / 2, 0], [w / 2, merlon - cap], [-w / 2, merlon - cap]]
    m.slab(local, o, -thickness, 0, zone, { back: true, edge: arrisWidth, holeEdge: pierced ? [[.03, 0], [0, .045]] : 0, holes: pierced ? [openingOutline({ s: 0, y: .06, w: w * .36, h: merlon * .66, head: 'pointed' })] : [] })
    coping(m, -w / 2 - .03, w / 2 + .03, merlon - cap)
  }, f.matrix(s0 + w / 2, top, d))
  for (let i = 1; i < n; i++) {
    const s = s0 + w / 2 + i * (w + g)
    mesh.repeat(['merlon', w.toFixed(3), merlon, thickness, zone, pierced].join(), () => {}, f.matrix(s, top, d))
    mesh.repeat(['crenel', g.toFixed(3), thickness, zone].join(), m => coping(m, -g / 2, g / 2, 0), f.matrix(s - (w + g) / 2, top, d))
  }
}
/** Battlement around a closed plan, with one string all round. */
export function crown(mesh, plan, y, options = {}) {
  const { zone = 'stone', d = 0, profile = stringProfile(.17) } = options
  measures({ d })
  const line = d ? offset(plan, d) : plan
  if (options.string !== false) mesh.run(line, profile, zone, { closed: true, y })
  for (const f of sides(line)) battlement(mesh, f, 0, f.length, y, { ...options, d: 0, string: false })
}
/** Moulding around a closed plan. */
export const band = (mesh, plan, y, { depth = .12, height = .26, zone = 'stone' } = {}) =>
  mesh.run(plan, stringProfile(depth, { hollow: height * .45, weather: height * .3 }).map(([q, h], i, a) => [q, h - a[0][1]]), zone, { closed: true, y })
/** Chamfered base course around a plan. */
export const plinth = (mesh, plan, y, { depth = .16, height = .8, zone = 'stone', closed = true } = {}) =>
  mesh.run(plan, [[depth, 0], [depth, height * .74], ...bend(depth - .03, height * .74 + .01, .03, 0, 60, 4), [depth * .42, height * .86], [depth * .42, height * .89], [0, height]], zone, { closed, y })

/** Parapet that climbs a gable from (s0, y0) to (s1, y1), with upright merlons. */
export function rake(mesh, f, [s0, y0], [s1, y1], { solid = .3, merlon = .5, pitch = 1, share = .55, thickness = .3, d = 0, zone = 'stone', back = .4 } = {}) {
  measures({ solid, merlon, share, thickness, d, back })
  measures({ pitch }, .001, 100000)
  const n = Math.max(1, Math.round(Math.abs(s1 - s0) / pitch)), at = t => [lerp(s0, s1, t), lerp(y0, y1, t)], top = []
  for (let i = 0; i < n; i++) {
    const a = at((i + (1 - share) / 2) / n), b = at((i + (1 + share) / 2) / n)
    top.push([a[0], a[1] + solid], [a[0], a[1] + solid + merlon], [b[0], b[1] + solid + merlon], [b[0], b[1] + solid])
  }
  const e = at(1), o = [[s0, y0 - back], [e[0], e[1] - back], [e[0], e[1] + solid], ...top.reverse(), [s0, y0 + solid]]
  mesh.slab(f, o, d - thickness, d, zone, { back: true, edge: .014 })
  mesh.strip(f, [[s0, y0], [s1, y1]].sort((p, q) => p[0] - q[0]), stringProfile(.14).map(([x, h]) => [h, d + x]), zone, { crease: 40 })
  for (let i = 0; i <= n; i++) { const [a, b] = [Math.max(0, (i - .5 + share / 2) / n), Math.min(1, (i + .5 - share / 2) / n)], q = [at(a), at(b)].map(([x, y]) => [x, y + solid]).sort((p, q) => p[0] - q[0]); if (b - a > 1e-3) mesh.strip(f, q, copingProfile(thickness, .12, .04).map(([x, h]) => [h - .04, d + x]), zone, { crease: 40 }) }
  for (let i = 0; i < top.length; i += 4) mesh.strip(f, [top[i + 2], top[i + 1]].sort((p, q) => p[0] - q[0]), copingProfile(thickness, .15, .05).map(([x, h]) => [h - .05, d + x]), zone, { caps: true, crease: 40 })
}

/** Square crocketed pinnacle with gablets, base at y = 0. Instanced; `turn` rotates it on plan. */
export function pinnacle(mesh, [x, y, z], { size = .6, shaft = 2, spire = 3, crocket = size * .26, rows = Math.round(spire / (crocket * 2.4)), turn = 0, zone = 'stone', carving = zone, panels = true, sides: count = 4 } = {}) {
  measures({ size, shaft, spire, crocket, turn })
  counts({ rows }, 0, 256)
  counts({ sides: count }, 3, 128)
  const key = ['pinnacle', size, shaft, spire, crocket, rows, zone, carving, panels, count].join()
  mesh.repeat(key, m => {
    const half = size / 2, plan = count === 4 ? rect(-half, -half, half, half) : ngon(0, 0, half, count), R = half / Math.cos(Math.PI / count)
    const t = Math.PI / count, side = sides(plan)
    for (const f of side) {
      const w = f.length
      const hole = panels && shaft > size * 1.4 ? [openingOutline({ s: w / 2, y: shaft * .1, w: w * .52, h: shaft * .82, head: 'trefoil' })] : []
      m.slab(f, [[0, 0], [w, 0], [w, shaft], [0, shaft]], -size * .12, 0, zone, { holes: hole, holeEdge: [[size * .06, 0], [size * .035, size * .012], [size * .012, size * .04], [0, size * .08]] })
      if (hole.length) m.face(f, hole[0], zone, { d: -size * .115 })
      const g = size * .75
      m.slab(f, [[-.04 * size, shaft], [w + .04 * size, shaft], [w / 2, shaft + g]], -size * .3, size * .07, zone)
      m.strip(f, [[-.1 * size, shaft - .06 * size], [w / 2, shaft + g], [w + .1 * size, shaft - .06 * size]], stringProfile(.16 * size, { hollow: .09 * size, weather: .06 * size }).map(([x, h]) => [h, x]), zone, { crease: 45 })
      { const q = f.at(w / 2, shaft + g * 1.02, size * .04); leafFinial(m, [q.x, q.y, q.z], size * .5, carving) }
    }
    m.run(plan, [[0, 0], [size * .09, 0], [size * .09, size * .1], ...bend(size * .06, size * .15, size * .045, -60, 90, 8), [0, size * .26]], zone, { closed: true })
    m.lathe([0, 0, 0], [[R * .92, shaft], [R * .8, shaft + size * .3], [R * .09, shaft + spire * .9], [R * .09, shaft + spire * .92]], zone, { sides: count, turn: t })
    for (let i = 0; i < count; i++) {
      const a = t + i * 2 * t, c = Math.sin(a), s = Math.cos(a), g = new Frame([0, 0], [c, s])
      // a roll runs up every arris of the spire, the leaves grow out of it
      const edge = [[R * .8, shaft + size * .3], [R * .09, shaft + spire * .9]].map(([r, h]) => bend(0, 0, size * .045, 0, 360, 10).slice(0, -1).map(([p, q]) => g.at(r + p, h, q))); m.loft(edge, zone, { closed: true, crease: 60 })
      for (let k = 0; k < rows; k++) {
        const u = (k + .8) / (rows + .7), r = lerp(R * .8, R * .09, u), h = lerp(shaft + size * .3, shaft + spire * .9, u), q = crocket * lerp(1.1, .75, u)
        m.loft(leafRings(q, { across: 18 }).map(o => o.map(p => g.at(r + p.y, h + p.x, -p.z))), carving, { closed: true, crease: 75, caps: true })
      }
    }
    leafFinial(m, [0, shaft + spire * .86, 0], spire * .2, carving)
  }, new Matrix4().makeRotationY(turn).setPosition(x, y, z))
}

/** Stepped buttress. `stages` lists [top height, projection] from the ground up; weatherings slope to the next stage. */
export function buttress(mesh, f, s, width, y0, stages, { zone = 'stone', slope = 1.5, back = -.1, gablet = false, flat = false, carving = zone } = {}) {
  measures({ width, slope, back })
  const o = [[back, y0]]
  stages.forEach(([y, d], i) => { o.push([d, i ? o.at(-1)[1] : y0]); o.at(-1)[1] = i ? stages[i - 1][0] + (stages[i - 1][1] - d) * slope : y0; o.push([d, y]) })
  const [y, d] = stages.at(-1); o.push([back, flat ? y : y + (d - back) * slope])
  prism(mesh, f, s - width / 2, s + width / 2, o, zone, { edge: .02 })
  stages.forEach(([h, p]) => { const q = stringProfile(.1, { hollow: .1, weather: .04 }); mesh.run([[-width / 2, back], [-width / 2, p], [width / 2, p], [width / 2, back]].map(([x, d]) => { const v = f.at(s + x, 0, d); return [v.x, v.z] }), q, zone, { y: f.y + h }) })
  if (gablet) for (const [h, p] of stages.slice(0, -1)) {
    mesh.strip(f.out(p), [[s - width / 2 - .09, h], [s, h + width * 1.16], [s + width / 2 + .09, h]], stringProfile(.09, { hollow: .06, weather: .04 }).map(([x, y]) => [y, .05 + x]), zone, { crease: 45 })
    const g = f.out(p); mesh.slab(g, [[s - width / 2 - .05, h], [s + width / 2 + .05, h], [s, h + width * 1.1]], -.4, .06, zone); crockets(mesh, g, [[s - width / 2, h], [s, h + width * 1.1]], { size: .13, zone: carving, d: -.05 }); crockets(mesh, g, [[s + width / 2, h], [s, h + width * 1.1]], { size: .13, zone: carving, d: -.05 })
    const q = g.at(s, h + width * 1.05, -.05); leafFinial(mesh, [q.x, q.y, q.z], width * .7, carving)
  }
}

/** Row of tall blind panels with cusped heads between slim shafts. `loop` adds a slit in each panel. */
export function blindPanels(mesh, f, s0, s1, y0, y1, { count = 5, bar = .14, depth = .14, zone = 'stone', head = 'trefoil', loops = [], loop = null, field = zone, d = 0, glass = 'dark' } = {}) {
  counts({ count }, 1, 256)
  measures({ bar, depth, d })
  const p = (s1 - s0) / count, w = p - bar, r = Math.min(w, (y1 - y0) * .4), holes = []
  for (let i = 0; i < count; i++) holes.push(openingOutline({ s: s0 + p * (i + .5), y: y0 + bar, w, h: y1 - y0 - bar * 2.2, head, rise: r }))
  const c = Math.min(bar * .3, depth * .4); mesh.slab(f, [[s0, y0], [s1, y0], [s1, y1], [s0, y1]], d, d + depth, zone, { holes, holeEdge: [[c, 0], [c * .8, depth * .08], [c * .4, depth * .28], [c * .12, depth * .5], [0, depth * .62]] })
  if (field !== zone) for (const hole of holes) mesh.face(f, hole, field, { d })
  if (loop) for (const i of loops) {
    const q = { s: s0 + p * (i + .5), y: loop.y, w: Math.min(loop.w, w * .8), h: loop.h, head: loop.head ?? 'pointed' }
    mesh.face(f, openingOutline(q), glass, { d: d + .012 })
    mesh.strip(f, (o => [o[1], ...o.slice(2), o[0]].reverse())(openingOutline(q)), [[-.05, d], ...bend(-.01, d + .02, .035, 170, 10, 8), [.03, d]], zone, { caps: false, crease: 50 })
  }
}

/**
 * Splayed portal: a pointed doorway set back through moulded orders. Every order has a shaft with a leaf capital on a tall
 * foot, two slim rolls beside it that run on round the arch, and a full roll over the capital. `foot` is the height of the pedestals.
 */
export function portal(mesh, f, o, { orders = 5, step = .28, depth = .3, zone = 'stone', shaft = .07, foot = o.h * .07, carving = zone } = {}) {
  counts({ orders }, 1, 256)
  measures({ step, depth, shaft, foot })
  let k = { ...o }; const turn = Math.atan2(-f.uz, f.ux)
  for (let i = 0; i < orders; i++) {
    const rise = k.rise ?? k.w * .87, n = { ...k, w: k.w - 2 * step, h: k.h - step, rise: rise - step }, d = -i * depth, back = d - depth * .55, spring = k.y + k.h - rise
    const lift = p => p.map(([s, y]) => [s, Math.max(y, o.y)]), round = q => (r => [...r.slice(1), r[0]].reverse())(openingOutline(q)), slim = shaft * .42
    mesh.slab(f, [...lift(round(k)), ...lift(round(n)).reverse()], d - depth, back, zone, { edge: .02 })
    // the side of the order: a hollow between two arrises
    mesh.loft(round(k).map(([s, y]) => { const e = s < o.s ? 1 : -1, q = y > spring ? Math.atan2(y - spring, Math.abs(s - o.s)) : 0; return [[0, back], ...bend(0, (back + d) / 2, depth * .16, -75, 75, 8).map(([p, t]) => [-p * .55, t]), [0, d]].map(([p, t]) => f.at(s + e * p * Math.cos(q), y - p * Math.sin(q), t)) }), zone, { crease: 45 })
    const inset = t => ({ ...k, w: k.w - 2 * t, h: k.h - t, rise: rise - t }), mid = step * .47
    for (const t of [mid - shaft * 1.5, mid + shaft * 1.5]) mesh.strip(f, round(inset(t)), bend(0, back + slim * .4, slim, -25, 205, 9).reverse(), zone, { caps: false, crease: 50 })
    const arch = round(inset(mid)).slice(1, -1), rolls = [[-shaft * 1.02, back], ...bend(0, back + shaft * .75, shaft * 1.02, 215, 100, 9), [-shaft * .12, back + shaft * 1.92], [shaft * .12, back + shaft * 1.92], ...bend(0, back + shaft * .75, shaft * 1.02, 80, -35, 9), [shaft * 1.02, back]]
    mesh.strip(f, arch, rolls, zone, { caps: false, crease: 40 })
    for (const e of [-1, 1]) {
      const p = f.at(o.s + e * (k.w / 2 - mid), o.y, back + shaft * .75), q = shaft * 1.75, at = [p.x, p.y, p.z]
      mesh.lathe(at, [[q, 0], [q, foot * .8], ...bend(q * .84, foot * .8, q * .16, 0, 80, 5), [q * .78, foot * .94], [q * .78, foot], [0, foot]], zone, { sides: 8, turn: turn + Math.PI / 8 })
      colonnette(mesh, new Vector3(p.x, p.y + foot, p.z), { height: spring - o.y - foot + .01, radius: shaft, capital: shaft * 4.4, base: shaft * 2.6, leaves: 8, turn, zone: carving })
    }
    k = n
  }
  return { ...k, d: -orders * depth }
}

/** Bay window on a polygonal plan with a corbelled foot. `plan` runs left to right, starting and ending on the wall. */
export function oriel(mesh, plan, y0, y1, { corbel = 1.2, windows = null, parapet = .7, zone = 'stone', reach = .15, roof = 'lead', crownOptions = {} } = {}) {
  measures({ corbel, parapet, reach })
  const n = plan.length, a = plan[0], b = plan[n - 1], fs = plan.slice(0, -1).map((p, i) => new Frame(p, plan[i + 1]))
  const mid = [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2]
  fs.forEach((f, i) => { const w = windows?.(i, f) ?? []; wall(mesh, f, y0, y1, w.map(q => q.o), { zone, reveal: .16 }); for (const q of w) window(mesh, f, q.o, { d: -.14, depth: .1, hood: false, sill: false, zone, ...q }) })
  mesh.run(plan, [[0, -.25], [.06, -.2], [.12, -.06], [.12, .05], [0, .12]], zone, { y: y0 })
  mesh.run(plan, [[0, -.1], [.05, -.06], [.12, .04], [.12, .1], [0, .18]], zone, { y: y1 })
  // foot: shrinks towards the wall in a hollow curve with ribs
  const steps = 9
  mesh.loft(plan.map(([x, z]) => Array.from({ length: steps + 1 }, (_, i) => { const t = i / steps, k = lerp(reach, 1, 1 - Math.sqrt(Math.max(0, 1 - t * t))); return new Vector3(lerp(mid[0], x, k), y0 - corbel * (1 - t) - .2, lerp(mid[1], z, k)) })), zone, { crease: 30 })
  if (parapet) fs.forEach(f => battlement(mesh, f, 0, f.length, y1 + .05, { solid: parapet * .5, merlon: parapet * .5, width: .4, gap: .26, thickness: .16, string: false, zone, ...crownOptions }))
  floor(mesh, [...plan], y1 + .1, roof)
}

/**
 * Ogee crocketed hood with finial over a pointed opening. Its feet rest on corbels, or turn outwards when `returns` is a length.
 * `eye` cuts a trefoil into the field under the tip.
 */
export function ogeeHood(mesh, f, o, { grow = .35, lift = 2, width = .26, depth = .3, crocket = .34, finial = 1.7, d = 0, zone = 'stone', field = true, returns = 0, eye = true, carving = zone } = {}) {
  measures({ grow, lift, width, depth, crocket, finial, d, returns })
  const rise = (o.rise ?? o.w * .87), k = { ...o, head: 'ogee', w: o.w + 2 * grow, rise: rise + lift, h: o.h + lift }, spring = o.y + o.h - rise, w = width, D = depth
  const curve = heads.ogee(k.w / 2, k.rise, { turn: .62 }).map(([x, y]) => [o.s + x, spring + y]), [a, b] = [curve[0], curve.at(-1)]
  // hollow below, roll with a fillet in front, second small roll, weathered back
  const line = [[-w / 2, 0], [-w / 2, D * .3], ...bend(-w * .5, D * .74, w * .26, -80, 0, 7).map(([x, y]) => [x, y - D * .06]), ...bend(-w * .06, D * .78, D * .22, 170, 60, 9), ...bend(w * .2, D * .66, D * .16, 120, 0, 8), [w * .4, D * .5], [w / 2, D * .4], [w / 2, 0]].map(([x, y]) => [x, d + y])
  mesh.strip(f, returns ? [[a[0] - returns, a[1]], ...curve, [b[0] + returns, b[1]]] : curve, line, zone, { crease: 48 })
  if (field) {
    const inner = pointedArch(o.w / 2, rise).map(([x, y]) => [o.s + x, spring + y]), y0 = spring + rise, y1 = spring + k.rise, holes = []
    if (eye) {
      let best = [0, 0]; for (let i = 1; i < 30; i++) { const p = [o.s, lerp(y0, y1, i / 30)], q = Math.min(toOutline(p, inner, false), toOutline(p, curve, false) - w * .55); if (q > best[1]) best = [p[1], q] }
      if (best[1] > w * .3) holes.push(foil(o.s, best[0], best[1] * .86, { count: 3, n: 12, lobe: .54 }))
    }
    mesh.slab(f, [...curve, ...inner.reverse()], d, d + .06, zone, { holes, holeEdge: .015 })
  }
  const half = curve.length >> 1
  crockets(mesh, f, curve.slice(0, half + 1), { size: crocket, d: d + depth * .5, zone: carving, pitch: crocket * 1.8 })
  crockets(mesh, f, curve.slice(half).reverse(), { size: crocket, d: d + depth * .5, zone: carving, pitch: crocket * 1.8 })
  const p = f.at(o.s, spring + k.rise - .1, d + depth * .5); leafFinial(mesh, [p.x, p.y, p.z], finial, carving)
  if (!returns) for (const s of [a, b]) { const q = f.at(s[0], s[1] - .35, d + .12); mesh.lathe([q.x, q.y, q.z], [[.02, 0], [.05, .03], ...bend(.05, .17, .13, -70, 10, 6), [.2, .25], ...bend(.21, .3, .035, -90, 90, 8), [.24, .36], [.24, .42], [0, .42]], carving, { sides: 24 }) }
}
