import { evergreenBark } from './plants/evergreen-bark.js'
import { treeFernBark } from './plants/countries/new-zealand/tree-ferns.js'
import { gumSkin, shedBark } from './plants/gum-bark.js'
import { caneBark, flakeBark, relatedBark, sheetBark, sheetSkin } from './plants/sheet-bark.js'
import { structure } from './bark-patterns.js'
import { random } from './rules.js'

const { abs, floor, max, min } = Math
const clamp = (x) => max(0, min(1, x))
function smooth(x) {
  x = clamp(x)
  return x * x * (3 - 2 * x)
}

// Sparse healed branch sockets. Each scar fits inside its own cell, so the
// outward bend in the fibres and the raised rim both tile without seams.
function sockets(noise, amount) {
  const sites = []
  for (let j = 0; j < 3; j++)
    for (let i = 0; i < 4; i++) {
      const rand = (k) => noise((i + k * 5) / 89, (j + k * 7) / 67, 89, 67)
      const radius = (0.38 + 0.62 * rand(4)) * smooth((amount - rand(1)) * 6)
      sites.push({
        x: 0.36 + rand(2) * 0.28,
        y: 0.38 + rand(3) * 0.24,
        size: radius,
        slant: (rand(5) - 0.5) * 0.7,
        stretch: 0.81 + rand(6) * 0.34,
      })
    }
  return sites
}

// Several surfaces have species-specific grain, scars and colour patterns.
// Keep their identity local to bark generation, independent of the host crown.
export function barkSettings(p) {
  return p.barkSource && p.barkSource !== 'native' ? { ...p, species: p.barkSource } : relatedBark(p)
}

// Evaluate the same periodic ridge field in trunk space and texture space.
// Reuse one sample per generator to avoid allocating objects for every texel.
export function barkField(type, { noise, cells }, scars, settings = {}) {
  const scale = settings.grooveScale ?? 1
  const period = (n) => max(2, Math.round(n / scale))
  const skin = gumSkin(type, settings.species)
  const special = shedBark(skin, { noise }, settings) ?? treeFernBark(type, settings, noise) ?? evergreenBark(type, settings, { noise, cells })
  const shedding =
    special ?? sheetBark(type, { noise }, settings) ?? flakeBark(type, { noise, cells }, settings) ??
    caneBark(type, { noise }, settings)
  const sculpt = shedding ?? structure(type, { noise, cells }, settings)
  // Persistent thorn bases stand proud of the surrounding cork. Jitter each
  // centre inside its cell so even the raised outer collar tiles seamlessly.
  const spines = type === 'fine' && settings.species === 'Sandbox Tree'
  const knobs = spines ? 13 : type === 'cork' && {
    'Knob Thorn': 5,
    'Small Knobwood': 7,
    'Sacred Coral Tree': 9,
  }[settings.species]
  const bases = knobs && Array.from({ length: knobs * knobs }, (_, index) => {
    const rand = (k) => noise(index / 97, k / 59, 97, 59)
    const size = rand(1) < 0.3 ? 0 : 0.105 + 0.143 * rand(2)
    const pad = 1.23 * size
    return { x: pad + (1 - 2 * pad) * rand(3), y: pad + (1 - 2 * pad) * rand(4), size }
  })
  const sample = {}
  const aspen = type === 'lenticel' && settings.species === 'Quaking Aspen'
  const sites = scars && type !== 'ringed' ? sockets(noise, scars) : null
  const plate = type === 'plate'
  return (u, v) => {
    const drift = noise(u, v, 5, 3) - 0.5
    const grain = noise(u, v, 15, 8) - 0.5
    const chip = noise(u, v, 47, 31) - 0.5
    const grit = noise(u, v, 133, 119) - 0.5
    let x = u + 0.061 * drift + 0.024 * grain + 0.009 * chip + 0.003 * grit
    x += ((settings.grainLean ?? 0) * Math.sin(2 * Math.PI * v)) / 6.283185
    let y = v + 0.058 * grain + 0.016 * chip + 0.005 * grit
    let wound = 0,
      rim = 0,
      rings = 0,
      core = 0
    if (sites) {
      const sx = (u - floor(u)) * (aspen ? 2 : 4),
        sy = (v - floor(v)) * 3
      const site = sites[floor(sy) * 4 + floor(sx)]
      if (site.size > 0) {
        const dy = (sy - floor(sy) - site.y) / site.size
        const dx = (sx - floor(sx) - site.x) / site.size + dy * site.slant
        // Healed aspen branch bases leave a horizontal eye with tapered ends.
        const d2 = aspen
          ? (0.94 * abs(dx) + 1.24 * abs(dy + 0.57 * dx * dx)) ** 2
          : 1.44 * dx * dx + site.stretch * dy * dy
        if (d2 < 0.105) {
          const bend = 1 - smooth(d2 / 0.105)
          x -= dx * bend * site.size * 0.188
          y += dy * bend * site.size * 0.054
          const d = max(0, Math.sqrt(d2) * 7.6 + chip * (skin ? 0.76 : 0.29) + grit * 0.17)
          core = 1 - smooth((d - 0.27) * 2.6)
          wound = 1 - smooth(abs(d - 0.53) * 6)
          rim = (1 - smooth(abs(d - 0.86) * 2.75)) * (0.91 + grain)
          rings = Math.sin(d * 30 + 1.9 * grit) * (1 - smooth(d * 0.74))
          if (skin) {
            const healed = bend * (0.32 + grain * 0.32 + chip * 0.25)
            core *= healed
            wound *= healed
            rim *= healed * 0.52
            rings *= healed * 0.16
          }
        }
      }
    }
    const face = noise(x, y, period(plate ? 11 : 24), period(plate ? 12 : 5))
    sample.x = x
    sample.y = y
    sample.edge = 1
    sample.face = face
    sample.drift = drift
    sample.grain = grain
    sample.chip = chip
    sample.grit = grit
    sample.wound = wound
    sample.core = core
    sample.rings = rings
    sample.collar = rim
    sample.scar = 0.41 * rim - 0.39 * wound - 0.32 * core
    sample.groove = 0
    sample.relief = sample.scar
    sample.tint = null
    sculpt(sample, u, v)
    if (knobs) {
      const a = (u + drift * 0.084 + chip * 0.006) * knobs
      const b = (v + grain * 0.047) * knobs
      const col = floor(a) - knobs * floor(a / knobs)
      const row = floor(b) - knobs * floor(b / knobs)
      const site = bases[row * knobs + col]
      if (site.size > 0) {
        const d = Math.hypot(a - floor(a) - site.x, b - floor(b) - site.y) / site.size
        const boss = max(0, 1 - d)
        const collar = 1 - smooth(abs(d - 0.87) * 5)
        const rim = 1 - smooth(abs(d - 1.02) * 5)
        const cover = smooth(boss * 4)
        sample.relief = sample.relief * (1 - cover) + 0.91 * boss + 0.17 * collar
        sample.groove = max(sample.groove * (1 - cover), 0.86 * rim)
        sample.stain += 0.21 * collar - (spines ? 0.62 : 0.36) * smooth((boss - (spines ? 0.05 : 0.66)) * 4)
      }
    }
    return sample
  }
}

export function paintBark(p, field, tint, { albedo, orm, height, n }) {
  p = barkSettings(p)
  const { noise } = field
  const type = p.barkType
  const sample = barkField(type, field, p.scars, p)
  const skin = gumSkin(type, p.species)
  const sheet = sheetSkin(type, p.species)
  const snakebark = type === 'fibrous' && p.species === 'Red Snakebark Maple'
  const cherry = type === 'plate' && p.species === 'Black Cherry'
  const aleppo = type === 'plate' && p.species === 'Aleppo Pine'
  const dogwood =
    (type === 'satin' && p.species === 'Red Osier Dogwood') ||
    (type === 'smooth' && p.species === 'Common Dogwood')
  const willow =
    (type === 'smooth' && ['Purple Willow', 'Creeping Willow'].includes(p.species)) ||
    (type === 'fine' && p.species === 'Pussy Willow')
  const ninebark = type === 'paper' && p.species === 'Common Ninebark'
  const fineSkin =
    snakebark ||
    sheet ||
    type === 'mottled' ||
    ['smooth', 'satin', 'lenticel', 'lace', 'spotted', 'scribbly'].includes(type) ||
    (type === 'paper' &&
      ['Silver Birch', 'Paper Birch', 'Mountain Birch', 'River Birch'].includes(p.species)) ||
    (type === 'scroll' && p.species === 'Himalayan Birch')
  const randomGrain = random(p.seed)
  const weather = p.weathering
  const juvenile = 1 - smooth(p.barkDevelopment ?? 1)
  // Channel multipliers keep the chosen bark tint editable across peel stages.
  // Fresh green skin turns blue, purple, orange and maroon as it ages.
  const layers = [
    [0.79, 1.03, 0.66],
    [0.55, 0.82, 0.6],
    [0.55, 0.74, 1.13],
    [0.78, 0.63, 0.98],
    [1.36, 0.77, 0.47],
    [0.82, 0.48, 0.56],
  ]
  for (let j = 0, i = 0; j < n; j++)
    for (let k = 0; k < n; k++, i++) {
      const u = (k + 0.5) / n,
        v = (j + 0.5) / n
      const {
        x,
        y,
        edge,
        drift,
        grain,
        chip,
        grit,
        groove,
        relief,
        stain,
        fleck: underLayer,
        scar: socket,
        core,
        collar,
        rings,
        wound,
        tint: tones,
        ink = 0,
        peelRoughness = 0,
      } = sample(u, v)
      const dust = randomGrain() - 0.5
      const fibre = noise(x, y, 98, 18) - 0.5
      const thread = noise(x + 0.002 * grit, y, 237, 48) - 0.5
      const flake = noise(x, y, 86, 93) - 0.5
      const pore = noise(x, y, 213, 237) - 0.5
      const streak = noise(x, y, 42, 7) - 0.5
      const mottling = noise(u, v, 7, 10) - 0.5
      let h,
        value,
        exposed = 0,
        cavity,
        layerTint,
        ash = 0
      if (skin) {
        // Pale new skin, grey older sheets and warm intermediate streaks.
        const warm = skin.warm * (1 - underLayer)
        const cool = skin.cool * smooth(underLayer)
        layerTint = [1 + warm - cool * 0.54, 1 - 0.4 * warm, 1 - warm + cool]
        if (ink) layerTint = [layerTint[0] * (1 - 0.1 * ink), layerTint[1] * (1 - 0.38 * ink), layerTint[2] * (1 - 0.56 * ink)]
        h = 0.48 + relief - socket + 0.016 * fibre + 0.019 * streak + 0.017 * pore
        cavity = groove * 0.57
        exposed = 0.09 + 0.24 * groove
        value =
          (skin.style === 'powder' ? 0.952 : 0.987) +
          stain +
          0.11 * drift +
          0.061 * grain +
          0.052 * streak +
          0.033 * chip
      } else if (stain !== undefined) {
        const roughness = fineSkin ? 0.24 : 1
        const fissure = smooth((groove - 0.36) * 2.4)
        const fibres =
          (0.21 * fibre + (type === 'stringybark' ? 0.21 : 0.16) * thread + 0.1 * streak) * roughness
        h = 0.46 + relief - socket + fibres + 0.07 * pore - 0.12 * fissure
        cavity = clamp(0.51 * groove + 0.39 * fissure + 0.1 * roughness * flake)
        exposed = clamp(0.48 * groove + 0.72 * underLayer + 0.11 * grain)
        ash =
          clamp(0.21 + 0.29 * grain + 0.27 * drift - 0.51 * cavity) * (type === 'ironbark' ? 0.2 : tones ? 0.22 : fineSkin ? 0.45 : 0.74)
        value =
          0.94 +
          stain +
          0.16 * grain +
          0.11 * drift +
          fibres +
          0.11 * flake +
          0.12 * chip +
          0.32 * relief
        if (tones) layerTint = tones
        if (type === 'smooth' && p.species === 'Quiver Tree')
          layerTint = [1.02, 0.88 + 0.21 * underLayer, 0.74 + 0.52 * underLayer]
        if (type === 'fibrous' && p.species === 'English Yew')
          layerTint = [1.08 - 0.24 * underLayer, 0.96 + 0.14 * underLayer, 0.91 + 0.24 * underLayer]
        if (type === 'paper' && p.species === 'River Birch')
          layerTint = [0.95 - 0.09 * underLayer, 1.18 - 0.38 * underLayer, 1.43 - 0.61 * underLayer]
        if (type === 'lace' || type === 'spotted')
          layerTint = tones ?? [0.98 + 0.13 * underLayer, 1, 0.98 - 0.22 * underLayer]
        if (type === 'satin' && p.species === 'Tibetan Cherry')
          layerTint = [1, 0.92 + 0.75 * underLayer, 0.89 + 0.93 * underLayer]
        if (type === 'satin' && p.species === 'Striped Maple')
          layerTint = [1, 1 - 0.09 * underLayer, 1 + 0.65 * underLayer]
        if (snakebark) {
          const rust = smooth((chip + 0.32 * grit - 0.36) * 8)
          layerTint = [
            1 + 0.09 * rust,
            1,
            1 + 0.55 * underLayer - 0.07 * rust,
          ]
        }
      } else if (type === 'paper') {
        // Dark horizontal lenticels and torn edges in overlapping pale sheets.
        const yy = v + 0.022 * drift + 0.008 * grain + 0.002 * grit
        const slit = smooth(
          (noise(u + 0.01 * chip, yy, 22, 173) + 0.1 * dust + 0.16 * flake - 0.735) * 7,
        )
        const peel = noise(x, yy, 9, 18) + 0.31 * chip + 0.21 * grit + 0.14 * pore
        const scar = smooth((peel - 0.71) * 11)
        const crease = noise(u, yy + 0.002 * pore, 7, 89)
        const strip = smooth((crease + chip * 0.24 - 0.72) * 12)
        const curl = (1 - smooth(abs(crease - 0.77) * 19)) * smooth(0.47 + grain + chip)
        const lip = 1 - smooth(abs(peel - 0.69) * 22)
        h =
          0.48 +
          0.14 * grain -
          0.31 * slit -
          0.4 * scar +
          0.19 * lip +
          0.055 * fibre +
          0.17 * curl -
          0.11 * strip
        cavity = clamp(0.88 * scar + 0.63 * slit + 0.24 * strip)
        exposed = 0.52 * scar + 0.24 * slit + 0.18 * strip
        value = 1.01 + 0.26 * drift + 0.13 * chip + 0.17 * lip - 0.19 * scar + 0.19 * curl
      } else if (type === 'rainbow') {
        // Strips peel one after another, each from its own part of the stem.
        // Every strip is long, tapers at both ends and covers the ones before.
        let top = 0, near = 1
        for (let s = 1; s < 6; s++) {
          const strip =
            0.46 * noise(x + 0.171 * s, y + 0.37 * s, 9, 2) +
            0.54 * noise(x + 0.31 * s, y + 0.23 * s, 27, 2) +
            0.13 * streak + 0.09 * fibre + 0.02 * flake
          const past = strip - 0.585 - 0.012 * s
          if (past > 0) { top = s; near = past } else near = min(near, -past)
        }
        layerTint = layers[top]
        const edge = 1 - smooth(near * 34)
        h = 0.57 - 0.021 * top + 0.08 * edge + 0.05 * fibre + 0.03 * thread
        cavity = 0.13 * edge
        exposed = 0
        value = 0.99 + 0.2 * drift + 0.16 * grain + 0.42 * streak + 0.2 * fibre
      } else if (type === 'ringed') {
        const ring =
          v * 13 +
          0.23 * Math.sin(v * 12 * Math.PI) +
          0.11 * Math.sin(v * 4 * Math.PI) +
          0.26 * drift +
          0.13 * grain +
          0.075 * chip +
          0.035 * grit
        const seam = ring - floor(ring)
        const scar = 1 - smooth(seam * 4.7)
        const tear = smooth((fibre + thread * 0.35 + 0.24 * chip - 0.27) * 8)
        h = 0.32 + 0.29 * seam - 0.37 * scar + 0.18 * fibre - 0.14 * tear
        cavity = 0.68 * scar + 0.24 * tear
        exposed = 0.39 * tear + 0.28 * scar
        value = 0.79 + 0.36 * seam + 0.31 * grain + 0.18 * thread + 0.26 * fibre + 0.24 * flake
      } else {
        const line = (1 - smooth(abs(fibre + 0.05 * thread) * 14)) * smooth(2 * chip + 0.57)
        const scar = smooth((noise(x, y, 14, 92) + 0.12 * grit - 0.77) * 7)
        h =
          0.44 + 0.16 * grain + 0.19 * streak + 0.09 * fibre + 0.09 * thread - 0.17 * line - 0.14 * scar
        cavity = 0.34 * line + 0.23 * scar
        ash = 0.31 + 0.43 * drift
        value = 0.97 + 0.36 * drift + 0.2 * chip + 0.19 * grain + 0.18 * streak + 0.12 * flake
      }
      h += socket
      // Short chips follow the grain. Pores break through the dried outer scales.
      const fleck = noise(x * 2, y * 2, 223, 177) - 0.5
      const hair = noise((x + 0.0016 * pore) * 3, y, 227, 109) - 0.5
      const fine = 0.41 * fleck + 0.29 * hair + 0.3 * dust
      const pit = smooth((pore + 0.63 * fine + 0.22 * grit - 0.33) * 10)
      const crack =
        (1 - smooth(abs(thread + 0.46 * hair + 0.14 * dust) * 10)) * smooth((grain + fibre + 0.32) * 2)
      const worn = smooth(0.48 + 0.74 * mottling + 1.1 * chip + 0.97 * streak + 0.61 * fine)
      const scuff = smooth((flake + 0.6 * pore + 0.62 * grit + fine * 0.62 - 0.31) * 10) * worn
      const splinters =
        0.36 * hair + 0.28 * fleck + 0.18 * dust - 0.27 * crack - 0.39 * pit + 0.28 * scuff
      const mask = ['smooth', 'lenticel', 'satin', 'spotted', 'scribbly', 'mottled'].includes(type) || sheet
        ? 0.25
        : type === 'paper'
          ? 0.45
          : type === 'fine'
            ? 0.6
            : 1
      const weathered = mask * (0.48 + 0.54 * worn) * (1 - 0.55 * cavity)
      h += (0.26 * splinters + 0.11 * scuff) * weathered + 0.09 * rings
      value += (splinters + 0.13 * scuff) * weathered + 0.13 * rings + 0.17 * collar - 0.21 * core
      cavity = clamp(cavity + 0.42 * wound + 0.34 * core + 0.18 * pit * mask)
      exposed = clamp(exposed + 0.24 * scuff + 0.46 * core + 0.19 * collar)
      if (juvenile) {
        // Fine longitudinal fibres and small horizontal lenticels beneath
        // the outer plates. Fade colour, relief and occlusion together.
        const lenticel = smooth((noise(u, v, 24, 180) + 0.08 * grit - 0.73) * 8)
        const skin = 0.46 + 0.11 * grain + 0.07 * streak + 0.045 * hair + 0.057 * lenticel
        const mix = juvenile * (type === 'ringed' ? 0.42 : 0.92)
        h += (skin - h) * mix
        value += (0.88 + 0.23 * drift + 0.26 * grain + 0.24 * lenticel - value) * mix
        cavity *= 1 - mix
        exposed *= 1 - mix
        ash *= 1 - mix
      }
      if (aleppo && juvenile < 1) {
        // Bleached outer plates split to expose rusty inner bark. Use the
        // same periodic coordinates for colour, occlusion and relief.
        const fissure = field.cells(x + 0.014 * streak, y + 0.012 * grain, 11, 5)
        const broken = smooth((0.104 + 0.071 * chip + 0.087 * grit - fissure) * 15)
        const skin = smooth(0.68 + 1.9 * mottling + 1.2 * fibre + 0.73 * flake - 1.27 * broken)
        const mature = 1 - juvenile
        h += (0.12 * skin - 0.22 * broken) * mature * (p.grooveDepth ?? 1)
        cavity = max(cavity, 0.69 * broken * mature)
        ash += 0.42 * skin * mature
        exposed += 0.89 * (1 - skin) * mature
      }
      // Pale crust around smaller islands of green growth. Their broken margins
      // are raised, with pores and cracks surviving in the exposed centre.
      const island = 0.61 * noise(u, v, 11, 13) + 0.24 * noise(u, v, 34, 39) + 0.15 * noise(u, v, 71, 85)
      const border = island + 0.14 * grit + 0.11 * fine + 0.05 * pore - (0.83 - p.lichen * 0.39)
      const spread = min(1, p.lichen * 4) * (1 - 0.78 * cavity)
      const colony = smooth(border * 28) * spread
      const margin = (1 - smooth(abs(border - 0.022) * 29)) * spread
      const chalk = clamp(0.41 + 0.9 * flake + 0.42 * pore + 0.6 * mottling + 0.43 * margin + 0.7 * fine)
      const texture = 0.115 * grit + 0.16 * pore + 0.09 * dust + 0.09 * flake
      const faded =
        weather * smooth(0.56 + 1.4 * drift + 0.85 * mottling + 0.66 * thread - 0.61 * cavity)
      const tone = (value + texture + 0.21 * ash + 0.17 * faded) * (1 - cavity * 0.58)
      const warmth = 0.19 * exposed - 0.115 * ash - 0.21 * faded
      let contrast = cherry ? 0.44 + 0.83 * smooth(edge * 5) : 1
      if (ninebark) {
        const peel = field.cells(x + 0.008 * thread, y, 13, 1)
        contrast = 0.57 + 0.45 * smooth(peel * 9) + 0.49 * Math.exp(-abs(peel - 0.105) * 52)
      }
      // Small, pale lenticels interrupt the coloured skin of young stems.
      let lenticels = 0
      if (dogwood || willow) {
        const pore = noise(u + 0.008 * chip, v, dogwood ? 26 : 39, dogwood ? 48 : 64)
        lenticels = smooth((pore + 0.047 * grit - 0.824) * 13) * (dogwood ? 0.84 : 0.48)
        h += 0.14 * lenticels
        value += 0.24 * streak + 0.21 * drift
        if (willow) exposed += 0.43 * smooth(0.51 + 1.6 * grain + drift)
      }
      const index = i * 4
      for (let c = 0; c < 3; c++) {
        const base = tint[c] * (1 + (1 - c) * warmth) * (layerTint ? layerTint[c] : 1)
        const lichen = (c === 0 ? 0.28 : c === 1 ? 0.34 : 0.18) + 0.43 * chalk
        const crust = (c === 2 ? 0.625 : 0.71) + 0.13 * fine
        const colour = tone * base * (1 - 0.89 * colony) + 0.89 * colony * (lichen + texture)
        const surface = (colour + (crust - colour) * margin * 0.76) * contrast
        albedo[index + c] = 255 * (surface + lenticels * (0.89 - 0.074 * c - surface))
      }
      albedo[index + 3] = 255
      const elevation = h + 0.14 * texture + 0.084 * margin + 0.138 * colony
      height[i] = elevation * p.ridges
      orm[index] = 255 * clamp(0.99 - 0.39 * cavity + 0.05 * grit)
      orm[index + 1] =
        255 *
        clamp(
          p.roughness +
            peelRoughness +
            0.16 * cavity -
            0.19 * exposed +
            0.13 * ash +
            texture +
            0.12 * fine -
            0.12 * colony,
        )
      // The fourth byte is free in the packed occlusion/roughness/metallic map.
      orm[index + 3] = 255 * clamp(0.23 + 0.61 * elevation)
    }
}
