// The leader height is a fraction of overall height. Reach is the fraction
// of the crown radius occupied by the scaffold before the lateral branches.
// Drop separates the outer leaders from the highest one. A mallee forks at
// the rootstock, even when the first leafy branches are well above it.
const form = (arms, height, reach, drop, bend, options) => ({
  arms,
  height,
  reach,
  drop,
  bend,
  ...options,
})
const woodland = form(4, 0.78, 0.49, 0.23, 0.8)
const forest = form(3, 0.825, 0.42, 0.21, 0.39)
const tall = form(3, 0.865, 0.38, 0.175, 0.24)
const spreading = form(5, 0.73, 0.55, 0.21, 1)
const crooked = form(4, 0.72, 0.5, 0.24, 1.19)
const dense = form(5, 0.74, 0.43, 0.22, 0.55, { fill: true })
const thicket = form(5, 0.71, 0.42, 0.18, 0.68, { basal: true, fill: true })

// The crown follows the host. The orientation of a gum leaf follows its
// foliage source so grafting branches or leaves remains independent.
// Adult blade lengths are typical values in metres, independent of tree height.
const g = (crown, adultLength) => ({ ...crown, adultLength })
export const eucalypts = {
  'River Red Gum': g(form(5, 0.78, 0.64, 0.28, 0.94), 0.19),
  'Snow Gum': g(form(3, 0.69, 0.46, 0.14, 1.26, { basal: true }), 0.15),
  Jarrah: g(forest, 0.13),
  'Yellow Box': g(woodland, 0.11),
  'Blakely’s Red Gum': g(woodland, 0.15),
  'Sydney Red Gum': g(crooked, 0.15),
  'Mountain Ash Eucalypt': g(tall, 0.17),
  'Ghost Gum': g(form(3, 0.79, 0.51, 0.21, 0.66), 0.12),
  'Red Mallee': g(form(7, 0.69, 0.72, 0.25, 0.66, { basal: true }), 0.1),
  'Tasmanian Blue Gum': g(forest, 0.24),
  'Mugga Ironbark': g(woodland, 0.12),
  'Red Stringybark': g(forest, 0.13),
  'Scribbly Gum': g(crooked, 0.15),
  'Spotted Gum': g(tall, 0.17),
  'Manna Gum': g(forest, 0.17),
  'Alpine Ash': g(tall, 0.17),
  Karri: g(tall, 0.13),
  Messmate: g(forest, 0.16),
  Blackbutt: g(tall, 0.15),
  Tallowwood: g(forest, 0.12),
  'Sydney Blue Gum': g(tall, 0.16),
  'Grey Ironbark': g(forest, 0.13),
  'Broad-leaved Ironbark': g(woodland, 0.13),
  'Yellow Gum': g(spreading, 0.15),
  Candlebark: g(woodland, 0.13),
  'Mountain Grey Gum': g(tall, 0.16),
  'Swamp Gum': g(woodland, 0.12),
  'Black Box': g(crooked, 0.14),
  'White Box': g(woodland, 0.14),
  'Grey Box': g(woodland, 0.12),
  'Forest Red Gum': g(forest, 0.17),
  'Rose Gum': g(tall, 0.17),
  'Mountain Gum': g(forest, 0.15),
  'Brown Stringybark': g(crooked, 0.13),
  'Narrow-leaved Peppermint': g(woodland, 0.12),
  'Broad-leaved Peppermint': g(woodland, 0.14),
  'Red Tingle': g(forest, 0.11),
  Wandoo: g(crooked, 0.12),
  'Coral Gum': g(dense, 0.12),
  'Salmon Gum': g(form(4, 0.8, 0.52, 0.13, 0.61), 0.1),
  'Sugar Gum': g(forest, 0.12),
  'Red Flowering Gum': g(form(5, 0.78, 0.41, 0.35, 0.76, { fill: true }), 0.15),
  'Lemon-scented Gum': g(tall, 0.17),
  'Red Bloodwood': g(woodland, 0.14),
  Marri: g(spreading, 0.15),
  'Dwarf Apple': g(thicket, 0.1),
  'Rough-barked Apple': g(spreading, 0.14),
  'Yellow Tingle': g(tall, 0.11),
}
export function gumBlossom(p) {
  return p.organ === 'flower' && !!eucalypts[p.species]
}

export const australianCrowns = {
  ...eucalypts,
  'Moreton Bay Fig': form(6, 0.71, 0.55, 0.33, 0.69, { fill: true }),
  'Golden Wattle': dense,
  'Coast Banksia': dense,
  'Broad-leaved Paperbark': form(3, 0.82, 0.32, 0.13, 0.48, { fill: true }),
  'Illawarra Flame Tree': dense,
  Mulga: form(4, 0.7, 0.41, 0.15, 0.54, { fill: true }),
  'Australian Boab': form(4, 0.61, 0.48, 0.1, 0.94),
  'Old Man Banksia': form(4, 0.72, 0.47, 0.21, 1.14, { fill: true }),
  'Lilly Pilly': dense,
  'Silver Wattle': dense,
  'Coastal Tea Tree': form(4, 0.64, 0.51, 0.18, 1.4, { basal: true, fill: true }),
  'Narrow-leaved Paperbark': thicket,
  'Silky Oak': forest,
  'Firewood Banksia': dense,
  Blackwood: dense,
}

// Editable specimen settings. The form above controls the branching
// topology, while these values follow the ordinary preset and donor rules.
export const australianDefaults = {
  'River Red Gum': {
    height: 24,
    surfaceRoots: 0.27,
    radius: 0.87,
    start: 0.217,
    spread: 0.62,
    branches: 23,
    forks: 8,
    bend: 0.68,
    twist: 0.88,
    density: 1.29,
    droop: 0.5,
    leafSize: 0.226,
    leaf: '#546f59',
    tips: '#91aa78',
    bark: '#cfc6b5',
    barkScale: 2.3,
    youngBark: '#e3ddca',
    flare: 0.72,
    twigSmooth: 0.49,
  },
  'Snow Gum': {
    surfaceRoots: 0.18,
    spread: 0.59,
    radius: 0.277,
    lean: 0.038,
    start: 0.215,
    density: 1.62,
    branches: 20,
    leaf: '#526b4c',
    tips: '#93a76a',
    bark: '#d6d6c6',
    youngBark: '#dedccf',
    barkScale: 1.44,
    twigSmooth: 0.35,
    weathering: 0.097,
  },
  'Ghost Gum': {
    start: 0.33,
    bark: '#f6fcfb',
    youngBark: '#f6fbf7',
    scars: 0.091,
    weathering: 0.055,
    lichen: 0.018,
    ridges: 0.26,
    barkScale: 1.92,
    twigSmooth: 0.88,
    leaf: '#536840',
    tips: '#839461',
    leafSize: 0.232,
    branches: 17,
    forks: 7,
  },
  'Red Mallee': {
    bend: 0.52,
    branches: 22,
    start: 0.09,
    spread: 0.775,
    radius: 0.111,
    droop: 0.42,
    leafSize: 0.246,
    density: 1.46,
    forks: 8,
    barkTransition: 0.26,
    youngBark: '#c2ae97',
    bark: '#766150',
    leaf: '#71876c',
    tips: '#a3b388',
  },
  'Sydney Red Gum': {
    bark: '#cba08b',
    youngBark: '#d6b09c',
    barkScale: 2.14,
    density: 1.49,
    branches: 17,
    start: 0.255,
  },
  'Blakely’s Red Gum': { barkScale: 1.79, leaf: '#586f58', tips: '#a1aa78', branches: 18 },
  'Yellow Box': {
    bark: '#887465',
    youngBark: '#d9c8ae',
    barkTransition: 0.37,
    droop: 0.52,
    spread: 0.46,
  },
  'Mountain Ash Eucalypt': {
    height: 66,
    start: 0.568,
    spread: 0.19,
    radius: 1.13,
    leafSize: 0.215,
    barkTransition: 0.185,
    density: 1.31,
    branches: 23,
  },
  'Spotted Gum': {
    height: 38,
    start: 0.47,
    spread: 0.35,
    branches: 18,
    barkScale: 1.86,
    bark: '#e3e6e3',
    youngBark: '#dedacc',
    leafSize: 0.25,
  },
  'Tasmanian Blue Gum': {
    start: 0.3,
    spread: 0.44,
    radius: 0.84,
    branches: 22,
    barkTransition: 0.16,
    leaf: '#5f7d66',
    tips: '#9ab59a',
    youngBark: '#c9cebf',
    barkScale: 1.51,
  },
  'Lemon-scented Gum': {
    height: 35,
    spread: 0.25,
    bark: '#e3dfd3',
    youngBark: '#ede7da',
    weathering: 0.1,
    lichen: 0.035,
    barkScale: 1.87,
    leafSize: 0.285,
    droop: 0.57,
    branches: 17,
    start: 0.5,
  },
  'Manna Gum': {
    youngBark: '#e1dbca',
    barkTransition: 0.17,
    droop: 0.58,
    leafSize: 0.269,
    spread: 0.43,
  },
  'Salmon Gum': {
    bark: '#d0ae9b',
    youngBark: '#dbb9a6',
    barkScale: 2.11,
    start: 0.406,
    spread: 0.47,
    lift: 0.67,
    droop: 0.39,
    density: 1.44,
  },
  'Red Flowering Gum': {
    start: 0.17,
    density: 1.52,
    forks: 9,
    leafSize: 0.336,
    organDensity: 0.24,
    organColour: '#f53120',
    lift: 0.51,
  },
  'Coral Gum': {
    organColour: '#f6698d',
    organSize: 0.75,
    organDensity: 0.147,
    density: 1.54,
    branches: 16,
    leafSize: 0.28,
    droop: 0.52,
  },
  'Red Tingle': {
    height: 47,
    flare: 1.42,
    surfaceRoots: 0.23,
    barkScale: 1.85,
    bark: '#785445',
    radius: 1.42,
    bend: 0.21,
    start: 0.54,
    spread: 0.31,
  },
  'Yellow Tingle': {
    height: 37,
    spread: 0.29,
    flare: 0.92,
    barkScale: 1.76,
    bark: '#786758',
    radius: 0.845,
    leafSize: 0.24,
    start: 0.47,
    branches: 19,
    density: 1.25,
  },
  'Rose Gum': {
    height: 45,
    spread: 0.25,
    bark: '#886c59',
    barkTransition: 0.135,
    youngBark: '#e5d5c9',
    leafSize: 0.241,
  },
  Blackbutt: {
    height: 43,
    start: 0.53,
    spread: 0.27,
    radius: 0.84,
    barkTransition: 0.43,
    youngBark: '#c9b59d',
    weathering: 0.45,
  },
  'Sydney Blue Gum': {
    height: 40,
    spread: 0.27,
    radius: 0.79,
    barkTransition: 0.16,
    youngBark: '#c0c9c0',
    leafSize: 0.255,
  },
  'Forest Red Gum': {
    height: 34,
    spread: 0.37,
    barkScale: 2.05,
    youngBark: '#d1bcaa',
    bend: 0.32,
    start: 0.38,
  },
  'Mountain Grey Gum': {
    height: 36,
    start: 0.51,
    spread: 0.29,
    barkScale: 2.24,
    bark: '#bcbab1',
    youngBark: '#dfded1',
    leafSize: 0.256,
  },
  'Alpine Ash': { height: 48, start: 0.52, spread: 0.215, radius: 0.86 },
  Messmate: { height: 42, start: 0.44, spread: 0.32, radius: 0.93, bend: 0.2, density: 1.2, branches: 19 },
  'Red Bloodwood': { density: 1.2, branches: 20, bend: 0.44 },
  'Brown Stringybark': { density: 1.24, branches: 17 },
  Marri: { branches: 22, bend: 0.4 },
  'White Box': { density: 1.25, branches: 19 },
  'Broad-leaved Ironbark': { density: 1.22, branches: 17 },
  'Rough-barked Apple': { spread: 0.45, branches: 33, density: 0.72 },
  'Dwarf Apple': {
    start: 0.04,
    density: 1.58,
    branches: 14,
    bend: 0.5,
    radius: 0.14,
    leaf: '#7b9a68',
    tips: '#b0b07c',
    barkType: 'fibrous',
  },
  Candlebark: { barkTransition: 0.13, youngBark: '#e9e2d3', bark: '#a8937f' },
  Tallowwood: { height: 38, start: 0.45, spread: 0.29, radius: 0.82 },
  'Grey Ironbark': { height: 30, start: 0.4, spread: 0.35, bend: 0.3, density: 1.15 },
  'Narrow-leaved Peppermint': { spread: 0.438, droop: 0.56, density: 1.3, forks: 8 },
  'Swamp Gum': { leaf: '#56704a', branches: 22 },
  'Scribbly Gum': { branches: 16, bark: '#e8e6de', youngBark: '#e2ded2', barkScale: 1.72, radius: 0.406, spread: 0.532, droop: 0.52 },
  Karri: {
    height: 58,
    barkScale: 2.28,
    youngBark: '#d9ccba',
    start: 0.52,
    spread: 0.185,
    bark: '#c5b7a7',
    radius: 1.09,
  },
  Jarrah: {
    height: 33,
    start: 0.395,
    radius: 0.77,
    bend: 0.28,
    droop: 0.45,
    bark: '#624f40',
    leafSize: 0.265,
    spread: 0.34,
  },
  'Moreton Bay Fig': {
    start: 0.168,
    density: 1.73,
    branches: 26,
    forks: 10,
    leafSize: 0.305,
    flare: 0.69,
    surfaceRoots: 0.84,
    leaf: '#22492a',
    tips: '#74903e',
    bend: 0.32,
  },
  'Golden Wattle': {
    spread: 0.537,
    start: 0.119,
    droop: 0.51,
    leafSize: 0.273,
    density: 1.61,
    branches: 20,
    forks: 8,
  },
  'Silver Wattle': {
    organDensity: 0.151,
    organSize: 0.543,
    organColour: '#f9d252',
    leafSize: 0.341,
    density: 1.38,
  },
  'Coast Banksia': {
    start: 0.198,
    branches: 19,
    leafSize: 0.31,
    density: 1.41,
    bend: 0.61,
    tips: '#f4e4a6',
  },
  'Old Man Banksia': { spread: 0.529, density: 1.66, branches: 18, forks: 8, droop: 0.32 },
  'Firewood Banksia': { spread: 0.643, start: 0.149, leafSize: 0.393, density: 1.47, branches: 18 },
  Mulga: {
    leafSize: 0.28,
    spread: 0.62,
    forks: 8,
    density: 1.57,
    lift: 0.51,
    leaf: '#626f4b',
    tips: '#acaf76',
  },
  'Australian Boab': {
    start: 0.395,
    bend: 0.28,
    droop: 0.31,
    leafSize: 0.276,
    density: 0.89,
    bark: '#988578',
  },
  'Coastal Tea Tree': {
    leafSize: 0.068,
    density: 1.2,
    organ: 'flower',
    organColour: '#fffaf0',
    organDensity: 0.05,
    organSize: 0.7,
    branches: 19,
    forks: 9,
    lean: 0.155,
    start: 0.096,
  },
  'Swamp Paperbark': { density: 1, leafSize: 0.1, branches: 21, droop: 0.4, surfaceRoots: 0.19 },
  'Narrow-leaved Paperbark': { leafSize: 0.115, density: 0.75, droop: 0.36, spread: 0.35, branches: 18 },
}

// Visible forks retain girth through the clear bole. Above the fork, more
// of the trunk's cross section is carried by the competing leaders.
export function boleRadius(form, start, t) {
  const split = Math.min(0.9, start / form.height)
  const crown = Math.max(0, (t - split) / (1 - split))
  return (0.99 - 0.26 * t) * (1 - 0.965 * crown ** 0.87)
}

function gumScaffold(p, form, trunk, { at, limb, radial, gumRadius, crownRand }) {
  const h = p.height,
    span = p.spread * h,
    split = Math.min(0.85, p.start / form.height),
    phase = crownRand() * 2 * Math.PI,
    gap = (0.17 + 0.17 * crownRand()) * 2 * Math.PI
  const r = () => 2 * crownRand() - 1
  const leaders = [{ path: trunk, angle: phase, weight: form.basal ? 0.36 : 0.9 }]
  const count = Math.min(form.arms + Math.floor(3 * crownRand()) - 1, p.branches - 1)
  for (let k = 0; k < count; k++) {
    const rank = k / count
    const angle = phase + gap / 2 + ((2 * Math.PI - gap) * (k + 0.5 + 0.39 * r())) / count
    const t = form.basal
      ? 0.012 + (0.042 * (k + 0.24 * (r() + 1))) / count
      : split + (1 - split) * (0.56 * rank + 0.1 * (r() + 1) * (k ? 1 : 0.28))
    const base = at(trunk, t)
    const strength = 0.59 + 0.57 * crownRand()
    const reach = span * form.reach * strength * (1.21 - 0.31 * rank)
    const delta = radial(angle).multiplyScalar(reach)
    const target =
      form.height - form.drop * (1.18 - 0.58 * rank + 0.51 * r()) + (form.basal ? 0.1 * strength - 0.38 * Math.max(0, reach / span - 0.42) : 0)
    delta.y = Math.max(h * 0.075, h * target - base.y)
    delta.x += p.lean * delta.y
    const radius = form.basal
      ? 0.41 + 0.25 * strength
      : Math.min(0.69 * strength, boleRadius(form, p.start, t) * 0.73)
    const endRatio = 0.073
    const path = limb(base, delta, p.radius * radius, 18, 16, 1, -0.076 * form.bend, endRatio)
    leaders.push({ path, angle, radius, endRatio, weight: strength })
  }

  // An offset fork takes over the crown while the old leader's tip tapers out.
  if (!form.basal && p.branches >= 4) {
    const t = split + (1 - split) * (0.44 + crownRand() * 0.24)
    const base = at(trunk, t)
    const angle = phase + Math.PI + r() * 0.82
    const delta = radial(angle).multiplyScalar(span * (0.092 + 0.088 * crownRand()))
    delta.y = h * (0.85 + 0.05 * crownRand()) - base.y
    delta.x += p.lean * delta.y
    const radius = Math.min(0.47, boleRadius(form, p.start, t) * 0.73)
    const endRatio = 0.044
    const path = limb(base, delta, p.radius * radius, 13, 16, 1, -0.096 * form.bend, endRatio)
    leaders[0].weight = 0.5
    leaders.push({ path, angle, radius, endRatio, weight: 0.9 + 0.66 * crownRand() })
  }

  const counts = leaders.map(() => 0)
  const slots = []
  for (let i = 0; i < p.branches; i++) {
    let slot = 0
    for (let k = 1; k < leaders.length; k++) {
      if ((counts[k] + 0.52) / leaders[k].weight < (counts[slot] + 0.52) / leaders[slot].weight) slot = k
    }
    slots.push({ slot, order: counts[slot]++ })
  }
  return (i) => {
    const { slot, order } = slots[i]
    const { path, angle, weight, radius, endRatio } = leaders[slot]
    // The highest lateral takes over where its leader tapers out, so no limb
    // ends above its own foliage as a bare spike.
    const last = order === counts[slot] - 1
    const u = last ? 0.97 : (order + 0.5 + 0.26 * r()) / (counts[slot] - 0.3)
    const start = slot ? (form.fill ? 0.24 : 0.32) : split + 0.22 * (1 - split)
    const t = start + (1 - start) * u
    const base = at(path, t)
    const sign = (order + slot) % 2 ? 1 : -1
    const heading = angle + sign * (last ? 0.3 : 0.86 + 0.51 * (1 - u)) + r() * 0.42 * sign
    const direction =
      path === trunk
        ? heading
        : Math.max(phase + gap * 0.28, Math.min(phase + 2 * Math.PI - gap * 0.28, heading))
    const reach = span * (slot ? 0.43 : 0.29) * (last ? 0.58 : 1) * (1.11 - 0.44 * u + 0.25 * r()) * (0.72 + 0.28 * weight)
    const edge = Math.min(1, Math.hypot(base.x - p.lean * base.y, base.z) / span)
    // Limit each lateral by where it ends, so none shoots out past the dome.
    const end = Math.min(1, Math.hypot(
      base.x - p.lean * base.y + 0.9 * reach * Math.cos(direction),
      base.z + 0.9 * reach * Math.sin(direction),
    ) / span)
    const available = Math.max(h * 0.026, h * (0.95 - 0.36 * end ** 1.5) - base.y)
    const rise = Math.min(available, reach * (0.36 + 0.68 * p.lift + 0.33 * r()))
    const parent = slot ? gumRadius(radius, t, 1, endRatio) : boleRadius(form, p.start, t)
    const collar = (parent * (0.38 + 0.1 * weight)) / 1.28
    return { base, direction, reach, rise, edge, radius: collar, gum: true, last }
  }
}

export function scaffold(p, form, trunk, tools) {
  if (form.adultLength) return gumScaffold(p, form, trunk, tools)
  const { at, limb, radial, r } = tools
  const h = p.height,
    span = p.spread * h
  const phase = r() * Math.PI
  const leaders = [{ path: trunk, angle: phase, radius: 0.39 }]
  const count = Math.min(form.arms, p.branches - 1)
  const split = Math.min(0.85, p.start / form.height)
  for (let k = 0; k < count; k++) {
    // Stagger the branch unions vertically. The lowest are usually the
    // longest, with uneven gaps between neighbouring sectors of foliage.
    const rank = k / count
    const angle = phase + (k * 2 * Math.PI) / count + r() * (0.22 + 0.24 * p.irregularity)
    const fork = form.basal ? 0.012 + 0.041 * rank : split + (1 - split) * rank * 0.64
    const base = at(trunk, fork)
    const reach = span * form.reach * (1.09 - 0.29 * rank + r() * 0.19)
    const delta = radial(angle).multiplyScalar(reach)
    const top = form.height - form.drop * (1.14 - 0.87 * rank + 0.38 * r())
    delta.y = Math.max(0.052 * h, h * top - base.y)
    delta.x += p.lean * delta.y
    const radius = form.basal ? 0.67 + 0.14 * r() : 0.58 - 0.29 * rank + 0.053 * r()
    const arch = form.basal ? -0.118 : -0.056
    const path = limb(base, delta, p.radius * radius, 18, 16, 1, arch * form.bend, 0.095)
    leaders.push({ path, angle, radius: radius * 0.55 })
  }

  return (i, azimuth) => {
    const n = leaders.length
    const slot = i % n
    const { path, angle, radius } = leaders[slot]
    const count = Math.ceil((p.branches - slot) / n)
    const order = Math.floor(i / n)
    const u = (order + 0.53 + 0.18 * r()) / count
    const start = slot ? (form.fill ? 0.22 : 0.38) : split + 0.34 * (1 - split)
    const t = order === count - 1 ? 0.987 : start + (1 - start) * u
    const base = at(path, t)
    const sign = (order + slot) % 2 ? 1 : -1
    const direction = slot ? angle + sign * (1.42 - u + 0.42 * r()) : azimuth
    const reach = span * (slot ? 0.46 : 0.36) * (1.25 - 0.45 * u + r() * (0.16 + 0.21 * p.irregularity))
    // Keep the highest sprays near the middle. Allow a long, low lateral
    // to turn back up, but avoid a ring of equally tall terminal fans.
    const x = base.x - p.lean * base.y + 0.77 * reach * Math.cos(direction)
    const z = base.z + 0.77 * reach * Math.sin(direction)
    const edge = Math.min(1, Math.hypot(x, z) / span)
    const fall = form.fill ? 0.45 : form.basal ? 0.32 : 0.29
    const target = 0.93 - (1 - p.start) * (fall * edge ** 2 + 0.215 * (1 - u))
    const top = target + r() * (form.fill ? 0.068 : 0.108)
    const rise = (h * top - base.y) * (0.46 + 0.84 * p.lift) * (slot ? 0.66 + 0.27 * u : 1)
    return { base, direction, reach, rise, edge, radius: radius * (1.26 - 0.74 * t) }
  }
}
