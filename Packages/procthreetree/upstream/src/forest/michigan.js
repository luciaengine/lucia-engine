import { planForest } from './plan.js'
import { assetCatalog } from '../catalog.js'
import { random } from '../rules.js'

// Small specimen beds, not instanced forests. Retain the forest planner's
// separated centres, species neighbourhoods and yaw, but grow unique siblings.
export function drift(ids, count, seed, spacing, grouping = 0.8) {
  if (count > 512) throw RangeError('Use planForest for large stands')
  if (!(spacing > 0 && Number.isFinite(spacing))) throw RangeError('Invalid spacing')
  const species = ids.map(id => assetCatalog[id].name)
  const { models, instances } = planForest({}, {
    species, count, seed, grouping, speciesLimit: ids.length, trail: false, relief: 0,
  })
  const mean = fn => instances.reduce((sum, p) => sum + fn(p), 0) / count
  const x = mean(p => p.x), z = mean(p => p.z)
  const nearest = mean(p => Math.min(...instances.filter(q => q !== p)
    .map(q => Math.hypot(q.x - p.x, q.z - p.z))))
  const k = spacing / nearest
  return instances.map((p, i) => {
    const species = models[p.model].species
    const recipe = { species, seed: (seed + 7919 * i) % 1000000 }
    const rng = random(recipe.seed)
    const scale = species === 'Boneset' ? .52 + .33 * rng() : .85 + .3 * rng()
    if (ids.length === 1 && (species === 'Staghorn Sumac' || species === 'Sassafras')) {
      // Smaller suckers emerge along the margin of the parent colony.
      const angle = seed + i * 2.39996 + .35 * rng()
      const radius = spacing * .59 * Math.sqrt(i)
      const size = scale * (1 - .48 * i / count)
      return { recipe, yaw: p.yaw, scale: size,
        x: 1.3 * radius * Math.cos(angle), z: .77 * radius * Math.sin(angle) }
    }
    if (species === 'Black Cherry' && ids.length === 1) {
      // A mature seed tree and younger recruits, separated even in small beds.
      const age = i ? 5 + Math.floor(33 * rng()) : 46
      const angle = seed + i * 2.39996 + .22 * rng()
      const radius = spacing * .68 * Math.sqrt(i)
      return { recipe: { ...recipe, growth: { age } }, yaw: p.yaw, scale,
        x: radius * Math.cos(angle), z: radius * Math.sin(angle) }
    }
    if (ids.length === 1 && species === 'Blue Flag Iris') {
      const angle = seed + i * 2.39996 + .7 * rng()
      const radius = spacing * Math.sqrt(i) * (.47 + .15 * rng())
      return { recipe, yaw: p.yaw, scale: scale * (.81 + .24 * rng()),
        x: 1.42 * radius * Math.cos(angle), z: .61 * radius * Math.sin(angle) }
    }
    // Fill the centre instead of inheriting forest clearings and lanes.
    if (ids.length === 1 && (species === 'Mayapple' || species === 'Swamp Milkweed')) {
      const colony = species === 'Mayapple'
      if (colony && i && rng() < .58) recipe.sterile = true
      const radius = spacing * Math.sqrt(i) * (colony ? .48 : .52) * (.84 + .31 * rng())
      const angle = seed + i * 2.39996 + .48 * (rng() - .5)
      const taper = colony ? .19 * (i / count) ** 3 : 0
      return { recipe, yaw: p.yaw, scale: scale - taper,
        x: radius * Math.cos(angle), z: radius * Math.sin(angle) * (colony ? .83 : 1.19) }
    }
    if (species === 'Little Bluestem') {
      recipe.arching = true
      recipe.leaf = ['#627863', '#637c70', '#6f8474', '#6d806a'][Math.floor(rng() * 4)]
      recipe.density = .84 + .22 * rng()
    }
    // Break up the near-uniform separation of mature forest canopies.
    if (ids.length === 1 && species === 'American Beech') {
      // Leave enough room for the low scaffold limbs of open-grown trees.
      return { recipe, yaw: p.yaw, scale: .64 + .49 * rng(),
        x: (p.x - x) * k * 1.33, z: (p.z - z) * k * 1.33 }
    }
    const jitter = () => spacing * .28 * (rng() - .5)
    return { recipe, scale, yaw: p.yaw, x: (p.x - x) * k + jitter(), z: (p.z - z) * k + jitter() }
  })
}

// Feed these settings to generateGroundMaps via groundSettings.
export function communityGround(site) {
  if (site === 'wood') return { preset: 'woodland' }
  return site === 'prairie'
    ? { preset: 'meadow', density: 44, dryness: .82, green: '#867649', soil: 'loam' }
    : { preset: 'meadow', density: 58, green: '#627340', soil: 'mud' }
}

function wetMatrix() {
  return drift([618], 226, 35762, .31, .35).map(p => ({
    ...p, scale: p.scale * (.69 + .2 * random(p.recipe.seed + 113)()),
  }))
}

// Overlap independent strata instead of laying out a grid of species blocks.
export function community(site) {
  if (site === 'prairie') return [
    ...drift([1007, 1455, 1480], 206, 82431, .33, .28).map(p => ({ ...p, scale: p.scale * (.73 + .31 * random(p.recipe.seed + 73)()) })),
    ...drift([1474, 1447, 1463, 1467, 1466, 1473, 1445, 1493, 1494, 1498], 65, 45192, .61),
  ]
  if (site === 'wet') return [
    ...wetMatrix(),
    ...drift([1449, 1469, 1477, 1446, 1454, 1476, 1488], 55, 51846, .58).map(p =>
      p.recipe.species === 'Blue Flag Iris' ? { ...p, z: 2.95 + .38 * p.z } : p),
  ]
  if (site === 'wood') return [
    ...drift([1456, 1485, 1488, 1490], 242, 79614, .25),
    ...drift([1484, 1483, 1481, 1452, 1482], 60, 23751, .49),
    ...drift([653, 1462, 654], 3, 21362, 12).map(p => ({ ...p, z: p.z - 14 })),
  ]
  throw RangeError('Unknown Michigan community')
}
