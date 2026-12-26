// Plants for walls, balconies and ledges. Lengths are metres.
//
// size: blade length, gap: distance between nodes, petiole: leaf stalk,
// droop: how strongly a shoot falls, 1 hangs straight down and 0.3 arches,
// habit: how the plant grows when the style is Automatic.
// Outlines run from the tip to the stalk along the right margin. The third
// value marks a sharp corner. The left margin mirrors them.
const plant = (name, latin, habit, values) => ({
  name,
  latin,
  habit,
  pair: false,
  petiole: 0.5,
  droop: 1,
  gloss: 0.6,
  stem: 0.0016,
  bark: '#7c8a4c',
  young: '#a9c463',
  bloom: 0,
  ...values,
})

const ivy = [
  [0, 1, 1], [0.07, 0.86], [0.135, 0.68], [0.215, 0.605], [0.34, 0.625], [0.5, 0.64, 1],
  [0.43, 0.48], [0.355, 0.335], [0.37, 0.235], [0.43, 0.12, 1], [0.31, 0.045], [0.16, 0.03], [0.05, 0.085], [0, 0.13, 1],
]
const ivyVeins = [[0, 1], [0.5, 0.64], [0.43, 0.12]]
const heart = [
  [0, 1, 1], [0.07, 0.9], [0.19, 0.75], [0.31, 0.56], [0.375, 0.37], [0.35, 0.19],
  [0.25, 0.07], [0.13, 0.045], [0.045, 0.09], [0, 0.15, 1],
]
const oval = [
  [0, 1, 1], [0.045, 0.92], [0.13, 0.78], [0.2, 0.6], [0.225, 0.43], [0.19, 0.24], [0.1, 0.09], [0.025, 0.02], [0, 0, 1],
]
const coin = [
  [0, 1], [0.2, 0.965], [0.38, 0.84], [0.48, 0.62], [0.48, 0.39], [0.38, 0.18], [0.21, 0.055], [0.06, 0.03], [0, 0.05, 1],
]
const bract = [
  [0, 1, 1], [0.08, 0.88], [0.23, 0.7], [0.345, 0.47], [0.34, 0.24], [0.22, 0.07], [0.07, 0.01], [0, 0.02, 1],
]
const boston = [
  [0, 1, 1], [0.1, 0.87], [0.14, 0.79], [0.2, 0.75], [0.225, 0.68], [0.33, 0.72], [0.4, 0.73], [0.5, 0.76, 1],
  [0.49, 0.62], [0.51, 0.55], [0.475, 0.42], [0.47, 0.33], [0.4, 0.2], [0.27, 0.075], [0.12, 0.04], [0.04, 0.09], [0, 0.15, 1],
]
const pelargonium = [
  [0, 0.96, 1], [0.12, 0.82], [0.235, 0.755], [0.36, 0.79], [0.44, 0.78, 1], [0.43, 0.63], [0.44, 0.54],
  [0.49, 0.44, 1], [0.44, 0.29], [0.34, 0.14], [0.2, 0.06], [0.08, 0.1], [0, 0.18, 1],
]

export const hangingPlants = [
  plant('English Ivy', 'Hedera helix', 'both', {
    size: 0.058, gap: 0.036, shape: { outline: ivy, veins: ivyVeins, ribs: 3 },
    leaf: '#2d5a2b', vein: '#a9bd86', rib: 0.85, gloss: 0.48,
  }),
  plant('Variegated Ivy', 'Hedera helix ‘Glacier’', 'both', {
    size: 0.05, gap: 0.033, shape: { outline: ivy, veins: ivyVeins, ribs: 3 },
    leaf: '#4c7350', vein: '#a8bc93', rib: 0.35, margin: '#ece9c8', patch: '#7f9c83',
  }),
  plant('Boston Ivy', 'Parthenocissus tricuspidata', 'climb', {
    size: 0.115, gap: 0.075, petiole: 0.75, stem: 0.0026, bark: '#7a5b40',
    shape: { outline: boston, veins: [[0, 1], [0.5, 0.76]], ribs: 5, teeth: 0.012, widen: 0.93 },
    leaf: '#3f7a2c', vein: '#8fb05c', rib: 0.5, young: '#a4b04c', gloss: 0.42,
  }),
  plant('Virginia Creeper', 'Parthenocissus quinquefolia', 'both', {
    size: 0.088, gap: 0.085, petiole: 0.85, stem: 0.0024, bark: '#8a5140', fingers: 5,
    shape: { outline: oval, veins: [[0, 1]], ribs: 7, teeth: 0.02, widen: 1.2 },
    leaf: '#44742f', vein: '#8fac5d', rib: 0.4, young: '#a86a3e',
  }),
  plant('Creeping Jenny', 'Lysimachia nummularia', 'hang', {
    size: 0.024, gap: 0.017, petiole: 0.14, pair: true, stem: 0.0011, bark: '#93a546',
    shape: { outline: coin, veins: [[0, 1]], ribs: 3 },
    leaf: '#8bb02c', vein: '#c4d466', rib: 0.35, young: '#d3e052', gloss: 0.62,
    flower: { form: 'cup', size: 0.022, colour: '#f3d32c', count: 1 }, bloom: 0.05,
  }),
  plant('Golden Pothos', 'Epipremnum aureum', 'both', {
    size: 0.115, gap: 0.07, petiole: 0.6, stem: 0.0032, bark: '#7f9c45',
    shape: { outline: heart, veins: [[0, 1]], ribs: 6 },
    leaf: '#4b8a2f', vein: '#7fae4c', rib: 0.2, splash: '#e0dc7c', young: '#b9d062', gloss: 0.36,
  }),
  plant('Star Jasmine', 'Trachelospermum jasminoides', 'both', {
    size: 0.062, gap: 0.045, petiole: 0.12, pair: true, stem: 0.002, bark: '#7d5f42', droop: 0.8,
    shape: { outline: oval, veins: [[0, 1]], ribs: 6 },
    leaf: '#2c5a26', vein: '#7f9e5c', rib: 0.45, gloss: 0.38,
    flower: { form: 'pinwheel', size: 0.026, colour: '#fbf8ec', eye: '#e9cf6e', count: 5 }, bloom: 0.3,
  }),
  plant('Bougainvillea', 'Bougainvillea glabra', 'hang', {
    size: 0.056, gap: 0.038, petiole: 0.25, droop: 0.42, stem: 0.0028, bark: '#7b6044',
    shape: { outline: bract, veins: [[0, 1]], ribs: 5 },
    leaf: '#4a7b30', vein: '#8aa85a', rib: 0.35, gloss: 0.6,
    flower: { form: 'bracts', size: 0.036, colour: '#d6178c', count: 3 }, bloom: 0.75,
  }),
  plant('Trailing Petunia', 'Petunia × atkinsiana', 'hang', {
    size: 0.044, gap: 0.028, petiole: 0.12, droop: 0.75, stem: 0.002, bark: '#8ba155', gloss: 0.8,
    shape: { outline: bract, veins: [[0, 1]], ribs: 4 },
    leaf: '#6a9440', vein: '#9dba6a', rib: 0.35,
    flower: { form: 'trumpet', size: 0.058, colour: '#cf1f86', eye: '#5d1048', count: 1 }, bloom: 0.5,
  }),
  plant('Ivy Geranium', 'Pelargonium peltatum', 'hang', {
    size: 0.052, gap: 0.04, petiole: 0.9, droop: 0.8, stem: 0.0026, bark: '#8a9a55',
    shape: { outline: pelargonium, veins: [[0, 0.96], [0.44, 0.78], [0.51, 0.44]], ribs: 2 },
    leaf: '#4f8737', vein: '#93b566', rib: 0.35, gloss: 0.4,
    flower: { form: 'petals', size: 0.034, colour: '#ee6f96', eye: '#a81f57', count: 8 }, bloom: 0.2,
  }),
]
export const hangingPlant = new Map(hangingPlants.map((p) => [p.name, p]))

export const hangingStyles = ['Automatic', 'Hang', 'Climb', 'Climb and hang']
export const hangingLimits = {
  length: [0.1, 12],
  density: [0.25, 2],
  size: [0.5, 2],
  flowers: [0, 2],
  uneven: [0, 1],
  climb: [0.5, 15],
  spread: [0.3, 6],
  seed: [0, 999999],
  brush: [0.05, 5],
}
export const hangingDefaults = { style: 'Automatic', length: 1.2, density: 1, size: 1, flowers: 1, uneven: 0.6, climb: 3, spread: 1.2, seed: 1 }
export const maxHangingPlants = 6
export const maxHangingDabs = 1500
export const maxHangingRoots = 24

const invalid = () => {
  throw Error('Invalid hanging plants.')
}
const between = (v, [lo, hi]) => (Number.isFinite(v) && v >= lo && v <= hi ? v : invalid())

// Reads settings from a saved scene, a script or the panel.
export function hangingSettings(value = {}) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) invalid()
  const out = {}
  for (const [key, fallback] of Object.entries(hangingDefaults)) {
    const v = value[key] ?? fallback
    out[key] = key === 'style' ? (hangingStyles.includes(v) ? v : invalid()) : between(v, hangingLimits[key])
  }
  if (!Number.isInteger(out.seed)) invalid()
  const plants = value.plants ?? [{ name: 'English Ivy' }]
  if (!Array.isArray(plants) || !plants.length || plants.length > maxHangingPlants) invalid()
  out.plants = Array.from(plants, (p) => {
    const kind = hangingPlant.get(p?.name) ?? invalid()
    const item = { name: kind.name, amount: between(p.amount ?? 1, [0.05, 1]) }
    if (p.colour !== undefined) {
      if (!kind.flower || !/^#[0-9a-f]{6}$/i.test(p.colour)) invalid()
      item.colour = p.colour
    }
    return item
  })
  if (new Set(out.plants.map((p) => p.name)).size !== out.plants.length) invalid()
  return out
}

// A painted area is a list of [x, y, z, nx, ny, nz, radius] discs on the surface.
// Roots of climbing vines have the same form. Their radius is not used.
export function hangingArea(value, roots = false) {
  if (!Array.isArray(value) || value.length > (roots ? maxHangingRoots : maxHangingDabs)) invalid()
  return Array.from(value, (dab) => {
    if (!Array.isArray(dab) || dab.length !== 7) invalid()
    dab.forEach((v, i) => between(v, i < 3 ? [-32768, 32768] : i < 6 ? [-1.001, 1.001] : hangingLimits.brush))
    if (Math.hypot(dab[3], dab[4], dab[5]) < 0.9) invalid()
    return [...dab]
  })
}

// The settings and the area of a planting, as saved in a scene.
export function readHanging(value) {
  const settings = hangingSettings(value),
    roots = hangingArea(value.roots ?? [], true),
    area = hangingArea(value.area ?? [])
  if (!roots.length && !area.length) invalid()
  return { ...settings, area, ...(roots.length && { roots }) }
}
