// An editable stroke is a cubic spline through a few knots, in the same units as
// its points. The first knot is the attachment. Handles are relative to their knot.
//   auto    the curve picks the handles, no matter where the neighbours go
//   smooth  both handles stay on one line
//   free    each handle turns on its own, which allows a corner
export const knotKinds = ['auto', 'smooth', 'free']
export const knotLimit = 12

const round = (x) => Math.round(x * 1e5) / 1e5
const add = (a, b, s = 1) => a.map((v, i) => v + b[i] * s)
const sub = (a, b) => add(a, b, -1)
const scale = (a, s) => a.map((v) => v * s)
const size = (a) => Math.hypot(...a)
const mix = (a, b, t) => a.map((v, i) => v + (b[i] - v) * t)
const unit = (a, other) => (size(a) > 1e-9 ? scale(a, 1 / size(a)) : other ? unit(other) : [0, 1, 0])
const isAuto = (knot) => (knot.kind ?? 'auto') === 'auto'

// The handles of every knot, chosen or computed.
export function handles(knots) {
  const last = knots.length - 1
  // An end of the stroke has a single handle.
  const result = knots.map((k) => ({
    ...(!isAuto(k) && k.in && { in: k.in }),
    ...(!isAuto(k) && k.out && { out: k.out }),
  }))
  for (let i = 1; i < last; i++) {
    if (!isAuto(knots[i])) continue
    const a = sub(knots[i].p, knots[i - 1].p),
      b = sub(knots[i + 1].p, knots[i].p)
    const [la, lb] = [size(a), size(b)]
    const way = unit(add(scale(unit(a, b), lb), scale(unit(b, a), la)), b)
    result[i] = { in: scale(way, -la / 3), out: scale(way, lb / 3) }
  }
  // An end aims at the handle next to it, so the bend runs out evenly.
  const end = (i, next, side, facing) => {
    if (!isAuto(knots[i])) return
    const line = sub(knots[next].p, knots[i].p)
    const goal = result[next][facing]
    result[i] = { [side]: goal ? scale(add(line, goal), 0.5) : scale(line, 1 / 3) }
  }
  if (last === 1 && knots.every(isAuto)) {
    const third = scale(sub(knots[1].p, knots[0].p), 1 / 3)
    return [{ out: third }, { in: scale(third, -1) }]
  }
  end(0, 1, 'out', 'in')
  end(last, last - 1, 'in', 'out')
  return result
}

const segment = (knots, hands, i) => [
  knots[i].p,
  add(knots[i].p, hands[i].out),
  add(knots[i + 1].p, hands[i + 1].in),
  knots[i + 1].p,
]
function split([a, b, c, d], t) {
  const ab = mix(a, b, t),
    bc = mix(b, c, t),
    cd = mix(c, d, t)
  const left = mix(ab, bc, t),
    right = mix(bc, cd, t)
  return { ab, left, point: mix(left, right, t), right, cd }
}

const grain = 24
function trace(knots) {
  const hands = handles(knots)
  return knots.slice(1).map((_, i) => {
    const curve = segment(knots, hands, i)
    const spots = Array.from({ length: grain + 1 }, (_, k) => split(curve, k / grain).point)
    const reach = [0]
    for (let k = 1; k <= grain; k++) reach.push(reach[k - 1] + size(sub(spots[k], spots[k - 1])))
    return { spots, reach, length: reach[grain] }
  })
}

// The stroke points the generator grows from. Every knot is one of them.
export function curvePoints(knots, limit) {
  const parts = trace(knots)
  const total = parts.reduce((sum, { length }) => sum + length, 0)
  const wish = Math.min(limit, Math.max(5, Math.ceil(total * 32)))
  const counts = parts.map(({ length }) => Math.max(2, Math.round((wish * length) / (total || 1))))
  while (counts.reduce((a, b) => a + b) > limit) counts[counts.indexOf(Math.max(...counts))]--
  return parts.flatMap(({ spots, reach, length }, i) => {
    let k = 1
    return Array.from({ length: counts[i] }, (_, n) => {
      if (n === counts[i] - 1) return knots[i + 1].p.map(round)
      const goal = (length * (n + 1)) / counts[i]
      while (k < grain && reach[k] < goal) k++
      return mix(spots[k - 1], spots[k], (goal - reach[k - 1]) / (reach[k] - reach[k - 1] || 1)).map(
        round,
      )
    })
  })
}

// The place on the curve closest to a point.
export function closest(knots, p) {
  let best = { distance: Infinity }
  trace(knots).forEach(({ spots }, i) => {
    for (let k = 1; k <= grain; k++) {
      const line = sub(spots[k], spots[k - 1])
      const along = sub(p, spots[k - 1])
      const dot = line.reduce((sum, v, n) => sum + v * along[n], 0)
      const t = Math.min(1, Math.max(0, dot / (size(line) ** 2 || 1)))
      const distance = size(sub(p, mix(spots[k - 1], spots[k], t)))
      if (distance < best.distance) best = { distance, i, u: (k - 1 + t) / grain }
    }
  })
  return best
}

// Finds knots for a stroke drawn by hand: one more wherever the curve is furthest off.
export function fitKnots(points, tolerance = 0.004, most = 8) {
  const path = [[0, 0, 0], ...points]
  const last = path.length - 1
  if (last < 2) return path.map((p) => ({ p }))
  const chosen = new Set([0, Math.round(last / 2), last])
  for (;;) {
    const order = [...chosen].sort((a, b) => a - b)
    const knots = order.map((i) => ({ p: path[i] }))
    let worst = tolerance,
      at
    if (order.length < most)
      path.forEach((p, i) => {
        if (chosen.has(i)) return
        const { distance } = closest(knots, p)
        if (distance > worst) [worst, at] = [distance, i]
      })
    if (at == null) return knots
    chosen.add(at)
  }
}

// Writes out the handles of a knot, so nothing else can turn them.
function fixed(knots, i, kind = isAuto(knots[i]) ? 'smooth' : knots[i].kind) {
  const hand = handles(knots)[i]
  const result = { ...knots[i], kind }
  for (const side of ['in', 'out']) if (hand[side]) result[side] = hand[side].map(round)
  return result
}
const replace = (knots, i, knot) => knots.map((k, n) => (n === i ? knot : k))

function turn(knot, side, value) {
  const other = side === 'in' ? 'out' : 'in'
  const result = { ...knot, [side]: value.map(round) }
  if (knot.kind === 'smooth' && knot[other] && size(value) > 1e-9)
    result[other] = scale(unit(value), -size(knot[other])).map(round)
  return result
}

export function setKind(knots, i, kind) {
  if (kind === 'auto') {
    const { p, lock } = knots[i]
    return replace(knots, i, lock ? { p, lock } : { p })
  }
  let knot = fixed(knots, i, kind)
  // Two loose handles meet halfway when they become one line.
  if (kind === 'smooth' && knot.in && knot.out)
    knot = turn(knot, 'out', scale(unit(sub(unit(knot.out), unit(knot.in)), knot.out), size(knot.out)))
  return replace(knots, i, knot)
}

// A lock also keeps the handles, or a neighbour could still bend the curve here.
export function setLock(knots, i, lock) {
  if (lock) return replace(knots, i, { ...fixed(knots, i), lock: true })
  const { lock: _, ...knot } = knots[i]
  return replace(knots, i, knot)
}

export function addKnot(knots, i, u) {
  const curve = segment(knots, handles(knots), i)
  const { ab, left, point, right, cd } = split(curve, u)
  const p = point.map(round)
  const next = [...knots]
  let knot = { p }
  // Beside a chosen handle the curve keeps its exact shape. Automatic neighbours adapt.
  if (![knots[i], knots[i + 1]].every(isAuto)) {
    next[i] = { ...fixed(knots, i), out: sub(ab, knots[i].p).map(round) }
    next[i + 1] = { ...fixed(knots, i + 1), in: sub(cd, knots[i + 1].p).map(round) }
    knot = { p, kind: 'smooth', in: sub(left, point).map(round), out: sub(right, point).map(round) }
  }
  next.splice(i + 1, 0, knot)
  return next
}
export const removeKnot = (knots, i) => knots.filter((_, n) => n !== i)

// Moves a knot, one of its handles or the curve between two knots.
export function moveKnot(knots, { k, side, i, u }, delta) {
  if (side) {
    const knot = fixed(knots, k)
    return replace(knots, k, turn(knot, side, add(knot[side], delta)))
  }
  if (k != null) return replace(knots, k, { ...knots[k], p: add(knots[k].p, delta).map(round) })
  const free = [!knots[i].lock, !knots[i + 1].lock]
  if (!free[0] && !free[1]) return knots
  // Share the pull between both handles, mostly to the closer one.
  u = Math.min(0.85, Math.max(0.15, u))
  const share = free[0] && free[1] ? u * u * (3 - 2 * u) : free[1] ? 1 : 0
  const ends = [fixed(knots, i), fixed(knots, i + 1)]
  const result = [...knots]
  if (free[0])
    result[i] = turn(ends[0], 'out', add(ends[0].out, delta, (1 - share) / (3 * u * (1 - u) ** 2)))
  if (free[1]) result[i + 1] = turn(ends[1], 'in', add(ends[1].in, delta, share / (3 * u * u * (1 - u))))
  return result
}

export function turnKnots(knots, rotate) {
  return knots.map((knot) => {
    const result = { ...knot }
    for (const key of ['p', 'in', 'out']) if (knot[key]) result[key] = rotate(knot[key])
    return result
  })
}
