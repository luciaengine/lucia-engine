import { broadleaves } from './plants/broadleaves.js'
import { girdle, lenses, marks } from './plants/sheet-bark.js'

// The same low-frequency height field drives the mesh and the PBR maps.
// Integer periods and a sinusoidal bias keep both axes seamless.
const { abs, sin, cos, PI, round, max, min, floor } = Math
const clamp = (n) => min(1, max(0, n))
const ridge = (t) => abs(t - round(t)) * 2
const cut = (d, width) => {
  const t = clamp(1 - abs(d) / width)
  return t * t * (3 - 2 * t)
}
const shelled = new Set(['spotted', 'lace', 'scribbly', 'scroll', 'ribbon'])
// Only use a species treatment while its native bark is selected. A change
// in the designer to a different bark family always uses that family's field.
const nativeBark = {
  'European Beech': 'smooth',
  'American Beech': 'smooth',
  'European Hornbeam': 'smooth',
  'African Baobab': 'smooth',
  'Grandidier’s Baobab': 'smooth',
  'Indian Banyan': 'smooth',
  'Moreton Bay Fig': 'smooth',
  'Sacred Fig': 'smooth',
  'Silk Floss Tree': 'smooth',
  'Blue Palo Verde': 'smooth',
  'Fever Tree': 'smooth',
  'Common Box': 'smooth',
  'Sugar Maple': 'shaggy',
  'Silver Maple': 'shaggy',
  'Red Maple': 'lenticel',
  'Japanese Maple': 'lenticel',
  'Tibetan Cherry': 'satin',
  'Striped Maple': 'satin',
  'Red Snakebark Maple': 'fibrous',
  'Paperbark Maple': 'scroll',
  'Andean Polylepis': 'scroll',
  'Sweet Chestnut': 'reticulate',
  'American Elm': 'reticulate',
  'Black Walnut': 'reticulate',
  'Northern Red Oak': 'reticulate',
  'Weeping Willow': 'reticulate',
  'Eastern Cottonwood': 'diamond',
  'Small-leaved Lime': 'diamond',
  'Golden Ash': 'diamond',
  'Loop-root Mangrove': 'box',
  'Sycamore Maple': 'lace',
  'Oriental Plane': 'lace',
  'American Sycamore': 'lace',
  'Scribbly Gum': 'scribbly',
  'Fiddle-leaf Fig': 'fine',
  Lancewood: 'fine',
  'Lilly Pilly': 'fine',
  'Sweet Orange': 'fine',
  Tawa: 'fine',
  'Apricot Tree': 'furrowed',
  'Chilean Firebush': 'fine',
  'Golden Wattle': 'fine',
  'Golden Chain Tree': 'fine',
  'Persian Silk Tree': 'fine',
  Tualang: 'fine',
  'Silver Birch': 'paper',
  'Paper Birch': 'paper',
  'River Birch': 'paper',
  'Mountain Birch': 'paper',
  'Himalayan Birch': 'scroll',
  'Quaking Aspen': 'lenticel',
  Ginkgo: 'reticulate',
  'Norway Spruce': 'scaly',
  'Black Spruce': 'scaly',
  'Norfolk Island Pine': 'scaly',
  'Paraná Pine': 'scaly',
  'Sitka Spruce': 'scaly',
  'West Himalayan Spruce': 'scaly',
  'Wollemi Pine': 'scaly',
  'Bunya Pine': 'scaly',
  'Mountain Pine': 'scaly',
  'White Spruce': 'scaly',
  'Red Spruce': 'scaly',
  'Engelmann Spruce': 'scaly',
  'Serbian Spruce': 'scaly',
  'Oriental Spruce': 'scaly',
  'Blue Spruce': 'scaly',
  'European Larch': 'scaly',
  'Japanese Larch': 'scaly',
  Tamarack: 'scaly',
  'Western Redcedar': 'fibrous',
  'Douglas Fir': 'furrowed',
  'Aleppo Pine': 'plate',
  'Bald Cypress': 'fibrous',
  'Dawn Redwood': 'fibrous',
  'Coast Redwood': 'fibrous',
  'Giant Sequoia': 'fibrous',
}

const nativeFinish = {
  smooth: 'fluted',
  lenticel: 'banded',
  satin: 'banded',
  scroll: 'curled',
  lace: 'patchy',
  spotted: 'patchy',
  scribbly: 'patchy',
  fine: 'fine-grain',
  box: 'horizontal',
}

// Across and along are whole periods. Width is a fraction of the distance
// between splits, and checks controls the strength of transverse cracks.
const fracturesByType = {
  'Douglas Fir': { across: 10, along: 3, forks: 26, width: 0.29, checks: 0.16, rough: 1.18 },
  'Aleppo Pine': { across: 11, along: 5, forks: 28, width: 0.2, checks: 0.66, rough: 1.05 },
  'Apricot Tree': { across: 15, along: 9, forks: 23, width: 0.23, checks: 0.85, rough: 1.0 },
  furrowed: { across: 18, along: 5, forks: 32, width: 0.235, checks: 0.24, rough: 0.83 },
  reticulate: { across: 16, along: 6, forks: 23, width: 0.245, checks: 0.28, rough: 0.93 },
  diamond: { across: 13, along: 5, forks: 16, width: 0.29, checks: 0.24, rough: 0.83 },
  plate: { across: 14, along: 7, forks: 32, width: 0.235, checks: 0.88, rough: 1.22 },
  block: { across: 10, along: 7, forks: 23, width: 0.235, checks: 0.91, rough: 1.22 },
  cork: { across: 13, along: 5, forks: 32, width: 0.29, checks: 0.64, rough: 1.8 },
  shaggy: { across: 17, along: 3, forks: 34, width: 0.19, checks: 0.24, rough: 0.83 },
}

// Stress along the trunk opens long splits. Their width and depth vary
// independently, so a split can taper out while a neighbouring one opens.
function fractures(type, pattern, noise, period, depth) {
  const block = type === 'block'
  const cork = type === 'cork'
  const shag = type === 'shaggy'
  const net = type === 'reticulate'
  const diamond = type === 'diamond'
  const profile = fracturesByType[pattern] ?? fracturesByType[type]
  const { width: splitWidth, checks, rough } = profile
  const columns = period(profile.across)
  const forks = period(profile.forks)
  const ginkgo = pattern === 'Ginkgo'
  const length = period(ginkgo ? 9 : profile.along)
  const redOak = pattern === 'Northern Red Oak'
  return (sample) => {
    const { x, y, grain, chip, grit, face, drift } = sample
    const splinter = noise(x, y, 83, 14) - 0.5
    const ragged = rough * (0.15 * chip + 0.078 * grit + 0.16 * splinter)
    const bend = noise(x, y, columns, length) - 0.5
    const lean = diamond ? 3 * y : net ? 2 * y : 0
    const axis = x * columns + 0.94 * bend + ragged + lean + 0.33 * grain
    const gap = abs(axis - round(axis))
    const width = splitWidth * (1.13 + 0.78 * grain + 0.52 * chip + 0.6 * splinter)
    const open = clamp(0.78 + 1.55 * (face - 0.5) + 0.75 * chip)
    const seam = cut(gap, width) * open
    const lip = cut(gap - width, width) * open

    // Younger fractures intersect the older ones on ash and elm. On
    // plates, short cross-checks arrest the split at uneven heights.
    const fork = x * forks - lean + 1.54 * grain - 0.83 * bend + ragged
    const branch =
      cut(ridge(fork), diamond ? 0.53 : 0.41) *
      clamp((diamond || net ? 0.8 : 0.54) - 1.23 * (face - 0.5) + 0.62 * chip)
    const cross = noise(x, y + 0.016 * bend, columns, block ? 19 : 32) + 0.097 * grit + 0.09 * splinter
    const check =
      cut(cross - 0.48, block ? 0.15 : 0.105) * clamp((block ? 0.82 : 0.64) + 1.08 * chip - 0.63 * grain)
    const split = max(seam, (diamond || net ? 0.97 : 0.63) * branch, checks * check)
    const splinters = cut(splinter + 0.19 * grit, 0.127) * clamp(0.5 + grain + chip)
    const channel = clamp(split + (cork ? 0.42 : 0.2) * splinters)
    const lift = (shag ? 0.43 : 0.18) * lip + 0.23 * splinter + 0.19 * bend + 0.17 * rough * chip
    sample.edge = gap
    sample.groove = channel
    sample.relief = sample.scar + depth * (lift + 0.18 * (face - 0.5) - 0.64 * channel)
    sample.stain =
      0.17 * grain +
      0.12 * drift +
      (redOak ? 0.34 * lip : ginkgo ? 0.21 * bend : 0.12 * splinter) +
      (block ? 0.23 * (cross - 0.5) : 0)
    sample.fleck = shag ? lip : check * checks
    if (pattern === 'Douglas Fir') {
      // Wide cork ridges, with cinnamon-coloured breaks along their lips.
      sample.relief += depth * (0.17 * lip - 0.21 * seam)
      sample.fleck = clamp(lip + 0.45 * branch)
      sample.stain += 0.17 * lip - 0.18 * seam
    }
  }
}

export function structure(type, field, settings) {
  const pattern = nativeBark[settings.species] === type ? settings.species : type
  const treatment = pattern !== type && broadleaves[pattern] ? nativeFinish[type] : type === 'fine' && settings.species === 'Sandbox Tree' ? 'fine-grain' : pattern
  const { noise, cells } = field
  const hickory = type === 'shaggy' && /^Sh(ag|ell)bark Hickory$/.test(settings.species)
  const scale = settings.grooveScale ?? 1
  const depth = settings.grooveDepth ?? 1
  const period = (n) => min(255, max(2, round(n / scale)))
  const warty = settings.species === 'Operculicarya pachypus'
  if (type === 'cork' && warty) {
    // Rounded knobs of every size stand close together on a grey skin.
    const sizes = [period(13), period(23), period(41)]
    return (sample, s, t) => {
      const { chip, face, grain, grit, drift } = sample
      const a = s + 0.05 * drift + 0.022 * grain + 0.006 * chip, b = t + 0.05 * drift + 0.024 * grain + 0.006 * grit
      let dome = 0
      for (let i = 0; i < 3; i++) {
        const d = marks(noise, a + 0.19 * i, b + 0.27 * i, sizes[i], round(1.6 * sizes[i]), 0.86)
        dome = max(dome, (1 - 0.2 * i) * (1 - (1 - d) ** 2))
      }
      const foot = cut(dome - 0.12, 0.12)
      sample.groove = clamp(0.42 * foot + 0.3 * cut(grain + 0.6 * chip, 0.05))
      sample.relief = sample.scar + depth * (0.4 * dome + 0.09 * chip + 0.05 * grit - 0.14 * foot)
      sample.stain = 0.16 * (face - 0.5) + 0.2 * (dome - 0.4) + 0.08 * chip
      sample.fleck = 0
    }
  }
  if (type === 'cork' && settings.species === 'Hackberry') {
    // Separate corky warts, often run together into short upright ridges,
    // project from a much smoother grey trunk.
    const columns = period(15), rows = period(9), layers = period(43)
    return (sample, s, t) => {
      const { chip, face, grain, grit, drift } = sample
      const a = s + 0.03 * drift + 0.02 * grain + 0.03 * chip + 0.008 * grit, b = t + 0.02 * drift + 0.034 * chip + 0.012 * grit
      const d = max(
        marks(noise, a, b, columns, rows, 0.62),
        0.9 * marks(noise, a + 0.31, b + 0.43, 2 * columns, 2 * rows, 0.42),
      )
      const wart = clamp(3 * d + 0.9 * chip * clamp(9 * d))
      const crest = clamp(1.7 * d)
      // Each wart is a stack of thin cork layers.
      const step = cut(ridge(layers * t + 1.4 * grain + 0.4 * chip), 0.42) * wart
      const foot = d > 0 ? cut(wart - 0.22, 0.22) : 0
      sample.groove = clamp(0.4 * step + 0.5 * foot)
      sample.relief = sample.scar + depth * (0.55 * wart + 0.4 * crest + 0.07 * chip - 0.2 * step - 0.16 * foot)
      sample.stain = 0.14 * (face - 0.5) + 0.09 * grain + 0.07 * crest - 0.08 * foot
      sample.fleck = 0.14 * wart
    }
  }
  if (hickory) {
    // Long straight plates hold on near the top and lift at their lower end.
    const columns = period(11), rows = period(3)
    return (sample, s, t) => {
      const { chip, grain, grit, drift } = sample
      const wander = noise(s, t, columns, rows * 3) - 0.5
      const col = columns * s + 0.11 * drift + 0.62 * wander + 0.13 * chip + 0.05 * grit
      const strip = floor(col)
      const rand = noise((strip - columns * floor(strip / columns)) / columns, 0.37, columns, 9)
      const end = rows * t + rand * 5 + 0.09 * chip + 0.22 * wander + 0.12 * grain
      const step = end - floor(end)
      const side = min(col - strip, 1 - col + strip)
      const gap = cut(side, 0.15) * clamp(0.75 + 1.3 * grain + 0.5 * chip)
      const foot = cut(step, 0.055)
      const fibre = noise(s + 0.004 * grain, t, 91, 9) - 0.5
      sample.edge = side
      sample.groove = clamp(max(0.95 * gap, foot) + 0.25 * cut(fibre - 0.2, 0.1))
      // Each lower end stands proud of the plate that begins beneath it.
      sample.relief =
        sample.scar + depth * (0.34 * (1 - step) ** 2 + 0.24 * fibre + 0.1 * chip + 0.12 * cut(side - 0.17, 0.12) - 0.66 * max(gap, foot))
      sample.stain = 0.16 * (rand - 0.5) + 0.13 * drift + 0.16 * fibre + 0.17 * cut(step - 0.1, 0.09)
      sample.fleck = 0.1 * cut(step - 0.1, 0.09)
    }
  }
  if (type === 'block' && (settings.species === 'Tamboti' || settings.species === 'American Persimmon')) {
    // Small, squarish blocks in broken courses, like the back of a crocodile.
    const columns = period(17), rows = period(settings.species === 'Tamboti' ? 21 : 17)
    return (sample) => {
      const { x, y, chip, grain, grit, drift } = sample
      const row = rows * y + 0.5 * (noise(x, y, columns, 5) - 0.5) + 0.16 * chip + 0.05 * grit
      const course = floor(row)
      const shift = noise((course - rows * floor(course / rows)) / rows, 0.31, rows, 7)
      const col = columns * x + 1.4 * shift + 0.7 * grain + 0.2 * chip
      const a = abs(col - round(col)), b = abs(row - course - 0.5)
      const gap = max(cut(a, 0.2), cut(0.5 - b, 0.19) * clamp(0.75 + 1.4 * grain + chip))
      const dome = clamp(2.4 * a) * clamp(2.4 * (0.5 - b))
      sample.edge = a
      sample.groove = gap
      sample.relief = sample.scar + depth * (0.3 * dome + 0.12 * chip + 0.09 * shift - 0.62 * gap)
      sample.stain = 0.22 * dome + 0.3 * (noise(col / columns, course / rows, columns, rows) - 0.5) + 0.1 * drift
      sample.fleck = 0
    }
  }
  // Retain the persistent tessellated bark of the two bloodwoods.
  const tessellated = settings.species === 'Red Bloodwood' || settings.species === 'Marri'
  if (fracturesByType[type] && !(type === 'block' && tessellated))
    return fractures(type, pattern, noise, period, depth)
  const poplar = type === 'lenticel' && ['European Aspen', 'Bigtooth Aspen'].includes(settings.species)
  const bigtooth = settings.species === 'Bigtooth Aspen'
  const birch = settings.species === 'Sweet Birch'
  const belted = type === 'smooth' && settings.species === 'Cavanillesia platanifolia'
  const w = period(13),
    h = period(9)
  return (sample, s, t) => {
    const { x, y, chip, grain, grit, face, drift } = sample
    const u = x * w,
      v = y * h
    let channel = 0,
      lift,
      stain = 0,
      fleck = 0
    // Directional cracks, cross fractures and their raised shoulders.
    switch (treatment) {
      case 'fluted': {
        // Shallow vertical folds appear under a smooth outer skin.
        const horn = pattern === 'European Hornbeam'
        const flutes = noise(x, y, period(horn ? 13 : 8), period(horn ? 2 : 3))
        const wrinkle = noise(s, t + 0.012 * drift + 0.004 * grain, period(13), period(85))
        const fold = cut(flutes - 0.23, 0.22)
        const line = clamp((wrinkle + 0.065 * grit - 0.76) * 7)
        const mottling = noise(x, y, period(13), period(16))
        channel = 0.18 * line + (horn ? 0.28 : 0.104) * fold
        lift = (horn ? 0.39 : 0.14) * (flutes - 0.5) + 0.039 * wrinkle
        stain = 0.24 * (flutes - 0.5) + 0.153 * (mottling - 0.5) - 0.117 * line
        if (pattern === 'Fever Tree' || pattern === 'Blue Palo Verde')
          stain += 0.12 * cut(mottling - 0.68, 0.19)
        break
      }
      case 'Striped Maple':
      case 'Red Snakebark Maple': {
        // Narrow pale streaks break along the trunk and bend around scars.
        const column = s + 0.021 * drift + 0.006 * grain + 0.002 * chip
        const columns = period(pattern === 'Striped Maple' ? 19 : 24)
        const stripe = cut(cells(column, y, columns, period(2)), 0.19)
        const fade = clamp((pattern === 'Striped Maple' ? 0.7 : 1.05) + 1.6 * grain + 0.4 * chip)
        fleck = stripe * fade
        lift = 0.055 * fleck + 0.04 * grain
        stain = 0.89 * fleck + 0.23 * (face - 0.5)
        break
      }
      case 'banded': {
        const satin = pattern === 'Tibetan Cherry'
        const yy = t + 0.009 * drift + 0.003 * grain + 0.001 * grit
        if (satin) {
          // Polished skin between tan, corky bands. Thin ribbons lift beside them.
          const pore = lenses(noise, s, yy, period(4), period(31), 0.6)
          const small = lenses(noise, s + 0.31, yy + 0.17, period(13), period(57), 0.34)
          const film = noise(s, yy, period(3), period(37)) - 0.5
          const sheet = noise(s, yy, period(4), period(13)) + 0.05 * chip
          const torn = clamp((sheet - 0.71) * 26)
          const rim = cut(sheet - 0.71, 0.035)
          fleck = clamp(pore + 0.62 * small + 0.34 * rim)
          channel = 0.12 * pore + 0.36 * rim
          lift = 0.2 * pore + 0.1 * small + 0.1 * rim - 0.08 * torn + 0.05 * film
          stain = 0.26 * film + 0.22 * pore + 0.12 * small + 0.14 * torn - 0.13 * rim
          break
        }
        const mark = noise(s, yy, period(21), period(109))
        const dash = clamp((mark + 0.039 * grit - 0.703) * 9)
        const lip = cut(mark - 0.694, 0.091)
        const stripe = noise(s, yy, period(3), period(31))
        channel = 0.38 * dash
        lift = 0.13 * lip + 0.12 * (stripe - 0.5) + 0.06 * grain
        stain = 0.136 * (stripe - 0.5) + lip * 0.17 - 0.26 * dash
        fleck = lip
        if (pattern === 'Japanese Maple') {
          channel *= 0.32
          lift *= 0.45
          stain = 0.26 * stain + 0.15 * grain
          fleck *= 0.19
        }
        if (pattern === 'Red Maple') {
          // Older trunks break into long grey plates with scattered horizontal lenticels.
          const seam = ridge(x * period(19) + 0.82 * grain + 0.27 * chip + 0.09 * grit)
          const crack = cut(seam, 0.22) * clamp(0.57 - 0.91 * drift + 0.59 * grain + 0.46 * chip)
          channel = 0.094 * dash + crack
          lift = 0.12 * cut(seam - 0.24, 0.24) + 0.17 * grain
          stain = 0.22 * (face - 0.5) + 0.16 * chip - 0.09 * dash - 0.12 * crack
          fleck *= 0.23
        }
        break
      }
      case 'curled': {
        const maple = pattern === 'Paperbark Maple'
        const layer =
          noise(x, y, period(maple ? 11 : 18), period(maple ? 9 : 13)) + 0.17 * chip + 0.074 * grit
        const phase = layer * 2.92
        const seam = cut(ridge(phase), 0.26)
        const flap = cut(ridge(phase - 0.105), 0.21)
        channel = 0.61 * seam
        lift = 0.24 * (phase - floor(phase)) + 0.122 * flap
        stain = 0.63 * (layer - 0.5) + 0.21 * flap - 0.19 * seam
        fleck = clamp(1.6 * layer - 0.32)
        break
      }
      case 'Oriental Plane':
      case 'Sycamore Maple':
      case 'patchy': {
        // Overlapping islands of shed bark. Use a separate low-frequency
        // field for the age of the exposed skin, so spots have several tones.
        const plane = pattern === 'American Sycamore' || pattern === 'Oriental Plane'
        const maple = pattern === 'Sycamore Maple'
        const track = pattern === 'Scribbly Gum'
        const patch =
          noise(x, y, period(maple ? 17 : plane ? 8 : 9), period(maple ? 15 : plane ? 11 : 5)) +
          0.119 * chip +
          0.042 * grit
        const stage = clamp(patch) * 3.99
        const lip = cut(ridge(stage), 0.22)
        const tone = floor(stage) / 3
        channel = 0.133 * lip
        lift = 0.129 * tone + 0.065 * lip
        stain = (tone - 0.5) * (track ? 0.29 : plane ? 0.64 : 0.57) + 0.12 * drift
        fleck = maple ? tone ** 3 : tone
        if (track) {
          // Sinuous, interrupted galleries wander across pale inner bark.
          const path =
            s * period(5) +
            0.42 * sin(12 * PI * t + 1.4 * drift) +
            0.128 * sin(36 * PI * t) +
            0.28 * grain
          const ink = cut(ridge(path), 0.095) * clamp((noise(s, t, period(9), period(7)) - 0.45) * 9)
          stain -= 0.68 * ink
          channel += 0.31 * ink
        }
        break
      }
      case 'fine-grain': {
        const crack = cells(x, y, period(28), period(9))
        const slit = noise(s, t + 0.01 * grain, period(28), period(118))
        const dash = clamp((slit - 0.78) * 8)
        channel = 0.39 * cut(crack, 0.16) * clamp(0.58 + 0.93 * drift) + 0.19 * dash
        lift = 0.09 * grain + 0.051 * chip
        stain = -0.2 * dash + 0.12 * grain + 0.19 * (face - 0.5)
        break
      }
      case 'Silver Birch':
      case 'Paper Birch':
      case 'River Birch':
      case 'Mountain Birch':
      case 'Himalayan Birch':
      case 'Quaking Aspen': {
        // Fine pores follow the circumference, even where a knot bends the grain.
        const yy = t + 0.016 * drift + 0.006 * grain + 0.0018 * grit
        const aspen = pattern === 'Quaking Aspen',
          river = pattern === 'River Birch',
          smooth = pattern === 'Himalayan Birch'
        const lenticel = noise(s, yy, period(smooth ? 11 : aspen ? 28 : 17), period(134))
        const dash = clamp((lenticel + 0.078 * chip - (aspen ? 0.77 : 0.735)) * 9)
        lift = 0.047 * cut(lenticel - 0.71, 0.09) + 0.025 * chip
        if (aspen) {
          const eye = clamp(sample.wound + sample.core)
          channel = 0.26 * dash + 0.39 * eye
          stain = -0.29 * dash - 0.54 * eye - 0.21 * sample.collar
          break
        }
        // Staggered sheets expose cinnamon underbark on River Birch and
        // darker persistent patches on Silver and Mountain Birch.
        const silver = pattern === 'Silver Birch',
          mountain = pattern === 'Mountain Birch'
        const sheet =
          noise(
            x,
            yy + (river ? 0.039 : 0.013) * chip,
            period(river ? 11 : 6),
            period(smooth ? 9 : 15),
          ) +
          (river ? 0.33 : 0.122) * chip +
          0.096 * grit
        const tear = river ? 0.55 : mountain ? 0.64 : silver ? 0.73 : 0.775
        const peeled = clamp((sheet - tear) * 18)
        const edge = cut(sheet - tear, 0.053)
        const lip = cut(sheet - tear + 0.07, 0.086)
        const dark = smooth ? 0.12 : river ? 0.19 : mountain ? 0.55 : silver ? 0.51 : 0.19
        channel = 0.39 * dash + (river ? 0.62 : 0.3) * edge + dark * 0.53 * peeled
        lift += (river ? 0.22 : smooth ? 0.036 : 0.11) * lip - 0.067 * peeled
        stain = -dark * peeled - 0.3 * dash + 0.1 * lip - 0.047 + 0.12 * (sheet - 0.5)
        fleck = peeled
        break
      }
      case 'Coast Redwood':
      case 'Giant Sequoia':
      case 'Dawn Redwood':
      case 'Bald Cypress': {
        // Deep, long furrows divide into narrow stringy splinters.
        const giant = pattern === 'Giant Sequoia',
          dawn = pattern === 'Dawn Redwood'
        const bald = pattern === 'Bald Cypress'
        const columns = period(giant ? 10 : dawn ? 19 : bald ? 22 : 14)
        const grainLine = noise(x, y, columns, period(bald ? 4 : 2)) - 0.5
        const ribs = noise(x + 0.006 * chip, y, period(giant ? 77 : 96), period(dawn ? 13 : 7))
        const grooves = ridge(columns * x + 0.78 * grainLine + 0.29 * (ribs - 0.5) + 0.14 * chip)
        const seam = cut(grooves, giant ? 0.57 : bald ? 0.29 : 0.43) * clamp(0.79 + grain + 0.54 * chip)
        const split = cut(ribs - 0.78, 0.17)
        channel = clamp(0.91 * seam + 0.33 * split)
        lift = 0.14 * cut(grooves - 0.31, 0.3) + 0.34 * (ribs - 0.5)
        stain = 0.18 * grain + 0.26 * (ribs - 0.5) - 0.08 * seam
        break
      }
      case 'Wollemi Pine': {
        // Mature Wollemi bark carries soft rounded nodules of uneven size.
        const bumps = noise(x + 0.004 * chip, y, period(53), period(46))
        const knobs = clamp((bumps - 0.37 + 0.13 * grain) * 2.2)
        const dome = knobs * knobs * (3 - 2 * knobs)
        channel = 0.39 * (1 - dome) * clamp(1 - 1.42 * bumps)
        lift = 0.41 * dome + 0.095 * chip
        stain = 0.19 * grain + 0.23 * (dome - 0.5) + 0.22 * chip
        break
      }
      case 'Norway Spruce':
      case 'Black Spruce':
      case 'Norfolk Island Pine':
      case 'Paraná Pine':
      case 'Sitka Spruce':
      case 'West Himalayan Spruce':
      case 'Bunya Pine':
      case 'Mountain Pine':
      case 'White Spruce':
      case 'Red Spruce':
      case 'Engelmann Spruce':
      case 'Serbian Spruce':
      case 'Oriental Spruce':
      case 'Blue Spruce': {
        const horizontal = pattern === 'Paraná Pine'
        // Overlapping scales expose broken lips on just one side of a flake.
        const layer = noise(x, y, period(horizontal ? 12 : 24), period(horizontal ? 31 : 22))
        const scale = noise(x, y, period(39), period(51)) - 0.5
        const margin = layer + 0.32 * scale + 0.16 * chip + 0.06 * grit - 0.49
        const worn = clamp(0.47 + 1.46 * grain + 1.27 * scale + 0.84 * chip)
        channel = 0.73 * cut(margin, 0.11) * worn + 0.21 * cut(scale, 0.1)
        lift = 0.23 * cut(margin - 0.14, 0.16) * worn + 0.34 * scale
        stain = 0.17 * grain + 0.24 * chip + 0.23 * scale + 0.16 * (face - 0.5)
        break
      }
      case 'European Larch':
      case 'Japanese Larch':
      case 'Tamarack': {
        const fine = pattern === 'Tamarack',
          flaky = pattern === 'Japanese Larch'
        const plate = noise(
          x,
          y,
          period(fine ? 34 : flaky ? 26 : 20),
          period(fine ? 19 : flaky ? 11 : 6),
        )
        const edge = plate + 0.25 * chip + 0.09 * grit - 0.51
        const scaleEdge = cut(edge, flaky ? 0.09 : 0.12) * clamp(0.71 + grain + 0.58 * chip)
        const flake = clamp((noise(x, y, period(14), period(21)) + 0.1 * grit - 0.61) * 7)
        channel = clamp(scaleEdge * 0.91 + 0.27 * flake)
        lift = 0.16 * face + 0.11 * chip + (flaky ? 0.21 : 0.09) * cut(edge - 0.12, 0.13)
        fleck = flake
        stain = 0.24 * grain + 0.16 * chip - 0.17 * flake
        break
      }
      case 'block': {
        const col = u + 0.21 * grain + 0.06 * chip
        const cross = v + 0.54 * noise(Math.floor(col) / w, y, w, 3) + 0.075 * chip
        channel = max(cut(ridge(col), 0.25), cut(ridge(cross), 0.21))
        lift = 0.18 * min(ridge(col), ridge(cross))
        break
      }
      case 'horizontal': {
        // The nearly black outer bark splits horizontally between smooth patches.
        const line = noise(x, y + 0.012 * drift, period(9), period(57)) + 0.09 * grit
        channel = 0.74 * cut(line - 0.52, 0.16) * clamp(0.52 + 1.68 * grain + chip)
        lift = 0.085 * grain + 0.14 * chip
        stain = 0.21 * drift - 0.13 * channel
        break
      }
      case 'Western Redcedar': {
        // Long, torn strips of inner bark with finer fibres inside each strip.
        const strand = x + 0.009 * grain + 0.002 * grit
        const split = cells(strand, y, period(21), period(2))
        const fibre = noise(strand, y, period(108), period(6)) - 0.5
        const loose = cut(fibre + 0.09 * grit, 0.12) * clamp(0.62 + grain + 0.6 * chip)
        channel = clamp(0.84 * cut(split, 0.18) + 0.42 * loose)
        lift = 0.56 * fibre + 0.16 * cut(split - 0.22, 0.21)
        stain = 0.33 * drift + 0.22 * grain + 0.28 * fibre
        fleck = clamp(0.47 + 1.45 * fibre - 0.6 * drift)
        break
      }
      case 'ironbark':
      case 'box':
      case 'stringybark':
      case 'fibrous': {
        const iron = type === 'ironbark',
          string = type === 'stringybark',
          box = type === 'box'
        const len = box ? 8 : iron ? 4 : 3
        const seam = cells(x, y, period(iron ? 17 : box ? 23 : 31), period(len))
        const fibres = noise(x + 0.002 * grit, y, period(string ? 118 : 64), period(string ? 4 : 9))
        const tear = cut(ridge(3 * v + 0.5 * grain + 0.1 * chip), 0.18)
        channel = cut(seam, iron ? 0.38 : box ? 0.24 : 0.2)
        if (iron) {
          channel = clamp(channel + 0.3 * cut(fibres - 0.41, 0.18) + 0.26 * tear)
          lift = 0.26 * face + 0.12 * chip
          stain = -0.16 + 0.2 * grain
        } else if (box) {
          channel = max(channel, 0.65 * tear)
          lift = 0.16 * chip + 0.12 * fibres
          stain = 0.1 * grain + 0.11 * face
        } else {
          const loose = cut(fibres - 0.53, string ? 0.12 : 0.24)
          lift = (string ? 0.49 : 0.29) * (fibres - 0.5) + 0.09 * face
          channel = clamp(channel * (string ? 0.62 : 0.35) + 0.37 * loose)
          stain = string ? 0.31 * grain + 0.22 * loose : 0.14 * face
        }
        break
      }
      case 'scaly': {
        const q = u + 0.26 * sin(v * 2 * PI)
        const lip = ridge(v + 0.39 * ridge(q) ** 2 + 0.22 * chip)
        channel = max(cut(lip, 0.26), 0.62 * cut(ridge(q), 0.23))
        lift = 0.19 * face + 0.17 * cut(lip - 0.32, 0.31)
        stain = 0.14 * cos(2 * PI * v)
        break
      }
      case 'satin': {
        // Cherry-like skin: corky tan pores in short horizontal rows.
        const yy = t + 0.009 * drift + 0.003 * grain
        const pore = lenses(noise, s, yy, period(7), period(23), 0.6)
        const small = lenses(noise, s + 0.37, yy + 0.21, period(17), period(67), 0.3)
        const film = noise(s, yy, period(4), period(43)) - 0.5
        if (birch) {
          // Long pale lenticels ring the dark bark, as on a cherry.
          const line = max(pore, 0.8 * small, lenses(noise, s + 0.11, yy + 0.4, period(5), period(43), 0.5))
          channel = 0.1 * line
          lift = 0.17 * line + 0.05 * film
          fleck = 0.5 * line
          stain = 0.14 * film + 0.08 * drift + 0.85 * line
          break
        }
        channel = 0.15 * pore
        lift = 0.15 * pore + 0.07 * small + 0.05 * film + 0.05 * grain
        fleck = 0.45 * pore + 0.2 * small
        stain = 0.17 * film + 0.14 * drift + 0.4 * pore + 0.2 * small
        break
      }
      case 'lenticel':
      case 'smooth': {
        const yy = t + 0.01 * drift + 0.004 * grain + 0.001 * grit
        const smoothSkin = type === 'smooth'
        const pore = smoothSkin
          ? lenses(noise, s, yy, period(19), period(73), 0.3)
          : lenses(noise, s, yy, period(11), period(37), 0.55)
        const wrinkle = noise(s, yy, period(9), period(83)) - 0.5
        if (poplar) {
          // Dark diamonds in loose rows, and small dashes, on a clean pale skin.
          const eye = clamp(3 * marks(noise, s + 0.006 * chip, yy, period(bigtooth ? 11 : 7), period(bigtooth ? 27 : 23), 0.33, true))
          const dash = lenses(noise, s, yy, period(17), period(57), 0.36)
          const mark = max(eye, 0.75 * dash)
          lift = 0.05 * cut(eye - 0.35, 0.35) + 0.03 * wrinkle + 0.03 * grain
          channel = 0.42 * mark
          stain = 0.09 * drift + 0.06 * grain + 0.05 * wrinkle - 0.52 * mark
          break
        }
        const strength = smoothSkin ? 0.3 : 1
        lift = strength * (0.09 * pore + 0.06 * wrinkle) + 0.065 * grain
        channel = 0.3 * pore * strength
        stain = 0.12 * drift + 0.1 * grain + 0.11 * wrinkle - 0.31 * pore * strength
        break
      }
      default: {
        if (!shelled.has(type)) return
        const sheet = type === 'scroll',
          long = type === 'ribbon',
          pale = type === 'scribbly'
        const pattern =
          type === 'lace'
            ? cells(x, y, w, h) * 0.48 + 0.3 * face + 0.14 * grain
            : noise(x, y, period(long ? 21 : sheet ? 6 : 8), period(long ? 3 : sheet ? 14 : 7)) +
              0.18 * chip +
              0.07 * grit
        const terrace = pattern * (type === 'lace' ? 6 : sheet ? 3 : 4)
        const boundary = cut(ridge(terrace), sheet ? 0.37 : 0.2)
        const layer = clamp((floor(terrace) + 0.5) / 4)
        channel = boundary * (sheet ? 0.54 : long ? 0.39 : 0.115)
        lift = (sheet ? 0.3 : long ? 0.18 : 0.062) * layer + 0.12 * cut(ridge(terrace) - 0.27, 0.2)
        stain = (layer - 0.45) * (pale ? 0.32 : long ? 0.87 : 1.12)
        fleck = 1 - layer
        if (pale) {
          // A wandering larval gallery doubles back in a narrow, broken band.
          const line = u + 0.32 * sin(2 * PI * v) + 0.085 * sin(6 * PI * v) + 0.4 * grain
          const track = cut(ridge(line), 0.1) * clamp((noise(x, y, w, 4) - 0.62) * 10)
          stain -= track * 0.73
          channel += track * 0.24
        }
      }
    }
    sample.groove = clamp(channel)
    sample.relief = sample.scar + depth * (lift - 0.56 * channel + 0.1 * (face - 0.5))
    sample.stain = stain
    sample.fleck = fleck
    if (belted) girdle(sample, noise, t, period(5), s, 0.7)
  }
}
