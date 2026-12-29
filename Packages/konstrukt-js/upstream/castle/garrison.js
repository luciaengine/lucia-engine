import { wagon, woodpile } from './stores.js'
import { districts, garden } from './districts.js'
import { tree } from './avenue.js'
import { planeMap, roundMap } from './stonework.js'
import { ridgedHouse, ring } from './parts.js'
import { point } from './star-plan.js'
import { rng } from './textures.js'

// Use the normal to the gate front as the main street. Keep the cross
// streets within an inscribed circle, leaving room for the wagon ramps.
function survey({ tips, inner, fronts }) {
  const gate = planeMap(...fronts[0].curtain), mid = gate.length / 2
  const origin = point(gate, mid, 0), [nx, , nz] = gate.normal()
  const depth = tips.reduce((sum, [x, z]) => sum + (origin[0] - x) * nx + (origin[1] - z) * nz, 0) / tips.length
  const centre = point(gate, mid, depth)
  let radius = Infinity
  for (let i = 0; i < inner.length; i++) {
    const m = planeMap(inner[i], inner[(i + 1) % inner.length]), [tx, , tz] = m.tangent()
    const dx = centre[0] - inner[i][0], dz = centre[1] - inner[i][1]
    const t = Math.max(0, Math.min(m.length, dx * tx + dz * tz))
    radius = Math.min(radius, Math.hypot(dx - t * tx, dz - t * tz))
  }
  const scale = Math.min(1.38, (radius - 40) / 125)
  const p = (x, z) => point(gate, mid + x * scale, depth + z * scale)
  return { p, scale, depth, centre }
}

export function building(s, quad, type, random, full, far) {
  const church = type === 'chapel', store = type === 'magazine', home = type === 'house'
  const hall = type === 'command', shed = type === 'arsenal'
  const m = planeMap(quad[0], quad[1]), L = m.length
  const h = store ? 4.6 : church ? 10 : hall ? 9 : shed ? 6 : home ? 4 + random() * 3 : 7.8
  const count = Math.max(1, Math.floor(L / (church || shed ? 5 : 3.35)) | 1)
  const windows = []
  if (!far) for (let i = 0; i < count; i++) {
    const door = i === count >> 1 || shed, u = (i + .5) * L / count
    windows.push({ u, v: door ? .04 : store ? 2.5 : 1, w: door ? Math.min(L / count * .65, shed ? 3.4 : 1.8) : store ? .55 : 1.1,
      h: door ? shed ? 4 : 2.85 : church ? 6 : store ? .72 : 1.9, head: church || shed ? 'round' : door ? 'segment' : 'flat',
      trim: full && (door || hall || church), lights: door || store ? 1 : 2, transom: !door && !store && full ? .62 : 0,
      back: door ? 'door' : 'glass', bars: store && !door ? 2 : 0 })
    if (!church && !store && !shed && h > 6.4) windows.push({ u, v: h - 2.94, w: 1.08, h: 1.95, lights: full ? 2 : 1, trim: hall, back: 'glass' })
  }
  const roof = church || hall || store || home && random() < .32 ? 'slate' : 'tiles'
  const wall = store ? 'stone' : shed ? 'brick' : home && random() < .33 ? 'rubble' : 'plaster'
  const chimneys = far || store || shed || church ? [] : (L > 20 ? [.16, .84] : [.25]).map(at => ({ at, mat: 'brick' }))
  const house = ridgedHouse(s, { quad, wall, roof, base: 0, eaves: h, pitch: church ? 1 : .58 + random() * .28,
    openings: { 0: windows, 2: windows }, chimneys, quoin: full && (hall || church), parapetGables: store && full })
  if (!far) for (const i of [0, 2]) {
    const side = planeMap(quad[i], quad[i + 1])
    s.string('dressed', side, -.12, L + .12, h - .35, { project: .24 })
    if (home && full) {
      for (const o of windows) if (o.back === 'door') {
        s.box('stone', side, 0, o.u - o.w / 2, 0, .48, -.09, .05)
        s.box('stone', side, o.u + o.w / 2, L, 0, .48, -.09, .05)
      }
      for (const o of windows) if (o.back === 'glass') {
        s.box('dressed', side, o.u - .72, o.u + .72, o.v - .15, o.v, -.27, .02)
        for (const k of [-1, 1]) {
          const u = o.u + k * .87
          s.box('door', side, u - .26, u + .26, o.v, o.v + o.h, -.1, .01)
          for (const v of [o.v + .26, o.v + o.h - .26]) s.box('iron', side, u - .23, u + .23, v, v + .055, -.13, -.1)
        }
      }
    }
    for (const o of windows) if (o.back === 'door' && full) {
      for (const y of [.5, 2.1]) s.box('iron', side, o.u - o.w * .48, o.u + o.w * .48, y, y + .09, .27, .33)
    }
  }
  if (hall) {
    const u = L / 2
    for (const x of [-4, -2.2, 2.2, 4]) {
      s.box('dressed', m, u + x - .24, u + x + .24, 0, h, -1.75, -1.24)
      s.box('dressed', m, u + x - .38, u + x + .38, 0, .56, -1.88, -1.11)
    }
    s.box('dressed', m, u - 4.65, u + 4.65, h - .64, h, -2, 0)
    s.gablet('plaster', m, u, 9.2, h, h + .14, 2.7, 2)
  }
  if (church) {
    const c = point(m, 3, planeMap(quad[0], quad[3]).length / 2)
    const belfry = roundMap(c, 2.5, 0, 2 * Math.PI, { segment: .95 })
    const openings = Array.from({ length: 8 }, (_, j) => ({ u: (j + .5) * belfry.length / 8, v: house.ridge + 1, w: .95, h: 2.6, head: 'round' }))
    const y = house.ridge + 4.5
    s.panel('plaster', belfry, 0, belfry.length, h, y, { openings: far ? [] : openings })
    s.extrude('slate', belfry, 0, belfry.length, [[-.5, y], [.4, y + 1], [1.32, y + 6], [2.5, y + 11]], { caps: false })
    const cross = planeMap(c, point(m, 4, planeMap(quad[0], quad[3]).length / 2))
    s.box('iron', cross, -.09, .09, y + 10, y + 13, -.09, .09)
    s.box('iron', cross, -.67, .67, y + 12, y + 12.15, -.09, .09)
  }
}

export function garrison(s, plan, options, full, far) {
  const { p, scale, depth, centre } = survey(plan), random = rng(options.seed ?? 1)
  const plants = rng((options.seed ?? 1) ^ 113)
  const plots = []
  if (scale < .43) return { centre, plots, scale }
  const rect = (x, z, w, d) => [p(x, z), p(x + w, z), p(x + w, z + d), p(x, z + d)]
  const lot = (type, x, z, w, d) => {
    const quad = rect(x, z, w, d)
    if (w < d) quad.push(quad.shift())
    building(s, quad, type, random, full, far)
    plots.push({ type, quad })
  }
  const fence = (a, b, gate = false) => {
    const m = planeMap(a, b), L = m.length
    for (const [l, r] of gate ? [[0, L / 2 - 2], [L / 2 + 2, L]] : [[0, L]]) {
      s.box('brick', m, l, r, 0, 2.45, -.23, .23)
      if (!far) s.box('dressed', m, l - .07, r + .07, 2.45, 2.62, -.33, .33)
    }
  }
  s.cap('paving', rect(-33, -42, 66, 84), .07)
  s.cap('cobbles', rect(-37, -46, 74, 92), .054)
  const street = (x, z, w, d, y) => s.cap('cobbles', rect(x, z, w, d), y)
  street(-4, -depth / scale + 12 / scale, 8, (depth - 12) / scale + 108, .042)
  for (const x of [-47, 40]) street(x, -99, 7, 198, .035)
  for (const z of [-75, -4, 68]) street(-96, z, 192, 7, .026)
  for (const x of [-61, 48]) {
    lot('barracks', x, -62, 13, 53)
    lot('barracks', x, 9, 13, 53)
  }
  lot('command', -20, 52, 40, 13)
  lot('chapel', 12, -64, 24, 12)
  lot('arsenal', -37, -65, 26, 13)
  if (full && scale > .76) {
    wagon(s, planeMap(p(-22, -71), p(-21, -71)), 0, 0, .026)
    wagon(s, planeMap(p(-27, 35), p(-26, 35)), 0, 0, .07)
  }
  const yard = rect(-89, 15, 23, 36)
  for (let i = 0; i < 4; i++) fence(yard[i], yard[(i + 1) % 4], i === 1)
  lot('magazine', -83, 22, 11, 22)
  if (!far) {
    const c = p(-26, -32), rim = roundMap(c, 1.65, 0, Math.PI * 2, { segment: .35 })
    s.extrude('dressed', rim, 0, rim.length, [[0, .06], [0, .98], [.4, .98], [.4, .06]], { caps: false })
    s.cap('void', ring(c, 1.28), .11)
    const m = planeMap(c, p(-24, -32))
    for (const x of [-1.46, 1.46]) s.box('timber', m, x - .12, x + .12, .98, 3.2, -.12, .12)
    s.box('timber', m, -1.7, 1.7, 3.1, 3.36, -.16, .16)
    s.box('iron', m, -.03, .03, .14, 3.2, -.03, .03)
  }
  if (!far) for (const sign of [-1, 1]) {
    for (let z = -40; z <= 40; z += 10) tree(s, p(sign * 38.5, z), plants, full, Math.min(1.2, scale))
    for (let x = -30; x <= 30; x += 10) if (x) tree(s, p(x, sign * 47.8), plants, full, Math.min(1.1, scale))
  }
  if (options.town && scale >= .72) {
    // Two pairs of narrow houses share the interior of each walled block.
    const block = (x, z) => {
      const a = 11 + random() * 4
      s.cap('earth', rect(x, z, 27, 24), .018)
      for (const d of [0, 16]) {
        lot('house', x, z + d, a - .6, 8)
        lot('house', x + a + .6, z + d, 26.4 - a, 8)
      }
      fence(p(x, z + 8), p(x, z + 16), true)
      fence(p(x + 27, z + 8), p(x + 27, z + 16))
      if (!far) {
        tree(s, p(x + 18, z + 12), plants, false, .65)
        garden(s, rect(x + 2, z + 8, 12, 8))
      }
    }
    for (const x of [-94, 67]) {
      for (const z of [-62, -32, 8, 38]) if (x > 0 || z < 0) block(x, z)
      street(x - 5, -68, 4, 136, .023)
      street(x + 27, -68, 4, 136, .023)
      for (const z of [-68, -38, -8, 2, 32, 62]) if (x > 0 || z !== 32) street(x, z, 27, 6, .03)
    }
    for (const z of [-104, 80]) {
      for (const x of [-75, -36, 9, 48]) block(x, z)
      street(-79, z - 5, 158, 5, .021)
      street(-79, z + 24, 158, 5, .021)
      for (const x of [-79, -40, 5, 44]) street(x, z, 4, 24, .021)
    }
  }
  // Workshops and additional quarters line the service road, clear of the stairs.
  if (scale > .76) for (const { curtain } of plan.fronts) {
    const m = planeMap(...curtain), u = m.length / 2
    if (u < 48) continue
    const at = (x, y) => point(m, u + x, y)
    s.cap('cobbles', [at(-u, 42), at(u, 42), at(u, 48), at(-u, 48)], .017)
    for (const sign of [-1, 1]) {
      const l = sign < 0 ? 6 - u : 29, r = sign < 0 ? -29 : u - 6
      const quad = [at(l, 25), at(r, 25), at(r, 37), at(l, 37)]
      const type = sign === 1 ? 'barracks' : 'arsenal'
      building(s, quad, type, random, full, far)
      plots.push({ type, quad })
      if (full && (sign < 0 || curtain === plan.fronts[0].curtain)) {
        wagon(s, m, u + (l + r) / 2, 45, .017)
        woodpile(s, m, u + l + 1, 21)
      }
      if (!far) for (let x = l + 3; x < r; x += 10) tree(s, at(x, 40), plants, full, .79)
    }
  }
  const court = { centre, plots, scale }
  if (options.town === 'dense' && scale >= .72) {
    districts(s, plan, court, options.seed ?? 1, far, (quad, type) => {
      building(s, quad, type, random, false, far)
      plots.push({ type, quad })
    })
  }
  return court
}
