import { coralChannels } from './coral-pattern.js'
import { nature } from './catalog.js'
import { paintCactus } from './cactus-skin.js'
import { morelPits } from './turned.js'
import { leafCarpet } from './clipped.js'
import { alpineParallel, woolRosettes } from './new-zealand-alpine.js'
import { paintProduce } from './produce-texture.js'
const { sin, cos, abs, exp, max, min, PI } = Math

// Colours are in the mesh so stems, margins and flowers can share a single draw.
// Four relief tiles for stem, lamina, petal and fruit. The border protects mip levels.
export function paintNature(p, field, _, buffers) {
  if (nature[p.species].kind === 'cactus') return paintCactus(p, nature[p.species], field, buffers)
  if (nature[p.species].kind === 'produce') return paintProduce(p, field, _, buffers)
  const { noise, cells } = field,
    { n, albedo, orm, height } = buffers
  const { kind, form, collection } = nature[p.species],
    timber = kind === 'debris' || form === 'drift',
    fungus = kind === 'fungus'
  const channels = form === 'brain' ? coralChannels(p.seed, nature[p.species].count) : null
  const pits = form === 'morel' ? morelPits(p.seed) : null
  const wool = form === 'alpineEximia' ? woolRosettes(p.seed % 97) : null
  const carpet =
    kind === 'landscaping' && form !== 'lawn'
      ? leafCarpet(p.seed % 97, form === 'spiral' ? 27 : 12, form === 'spiral' ? 0.2 : 0.52)
      : null
  const barked = form === 'log' || form === 'mossLog'
  const hosted = ['oyster', 'shelf', 'sulphur'].includes(form)
  const gills = { deceiver: 20, chanterelle: 26, oyster: 34 }[form] ?? 58
  const shell = kind === 'shore' && !timber && form !== 'wrackline'
  const coral = kind === 'reef' && form !== 'bubble'
  const parallel =
    alpineParallel.has(form) ||
    ['bamboo', 'marine', 'succulent', 'epiphyte', 'marsh'].includes(kind) ||
    ['banana', 'ti', 'cane', 'tulip', 'cattail', 'espeletia'].includes(form) ||
    // Radial blades run U around the stalk, so parallel ribs become spokes.
    ['lily', 'lotus', 'nouchali', 'whiteLotus', 'hydrocleys', 'victoria', 'cotton', 'redcurrant', 'blackcurrant', 'gooseberry', 'cloudberry', 'harakeke', 'wharariki'].includes(form)
  const broad = kind === 'tropical' || kind === 'plantation' || form === 'waterLettuce'
  const satin = ['aquatic', 'berry', 'marsh', 'herb', 'moss', 'plantation', 'carnivorous'].includes(kind) ||
    ['rose', 'peony', 'dahlia', 'marigold', 'globose'].includes(form)
      ? 0.35
      : 1
  // Waxy skins, fleshy leaves and orchid petals have only a faint fine grain.
  const waxy = ['succulent', 'epiphyte', 'tropical', 'ornamental', 'climber'].includes(kind)
  const lobed = form === 'monstera' || form === 'split'
  const ribs = 6 + (p.seed % 8)
  for (let y = 0, k = 0; y < n; y++)
    for (let x = 0; x < n; x++, k++) {
      const tile = Number(x >= n / 2) + Number(y >= n / 2) * 2
      const u = (((x + 0.5) * 2) / n) % 1,
        v = (((y + 0.5) * 2) / n) % 1
      const q = abs(u - 0.5) * 2,
        grain = noise(u, v, 89, 101) - 0.5
      const warp = noise(u, v, 6, 9) - 0.5,
        cloud = noise(u, v, 12, 19) - 0.5
      let red = 0,
        blue = 0
      let elevation = 0.49 + 0.083 * grain + 0.15 * cloud + 0.23 * warp
      let shade = 0.943 + 0.087 * cloud + 0.072 * grain + 0.096 * warp
      let polish = 0
      if (tile === 0 && barked) {
        // Blocky ridges between deep, wandering furrows.
        const plate = min(1, 1.5 * cells(u + 0.02 * warp + 0.012 * cloud, v + 0.03 * cloud, 21, 7))
        const furrow = exp(-plate * 6)
        const fibre = noise(u + 0.02 * warp, v, 83, 21) - 0.5
        elevation += 0.3 * plate + 0.24 * fibre - 0.5 * furrow
        shade += 0.3 * fibre + 0.12 * plate - 0.46 * furrow + 0.2 * warp
      } else if (tile === 0) {
        const fibre = noise(u + 0.017 * warp, v, 43, 5)
        const crack = max(0, 0.35 - fibre) * (waxy ? 0.6 : 1)
        if (waxy) elevation -= 0.1 * fibre + 0.17 * warp + 0.08 * cloud
        elevation += 0.24 * fibre - (timber ? 1.16 : 0.36) * crack
        shade += (timber ? 0.21 : 0.11) * (fibre - 0.55) - crack * (timber ? 1.18 : 0.3)
        if (timber) {
          const tear = cells(u + 0.014 * cloud + 0.023 * warp, v, 22, 5)
          const split = exp(-13 * tear) * (0.76 + warp + 0.46 * grain)
          const splinter = noise(u + 0.009 * cloud, v, 113, 12) - 0.5
          elevation += 0.42 * splinter - 0.57 * split
          shade += 0.43 * splinter - 0.58 * split + 0.25 * warp
        }
      } else if (tile === 1 && form === 'lettuce') {
        const fleck = noise(u, v, 42, 41) - 0.5
        elevation += 0.13 * fleck
        shade += 0.11 * fleck + 0.16 * warp
      } else if (tile === 1 && carpet) {
        const [light, top] = carpet(u, v)
        shade = light + 0.05 * cloud
        elevation = top + 0.05 * grain
      } else if (tile === 1 && form === 'lawn') {
        const blade = noise(u + 0.03 * warp, v, 26, 107) - 0.5
        elevation += 0.5 * blade
        shade += 0.7 * blade + 0.12 * warp
      } else if (tile === 1 && form === 'mossLog') {
        const tuft = noise(u, v, 73, 67) - 0.5,
          star = min(1, 1.6 * cells(u, v, 47, 45))
        elevation += 0.4 * star + 0.3 * tuft
        shade += 0.42 * tuft + 0.26 * star - 0.16
      } else if (tile === 1 && (form === 'barnacle' || form === 'mussel')) {
        const pit = noise(u, v, 47, 43) - 0.5
        elevation += 0.5 * pit + 0.3 * grain
        shade += 0.4 * pit + 0.3 * warp + 0.2 * grain
      } else if (tile === 1 && hosted) {
        // Bark of the wood that carries the brackets.
        const ridge = min(1, 1.6 * cells(u + 0.05 * warp + 0.02 * cloud, v, 21, 5))
        const crack = exp(-ridge * 6)
        elevation += 0.2 * noise(u, v, 61, 30) + 0.2 * ridge - 0.5 * crack
        shade += 0.34 * (noise(u, v, 57, 23) - 0.5) + 0.12 * ridge - 0.42 * crack
      } else if (tile === 1) {
        const coord = parallel ? u * 18 + 0.13 * sin(7 * v) : v * ribs - q * 0.98 - q * q * 0.42
        const rib = exp(-q * 58) + max(0, cos(2 * PI * coord)) ** 12 * 0.54
        const network = exp(-cells(u, v, 27, 33) * 16)
        if (waxy) elevation -= 0.16 * warp + 0.09 * cloud
        // Each lobe of a divided leaf has this whole tile, so its relief is fainter.
        elevation += (lobed ? 0.12 : waxy ? 0.4 : 0.74) * (0.26 * rib + 0.108 * network)
        shade += p.veins * (0.124 * rib + 0.047 * network - 0.032)
        if (broad) {
          const midrib = exp(-q * (25 + 36 * v))
          const vein = midrib + rib * 0.67 * (1 - q * 0.72) + 0.42 * network
          shade += p.veins * (0.19 * vein + 0.13 * warp - 0.054)
          elevation += (waxy ? 0.09 : 0.18) * vein
        }
      } else if (tile === 2 && fungus && form !== 'mane') {
        // Gills or ridges with deep gaps. Only the chanterelle's ridges fork.
        const fork = form === 'chanterelle' ? 0.7 * warp + 0.3 * sin(7 * v) : 0
        const gill = 0.5 + 0.5 * cos(2 * PI * (u * gills + fork))
        elevation += 0.3 * gill
        shade = 0.95 - (form === 'chanterelle' ? 0.16 : 0.36) * (1 - gill) ** 1.6 + 0.05 * cloud
      } else if (tile === 2 && form === 'acorns') {
        // Overlapping, downy scales of the cup in alternating rows.
        const row = v * 11,
          x = u * 24 + 0.5 * (Math.floor(row) % 2),
          y = row % 1
        const tip = 1 - min(1, (abs((x % 1) - 0.5) * 2) ** 2 + (1 - y) * 0.0)
        const scale = y < 0.45 + 0.5 * tip ? 0.4 + 0.6 * y : 0.05
        elevation = 0.25 + 0.55 * scale + 0.08 * grain
        shade = 0.62 + 0.42 * scale + 0.2 * grain
      } else if (tile === 2) {
        const pleat = sin(u * 95 + 5 * v + warp) * (waxy ? 0.1 : satin)
        if (waxy) {
          elevation -= 0.17 * warp + 0.11 * cloud
          shade += 0.045 - 0.06 * warp
        }
        elevation += pleat * 0.097 + grain * (waxy ? 0.012 : 0.07 * satin)
        shade += 0.045 * pleat - 0.048 * (1 - v) ** 3
      } else if (form === 'whipcord') {
        // Crossed pairs of pointed scale leaves, each over the pair above.
        const row = v * 12,
          y = row % 1,
          x = abs((((u * 2 + 0.5 * (Math.floor(row) % 2)) % 1) - 0.5) * 2)
        const rim = max(0, 1 - abs(y - 0.25 - 0.6 * (1 - x * x)) * 7)
        shade += 0.34 * y - 0.12 - 0.62 * rim * (y > 0.25 + 0.6 * (1 - x * x) ? 1 : -0.35)
        elevation = 0.45 + 0.3 * (1 - y) + 0.12 * grain - 0.25 * rim
      } else if (wool) {
        const [light, top] = wool(u + 0.012 * cloud, v + 0.012 * warp)
        shade = light + 0.16 * grain
        elevation = top + 0.16 * grain
      } else if (form === 'lithops') {
        const channel = cells(u + 0.019 * cloud, v, 28, 9)
        const spot = min(1, 4 * channel) * min(1, max(0, (v - 0.53) * 6))
        shade += 0.11 * cloud - spot * (0.33 - 0.18 * grain)
        elevation -= 0.054 * spot
      } else if (form === 'bubble') {
        elevation = 0.5 + 0.06 * cloud
        shade = 0.96 + 0.07 * cloud
        polish = 0.2
      } else if (coral) {
        // Open pores on sponges, small raised corallites on stony corals.
        const sponge = form === 'tube' || form === 'barrelSponge'
        const dot = max(0, noise(u, v, form === 'barrelSponge' ? 109 : 93, form === 'barrelSponge' ? 37 : 89) - 0.56)
        elevation += 0.12 * cloud + (sponge ? -1.5 : 0.9) * dot
        shade += 0.063 * cloud + (sponge ? -1.1 : 0.3) * dot
        if (channels) {
          const k = channels((u - 0.024) / 0.952, (v - 0.024) / 0.952)
          elevation += 0.54 * (k - 0.45)
          shade *= 0.59 + 0.7 * k
        }
      } else if (shell && form !== 'cockle') {
        // Smooth, glossy shell with faint growth lines.
        const gain = form === 'snail' ? 0.35 : form === 'mussel' ? 0.4 : form === 'barnacle' ? 0.9 : 0.8
        const lines = sin(140 * v + 3 * warp) * (0.6 + cloud)
        elevation = 0.5 + gain * (0.05 * lines + 0.08 * grain) + 0.05 * cloud
        shade = 0.95 + gain * (0.04 * lines + 0.07 * grain) + 0.08 * cloud
      } else if (shell) {
        const lines = sin(201 * v + 2 * warp + 0.61 * sin(u * 19))
        elevation += 0.082 * lines
        shade += 0.06 * lines + 0.063 * sin(47 * v + warp)
      } else if (kind === 'lichen') {
        const ridges = exp(-cells(u, v, 11, 15) * 9)
        elevation += 0.24 * ridges
        shade += 0.22 * ridges - 0.094
      } else if (pits) {
        const rim = pits((u - 0.024) / 0.952, (v - 0.024) / 0.952)
        elevation -= 0.42 * rim
        shade -= 0.4 * rim
      } else if (form === 'shelf') {
        // Crisp concentric zones. V runs from the wood to the pale margin.
        const x = v * 9.4 + 0.55 * warp + 0.16 * cloud,
          step = Math.floor(x),
          tone = abs(sin(step * 12.9898 + 4.1) * 43.7) % 1
        const velvet = noise(u, v, 70, 60) - 0.5
        const zone = v > 0.93 ? 1 : 0.42 + 0.56 * tone - 0.16 * exp(-min(x - step, step + 1 - x) * 16)
        elevation += 0.12 * velvet + 0.1 * tone
        shade = zone + 0.1 * velvet
        red = v > 0.93 ? 0 : 0.1 * (tone - 0.4)
        blue = v > 0.93 ? 0 : -0.16 * (tone - 0.55)
      } else if (form === 'puff') {
        // Conical warts with smaller grains between them, wearing off below.
        const wart = min(1, 1.7 * cells(u, v, 64, 46)) ** 1.5 * min(1, max(0, v * 3 - 0.5))
        const grit = min(1, 2 * cells(u, v, 130, 90))
        elevation += 0.62 * wart + 0.12 * grit
        shade += 0.2 * wart + 0.06 * grit - 0.12
      } else if (fungus) {
        const smooth = ['sulphur', 'oyster', 'elfcup', 'deceiver', 'violet'].includes(form) ? 0.4 : 1
        elevation = 0.49 + smooth * (elevation - 0.49 - 0.12 * max(0, cloud))
        shade -= 0.13 * smooth * max(0, cloud)
      } else if (form === 'acorns') {
        const stripe = noise(u + 0.014 * warp, v, 47, 3) - 0.5
        elevation = 0.5 + 0.05 * stripe
        shade = 0.95 + 0.2 * stripe + 0.06 * warp
        polish = 0.42
      } else if (form === 'husks' || form === 'cones') {
        const fibre = noise(u, v, 61, 9) - 0.5
        elevation = 0.5 + 0.2 * fibre + 0.1 * grain
        shade = 0.95 + 0.16 * fibre + 0.08 * warp
        polish = form === 'husks' ? 0.14 : 0.1
      } else if (timber) {
        const ring = sin(112 * v + 1.6 * warp + sin(u * PI * 6))
        elevation += ring * 0.17
        shade += ring * 0.093
      } else if (waxy) {
        elevation = 0.5 + 0.06 * grain + 0.04 * cloud
        shade = 0.97 + 0.05 * grain + 0.05 * cloud
      } else {
        elevation += 0.22 * grain
        shade += 0.11 * grain
      }
      if (tile === 2 && collection === 'epiphytes') {
        const freckles = max(0, noise(u, v, 34, 31) - 0.61) * (1 - v) ** 2
        shade -= freckles * 0.4
      }
      height[k] = min(1, max(0, 0.5 + (elevation - 0.5) * (p.veins / 0.74)))
      albedo[k * 4] = (shade + red) * 255
      albedo[k * 4 + 1] = (shade + 0.015 * cloud) * 255
      albedo[k * 4 + 2] = (shade - 0.02 * warp + blue) * 255
      albedo[k * 4 + 3] = 255
      orm[k * 4] = 205 + height[k] * 55
      const gloss = (kind === 'tropical' || form === 'pothos' || form === 'napuka') && tile === 1 ? 0.24 : 0
      orm[k * 4 + 1] = 255 * max(0.16, p.roughness - polish - gloss + 0.082 * grain + 0.11 * cloud)
      orm[k * 4 + 3] = 255 * height[k]
    }
}
