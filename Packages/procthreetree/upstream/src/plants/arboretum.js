import { arboretum } from './tree-records.js'
import { tree, crown } from './regions.js'
import { simple, spray, pinnate } from './profiles.js'

// Stem fraction, relative reach at five levels, arch, fork lift, main
// branch lift, bend, droop, density, forks and number of branch tiers.
// prettier-ignore
const habits={
 tower:[.99,[.75,.98,.96,.67,.21],.067,.65,.53,.16,.32,1.16,8],
 open:[.85,[.87,.98,.79,.7,.34],.07,.75,.46,.59,.42,.97,7],
 vase:[.72,[.77,.91,1,.83,.45],.15,1.28,.83,.41,.35,1.24,9],
 dome:[.78,[.91,1,.95,.72,.34],.13,1.1,.64,.47,.21,1.39,8],
 oval:[.94,[.66,.93,1,.73,.25],.097,.91,.67,.26,.17,1.32,8],
 broad:[.75,[1,.97,.85,.64,.27],.1,.93,.48,.53,.25,1.23,9],
 column:[.98,[.65,.87,1,.81,.27],.049,1.05,.85,.13,.12,1.46,7],
 low:[.66,[.96,1,.91,.72,.4],.098,1.32,.77,.75,.26,1.22,7],
 twisted:[.75,[.73,1,.83,.91,.28],.121,.93,.55,.94,.35,1.02,7],
 weeping:[.79,[.81,1,.95,.66,.45],.235,1.08,.78,.48,.83,1.32,9],
 umbrella:[.79,[1,.96,.76,.52,.25],.074,.81,.39,.46,.16,1.32,8],
 layered:[.94,[.99,.83,.97,.71,.31],.048,.62,.41,.24,.17,1.17,8,6],
 cone:[.99,[1,.82,.61,.32,.04],-.049,.42,.26,.074,.21,1.35,8,11],
 pyramid:[.985,[.78,.88,.7,.42,.1],.03,.62,.36,.12,.2,.92,6],
 spire:[1,[.9,1,.71,.41,.06],-.03,.33,.33,.045,.12,1.53,8,15],
 plume:[.97,[.82,1,.97,.69,.15],.062,.58,.42,.24,.34,1.22,8,8],
 windswept:[.84,[.91,.87,1,.67,.28],.08,.56,.41,.82,.18,1.02,7,5],
}
// Conifers grow one trunk with near-level boughs. The broadleaf forks of the
// same names would turn a pine into a vase. Only these habits differ.
// prettier-ignore
const coniferHabits={
 tower:[.97,[.74,.97,1,.72,.26],.02,.65,.3,.16,.32,1.16,8,8],
 open:[.92,[.72,.96,.92,.76,.42],.03,.72,.28,.45,.35,1.05,7,7],
 dome:[.87,[.9,1,.95,.76,.4],.09,.9,.42,.3,.21,1.5,9],
 low:[.84,[1,1,.93,.74,.42],.06,1,.31,.6,.26,1.3,8],
 mound:[.52,[1,.98,.86,.64,.34],-.06,1.1,.46,.5,.2,1.3,8],
 twisted:[.86,[.8,1,.86,.93,.46],.06,.8,.25,.8,.35,1.12,8,6],
 umbrella:[.92,[.62,.82,1,.97,.66],.02,.5,.25,.4,.16,1.32,8,5],
 layered:[.94,[.84,.8,1,.82,.48],.03,.45,.22,.3,.17,1.17,8,5],
 windswept:[.91,[.8,.86,1,.79,.45],.05,.6,.27,.6,.18,1.1,8,6],
}
const bladeDetails = {
  'Field Elm': { acuminate: 0.16 },
  'Siberian Elm': { acuminate: 0.21 },
  Durian: { acuminate: 0.42 },
  'Java Plum': { acuminate: 0.18 },
  'Malay Apple': { acuminate: 0.25 },
  'Hungarian Oak': { lobed: true, depth: 0.71, secondary: 0.055, petiole: 0.042 },
  'Pyrenean Oak': { lobed: true, depth: 0.68, secondary: 0.082, petiole: 0.105 },
  'Japanese Emperor Oak': { lobed: true, depth: 0.295, secondary: 0.024, petiole: 0.073 },
  'Pin Oak': { deepSinus: true, sweep: 0.084, petiole: 0.209 },
  'Scarlet Oak': { deepSinus: true, sweep: 0.12, petiole: 0.201 },
  'Shumard Oak': { deepSinus: true, sweep: 0.13, petiole: 0.173 },
  'Southern Red Oak': { deepSinus: true, sweep: 0.193, petiole: 0.132 },
  'California Black Oak': { deepSinus: true, sweep: 0.142, petiole: 0.168 },
  'Norway Maple': { palm: 'sugar', tooth: 0.003, petiole: 0.19 },
  'Vine Maple': { palm: 'rounded', tooth: 0.036, petiole: 0.18 },
  'Bigleaf Maple': { palm: 'sugar', tooth: 0.007, petiole: 0.207 },
  'Black Maple': { palm: 'rounded', tooth: 0.009, petiole: 0.184 },
  'Chalk Maple': { palm: 'sugar', tooth: 0.007, petiole: 0.18 },
  'Bigtooth Maple': { palm: 'sugar', tooth: 0.002, petiole: 0.196 },
  'Fullmoon Maple': { palm: 'rounded', tooth: 0.034, petiole: 0.182 },
  'Korean Maple': { palm: 'fine', tooth: 0.039, petiole: 0.164 },
  'Trident Maple': { palm: 'trident', tooth: 0, petiole: 0.13 },
  'Shantung Maple': { palm: 'broad', tooth: 0, petiole: 0.195 },
  'Cappadocian Maple': { palm: 'broad', tooth: 0, petiole: 0.174 },
  'Montpellier Maple': { palm: 'rounded', tooth: 0, petiole: 0.205 },
  'Himalayan Maple': { palm: 'broad', tooth: 0.003, petiole: 0.22 },
  'Japanese Red Maple': { palm: 'red', tooth: 0.026, petiole: 0.212 },
  'Heart-leaved Paper Birch': { pointedHeart: true, petiole: 0.085 },
  'Monarch Birch': { pointedHeart: true, petiole: 0.096 },
  'Japanese Cherry Birch': { pointedHeart: true, petiole: 0.081 },
  'Balsam Fir': { blunt: true, rise: 0.14 },
  'Grand Fir': { blunt: true, rise: 0.115 },
  'Noble Fir': { blunt: true, rise: 0.315 },
  'White Fir': { blunt: true, rise: 0.119 },
  'Nordmann Fir': { blunt: true, rise: 0.27 },
  'Korean Fir': { blunt: true, rise: 0.198 },
  'Florida Maple': { palm: 'rounded', tooth: 0.002, petiole: 0.191 },
  'Fremont Cottonwood': { petiole: 0.207 },
  'Black Willow': { bend: 0.251 },
  'White Ash': { slender: 0.277, tooth: 0.036 },
  'Green Ash': { slender: 0.322, tooth: 0.092 },
  'Black Ash': { slender: 0.327, tooth: 0.108 },
  'Pumpkin Ash': { slender: 0.32, tooth: 0.049 },
  Butternut: { slender: 0.354, tooth: 0.096, stagger: 0.035 },
  Pecan: { slender: 0.364, curve: 0.86, tooth: 0.109 },
  'Bitternut Hickory': { slender: 0.311, tooth: 0.112 },
  'Shellbark Hickory': { slender: 0.299, tooth: 0.105, terminalWidth: 0.215 },
  'Mockernut Hickory': { slender: 0.282, tooth: 0.094, terminalWidth: 0.218 },
  'Northern Catalpa': { pointedHeart: true, petiole: 0.18 },
  'Turkish Hazel': { pointedHeart: true },
  'Mountain Cabbage Tree': { width: 0.052 },
  'Swamp Paperbark': { width: 0.075, brush: true },
  'Narrow-leaved Paperbark': { width: 0.06, brush: true },
  'Wild Service Tree': { palm: 'broad', tooth: 0.032, petiole: 0.154 },
  'Service Tree': { slender: 0.351, tooth: 0.073 },
  'Large-leaved Lime': { pointedHeart: true, petiole: 0.154 },
  'Silver Lime': { pointedHeart: true, petiole: 0.163 },
  'Manna Ash': { slender: 0.297, tooth: 0.085 },
  'Narrow-leaved Ash': { slender: 0.265, tooth: 0.086, terminalWidth: 0.134 },
  'Judas Tree': { petiole: 0.193 },
  'Japanese Linden': { pointedHeart: true, petiole: 0.151 },
  'Japanese Pagoda Tree': { slender: 0.309, stagger: 0.064 },
  'Golden Rain Tree': { slender: 0.379, tooth: 0.212, stagger: 0.105 },
  'Empress Tree': { pointedHeart: true, petiole: 0.207 },
  'Dove Tree': { pointedHeart: true, petiole: 0.143 },
  'Chinese Sweetgum': { palm: 'star', spread: 1.49, tooth: 0.017, petiole: 0.174 },
  'Chinese Tallow Tree': { petiole: 0.22 },
  'Camphor Tree': { arcuate: true },
  'Chinese Toon': { slender: 0.315, tooth: 0.076, stagger: 0.04 },
  'Indian Laburnum': { slender: 0.369, stagger: 0.038 },
  'Indian Beech': { slender: 0.303, terminalWidth: 0.188 },
  Rambutan: { slender: 0.283, stagger: 0.089 },
  Lychee: { slender: 0.33, stagger: 0.14, curve: 0.32 },
  Longan: { slender: 0.277, stagger: 0.096, curve: 0.19 },
  Starfruit: { slender: 0.331, stagger: 0.27, terminalWidth: 0.211 },
  'White Sapote': { petiolule: 0.125, fingerWidth: 0.81 },
  'Sausage Tree': { slender: 0.363, tooth: 0.054 },
  'Natal Mahogany': { slender: 0.35, terminalWidth: 0.236 },
  'Shea Tree': { petiole: 0.267 },
  'African Locust Bean': { divided: true },
  Kiaat: { slender: 0.334, stagger: 0.221 },
  Pūriri: { petiolule: 0.111, fingerWidth: 0.94 },
  Kōwhai: { divided: true, equalPairs: true },
  'Brazilian Rosewood': { slender: 0.37, stagger: 0.314 },
  'Silky Oak': { divided: true, stagger: 0.48, lobedPinnae: true, rise: 0.151, curve: 0.75 },
}
// Small-leaved crowns mix single blades with leafy twigs on the same cards.
// The number is the twig length in blades; leaf sizes stay botanical.
const twigs = {
  'Kermes Oak': 5,
  'Southern Live Oak': 4.6,
  'Coast Live Oak': 5,
  'Canyon Live Oak': 4.6,
  'Portuguese Oak': 3,
  'Blue Oak': 3,
  'Coastal Tea Tree': 5.5,
  'Swamp Paperbark': 3.6,
  'Narrow-leaved Paperbark': 3.4,
  'Trident Maple': 2.6,
  'Korean Maple': 2.2,
  'Montpellier Maple': 3,
  'Water Birch': 3.2,
  'Gray Birch': 3.4,
  'Erman’s Birch': 2.6,
  'Dahurian Birch': 2.6,
  'Manchurian Birch': 2.6,
  'Honey Locust': 2.2,
  Tamarind: 2.6,
  'Silver Beech': 5.5,
  'Antarctic Beech': 4,
  'Roble Beech': 3,
  'Field Elm': 2.6,
  'Siberian Elm': 2.8,
  'Chinese Elm': 3,
  'Oriental Hackberry': 2.8,
  'Chilean Myrtle': 3.4,
}
const presetDetails = {
  'Kermes Oak': { leafSize: 0.088, density: 1.2, radius: 0.085, start: 0.04, spread: 0.62, branches: 22 },
  'Southern Live Oak': { leafSize: 0.098, density: 1.35, branches: 21 },
  'Coast Live Oak': { leafSize: 0.085, density: 1.35, branches: 21 },

  'Water Birch': { radius: 0.07, start: 0.05, bark: '#6e4a3d', density: 1.4 },
  'Grey Willow': { radius: 0.06, start: 0.04, spread: 0.55, density: 1.75, leaf: '#5f7a4a', tips: '#a9bd84' },
  'Silver Beech': { leafSize: 0.045, density: 1.5 },
  'American Holly': { spread: 0.36, start: 0.1, lift: 0.2, branches: 30, density: 0.7, forks: 5, irregularity: 0.15 },
  'Turkish Hazel': { spread: 0.4, irregularity: 0.15 },
  Mangosteen: { spread: 0.4, irregularity: 0.15 },
  'Italian Alder': { spread: 0.37, start: 0.17, irregularity: 0.15 },
  'White Beam': { underside: '#e9f4e6', undersideMix: 0.8 },
  'Queensland Kauri': { start: 0.4, spread: 0.26, branches: 26 },
  'Swamp Paperbark': { radius: 0.075, start: 0.05, spread: 0.45, leaf: '#55754a' },
  'Mountain Cabbage Tree': {
    radius: 0.17, branches: 1, leafSize: 0.8, density: 1.1, shape: 'sword', droop: 0.42, leaf: '#4c6f3c', tips: '#9fae63',
  },
  'Canyon Live Oak': { leafSize: 0.066, density: 1.8 },
  'Siberian Elm': { margin: 'serrate', toothDepth: 0.042 },
  Durian: { leafRoughness: 0.31, underside: '#b98d4e', undersideMix: 0.36, leaf: '#456f33' },
  'Java Plum': { venation: 'marginal', leafRoughness: 0.31 },
  'Malay Apple': { venation: 'marginal', irregularity: 0.2, density: 0.85, leaf: '#417a37', tips: '#a9c465' },
  'Honey Locust': { density: 0.37, irregularity: 0.9, droop: 0.05 },
  'Gray Birch': { density: 0.7, lift: 0.38, irregularity: 0.15, start: 0.13, spread: 0.28, branches: 24 },
  'Hungarian Oak': { grooveScale: 0.89, grooveDepth: 1.24 },
  'Pyrenean Oak': { grooveScale: 0.78, grooveDepth: 1.36 },
  'Shortleaf Pine': { grooveScale: 1.14, grooveDepth: 0.88 },
  Tōtara: { start: 0.1, branches: 25, lift: 0.18 },
  'Korean Fir': { organColour: '#6b628c', organSize: 0.32, organDensity: 0.03 },
  'Knobcone Pine': { organSize: 0.42, organDensity: 0.05 },
  'Mountain Pine': { start: 0.03, branches: 19, radius: 0.12, spread: 0.62 },
  'Red Spruce': { grooveScale: 0.79, grooveDepth: 0.94 },
  'Black Ash': { grooveScale: 0.69, grooveDepth: 0.71 },
  'Red Snakebark Maple': { lichen: 0.04, weathering: 0.08 },
  'Shellbark Hickory': { grooveScale: 1.23, grooveDepth: 1.26, lichen: 0.1, weathering: 0.36, peelLift: 1 },
  Hackberry: { lichen: 0.09, weathering: 0.33 },
  'Yellow Birch': { lichen: 0.07, peelLift: 0.8 },
  'Dahurian Birch': { lichen: 0.05, peelLift: 1.1 },
  'Manchurian Birch': { lichen: 0.05 },
  'Sweet Birch': { lichen: 0.08 },
}

// Outlines that depart from the shared habit. Stems count the slender trunks
// of a shrub or thicket; dome sets how closely limbs follow a rounded shell.
const crownDetails = {
  'Kermes Oak': { stems: 7, dome: 1 },
  'Coast Live Oak': { dome: 1 },
  'Southern Live Oak': { dome: 1 },

  'Swamp Paperbark': { stem: 0.8, stems: 6, dome: 0.6 },
  'Water Birch': { stems: 6, dome: 0.6 },
  'Grey Willow': { stems: 7, dome: 1 },
  'Honey Locust': { dome: 0.2 },
  'Gray Birch': { widths: [1, 0.9, 0.66, 0.4, 0.14], dome: 0, pointed: true },
  'Chinese Sweetgum': { dome: 0.4 },
  'White Beam': { dome: 1 },
  Lychee: { dome: 1 },
  Longan: { dome: 1 },
  Tamarind: { dome: 1 },
  'Queensland Kauri': { stem: 0.97, dome: 0.9 },
  'Mountain Cabbage Tree': { stem: 0.7, tuft: 118 },
}
// Broad-leaved pyramids are continuous, without the shelves of a conifer.
const pyramids = new Set(['American Holly', 'Turkish Hazel', 'Mangosteen', 'Malay Apple', 'Italian Alder'])
const conifers = new Set(['needle', 'pine', 'scale', 'cedar'])
const smooth = new Set(['fine', 'smooth', 'satin', 'spotted', 'scribbly', 'lenticel', 'lace'])
function leafProfile(form, w, n, m) {
  switch (form) {
    case 'maple':
    case 'star':
      return [form, { width: w, lobes: n, depth: m / 100, tooth: 0.023 }]
    case 'rounded':
    case 'pointedOak':
      return ['oak', { width: w, lobes: n, depth: m / 100, pointed: form === 'pointedOak', ribs: n }]
    case 'pine':
    case 'needle':
    case 'cedar':
      return [
        form === 'pine' ? 'pine' : 'needle',
        spray(w, n, form === 'pine' ? 0.55 - w * 0.23 : form === 'cedar' ? 0.3 : 0.14 + w * 0.28, m),
      ]
    case 'scale':
      return ['scale', { width: w, scales: true, rows: n, rise: m / 100 }]
    case 'compound':
    case 'even':
    case 'twice':
      return ['compound', pinnate(w, n, m, form === 'compound')]
    case 'palmate':
      return ['palmate', { width: w, fingers: n, fingerWidth: m / 100 }]
    case 'gum':
      return ['lance', simple(w, 'lance', n, 0, m / 100)]
    case 'strap':
    case 'lance':
      return ['lance', simple(w, form, n, m, 0.067)]
    case 'tulip':
      return ['tulip', { width: w, ribs: n }]
    case 'round':
      return ['round', simple(w, 'round', n, m)]
    default:
      return ['oval', simple(w, form, n, m)]
  }
}
export const arboretumRows = [],
  arboretumPresets = {},
  arboretumCrowns = {},
  arboretumLeaves = {}
for (const [index, row] of arboretum.entries()) {
  const [
    name,
    latin,
    region,
    habitat,
    habit,
    height,
    radius,
    start,
    spread,
    branches,
    bark,
    tint,
    form,
    width,
    n,
    m,
    size,
    leaf,
    features,
  ] = row
  const conifer = conifers.has(form)
  const pyramid = pyramids.has(name)
  const domed = conifer && !!coniferHabits[habit] && habit !== 'tower'
  const [stem, widths, arch, forkLift, lift, bend, droop, density, forks, tiers] =
    (conifer && coniferHabits[name === 'Mountain Pine' ? 'mound' : habit]) || habits[pyramid ? 'pyramid' : habit]
  const [shape, profile] = leafProfile(form, width / 1000, n, m)
  Object.assign(profile, bladeDetails[name])
  if (twigs[name]) profile.twigs = twigs[name]
  const spire = ['cone', 'spire', 'plume'].includes(habit) && !pyramid
  const flowering = features.split(' ').includes('flowering')
  const extra = { ...presetDetails[name] }
  if (form === 'gum') Object.assign(extra, { venation: 'marginal', leafTwist: 0.29 })
  // Both faces of a needle spray are alike. The bloom only pales the blue.
  if (features.includes('silver'))
    Object.assign(
      extra,
      conifer
        ? { underside: '#b4d2c6', undersideMix: 0.16 }
        : { underside: '#e5eadc', undersideMix: 0.51 },
    )
  if (features.includes('glossy')) extra.leafRoughness = 0.31
  if (features.includes('opposite')) extra.arrangement = 'opposite'
  if (features.includes('peeling')) extra.peelAmount = 0.71
  if (features.includes('pendant')) extra.leafCurl = 0.16
  if (features.includes('rough-base'))
    Object.assign(extra, { barkTransition: 0.27, youngBark: '#e6dac4' })
  if (features.includes('serrated')) extra.margin = 'serrate'
  if (features.includes('spiny')) Object.assign(extra, { margin: 'spiny', toothDepth: 0.18 })
  if (features.includes('cone-bearing'))
    Object.assign(extra, { organ: 'cone', organDensity: 0.018, organSize: 0.63, organColour: '#835733' })
  if (flowering) {
    const tones = {
      yellow: '#f7c538',
      pink: '#f5a3b8',
      red: '#d74025',
      orange: '#f68927',
      purple: '#ad79ce',
    }
    const tone = features.split(' ').find((tag) => tones[tag])
    Object.assign(extra, {
      organ: 'flower',
      organDensity: features.includes('showy') ? 0.22 : 0.074,
      organSize: features.includes('showy') ? 0.87 : 0.43,
      organColour: tones[tone] ?? '#fff5de',
    })
  }
  const traits = features + ' ' + habit
  const relief = smooth.has(bark)
    ? 0.61
    : ['cork', 'ironbark', 'block'].includes(bark)
      ? 1.81
      : bark === 'paper'
        ? 0.73
        : 1.31
  // Crown taper depends on clearance and girth rather than the random seed.
  const reach = widths.map(
    (w, i) => w * (1 + (i - 2) * (0.003 * (start - 26) - 0.04 * (radius / height - 2))),
  )
  arboretumCrowns[name] = {
    ...crown(stem, reach, arch, forkLift, spire, tiers),
    ...(domed ? { domed: true } : {}),
    ...(pyramid ? { dome: 0 } : {}),
    ...crownDetails[name],
  }
  arboretumLeaves[name] = profile
  arboretumRows.push([
    name,
    latin,
    conifer ? 'Conifer' : flowering ? 'Flowering' : 'Broadleaf',
    region,
    habitat,
    traits,
  ])
  const tips = features.includes('silver')
    ? conifer
      ? '#90ba9f'
      : '#c3d4ba'
    : features.includes('bronze')
      ? '#a99a52'
      : conifer
        ? '#8bb46a'
        : features.includes('evergreen')
          ? '#9eb85e'
          : '#bfd765'
  // Needle and narrow strap cards have less projected area than a broad
  // blade. Dense, short shoots need a second tier of fans to close the crown.
  const narrow = width < 170 && size <= 23 && !conifer
  const short = conifer && size <= 21
  const fill = short || narrow
  if (features.includes('cone-bearing')) Object.assign(extra, presetDetails[name])
  const recipe = tree(
    101421 + index * 131,
    [
      height,
      radius / 100,
      start / 100,
      spread / 100,
      lift,
      branches,
      fill ? Math.min(10, forks + 1) : forks,
      bend,
      0.27 + bend * 0.67,
      droop,
    ],
    [
      shape,
      (size + (short ? 4 : narrow ? 5 : 0)) / 100,
      fill ? Math.min(1.73, density * 1.23) : density,
      leaf,
      tips,
    ],
    [
      bark,
      tint,
      relief,
      Math.min(1.55, 0.54 + radius / 84),
      habitat.includes('dry') ? 0.12 : habitat.includes('rainforest') ? 0.48 : 0.26,
    ],
  )
  if (pyramids.has(name)) recipe.leafSize = Math.round(recipe.leafSize * 1160) / 1000
  // A twig card spans about twice the old blade, whatever the leaf size.
  if (twigs[name]) recipe.leafSize = Math.round((recipe.leafSize * 2150) / twigs[name]) / 1000
  arboretumPresets[name] = { ...recipe, ...extra }
}
