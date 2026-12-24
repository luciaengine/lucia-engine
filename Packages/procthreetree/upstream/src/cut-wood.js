import { Color } from 'three'
import { random } from './random.js'
import { noiseSource } from './noise.js'
import { eucalypts } from './plants/australian-trees.js'
import { isCard, isPatchMesh, plantKind } from './plants/catalog.js'

const { PI, abs, atan2, cos, exp, floor, hypot, max, min, round, sin, sqrt } = Math
const sat = (x) => max(0, min(1, x))
const mix = (a, b, k) => a + (b - a) * k
const ease = (a, b, x) => {
  const t = sat((x - a) / (b - a))
  return t * t * (3 - 2 * t)
}

// Fresh end grain by kind of timber: colour of the heartwood and the younger
// sapwood round it, the share of the radius that has turned to heartwood, how
// clearly the late wood closes each year, and the light rays between them.
const timbers = {
  oak: { heart: '#b48b5e', sap: '#dfcba6', share: 0.76, late: 0.5, pores: 0.85, rays: 0.8 },
  ash: { heart: '#cfae7f', sap: '#e8d7b2', share: 0.4, late: 0.55, pores: 0.8, rays: 0.2 },
  pale: { heart: '#d8bb8f', sap: '#ebdcbc', share: 0.42, late: 0.42, pores: 0, rays: 0.34 },
  pine: { heart: '#d2a06a', sap: '#ecd7a8', share: 0.52, late: 1, pores: 0, rays: 0.12, resin: true },
  spruce: { heart: '#e2c594', sap: '#eedcb4', share: 0.45, late: 0.86, pores: 0, rays: 0.12, resin: true },
  larch: { heart: '#c08253', sap: '#e9d3a5', share: 0.76, late: 1, pores: 0, rays: 0.12, resin: true },
  cedar: { heart: '#ab6643', sap: '#ecd9b1', share: 0.82, late: 0.72, pores: 0, rays: 0.12 },
  yew: { heart: '#bd7440', sap: '#efe1bb', share: 0.84, late: 0.7, pores: 0, rays: 0.1 },
  walnut: { heart: '#6f4f3a', sap: '#d8c4a0', share: 0.78, late: 0.45, pores: 0.4, rays: 0.12 },
  fruit: { heart: '#b27650', sap: '#e7cfaa', share: 0.72, late: 0.42, pores: 0, rays: 0.32 },
  locust: { heart: '#ab8d45', sap: '#e6dbab', share: 0.86, late: 0.55, pores: 0.8, rays: 0.2 },
  gum: { heart: '#a45a3f', sap: '#dfc7a5', share: 0.84, late: 0.34, pores: 0.25, rays: 0.16 },
  tropical: { heart: '#a5724b', sap: '#dfcba4', share: 0.8, late: 0.3, pores: 0.35, rays: 0.16 },
  ebony: { heart: '#46342c', sap: '#dcc89c', share: 0.62, late: 0.3, pores: 0.1, rays: 0.1 },
  thorn: { heart: '#8e5a39', sap: '#e4d09a', share: 0.74, late: 0.32, pores: 0.4, rays: 0.2 },
  olive: { heart: '#a9844f', sap: '#e6d6a9', share: 0.7, late: 0.6, pores: 0, rays: 0.1 },
  soft: { heart: '#cdb891', sap: '#e0d2b4', share: 0.4, late: 0.3, pores: 0.45, rays: 0.45 },
  plain: { heart: '#bf9869', sap: '#e3cfa9', share: 0.62, late: 0.45, pores: 0.2, rays: 0.25 },
  // Palms, tree ferns and dragon trees add no yearly rings. Their trunk is a
  // soft ground tissue packed with dark strands, closest under the rind.
  palm: { heart: '#ccae80', sap: '#a77c4d', share: 0.7, late: 0, pores: 0, rays: 0, strands: true },
}
const kinds = [
  ['palm', /Palm|Tree Fern|Coconut|Cabbage Tree|Joshua Tree|Dragon|Dracaena|Quiver|Traveller|Cycad|Attalea|Bactris|Ceroxylon|Chrysalidocarpus|Geonoma|Iriartea|Licuri|Oenocarpus|Ravenea|Nīkau|Mamaku|Whekī|Kātote/],
  ['ebony', /Ebony|African Blackwood|Leadwood|Black Sapote|Guarri|Bluebush|Date Plum|Persimmon|Ironwood|Tamboti|Schinopsis/],
  ['oak', /\bOak\b|Sweet Chestnut|American Chestnut|Roble|Raulí|Lenga|Coihue|Coigüe|Banksia|Rewarewa/],
  ['yew', /\bYew\b/],
  ['cedar', /Redwood|Sequoia|Redcedar|White Cedar|Yellow Cedar|Juniper|Cypress|Pencil Cedar|Japanese Cedar|Atlas Cedar|Deodar|Cedar of Lebanon|Chilean Cedar|Willowmore|Tōtara|Kawaka\b|Pāhautea|Mataī|Rimu|Miro\b|Spanish Cedar|Andean Cedar|American Cedar|Sheoak/],
  ['larch', /Larch|Tamarack|Douglas Fir/],
  ['spruce', /Spruce|\bFir\b|Hemlock|Podocarp|Yellowwood|Kahikatea|Tānekaha|Toatoa|Silver Pine|Pink Pine|Bog Pine|Umbrella Pine|Norfolk Island Pine|Bunya Pine|Wollemi Pine|Paraná Pine|Kauri|Ginkgo|Monkey Puzzle/],
  ['pine', /\bPines?\b|Pinyon/],
  ['walnut', /Walnut|Butternut|Imbuia|Wingnut|Sassafras|Kiaat/],
  ['locust', /Locust|Mulberry|Laburnum|Golden Chain|Pagoda Tree|Coffeetree|Sumac|Pistache|Kōwhai|Catalpa|Pepper Tree|Smoke/],
  ['ash', /(?<!American Mountain )\bAsh\b|\bElm\b|Hackberry|Sugarberry|Zelkova|Hickory|Pecan|Nettle Tree|Empress|Toon|Golden Rain|Ribbonwood|Houhere/],
  ['fruit', /Cherry(?! Birch)|Apple|Pear|Plum|Apricot|Almond Tree|Peach(?!leaf)|Hawthorn|American Mountain Ash|Rowan|Quince|Service|Whitebeam|White Beam|Shipova|Medlar|Alder|Strawberry Tree|Pōhutukawa|Rātā|Polylepis|Mangrove/],
  ['olive', /Olive|Maire|Privet|Boxwood|Dogwood|Holly|Hornbeam|Argan/],
  ['thorn', /Acacia|Vachellia|[Tt]horn\b|Fever Tree|Silk Tree|Wattle|Mulga|Mesquite|Palo|Ghaf|Babul|Mopane|Blackwood|Lebbek|Rosewood|Tamarind|Albizia|Bushwillow|Ber\b|Msasa|Jujube|Raisin/],
  ['soft', /Baobab|Boab|Ceiba|Kapok|Floss|Balsa\b|Bottle Tree|Illawarra Flame|Guiana Chestnut|Marula|Fig\b|Banyan|Breadfruit|Jackfruit|Cecropia|Coral Tree|Erythrina|Immortelle|Ombu|Pseudobombax|Cavanillesia|Corkwood|Commiphora|Elephant Tree|Moringa|Gumbo|Sausage|Papaya|^Trumpet Tree|Cussonia|Star-chestnut|Kirkia|Whau|Patē|Puka\b/],
  ['pale', /Horse Chestnut|Cape Chestnut|Tawa\b|Taraire|Birch|Maple|Beech|Lime|Linden|Basswood|Aspen|Poplar|Cottonwood|Willow|Boxelder|Buckeye|Magnolia|Tulip|Sweetgum|Tupelo|Plane|Sycamore|Lombardy|Snowbell|Stewartia|Katsura|Dove|Tallow|Māhoe|Whitewood/],
  ['gum', /Eucalyptus|Gum\b|Paperbark|Tea Tree|Bloodwood|Ironbark|Jarrah|Karri|Tingle|Kānuka|Myrtle|Mahogany|Brazilwood|Angelim|Padauk|Quinine|Cinchona|Tualang|urundeuva|Sneezewood|Parapiptadenia|Milkwood|Crabwood|Bridelia|Red Ivory/],
  ['tropical', /Pūriri|Trumpet Tree|Balsam of Peru|Mango|Teak|Sal\b|Neem|Mahua|Ipê|Handroanthus|Durian|Rambutan|Lychee|Longan|Cashew|Avocado|Citrus|Lemon|Orange|Guava|Rubber|Brazil Nut|Tonka|Dipteryx|Hymenaea|Bean|Nut\b|Lapacho|Jacaranda|Poinciana/],
]
const known = new Map()
export function timberFor(species) {
  if (!known.has(species))
    known.set(species, eucalypts[species] ? 'gum' : (kinds.find(([, names]) => names.test(species))?.[0] ?? 'plain'))
  return known.get(species)
}
export const cutColour = (species) => timbers[timberFor(species)].heart

// Height of the saw cut through the trunk. Drawn branches and fallen trees keep
// their own trunk.
export const cutLevel = (p) =>
  p.cutHeight && !p.branchSketch && p.habit !== 'uprooted' ? min(p.cutHeight, p.height) : 0
// Conditions that leave blunt, open wood where a limb was lopped or broke off.
export const lopped = new Set(['pollarded', 'dead', 'charred', 'lightning', 'storm'])
// Which cut or broken ends a recipe can leave: none, on its limbs only, or on
// the trunk as well. The texture and the mesh are made apart from each other,
// so both ask the recipe.
export function cutEnds(p) {
  if (p.asset || p.planes || isCard(p.species) || isPatchMesh(p)) return ''
  if (cutLevel(p) || (p.habit === 'pollarded' && !plantKind[p.species])) return 'trunk'
  return p.deadStubs?.amount > 0.001 || p.tipRadius > 0.1 || lopped.has(p.habit) ? 'limbs' : ''
}

// The trunk fills most of the atlas when it is cut. Branch ends share the
// rest, or a quarter each when the tree only has those. In winter snow lies on
// the trunk and on every other branch end.
export function cutTiles(trunk) {
  if (!trunk) return [0, 1, 2, 3].map((i) => ({ x: (i % 2) / 2, y: (i >> 1) / 2, size: 0.5, level: i % 2 > 0 }))
  const limbs = [
    [3, 0], [3, 1], [3, 2], [3, 3], [2, 3], [1, 3], [0, 3],
  ].map(([x, y], i) => ({ x: x / 4, y: y / 4, size: 0.25, level: i % 2 > 0 }))
  return [{ x: 0, y: 0, size: 0.75, trunk: true, level: true }, ...limbs]
}
// The outline of a cut touches this circle. The rest of the tile is bark, so
// smaller mipmaps never bring a neighbour's timber to the edge.
export const cutReach = 0.47
// Texture coordinates on successive end faces, by angle and share of the radius.
// No two neighbours show the same slice the same way up. `level` tells whether
// snow can lie on the face.
export function cutChart(p, ends) {
  const [trunk, ...limbs] = ends === 'trunk' ? cutTiles(true) : [null, ...cutTiles(false)]
  const rand = random(p.seed + 5501)
  let next = floor(rand() * limbs.length)
  return (whole, level = false) => {
    const pick = p.habit === 'snow' ? limbs.filter((tile) => tile.level === level) : limbs
    const { x, y, size } = whole ? trunk : pick[next++ % pick.length]
    const turn = rand() * 2 * PI
    return (angle, share = 1) => {
      const reach = share * cutReach * size
      return [x + size / 2 + reach * cos(angle + turn), y + size / 2 + reach * sin(angle + turn)]
    }
  }
}

const rgb = (hex) => new Color(hex).convertLinearToSRGB().multiplyScalar(255).toArray()

// Years of growth from the pith outwards. Early years are wide; droughts and
// crowding leave runs of narrow ones. The bands are averaged over one texel so
// that tight rings fade into a tone and never flicker.
function yearRings(rand, years, radius) {
  const widths = []
  let slow = rand(),
    total = 0
  for (let i = 0; i < years; i++) {
    slow = mix(slow, rand(), 0.38)
    let width = (1.3 - (0.68 * i) / years) * (0.42 + 1.05 * slow) * (0.72 + 0.56 * rand())
    if (rand() < 0.08) width *= 0.42
    widths.push(width)
    total += width
  }
  const n = 8192
  const late = new Float32Array(n),
    pore = new Float32Array(n),
    year = new Uint8Array(n)
  let start = 0
  for (let i = 0; i < years; i++) {
    const width = widths[i] / total
    const strength = 0.62 + 0.5 * rand()
    const share = 0.4 + 0.25 * rand()
    const from = round(start * n),
      to = i === years - 1 ? n : round((start + width) * n)
    for (let k = from; k < to; k++) {
      const f = (k - from) / max(1, to - from)
      late[k] = strength * sat((f - share) / (1 - share)) ** 1.7
      pore[k] = f < 0.26 ? strength * sin((PI * f) / 0.26) : 0
      year[k] = i
    }
    start += width
  }
  const span = max(1, round((0.62 * n) / radius))
  const blur = (source) => {
    const out = new Float32Array(n)
    let sum = 0,
      count = 0
    for (let k = -span; k < n; k++) {
      if (k + span < n) {
        sum += source[k + span]
        count++
      }
      if (k - span - 1 >= 0) {
        sum -= source[k - span - 1]
        count--
      }
      if (k >= 0) out[k] = sum / count
    }
    return out
  }
  return { n, late: blur(late), pore: blur(pore), year }
}

// Drying splits run along the rays: short ones open from the bark inwards,
// the main ones from the pith. Each is stamped once, not tested per texel.
function splits(rand, noise, size, radius, pith, age, trunk) {
  const gap = new Float32Array(size * size)
  const centre = size / 2
  const main = 1 + (rand() < 0.5) + round(age * 1.6),
    small = round((trunk ? 8 : 3) + (trunk ? 30 : 11) * age * (0.6 + 0.4 * rand()))
  const turn = rand() * 2 * PI
  for (let i = 0; i < main + small; i++) {
    const inner = i < main
    const angle = turn + (inner ? (i * 2 * PI) / main + 0.9 * (rand() - 0.5) : rand() * 2 * PI)
    const from = inner ? 0 : 1 - (0.05 + (0.1 + 0.5 * age) * rand() ** 1.8)
    const to = inner ? 0.22 + (0.28 + 0.42 * age) * rand() : 0.985
    const width = radius * (inner ? 0.0035 + 0.0065 * age : 0.0022 + 0.0048 * age) * (0.5 + rand())
    const lane = (i + 0.5) / 64,
      bend = 0.1 * (rand() - 0.5)
    const steps = round((to - from) * radius * 1.7)
    for (let k = 0; k <= steps; k++) {
      const t = k / steps,
        r = mix(from, to, t)
      // A split follows one ray, then steps across to the next.
      const drift = 0.034 * (noise(r, lane, 9, 64) - 0.5) + 0.012 * (noise(r, lane, 41, 64) - 0.5)
      const a = angle + bend * t + drift / max(0.12, r)
      const x = centre + radius * (pith[0] * (1 - r) + r * cos(a)),
        y = centre + radius * (pith[1] * (1 - r) + r * sin(a))
      const open = inner ? sin(PI * (0.14 + 0.86 * t)) ** 0.7 : t ** 0.6
      const half = width * open * (0.55 + 0.9 * noise(r, lane + 0.37, 23, 64))
      const reach = Math.ceil(half + 1)
      const across = sin(a),
        along = cos(a)
      for (let v = max(0, floor(y - reach)); v <= min(size - 1, y + reach); v++)
        for (let u = max(0, floor(x - reach)); u <= min(size - 1, x + reach); u++) {
          const dx = u + 0.5 - x,
            dy = v + 0.5 - y
          if (abs(dx * along + dy * across) > 1) continue
          const depth = sat(half - abs(dx * across - dy * along) + 0.5) * min(1, 0.4 + 0.75 * half)
          const id = v * size + u
          if (depth > gap[id]) gap[id] = depth
        }
    }
  }
  return gap
}

// Cut ends of the strands in a palm: dark dots, scattered at random and packed
// ever closer towards the rind.
function strandEnds(rand, size, radius) {
  const dots = new Float32Array(size * size)
  for (let i = 0; i < 2300; i++) {
    const r = 0.96 * rand() ** 0.36,
      a = rand() * 2 * PI
    const x = size / 2 + radius * r * cos(a),
      y = size / 2 + radius * r * sin(a)
    const dot = max(0.55, radius * (0.0052 + 0.005 * rand()) * (1.2 - 0.4 * r))
    const shade = 0.55 + 0.45 * rand()
    const reach = Math.ceil(dot + 1)
    for (let v = max(0, floor(y - reach)); v <= min(size - 1, y + reach); v++)
      for (let u = max(0, floor(x - reach)); u <= min(size - 1, x + reach); u++) {
        const id = v * size + u
        dots[id] = max(dots[id], shade * sat(dot - hypot(u + 0.5 - x, v + 0.5 - y) + 0.5))
      }
  }
  return dots
}

function paintTile(p, tile, index, buffers, look) {
  const { albedo, orm, height, n } = buffers
  const { timber, heart, sap, bark, innerBark, age, char, moss } = look
  const snow = look.snow && tile.level
  const size = round(tile.size * n),
    left = round(tile.x * n),
    top = round(tile.y * n)
  const rand = random(p.seed + 6173 + 331 * index)
  const { noise } = noiseSource(p.seed + 419 + 97 * index)
  const centre = size / 2,
    radius = size * cutReach
  const pith = (() => {
    const a = rand() * 2 * PI,
      d = (tile.trunk ? 0.1 : 0.15) * (0.3 + 0.7 * rand())
    return [d * cos(a), d * sin(a)]
  })()
  const inside = 1 - pith[0] ** 2 - pith[1] ** 2
  const strands = !!timber.strands
  const years = tile.trunk ? 46 + round(16 * rand()) : 11 + round(9 * rand())
  const rings = yearRings(rand, years, radius)
  const dots = strands && strandEnds(rand, size, radius)
  const gap = strands ? null : splits(rand, noise, size, radius, pith, max(age, 0.9 * char), tile.trunk)
  const share = timber.share * (tile.trunk ? 1 : 0.86) * (0.94 + 0.12 * rand())
  const rind = strands ? 0.045 : tile.trunk ? 0.052 : 0.082
  // Fewer, softer strokes fit across a branch than across a whole trunk.
  const [kerfs, bite] = tile.trunk ? [167, 1] : [59, 0.62]
  const saw = rand() * PI,
    sawX = cos(saw),
    sawY = sin(saw),
    arc = 0.12 + 0.2 * rand()
  const grey = [156, 150, 141]
  const edge = tile.trunk ? 0.0035 : 0.007
  // Noise that follows the outline only is read from a table.
  const angles = 2048
  const outline = (fn) => Float32Array.from({ length: angles }, (_, i) => fn((i + 0.5) / angles) - 0.5)
  const bands = outline((a) => 0.5 + 0.55 * (noise(a, 0.13, 11, 7) - 0.5) + 0.5 * (noise(a, 0.61, 53, 7) - 0.5))
  const fronts = outline((a) => noise(a, 0.3, 9, 5))
  const crust = bark.map((c) => 0.72 * c)
  for (let v = 0; v < size; v++)
    for (let u = 0; u < size; u++) {
      const x = (u + 0.5 - centre) / radius,
        y = (v + 0.5 - centre) / radius
      const r = sqrt(x * x + y * y)
      const id = (top + v) * n + left + u,
        i = id * 4
      if (r > 1.1) {
        // No face reaches the corners. They only keep small mipmaps clean.
        const tone = 0.8 + 0.4 * noise(u / size, v / size, 71, 71)
        albedo[i] = char ? 14 : crust[0] * tone
        albedo[i + 1] = char ? 13 : crust[1] * tone
        albedo[i + 2] = char ? 12 : crust[2] * tone
        albedo[i + 3] = 255
        orm[i] = 200
        orm[i + 1] = 240
        orm[i + 2] = 0
        orm[i + 3] = 90
        height[id] = 0.35
        continue
      }
      const around = atan2(y, x) / (2 * PI) + 0.5
      const fine = noise(u / size, v / size, 233, 233) - 0.5
      const coarse = noise(u / size, v / size, 71, 71) - 0.5
      const blotch = noise(u / size, v / size, 5, 5) - 0.5
      const band = rind * (1 + bands[floor(around * angles) % angles])
      const rim = 1 - band
      const skin = sat((r - rim) / edge + 0.5)
      let red, green, blue, lift, rough, shade
      if (skin < 1) {
        // Rings centre on the pith but take on the outline of the stem.
        const dx = x / rim - pith[0],
          dy = y / rim - pith[1]
        const lean = dx * pith[0] + dy * pith[1]
        const away = (lean + sqrt(lean * lean + inside * (dx * dx + dy * dy))) / inside
        const turn = atan2(dy, dx) / (2 * PI) + 0.5
        const wave =
          0.022 * (noise(turn, away * 0.5, 7, 5) - 0.5) + 0.011 * (noise(turn, away, 23, 9) - 0.5)
        const q = sat(away + wave * min(1, away * 4))
        const k = min(rings.n - 1, floor(q * rings.n))
        const year = rings.year[k]
        const streak = noise(turn, (year + 0.5) / 64, 19, 64)
        const old = strands
          ? 1 - q ** 1.6
          : 1 - ease(share - 0.035, share + 0.025, q + 0.09 * fronts[floor(turn * angles) % angles])
        // A darker line often marks the place where sapwood turns to heartwood.
        const front = strands || abs(q - share) > 0.08 ? 0 : exp(-(((q - share) / 0.028) ** 2)) * 0.5 * old
        const tone = 1 + 0.09 * blotch + 0.07 * coarse + 0.075 * fine
        red = mix(sap[0], heart[0], old) * tone
        green = mix(sap[1], heart[1], old) * tone
        blue = mix(sap[2], heart[2], old) * tone
        let dark = 0
        lift = 0.5
        shade = 1
        if (strands) {
          dark = 0.8 * dots[v * size + u] + 0.16 * ease(0.72, 1, q)
          lift += 0.2 * dark
        } else {
          const late = rings.late[k] * timber.late * (0.55 + 0.9 * streak)
          const pores = rings.pore[k] * timber.pores * (0.35 + 1.3 * sat(fine + 0.5) ** 1.6)
          const rays = timber.rays * (noise(turn + 0.004 * sin(9 * q), 0.2 + 0.5 * q, 251, 4) - 0.46) * min(1, q * 3)
          dark = 0.5 * late + 0.36 * pores + front * 0.3 - 0.17 * rays
          lift += (0.06 + 0.16 * age) * late - 0.13 * pores + 0.03 * rays
          // The pith is a small soft core, usually darker and a little sunken.
          const core = q > 0.1 ? 0 : exp(-((q / (tile.trunk ? 0.011 : 0.03)) ** 2))
          dark += 0.5 * core
          lift -= 0.3 * core
        }
        red *= 1 - 0.62 * dark
        green *= 1 - 0.8 * dark
        blue *= 1 - 0.95 * dark
        // Teeth of the saw leave shallow, slightly curved ridges across the face.
        const along = x * sawX + y * sawY,
          across = y * sawX - x * sawY
        const pass = along + arc * across * across
        const teeth = noise(0.5 + pass * 0.31, 0.5 + across * 0.05, kerfs, 5) - 0.5
        const stroke = noise(0.5 + pass * 0.31, 0.5 + across * 0.03, round(0.22 * kerfs), 3) - 0.5
        const fresh = bite * (1 - 0.75 * age)
        lift += (0.12 * teeth + 0.09 * stroke) * fresh + 0.05 * fine
        const mark = 1 + (0.09 * teeth + 0.05 * stroke) * fresh
        red *= mark
        green *= mark
        blue *= mark
        rough = 0.86 - 0.1 * dark + 0.05 * fine
        // Weather bleaches the face to silver, mould darkens it in patches and
        // the outer sapwood first.
        if (age > 0) {
          const cloud = noise(u / size + 0.04 * coarse, v / size + 0.04 * fine, 13, 13) - 0.5
          const light = (0.3 * red + 0.59 * green + 0.11 * blue) / 196
          const mould = age * ease(0.34, 0.8, 0.52 * q * q + 0.42 * (streak - 0.5) + 0.75 * cloud + 0.5 * blotch + 0.2)
          const bleach = sat(age ** 0.75 * (0.86 + 0.4 * blotch + 0.35 * cloud)) * 0.86
          // Hair-fine checks open all over a face that has stood in the sun.
          const hair = age * ease(0.7, 0.9, noise(turn, 0.3 + 1.3 * q, 253, 9)) * min(1, q * 4) * 0.42
          red = mix(red, grey[0] * light, bleach) * (1 - 0.5 * mould) * (1 - hair)
          green = mix(green, grey[1] * light, bleach) * (1 - 0.48 * mould) * (1 - hair)
          blue = mix(blue, grey[2] * light, bleach) * (1 - 0.44 * mould) * (1 - hair)
          lift -= 0.24 * hair
          rough = mix(rough, 0.95, age)
        }
        const split = gap ? gap[v * size + u] : 0
        if (split) {
          const deep = 1 - 0.8 * split
          red *= deep
          green *= deep * (1 - 0.08 * split)
          blue *= deep * (1 - 0.14 * split)
          shade *= 1 - 0.6 * split
          lift -= 0.42 * split
        }
        // Bark shields the last few millimetres, so the edge is a shade darker.
        const close = ease(0.94, 1, r / rim)
        red *= 1 - 0.13 * close
        green *= 1 - 0.17 * close
        blue *= 1 - 0.21 * close
      }
      if (skin > 0) {
        const q = sat((r - rim) / band)
        const crumb = noise(around, r, 197, 89) - 0.5,
          layer = noise(around, r * 1.7, 29, 151) - 0.5,
          chunk = noise(around, 0.4 + 0.3 * r, 67, 9)
        const inner = strands ? 0 : 1 - ease(0.16, 0.42, q + 0.35 * (chunk - 0.5))
        const crack = ease(0.62, 0.9, chunk + 0.5 * crumb) * ease(0.25, 0.7, q)
        const tone = (0.72 + 0.5 * crumb + 0.32 * layer + 0.16 * coarse) * (1 - 0.5 * crack)
        const cork = [0, 1, 2].map((c) => mix(bark[c], innerBark[c], inner) * tone)
        // A dark line where the living layer dried and pulled off the wood.
        const seam = exp(-(((r - rim) / (edge * 1.5)) ** 2)) * (0.35 + 0.4 * age)
        const dull = 1 - seam
        red = mix(red ?? cork[0], cork[0], skin) * dull
        green = mix(green ?? cork[1], cork[1], skin) * dull
        blue = mix(blue ?? cork[2], cork[2], skin) * dull
        lift = mix(lift ?? 0.5, 0.4 + 0.34 * crumb + 0.18 * layer - 0.36 * crack - 0.2 * ease(0.8, 1.05, r), skin) - 0.25 * seam
        rough = mix(rough ?? 0.95, 0.95, skin)
        shade = mix(shade ?? 1, 0.8 - 0.3 * crack, skin) * (1 - 0.4 * seam)
      }
      if (char) {
        // Charcoal keeps the rings as faint relief, under thin patches of ash.
        const light = (0.3 * red + 0.59 * green + 0.11 * blue) / 190
        const burnt = sat(char * (1.02 + 0.5 * blotch + 0.35 * coarse))
        const coal = 4 + 24 * light * light * (1 + 0.8 * fine) + 17 * ease(0.1, 0.4, blotch + 0.45 * coarse)
        red = mix(0.55 * red, 1.12 * coal, burnt)
        green = mix(0.42 * green, coal, burnt)
        blue = mix(0.32 * blue, 0.93 * coal, burnt)
        rough = mix(rough, 0.82, burnt)
      }
      if (moss) {
        // Moss creeps in over the bark and sits in cushions on the wood.
        const hold = 0.5 * ease(0.4, 1, r) + 0.95 * (noise(u / size + 0.05 * coarse, v / size + 0.05 * fine, 11, 11) - 0.5)
        const cushion = ease(0.24, 0.44, hold + 0.4 * coarse + 0.3 * fine)
        const tone = 0.86 + 0.75 * fine + 0.5 * coarse + 0.3 * blotch
        red = mix(red, 80 * tone, cushion)
        green = mix(green, 110 * tone, cushion)
        blue = mix(blue, 40 * tone, cushion)
        lift = mix(lift, 0.62 + 0.42 * fine + 0.25 * coarse, cushion)
        rough = mix(rough, 0.96, cushion)
        shade = mix(shade, 0.92 + 0.3 * fine, cushion)
      }
      if (snow) {
        // One smooth pad that has melted back from the edge here and there.
        const hem = 0.92 + 0.15 * (noise(around, 0.77, 9, 7) - 0.5) + 0.05 * (noise(around, 0.31, 31, 7) - 0.5)
        const pad = 1 - ease(hem - 0.022, hem + 0.012, r + 0.012 * fine)
        const white = 238 + 12 * blotch + 9 * coarse + 7 * fine
        red = mix(red, 0.965 * white, pad)
        green = mix(green, 0.985 * white, pad)
        blue = mix(blue, 1.012 * white, pad)
        lift = mix(lift, 0.5 + 0.22 * (1 - ease(hem - 0.16, hem, r)) + 0.12 * blotch + 0.08 * coarse + 0.05 * fine, pad)
        rough = mix(rough, 0.93, pad)
        shade = mix(shade, 1, pad)
      }
      albedo[i] = red
      albedo[i + 1] = green
      albedo[i + 2] = blue
      albedo[i + 3] = 255
      orm[i] = 255 * sat(shade)
      orm[i + 1] = 255 * sat(rough)
      orm[i + 2] = 0
      orm[i + 3] = 255 * sat(lift)
      height[id] = lift
    }
}

// Bark repeats over a trunk, but each end shows its atlas once and from close
// by. Give it more texels than the bark, down to small maps for whole forests.
export function cutSize(p, ends) {
  const n = p.barkResolution || p.resolution
  return min(2048, max(n, ends === 'trunk' ? min(1024, 4 * n) : min(512, 2 * n)))
}

export function paintCutWood(p, trunk, buffers) {
  const timber = timbers[timberFor(p.species)]
  const heart = rgb(p.cutColour ?? timber.heart)
  const own = rgb(timber.heart),
    sap = rgb(timber.sap)
  // A chosen colour moves the sapwood with it and keeps the natural contrast.
  for (let c = 0; c < 3; c++) sap[c] = min(250, sap[c] * mix(1, heart[c] / max(1, own[c]), 0.55))
  const outer = rgb(p.bark),
    young = rgb(p.youngBark ?? p.bark)
  const age = sat((p.cutWeathering ?? 0) + (p.habit === 'dead' || p.habit === 'moss' ? 0.35 : 0))
  const look = {
    timber, heart, sap, age, char: p.habit === 'charred' ? 0.9 : 0, moss: p.habit === 'moss', snow: p.habit === 'snow',
  }
  cutTiles(trunk).forEach((tile, index) => {
    const bark = outer.map((c, k) => (tile.trunk ? c : mix(c, young[k], 0.25)) * 0.82)
    const innerBark = [150, 98, 62].map((c, k) => mix(c, bark[k], 0.35))
    paintTile(p, tile, index, buffers, { ...look, bark, innerBark })
  })
}
