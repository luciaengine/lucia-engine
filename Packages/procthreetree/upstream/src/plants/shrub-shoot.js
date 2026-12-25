import { random } from '../random.js'
import { shootLength } from '../shoot-layout.js'
import { foliageProfile } from '../foliage.js'
import { plantKind, shrubs, usesBranchCards } from './catalog.js'
import { caneBlade } from './woody-shoots.js'

const { abs, ceil, cos, floor, hypot, log2, max, min, PI, round, sin, sqrt } = Math
const turn = PI * (3 - sqrt(5))
const twigs = (profile) => profile.branchlet || profile.pine || profile.spruce

// Shrub blades are longer for their slider value than those of a tree.
export const bushBlade = (species) => species === 'Mānuka' ? 2.6
  : ['Common Heather', 'Rosemary', 'Aak'].includes(species) ? 2.25
  : 1.56
// A card can hold a whole side branch, twigs and all, instead of one shoot.
// Canes with one head, bare flowering wood and thorny frames need their own twigs.
const ownTwigs = new Set(['Ber', 'Gugal', 'Pilu', 'Mezereon'])
const ownFrame = new Set(['calotropis', 'capparis', 'catkin', 'forsythia'])
export const hasBoughs = (species) => plantKind[species] === 'shrub' && !!shrubs[species] && !caneBlade[species] &&
  !ownTwigs.has(species) && !ownFrame.has(shrubs[species].bloom)
export const wholeBranch = (p) => p.cardSpan === 'branch' && hasBoughs(p.species) && usesBranchCards(p)
export const boughLength = 0.27
// Length of a blade, as a share of the plant's height.
export function shrubBlade(p, profile) {
  const twig = twigs(profile)
  if (twig) return shootLength(p, twig) / p.height
  return 0.1 * p.leafSize * (caneBlade[p.species] ?? bushBlade(p.species) * (profile.lengthScale ?? 1))
}
// The same as a share of the card. Shoots of one kind are all about as long.
export function bladeShare(p, profile) {
  const leaf = shrubBlade(p, profile)
  const shoot = wholeBranch(p) ? boughLength : p.species === 'Common Box' ? 0.09 : caneBlade[p.species] ? 0.115 : 0.146
  const share = min(0.5, max(wholeBranch(p) ? 0.03 : 0.04, leaf / (shoot + 0.94 * leaf)))
  // Go in small steps, so that a growing shrub seldom needs a new texture.
  return 2 ** (round(8 * log2(share)) / 8)
}
// Compound and clustered leaves are fewer than those of a common shoot. Thin
// shrubs, and those with heads of flowers, have few leaves on every twig.
const leafCount = {
  'Common Ninebark': 0.7, 'American Elderberry': 0.42, 'Black Chokeberry': 0.55, Winterberry: 0.5,
  Aak: 0.42, Gugal: 0.3, Poinsettia: 0.7, 'Bigleaf Hydrangea': 0.7, 'American Witch-hazel': 0.7,
  'Labrador Tea': 0.7, 'Dwarf Labrador Tea': 0.7, 'Jungle Geranium': 0.7, 'Trailing Lantana': 0.7,
}
export const shootFill = (species) => leafCount[species] ?? 1
// What the texture of a shrub's cards takes from its shape.
export const shootScale = (p) =>
  usesBranchCards(p) && plantKind[p.species] === 'shrub' ? bladeShare(p, foliageProfile(p)) : 0
// Half the width of a card, as a share of its height. Large leaves need more room.
export const shootEdge = (p, profile) => max(0.42, 1.45 * bladeShare(p, profile))

// A card holds one shoot. Share a longer stem between several, or its leaves
// would look oversized.
export function shareStem(line, usual, at, start = 0) {
  const count = max(1, round((line[0].distanceTo(line.at(-1)) * (1 - start)) / usual))
  return Array.from({ length: count }, (_, k) =>
    Object.assign([k, k + 0.5, k + 1].map((n) => at(line, start + ((1 - start) * n) / count)), { whole: line }))
}

// One leafy shoot, seen from the side. Its blades stand all round the stem:
// those behind it lie in shade, those that point at the viewer are foreshortened,
// and each one turns its own way to the light. Lengths are shares of the card's
// height. The blade in tile 0 supplies the outline, veins and colour. Flowers and
// fruit of the user's choice replace some of the leaves, as they do off the cards.
export function paintShrubShoot(p, profile, buffers, tile, flowering) {
  const rand = random(p.seed + 73129 * tile), pick = random(p.seed + 5503 * tile)
  const width = min(0.62, profile.width ?? 0.36)
  // On a conifer every blade is a needled twig of its own.
  const needles = twigs(profile)
  const length = bladeShare(p, profile)
  const edge = shootEdge(p, profile)
  const whole = wholeBranch(p)
  const total = round(p.cardLeaves * (profile.dense ?? 1) * shootFill(p.species) * (whole ? 2.6 : 1))
  // Some hold all their leaves in a tuft at the tip.
  const tuft = profile.tipSpray
  const draw = canvas(buffers, tile, p, edge)
  const tip = 1 - 0.94 * length
  const lean = (rand() - 0.5) * 0.1, kink = (rand() - 0.5) * 0.07
  const axes = [{ x: 0, y: 0, dx: lean, dy: tip, kink }]
  // Small leaves leave room for side twigs between the stem and the edge.
  const room = whole ? max(0.1, edge - 0.9 * length) : max(0.02, min(edge - 0.8 * length, 0.08 + 1.2 * length))
  const splits = p.cardSplits || (tuft ? 0 : round(min(whole ? 9 : 6, total / 11, (0.62 * tip) / length)))
  const first = rand() < 0.5 ? 1 : -1
  for (let i = 0; i < splits; i++) {
    const t = 0.1 + (0.62 * (i + 0.6 * rand())) / splits
    const [x, y] = along(axes[0], t)
    const dx = (i % 2 ? -first : first) * room * min(1, (0.3 + 0.95 * p.cardFan) * (0.8 + 0.3 * rand()) * (1 - 0.35 * t))
    const dy = min(tip - y, abs(dx) * (1 + 0.6 * rand()) + 0.5 * length * (p.cardSplits ? 1.4 : 0.5))
    axes.push({ x, y, dx, dy, kink: -0.12 * dx })
  }
  for (const axis of axes) axis.size = hypot(axis.dx, axis.dy)
  const span = axes.reduce((sum, axis) => sum + axis.size, 0)
  const blades = []
  let left = total
  for (const [k, axis] of axes.entries()) {
    const count = k === axes.length - 1 ? left : min(left, max(2, round((total * axis.size) / span)))
    left -= count
    const phase = 6.28 * rand()
    for (let i = 0; i < count; i++) {
      const t = i ? 1 - ((tuft ? 0.14 : 0.94) * (i - 0.4 + 0.5 * rand())) / count : 1
      const [x, y, tx, ty] = along(axis, t)
      const a = phase + i * turn
      // Blades near the tip lean forward along the stem.
      const lift = i ? 0.24 + 0.6 * t ** 3 + 0.7 * (rand() - 0.5) : 2.6
      const across = cos(a) / hypot(1, lift), forward = lift / hypot(1, lift)
      let dx = across * ty + forward * tx, dy = forward * ty - across * tx
      const dz = sin(a) / hypot(1, lift), flat = max(0.2, sqrt(1 - dz * dz))
      const roll = (rand() - 0.5) * 2, c = cos(roll), s = sin(roll)
      let size = length * (0.82 + 0.36 * rand())
      // Keep the whole blade on the card.
      const half = size * width * 0.7
      size *= min(1, max(0.1, edge - 0.008 - half - x * Math.sign(dx)) / (abs(dx) * size + 1e-6), max(0.1, 0.99 - y) / (max(0, dy) * size + 1e-6))
      const sx = dy / flat, sy = -dx / flat
      const depth = 0.5 + 0.5 * dz
      // Painted ones all face the viewer, so fewer of them look like as many.
      if (flowering && pick() < 0.7 * p.organDensity) {
        const k = min(edge - 0.01 - abs(x), 0.99 - y, size * p.organSize * (needles ? 0.55 : 1))
        const light = 0.12 * (pick() - 0.5)
        blades.push({
          x, y, tile: tile === 1 && pick() < 0.5 ? 3 : 2, depth: 0.55 + 0.45 * depth,
          ax: dx * k / flat, ay: dy * k / flat, bx: 0.5 * k * sx, by: 0.5 * k * sy,
          bow: 0, shade: 0.8 + 0.2 * depth + light, tilt: [0.5 * dx, 0.5 * dy],
        })
        continue
      }
      blades.push({
        x, y, depth,
        ax: dx * size, ay: dy * size,
        bx: size * width * (-c * sx - s * dz * dx / flat),
        by: size * width * (-c * sy - s * dz * dy / flat),
        bow: 0.5 * (rand() - 0.5),
        shade: ((needles ? 0.74 : 0.41) + 0.4 * depth + 0.1 * t + 0.18 * (rand() - 0.5)) * (tuft ? 0.72 : 1),
        tilt: [s * sx - (c * dz * dx) / flat, s * sy - (c * dz * dy) / flat].map((x) => (x * (needles ? 0.4 : 1)) / (c * flat)),
      })
    }
  }
  blades.sort((a, b) => a.depth - b.depth)
  const behind = blades.filter((blade) => blade.depth < 0.5)
  for (const blade of behind) draw.blade(blade, length)
  for (const [k, axis] of axes.entries())
    for (let i = 0; i < 4; i++) {
      const [x, y] = along(axis, i / 4), [u, v] = along(axis, (i + 1) / 4)
      draw.stem(x, y, u - x, v - y, (k ? 0.004 : 0.0065) * (whole ? 0.6 : 1) * (1 - 0.12 * i))
    }
  for (const blade of blades.slice(behind.length)) draw.blade(blade, length)
}

// Point and direction on a gently bent stem.
function along({ x, y, dx, dy, kink }, t) {
  const bend = 4 * kink * t * (1 - t), slope = 4 * kink * (1 - 2 * t)
  const tx = dx + slope * dy, ty = dy - slope * dx, k = 1 / hypot(tx, ty)
  return [x + dx * t + bend * dy, y + dy * t - bend * dx, tx * k, ty * k]
}

function canvas({ albedo, orm, height, tilt, n }, tile, p, edge) {
  const side = n / 2, first = ((tile >> 1) * n + (tile % 2)) * side
  const bark = [1, 3, 5].map((i) => parseInt(p.bark.slice(i, i + 2), 16))
  for (let row = 0; row < side; row++)
    for (let i = first + row * n; i < first + row * n + side; i++) {
      albedo[4 * i + 3] = 0
      height[i] = 0
    }
  const column = (u) => (0.5 + u / (2 * edge)) * side
  // Steps to the next pixel in card units, a third at a time.
  const du = (2 * edge) / side / 3, dv = 1 / side / 3
  // Visit the pixels around a parallelogram that runs along (ax, ay) and spreads
  // by (bx, by) to both sides.
  function visit(x, y, ax, ay, bx, by, grow, ink) {
    const det = ax * by - ay * bx
    if (abs(det) < 1e-8) return
    const mx = abs(bx) * grow, my = abs(by) * grow
    const right = min(side - 2, ceil(column(x + max(0, ax) + mx))), high = min(side - 2, ceil((y + max(0, ay) + my) * side))
    const m = [by / det, -bx / det, -ay / det, ax / det]
    for (let row = max(1, floor((y + min(0, ay) - my) * side)); row <= high; row++)
      for (let col = max(1, floor(column(x + min(0, ax) - mx))); col <= right; col++) {
        const u = ((col + 0.5) / side - 0.5) * 2 * edge - x, v = (row + 0.5) / side - y
        const t = u * m[0] + v * m[1], s = u * m[2] + v * m[3]
        if (t > -0.15 && t < 1.15 && abs(s) < grow + 0.3) ink(first + row * n + col, t, s, m)
      }
  }
  function blade({ x, y, ax, ay, bx, by, bow, shade, depth, tile = 0, tilt: [nx, ny] }, length) {
    const grow = 1 + abs(bow), arc = (t) => 4 * bow * t * (1 - t)
    const origin = ((tile >> 1) * n + (tile % 2)) * side
    const texel = (t, s) =>
      t < 0 || t >= 1 || s <= -1 || s >= 1 ? -1 : origin + floor(t * side) * n + floor((0.5 + 0.5 * s) * side)
    // It throws a soft shadow on the ones that are already there.
    visit(x + 0.05 * length, y - 0.09 * length, ax, ay, bx, by, grow + 0.2, (i, t, s) => {
      if (!albedo[4 * i + 3]) return
      let cover = 0
      for (const [a, b] of spots) {
        const from = texel(t + a, s + b - arc(t))
        if (from >= 0 && albedo[4 * from + 3] > 100) cover++
      }
      if (cover) for (let c = 0; c < 3; c++) albedo[4 * i + c] *= 1 - 0.085 * cover
    })
    // Blades arch along the rib and cup across it, so a glint covers only a part.
    // Fruit and flowers are rounder.
    const limit = min(1, 0.95 / max(1e-6, hypot(nx, ny)))
    const arch = (tile ? 1.3 : 0.75) / max(1e-6, hypot(ax, ay)), cup = (tile ? 0.75 : 0.34) / max(1e-6, hypot(bx, by))
    const mix = [0, 0, 0, 0, 0, 0]
    visit(x, y, ax, ay, bx, by, grow, (i, t, s, m) => {
      let cover = 0, rise = 0
      mix.fill(0)
      for (let b = -1; b <= 1; b++)
        for (let a = -1; a <= 1; a++) {
          const q = t + a * du * m[0] + b * dv * m[1]
          const from = texel(q, s + a * du * m[2] + b * dv * m[3] - arc(q))
          const alpha = from < 0 ? 0 : albedo[4 * from + 3]
          if (!alpha) continue
          cover += alpha
          rise += height[from] * alpha
          for (let c = 0; c < 3; c++) {
            mix[c] += albedo[4 * from + c] * alpha
            mix[c + 3] += orm[4 * from + c] * alpha
          }
        }
      if (!cover) return
      const over = albedo[4 * i + 3] ? cover / 2295 : 1
      for (let c = 0; c < 3; c++) {
        albedo[4 * i + c] += ((mix[c] / cover) * shade - albedo[4 * i + c]) * over
        orm[4 * i + c] += ((mix[c + 3] / cover) * (c ? 1 : 0.62 + 0.38 * depth) - orm[4 * i + c]) * over
      }
      albedo[4 * i + 3] = max(albedo[4 * i + 3], cover / 9)
      height[i] = (rise / cover) * length
      if (over > 0.5) {
        tilt[2 * i] = nx * limit + arch * (t - 0.5) * ax + cup * s * bx
        tilt[2 * i + 1] = ny * limit + arch * (t - 0.5) * ay + cup * s * by
      }
    })
    if (!tile) stem(x, y, 0.16 * ax, 0.16 * ay, 0.007 * length, albedoAt(shade))
  }
  // The petiole takes the colour of its own midrib.
  const rib = 4 * (floor(0.3 * side) * n + floor(side / 2))
  const albedoAt = (shade) => [0, 1, 2].map((c) => albedo[rib + c] * shade)
  function stem(x, y, dx, dy, radius, colour = bark) {
    const size = hypot(dx, dy)
    if (!size) return
    const wide = max(0.55 / side, radius * p.cardThickness)
    visit(x, y, dx, dy, (dy / size) * wide, (-dx / size) * wide, 1, (i, t, s) => {
      if (t < 0 || t > 1.02 || abs(s) > 1) return
      for (let c = 0; c < 3; c++) {
        albedo[4 * i + c] = colour[c] * (0.92 - 0.34 * s * s)
        orm[4 * i + c] = [215, 190, 0][c]
      }
      albedo[4 * i + 3] = 255
      height[i] = 0.04 * (1 - s * s)
      tilt[2 * i] = tilt[2 * i + 1] = 0
    })
  }
  return { blade, stem }
}
const spots = [[0, 0], [0.06, 0], [-0.06, 0], [0, 0.2], [0, -0.2]]
