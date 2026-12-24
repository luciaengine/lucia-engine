import { Color, Vector3 } from 'three'
import { random } from './rules.js'
import { peeling } from './designer.js'
import { eucalypts } from './plants/australian-trees.js'

// Each hanging sheet starts on an actual trunk grid edge. Append open strips
// after the branch graph so their indices cannot change twig attachments.
// `reach` is the share of its height that is left of a sawn trunk.
export function peelBark(p, wood, grids, links, reach = 1) {
  if (!peeling.has(p.barkType) || !p.peelAmount || !p.peelLift || grids[0] < 10) return 0
  // Snakebark stays smooth and tight. Its stripes are colour, not loose bark.
  if (p.species === 'Red Snakebark Maple' || p.species === 'Ant Tree') return 0
  const rng = random(p.seed + 80731),
    [segments, sides] = grids
  const paper = ['scroll', 'paper'].includes(p.barkType),
    shag = p.barkType === 'shaggy'
  const fibre = p.barkType === 'stringybark' || p.barkType === 'fibrous'
  const hickory = shag && ['Shagbark Hickory', 'Shellbark Hickory'].includes(p.species)
  const gum = !!eucalypts[p.species] && !paper && !shag
  // Tree fuchsia hangs in tatters far longer than the curls of a birch.
  const tatters = p.species === 'Kōtukutuku'
  const amount = Math.round(
    (hickory ? 1 : p.peelAmount) *
      (fibre ? 90 : tatters ? 150 : paper ? 46 : hickory ? 120 : 34) *
      (p.detail === 'closeup' ? 1 : 0.57) *
      (p.barkDevelopment ?? 1),
  )
  const at = (row, side) => row * (sides + 1) + side
  const { sin, cos, PI } = Math
  for (let i = 0; i < amount; i++) {
    const t = p.barkTransition < 1 ? p.barkTransition * (gum ? 0.66 + 0.56 * rng() : 0.5 + 0.54 * rng()) : (hickory ? 0.03 : 0.12) + 0.6 * rng()
    const place = Math.max(2, Math.round((t / reach) * segments))
    const row = Math.min(segments - 1, place)
    const cols = paper ? 4 : fibre ? 1 : 3
    const side = Math.floor(rng() * (sides - cols))
    const rows = paper ? 9 : hickory ? 5 : 7
    const roll = tatters ? 0.35 + 2.4 * rng() ** 2 : paper ? 0.9 + rng() * 1.9 : hickory ? 0.8 : shag ? 1.35 : 0.47
    const len = Math.min(
      p.height * 0.21,
      p.radius * (0.6 + rng()) * (tatters ? 1.5 : paper ? 0.62 : hickory ? 0.95 : shag ? 1.9 : fibre ? (gum ? 0.8 : 1.5) : 3.75),
      p.height * t * 0.86,
    )
    const axis = new Vector3()
      .fromArray(wood.pos, at(row + 1, side) * 3)
      .sub(new Vector3().fromArray(wood.pos, at(row - 1, side) * 3))
      .normalize()
    const fraction = tatters ? 0.2 + 0.45 * rng() : (fibre ? (gum ? 0.6 : 0.19) : paper ? 0.89 : 0.66) * (0.69 + 0.3 * rng())
    // Gum ribbons hang from the upper edge of the old bark and follow the
    // bole down, bowing out and curling instead of splaying from its foot.
    const drop = gum && len / new Vector3().fromArray(wood.pos, at(row + 1, side) * 3)
      .distanceTo(new Vector3().fromArray(wood.pos, at(row, side) * 3))
    const twist = gum && (rng() - 0.5) * 2
    // Loose fibre stays matted against the bole and keeps the bark's colour.
    const lift = p.peelLift * len * (gum && fibre ? 0.3 : 1)
    const shade = (gum && fibre ? new Color(1.12, 1.04, 0.95) : gum ? new Color(1.08, 0.96, 0.82) : new Color(1.16, 0.95, 0.73))
      .multiplyScalar((hickory ? 0.8 : 0.72) + rng() * 0.55)
    if (reach < 1 && place > row) continue
    grids.push(rows, cols, 4)
    links.push(0, row / segments, 0)
    for (let j = 0; j <= rows; j++) {
      const q = j / rows
      for (let k = 0; k <= cols; k++) {
        const a = at(row, side),
          b = a + k
        const z = q * (0.93 + 0.07 * sin(k * 5.3 + i))
        const angle = z * roll
        const width = fraction * (1 - z * (0.23 + 0.1 * sin(j * 4 + i)))
        const from = (arr) =>
          new Vector3().fromArray(arr, 3 * a).lerp(new Vector3().fromArray(arr, 3 * b), width)
        const normal = from(wood.nor).normalize()
        if (gum) {
          const level = Math.max(0.2, row - drop * z)
          const lower = Math.floor(level)
          const ring = (r) => new Vector3().fromArray(wood.pos, 3 * at(r, side))
            .lerp(new Vector3().fromArray(wood.pos, 3 * at(r, side + cols)), (width * k) / cols)
          const across = ring(row).sub(ring(row - 1)).cross(normal).normalize()
          const point = ring(lower).lerp(ring(lower + 1), level - lower)
            .addScaledVector(normal, lift * (0.055 * sin(PI * z ** 0.8) + 0.045 * z + 0.02 * twist * z * (k / cols - 0.5)) + 0.002 * z)
            .addScaledVector(across, len * 0.045 * twist * sin(3.3 * z) * z)
          const u = wood.uv[2 * a] + width * (wood.uv[2 * b] - wood.uv[2 * a])
          const v = wood.uv[2 * a + 1] - (len * z) / p.barkScale
          wood.vertex(point, normal, u, v, shade)
          const cur = wood.count - 1
          if (j && k) wood.quad(cur - cols - 2, cur - 1, cur, cur - cols - 1)
          continue
        }
        const point = from(wood.pos)
          .addScaledVector(axis, (-len * sin(angle)) / roll)
          .addScaledVector(
            normal,
            p.peelLift *
              len *
              (fibre ? 0.16 : 1) *
              (((1 - cos(angle)) / roll) * (shag && !hickory ? 0.45 : 1) +
                0.09 * z +
                0.042 * z * sin((PI * k) / cols)),
          )
        if (tatters) {
          // Thin sheets flutter, twist and tear to a ragged end.
          const across = axis.clone().cross(normal)
          point.addScaledVector(across, len * z * (0.1 * sin(5 * z + i) + 0.16 * sin(i * 2.3) * z))
            .addScaledVector(normal, len * z * (0.09 * sin(7 * z + 1.7 * i) + 0.1 * sin(i * 1.9 + 4 * z) * (k / cols - 0.5)))
          if (j === rows) point.addScaledVector(axis, len * 0.03 * sin(k * 2.6 + i))
        }
        if (p.habit !== 'uprooted') point.y = Math.max(0.001, point.y)
        const u = wood.uv[2 * a] + width * (wood.uv[2 * b] - wood.uv[2 * a])
        const v = wood.uv[2 * a + 1] - (len * z) / p.barkScale
        const n = normal.multiplyScalar(cos(angle)).addScaledVector(axis, sin(angle)).normalize()
        wood.vertex(point, n, u, v, shade)
        const cur = wood.count - 1
        if (j && k) wood.quad(cur - cols - 2, cur - 1, cur, cur - cols - 1)
      }
    }
  }
  return amount
}

// Woody knobs and palm needles. Each is a small grid anchored to one trunk
// vertex, so it follows the stem in a rig and thins out with distance.
const armour = {
  'Knob Thorn': { count: 74, width: 0.036, length: 0.06, top: 0.62, tone: [0.92, 0.86, 0.8] },
  'Small Knobwood': { count: 64, width: 0.026, length: 0.046, top: 0.66, tone: [1.02, 0.98, 0.93] },
  'Sacred Coral Tree': { count: 34, width: 0.018, length: 0.026, top: 0.7, tone: [0.72, 0.68, 0.64] },
  'Ceiba insignis': { count: 120, width: 0.021, length: 0.037, top: 0.8, tone: [0.75, 0.72, 0.68] },
  'Peach Palm': { count: 560, needles: 28, width: 0.0035, length: 0.062, top: 0.94, tone: [0.2, 0.18, 0.17] },
  'Bactris major': { count: 330, needles: 15, width: 0.0028, length: 0.05, top: 0.93, tone: [0.24, 0.2, 0.18] },
}
export function growThorns(p, wood, grids, links, reach = 1) {
  const form = armour[p.species]
  if (!form || p.asset || grids[0] < 10 || (p.barkDevelopment ?? 1) < 0.3) return 0
  const rng = random(p.seed + 50311)
  const [segments, sides] = grids
  const amount = Math.round(form.count * (p.detail === 'closeup' ? 1 : 0.6))
  const shade = new Color(...form.tone)
  const read = (a, i) => new Vector3().fromArray(a, 3 * i)
  for (let i = 0; i < amount; i++) {
    const t = form.needles
      ? (Math.floor(i / form.needles) + 0.5 + 0.1 * rng()) / Math.ceil(amount / form.needles)
      : (i + rng()) / amount
    const along = (segments / reach) * form.top * (0.02 + 0.98 * t)
    const row = Math.min(segments - 1, Math.floor(along))
    const side = Math.floor(rng() * sides)
    const a = row * (sides + 1) + side
    const f = along - row, g = rng()
    if (along > segments) continue
    const mix = (arr) => {
      const low = read(arr, a).lerp(read(arr, a + 1), g)
      return low.lerp(read(arr, a + sides + 1).lerp(read(arr, a + sides + 2), g), f)
    }
    const point = mix(wood.pos), normal = mix(wood.nor).normalize()
    const axis = read(wood.pos, a + sides + 1).sub(read(wood.pos, a)).normalize()
    const across = new Vector3().crossVectors(axis, normal).normalize()
    const size = 0.6 + 0.7 * rng()
    const u = wood.uv[2 * a], v = wood.uv[2 * a + 1]
    const cols = form.needles ? 2 : 6, rows = form.needles ? 1 : 2
    const lean = form.needles ? 0.55 * (rng() - 0.6) : 0.12 * rng()
    const tip = normal.clone().addScaledVector(axis, lean).addScaledVector(across, form.needles ? 0.5 * (rng() - 0.5) : 0)
    grids.push(rows, cols, 4)
    links.push(0, along / segments, 0)
    for (let j = 0; j <= rows; j++) {
      const q = j / rows
      const girth = form.width * size * (form.needles ? 1 - 0.9 * q : [1.15, 0.62, 0.05][j])
      const reach = form.length * size * (form.needles ? q : [-0.1, 0.34, 1][j])
      for (let k = 0; k <= cols; k++) {
        const angle = (k * 2 * Math.PI) / cols
        const out = across.clone().multiplyScalar(Math.cos(angle)).addScaledVector(axis, Math.sin(angle))
        const n = out.clone().addScaledVector(normal, 0.6).normalize()
        const at = point.clone().addScaledVector(tip, reach).addScaledVector(out, girth)
        wood.vertex(at, n, u + 0.03 * k, v + 0.04 * j, shade)
        const cur = wood.count - 1
        if (j && k) wood.quad(cur - cols - 2, cur - cols - 1, cur, cur - 1)
      }
    }
  }
  return amount
}
