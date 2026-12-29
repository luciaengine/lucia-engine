import { planeMap, roundMap } from './stonework.js'
import { point } from './star-plan.js'
import { rng } from './textures.js'

function rect(m, x, z, w, d) {
  return [point(m, x, z), point(m, x + w, z), point(m, x + w, z + d), point(m, x, z + d)]
}

// Signed distance to the inner line. Leave room for the bank and the
// circumscribed circle of the entire plot, including eaves and side lanes.
function clearance([x, z], outline) {
  let inside = false, radius = Infinity
  for (let i = 0; i < outline.length; i++) {
    const [a, b] = outline[i], [c, d] = outline[(i + 1) % outline.length]
    if ((b > z) !== (d > z) && x < a + (z - b) * (c - a) / (d - b)) inside = !inside
    const u = c - a, v = d - b
    const t = Math.max(0, Math.min(1, ((x - a) * u + (z - b) * v) / (u * u + v * v)))
    radius = Math.min(radius, Math.hypot(x - a - u * t, z - b - v * t))
  }
  return inside ? radius : -radius
}

export function districts(s, plan, court, seed, far, build) {
  const { centre, scale } = court, random = rng(seed ^ 410)
  const grid = planeMap(centre, [centre[0] + plan.tips[1][0] - plan.tips[0][0], centre[1] + plan.tips[1][1] - plan.tips[0][1]])
  const reserved = [], magazines = []
  for (const { curtain } of plan.fronts) {
    const m = planeMap(...curtain), L = m.length
    const a = point(m, L / 2, 30)
    reserved.push({ a, x: L / 2 + 15, z: 32, axis: m.tangent() })
  }

  for (let i = 0; i < plan.inner.length; i += 5) {
    const m = planeMap(plan.inner[i], plan.inner[(i + 1) % plan.inner.length])
    const line = planeMap(plan.inner[i], centre)
    const station = Math.min(56, m.length * .62), c = point(line, station, 0)
    if (clearance(c, plan.inner) < 27) continue
    const quad = rect(line, station - 11, -6, 22, 12)
    build(quad, 'magazine')
    magazines.push(c)
    if (!far) {
      const well = roundMap(point(line, station + 18, 5), 1.08, 0, Math.PI * 2, { segment: .54 })
      s.extrude('stone', well, 0, well.length, [[0, 0], [0, .94], [.37, .94], [.37, 0]], { caps: false })
      s.box('dressed', line, station - 14, station - 13, 0, 2.2, -10, 10)
      for (const sign of [-1, 1]) s.box('brick', line, station + 13, station + 14, 0, 2.2, sign === 1 ? 2 : -10, sign === 1 ? 10 : -2)
    }
    s.cap('earth', rect(line, station - 14, -10, 28, 20), .015)
    s.cap('cobbles', rect(line, station + 14, -2, 28, 4), .022)
    for (const k of [-1, 1]) s.box('brick', line, station - 14, station + 14, 0, 2.2, k * 10 - .2, k * 10 + .2)
  }

  const width = 24, depth = 26
  for (let i = -10; i <= 10; i++) for (let j = -10; j <= 10; j++) {
    const x = width * i, z = depth * j
    if (i === 0 || Math.abs(x) < scale * 99 + 12 && Math.abs(z) < scale * 109 + 13) continue
    const c = point(grid, x, z)
    if (clearance(c, plan.inner) < 26) continue
    if (magazines.some(([u, v]) => Math.hypot(c[0] - u, c[1] - v) < 35)) continue
    if (reserved.some(({ a, axis: [u, , v], x, z }) => {
      const dx = c[0] - a[0], dz = c[1] - a[1]
      return Math.abs(dx * u + dz * v) < x && Math.abs(-dx * v + dz * u) < z
    })) continue
    const block = rect(grid, x - 10, z - 11, 20, 22)
    s.cap('earth', block, .012)
    const turn = random() < .39
    const lot = planeMap(c, point(grid, x + (turn ? 0 : 1), z + (turn ? 1 : 0)))
    const half = turn ? 10 : 11
    if (!far) garden(s, rect(lot, -9, -3, 18, 6))
    s.cap('cobbles', rect(grid, x - 12, z - 13, 24, 26), .009)
    // Extend the lanes on the innermost row to the nearest core street.
    const dx = Math.abs(x) - 98 * scale, dz = Math.abs(z) - 108 * scale
    if (dx >= 12 && dx < 37 && Math.abs(z) < 68 * scale)
      s.cap('cobbles', rect(grid, i < 0 ? x : x - dx, z - 13, dx, 2), .010)
    if (dz >= 13 && dz < 40 && Math.abs(x) < 78 * scale)
      s.cap('cobbles', rect(grid, x - 12, j < 0 ? z : z - dz, 2, dz), .011)
    for (const d of [-half, 3]) {
      const w = 13 + random() * (turn ? 8 : 6)
      build(rect(lot, -w / 2, d, w, half - 3), 'house')
    }
  }
}

export function garden(s, quad) {
  const m = planeMap(quad[0], quad[1]), D = planeMap(quad[1], quad[2]).length
  for (let u = .8; u < m.length - 1.4; u += 2.35) {
    s.box('earth', m, u, u + 1.65, 0, .18, .4, D - .4)
    for (const x of [u + .14, u + .89])
      s.box('leaf', m, x, x + .56, .18, .32 + .26 * Math.sin(u) ** 2, .54, D - .54)
  }
}
