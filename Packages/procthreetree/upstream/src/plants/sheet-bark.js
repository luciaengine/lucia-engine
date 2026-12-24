// Bark that sheds in thin layers. Torn edges are saw-toothed steps rather than
// contour bands, so each layer has a lit lip above the skin it has exposed.
// `under` multiplies the bark tint where a layer has come away, `lip` colours
// the dry curled margin. Both leave the editor's bark colour in charge.
import { giantSkins } from './countries/new-zealand/giants-models.js'
const { abs, floor, max, min, round, sqrt } = Math
const clamp = (x) => max(0, min(1, x))
const smooth = (x) => {
  x = clamp(x)
  return x * x * (3 - 2 * x)
}
const skin = (style, across, along, shed, under, lip, contrast = 1) => ({
  style, across, along, shed, under, lip, contrast,
})
const paper = skin('sheet', 5, 4, 0.42, [1.08, 0.9, 0.76], [1.16, 1.1, 1])
const corkwood = [0.68, 0.84, 0.58]
const skins = {
  'Yellow Birch': skin('curl', 4, 17, 0.42, [0.76, 0.64, 0.48], [1.24, 1.21, 1.13], 1.15),
  'Dahurian Birch': skin('curl', 4, 11, 0.6, [0.83, 0.6, 0.47], [1.17, 1.15, 1.12], 1.3),
  'Manchurian Birch': skin('curl', 3, 10, 0.42, [0.98, 0.72, 0.52], [1.12, 1.1, 1.06], 0.95),
  'Broad-leaved Paperbark': skin('layers', 9, 2, 0.4, [0.98, 0.79, 0.6], [1.09, 1.09, 1.08], 1.1),
  'Narrow-leaved Paperbark': skin('layers', 11, 2, 0.42, [0.9, 0.78, 0.65], [1.1, 1.1, 1.08], 1.1),
  'Coastal Tea Tree': skin('layers', 13, 2, 0.45, [0.88, 0.77, 0.66], [1.1, 1.08, 1.04]),
  'Paperbark Maple': skin('sheet', 5, 5, 0.38, [0.77, 0.72, 0.72], [1.24, 1.42, 1.5]),
  'Andean Polylepis': skin('layers', 10, 3, 0.45, [0.72, 0.58, 0.52], [1.2, 1.34, 1.4], 1.3),
  Polylepis: skin('layers', 10, 3, 0.45, [0.74, 0.62, 0.55], [1.17, 1.28, 1.33], 1.3),
  'Polylepis reticulata': skin('layers', 10, 3, 0.45, [0.74, 0.62, 0.55], [1.17, 1.28, 1.33], 1.3),
  'Polylepis incana': skin('layers', 10, 3, 0.45, [0.74, 0.62, 0.55], [1.17, 1.28, 1.33], 1.3),
  'Polylepis pauta': skin('layers', 10, 3, 0.45, [0.74, 0.62, 0.55], [1.17, 1.28, 1.33], 1.3),
  'Strawberry Tree': skin('layers', 14, 4, 0.42, [1.12, 0.79, 0.62], [1.08, 1.06, 1.04]),
  'Gumbo Limbo': skin('sheet', 5, 5, 0.3, [0.62, 0.9, 0.79], [1.24, 1.42, 1.48]),
  'Amburana cearensis': skin('sheet', 5, 5, 0.36, [0.9, 1.03, 0.92], [1.22, 1.35, 1.38]),
  Gugal: skin('sheet', 4, 4, 0.4, [0.78, 1.02, 0.8], [1.17, 1.2, 1.15]),
  'Common Parsley Tree': skin('sheet', 5, 5, 0.35, [0.87, 0.78, 0.76], [1.2, 1.26, 1.24]),
  'Blue Thorn': skin('sheet', 5, 5, 0.38, [0.83, 0.75, 0.61], [1.13, 1.12, 1.06]),
  'Three-hook Thorn': skin('sheet', 5, 6, 0.4, [0.78, 0.71, 0.6], [1.15, 1.13, 1.06]),
  'Paperbark Thorn': skin('sheet', 6, 5, 0.42, [0.79, 0.72, 0.61], [1.13, 1.12, 1.06]),
  'Paperbark Albizia': skin('sheet', 4, 3, 0.45, [1.16, 1.17, 1.16], [0.87, 0.65, 0.49]),
  'Peeling Plane': skin('sheet', 4, 3, 0.42, [0.6, 0.47, 0.37], [1.2, 1.17, 1.1]),
  'Velvet Corkwood': skin('sheet', 5, 5, 0.27, [0.84, 0.92, 0.75], [1.12, 1.11, 1.05]),
  'Tall Corkwood': skin('sheet', 5, 5, 0.38, corkwood, [1.17, 1.12, 1]),
  'Glossy-leaved Corkwood': skin('sheet', 5, 5, 0.3, [0.76, 0.86, 0.68], [1.16, 1.12, 1.02]),
  'Satin-bark Corkwood': skin('sheet', 4, 4, 0.25, [0.79, 0.9, 0.7], [1.1, 1.08, 1.02], 0.8),
  'Copper-stem Corkwood': skin('sheet', 5, 5, 0.45, [0.45, 0.8, 0.72], [1.2, 1.24, 1.16]),
  'African Myrrh': skin('sheet', 5, 5, 0.27, [0.77, 0.86, 0.68], [1.15, 1.12, 1.07], 0.8),
  // Long loose strips of kānuka, small papery flakes of mountain holly.
  'Kānuka': skin('layers', 12, 2, 0.6, [0.66, 0.56, 0.48], [1.32, 1.3, 1.24], 1.7),
  'Mountain Holly': skin('layers', 8, 6, 0.5, [0.82, 0.76, 0.68], [1.2, 1.2, 1.18], 1.35),
  'Green Corkwood': skin('sheet', 7, 7, 0.62, [0.83, 0.98, 0.73], [1.7, 1.33, 1.12]),
  ...giantSkins,
}

// Horizontal pores with tapered ends. One jittered lens per cell, clear of the
// cell boundary, keeps the field periodic and every mark whole.
export function lenses(noise, u, v, cols, rows, density) {
  const x = u * cols, y = v * rows
  const i = floor(x), j = floor(y)
  const id = (i - cols * floor(i / cols)) + cols * (j - rows * floor(j / rows))
  const rand = (k) => noise((id % 241) / 241, (k * 7 + floor(id / 241)) / 239, 241, 239)
  if (rand(1) > density) return 0
  const half = 0.17 + 0.29 * rand(2) ** 1.2
  const dx = (x - i - half - 0.03 - (0.94 - 2 * half) * rand(3)) / half
  const dy = (y - j - 0.36 - 0.28 * rand(4)) / (0.13 + 0.17 * rand(5))
  return smooth(1.9 * (1 - dx * dx - abs(dy)))
}

// Separate marks scattered over jittered cells: 1 at the centre of a mark and 0
// outside it. A diamond has straight sides and pointed ends, a blob is round.
export function marks(noise, u, v, cols, rows, density, diamond = false) {
  const x = u * cols, y = v * rows
  const i = floor(x), j = floor(y)
  const id = (i - cols * floor(i / cols)) + cols * (j - rows * floor(j / rows))
  const rand = (k) => noise((id % 241) / 241, (k * 11 + 5 + floor(id / 241)) / 239, 241, 239)
  if (rand(1) > density) return 0
  const half = 0.2 + 0.27 * rand(2)
  const dx = abs(x - i - half - 0.02 - (0.96 - 2 * half) * rand(3)) / half
  const dy = abs(y - j - half - 0.02 - (0.96 - 2 * half) * rand(4)) / half
  return max(0, 1 - (diamond ? dx + dy : sqrt(dx * dx + dy * dy)))
}

// Some species borrow the leaf-base pattern of a related palm trunk.
const relatives = { 'Licuri Palm': 'Date Palm', 'Jelly Palm': 'Date Palm', 'Caranday Palm': 'Date Palm' }
export function relatedBark(p) {
  // The stem of the ant tree is smooth and sheds small thin plates.
  if (p.species === 'Ant Tree' && p.barkType === 'shaggy') return { ...p, barkType: 'mottled', grooveDepth: 0.6 }
  // Papery plates in no order, with dark gaps between them.
  if (p.species === 'Dahurian Birch' && p.barkType === 'scroll')
    return { ...p, barkType: 'mottled', grooveScale: 0.4 * (p.grooveScale ?? 1), grooveDepth: 3 * (p.grooveDepth ?? 1) }
  const species = p.barkType === 'ringed' && relatives[p.species]
  return species ? { ...p, species } : p
}

export function sheetSkin(type, species) {
  return type === 'scroll' && species !== 'Himalayan Birch' ? (skins[species] ?? paper) : null
}

export function sheetBark(type, { noise }, settings) {
  const skin = sheetSkin(type, settings.species)
  if (!skin) return
  const period = (n) => min(239, max(2, round(n / (settings.grooveScale ?? 1))))
  const depth = settings.grooveDepth ?? 1
  const { style, contrast, shed, under, lip } = skin
  const curl = style === 'curl', layers = style === 'layers'
  const nx = period(skin.across), ny = period(skin.along)
  const tint = [1, 1, 1]
  return (sample, u, v) => {
    const { drift, grain, chip, grit, scar } = sample
    const x = u + 0.022 * drift + 0.004 * chip
    const y = v + 0.012 * drift + 0.004 * chip
    // One sheet spans a period of `phase`; its free margin lies at the wrap.
    const ragged = 0.18 * chip + 0.09 * grit
    let phase, reach
    if (layers) {
      // Long papery slabs split up the trunk and overlap sideways.
      phase = nx * x + 1.7 * (noise(x, y, nx, ny * 2) - 0.5) + 0.9 * grain + 1.4 * ragged
      reach = noise(x, y, nx, ny * 4)
    } else if (curl) {
      phase = ny * y + 1.7 * (noise(x, y, nx, ny) - 0.5) + 0.8 * grain + 1.2 * ragged
      reach = noise(x, y, nx * 2, ny)
    } else {
      // Broad sheets loosen in patches around an otherwise unbroken skin.
      const age = 0.7 * noise(x, y, nx, ny) + 0.3 * noise(x, y, nx * 3, ny * 3)
      phase = ny * y + 3.4 * (age - 0.5) + 1.1 * grain + 1.7 * ragged
      reach = noise(x, y, nx * 2, ny * 2)
    }
    const step = phase - floor(phase)
    const torn = smooth((reach - 1 + shed + (curl ? 0.14 : layers ? 0.33 : 0.2) + 0.4 * chip) * 7)
    const edge = torn * smooth(1 - step * (layers ? 9 : 11))
    const bright = torn * smooth(1 - abs(step - (layers ? 0.86 : 0.9)) * (layers ? 9 : 12))
    // The youngest skin is strongest beside the edge and weathers away from it.
    const bare = torn * smooth((layers ? 1.05 : 1.25) - step * 1.6) * (0.6 + 0.6 * noise(x, y, nx, ny))
    const pores = curl
      ? lenses(noise, u + 0.01 * grain, v + 0.007 * drift, period(9), period(46), 0.55)
      : layers ? 0 : 0.42 * lenses(noise, u, v + 0.007 * drift, period(11), period(41), 0.3)
    const film = noise(u, y, 4, period(curl ? 53 : 37)) - 0.5
    const lamina = layers ? noise(x + 0.01 * chip, y, period(67), 6) - 0.5 : 0
    const bloom = noise(x, y, 9, 7) - 0.5
    // Broad worn panes sit between the torn margins of loose sheets.
    const pane = curl || layers ? 0 : smooth((noise(x, y, nx, ny * 2) + 0.16 * chip + 0.1 * grit - 0.56) * 13)
    sample.groove = clamp(contrast * (0.74 * edge + 0.13 * bare) + 0.3 * pores)
    sample.relief =
      scar +
      depth *
        (contrast * (0.19 * torn * step + 0.17 * bright - 0.3 * edge) +
          0.045 * film + 0.24 * lamina + 0.05 * grain - 0.05 * pores)
    sample.stain =
      0.12 * bloom + 0.07 * pane + 0.09 * film + 0.2 * lamina - 0.24 * edge * contrast - (curl ? 0.27 : 0.16) * pores
    sample.fleck = 0
    for (let c = 0; c < 3; c++)
      tint[c] = 1 + contrast * (max(bare, 0.6 * pane) * (under[c] - 1) + bright * (lip[c] - 1))
    sample.tint = tint
    sample.peelRoughness = 0.06 * bright - 0.11 * bare
  }
}

// Small brittle scales fall from smooth bark and leave jigsaw scars. Fresh
// scars are paler; the older skin greys and thickens toward each broken rim.
const flaked = {
  'Lacebark Pine': [[0.86, 0.95, 0.77], [1.2, 1.28, 1.34], [0.94, 0.82, 0.83]],
  'Chinese Elm': [[0.86, 0.9, 0.9], [1.24, 1.0, 0.76], [0.93, 1.0, 0.94]],
  'Chinese Zelkova': [[0.87, 0.9, 0.9], [1.24, 0.98, 0.77], [0.96, 1, 0.98]],
  'Japanese Stewartia': [[0.85, 0.86, 0.9], [1.25, 1.03, 0.84], [1.02, 0.84, 0.72]],
  Guava: [[0.94, 0.9, 0.85], [1.05, 1.16, 1.02], [1.1, 0.97, 0.83]],
  'Strawberry Guava': [[0.94, 0.9, 0.85], [1.05, 1.16, 1.02], [1.1, 0.97, 0.83]],
  'Chinese Quince': [[0.88, 0.9, 0.86], [1.19, 1.1, 0.84], [0.88, 1, 0.8]],
  'Leopard Tree': [[0.76, 0.78, 0.76], [1.14, 1.12, 1.05], [0.98, 0.98, 0.91]],
  'Commiphora leptophloeos': [[1.13, 0.94, 0.78], [0.84, 1.03, 0.82], [1.02, 0.94, 0.8]],
  'Queensland Kauri': [[1.28, 1.29, 1.36], [1.32, 1.12, 0.94], [1.42, 1.37, 1.35]],
  'Dahurian Birch': [[1.27, 1.31, 1.33], [0.6, 0.48, 0.42], [1.06, 0.95, 0.87]],
  'Ant Tree': [[1.3, 1.31, 1.3], [1.62, 1.55, 1.38], [1.44, 1.42, 1.36]],
  'White Kirkia': [[0.9, 0.9, 0.9], [1.1, 1.08, 1.03], [0.99, 0.98, 0.95]],
}
// Planes shed larger plates than the small-scaled trees, at any crown age.
const planes = {
  'American Sycamore': [[0.62, 0.56, 0.52], [1.08, 1.1, 1.14], [0.92, 0.9, 0.84]],
  'Oriental Plane': [[0.72, 0.7, 0.64], [1.32, 1.27, 1.06], [1.02, 1.03, 0.9]],
  'Sycamore Maple': [[0.9, 0.91, 0.92], [1.17, 1.02, 0.91], [1.02, 1, 0.97]],
}
const flakes = [[0.87, 0.88, 0.89], [1.13, 1.1, 1.04], [1.01, 0.97, 0.92]]

export function flakeBark(type, { noise, cells }, settings) {
  const plane = type === 'lace' && planes[settings.species]
  if (type !== 'mottled' && !plane) return
  const tones = plane || (flaked[settings.species] ?? flakes)
  const period = (n) => min(239, max(2, round(n / (plane ? 0.8 : (settings.grooveScale ?? 1)))))
  const depth = plane ? 1 : (settings.grooveDepth ?? 1)
  const tint = [1, 1, 1]
  return (sample, u, v) => {
    const { drift, grain, chip, grit, scar } = sample
    const x = u + 0.024 * drift + 0.017 * grain + 0.011 * chip
    const y = v + 0.021 * grain + 0.013 * chip
    const age =
      0.5 * noise(x, y, period(6), period(5)) +
      0.35 * noise(x, y, period(15), period(12)) +
      0.15 * noise(x, y, period(31), period(25)) + 0.07 * chip + 0.05 * grit
    const fresh = smooth((age - 0.565) * 34)
    const worn = smooth((age - 0.45) * 30) * (1 - fresh)
    const rim = max(smooth(1 - abs(age - 0.565) * 46), 0.7 * smooth(1 - abs(age - 0.45) * 52))
    const lip = smooth(1 - abs(age - 0.541) * 50)
    // Thin cracks mark the next scales to lift inside the persistent skin.
    const seam = smooth(1 - 7 * cells(x, y, period(13), period(11))) * (1 - fresh) * clamp(0.3 + 2 * grain)
    sample.groove = 0.42 * rim + 0.33 * seam
    sample.relief =
      scar + depth * (0.13 * (1 - fresh) - 0.05 * worn + 0.08 * lip + 0.05 * chip - 0.17 * rim - 0.1 * seam)
    sample.stain = 0.12 * drift + 0.09 * chip + 0.05 * lip - 0.1 * rim
    sample.fleck = 0
    const old = 1 - worn - fresh
    for (let c = 0; c < 3; c++) tint[c] = old * tones[0][c] + fresh * tones[1][c] + worn * tones[2][c]
    sample.tint = tint
    sample.peelRoughness = -0.1 * fresh
  }
}

// Cane-like stems are smooth between narrow leaf scars. Rows count the scars in
// one tile; the last value weakens the dark line below each scar.
const canes = {
  'Açaí Palm': [22, 0.8],
  'Solitary Açaí Palm': [22, 0.8],
  'Walking Palm': [17, 0.8],
  'Iriartea deltoidea': [15, 0.8],
  'Oenocarpus bataua': [15, 0.9],
  'Quindío Wax Palm': [12, 1],
  'Ceroxylon vogelianum': [16, 1],
  'Peach Palm': [22, 0.9],
  'Bactris major': [27, 0.9],
  'Geonoma schottiana': [34, 0.8],
  'Geonoma undata': [30, 0.8],
  'Golden Cane Palm': [22, 0.8],
  'Madagascar Cane Palm': [22, 0.8],
  'Chrysalidocarpus decipiens': [19, 0.7],
  'Baron’s Palm': [18, 0.8],
  'Large-leaved Dragon Tree': [46, 0.55],
}

export function caneBark(type, { noise }, settings) {
  const cane = type === 'ringed' && canes[settings.species]
  if (!cane) return
  const rows = min(239, max(2, round(cane[0] / (settings.grooveScale ?? 1))))
  const depth = settings.grooveDepth ?? 1
  return (sample, u, v) => {
    const { drift, grain, chip, grit } = sample
    // Scars tilt a little and thicken where the sheath joined the stem.
    const ring = rows * v + 0.16 * drift + 0.045 * grain + 0.016 * chip
    const step = ring - floor(ring)
    const near = min(step, 1 - step)
    const width = 0.05 + 0.045 * noise(u, v, 5, rows)
    const scar = smooth(1 - near / width)
    const collar = smooth(1 - abs(step - 0.17) * 9)
    const checks = noise(u + 0.004 * grain, v, 71, rows) - 0.5
    const bloom = noise(u, v, 7, 5) - 0.5
    sample.groove = cane[1] * 0.62 * scar
    sample.relief = depth * (0.12 * collar - 0.2 * scar + 0.05 * checks + 0.03 * grain)
    sample.stain =
      -0.32 * cane[1] * scar + 0.1 * collar + 0.17 * bloom + 0.1 * checks + 0.05 * chip + 0.04 * grit
    sample.fleck = 0
  }
}

// Fine horizontal lines wrap swollen, water-storing trunks.
export function girdle(sample, noise, v, rows, u, strength) {
  const line = rows * v + 0.34 * sample.drift + 0.06 * sample.grain
  const near = abs(line - round(line))
  const mark = smooth(1 - near / (0.035 + 0.05 * noise(u, v, 6, rows))) * smooth(0.4 + 2.4 * noise(u, v, 4, rows))
  sample.groove = clamp(sample.groove + 0.5 * strength * mark)
  sample.relief += strength * (0.12 * smooth(1 - abs(near - 0.1) * 11) - 0.17 * mark)
  sample.stain -= 0.24 * strength * mark
}
