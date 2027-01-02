// Reusable branches. A piece is one branch with everything that grows on it,
// kept apart from the tree. Placing it turns and scales every stroke in it.
import { hangLimits, branchLimit, branchSketch, sprayLimit } from './branch-sketch.js'
import { turnKnots } from './branch-curve.js'
import { nextId } from './branch-symmetry.js'

export const pieceLimits = { size: [0.2, 4], turn: [-180, 180] }
const round = (x) => Math.round(x * 1e5) / 1e5
const cross = ([a, b, c], [x, y, z]) => [b * z - c * y, c * x - a * z, a * y - b * x]
const unit = (v) => {
  const l = Math.hypot(...v) || 1
  return v.map((x) => x / l)
}
const mix = (rows, [a, b, c]) => rows[0].map((_, k) => rows[0][k] * a + rows[1][k] * b + rows[2][k] * c)

// Along the branch, across it, and the side of it that faces the sky.
export function pieceFrame(tip, turn = 0) {
  const along = unit(tip)
  const flat = Math.hypot(along[0], along[2]) > 0.04
  const across = unit(cross(along, flat ? [0, 1, 0] : [0, 0, 1]))
  const sky = cross(across, along)
  const a = (turn * Math.PI) / 180,
    cos = Math.cos(a),
    sin = Math.sin(a)
  return [
    along,
    across.map((v, k) => v * cos + sky[k] * sin),
    sky.map((v, k) => v * cos - across[k] * sin),
  ]
}

export function takePiece(sketch, id) {
  const stem = sketch.branches.find((b) => b.id === id)
  if (!stem) throw Error(`No branch ${id}`)
  const owners = new Set([id])
  const family = sketch.branches.filter((b) => {
    if (owners.has(b.parent)) owners.add(b.id)
    return owners.has(b.id)
  })
  const plain = ({ copy, grown, ...row }) => row
  return {
    branches: family.map((b) => (b === stem ? { ...plain(b), parent: 0, path: [], t: 0 } : plain(b))),
    sprays: (sketch.sprays ?? []).filter((row) => owners.has(row.parent)),
  }
}

// `to` is the way the piece should point. Its length does not matter.
export function placePiece(
  sketch,
  piece,
  { parent = 0, path = [], t },
  { to, turn = 0, size = 1, flip },
) {
  const [stem] = piece.branches
  if (sketch.branches.length + piece.branches.length > branchLimit)
    throw Error(`Not enough room for this piece. A tree can have ${branchLimit} drawn branches.`)
  const old = sketch.sprays ?? []
  if (old.length + piece.sprays.length > sprayLimit)
    throw Error(`Not enough room for this piece. A tree can hold up to ${sprayLimit} sprayed shoots.`)
  const from = pieceFrame(stem.points.at(-1)),
    goal = pieceFrame(to, turn)
  if (flip) goal[1] = goal[1].map((v) => -v)
  const move = (v) =>
    mix(
      goal,
      from.map((axis) => size * axis.reduce((sum, x, k) => sum + x * v[k], 0)),
    ).map(round)
  const ids = new Map(piece.branches.map((b, i) => [b.id, nextId(sketch) + i]))
  const branches = piece.branches.map((b) => ({
    ...b,
    points: b.points.map(move),
    ...(b.knots && { knots: turnKnots(b.knots, move) }),
    ...(b.hang && { hang: Math.min(hangLimits[1], round(b.hang * size)) }),
    id: ids.get(b.id),
    ...(b === stem ? { parent, path, t } : { parent: ids.get(b.parent) }),
  }))
  const sprays = piece.sprays.map((row) => ({
    ...row,
    parent: ids.get(row.parent),
    to: move(row.to),
    ...(row.card && flip && { turn: -(row.turn ?? 0) }),
  }))
  return branchSketch({
    ...sketch,
    branches: [...sketch.branches, ...branches],
    ...((old.length || sprays.length) && { sprays: [...old, ...sprays] }),
  })
}

export function placeCard(sketch, { parent = 0, path = [], t }, { to, card = 1, turn = 0 }) {
  if ((sketch.sprays?.length ?? 0) >= sprayLimit)
    throw Error(`A tree can hold up to ${sprayLimit} sprayed shoots.`)
  const row = { parent, path, t, to: to.map(round), card, turn: round(turn) }
  return branchSketch({ ...sketch, sprays: [...(sketch.sprays ?? []), row] })
}
