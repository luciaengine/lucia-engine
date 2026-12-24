import { Vector3 } from 'three'
import { toppleLeaves } from './leaf-transforms.js'

export function nearCut(p, point) {
  return (
    (p.heightCap && point.y > 0.85 * p.heightCap) ||
    (p.widthCap && Math.abs(point.x) > 0.425 * p.widthCap) ||
    (p.depthCap && Math.abs(point.z) > 0.425 * p.depthCap)
  )
}

// Ease the last fifth of each axis into the clipping plane. A shared continuous
// transform keeps tube seams, leaf pivots and reduced grids attached.
function limit(x, cap) {
  if (!cap || Math.abs(x) <= cap * 0.8) return x
  return Math.sign(x) * cap * (1 - 0.2 / ((5 * Math.abs(x)) / cap - 3))
}
export function pruneVolume(p, ...meshes) {
  const point = new Vector3()
  const place = (x, y, z) =>
    point.set(limit(x, p.widthCap / 2), y > 0 ? limit(y, p.heightCap) : y, limit(z, p.depthCap / 2))
  for (const g of meshes) {
    const pos = g.attributes.position
    if (g.leafFrames) toppleLeaves(g.leafFrames, place, 0)
    for (const site of g.userData.epiphytes ?? []) site.root = place(...site.root).toArray()
    for (const key of ['barkFocus', 'forkFocus', 'cutFocus', 'leafFocus', 'organFocus']) {
      const focus = g.userData[key]
      if (focus) focus.splice(0, 3, ...place(...focus))
    }
    for (let i = 0; i < pos.count; i++) {
      const v = place(pos.getX(i), pos.getY(i), pos.getZ(i))
      pos.setXYZ(i, v.x, v.y, v.z)
    }
    g.computeVertexNormals()
    g.computeBoundingBox()
    g.computeBoundingSphere()
  }
}
