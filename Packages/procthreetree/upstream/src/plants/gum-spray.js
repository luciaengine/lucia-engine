import { presetHeight, random } from '../rules.js'
import { floweringShape, fruitShape, plantKind } from './catalog.js'
import { paintShrubShoot } from './shrub-shoot.js'
import { frondLeaflets, frondShape, isFan, isFrond } from './frond-cards.js'
import { fronds } from './fronds.js'
import { paintSprig, sprigTwig } from './countries/new-zealand/giants-models.js'

export const sprayWidth = 0.42

// Cluster blades on native crowns only. Grafting a gum leaf onto another
// species must transfer the blade, not the original tree's shoot spacing.
export function gumSprayScale(p, profile) {
  if (profile.twigs) return p.leafForm === 'native' ? (profile.sprig?.span ?? profile.twigs) : 0
  if (!profile.adultLength || profile.blade !== p.species || p.leafForm !== 'native') return 0
  const span = presetHeight(p.species) / profile.adultLength
  // Broad blades need a longer branchlet. A handful of them on a short one
  // would read as a single lobed leaf from a distance.
  const broad = Math.min(1, Math.max(0, ((profile.width ?? 0) - 0.11) * 14))
  return Math.min(6, Math.max(1.8 + 1.4 * broad, (0.29 + 0.07 * broad) * Math.sqrt(span)))
}

// Reuse the native blade in tile zero, including its veins, colour and
// cutout. All coordinates below are in fractions of the shoot length.
export function paintGumSpray(p, profile, { albedo, orm, height, n }) {
  const scale = gumSprayScale(p, profile)
  if (!scale) return
  const rand = random(p.seed + 419)
  const length = 1 / scale
  if (profile.sprig) {
    const length = 1 / profile.twigs
    const stamp = sprayStamp({ albedo, orm, height, n }, profile.width, length, rand, sprigTwig(profile), 1, 1, undefined, 0.78, 0.4)
    return paintSprig(stamp, profile, length, rand, 2 / n)
  }
  if (profile.twigs) {
    const stamp = sprayStamp({ albedo, orm, height, n }, profile.width, length, rand, undefined, 1, 1, undefined, 0.78, 0.4)
    if (profile.brush) return paintBrush(stamp, length, rand)
    const tip = 1 - length
    const lean = (rand() - 0.5) * 0.12
    stamp(0, 0, lean, tip, true)
    leaf(stamp, lean, tip, -lean, length)
    paintTwig(stamp, length, lean, tip, profile.width, rand)
    return
  }
  const stamp = sprayStamp({ albedo, orm, height, n }, profile.width, length, rand, undefined, 1, 1, undefined, 0.84, 0.55)
  const broad = Math.min(1, Math.max(0, (profile.width - 0.11) * 14))
  const total = Math.round((0.27 - 0.09 * broad) / (length * length * Math.max(0.1, profile.width)))
  drawGumBranchlet(stamp, gumBranchlet(profile.width, length, rand, Math.max(7, Math.min(64, total)), 1 - 0.42 * broad))
}

// The source petiole is too thin to survive at this size.
function leaf(stamp, x, y, dx, dy) {
  stamp(x, y, dx * 0.16, dy * 0.16, 0.7)
  stamp(x, y, dx, dy)
}

function drawGumBranchlet(stamp, { stems, leaves }) {
  for (const [x, y, dx, dy] of stems) stamp(x, y, dx, dy, true)
  // The source blade's petiole is too thin to survive at this size.
  for (const [x, y, dx, dy] of leaves) stamp(x, y, dx * 0.17, dy * 0.17, 0.5)
  for (const [x, y, dx, dy, bow] of leaves) stamp(x, y, dx, dy, false, 0, bow)
}

// Linear leaves stand clear of every twig of a paperbark, with daylight
// between them. Closer spacing would merge them into a flat, fern-like frond.
function paintBrush(stamp, length, rand) {
  const tip = 1 - length * 0.9
  const lean = (rand() - 0.5) * 0.12
  const shoots = [[0, 0, lean, tip]]
  const first = rand() < 0.5 ? 1 : -1
  for (let i = 0; i < 3; i++) {
    const t = 0.06 + 0.2 * (i + 0.5 * rand())
    const dx = (i % 2 ? first : -first) * (sprayWidth - length * 0.62) * (0.72 + 0.28 * rand())
    const dy = Math.min(tip * (1 - t), Math.abs(dx) * (1.25 + 0.5 * rand()))
    shoots.push([lean * t, tip * t, dx, dy])
  }
  for (const shoot of shoots) stamp(...shoot, 1.1)
  for (const [k, [x, y, dx, dy]] of shoots.entries()) {
    const heading = Math.atan2(dx, dy)
    const leaves = Math.round(Math.hypot(dx, dy) / (length * 0.21))
    for (let i = k ? 2 : 1; i <= leaves; i++) {
      const t = i / leaves
      const side = i === leaves ? 0 : i % 2 ? 1 : -1
      const angle = heading + side * (0.86 - 0.34 * t + 0.34 * (rand() - 0.5))
      const size = length * (0.74 + 0.26 * rand())
      const bx = x + dx * t, by = y + dy * t
      const ex = size * Math.sin(angle), ey = size * Math.cos(angle)
      if (Math.abs(bx + ex) > sprayWidth - 0.01 || by + ey > 0.99) continue
      stamp(bx, by, ex * 0.16, ey * 0.16, 0.8)
      stamp(bx, by, ex, ey, false, 0, 0.05 * side)
    }
  }
}

// Broad blades need air between them, or the twig reads as one lobed leaf.
// Alternate short side shoots, each with a terminal blade and one or two pairs.
function paintTwig(stamp, length, lean, tip, width, rand) {
  const slim = Math.min(1, 0.3 / Math.max(0.05, width))
  const nodes = Math.round((1.15 * slim ** 0.45) / length)
  const leaves = []
  for (let j = 0; j < nodes; j++) {
    const t = (j + 0.25 + 0.5 * rand()) / nodes
    const sign = j % 2 ? 1 : -1
    const x = lean * t
    const y = tip * t
    const reach = Math.max(length * 0.35, (sprayWidth - length * 0.86) * (1 - 0.72 * t) * (0.72 + 0.28 * rand()))
    const dx = sign * reach
    const dy = Math.min(tip - y, reach * (0.55 + 0.5 * rand()))
    stamp(x, y, dx, dy, true)
    const sites = Math.max(1, Math.round((Math.hypot(dx, dy) * (1.5 + slim * 0.8)) / length))
    for (let k = 0; k <= sites; k++) {
      const a = (k + 0.35) / (sites + 0.35)
      const last = k === sites
      const turn = Math.atan2(dx, dy) + (last ? 0 : (k % 2 ? 1 : -1) * (0.75 + 0.35 * rand()))
      const size = length * (0.74 + 0.24 * rand())
      leaves.push([x + dx * a, y + dy * a, size * Math.sin(turn), size * Math.cos(turn)])
    }
  }
  for (const [x, y, dx, dy] of leaves) {
    const room = sprayWidth - 0.004 - length * width * 0.6
    const over = Math.max(0, Math.abs(x + dx) - room)
    leaf(stamp, x, y, dx - Math.sign(dx) * over, Math.min(dy, 0.985 - y))
  }
}

// One hanging branchlet. Adult gum leaves dangle almost parallel from a few
// wiry twigs with sky between them. Blades that fan out from the shoot and
// overlap at the base would fuse into one lobed, maple-like silhouette.
function gumBranchlet(width, length, rand, total, fan = 1, mirror = 1) {
  const wide = Math.max(0.1, width)
  const stems = []
  const sites = []
  const top = 1 - length * 0.92
  const twig = (x, y, dx, dy) => {
    const kink = (rand() - 0.5) * 0.16 * Math.hypot(dx, dy)
    stems.push([x, y, dx * 0.52 + kink, dy * 0.5], [x + dx * 0.52 + kink, y + dy * 0.5, dx * 0.48 - kink, dy * 0.5])
    return (t) => t < 0.5
      ? [x + 2 * t * (dx * 0.52 + kink), y + dy * t]
      : [x + dx * 0.52 + kink + (2 * t - 1) * (dx * 0.48 - kink), y + dy * t]
  }
  const lean = (rand() - 0.5) * 0.16
  const lines = [{ at: twig(0, 0, lean, top), size: top, dx: lean }]
  const forks = Math.max(2, Math.round(1 + 0.8 / length))
  const first = (rand() < 0.5 ? 1 : -1) * mirror
  for (let i = 0; i < forks; i++) {
    const t = 0.04 + (0.62 * (i + 0.7 * rand())) / forks
    const [x, y] = lines[0].at(t)
    const sign = i % 2 ? -first : first
    const dx = sign * Math.min(1, fan) * (sprayWidth - length * 0.2) * (0.62 + 0.32 * rand()) * (1 - 0.3 * t)
    const dy = Math.min(top - y, Math.abs(dx) * (0.3 + 0.62 * rand()))
    lines.push({ at: twig(x, y, dx, dy), size: Math.hypot(dx, dy), dx })
  }
  const span = lines.reduce((sum, line) => sum + line.size, 0)
  for (const [k, line] of lines.entries()) {
    const count = Math.max(2, Math.round((total * line.size) / span))
    for (let i = 0; i < count; i++) {
      const t = i ? 1 - (0.9 * (i - 0.25 + 0.5 * rand())) / count : 1
      sites.push([...line.at(t), i ? (i % 2 ? 1 : -1) : 0, Math.sign(line.dx) * (k ? 0.1 : 0)])
    }
  }
  // Fill the outer nodes first. Each blade takes the clearest of a few hanging
  // directions, so neighbouring margins stay apart.
  const leaves = []
  const points = []
  for (const [x, y, side, drift] of sites) {
    let best, least = Infinity
    for (let i = 0; i < 9; i++) {
      const angle = drift + (side ? side * (0.62 * rand() - 0.06) : (rand() - 0.5) * 0.3)
      const size = length * (0.74 + 0.27 * rand())
      const dx = size * Math.sin(angle), dy = size * Math.cos(angle)
      const reach = Math.abs(x + dx) + size * wide * 0.6
      if (reach > sprayWidth || y + dy > 0.995) continue
      const bow = -Math.sign(angle || 1) * (0.04 + 0.09 * rand())
      const own = [0.24, 0.45, 0.66, 0.88].map((t) => {
        const b = bow * 4 * t * (1 - t)
        return [x + dx * t + dy * b, y + dy * t - dx * b]
      })
      let cost = 0
      for (const a of own)
        for (const b of points) cost += Math.max(0, 1 - Math.hypot(a[0] - b[0], a[1] - b[1]) / (size * wide * 1.9)) ** 2
      if (cost < least) {
        least = cost
        best = [[x, y, dx, dy, bow], own]
      }
    }
    if (!best || least > 3.4) continue
    leaves.push(best[0])
    points.push(...best[1])
  }
  return { stems, leaves }
}

function sprayStamp({ albedo, orm, height, n }, width, length, rand, bark, target = 1, thickness = 1, bamboo, light = 0.78, soft = 0) {
  const side = n / 2
  const offset = ((target >> 1) * n + target % 2) * side
  const span = 2 * sprayWidth
  // Average the blade over each pixel, so that a small leaf keeps a smooth
  // margin. A single sample leaves steps that read as teeth.
  const taps = [-0.33, 0, 0.33]
  function blend(dst, along, across, len, radius, shade) {
    const mix = [0, 0, 0], surface = [0, 0, 0]
    let cover = 0, rise = 0
    for (const v of taps) {
      const row = Math.min(side - 1, Math.max(0, Math.floor((along + v / (len * side)) * side)))
      for (const u of taps) {
        const col = Math.min(side - 1, Math.max(0, Math.floor((across + (u * span) / (2 * radius * side)) * side)))
        const src = row * n + col
        const alpha = albedo[4 * src + 3]
        if (!alpha) continue
        cover += alpha
        rise += height[src] * alpha
        for (let c = 0; c < 3; c++) {
          mix[c] += albedo[4 * src + c] * alpha
          surface[c] += orm[4 * src + c] * alpha
        }
      }
    }
    if (!cover) return
    const alpha = cover / 9
    const over = albedo[4 * dst + 3] ? Math.min(1, alpha / 255) : 1
    for (let c = 0; c < 3; c++) {
      albedo[4 * dst + c] += ((mix[c] / cover) * shade - albedo[4 * dst + c]) * over
      orm[4 * dst + c] += (surface[c] / cover - orm[4 * dst + c]) * over
    }
    albedo[4 * dst + 3] = Math.max(albedo[4 * dst + 3], alpha)
    height[dst] = (rise / cover) * length
  }
  // Each blade throws a narrow shadow on the ones below it. Without it two
  // overlapping leaves of one colour merge into a lobed one.
  function shadeAround(x, y, dx, dy, bow, len, radius) {
    const rim = Math.max(1.5 / side, radius * 0.42)
    const reach = radius + rim + Math.abs(bow) * len
    const left = Math.max(1, Math.floor((0.5 + (x + Math.min(0, dx) - reach) / span) * side))
    const right = Math.min(side - 2, Math.floor((0.5 + (x + Math.max(0, dx) + reach) / span) * side))
    const low = Math.max(1, Math.floor((y + Math.min(0, dy) - reach) * side))
    const high = Math.min(side - 2, Math.ceil((y + Math.max(0, dy) + reach) * side))
    for (let row = low; row <= high; row++) {
      const v = (row + 0.5) / side - y
      for (let col = left; col <= right; col++) {
        const dst = row * n + offset + col
        if (!albedo[4 * dst + 3]) continue
        const u = ((col + 0.5) / side - 0.5) * span - x
        const along = (u * dx + v * dy) / (len * len)
        if (along < 0.12 || along > 1.04) continue
        const t = Math.min(1, along)
        const across = Math.abs((u * dy - v * dx) / len - bow * len * 4 * t * (1 - t))
        // Follow the lance outline of the blade.
        const edge = radius * 0.92 * Math.sin(Math.PI * Math.min(1, 0.06 + 0.94 * t)) ** 0.8
        const dim = 1 - soft * Math.max(0, 1 - Math.max(0, across - edge) / rim)
        for (let c = 0; c < 3; c++) albedo[4 * dst + c] *= dim
      }
    }
  }
  for (let y = 0; y < side; y++) {
    const start = y * n + offset
    for (let i = start; i < start + side; i++) {
      albedo[i * 4 + 3] = 0
      height[i] = 0
    }
  }
  return function stamp(x, y, dx, dy, stem = false, tile = 0, bow = 0) {
    const len = Math.hypot(dx, dy)
    if (!len) return
    const radius = stem ? Math.max(0.6 / side, length * 0.018 * thickness * stem) : len * (tile ? 0.5 : width)
    const shade = stem ? (bark ? 1 : 0.68) : light + 0.36 * rand()
    const column = (u) => Math.floor((0.5 + u / span) * side)
    const sag = Math.abs(bow) * len
    const fine = soft && !stem && !tile
    if (fine) shadeAround(x, y, dx, dy, bow, len, radius)
    const left = Math.max(1, column(x + Math.min(0, dx) - radius - sag))
    const right = Math.min(side - 2, column(x + Math.max(0, dx) + radius + sag))
    const low = Math.max(bark && stem ? 0 : 1, Math.floor((y + Math.min(0, dy) - radius - sag) * side))
    const high = Math.min(side - 2, Math.ceil((y + Math.max(0, dy) + radius + sag) * side))
    for (let row = low; row <= high; row++) {
      const v = (row + 0.5) / side - y
      for (let col = left; col <= right; col++) {
        const u = ((col + 0.5) / side - 0.5) * span - x
        const along = (u * dx + v * dy) / (len * len)
        const across = 0.5 + ((u * dy - v * dx) / len - bow * len * 4 * along * (1 - along)) / (2 * radius)
        if (along < 0 || along >= 1 || across < 0 || across >= 1) continue
        if (stem && bark && radius * (1 - 0.46 * along) > 0.6 / side &&
          Math.abs(across - 0.5) > 0.5 - 0.23 * along) continue
        if (bamboo && !stem && Math.abs(across - 0.5) > 0.48 * Math.sin(Math.PI * along) ** 0.78) continue
        if (fine) {
          blend(row * n + offset + col, along, across, len, radius, shade)
          continue
        }
        const src = (Math.floor(along * side) + (tile >> 1) * side) * n +
          Math.floor(across * side) + (bamboo || tile % 2 ? side : 0)
        const alpha = stem ? 255 : albedo[4 * src + 3]
        if (!alpha) continue
        const dst = row * n + offset + col
        for (let c = 0; c < 3; c++) {
          albedo[4 * dst + c] = (stem && bark ? bark[c] : albedo[4 * src + c] * (bamboo ? bamboo[c] / 255 : 1)) * shade
          orm[4 * dst + c] = stem && bark ? [230, 190, 0][c] : orm[4 * src + c]
        }
        albedo[4 * dst + 3] = alpha
        height[dst] = stem ? 0.04 : height[src] * length
      }
    }
  }
}

// Keep the source blade in 0 and reserve 2 for separate blossoms, cones and fruit.
const hasOrgans = (organ) => floweringShape(organ) || fruitShape(organ) || organ === 'cone'
// Shrubs carry their own flowers and berries in front of the cards. These use
// both organ tiles, one often for stalks or a contrasting centre.
const ownBlooms = (p, organ) => plantKind[p.species] === 'shrub' && p.organ === 'native' && hasOrgans(organ)
export function branchCardTiles(p, organ) {
  if (p.asset === 'nature') return [2, 3]
  // Tile 2 keeps the dead leaflets of a tree fern, and tile 3 has their card.
  if (isFan(p.species)) return []
  if (isFrond(p.species)) return fronds[p.species]?.bole ? (fronds[p.species].dead ? [1, 3] : [1]) : [1, 2, 3]
  if (p.legacyBranchCards || ownBlooms(p, organ)) return [1]
  return hasOrgans(organ) ? [1, 3] : [1, 2, 3]
}

// The parts of the leaf texture that hold placed cards. The leaves keep the rest.
export function placedCardTiles(p, profile, organ) {
  const own = gumSprayScale(p, profile) || profile.sunTile
  return branchCardTiles(p, organ)
    .filter((tile) => tile !== 1 || !own)
    .reverse()
}

export function paintBranchCards(p, profile, buffers, organ, tiles = branchCardTiles(p, organ)) {
  const flowering = hasOrgans(organ) && !ownBlooms(p, organ) && (p.development == null || p.development > 0.16)
  for (const tile of tiles) paintBranchCard(p, profile, buffers, flowering, tile)
}

function paintBranchCard(p, profile, buffers, flowering, tile) {
  const rand = random(p.seed + 73129 * tile)
  if (isFrond(p.species)) return paintFrond(p, profile, buffers, tile, rand)
  const gum = gumSprayScale(p, profile)
  const needles = profile.branchlet || profile.spruce || profile.pine
  if (plantKind[p.species] === 'shrub') return paintShrubShoot(p, profile, buffers, tile, flowering)
  if (gum && !profile.twigs && !p.cardSplits) {
    // The same open branchlet as the leaf spray, on the card's leaf budget.
    // Bark-coloured twigs would show as a white skeleton on pale gums.
    const blade = Math.max(0.1, profile.width)
    const size = Math.max(0.13, Math.min(0.32, Math.sqrt(0.29 / (p.cardLeaves * blade))))
    const stamp = sprayStamp(buffers, profile.width, size, rand, undefined, tile, p.cardThickness, undefined, 0.84, 0.55)
    const branchlet = gumBranchlet(profile.width, size, rand, p.cardLeaves, 0.42 + 0.89 * p.cardFan, tile === 3 ? -1 : 1)
    drawGumBranchlet(stamp, branchlet)
    if (flowering) paintCardOrgans(p, profile, rand, stamp, branchlet.leaves, tile)
    return
  }
  const sprays = profile.sprig || (profile.twigs >= 2 && !profile.divided && !profile.brush)
  if (sprays && gum && !p.cardSplits) return paintSprigCard(p, profile, buffers, flowering, tile, rand)
  if (profile.strand && !p.cardSplits) return paintStrand(p, profile, buffers, flowering, tile, rand)
  const width = needles ? 0.42 : Math.min(0.65, (profile.width ?? 0.36) * (gum ? 1.55 : 1))
  const count = p.cardLeaves
  const length = Math.min(0.36, (gum || needles ? 1.43 : 0.93) / Math.sqrt(count)) * (width < 0.18 ? 1.12 : 1)
  const bark = [1, 3, 5].map((i) => parseInt((p.bark ?? p.leaf).slice(i, i + 2), 16))
  const stamp = sprayStamp(buffers, width, length, rand, bark, tile, p.cardThickness,
    p.asset === 'nature' && [1, 3, 5].map((i) => parseInt(p.tips.slice(i, i + 2), 16)))
  const tip = 0.98 - length
  const lean = (rand() - 0.5) * 0.12
  const ranks = Math.min(10, Math.ceil((count - 1) / (gum ? 2 : 3)))
  const forks = tile === 2 ? ranks + 1 : tile === 3 ? Math.max(2, ranks - 1) : ranks
  const leaves = []
  stamp(0, 0, lean, tip, true)
  if (p.cardSplits) {
    // Long secondary axes, each carrying alternating blades. Distribute the
    // original leaf budget across the leader and forks, including their tips.
    const splits = Math.min(p.cardSplits, count - 1)
    for (let i = 0; i <= splits; i++) {
      const sign = (i % 2 ? -1 : 1) * (tile === 3 ? -1 : 1)
      const t = i ? 0.12 + 0.44 * (i - 1) / splits : 0
      const x = lean * t, y = tip * t
      const dx = i ? sign * (0.055 + 0.245 * p.cardFan) * (1 - 0.48 * t) : lean
      const dy = (tip - y) * (i ? 0.67 + 0.27 * rand() : 1)
      if (i) stamp(x, y, dx, dy, true)
      const sites = Math.ceil((count - i) / (splits + 1))
      for (let k = i ? 0 : 1; k < sites; k++) {
        const a = 1 - 0.82 * k / sites
        const base = x + dx * a, start = y + dy * a
        const angle = Math.atan2(dx, dy) * 0.65 + (k ? (k % 2 ? 1 : -1) * (0.31 + 0.55 * rand()) : 0)
        const size = Math.min(length * (0.7 + rand() * 0.3), 0.98 - start,
          (sprayWidth - Math.abs(base) - 0.01) / Math.hypot(Math.sin(angle), width))
        leaves.push([base, start, size * Math.sin(angle), size * Math.cos(angle)])
      }
    }
  } else for (let i = 0; i < forks; i++) {
    const sign = (i % 2 ? 1 : -1) * (tile === 3 ? -1 : 1)
    const t = 0.1 + 0.78 * (i + rand() * (tile === 1 ? 0.5 : 0.9)) / forks
    const x = lean * t, y = tip * t
    const dx = sign * (0.22 + 1.2 * p.cardFan) * (0.21 - 0.13 * t) * (0.78 + rand() * 0.28) * (gum || needles ? 0.75 : 1)
    const dy = Math.min(tile === 2 ? 0.11 : 0.18, (tip - y) * 0.76)
    stamp(x, y, dx, dy, true)
    const sites = Math.ceil((count - 1 - i) / forks)
    for (let k = 0; k < sites; k++) {
      const a = (k + 1) / sites
      const angle = sign * ((k % 2 ? 0.06 : 0.91) + 0.52 * (rand() - 0.5))
      const base = x + dx * a, start = y + dy * a
      const size = Math.min(length * (0.78 + rand() * 0.3), 0.98 - start,
        (sprayWidth - Math.abs(base) - 0.01) / Math.hypot(Math.sin(angle), width))
      leaves.push([base, start, size * Math.sin(angle), size * Math.cos(angle)])
    }
  }
  // Some source tiles leave a gutter below the petiole.
  for (const [x, y, dx, dy] of leaves) stamp(x, y, dx * 0.19, dy * 0.19, true)
  for (const blade of leaves) stamp(...blade)
  stamp(lean, tip, -lean, length)
  if (flowering) paintCardOrgans(p, profile, rand, stamp, leaves, tile)
}

// The shoots of a weeping willow hang for metres, with small leaves all the way
// down. The card is far longer than wide, so the tile stretches them sideways.
function paintStrand(p, profile, buffers, flowering, tile, rand) {
  const { strand: length } = profile, stretch = 1.7
  const bark = [1, 3, 5].map((i) => parseInt((p.bark ?? p.leaf).slice(i, i + 2), 16))
  const stamp = sprayStamp(buffers, profile.width * stretch, length, rand, bark, tile, p.cardThickness, undefined, 0.78, 0.35)
  const count = Math.max(1, Math.round(1 + 2 * p.cardFan))
  const total = Math.round(2.1 * p.cardLeaves)
  const lines = []
  for (let i = 0; i < count; i++) {
    const side = (i % 2 ? 1 : -1) * (tile === 3 ? -1 : 1) * (i ? 1 : 0)
    const from = i ? 0.02 + (0.4 * (i - 1 + rand())) / count : 0
    lines.push({
      from, sway: 0.02 + 0.02 * rand(), phase: 6.3 * rand(),
      out: side * (0.13 + 0.15 * ((i + 1) >> 1) / Math.max(1, count >> 1)) * (0.85 + 0.3 * rand()),
      to: 0.985 - length - (i ? 0.16 * rand() : 0),
    })
  }
  // Side shoots leave the first one and soon hang beside it.
  const at = ({ from, to, sway, phase, out }, t) => [
    out * Math.min(1, 2.6 * t) ** 0.7 + sway * (Math.sin(phase + 5 * t) - Math.sin(phase)) * t, from + (to - from) * t]
  const run = lines.reduce((sum, l) => sum + l.to - l.from, 0)
  const leaves = []
  for (const line of lines) {
    let last = at(line, 0)
    for (let k = 1; k <= 8; k++) {
      const next = at(line, k / 8)
      stamp(...last, next[0] - last[0], next[1] - last[1], 0.8)
      last = next
    }
    const sites = Math.max(3, Math.round((total * (line.to - line.from)) / run))
    for (let k = 0; k <= sites; k++) {
      const t = (k + 0.6 * rand()) / (sites + 0.6)
      const [x, y] = at(line, t), size = length * (0.75 + 0.4 * rand())
      const angle = k === sites ? 0 : (k % 2 ? 1 : -1) * (0.22 + 0.4 * rand())
      const dy = Math.min(size * Math.cos(angle), 0.99 - y)
      const dx = Math.max(-sprayWidth + 0.02 - x, Math.min(sprayWidth - 0.02 - x, stretch * size * Math.sin(angle)))
      leaves.push([x, y, dx, dy])
    }
  }
  leaves.sort((a, b) => a[1] - b[1])
  for (const leaf of leaves) stamp(...leaf)
  if (flowering) paintCardOrgans(p, profile, rand, stamp, leaves, tile)
}

function paintFrond(p, profile, buffers, tile, rand) {
  const { reach, total, pairs } = frondShape(p.species)
  const room = sprayWidth - 0.008
  // The tile is a few times higher than wide on the plant, which squeezes the
  // leaflets. Leave daylight between them.
  const half = Math.max(0.0045, (profile.width ?? 0.045) * reach / total)
  const dead = fronds[p.species]?.bole && tile === 3
  const fill = dead ? 0.8 : 1.35
  const amount = Math.min(1, fill / (half * pairs * 2)) * Math.sqrt(p.cardLeaves / 17)
  const { leaflets, tip } = frondLeaflets(p.species, amount, room, rand)
  const stamp = sprayStamp(buffers, half / room, 0.5, rand, undefined, tile, p.cardThickness, undefined, 0.72, 0.3)
  for (const leaflet of leaflets) stamp(...leaflet, false, dead ? 2 : 0)
  // The dry stalk is drawn by the solid one behind it.
  if (!dead) stamp(0, 0.003, 0, tip, 0.7)
}

// Beeches, rātā and Holm Oak carry sprays of small blades. A shoot long enough for a card
// holds several of them, so set whole sprays along it with blades near their
// real size.
function paintSprigCard(p, profile, buffers, flowering, tile, rand) {
  const { twigs, sprig = { forks: 5, gap: 0.72 } } = profile
  // Length of one spray on the card, and of one blade. Below this a blade is
  // lost in the smaller mipmaps.
  const spray = Math.min(0.62, 0.44 * Math.sqrt(17 / p.cardLeaves))
  const length = Math.max(0.05, spray / twigs)
  const stamp = sprayStamp(buffers, profile.width, length, rand, sprigTwig(profile), tile, p.cardThickness, undefined, 0.72, 0.4)
  const lean = (rand() - 0.5) * 0.1
  const flip = tile === 3 ? -1 : 1
  const sites = [[0, 0.99 - spray, 0]]
  const pairs = Math.max(2, Math.round(1.75 / spray))
  for (let i = 0; i < pairs; i++) {
    const t = 0.03 + (0.93 - spray) * (i + 0.25 * rand()) / (pairs - 1 || 1)
    for (const side of [-1, 1])
      sites.push([lean * t, t + 0.05 * side * flip * (tile === 2 ? 0.4 : 1), side * (0.55 + 0.75 * p.cardFan) * (1 - 0.3 * t) + 0.16 * (rand() - 0.5)])
  }
  stamp(0, 2 / buffers.n, lean, 1 - spray, 1.6)
  const blades = []
  // The lowest sprays first, so that younger ones lie on top.
  for (const [x, y, turn] of sites.sort((a, b) => a[1] - b[1])) {
    const c = Math.cos(turn), s = Math.sin(turn)
    // Keep the tip of a spreading spray on the card.
    const k = spray * Math.min(1, (sprayWidth - 0.01 - Math.abs(x)) / (spray * (Math.abs(s) + 0.4 * c)), (0.985 - y) / (spray * (c + 0.4 * Math.abs(s))))
    paintSprig((u, v, du, dv, stem) => {
      const line = [x + k * (u * c + v * s), y + k * (v * c - u * s), k * (du * c + dv * s), k * (dv * c - du * s)]
      if (line[1] < 0.004 || line[1] + line[3] < 0.004) return
      if (!stem) blades.push(line)
      stamp(...line, stem && 0.8 * stem)
    }, { ...profile, sprig }, Math.max(1 / twigs, length / k), rand, 0.01)
  }
  if (flowering) paintCardOrgans(p, profile, rand, stamp, blades.filter((_, i) => i % 5 === 0).map(([x, y, dx, dy]) => [x, y, 2.4 * dx, 2.4 * dy]), tile)
}

function paintCardOrgans(p, profile, rand, stamp, leaves, tile) {
  const fraction = p.organ !== 'native' ? p.organDensity : p.season
    ? 0.45 * Math.max(p.season.flowerOpen, p.season.seedFrac)
    : profile.bloom ?? 0.14
  const scale = p.organ === 'native' ? 0.7 : Math.min(1, p.organSize * 0.7)
  // Tile 3 is still an organ source while drawing 1, but never sample a card into itself.
  for (const [x, y, dx, dy] of leaves)
    if (rand() < fraction) stamp(x, y, dx * scale, dy * scale, false, tile === 1 && rand() >= 0.5 ? 3 : 2)
}
