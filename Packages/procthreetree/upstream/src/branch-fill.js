// Fills an outline with branches by space colonization (Runions, Lane and
// Prusinkiewicz, 2007). The result is an ordinary drawing: a trunk and strokes
// that can be bent, cut and drawn on. All lengths are shares of the tree height.
import { branchLimit, hangLimits, sprayLimit } from './branch-sketch.js'

export const crownShapes = [
  'round',
  'spreading',
  'column',
  'cone',
  'umbrella',
  'vase',
  'weeping',
  'layers',
]
export const crownLimits = {
  width: [0.1, 1.6],
  depth: [0.2, 2],
  from: [0.05, 0.85],
  lean: [-0.8, 0.8],
  branches: [8, branchLimit],
  hang: [0, 1],
}
export const crownDefaults = {
  round: { width: 0.74, from: 0.3 },
  spreading: { width: 1.25, from: 0.24 },
  column: { width: 0.28, from: 0.08 },
  cone: { width: 0.56, from: 0.1 },
  umbrella: { width: 1.2, from: 0.68 },
  vase: { width: 0.95, from: 0.25 },
  weeping: { width: 0.9, from: 0.1 },
  layers: { width: 0.8, from: 0.3 },
}

const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
const mix = (a, b, t) => a.map((v, i) => v + (b[i] - v) * t)
const size = (a) => Math.hypot(a[0], a[1], a[2])
const gap = (a, b) => size(sub(a, b))
const clamp = (x, lo, hi) => Math.min(hi, Math.max(lo, x))
const tidy = (x) => Math.round(x * 1e5) / 1e5
function dice(seed) {
  let a = (seed ^ 0x9e3779b9) >>> 0
  return () => {
    a = (a + 0x6d2b79f5) >>> 0
    let t = Math.imul(a ^ (a >>> 15), 1 | a)
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296
  }
}

// Radius of the crown at a height, as a share of its largest radius.
const profiles = {
  round: (u) => Math.sqrt(1 - (2 * u - 1) ** 2),
  spreading: (u) =>
    u < 0.3 ? 0.62 + 0.38 * Math.sin((u / 0.3) * 1.5708) : Math.sqrt(1 - ((u - 0.3) / 0.7) ** 2),
  column: (u) => Math.sqrt(Math.max(0, 1 - Math.abs(2 * u - 1) ** 3.4)),
  cone: (u) => (1 - u) ** 0.86 * Math.min(1, 0.7 + u * 5),
  umbrella: (u) => Math.sqrt(1 - u * u) * Math.min(1, 0.82 + u),
  vase: (u) => (u < 0.78 ? 0.16 + 0.84 * (u / 0.78) ** 0.8 : Math.sqrt(1 - ((u - 0.78) / 0.22) ** 2)),
  weeping: (u) => (u < 0.5 ? 0.9 + 0.1 * Math.sin(u * Math.PI) : Math.sqrt(1 - ((u - 0.5) / 0.5) ** 2)),
}

// Where a drawn trunk is at a height. The crown grows around it.
function trunkAt(path) {
  return (y) => {
    for (let i = 1; i < path.length; i++) {
      const [a, b] = [path[i - 1], path[i]]
      if (b[1] >= y && b[1] > a[1]) return mix(a, b, clamp((y - a[1]) / (b[1] - a[1]), 0, 1))
    }
    return path.at(-1)
  }
}

function shapeSpace({ shape, width, depth, from, lean, count, random, stem }) {
  const half = width / 2
  const shift = (y) => lean * clamp(y, 0, 1) ** 1.6 + (stem?.(y)[0] ?? 0)
  const back = (y) => stem?.(y)[2] ?? 0
  const room = stem
    ? Math.max(...[0.2, 0.4, 0.6, 0.8, 1].map((y) => Math.hypot(stem(y)[0], stem(y)[2])))
    : 0
  if (shape === 'layers') {
    const pads = Array.from({ length: count }, (_, i) => {
      const u = count > 1 ? i / (count - 1) : 1,
        y = from + 0.06 + (0.95 - from - 0.06) * u
      const last = i === count - 1
      const angle = i * 2.39996 + 0.35,
        away = last ? 0 : half * (0.68 - 0.24 * u) * (0.9 + random() * 0.2)
      const r = half * (last ? 0.5 : 0.52 - 0.12 * u)
      return {
        c: [shift(y) + Math.cos(angle) * away, y, back(y) + Math.sin(angle) * away * depth],
        r: [r, Math.min(0.075, (0.95 - from) / count / 2.6), r * Math.max(0.6, depth)],
      }
    })
    return {
      low: from,
      top: 0.98,
      box: [half + Math.abs(lean) + room, half * Math.max(1, depth) + room],
      inside: (x, y, z) =>
        pads.some(
          ({ c, r }) =>
            ((x - c[0]) / r[0]) ** 2 + ((y - c[1]) / r[1]) ** 2 + ((z - c[2]) / r[2]) ** 2 < 1,
        ),
      axis: (y) => [shift(y), y, 0],
    }
  }
  const profile = profiles[shape]
  return {
    low: from,
    top: 0.97,
    box: [half + Math.abs(lean) + room, half * depth + room],
    inside(x, y, z) {
      const u = (y - from) / (0.97 - from)
      if (u < 0 || u > 1) return false
      const d = Math.hypot(x - shift(y), (z - back(y)) / depth) / half,
        r = profile(u)
      return d < r && (shape !== 'weeping' || u > 0.62 || d > 0.5)
    },
    axis: (y) => [shift(y), y, 0],
  }
}

// A picture is { cols, rows, cell, x, y, data }: cells of `cell` by `cell`, the
// first one at the lower left corner x, y, with 1 inside the tree.
function runs({ cols, rows, cell, x, y, data }, height, narrow) {
  const row = Math.floor((height - y) / cell)
  const found = []
  if (row < 0 || row >= rows) return found
  for (let i = 0, start = -1; i <= cols; i++) {
    const on = i < cols && data[row * cols + i]
    if (on && start < 0) start = i
    if (!on && start >= 0) {
      const half = ((i - start) * cell) / 2
      if (half >= narrow) found.push({ mid: x + start * cell + half, half })
      start = -1
    }
  }
  return found
}
const margin = 0.018
function pictureSpace({ front, side, depth, stem }) {
  const step = front.cell
  const levels = []
  for (let y = step / 2; y < front.y + front.rows * step; y += step) {
    const all = runs(front, y, 0)
    levels.push({
      y,
      all,
      wide: all.filter((r) => r.half > 0.028),
      side: side ? runs(side, y, 0.02) : [],
    })
  }
  const used = levels.filter((l) => l.all.length)
  if (used.length < 12) throw Error('The picture shows no tree above the ground marker.')
  const top = used.at(-1).y
  const widest = Math.max(...levels.map((l) => l.all.reduce((sum, r) => sum + r.half, 0)))
  // The trunk ends where the outline opens up for good.
  const base = Math.min(
    ...levels
      .slice(1, Math.ceil(levels.length * 0.12))
      .map((l) => l.all.reduce((s, r) => s + r.half, 0) || 1),
  )
  const open = levels.findIndex(
    (l, i) => i > 2 && l.all.reduce((s, r) => s + r.half, 0) > Math.max(base * 2.2, widest * 0.24),
  )
  const low = open < 0 ? 0.1 : clamp(levels[open].y, 0.03, top * 0.85)
  const at = (y) => levels[clamp(Math.round(y / step - 0.5), 0, levels.length - 1)]
  // Follow the trunk through the picture, then head for the middle of the crown.
  function centre(list, before) {
    return list.reduce(
      (best, r) => (Math.abs(r.mid - before) < Math.abs(best - before) ? r.mid : best),
      list.length ? Infinity : before,
    )
  }
  let cx = 0,
    cz = 0,
    mass = 0
  for (const l of levels.filter((l) => l.y > low + (top - low) * 0.35))
    for (const r of l.wide) {
      cx += r.mid * r.half
      mass += r.half
    }
  cx /= mass || 1
  mass = 0
  for (const l of levels.filter((l) => l.y > low + (top - low) * 0.35))
    for (const r of l.side) {
      cz -= r.mid * r.half
      mass += r.half
    }
  cz /= mass || 1
  const foot = []
  let px = 0,
    pz = 0
  for (const l of levels) {
    if (l.y > low) break
    px = centre(l.all, px)
    if (l.side.length) pz = -centre(l.side, -pz)
    foot.push([px, l.y, pz])
  }
  // Half the width of the trunk, measured above the flare of the roots.
  const waist = levels.filter((l) => l.y > low * 0.35 && l.y < low * 0.8)
  const girth = waist.length
    ? waist.reduce((sum, l) => sum + Math.min(...l.all.map((r) => r.half), 0.2), 0) / waist.length
    : 0
  const neck = foot.at(-1) ?? [0, low, 0]
  // Thick wood between two layers of leaves is no crown. It is where the trunk is.
  for (const l of levels) {
    const x = stem?.(l.y)[0] ?? neck[0] + (cx - neck[0]) * clamp((l.y - low) / (top - low), 0, 1)
    l.wide = l.wide.filter((r) => r.half > girth * 1.3 || Math.abs(r.mid - x) > r.half + girth * 0.5)
  }
  const reach = Math.max(
    ...(front.data.length ? levels.flatMap((l) => l.all.map((r) => Math.abs(r.mid) + r.half)) : [0.5]),
  )
  const back = side
    ? Math.max(0.05, ...levels.flatMap((l) => l.side.map((r) => Math.abs(r.mid) + r.half)))
    : reach
  // With leaves told from wood by colour, every clump of leaves has its own place.
  const clumps = (grid, share) => {
    if (!grid?.data.includes(2)) return
    const { cols, rows, cell, x, y, data } = grid
    const r = Math.max(1, Math.round(0.017 / cell)),
      cells = (2 * r + 1) ** 2,
      counts = new Uint16Array(cols * rows),
      leafy = []
    for (let row = r; row < rows - r; row++)
      for (let col = r; col < cols - r; col++) {
        let count = 0
        for (let v = -r; v <= r; v++)
          for (let u = -r; u <= r; u++) count += data[(row + v) * cols + col + u] === 2
        const i = row * cols + col
        counts[i] = count
        if (data[i] === 2) leafy.push(count)
      }
    // An airy crown such as a birch has sky between its leaves everywhere.
    const usual = leafy.sort((a, b) => a - b)[leafy.length >> 1] ?? cells,
      least = Math.min(cells * share, usual * 0.55),
      full = counts.map((n) => +(n > least))
    const test = (u, v) => {
      const col = Math.floor((u - x) / cell),
        row = Math.floor((v - y) / cell)
      return col >= 0 && col < cols && row >= 0 && row < rows && full[row * cols + col] === 1
    }
    // Between its leaves the outline of an airy crown is all gaps. The clumps are its outline.
    if (least < cells * share) test.runs = (v) => runs({ cols, rows, cell, x, y, data: full }, v, 0)
    return test
  }
  const [ahead, aside] = [clumps(front, 0.3), clumps(side, 0.16)]
  return {
    low,
    top,
    girth,
    // Seen from the front only, for strands that fall through a layer.
    seen: (x, y) => y > 0 && (ahead ? ahead(x, y) : at(y).all.some((r) => Math.abs(x - r.mid) < r.half)),
    box: [reach, back * depth],
    inside(x, y, z) {
      const l = at(y)
      if (y < low || y > top) return false
      if (ahead) {
        if (!ahead(x, y) || (aside && !aside(-z, y))) return false
        const run = (ahead.runs?.(y) ?? l.all).find((r) => Math.abs(x - r.mid) < r.half)
        if (!run) return false
        const across = Math.abs((x - run.mid) / run.half) ** 3
        const sides = aside?.runs?.(y) ?? l.side
        const deep = sides.length ? sides : [{ mid: -neck[2], half: Math.max(run.half, 0.08) }]
        return deep.some((r) => across + Math.abs((-z - r.mid) / (r.half * depth)) ** 3 < 1)
      }
      const run = l.wide.find((r) => Math.abs(x - r.mid) < r.half - margin)
      // Shoots still grow past the last branch, so keep off every edge.
      if (
        !run ||
        ![-margin, margin].every((d) => at(y + d).all.some((r) => Math.abs(x - r.mid) < r.half))
      )
        return false
      const across = ((x - run.mid) / run.half) ** 2
      if (l.side.length) return l.side.some((r) => across + ((-z - r.mid) / (r.half * depth)) ** 2 < 1)
      return across + ((z - neck[2]) / (run.half * depth)) ** 2 < 1
    },
    axis(y) {
      if (y <= low)
        return y <= step ? [0, y, 0] : foot[clamp(Math.round(y / step - 0.5), 0, foot.length - 1)]
      const u = (y - low) / (top - low)
      return [
        neck[0] + (cx - neck[0]) * Math.min(1, u * 1.4),
        y,
        neck[2] + (cz - neck[2]) * Math.min(1, u * 1.4),
      ]
    },
  }
}

// Points at equal distances along a path.
function spaced(path, step) {
  const out = [path[0]]
  let left = step
  for (let i = 1; i < path.length; i++) {
    let from = path[i - 1],
      d = gap(from, path[i])
    while (d >= left) {
      from = mix(from, path[i], left / d)
      out.push(from)
      d = gap(from, path[i])
      left = step
    }
    left -= d
  }
  if (gap(out.at(-1), path.at(-1)) > step * 0.3) out.push(path.at(-1))
  return out
}

// Limbs that people drew stay when a crown grows. Branches from an earlier crown
// make room, except those that carry something drawn.
export function drawnLimbs({ branches = [] } = {}) {
  const keep = new Set()
  for (const row of [...branches].reverse())
    if (!row.grown || keep.has(row.id)) keep.add(row.id).add(row.parent)
  return branches.filter((row) => keep.has(row.id))
}

// The trunk and the drawn limbs as lines, for the crown to grow from.
function hostStems(path, limbs, first, step) {
  const stems = [{ id: 0, path, line: spaced(path, step), first }]
  for (const { id, parent, path: fork, t, points } of limbs) {
    const host = stems.find((s) => s.id === parent)
    // Side shoots have no place yet, so nothing grows from a limb on one.
    if (!host || fork.length) continue
    let left = t * host.path.slice(1).reduce((sum, p, i) => sum + gap(p, host.path[i]), 0)
    let base = host.path.at(-1)
    for (let i = 1; i < host.path.length; i++) {
      const d = gap(host.path[i], host.path[i - 1])
      if (left <= d) {
        base = mix(host.path[i - 1], host.path[i], d && left / d)
        break
      }
      left -= d
    }
    const own = [base, ...points.map((p) => p.map((v, k) => v + base[k]))],
      line = spaced(own, step)
    stems.push({ id, path: own, line, first: Math.min(line.length - 1, Math.ceil(line.length * 0.22)) })
  }
  return stems
}

function colonize(points, stems, { step, near, far, pull, random }) {
  const apart = Math.max(1, Math.round((near * 0.8) / step))
  const nodes = stems.flatMap(({ id, line, first }) =>
    line.map((p, i) => ({
      p,
      from: -1,
      stem: id,
      t: i / Math.max(1, line.length - 1),
      // Limbs branch at intervals and at the tip, not all along at once.
      ready: i >= first && (!id || (line.length - 1 - i) % apart === 0),
    })),
  )
  const best = points.map(() => [-1, Infinity])
  const alive = points.map(() => true)
  const meet = (start) => {
    for (let n = start; n < nodes.length; n++) {
      if (!nodes[n].ready) continue
      for (let i = 0; i < points.length; i++) {
        if (!alive[i]) continue
        const d = gap(points[i], nodes[n].p)
        if (d < best[i][1]) best[i] = [n, d]
        if (d < near) alive[i] = false
      }
    }
  }
  meet(0)
  for (let round = 0; round < 260 && nodes.length < 5000; round++) {
    const wish = new Map()
    let closest = Infinity
    for (let i = 0; i < points.length; i++) if (alive[i]) closest = Math.min(closest, best[i][1])
    if (closest === Infinity) break
    // A crown high above the last fork still gets a branch.
    const reach = Math.max(far, closest * 1.05)
    for (let i = 0; i < points.length; i++) {
      const [n, d] = best[i]
      if (!alive[i] || d > reach) continue
      const v = sub(points[i], nodes[n].p),
        sum = wish.get(n) ?? [0, 0, 0]
      wish.set(
        n,
        sum.map((x, k) => x + v[k] / (d || 1)),
      )
    }
    const start = nodes.length
    for (const [n, sum] of wish) {
      const node = nodes[n],
        old = node.from >= 0 ? sub(node.p, nodes[node.from].p) : [0, 0, 0]
      const l = size(sum) || 1
      const dir = sum.map(
        (x, k) => x / l + (old[k] / step) * 0.75 + (k === 1 ? pull : 0) + (random() - 0.5) * 0.16,
      )
      const k = size(dir)
      if (k < 0.2) continue
      const p = node.p.map((x, i) => x + (dir[i] / k) * step)
      p[1] = Math.max(0.012, p[1])
      // Two points on opposite sides can hold a tip in place for ever.
      if (
        nodes.some(
          (other, i) => i >= start - 400 && i !== n && other.from === n && gap(other.p, p) < step * 0.4,
        )
      )
        continue
      nodes.push({ p, from: n, ready: true })
    }
    if (nodes.length === start) break
    meet(start)
  }
  return nodes
}

// Splits the grown graph into strokes. The heaviest child continues its limb.
function strokesOf(nodes) {
  const kids = nodes.map(() => [])
  nodes.forEach((n, i) => n.from >= 0 && kids[n.from].push(i))
  const weight = nodes.map(() => 1)
  for (let i = nodes.length - 1; i > 0; i--) if (nodes[i].from >= 0) weight[nodes[i].from] += weight[i]
  const strokes = []
  const queue = []
  for (let i = 0; nodes[i]?.from < 0; i++)
    for (const k of kids[i]) queue.push({ from: i, first: k, parent: -1 })
  for (const { from, first, parent } of queue) {
    const line = [from]
    const index = strokes.length
    for (let i = first; i != null;) {
      line.push(i)
      const next = kids[i].sort((a, b) => weight[b] - weight[a])
      for (const other of next.slice(1)) queue.push({ from: i, first: other, parent: index })
      i = next[0]
    }
    strokes.push({ line, parent, weight: weight[first] })
  }
  return strokes
}

// About how many leafy twigs the side shoots of a branch have, as growSketch
// makes them.
function twigCount({ points, shoots, reach, hang }) {
  if (hang) return shoots
  const length = points.reduce((sum, p, i) => sum + gap(p, i ? points[i - 1] : [0, 0, 0]), 0),
    shoot = 0.27 * reach * length
  return shoots * (1 + clamp(Math.round(37 * shoot), 1, 5) * (1 + clamp(Math.floor(29 * shoot), 0, 4)))
}

export function fillCrown(sketch, options = {}) {
  const { shape = 'round', picture, seed = 1, foliage = 1, layers = 6, girth } = options
  if (!picture && !crownShapes.includes(shape))
    throw Error(`Choose a crown shape: ${crownShapes.join(', ')}`)
  const preset = picture ? {} : crownDefaults[shape]
  const value = (key, fallback) => {
    const x = options[key] ?? fallback,
      [lo, hi] = crownLimits[key]
    if (!Number.isFinite(x) || x < lo || x > hi)
      throw RangeError(`Invalid crown ${key}: use ${lo} to ${hi}`)
    return x
  }
  const limbs = options.limbs === 'new' ? [] : drawnLimbs(sketch ?? {})
  const room = branchLimit - limbs.length
  if (room < crownLimits.branches[0]) throw Error('Too many drawn branches for a crown. Cut some first.')
  const branches = Math.min(room, Math.round(value('branches', 60)))
  const depth = value('depth', 1),
    hang = value('hang', 0)
  if (!(foliage >= 0 && foliage <= 2)) throw RangeError(`Invalid crown ${'foliage'}: use ${0} to ${2}`)
  if (!(layers >= 2 && layers <= 12)) throw RangeError(`Invalid crown ${'layers'}: use ${2} to ${12}`)
  const random = dice(seed)
  // A drawn trunk stays as it is. Its crown follows the outline.
  const keep = options.trunk !== 'new' && sketch?.trunk
  const space = picture
    ? pictureSpace({ ...picture, depth, stem: keep && trunkAt([[0, 0, 0], ...keep.points]) })
    : shapeSpace({
        shape,
        width: value('width', preset.width),
        from: value('from', preset.from),
        lean: value('lean', 0),
        depth,
        count: Math.round(layers),
        random,
        stem: keep && trunkAt([[0, 0, 0], ...keep.points]),
      })
  let trunk = keep
  if (!keep) {
    // Wide crowns fork low, slim ones keep a leader to the top.
    const wide = (2 * space.box[0]) / (space.top - space.low)
    const share = shape === 'umbrella' && !picture ? 0.5 : clamp(1.02 - 0.24 * wide, 0.5, 0.88)
    const top = Math.min(0.93, space.low + (space.top - space.low) * share)
    const wobble = [random() * 6, random() * 6]
    trunk = {
      width: space.girth && girth ? tidy(clamp(space.girth / girth, 0.4, 3)) : 1,
      taper: 0.06,
      points: Array.from({ length: 9 }, (_, i) => {
        const y = (top * (i + 1)) / 9,
          [x, , z] = space.axis(y),
          sway = 0.009 * Math.min(1, i / 3)
        return [x + sway * Math.sin(y * 9 + wobble[0]), y, z + sway * Math.sin(y * 8 + wobble[1])].map(
          tidy,
        )
      }),
    }
  }
  trunk = { ...trunk, shoots: 0, foliage: 0 }
  const path = [[0, 0, 0], ...trunk.points]

  // How far the leaves go on above or below a place. Small gaps do not count.
  const seen = space.seen ?? ((x, y, z) => space.inside(x, y, z))
  const way = ([x, y, z], sign) => {
    let end = 0
    for (let d = 0; d < 1 && d - end < 0.06; d += 0.012) if (seen(x, y + sign * d, z)) end = d
    return end
  }
  // Fewer, wider spaced points give fewer and longer branches.
  const cloud = []
  const cell = picture && branches > 80 ? 0.026 : 0.036
  const [bx, bz] = space.box
  for (let y = space.low; y < space.top; y += cell)
    for (let x = -bx; x < bx; x += cell)
      for (let z = -bz; z < bz; z += cell) {
        const p = [x + random() * cell, y + random() * cell, z + random() * cell]
        // Hanging shoots fill the lower part, so branches stay near the top.
        if (space.inside(...p) && (!hang || way(p, 1) < 0.13 || random() > 0.9 * hang)) cloud.push(p)
      }
  if (cloud.length < 8) throw Error('This outline leaves no room for branches.')
  const most = 3200
  if (cloud.length > most) {
    for (let i = cloud.length - 1; i > 0; i--) {
      const j = Math.floor(random() * (i + 1))
      ;[cloud[i], cloud[j]] = [cloud[j], cloud[i]]
    }
    cloud.length = most
  }
  const step = 0.018
  const stem = spaced(path, step)
  const start = shape === 'weeping' && !picture ? 0.7 : space.low * 0.86
  const first = Math.min(
    stem.length - 2,
    Math.max(
      1,
      stem.findIndex((p) => p[1] >= Math.min(start, stem.at(-1)[1] * 0.92)),
    ),
  )
  const stems = hostStems(path, limbs, first, step)
  const pull = picture ? 0.1 : ({ weeping: -0.3, column: 0.55, vase: 0.35, cone: -0.02 }[shape] ?? 0.12)
  let grown,
    near,
    lo = picture ? 0.018 : 0.03,
    hi = 0.3
  // Branches that end in a gap of a picture are cut later, so they do not count.
  const lasting = ({ nodes, strokes }) =>
    picture
      ? strokes.filter((s) => s.line.slice(2).some((i) => space.inside(...nodes[i].p))).length
      : strokes.length
  // Find the spacing that uses the wanted number of branches.
  for (let i = 0; i < 9; i++) {
    near = (lo + hi) / 2
    const nodes = colonize(cloud, stems, {
      step,
      near,
      far: near * 3.2,
      pull,
      random: dice(seed + 7),
    })
    const strokes = strokesOf(nodes).filter((s) => s.line.length > 2)
    const fits = lasting({ nodes, strokes }) <= branches
    // Drawn limbs always start some twigs, however wide the spacing is.
    if (fits || (limbs.length && (!grown || lasting({ nodes, strokes }) < lasting(grown))))
      grown = { nodes, strokes, near }
    if (fits) hi = near
    else lo = near
  }
  // Leave out the lightest twigs. A twig is never heavier than its parent.
  if (grown && lasting(grown) > branches) {
    const order = grown.strokes.map((_, i) => i)
    order.sort((a, b) => grown.strokes[b].weight - grown.strokes[a].weight || a - b)
    const keep = new Set(order.slice(0, branches))
    grown.strokes = grown.strokes.filter((_, i) => keep.has(i))
  }
  if (!grown) throw Error('This outline leaves no room for branches.')
  near = grown.near

  const lengths = (points) => {
    const out = [0]
    for (let i = 1; i < points.length; i++) out.push(out[i - 1] + gap(points[i], points[i - 1]))
    return out
  }
  // Growth stops a little before the last points. Carry each tip on to the
  // edge, or a crown with few branches would be smaller than its outline.
  const lines = grown.strokes.map((s) => {
    const line = s.line.map((i) => grown.nodes[i].p)
    const way = sub(line.at(-1), line.at(-3)),
      l = size(way)
    for (let d = 0; l && d < near * 1.4; d += step) {
      const p = line.at(-1).map((x, k) => x + (way[k] / l) * step)
      if (!space.inside(...p)) break
      line.push(p)
    }
    return line
  })
  const known = new Map()
  const above = Math.max(0, ...limbs.map((row) => row.id))
  const heaviest = Math.max(...grown.strokes.map((s) => s.weight))
  const result = []
  // Strokes know their parents by list position before short ones were left out.
  const all = strokesOf(grown.nodes)
  const place = new Map(all.map((s, i) => [s.line[1], i]))
  grown.strokes.forEach((s, i) => known.set(place.get(s.line[1]), i + 1))
  // A branch that ends in a gap of the outline would be a tuft on bare wood.
  // Trim it back. Children come after their parents, so go from the end.
  const gone = new Set(),
    forks = new Map()
  for (let i = lines.length - 1; i >= 0; i--) {
    const { parent, line: ids } = grown.strokes[i],
      line = lines[i],
      least = (forks.get(i + 1) ?? 0) + 1
    while (line.length > least && !space.inside(...line.at(-1))) line.pop()
    if (line.length < 3) {
      if (least === 1) {
        gone.add(i + 1)
        continue
      }
      line.push(grown.nodes[ids[2]].p)
    }
    const host = known.get(parent)
    if (host)
      forks.set(host, Math.max(forks.get(host) ?? 0, grown.strokes[host - 1].line.indexOf(ids[0])))
  }
  grown.strokes.forEach((s, i) => {
    const line = lines[i],
      base = line[0]
    const parent = s.parent < 0 ? 0 : known.get(s.parent)
    if (parent === undefined) return
    const root = grown.nodes[s.line[0]]
    let { t } = root
    if (parent) {
      const along = lengths(lines[parent - 1])
      t = along[grown.strokes[parent - 1].line.indexOf(s.line[0])] / along.at(-1)
    }
    const length = lengths(line).at(-1)
    if (gone.has(i + 1)) return
    const count = clamp(Math.round(length / 0.045), 2, 14)
    const falls = [0.4, 0.7, 1].map((u) => way(line[Math.round(u * (line.length - 1))], -1))
    const fall = tidy(Math.min(hangLimits[1], (hang * falls.reduce((sum, d) => sum + d)) / 3))
    const points = Array.from({ length: count }, (_, k) => {
      const f = ((k + 1) / count) * (line.length - 1),
        n = Math.min(line.length - 2, Math.floor(f))
      const p = sub(mix(line[n], line[n + 1], f - n), base)
      // Hanging branches arch over towards their tips.
      if (hang) p[1] -= Math.min(0.3 * length, 0.8 * (p[1] + base[1])) * hang * ((k + 1) / count) ** 2.4
      return p.map(tidy)
    })
    result.push({
      id: above + i + 1,
      parent: parent ? above + parent : root.stem,
      path: [],
      t: tidy(clamp(t, 0, 1)),
      points,
      width: tidy(clamp(0.75 + 1.1 * Math.sqrt(s.weight / heaviest), 0.2, 3)),
      taper: 0.08,
      shoots:
        fall > 0.02
          ? clamp(Math.round(length / 0.014), 6, 16)
          : clamp(Math.round(length / (near * 0.42)), 3, 9),
      reach: tidy(clamp((near * (picture ? 2 : 3)) / length, 0.2, 2)),
      foliage,
      ...(fall > 0.02 && { hang: fall }),
      variation: 0,
      grown: true,
    })
  })
  // Children come after their parents, so the last ones can always go.
  result.length = Math.min(result.length, branches)
  // Wide crowns have long shoots with many twigs. Fewer of them do the same.
  const twigs = result.reduce((sum, row) => sum + twigCount(row), 0)
  if (twigs > 3800)
    for (const row of result) row.shoots = Math.max(2, Math.round((row.shoots * 3800) / twigs))
  // Small shoots close the crown around the top of the trunk.
  const last = Math.max(...trunk.points.map((p) => p[1]))
  const from = clamp(1 - (near * 1.6) / last, 0.6, 0.94)
  const sprays = Array.from({ length: 16 }, (_, i) => {
    const u = (i + 0.5) / 16,
      angle = i * 2.39996
    const out = 0.9 - 0.55 * u,
      l = near * (0.75 - 0.3 * u) * (picture ? 0.75 : 1)
    const rise = shape === 'weeping' && !picture ? -0.35 : 0.45 + 0.35 * u
    const to = [out * Math.cos(angle), rise, out * Math.sin(angle)]
    const k = l / size(to)
    return {
      parent: 0,
      path: [],
      t: tidy(from + (0.995 - from) * u),
      to: to.map((x) => tidy(x * k)),
      ...(!foliage && { bare: true }),
    }
  })
  // Shoots that were sprayed on a drawn stem stay too.
  const held = new Set(limbs.map((row) => row.id))
  const mine = (sketch?.sprays ?? []).filter((row) => held.has(row.parent))
  // Only where the top is inside the outline, not on bare wood below a layer.
  const tip = trunk.points.at(-1)
  const shoots = [...mine, ...(space.inside(...tip) ? sprays : [])].slice(0, sprayLimit)
  return { trunk, branches: [...limbs, ...result], ...(shoots.length && { sprays: shoots }) }
}
