import { branchLimit, sprayLimit } from './branch-sketch.js'
import { turnKnots } from './branch-curve.js'

// A copy remembers where it came from: { of, axis } is a mirror image across the
// plane with that normal, { of, axis, turn } a rotation in degrees.
export const spreadLimits = { count: [2, 12], angle: [20, 360] }
const round = (x) => Math.round(x * 1e5) / 1e5
const dot = (a, b) => a.reduce((sum, v, i) => sum + v * b[i], 0)
const scale = (a, s) => a.map((v) => v * s)
const add = (a, b) => a.map((v, i) => v + b[i])
const cross = ([a, b, c], [x, y, z]) => [b * z - c * y, c * x - a * z, a * y - b * x]
const unit = (a) => scale(a, 1 / (Math.hypot(...a) || 1))
export const nextId = (sketch) => Math.max(0, ...sketch.branches.map((b) => b.id)) + 1

export function place({ axis, turn }, v) {
  if (turn == null) return add(v, scale(axis, -2 * dot(v, axis)))
  const angle = (turn * Math.PI) / 180
  return add(
    add(scale(v, Math.cos(angle)), scale(cross(axis, v), Math.sin(angle))),
    scale(axis, dot(axis, v) * (1 - Math.cos(angle))),
  )
}
const back = ({ axis, turn }) => (turn == null ? { axis } : { axis, turn: -turn })
const exact = ({ axis, turn }) => ({ axis: axis.map(round), ...(turn != null && { turn: round(turn) }) })
function placed(how, { points, knots }) {
  const move = (v) => place(how, v).map(round)
  return { points: points.map(move), ...(knots && { knots: turnKnots(knots, move) }) }
}

// The copies around a stem for a stroke that leaves it towards `out`.
export function arrange({ mode, count, angle }, stem, out) {
  const axis = unit(stem)
  if (mode === 'mirror') {
    let normal = add(out, scale(axis, -dot(out, axis)))
    if (Math.hypot(...normal) < 0.01 * Math.hypot(...out))
      normal = cross(axis, Math.abs(axis[0]) < 0.9 ? [1, 0, 0] : [0, 0, 1])
    return [exact({ axis: unit(normal) })]
  }
  if (mode !== 'fan') return []
  const step = angle >= 360 ? 360 / count : angle / (count - 1)
  // Left and right in turn, so the stroke stays in the middle of its fan.
  return Array.from({ length: count - 1 }, (_, i) =>
    exact({ axis, turn: step * Math.ceil((i + 1) / 2) * (i % 2 ? -1 : 1) }),
  )
}

// Copies a branch with everything that grows on it.
export function copyFork(sketch, id, copies) {
  const owners = new Set([id])
  const family = sketch.branches.filter((b) => {
    if (owners.has(b.parent)) owners.add(b.id)
    return owners.has(b.id)
  })
  const branches = [...sketch.branches]
  if (branches.length + family.length * copies.length > branchLimit)
    throw Error('Not enough room for the copies of this branch.')
  const sprays = sketch.sprays && [...sketch.sprays]
  let newId = nextId(sketch)
  for (const how of copies) {
    const remap = new Map()
    for (const b of family) {
      remap.set(b.id, newId)
      branches.push({
        ...b,
        ...placed(how, b),
        id: newId++,
        parent: remap.get(b.parent) ?? b.parent,
        copy: { of: b.id, ...how },
      })
    }
    for (const row of sketch.sprays ?? [])
      if (remap.has(row.parent))
        sprays.push({ ...row, parent: remap.get(row.parent), to: place(how, row.to).map(round) })
  }
  return { ...sketch, branches, ...(sprays && { sprays: sprays.slice(0, sprayLimit) }) }
}

// Every branch linked to this one, with the step that leads there from another one.
export function linked(sketch, id) {
  const found = [],
    seen = new Set([id]),
    queue = [{ id, apply: (v) => v }]
  for (const from of queue) {
    for (const row of sketch.branches) {
      const ways = []
      if (row.copy?.of === from.id) ways.push([row.id, row.copy])
      if (row.id === from.id && row.copy) ways.push([row.copy.of, back(row.copy)])
      for (const [next, how] of ways) {
        if (seen.has(next)) continue
        seen.add(next)
        const step = { id: next, from: from.id, how, apply: (v) => place(how, from.apply(v)) }
        queue.push(step)
        found.push(step)
      }
    }
  }
  return found
}

// Writes an edited branch and gives its linked copies the same change.
export function replaceBranch(sketch, value) {
  const old = sketch.branches.find((b) => b.id === value.id)
  const next = new Map([[value.id, { ...value }]])
  const spot = (b) => [b.parent, b.t, ...b.path].join()
  for (const { id, from, how } of linked(sketch, value.id)) {
    const row = sketch.branches.find((b) => b.id === id),
      source = next.get(from)
    const { knots: _, leafSize, leafColour, ...plain } = { ...row, ...source }
    next.set(id, {
      ...plain,
      ...(source.leafSize && { leafSize }),
      ...(source.leafColour && { leafColour }),
      ...placed(how, source),
      id,
      parent: row.parent,
      path: row.path,
      t: row.t === old.t ? value.t : row.t,
      ...(spot(row) === spot(old) && { parent: value.parent, path: value.path }),
      variation: row.variation === old.variation ? value.variation : row.variation,
      copy: row.copy,
    })
    if (!row.copy) delete next.get(id).copy
  }
  // An edited branch of a crown is a drawn one from now on, and the next crown keeps it.
  for (const row of next.values()) delete row.grown
  return { ...sketch, branches: sketch.branches.map((b) => next.get(b.id) ?? b) }
}

// A new branch on a linked parent also grows on the copies of that parent.
export function addBranch(sketch, branch, copies) {
  const parents = branch.parent ? linked(sketch, branch.parent) : []
  if (!parents.length) {
    const next = { ...sketch, branches: [...sketch.branches, branch] }
    return copies.length ? copyFork(next, branch.id, copies) : next
  }
  if (sketch.branches.length + parents.length + 1 > branchLimit)
    throw Error('Not enough room for the copies of this branch.')
  const rows = new Map([[branch.parent, branch]])
  for (const { id, from, how } of parents) {
    const source = rows.get(from)
    rows.set(id, {
      ...branch,
      ...placed(how, source),
      id: branch.id + rows.size,
      parent: id,
      copy: { ...how, of: source.id },
    })
  }
  return { ...sketch, branches: [...sketch.branches, ...rows.values()] }
}

export function unlink(sketch, id) {
  const group = new Set([id, ...linked(sketch, id).map((s) => s.id)])
  const branches = sketch.branches.map((b) => {
    if (!group.has(b.id) || !b.copy) return b
    const { copy: _, ...own } = b
    return own
  })
  return { ...sketch, branches }
}
