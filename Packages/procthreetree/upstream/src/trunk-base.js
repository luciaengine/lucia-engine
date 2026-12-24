import { Color, MathUtils, Vector3 } from 'three'
import { surface } from './junction.js'
import { random } from './random.js'

const { smoothstep } = MathUtils
const { hypot, max, min, round, PI } = Math

// The trunk chart wraps a fixed number of tiles around every ring. A buttress
// has up to seven times the outline of the stem above it, which smears that
// chart sideways. Give the foot a second chart measured on the real surface
// and hand over through the same joint blend that carries grain over a fork.
export function skirtTrunk(trunk, radius, tile, height, joints, soft = false) {
  const { wood, sides, path, reach } = trunk
  const { pos, nor, uv } = wood
  const stride = sides + 1
  // The foot may be higher than the rings of a sawn trunk.
  const foot = Math.ceil((0.31 / reach) * (path.length - 1))
  const rows = min(path.length - 2, foot)
  if (rows < 4 || sides < 8) return
  const at = (row, col) => 3 * (row * stride + col)
  const outline = (row) => {
    let sum = 0
    for (let s = 0, i = at(row, 0); s < sides; s++, i += 3)
      sum += hypot(pos[i + 3] - pos[i], pos[i + 4] - pos[i + 1], pos[i + 5] - pos[i + 2])
    return sum / (2 * PI * radius)
  }
  facets(trunk, rows, foot, soft && !trunk.plank)
  // Knotty stems with a plain flare read better on the one chart.
  if (!trunk.plank || outline(1) < 2.3) return
  // Blend where the trunk chart is stretched to about twice its size.
  let top = 1,
    end = 0
  while (top < rows && outline(top) > 1.55) top++
  while (end < top && outline(end) > 2.35) end++
  end = top === rows && rows < foot ? top : min(end, top - 2)
  if (end < 1) return

  // Columns keep one U, so the fibres run down each fin and out into its root.
  const widths = new Float64Array(sides)
  for (let row = 0; row <= end; row++)
    for (let s = 0, i = at(row, 0); s < sides; s++, i += 3)
      widths[s] +=
        hypot(pos[i + 3] - pos[i], pos[i + 4] - pos[i + 1], pos[i + 5] - pos[i + 2]) / (end + 1)
  const total = widths.reduce((a, b) => a + b)
  const loops = max(1, round(total / tile))
  const chart = new Float32Array(2 * stride * (top + 1))
  let u = uv[0]
  for (let s = 0; s <= sides; s++) {
    let v = uv[2 * (top * stride + s) + 1]
    for (let row = top; row >= 0; row--) {
      const i = at(row, s)
      if (row < top) {
        const j = at(row + 1, s)
        v -= hypot(pos[j] - pos[i], pos[j + 1] - pos[i + 1], pos[j + 2] - pos[i + 2]) / height
      }
      const id = row * stride + s
      chart[2 * id] = u
      chart[2 * id + 1] = v
      const mix = 1 - smoothstep(row, end, top)
      // The closing ring needs its coordinates too, at no weight.
      joints.push(id, u, v, mix)
    }
    if (s < sides) u += (widths[s] / total) * loops
  }
  trunk.skirt = { chart, loops, rows: min(top, end + ((top - end) >> 1)) }
}

// The growth pass shades the trunk as a round pole. Take the normals of the
// flutes and fins from their actual faces, fading back into the bole. Smooth
// bark is stretched tight, so read it over a wider span and lose the ripples.
function facets({ wood, sides }, rows, foot, soft) {
  const { pos, nor } = wood
  const stride = sides + 1
  const span = soft ? max(1, round(sides / 26)) : 1
  const read = (v, row, col) => v.fromArray(pos, 3 * (row * stride + ((col + sides) % sides)))
  const a = new Vector3(),
    b = new Vector3(),
    n = new Vector3(),
    old = new Vector3()
  for (let row = 0; row <= rows; row++) {
    const mix = (soft ? 0.7 : 1) * (1 - smoothstep(row / foot, 0.55, 1))
    if (!mix) break
    for (let s = 0; s <= sides; s++) {
      read(a, row, s + span).sub(read(n, row, s - span))
      read(b, row + 1, s).sub(read(n, max(0, row - 1), s))
      n.crossVectors(b, a)
      if (n.lengthSq() < 1e-18) continue
      const i = 3 * (row * stride + s)
      old.fromArray(nor, i)
      n.normalize()
      if (n.dot(old) < 0) n.negate()
      old.lerp(n, mix).normalize().toArray(nor, i)
    }
  }
}

// Stems that swell well above the soil line: extra girth at the ground and
// the share of the trunk over which it tapers away, with shallow flutes.
export const swellings = {
  'Water Tupelo': { girth: 0.85, reach: 0.15, flutes: 0.12 },
}

// Uneven plank buttresses: some fins run out further than their neighbours.
export const fins = 7
export function finAt(a, t, phase) {
  const turn = fins * a + 0.55 * Math.sin(10 * t)
  const index = ((round(turn / (2 * PI)) % fins) + fins) % fins
  return { wave: 0.5 + 0.5 * Math.cos(turn), reach: 1 + 0.27 * Math.sin(2.4 * index + 3 * phase) }
}
// Crowd the columns onto the narrow crests, which are otherwise one facet wide.
// Going back from an azimuth to its column takes a few fixed-point steps.
export function finAngle(angle, t) {
  let a = angle
  for (let i = 0; i < 9; i++) a = angle + a - finColumn(a, t)
  return a
}
export function finColumn(a, t) {
  return a - (0.62 / fins) * smoothstep(0.29 - t, 0, 0.17) * Math.sin(fins * a + 0.55 * Math.sin(10 * t))
}

// Conical prickles, scattered over the bole and densest near the ground.
export const prickles = { 'Sandbox Tree': 1500 }
export function spikeTrunk(p, trunk, grids, links) {
  const amount = Math.round((prickles[p.species] ?? 0) * (p.detail === 'closeup' ? 1 : 0.5))
  if (!amount || p.habit === 'sapling') return
  const rng = random(p.seed + 90127)
  const { wood, sides, path, reach } = trunk
  const rows = path.length - 1
  const shade = new Color(0.3, 0.27, 0.25)
  const out = new Vector3(),
    side = new Vector3(),
    rise = new Vector3(),
    point = new Vector3(),
    normal = new Vector3()
  for (let i = 0; i < amount; i++) {
    const place = 1 + (rows / reach) * 0.8 * rng() ** 1.2
    const row = min(rows - 2, place)
    const { pos, normal: face } = surface(trunk, row, rng() * (sides - 0.01))
    out.copy(face).normalize()
    side.set(-out.z, 0, out.x).normalize()
    rise.crossVectors(out, side)
    const size = p.radius * (0.036 + 0.036 * rng())
    if (reach < 1 && place > row) continue
    grids.push(1, 3, 4)
    links.push(0, row / rows, 0)
    for (let j = 0; j < 2; j++)
      for (let k = 0; k <= 3; k++) {
        const a = (k * 2 * PI) / 3
        normal.copy(side).multiplyScalar(Math.cos(a)).addScaledVector(rise, Math.sin(a))
        point.copy(pos).addScaledVector(normal, j ? 0.04 * size : size)
        point.addScaledVector(out, j ? 2.6 * size : -0.3 * size)
        point.y = max(0.001, point.y)
        normal.addScaledVector(out, 0.45).normalize()
        wood.vertex(point, normal, k / 24, j / 12, shade)
        const id = wood.count - 1
        if (j && k) wood.quad(id - 5, id - 4, id, id - 1)
      }
  }
}
