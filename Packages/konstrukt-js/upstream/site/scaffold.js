import { Vector3 } from 'three'
import { counts, measures } from '../limits.js'

/** The foot is the midpoint between the stiles. Heading zero climbs along +X. */
export function timberLadder(s, { x = 0, y = 0, z = 0, heading = 0, height = 2.2, run = height * 0.3, rungs = 'round', detail = 'full', age = 0.5 } = {}) {
  measures({ x, y, z, heading })
  measures({ height }, 0.6, 12)
  measures({ run }, height * 0.25, height * 0.5)
  measures({ age }, 0, 1)
  if (!['round', 'split'].includes(rungs)) throw new RangeError('Choose round or split rungs.')
  const c = Math.cos(heading), d = Math.sin(heading), low = detail === 'low'
  const point = (h, offset = 0) => [x + c * h * run / height - d * offset, y + h, z + d * h * run / height + c * offset]
  const n = Math.round(Math.hypot(run, height) / 0.29), tint = 1.15 - age * 0.45
  for (const e of [-0.21, 0.21]) s.pole('pole', point(0, e), point(height + 0.55, e), 0.039, 0.032, { sides: low ? 4 : 9, tint })
  for (let i = 1; i < n; i++) {
    const h = height * i / n, a = point(h, -0.23), b = point(h, 0.23)
    if (low) s.beam('timber', a, b, 0.045, 0.033, { tint })
    else if (rungs === 'split') {
      // Split face up, bark side down. Extrude the half circle across both mortises.
      const grain = [-d, 0, c]
      const section = Array.from({ length: 7 }, (_, k) => {
        const t = k * Math.PI / 6, u = 0.031 * Math.cos(t)
        return [a[0] + c * u, a[1] + 0.012 - 0.031 * Math.sin(t), a[2] + d * u]
      })
      s.slab('timber', section, grain.map(v => v * 0.46), { grain, tint })
    }
    else s.pole('timber', a, b, 0.021, 0.019, { tint })
  }
  return { start: point(0), end: point(height) }
}

const up = [0, 1, 0]
const direction = (a, b) => new Vector3(...b).sub(new Vector3(...a)).normalize().toArray()

// Each bay owns two putlogs. Its board ends follow the bisectors at the
// standards, so adjoining runs share a post even at the return.
function front(i, bays, bay, form) {
  const corner = Math.floor(bays / 2), tower = form === 'tower'
  const angle = tower ? i * 2 * Math.PI / bays : form === 'corner' && i >= corner ? Math.PI / 2 : 0
  const c = Math.cos(angle), d = Math.sin(angle), slope = Math.tan(Math.PI / bays)
  const radius = bay / (2 * slope)
  const x0 = tower ? radius * d - bay * c / 2 : angle ? corner * bay : i * bay
  const z0 = tower ? radius * c + bay * d / 2 : angle ? (corner - i) * bay : 0
  const point = (x, y, z) => [x0 + c * x + d * z, y, z0 - d * x + c * z]
  const edge = (end, z) => end * bay + (end ? 1 : -1) * z * (tower ? slope : form === 'corner' && i + end === corner ? 1 : 0)
  return { point, edge, angle }
}

export function timberScaffold(s, {
  form = 'straight', bays = form === 'tower' ? 10 : 4, lifts = 3, bay = 2.5, lift = 2.2, gap = 0.35,
  age = 0.5, irregularity = 0.6, ladderBays = [0], rungs = 'round', detail = 'full',
  decks = true, braces = true, guards = true, toeBoards = false, putlogHoles = false, hoist = false
} = {}) {
  if (!['straight', 'corner', 'tower'].includes(form)) throw new RangeError('Choose straight, corner or tower.')
  counts({ bays }, form === 'tower' ? 6 : form === 'corner' ? 2 : 1, 96)
  counts({ lifts }, 1, 10)
  measures({ bay }, 1.5, 3.5)
  measures({ lift }, 1.9, 2.8)
  measures({ gap }, 0.25, 1)
  measures({ age, irregularity }, 0, 1)
  if (bays * lifts > 192 && detail !== 'low') throw new RangeError('Choose low detail above 192 scaffold sections.')
  const access = new Set(decks ? ladderBays : [])
  for (const ladderBay of access) counts({ ladderBay }, 0, bays - 1)
  const run = lift * 0.29
  if (access.size && bay < 1.58 + run) throw new RangeError('Increase bay to clear the preceding hatch.')
  const low = detail === 'low', top = lifts * lift, outer = gap + 1.42
  const result = { decks: [], ladders: [], holes: [] }
  const vary = amount => s.r.range(-amount, amount) * irregularity
  const tone = () => 1.18 - age * 0.48 + vary(0.25)
  function pole(a, b, radius) {
    if (low) s.beam('pole', a, b, radius * 2, radius * 2, { tint: tone() })
    else s.pole('pole', a, b, radius, radius, { tint: tone(), sides: 8 })
  }
  function tie(p, a, b, radius = 0.055) {
    if (low || !s.lashings) return
    const A = new Vector3(...a), B = new Vector3(...b), centre = new Vector3(...p)
    const n = A.clone().cross(B).normalize()
    if (n.z < 0 || n.y > 0) n.negate()
    // Round cord in crossed turns. Each section follows the tangent of
    // the ellipse, with the second winding riding over the first.
    for (const sign of [-1, 1]) {
      const axis = A.clone().addScaledVector(B, sign).normalize(), side = n.clone().cross(axis)
      const depth = radius * 2 + (sign > 0 ? 0.021 : 0.006), width = radius * 1.65
      for (const turn of [-1, 0, 1]) {
        const rows = Array.from({ length: 13 }, (_, i) => {
          const t = i * Math.PI / 6, c = Math.cos(t), d = Math.sin(t)
          const at = centre.clone().addScaledVector(side, width * c).addScaledVector(n, depth * d).addScaledVector(axis, turn * 0.017)
          const radial = side.clone().multiplyScalar(depth * c).addScaledVector(n, width * d).normalize()
          return Array.from({ length: 6 }, (_, j) => {
            const q = -j * Math.PI * 0.4
            const normal = radial.clone().multiplyScalar(Math.cos(q)).addScaledVector(axis, Math.sin(q))
            return [at.clone().addScaledVector(normal, 0.009), normal, j * 0.011, t * depth]
          })
        })
        s.skin('rope', rows, 0.85 + turn * 0.12)
      }
    }
    const knot = centre.addScaledVector(n, radius * 2 + 0.033)
    const tail = knot.clone().addScaledVector(n, 0.025)
    tail.y -= 0.105 + vary(0.055)
    s.pole('rope', knot.toArray(), tail.toArray(), 0.011, 0.009)
    for (const sign of [-1, 1]) {
      const axis = A.clone().addScaledVector(B, sign).normalize()
      s.pole('rope', knot.clone().addScaledVector(axis, -0.024).toArray(), knot.clone().addScaledVector(axis, 0.024).toArray(), 0.018, 0.015)
    }
  }

  for (let i = 0; i < bays; i++) {
    const { point: P, edge, angle } = front(i, bays, bay, form)
    const post = (end, y, z, offset = 0) => P(edge(end, z), y, z + offset)
    const along = direction(P(0, 0, 0), P(1, 0, 0))
    const last = i === bays - 1 && form !== 'tower'
    const rows = [gap, outer]
    for (const end of last ? [0, 1] : [0]) for (const z of rows) {
      const high = hoist && !i && !end && z === outer
      pole(post(end, 0, z), post(end, top + (high ? 2.1 : guards ? 1.22 : 0.35) + vary(0.19), z), 0.065 + vary(0.006))
    }
    for (let j = 1; j <= lifts; j++) {
      const y = j * lift, ledger = y - 0.19, bearing = y - 0.09
      const hatch = access.has(i), reverse = j % 2 === 0
      const X = x => reverse ? bay - x : x
      function rail(z, h, radius) {
        const offset = (z === gap || h > y ? -1 : 1) * (radius + 0.056)
        const endPoint = end => {
          const free = end ? last : !i && form !== 'tower'
          const extension = free ? 0.23 + vary(0.13) : edge(end, z) === end * bay ? 0 : 0.14
          return P(edge(end, z + offset) + (end ? 1 : -1) * extension, h, z + offset)
        }
        pole(endPoint(0), endPoint(1), radius)
        for (const end of last || edge(1, z) !== bay ? [0, 1] : [0]) tie(post(end, h, z, offset / 2), along, up, radius)
      }
      for (const z of rows) rail(z, ledger, 0.055)
      if (guards) rail(outer, y + 0.91, 0.045)
      if (braces && ((i + j) % 2 === 0 || bays === 1 || lifts === 1)) {
        const a = post(0, y - lift + 0.16, outer, 0.102), b = post(1, ledger - 0.19, outer, 0.102)
        pole(a, b, 0.046)
        for (const [end, h] of [[0, a[1]], [1, b[1]]]) tie(post(end, h, outer, 0.051), direction(a, b), up)
      }

      function putlog(line, socket) {
        const at = z => P(line(z), bearing, z)
        const a = at(socket ? -0.19 : gap - 0.21), b = at(outer + 0.24 + vary(0.07))
        pole(a, b, 0.045)
        for (const z of [gap - 0.111, outer + 0.111]) tie(P(line(z), bearing - 0.045, z), along, direction(a, b), 0.049)
        if (socket) result.holes.push({ bay: i, lift: j, centre: at(0), back: a })
      }
      for (const end of [0, 1]) putlog(z => edge(end, z) + (end ? -0.18 : 0.18), putlogHoles)
      if (putlogHoles) {
        // Leave two open sockets through the masonry, including the mitred returns.
        const wall = (a, b, left, right) => {
          const row = z => [P(edge(0, z) + left, b, z), P(edge(1, z) - right, b, z)]
          s.slab('brickwork', [...row(0), ...row(-0.3).reverse()], [0, a - b, 0], { shift: 0, grain: up })
        }
        wall(j === 1 ? 0 : bearing - lift + 0.105, bearing - 0.045, 0, 0)
        if (j === lifts) wall(bearing + 0.105, top + 0.6, 0, 0)
        wall(bearing - 0.045, bearing + 0.105, 0.28, 0.28)
        for (const end of [0, 1]) {
          const strip = z => [0, end ? -0.08 : 0.08].map(x => P(edge(end, z) + x, bearing + 0.105, z))
          const points = [...strip(0), ...strip(-0.3).reverse()]
          s.slab('brickwork', end ? points.reverse() : points, [0, -0.15, 0], { shift: 0, grain: up })
        }
      }
      if (!decks) continue
      if (hatch) {
        putlog(() => X(1.19), false)
        putlog(() => X(0.31), false)
        const [x, , z] = P(X(0.417 + run), 0, gap + 0.995)
        const route = timberLadder(s, {
          x, z,
          y: y - lift, heading: (reverse ? 0 : Math.PI) - angle, height: lift, run, age, detail, rungs
        })
        result.ladders.push({ bay: i, lift: j, ...route })
      }
      const left = z => edge(0, z), right = z => edge(1, z)
      function boards(a, b, start, count) {
        const corners = (z, w, h, l, r) => [P(a(z) + l, h, z), P(b(z) - r, h, z), P(b(w) - r, h, w), P(a(w) + l, h, w)]
        result.decks.push({ bay: i, lift: j, corners: corners(start, start + count * 0.19, y, 0, 0) })
        for (let k = 0; k < count; k += low ? count : 1) {
          const z = start + k * 0.19, w = z + (low ? count * 0.19 : 0.181 + vary(0.007))
          const thickness = 0.045 + (hatch && start > gap + 0.7 ? 0 : vary(0.006))
          const l = a === left && !i && form !== 'tower' ? -0.12 + vary(0.09) : 0.005
          const r = b === right && last ? -0.12 + vary(0.09) : 0.005
          s.slab('plank', corners(z, w, y - 0.045 + thickness, l, r).reverse(), [0, -thickness, 0], { tint: tone(), grain: along })
        }
      }
      boards(left, right, gap + 0.14, hatch ? 3 : 6)
      if (hatch) {
        boards(left, () => X(reverse ? 1.1 : 0.39), gap + 0.71, 3)
        boards(() => X(reverse ? 0.39 : 1.1), right, gap + 0.71, 3)
      }
      if (toeBoards) {
        const z = outer - 0.15
        s.beam('plank', P(left(z), y + 0.08, z), P(right(z), y + 0.08, z), 0.03, 0.175, { tint: tone() })
      }
    }
    if (hoist && !i) {
      const at = (z, h, x = 0.104) => P(edge(0, outer) + x, top + h, outer + z)
      pole(at(-0.32, 1.75), at(0.98, 1.75), 0.055)
      tie(at(0, 1.75, 0.052), direction(at(0, 0), at(1, 0)), up)
      const foot = at(-0.04, 1.05, 0.092), head = at(0.57, 1.72)
      pole(foot, head, 0.042)
      tie(at(0, 1.1, 0.048), direction(foot, head), up, 0.05)
      tie(at(0.55, 1.71), direction(foot, head), direction(at(0, 0), at(1, 0)), 0.046)
      const wheel = (x, h = 1.52) => at(0.81, h, x)
      s.pole('timber', wheel(0.064), wheel(0.144), 0.101, 0.101, { sides: low ? 6 : 16 })
      for (const x of [0.045, 0.163]) s.beam('timber', wheel(x, 1.45), wheel(x, 1.79), 0.036, 0.125)
      s.pole('iron', wheel(0.012), wheel(0.196), 0.027, 0.027)
      const rim = t => at(0.81 + Math.cos(t) * 0.11, 1.52 + Math.sin(t) * 0.11)
      const cord = (a, b) => s.pole('rope', a, b, 0.015, 0.015, { sides: low ? 4 : 7 })
      if (!low) for (let k = 0; k < 8; k++) cord(rim(k * Math.PI / 8), rim((k + 1) * Math.PI / 8))
      cord(rim(0), at(0.92, 0.4 - top))
      cord(rim(Math.PI), at(0.7, -0.4))
    }
  }
  return result
}
