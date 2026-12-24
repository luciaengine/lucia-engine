// A pencil stroke is a small set of 3D offsets in units of specimen height.
// Its implicit first point is the attachment. Never persist screen positions,
// generated vertex indices or a second copy of the tree.
export const branchLimit = 96
export const pointLimit = 32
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
function stroke(value, trunk) {
  check(value && typeof value === 'object', 'stroke')
  const { points } = value
  check(Array.isArray(points) && points.length > 0 && points.length <= pointLimit, 'point count')
  let previous = [0, 0, 0],
    length = 0
  const clean = []
  for (const point of points) {
    check(Array.isArray(point) && point.length === 3, 'point')
    const xyz = point.map((x) => number(x, -4, 4, 'coordinate'))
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
    width: number(value.width ?? 1, 0.2, 3, 'width'),
    taper: number(value.taper ?? 0.06, 0.01, 0.8, 'taper'),
    shoots: number(value.shoots ?? (trunk ? 0 : 6), 0, 16, 'shoots', true),
    reach: number(value.reach ?? 1, 0.2, 2, 'shoot length'),
    foliage: number(value.foliage ?? (trunk ? 0 : 1), 0, 2, 'foliage'),
    variation: number(value.variation ?? 0, 0, 1000000, 'variation', true),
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
    })
    ids.add(id)
  }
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
  extend(layout.end)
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
  return { ...sketch, branches }
}
