import { curvePoints, knotKinds, knotLimit } from './branch-curve.js'

// A pencil stroke is a small set of 3D offsets in units of specimen height.
// Its implicit first point is the attachment. Never persist screen positions,
// generated vertex indices or a second copy of the tree.
export const branchLimit = 192
export const pointLimit = 32
export const sprayLimit = 600
const check = (ok, field) => {
  if (!ok) throw Error('Invalid branch sketch: ' + field)
}
function number(value, min, max, field, whole = false) {
  check(
    Number.isFinite(value) && value >= min && value <= max && (!whole || Number.isInteger(value)),
    field,
  )
  return value
}
const vector = (value, field) => {
  check(Array.isArray(value) && value.length === 3, field)
  return value.map((x) => number(x, -4, 4, field))
}
// Knots are what people edit in Shape mode. The points always follow from them.
function spline(value) {
  check(Array.isArray(value) && value.length > 1 && value.length <= knotLimit, 'knot count')
  return value.map((row, i) => {
    check(row && typeof row === 'object', 'knot')
    const { kind = 'auto', lock } = row
    check(knotKinds.includes(kind), 'knot kind')
    const knot = { p: vector(row.p, 'knot') }
    check(i || !knot.p.some(Boolean), 'the first knot is the attachment')
    if (kind !== 'auto') {
      knot.kind = kind
      if (i) knot.in = vector(row.in, 'handle')
      if (i < value.length - 1) knot.out = vector(row.out, 'handle')
    }
    if (lock) knot.lock = true
    return knot
  })
}
// Leaves of one stem that differ from the rest of the tree.
export const leafSizes = [0.3, 3]
function leafLook({ leafSize, leafColour }) {
  if (leafColour != null)
    check(typeof leafColour === 'string' && /^#[0-9a-f]{6}$/i.test(leafColour), 'leaf colour')
  const size = leafSize == null ? 1 : number(leafSize, ...leafSizes, 'leaf size')
  return { ...(size !== 1 && { leafSize: size }), ...(leafColour != null && { leafColour }) }
}
// Side shoots can fall in long strands. The value is their length.
export const hangLimits = [0, 0.6]
function stroke(value, trunk) {
  const hang = value?.hang == null ? 0 : number(value.hang, ...hangLimits, 'hang')
  check(value && typeof value === 'object', 'stroke')
  const knots = value.knots && spline(value.knots)
  const points = knots ? curvePoints(knots, pointLimit) : value.points
  check(Array.isArray(points) && points.length > 0 && points.length <= pointLimit, 'point count')
  let previous = [0, 0, 0],
    length = 0
  const clean = []
  for (const point of points) {
    const xyz = vector(point, 'coordinate')
    const d = Math.hypot(...xyz.map((x, k) => x - previous[k]))
    if (d < 0.00001) continue
    length += d
    previous = xyz
    clean.push(xyz)
  }
  check(length >= 0.002 && length <= 10, 'length')
  if (trunk) check(clean.some((v) => v[1] > 0.025) && clean[0][1] > 0, 'draw the trunk upwards')
  return {
    points: clean,
    ...(knots && { knots }),
    width: number(value.width ?? 1, 0.2, 3, 'width'),
    taper: number(value.taper ?? 0.06, 0.01, 0.8, 'taper'),
    shoots: number(value.shoots ?? (trunk ? 0 : 6), 0, 16, 'shoots', true),
    reach: number(value.reach ?? 1, 0.2, 2, 'shoot length'),
    foliage: number(value.foliage ?? (trunk ? 0 : 1), 0, 2, 'foliage'),
    variation: number(value.variation ?? 0, 0, 1000000, 'variation', true),
    ...(hang > 0 && { hang }),
    ...leafLook(value),
    ...(trunk && value.from != null && { from: number(value.from, 0.05, 0.9, 'crown start') }),
  }
}
// Links a mirrored or turned copy to its original, so Studio can edit them together.
function link(value) {
  check(value && typeof value === 'object', 'copy')
  const { of, axis, turn } = value
  return {
    of: number(of, 1, 1000000, 'copy', true),
    axis: vector(axis, 'copy axis'),
    ...(turn != null && { turn: number(turn, -360, 360, 'copy angle') }),
  }
}
export function branchSketch(input) {
  check(input && typeof input === 'object' && !Array.isArray(input), 'recipe')
  const result = { branches: [] }
  if (input.trunk) result.trunk = stroke(input.trunk, true)
  const branches = input.branches ?? []
  check(Array.isArray(branches) && branches.length <= branchLimit, 'branch count')
  const ids = new Set([0])
  for (const row of branches) {
    check(row && typeof row === 'object', 'branch')
    const { id, parent = 0, path = [], t } = row
    number(id, 1, 1000000, 'id', true)
    check(!ids.has(id) && ids.has(parent), 'missing parent, cycle or duplicate id')
    check(Array.isArray(path) && path.length <= 12, 'attachment')
    result.branches.push({
      id,
      parent,
      path: Array.from(path, (n) => number(n, 0, 65535, 'limb', true)),
      t: number(t, 0, 1, 'attachment'),
      ...stroke(row, false),
      ...(row.copy && { copy: link(row.copy) }),
      ...(row.grown && { grown: true }),
    })
    ids.add(id)
  }
  const sprays = input.sprays ?? []
  check(Array.isArray(sprays) && sprays.length <= sprayLimit, 'spray count')
  if (sprays.length)
    result.sprays = sprays.map((row) => {
      check(row && typeof row === 'object', 'spray')
      const { parent = 0, path = [], t, to, bare, card, turn = 0 } = row
      check(ids.has(parent), 'spray without a parent')
      check(Array.isArray(path) && path.length <= 12, 'attachment')
      const tip = vector(to, 'spray')
      check(Math.hypot(...tip) >= 0.002, 'spray length')
      return {
        parent,
        path: Array.from(path, (n) => number(n, 0, 65535, 'limb', true)),
        t: number(t, 0, 1, 'attachment'),
        to: tip,
        ...(bare && { bare: true }),
        // A branch card: one of the pictures of the tree, turned about its stem.
        ...(card != null && {
          card: number(card, 1, 3, 'card', true),
          turn: number(turn, -360, 360, 'card turn'),
        }),
        ...leafLook(row),
      }
    })
  // A copy outlives the branch it was made from.
  for (const row of result.branches) if (row.copy && !ids.has(row.copy.of)) delete row.copy
  return result
}

// Index each limb by its sequence of forks from a known stem. Adding roots,
// changing ring detail or inserting another stroke doesn't renumber an anchor.
// The editor reads the same hierarchy from the worker's packed growth grids.
export function branchHierarchy(links, layout) {
  const nodes = [],
    stems = new Map()
  function add(grid, owner) {
    const host = nodes[links[grid * 3]]
    const path = owner != null ? [] : [...host.path, host.children.length]
    const node = { grid, owner: owner ?? host.owner, path, children: [] }
    if (owner != null) stems.set(owner, node)
    else host.children.push(node)
    nodes[grid] = node
  }
  add(0, 0)
  let next = layout.first
  function extend(end) {
    for (; next < end; next++) {
      const owner = layout.stems[next]
      if (owner != null || nodes[links[next * 3]]) add(next, owner)
    }
  }
  extend(Math.min(layout.end, layout.sprays ?? Infinity))
  function resolve({ parent, path }) {
    let host = stems.get(parent)
    for (const i of path) {
      // A reduced fork count can remove a parent. Keep the stroke on the
      // deepest surviving ancestor, without rewriting the saved address.
      if (!host.children[i]) break
      host = host.children[i]
    }
    return host.grid
  }
  return { nodes, extend, resolve }
}

export function withoutBranch(sketch, id) {
  const removed = new Set([id])
  const branches = sketch.branches.filter((row) => {
    if (removed.has(row.parent)) removed.add(row.id)
    return !removed.has(row.id)
  })
  const sprays = sketch.sprays?.filter((row) => !removed.has(row.parent))
  return { ...sketch, branches, ...(sprays && { sprays }) }
}
