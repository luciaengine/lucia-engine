import { random } from '../random.js'
import { hangingArea, hangingSettings, maxHangingDabs } from './plants.js'

const { min, max, sin, cos, sqrt, hypot, ceil, floor, PI } = Math
const add = (a, b, k = 1) => [a[0] + b[0] * k, a[1] + b[1] * k, a[2] + b[2] * k]
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
const unit = (a, fallback) => {
  const l = hypot(...a)
  return l > 1e-6 ? a.map((v) => v / l) : fallback
}
const flat = (a, n) => add(a, n, -dot(a, n))
const up = [0, 1, 0]
const step = 0.05

// A click on the ground means the wall, trunk or rock beside it.
export function climbFoot(surface, root) {
  const p = root.slice(0, 3),
    n = unit(root.slice(3, 6), up)
  if (n[1] < 0.75) {
    const near = surface.nearest(...add(p, n, 0.02), 0.3)
    return near && [[near.x, near.y, near.z], n]
  }
  let best = null
  for (let i = 0; i < 24; i++) {
    const a = (i * PI) / 12
    const hit = surface.raycast(p[0], p[1] + 0.08, p[2], sin(a), 0, cos(a), best?.distance ?? 0.8)
    if (hit && hit.ny < 0.75) best = hit
  }
  return best && [[best.x, best.y, best.z], [best.nx, best.ny, best.nz]]
}

// Woody stems that climb a surface from each root, and the discs that their leaves cover.
// They follow walls, corners and trunks, step over ledges and stop where the surface ends.
export function growClimb(options, surface, ground = () => -Infinity) {
  const { climb, spread, seed } = hangingSettings(options)
  const roots = hangingArea(options.roots, true),
    stems = [],
    area = []
  const taken = new Map()
  const cell = 0.08
  const key = (p) => p.map((v) => floor(v / cell)).join()
  roots.forEach((root, number) => {
    const start = climbFoot(surface, root)
    if (!start) return
    const rng = random(seed * 6151 + number * 97 + 5)
    const [base, out] = start
    const count = climb > 1.5 ? 3 : 2
    const queue = Array.from({ length: count }, (_, i) => ({
      p: base,
      n: out,
      // Main stems fan out from one root.
      lean: ((i - (count - 1) / 2) / count) * 1.6 + (rng() - 0.5) * 0.4,
      side: 0,
      top: climb * (i === 1 || count < 3 ? 0.85 + 0.15 * rng() : 0.55 + 0.35 * rng()),
      depth: 0,
    }))
    while (queue.length && stems.length < 400) {
      const tip = queue.shift(),
        id = stems.length
      let { p, n, lean, side } = tip,
        dir = tip.dir ?? unit(flat(up, n), unit(cross(n, [1, 0, 0]), [0, 0, 1])),
        flatFor = 0,
        next = 0.2 + 0.25 * rng(),
        hand = rng() < 0.5 ? 1 : -1
      const points = [p],
        normals = [n],
        phase = rng() * 9
      const limit = ceil((tip.reach ?? climb * 1.8) / step)
      for (let i = 1; i <= limit; i++) {
        const height = p[1] - base[1]
        if (height > tip.top) break
        const across = unit(cross(up, n), dir)
        const level = n[1] > 0.75
        if (level && (flatFor += step) > 0.5) break
        // Light pulls a stem up, its lean keeps the fan open, and the edge of the fan turns it back.
        const away = side / spread
        const turn = lean * (1 - min(1, max(0, away * Math.sign(lean)))) - away * 0.6 + 0.55 * sin(i * 0.21 + phase)
        const goal = level ? dir : add(up, across, turn)
        dir = unit(flat(add(dir.map((v) => v * 0.72), goal, 0.28), n), dir)
        const hit = surface.raycast(...add(p, n, 0.02), ...dir, step + 0.03)
        let to = hit ? [hit.x, hit.y, hit.z] : add(p, dir, step)
        const near = surface.nearest(...add(to, n, 0.02), 0.14)
        if (!near) break
        const normal = [near.nx, near.ny, near.nz]
        // Never turn onto the underside of a ledge or a branch. A boulder may lean out at its foot.
        if (normal[1] < (i < 12 && !tip.depth ? -0.9 : -0.55)) break
        to = [near.x, near.y, near.z]
        const moved = hypot(...add(to, p, -1))
        if (moved < step * 0.15) break
        side += dot(add(to, p, -1), across)
        n = unit(add(n, normal, 1.2), normal)
        p = to
        if (p[1] < ground(p[0], p[2]) - 0.05) break
        // A stem that meets another one usually ends there.
        const other = taken.get(key(p))
        if (other !== undefined && other !== id && i > 5 && rng() < 0.35) break
        taken.set(key(p), id)
        points.push(p)
        normals.push(n)
        next -= moved
        if (next < 0 && tip.depth < 3) {
          next = (0.22 + 0.3 * rng()) * (1 + 0.5 * tip.depth)
          const angle = 0.55 + 0.5 * rng()
          const beside = unit(cross(n, dir), across)
          queue.push({
            p, n, side,
            dir: unit(add(dir, beside, angle * 1.4 * hand), dir),
            lean: lean * 0.4 + hand * angle * (dot(beside, across) < 0 ? -1 : 1),
            depth: tip.depth + 1,
            top: height + (tip.top - height) * (0.6 + 0.4 * rng()),
            reach: max(0.25, (tip.reach ?? climb) * (0.3 + 0.3 * rng())),
          })
          hand = -hand
        }
      }
      if (points.length < 4) continue
      const long = points.length * step
      stems.push({ points, normals, root: number, depth: tip.depth, radius: (tip.depth ? 0.0022 : 0.0045) + 0.0032 * sqrt(long) * 0.7 ** tip.depth })
    }
  })
  // Leaves thin out at the old foot of the plant and at its youngest tips.
  const spots = []
  const wide = min(0.24, 0.055 + 0.045 * spread)
  for (const { points, normals, root, depth } of stems)
    for (let i = depth ? 2 : 4; i < points.length; i += 2) {
      const height = points[i][1] - roots[root][1]
      if (climb > 1 && height < 0.12 + 0.1 * sin(i) && !depth) continue
      const r = wide * (0.65 + 0.35 * min(1, (points.length - i) / 12))
      spots.push([...points[i], ...normals[i], max(0.05, r)])
    }
  const room = maxHangingDabs - (options.area?.length ?? 0)
  const every = max(1, spots.length / max(1, room))
  for (let i = 0; i < spots.length && area.length < room; i += every) area.push(spots[floor(i)])
  return { stems, area }
}

// Smooth tapering paths for the mesh, thinned where they run straight.
export const stemPath = ({ points, normals, radius }) => {
  const path = [],
    radii = []
  points.forEach((p, i) => {
    if (i % 2 && i < points.length - 1) return
    const a = points[max(0, i - 1)],
      b = points[min(points.length - 1, i + 1)]
    const t = i / (points.length - 1),
      r = radius * (1 - 0.8 * t) * (1 + 0.12 * sin(i * 1.9 + points.length))
    // Stems hold on to the surface with a third of their thickness.
    const lift = r * 0.7
    path.push([0, 1, 2].map((k) => (a[k] + 2 * p[k] + b[k]) / 4 + normals[i][k] * lift))
    radii.push(r)
  })
  return { path, radii }
}
