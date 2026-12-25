import { Color, Vector3 } from 'three'
import { projectedAtlas } from './crop-atlas.js'

// Light cards for close flowers and ferns. The last quadrant of the atlas, which
// holds the surfaces of the solid mesh, takes a picture of one stem instead:
// from the side on its left half, the flower head from above at the top right
// and the lowest leaves from above at the bottom right.
const { PI, sin, cos, min, max, sqrt, hypot } = Math
const turn = PI * (3 - sqrt(5))
const headDepth = 0.2, baseDepth = 0.3

// Keep a drawing so that it can be measured before it is painted.
export function recorder() {
  const vertices = [], steps = []
  return {
    count: 0,
    vertices,
    steps,
    vertex(pos, normal, u, v, colour) {
      this.count++
      vertices.push([pos.x, pos.y, pos.z, u, v, colour.r, colour.g, colour.b])
      steps.push(null)
    },
    quad(...corners) {
      steps.push(corners)
    },
    // `place` returns the position to paint, or nothing to leave the part out.
    replay(batch, place) {
      const pos = new Vector3(), colour = new Color(), shown = []
      let next = 0
      for (const step of steps) {
        if (step) {
          if (step.every((i) => shown[i])) batch.quad(...step)
          continue
        }
        const [x, y, z, u, v, r, g, b] = vertices[next]
        shown[next++] = place(pos.set(x, y, z)) !== false
        batch.vertex(pos, null, u, v, colour.setRGB(r, g, b))
      }
    },
  }
}

const median = (list, k) => list.map((v) => v[k]).sort((a, b) => a - b)[list.length >> 1] ?? 0
const mean = (list, k) => list.reduce((sum, v) => sum + v[k], 0) / (list.length || 1)

// Axes of a cloud of points: across, across and through its thinnest side.
function headAxes(points) {
  const c = [0, 1, 2].map((k) => mean(points, k)), m = [0, 0, 0, 0, 0, 0]
  for (const v of points) {
    const [x, y, z] = [v[0] - c[0], v[1] - c[1], v[2] - c[2]]
    m[0] += x * x; m[1] += y * y; m[2] += z * z; m[3] += x * y; m[4] += y * z; m[5] += x * z
  }
  const n = points.length || 1, [xx, yy, zz, xy, yz, xz] = m.map((v) => v / n), whole = xx + yy + zz
  // The thinnest axis is the strongest one of `whole - m`.
  const axis = new Vector3(0.1, 1, 0.07).normalize()
  for (let i = 0; i < 60; i++)
    axis.set(
      (whole - xx) * axis.x - xy * axis.y - xz * axis.z,
      (whole - yy) * axis.y - xy * axis.x - yz * axis.z,
      (whole - zz) * axis.z - xz * axis.x - yz * axis.y,
    ).normalize()
  if (axis.y < 0) axis.negate()
  const spread = (d) => sqrt(max(0, xx * d.x * d.x + yy * d.y * d.y + zz * d.z * d.z + 2 * (xy * d.x * d.y + yz * d.y * d.z + xz * d.x * d.z)))
  const flat = spread(axis) / max(1e-6, sqrt(max(0, whole - spread(axis) ** 2) / 2))
  return { centre: new Vector3(...c), axis, flat }
}

// Measure one stem and the whole patch, both on a plant one unit high.
function survey(p, spread, draw, random) {
  const unit = { ...p, height: 1, spread, lean: 0 }
  const patch = recorder()
  const { count } = draw(unit, patch, random(p.seed))
  if (!count) return { count: 0 }
  const stem = recorder()
  draw({ ...unit, density: (p.density * 1.001) / count }, stem, random(p.seed))
  const all = stem.vertices
  if (!all.length) return { count: 0 }
  const top = all.reduce((y, v) => max(y, v[1]), 0.001)
  const foot = all.filter((v) => v[1] < 0.08 * top), tip = all.filter((v) => v[1] > (1 - headDepth) * top)
  // Leaves around the foot are uneven, so take the middle one, not the mean.
  const x = median(foot, 0), z = median(foot, 2)
  // A stem leans from its foot. Paint it upright and slant its cards instead.
  const lean = [mean(tip, 0) - x, mean(tip, 2) - z]
  // Look from the side that shows most of the leaves and petals.
  const turned = (angle) => {
    const c = cos(angle), d = sin(angle)
    return ([a, y, b]) => {
      const e = a - x - (lean[0] * y) / top, f = b - z - (lean[1] * y) / top
      return [e * c + f * d, y, f * c - e * d]
    }
  }
  let upright, most = -1
  for (let k = 0; k < 6; k++) {
    const view = turned((k * PI) / 6), flat = all.map(view)
    let area = 0
    for (const step of stem.steps) {
      if (!step) continue
      const [p, q, r] = step.map((i) => flat[i])
      area += Math.abs((q[0] - p[0]) * (r[1] - p[1]) - (r[0] - p[0]) * (q[1] - p[1]))
    }
    if (area > most) (most = area), (upright = view)
  }
  const points = all.map(upright)
  const reach = (list) => max(0.004, list.reduce((r, v) => max(r, hypot(v[0], v[2])), 0))
  const head = points.filter((v) => v[1] > (1 - headDepth) * top), low = points.filter((v) => v[1] < baseDepth * top)
  const lowReach = reach(low)
  const { centre, axis, flat } = headAxes(head)
  // Only an upturned, fairly flat head gains from a card of its own. Spikes and
  // bells keep their shape on the crossed cards.
  // A cup reaches further down than the slice that was measured.
  const below = points.filter((v) => v[1] > (0.86 - headDepth) * top && v[1] <= (0.98 - headDepth) * top)
  const open = reach(below) < 0.5 * reach(head), plain = open && flat < 0.42 && axis.y > 0.1
  const disc = plain || (open && flat < 0.75 && axis.y > 0.5)
  const u = new Vector3(1, 0, 0).addScaledVector(axis, -axis.x).normalize(), v = new Vector3().crossVectors(u, axis)
  const facing = ([x, y, z]) => {
    const p = new Vector3(x, y, z).sub(centre)
    return [p.dot(u), p.dot(v), p.dot(axis)]
  }
  const face = head.map(facing), headReach = max(0.004, face.reduce((r, q) => max(r, hypot(q[0], q[1])), 0))
  const rim = face.filter((q) => hypot(q[0], q[1]) > 0.6 * headReach), core = face.filter((q) => hypot(q[0], q[1]) < 0.3 * headReach)
  const height = patch.vertices.reduce((y, v) => max(y, v[1]), 0.001)
  // How far out the stems stand and their heads hang, without their own width.
  const ring = (within, share) => {
    const list = patch.vertices.filter((v) => within(v[1] / height)).map((v) => hypot(v[0], v[2])).sort((a, b) => a - b)
    return list[Math.floor(share * (list.length - 1))] ?? 0
  }
  return {
    count, stem, upright, disc, facing, centre, plain, top,
    wide: reach(points), headReach, lowReach,
    rimHeight: mean(rim, 2), coreHeight: core.length ? mean(core, 2) : mean(rim, 2),
    lowHeight: mean(low.filter((v) => hypot(v[0], v[2]) > 0.5 * lowReach), 1),
    footRing: ring((y) => y < 0.06, 0.5), headRing: max(0, ring((y) => y > 0.6, 0.96) - 0.4 * reach(head)), height,
  }
}

export function paintFlowerCards(out, p, spread, draw, random) {
  const s = survey(p, spread, draw, random)
  if (!s.count) return
  const { n } = out, cell = n / 2, half = cell / 2
  for (let j = cell; j < n; j++) {
    out.albedo.fill(0, 4 * (j * n + cell), 4 * (j * n + n))
    out.height.fill(0, j * n + cell, j * n + n)
  }
  const view = (x, y, width, height, place, skip) => {
    const target = projectedAtlas(out, p, 1, [{ x: cell + x, y: cell + y, width, height }])
    s.stem.replay(target, (pos) => {
      const [a, b, c] = s.upright([pos.x, pos.y, pos.z])
      place(pos, a, b, c)
      return !skip?.(b, hypot(a - s.centre.x, c - s.centre.z))
    })
  }
  view(0, 0, half, cell, (pos, a, b, c) => pos.set(a / s.wide, max(0, b) / s.top, c),
    // Petals that lie flat are on the head's own card.
    (y, r) => s.plain && y > (1 - headDepth) * s.top && r > 0.3 * s.headReach)
  if (s.disc) view(half, half, half, half, (pos, a, b, c) => {
    const [x, y, z] = s.facing([a, b, c])
    pos.set(x / s.headReach, 0.5 + (0.5 * y) / s.headReach, z)
  }, (y) => y < (1 - headDepth) * s.top)
  view(half, 0, half, half, (pos, a, b, c) => pos.set(a / s.lowReach, 0.5 - (0.5 * c) / s.lowReach, b), (y) => y > baseDepth * s.top)
}

export function growFlowerCards(p, batch, rng, spread, draw, random) {
  const s = survey(p, spread, draw, random)
  if (!s.count) return { foliage: batch.geometry(), leaves: 0 }
  const across = p.height * (p.spread / spread)
  const pos = new Vector3(), normal = new Vector3(), colour = new Color()
  const count = min(s.count, 40), planes = count < 3 ? 3 : 2
  const foot = min(s.footRing, s.headRing), splay = max(0, s.headRing - foot)
  let focus
  for (let i = 0; i < count; i++) {
    const place = count > 1 ? sqrt((i + 0.2) / count) : 0
    const heading = i * turn + 2 * PI * rng(), out = [cos(heading), sin(heading)]
    const size = (s.height / s.top) * (i ? 0.78 + 0.22 * rng() : 1)
    const spin = PI * rng(), light = 1 + (rng() - 0.5) * 0.24 * p.variation
    // Local units: x along `spin`, y up the stem, z across.
    const put = (x, y, z, u, v, shade, nx, ny, nz) => {
      const h = y * size, bend = place * (foot + (splay * y) / s.top)
      const a = x * size, b = z * size
      pos.set(
        (out[0] * bend + a * cos(spin) - b * sin(spin)) * across + p.lean * h * p.height,
        h * p.height,
        (out[1] * bend + a * sin(spin) + b * cos(spin)) * across,
      )
      normal.set(nx * cos(spin) - nz * sin(spin), ny, nx * sin(spin) + nz * cos(spin)).normalize()
      batch.vertex(pos, normal, 0.5 + 0.5 * u, 0.5 + 0.5 * v, colour.setScalar(light * shade))
      return pos
    }
    for (let k = 0; k < planes; k++) {
      const c = cos((k * PI) / planes), d = sin((k * PI) / planes)
      for (let row = 0; row < 3; row++)
        for (const side of [-1, 1]) {
          const v = row / 2
          put(side * s.wide * c, v * s.top, side * s.wide * d, 0.25 + side * 0.246, 0.004 + 0.992 * v, 0.72 + 0.36 * v,
            side * c * 0.42 - 0.16 * d, 1, side * d * 0.42 + 0.16 * c)
          if (row && side > 0) batch.quad(batch.count - 4, batch.count - 3, batch.count - 1, batch.count - 2)
        }
    }
    // A shallow dish, or a cap when the middle stands above the rim.
    const disc = (reach, rim, core, u, v, shade, base = new Vector3(), tilt = 0) => {
      // Tilt towards the outside of the patch.
      const toward = heading - spin, axis = new Vector3(sin(tilt) * cos(toward), cos(tilt), sin(tilt) * sin(toward))
      const right = new Vector3(1, 0, 0).addScaledVector(axis, -axis.x).normalize(), up = new Vector3().crossVectors(right, axis)
      const first = batch.count
      for (let row = -1; row <= 1; row++)
        for (let col = -1; col <= 1; col++) {
          const level = !row && !col ? core : row && col ? rim + 0.4 * (rim - core) : rim
          const at = base.clone().addScaledVector(axis, level).addScaledVector(right, col * reach).addScaledVector(up, row * reach)
          const n = axis.clone().addScaledVector(right, 0.3 * col).addScaledVector(up, 0.3 * row)
          put(at.x, at.y, at.z, u + col * 0.246, v + row * 0.246, shade, n.x, n.y, n.z)
          if (row >= 0 && col >= 0) {
            // Every cell is cut through the centre, so the dish stays round.
            const at = (y, x) => first + (y + 1) * 3 + x + 1
            const [a, b, c, d] = [at(row - 1, col - 1), at(row - 1, col), at(row, col), at(row, col - 1)]
            if (row === col) batch.quad(a, b, c, d)
            else batch.quad(b, c, d, a)
          }
        }
    }
    if (s.disc) disc(s.headReach, s.rimHeight, s.coreHeight, 0.75, 0.75, 1.08, s.centre, s.plain ? 0.2 + 0.6 * rng() : 0.1)
    if (s.lowReach > 0.3 * s.wide && s.lowHeight < 0.8 * s.lowReach) disc(s.lowReach, max(s.lowHeight, 0.22 * s.lowReach), 0.02 * s.top, 0.75, 0.25, 0.84)
    if (!i) {
      const point = put(s.centre.x, s.centre.y, s.centre.z, 0, 0, 1, 0, 1, 0).clone()
      batch.count--
      focus = [...point, max(0.02 * p.height, 1.3 * s.headReach * size * across), 0.25, 1, 0.8]
    }
  }
  const foliage = batch.geometry()
  foliage.userData.bloomFocus = focus
  return { foliage, leaves: count }
}
