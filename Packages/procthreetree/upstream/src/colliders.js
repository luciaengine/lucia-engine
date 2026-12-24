import { Vector3 } from 'three'
import { plantKind } from './catalog.js'

// Sample the original growth rings, including bend and taper. The last vertex
// repeats the seam and must not bias the estimated centre or radius.
function ring(position, offset, sides) {
  const centre = new Vector3()
  const point = new Vector3()
  for (let j = 0; j < sides; j++) centre.add(point.fromBufferAttribute(position, offset + j))
  centre.divideScalar(sides)
  let radius = 0
  for (let j = 0; j < sides; j++)
    radius += centre.distanceTo(point.fromBufferAttribute(position, offset + j))
  return { centre, radius: radius / sides }
}

// Each pair of endpoints describes the centres of the two hemispheres.
// Compute once from the full tree, then reuse across the entire LOD chain.
export function createTreeColliders(tree, mode = 'trunk') {
  if (!['none', 'trunk', 'branches'].includes(mode)) throw RangeError('Invalid collision mode')
  if (mode === 'none' || plantKind[tree.recipe.species] !== 'tree') return null
  const geometry = tree.children[0].geometry
  const grids = geometry.lodGrids
  if (!grids?.length) throw Error('Collision requires the original tree before LOD reduction')
  const position = geometry.getAttribute('position')
  const capsules = []
  const limbs = []
  const height = tree.bounds.max.y
  let offset = 0
  for (let i = 0; i < grids.length; i += 3) {
    const rows = grids[i],
      sides = grids[i + 1],
      level = grids[i + 2]
    const start = offset
    offset += (rows + 1) * (sides + 1)
    if (geometry.userData.rootSite && geometry.rigLinks[i] < 0) continue
    if (level > 1 || (level && mode === 'trunk')) continue
    const sample = (t) => ring(position, start + Math.round(t * rows) * (sides + 1), sides)
    // Skip flared branch collars, fine tips and surface roots.
    const fractions = level ? [0.17, 0.46, 0.78] : [0, 0.12, 0.28, 0.46, 0.64, 0.8, 0.94]
    const rings = fractions.map(sample)
    if (level && Math.max(...rings.map((r) => r.centre.y)) < height * 0.14) continue
    const segments = []
    let score = 0
    for (let j = 1; j < rings.length; j++) {
      const a = rings[j - 1],
        b = rings[j]
      const radius = (a.radius + b.radius) / 2
      const length = a.centre.distanceTo(b.centre)
      if (length < 1e-5 || radius < 1e-5) continue
      if (!level && j === 1) a.centre.lerp(b.centre, Math.min(0.8, radius / length))
      segments.push({
        part: level ? 'branch' : 'trunk',
        start: a.centre.toArray(),
        end: b.centre.toArray(),
        radius,
      })
      score += length * radius * radius
    }
    if (!level) capsules.push(...segments)
    else if (segments.length && segments[0].radius >= height * 0.002) limbs.push({ score, segments })
  }
  limbs.sort((a, b) => b.score - a.score)
  for (const limb of limbs.slice(0, 8)) capsules.push(...limb.segments)
  return { version: 1, mode, units: 'metres', space: 'local', up: 'Y', capsules }
}
