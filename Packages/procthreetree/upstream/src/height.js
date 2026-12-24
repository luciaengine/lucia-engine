import { presetHeight } from './rules.js'

// These curves are shape controls relative to the authored specimen. Use
// requested adult height here so the age simulation is still applied once.
// The caller applies the factors only to its private growth parameters.
export function heightResponse(recipe, { palm, bush, shoots }) {
  const ratio = recipe.heightMode === 'natural' ? recipe.height / presetHeight(recipe.species) : 1
  if (ratio === 1) return { lateral: 1, blade: 1, spacing: 1, buds: 0 }

  // A palm adds clear stem below its fronds. Shrubs fill out sideways more
  // readily than a tree. Bound the spread of an unusually short specimen.
  const exponent = palm ? 0.18 : bush ? 0.75 : 0.51
  const lateral = Math.min(1.65, ratio ** (exponent - 1))
  // Preserve the artist's leaf scale in world units. Limit oversized leaves
  // on extreme miniatures, e.g. a mature palm reduced to a one-metre plant.
  const blade = Math.min(1 / ratio, palm ? 2.5 : 5)
  if (palm) return { lateral, blade, spacing: Math.min(1.6, Math.max(0.5, ratio * lateral)), buds: 0 }

  // Fill longer shoots and grow new ones between them. Bound both costs for
  // dense presets, close-up meshes and extreme height slider values.
  const axes = recipe.branches * recipe.forks * shoots
  // Use only structure controls for this limit. Changing leaf density or
  // spacing must never move wood or break a drawn branch's attachment.
  const capacity = Math.max(1, Math.min(3.4, 3600 / axes))
  const spacing = Math.min(Math.sqrt(capacity), 1.8, Math.max(0.18, ratio ** 0.78))
  const buds = Math.max(0, Math.min(1, capacity / spacing - 1, ratio ** 0.6 - 1))
  return { lateral, blade, spacing, buds }
}
