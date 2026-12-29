import { along, lerp, strand, tau, up, vec, xyz } from './geometry.js'
import { log } from './logs.js'

const hemp = 0xc4995f, braid = 0xb0824e, twine = 0x665036
const sides = [-1, 1]

// Place cord around an axis, with distinct start and end levels so adjacent
// turns sit against one another. The ends are also the span attachment points.
export function wrap(model, center, axis, radial, radius, diameter, turns, color, role, info = {}) {
  const pitch = diameter * 1.06, segments = turns * (model.full ? 14 : 8)
  const tangent = axis.clone().cross(radial).normalize()
  const points = Array.from({ length: segments + 1 }, (_, i) => {
    const t = i / segments, angle = t * tau * turns
    return center.clone().addScaledVector(axis, (t - .5) * pitch * turns)
      .addScaledVector(radial, radius * Math.cos(angle))
      .addScaledVector(tangent, radius * Math.sin(angle))
  })
  const part = strand(model, role, color, points, diameter, {
    ...(role === 'post-wrap' ? { startSocket: tangent, endSocket: tangent } : { sides: model.full ? 7 : 4 }),
    info: { ...info, turns, center: xyz(center), radius }
  })
  return { start: points[0], end: points.at(-1), part }
}

function knot(model, point, normal, diameter) {
  const half = diameter * .52
  const ends = sides.map(side => point.clone().addScaledVector(normal, side * half))
  strand(model, 'net-knot', twine, ends, diameter * 1.9, { sides: 6, stripe: false })
}

// Diagonals share actual nodes at diamond crossings. The two vertical selvages
// tie the shortened diagonals into the upper and lower catenaries.
function net(model, rows, width, n, diameter, normal) {
  const cord = Math.max(.009, diameter * .40)
  const above = rows.at(-1), below = rows[0]
  for (const i of [1, n + 1]) {
    strand(model, 'edge-cord', braid, [below[i], above[i]], cord * 1.4, { sides: 6 })
  }
  for (let row = 1; row < rows.length; row++) {
    const lower = rows[row - 1], upper = rows[row]
    const height = lower[1].distanceTo(upper[1])
    const levels = Math.max(1, Math.round(height * n / width))
    const point = (i, j) => lerp(lower[i + 1], upper[i + 1], j / levels)
    for (let i = 0; i <= n; i++) for (let j = 0; j <= levels; j++) {
      if ((i + j) % 2) continue
      if (model.full && i > 0 && i < n && j > 0 && j < levels) knot(model, point(i, j), normal, cord)
      for (const sign of sides) {
        if (i !== 0 && j !== (sign > 0 ? 0 : levels)) continue
        const line = []
        // Pass the two braid directions on opposite sides of the knot.
        // Both strands still seat in the edge cords and the catenaries.
        for (let x = i, y = j; x <= n && y >= 0 && y <= levels; x++, y += sign) {
          line.push(point(x, y).addScaledVector(normal, sign * cord * .28))
        }
        if (line.length >= 2) strand(model, 'net-cord', braid, line, cord, {
          sides: model.full ? 6 : 4, stripe: false, info: { direction: sign }
        })
      }
    }
  }
}

function layBay(model, a, b, options, ground) {
  const { ropeDiameter: d, sag, infill, rows } = options
  const centerA = a.coils[0].end, centerB = b.coils[0].start
  const run = Math.hypot(centerB.x - centerA.x, centerB.z - centerA.z)
  const normal = vec(centerA.z - centerB.z, 0, centerB.x - centerA.x).normalize()
  const inset = Math.min(.25, (options.diameter / 2 + .025) / run)
  const length = run * (1 - 2 * inset)
  const n = Math.max(2, Math.round(length / .18))
  const knots = [0, ...Array.from({ length: n + 1 }, (_, i) => inset + (1 - 2 * inset) * i / n), 1]
  const lines = []
  for (let j = 0; j < rows; j++) {
    const from = a.coils[j].end, to = b.coils[j].start
    let drop = sag * (.47 + .53 * j / (rows - 1))
    for (const t of knots.slice(1, -1)) {
      const p = lerp(from, to, t)
      drop = Math.min(drop, Math.max(0, p.y - ground(p) - d) / (4 * t * (1 - t)))
    }
    const path = knots.map(t => t === 0 ? from : t === 1 ? to :
      lerp(from, to, t).addScaledVector(up, -4 * t * (1 - t) * drop))
    strand(model, 'rail-rope', hemp, path, d, {
      startSocket: up.clone().cross(a.across), endSocket: up.clone().cross(b.across), info: {
      row: j, sag: drop, startWrap: a.coils[j].part.id, endWrap: b.coils[j].part.id
    } })
    lines.push(path)
    if (model.full) for (const end of [0, 1]) {
      const point = end ? to : from, next = end ? path.at(-2) : path[1]
      const axis = along(point, next)
      const radial = normal.clone().projectOnPlane(axis).normalize()
      wrap(model, point.clone().addScaledVector(axis, .072), axis, radial, d * .57,
        d * .24, 3, 0x36554f, 'whipping')
    }
  }
  if (infill === 'net') net(model, lines, length, n, d, normal)
}

export function ropeRail(model, site, options) {
  const { ground, length, closed, frame } = site
  const { plan } = model
  const { height, diameter, ropeDiameter: d, bay, rows } = options
  const radius = diameter / 2
  const low = Math.max(.15, height * .23)
  const pitch = (height - low) / (rows - 1)
  const turns = pitch > d * 3.2 ? 2 : 1
  const count = Math.max(closed ? 3 : 1, Math.round(length / bay))
  const stations = [0]
  // On a bend, subdivide at visible changes of direction. On uneven ground,
  // add a support before a rope would disappear into a ridge.
  function subdivide(start, end) {
    const middle = (start + end) / 2
    const a = site.at(start), b = site.at(end), p = site.at(middle)
    const error = Math.hypot(p.x - (a.x + b.x) / 2, p.z - (a.z + b.z) / 2)
    if (end - start > Math.max(.85, diameter * 3.2) &&
      (error > .10 || ground(p) - (ground(a) + ground(b)) / 2 > low * .60)) {
      subdivide(start, middle)
      subdivide(middle, end)
    } else stations.push(end)
  }
  for (let i = 0; i < count; i++) subdivide(i * length / count, (i + 1) * length / count)
  const posts = stations.slice(0, closed ? -1 : undefined).map((station, i) => {
    const { center, across } = frame(station)
    const y = ground(center), top = y + height + Math.max(.11, d * 2.3)
    const post = log(model, 'post', center, top, radius, ground, plan.seed + i * 271, { station })
    plan.footings.push({ id: post.id, position: { x: center.x, y, z: center.z }, embed: .21 })
    const coils = Array.from({ length: rows }, (_, row) => {
      const pivot = vec(center.x, y + low + row * pitch, center.z)
      return wrap(model, pivot, up, across, radius + d * .41, d, turns, hemp, 'post-wrap', { post: post.id, row })
    })
    return { coils, across }
  })
  for (let i = 0; i < stations.length - 1; i++) {
    layBay(model, posts[i], posts[(i + 1) % posts.length], options, ground)
  }
  if (!closed) for (const post of [posts[0], posts.at(-1)]) {
    // The short tails leave the last turn and are seized back to the line.
    const sign = post === posts[0] ? -1 : 1
    const tangent = up.clone().cross(post.across).multiplyScalar(sign)
    for (const coil of post.coils) {
      const p = sign < 0 ? coil.start : coil.end
      const length = Math.min(pitch * .55, .15)
      const points = Array.from({ length: 7 }, (_, i) => {
        const t = i / 6
        return p.clone().addScaledVector(tangent, t * (2 - t) * .095)
          .addScaledVector(up, -length * t * t)
      })
      strand(model, 'rope-tail', hemp, points, d, { startSocket: tangent, info: { wrap: coil.part.id } })
      if (model.full) {
        const axis = along(points.at(-2), points.at(-1))
        const radial = post.across.clone().projectOnPlane(axis).normalize()
        wrap(model, points.at(-2), axis, radial, d * .55, d * .2, 2, 0x36554f, 'seizing')
      }
    }
  }
}
