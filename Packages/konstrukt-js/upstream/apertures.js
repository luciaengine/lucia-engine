import { Vector3 } from 'three'

// Keep the threshold from the builder's exact survey. The simplified path
// anchors and rounded gate stations cannot recover this point afterwards.
export function threshold({ x, z }, normal, groundY) {
  const length = Math.hypot(normal.x, normal.z)
  if (!(length > 1e-8)) throw new RangeError('The opening needs two distinct jambs.')
  return {
    position: { x, y: groundY, z },
    direction: { x: normal.x / length, y: 0, z: normal.z / length }
  }
}

const point = ({ x, y, z }) => ({ x, y, z })

// Keep construction dimensions in the original local frame. Only vectors
// change with the instance, including its up axis on tilted terrain.
export function apertures(plan, matrix) {
  const at = ({ x, y, z }) => point(new Vector3(x, y, z).applyMatrix4(matrix))
  const placed = opening => {
    const { x, y, z } = opening.direction
    return {
      ...opening,
      position: at(opening.position),
      direction: point(new Vector3(x, y, z).transformDirection(matrix))
    }
  }
  const archAt = arch => ({
    ...placed(arch),
    ...(arch.from ? { from: at(arch.from), to: at(arch.to) } : {}),
    spring: at({ ...arch.position, y: arch.springY }),
    crown: at({ ...arch.position, y: arch.crownY })
  })
  if (plan.arches) return plan.arches.map(archAt)
  if (plan.opening && ['wall','gardenPortal','vineyardWall'].includes(plan.kind))
    return [archAt(plan.portal ?? plan.opening)]
  return (plan.gates ?? []).filter(g => !g.leaves).map(placed)
}
