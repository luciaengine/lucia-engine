// Draws a tree in steps, for scripts and agents. Each step takes the drawing
// from the one before. Points and lengths are shares of the tree height.
import { branchSketch, sprayLimit, withoutBranch } from './branch-sketch.js'
import {
  addBranch,
  arrange,
  copyFork,
  nextId,
  replaceBranch,
  spreadLimits,
  unlink,
} from './branch-symmetry.js'
import { pieceLimits, placeCard, placePiece, takePiece } from './branch-pieces.js'
import { crownLimits, fillCrown } from './branch-fill.js'

const strokeKeys = [
  'points',
  'knots',
  'width',
  'taper',
  'shoots',
  'reach',
  'hang',
  'foliage',
  'variation',
  'leafSize',
  'leafColour',
]
const copyKeys = ['mode', 'count', 'angle']
export const drawSteps = {
  trunk: [...strokeKeys, 'from'],
  branch: ['parent', 'path', 't', ...strokeKeys, ...copyKeys],
  change: ['branch', 'parent', 't', 'from', ...strokeKeys],
  copy: ['branch', ...copyKeys],
  unlink: ['branch'],
  cut: ['branch'],
  crown: ['shape', ...Object.keys(crownLimits), 'layers', 'seed', 'foliage', 'trunk', 'limbs'],
  place: ['branch', 'parent', 't', 'to', 'turn', 'size', 'flip'],
  card: ['parent', 't', 'to', 'card', 'turn'],
  leaves: ['branch', 'amount', 'size', 'colour'],
  spray: ['branch', 'from', 'to', 'count', 'length', 'bare', 'seed'],
  erase: ['branch'],
  clear: [],
}
// What an agent reads before it draws.
export const drawHelp = {
  units:
    'points, lengths and widths are shares of the tree height, +Y up. points are offsets from the start.',
  trunk:
    'points of a new stem from the ground. width, taper, shoots, foliage and hang are optional. hang is the length of side shoots that fall straight down, 0 to 0.6.',
  branch:
    'grows at t (0 to 1) along stem parent, 0 is the trunk. mode mirror or fan repeats it around the stem.',
  change: 'new values for one branch and its linked copies. branch 0 is the trunk.',
  copy: 'mode mirror, or mode fan with count and angle. copies stay linked until unlink.',
  crown:
    'fills a shape with branches, or the reference pictures with shape picture. foliage 0 grows wood only. drawn trunks and limbs stay and carry the crown. trunk new replaces the trunk, limbs new the limbs. hang 0 to 1 lets the shoots fall in strands to the lower edge.',
  place:
    'puts a copy of a branch with everything on it at t along stem parent. to is the direction, turn rolls it about itself in degrees, size scales it, flip mirrors it.',
  card: 'puts a branch card at t along stem parent. the length of to is its size. make its picture with treegen_card first.',
  leaves:
    'amount 0 to 2 for one branch, or for the entire drawing. size 0.3 to 3 and a hex colour change the leaves of a branch.',
  spray: 'count small shoots of a length, between from and to on one stem. bare leaves out the leaves.',
  erase:
    'removes sprayed shoots. cut removes a branch with everything on it. clear removes the drawing.',
}
const has = (row, key) => row[key] !== undefined
const pick = (row, keys) => Object.fromEntries(keys.filter((k) => has(row, k)).map((k) => [k, row[k]]))
function range(value, [lo, hi], name) {
  if (!Number.isFinite(value) || value < lo || value > hi)
    throw RangeError(`${name} must be ${lo} to ${hi}`)
  return value
}

// The direction of a stem. Without a drawn trunk, the generated one points up.
function flow(sketch, id, t) {
  const stroke = id ? sketch.branches.find((b) => b.id === id) : sketch.trunk
  if (!stroke) return [0, 1, 0]
  const path = [[0, 0, 0], ...stroke.points]
  const steps = path.slice(1).map((p, i) => p.map((v, k) => v - path[i][k]))
  let left = t * steps.reduce((sum, v) => sum + Math.hypot(...v), 0)
  const step = steps.find((v) => (left -= Math.hypot(...v)) <= 0) ?? steps.at(-1)
  const l = Math.hypot(...step) || 1
  return step.map((v) => v / l)
}

// Shoots at even distances around a stretch of a stem.
export function sprayStem(
  sketch,
  { branch = 0, from = 0.3, to = 1, count = 24, length = 0.06, bare = false, seed = 0 },
) {
  range(count, [1, sprayLimit], 'count')
  range(length, [0.005, 0.3], 'length')
  range(from, [0, 1], 'from')
  range(to, [from, 1], 'to')
  const round = (x) => Math.round(x * 1e5) / 1e5
  const rows = Array.from({ length: Math.round(count) }, (_, i) => {
    const t = from + ((i + 0.5) / count) * (to - from),
      [x, y, z] = flow(sketch, branch, t)
    // Two directions across the stem.
    const a = Math.abs(y) > 0.9 ? [1, 0, 0] : [0, 1, 0]
    const u = [y * a[2] - z * a[1], z * a[0] - x * a[2], x * a[1] - y * a[0]],
      l = Math.hypot(...u)
    const v = [y * u[2] - z * u[1], z * u[0] - x * u[2], x * u[1] - y * u[0]]
    const angle = i * 2.39996 + seed * 1.7,
      size = length * (0.85 + 0.3 * Math.abs(Math.sin(i * 12.9 + seed)))
    const dir = [x, y, z].map(
      (f, k) =>
        ((u[k] * Math.cos(angle) + v[k] * Math.sin(angle)) / l) * 0.8 + f * 0.5 + (k === 1 ? 0.2 : 0),
    )
    const d = Math.hypot(...dir)
    return {
      parent: branch,
      path: [],
      t: round(t),
      to: dir.map((q) => round((q / d) * size)),
      ...(bare && { bare }),
    }
  })
  return { ...sketch, sprays: [...(sketch.sprays ?? []), ...rows] }
}

const actions = {
  trunk: (sketch, step) => ({ ...sketch, trunk: pick(step, drawSteps.trunk) }),
  branch(sketch, { mode, count = 3, angle = 360, ...row }) {
    const id = nextId(sketch)
    const { branches } = branchSketch({
      branches: [{ parent: 0, path: [], ...pick(row, ['t', ...strokeKeys]), id }],
    })
    const branch = { ...branches[0], parent: row.parent ?? 0, path: row.path ?? [] }
    if (branch.parent && !sketch.branches.some((b) => b.id === branch.parent))
      throw Error(`No branch ${branch.parent}`)
    return addBranch(sketch, branch, copies(sketch, branch, { mode, count, angle }))
  },
  change(sketch, { branch = 0, ...step }) {
    const patch = pick(step, drawSteps.change.slice(1))
    if (has(patch, 'points')) patch.knots = undefined
    if (!branch) {
      if (!sketch.trunk) throw Error('This tree has no drawn trunk')
      return { ...sketch, trunk: { ...sketch.trunk, ...patch } }
    }
    const next = { ...one(sketch, branch), ...patch }
    if (has(patch, 'parent')) next.path = []
    const [clean] = branchSketch({ branches: [{ ...next, parent: 0, copy: undefined }] }).branches
    return replaceBranch(sketch, {
      ...clean,
      parent: next.parent,
      ...(next.copy && { copy: next.copy }),
    })
  },
  copy(sketch, { branch, mode = 'mirror', count = 3, angle = 360 }) {
    const row = one(sketch, branch)
    return copyFork(sketch, branch, copies(sketch, row, { mode, count, angle }))
  },
  unlink: (sketch, { branch }) => unlink(sketch, one(sketch, branch).id),
  cut: (sketch, { branch }) => withoutBranch(sketch, one(sketch, branch).id),
  crown(sketch, { shape = 'round', ...step }, { picture, girth }) {
    if (shape === 'picture' && !picture) throw Error('Add a reference picture first.')
    return fillCrown(sketch, { ...step, shape, girth, ...(shape === 'picture' && { picture }) })
  },
  place(sketch, { branch, parent = 0, t, to, turn = 0, size = 1, flip = false }) {
    one(sketch, branch)
    if (parent) one(sketch, parent)
    range(size, pieceLimits.size, 'size')
    if (!Array.isArray(to) || !Math.hypot(...to)) throw Error('Give a direction in to')
    return placePiece(sketch, takePiece(sketch, branch), { parent, t }, { to, turn, size, flip })
  },
  card(sketch, { parent = 0, t, to, card = 1, turn = 0 }) {
    if (parent) one(sketch, parent)
    if (!Array.isArray(to)) throw Error('Give a direction in to')
    return placeCard(sketch, { parent, t }, { to, card, turn })
  },
  leaves(sketch, { branch, amount = 1, size, colour }) {
    if (branch) one(sketch, branch)
    if (size !== undefined || colour !== undefined) {
      const look = {
        ...(size !== undefined && { leafSize: size }),
        ...(colour !== undefined && { leafColour: colour }),
      }
      return {
        ...sketch,
        ...(sketch.trunk && !branch && { trunk: { ...sketch.trunk, ...look } }),
        branches: sketch.branches.map((b) =>
          branch == null || b.id === branch ? { ...b, ...look } : b,
        ),
      }
    }
    const next = {
      ...sketch,
      branches: sketch.branches.map((b) =>
        branch == null || b.id === branch ? { ...b, foliage: amount } : b,
      ),
    }
    if (sketch.trunk?.shoots && !branch) next.trunk = { ...sketch.trunk, foliage: amount }
    if (sketch.sprays && branch == null)
      next.sprays = sketch.sprays.map(({ bare, ...row }) => (amount ? row : { ...row, bare: true }))
    return next
  },
  spray(sketch, step) {
    if (step.branch) one(sketch, step.branch)
    return sprayStem(sketch, step)
  },
  erase: (sketch, { branch }) => ({
    ...sketch,
    sprays: branch == null ? [] : (sketch.sprays ?? []).filter((row) => row.parent !== branch),
  }),
  clear: () => ({ branches: [] }),
}
function one(sketch, id) {
  const row = sketch.branches.find((b) => b.id === id)
  if (!row) throw Error(`No branch ${id}`)
  return row
}
function copies(sketch, { parent, t, points }, { mode, count, angle }) {
  if (mode === undefined || mode === 'off') return []
  if (mode !== 'mirror' && mode !== 'fan') throw Error('Use mode mirror or fan')
  range(count, spreadLimits.count, 'count')
  range(angle, spreadLimits.angle, 'angle')
  return arrange({ mode, count: Math.round(count), angle }, flow(sketch, parent, t), points.at(-1))
}

export function drawTree(sketch, steps, context = {}) {
  if (!Array.isArray(steps) || !steps.length || steps.length > 200)
    throw Error('Give 1 to 200 drawing steps')
  let next = sketch ?? { branches: [] }
  steps.forEach((step, i) => {
    try {
      const { do: name, ...rest } = step ?? {}
      if (!Object.hasOwn(drawSteps, name ?? '')) throw Error(`Unknown step ${name}`)
      for (const key of Object.keys(rest))
        if (!drawSteps[name].includes(key)) throw Error(`Unknown value ${key} for ${name}`)
      next = branchSketch(actions[name](next, rest, context))
    } catch (error) {
      throw Error(`Step ${i + 1}: ${error.message}`)
    }
  })
  return next
}
