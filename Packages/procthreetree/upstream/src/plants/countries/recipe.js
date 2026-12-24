// Model lengths are metres. Leaf width is a half-width relative to the blade.
// Keep the seed and numeric thumbnail ID tied to the specimen, regardless of sorting.
import { tree } from '../regions.js'
import { shrub, simple } from '../profiles.js'

export function plant(id, name, latin, region, habitat, traits, note, model) {
  const seed = 420000 + id * 193
  const recipe = { ...model.recipe, seed }
  return { id, name, latin, region, habitat, traits, note, ...model, recipe }
}

export function plantingCalendar(plants, windows, flowers) {
  return Object.fromEntries(plants.map(({ id, name, recipe, type, crown, traits }) => {
    const [start, end, fruit, until, colour, berries = recipe.berries ?? 3] = windows[id]
    const ephemeral = [1538, 1555, 1574, 1677, 1706, 1788, 1795, 1798, 1799].includes(id)
    const woody = type === 'Shrub' || crown || traits.split(' ').includes('woody')
    const evergreen = [1680, 1684, 1745, 1746, 1790, 1793].includes(id)
    const emerge = woody ? 68 : Math.max(1, start - 70)
    const senesce = ephemeral ? end + 54 : Math.max(321, end + 7)
    const winter = woody ? (evergreen ? 'woody-evergreen' : 'woody-deciduous') :
      evergreen ? 'evergreen' : type === 'Grass' || id === 1567 ? 'standing' : 'collapses'
    return [id, {
      name, type: crown ? 'Tree' : type, emerge, leafout_full: emerge + 30, bud_start: start - 14,
      bloom_start: start, bloom_peak: Math.round((start + end) / 2), bloom_end: end,
      flower_colour_hex: flowers[id] ?? recipe.tips,
      seed_start: fruit, seed_persist_until: until, fruitColour: colour,
      fruit: colour && { berries, nodes: recipe.nodes ?? 3 },
      fall_colour_start: senesce - 42, fall_colour_peak: senesce - 16,
      fall_colour_hex: id === 1558 || id === 1747 ? '#be3238' : '#c79b44', senesce,
      winter_habit: winter,
      winter_colour_hex: '#94774a',
      height_progression: { emerge_plus_14: ephemeral ? .92 : .31, emerge_plus_30: 1, bloom_start: 1 },
    }]
  }))
}

// Stem tuple follows regions.tree. Each crown has five radii from the
// first branch tier to the tip, independent of the foliage profile.
export function canopy(type, stem, leaves, bark, crown, profile, options = {}) {
  return { type, recipe: { ...tree(0, stem, leaves, bark), ...options }, crown, profile }
}

// Fan palms use pleated blades. A feather palm carries two ranks of
// individual leaflets on each rachis, including the reduced meshes.
export function palm(stem, leaves, bark, profile, angles) {
  const [low, high, arch, start, pitch, scatter, stalk, canes] = angles ?? []
  return {
    type: 'Palm',
    recipe: tree(0, stem, leaves, bark),
    profile: angles ? simple(profile, 'strap', 9, 0, 0.133) : profile,
    frond: angles
      ? { low, high, arch, start, pitch, scatter, stalk, ...(canes ? { canes } : {}) }
      : undefined,
  }
}

export function specimen(kind, form, height, leaf, tips, count, width) {
  return {
    type: kind[0].toUpperCase() + kind.slice(1),
    natureKind: kind,
    recipe: { form, height, leaf, tips, count, width },
  }
}

export function bush(form, profile, options = {}) {
  return { type: 'Shrub', recipe: { ...shrub(...form), ...options }, profile }
}

// count is the number of rays or petals per head, stems the patch population.
// Stem and flower dimensions below are in units of the full plant height.
export function vegetable(...args) {
  return { ...flower(...args), type: 'Crop' }
}

export function flower(
  height,
  spread,
  leaf,
  tips,
  form,
  count,
  size,
  core,
  stems,
  bladeLength,
  bladeWidth,
  stature,
) {
  return {
    type: 'Flower',
    recipe: {
      height,
      spread,
      leaf,
      tips,
      form,
      count,
      size,
      core,
      stems,
      bladeLength,
      bladeWidth,
      stature,
    },
  }
}

export function grass(height, spread, leaf, tips, form, count, size, rise, arch, heads, panicle) {
  return {
    type: 'Grass',
    recipe: { height, spread, leaf, tips, form, count, size, rise, arch, heads, panicle },
  }
}
