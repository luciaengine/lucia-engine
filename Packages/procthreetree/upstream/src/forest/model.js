import { gardenCard } from '../plants/catalog.js'
import { ThreeJSTreeGen } from '../tree.js'
import { slicedModel } from './slices.js'
import { rules } from '../rules.js'
import { createMeshLOD } from '../lod.js'
import { buildMeshlets, expandMeshlets } from './meshlets.js'

// Spend detail on the silhouette. Reducing fork count before growth avoids
// allocating thousands of tiny shoots that will never cover a pixel.
export function createForestModel(
  input,
  { detail = 0.12, resolution = 256, meshlets = true, levels, baked, prairieMesh = false } = {},
) {
  if (!Number.isFinite(detail) || detail <= 0 || detail > 1)
    throw RangeError('Expected forest detail in (0, 1]')
  const p = rules(input)
  if (p.detail === 'closeup') detail = 1
  const recipe =
    detail === 1 || p.planes || p.asset
      ? p
      : {
          ...p,
          branches: Math.round(p.branches * 0.84),
          forks: Math.min(p.forks, 6),
          leafSize: p.leafSize * 1.13,
          density: p.density * 1.09,
        }
  // Forest variants share the forest texture budget. Keep full-resolution
  // overrides in the project for the individual model editor.
  if (recipe.shader?.output) {
    for (const key of ['leafSize', 'barkSize']) {
      if (recipe.shader.output[key] > resolution) recipe.shader.output[key] = resolution
    }
  }
  // Volume cutouts have no growth grids for Scene Designer's mesh reductions.
  const sliced = !levels && !recipe.shader && !p.phenology && !prairieMesh &&
    detail < 1 && gardenCard(p.species)
  const tree = sliced ? slicedModel({ ...p, resolution }) : new ThreeJSTreeGen({ ...recipe, resolution })
  try {
    if (levels && !p.planes) {
      tree.reductions = []
      const ratios = baked?.ratios ?? (Array.isArray(levels) ? levels : [0.3, 0.07])
      for (const ratio of ratios) tree.reductions.push(createMeshLOD(tree, detail * ratio))
      tree.orbitErrors = baked?.errors
    }
    if (!sliced && detail < 1 && !p.planes) {
      const reduced = createMeshLOD(tree, detail)
      for (const [i, mesh] of tree.children.entries()) {
        mesh.geometry.dispose()
        mesh.geometry = reduced.children[i].geometry
      }
      tree.stats = reduced.stats
      tree.bounds.setFromObject(tree, true)
    }
    if (meshlets)
      for (const { geometry } of tree.children) {
        const buffers = buildMeshlets(geometry, meshlets === true ? {} : meshlets)
        expandMeshlets(buffers, geometry.index.array)
        geometry.meshlets = buffers
      }
    return tree
  } catch (error) {
    tree.dispose()
    throw error
  }
}
