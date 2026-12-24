import { Box3, Vector3 } from 'three'

// Interpolate across rows of the original stem grid. Measure opposing points in
// its local cross section so neither lean nor the seam duplicate inflates DBH.
export function stemDiameter(wood, at = 1.3) {
  const grids = wood.lodGrids
  if (!grids?.length || grids[2] !== 0) return null
  const [rows, sides] = grids
  const p = wood.attributes.position
  if (sides < 3 || p.count < (rows + 1) * (sides + 1)) return null
  // Odd rings have no opposing pairs. Average every longest chord and
  // compensate for the half-step angle between it and a diameter.
  const half = Math.floor(sides / 2)
  const samples = sides % 2 ? sides : half
  const chord = sides % 2 ? Math.cos(Math.PI / (2 * sides)) : 1
  let previous, y0
  const a = new Vector3(),
    b = new Vector3()
  for (let row = 0; row <= rows; row++) {
    const start = row * (sides + 1)
    let y = 0
    for (let j = 0; j < sides; j++) y += p.getY(start + j) / sides
    let sum = 0
    for (let j = 0; j < samples; j++) {
      sum += a
        .fromBufferAttribute(p, start + j)
        .distanceTo(b.fromBufferAttribute(p, start + ((j + half) % sides)))
    }
    const diameter = sum / (samples * chord)
    if (row && at >= y0 && at <= y && y > y0) {
      const k = (at - y0) / (y - y0)
      return previous * (1 - k) + diameter * k
    }
    if (y > at) return null
    previous = diameter
    y0 = y
  }
  return null
}

function bladeSpan({ foliage, leaves }) {
  const p = foliage.attributes.position
  const stride = foliage.userData.bladeStride ?? p.count / leaves
  if (!leaves || !foliage.rigLinks?.length || ![6, 9].includes(stride) || stride * leaves > p.count)
    return null
  const a = new Vector3(),
    b = new Vector3(),
    lengths = []
  // Original card centreline survives close-up refinement. Sample across the full crown.
  for (let i = 0; i < leaves; i += Math.ceil(leaves / 511)) {
    const j = i * stride
    lengths.push(a.fromBufferAttribute(p, j + 1).distanceTo(b.fromBufferAttribute(p, j + stride - 2)))
  }
  return lengths.sort((a, b) => a - b)[Math.floor(lengths.length / 2)]
}

// Close-up canopies keep unused card corners for the lower LODs. Only the
// indexed surface goes into a GLB, so those anchors must not enlarge its crown.
export function surfaceBounds(mesh) {
  if (!mesh.index.count) return new Box3()
  if (!mesh.userData.refinedCards) {
    if (!mesh.boundingBox) mesh.computeBoundingBox()
    return mesh.boundingBox
  }
  const bounds = new Box3(),
    point = new Vector3()
  const index = mesh.index.array,
    position = mesh.attributes.position
  for (let i = 0; i < index.length; i++)
    bounds.expandByPoint(point.fromBufferAttribute(position, index[i]))
  return bounds
}

export function measureSpecimen({ wood, foliage, leaves }, tree) {
  const canopy = surfaceBounds(foliage)
  const bounds = new Box3().union(surfaceBounds(wood)).union(canopy)
  const { x, y, z } = bounds.getSize(new Vector3())
  const leaf = canopy.isEmpty() ? null : canopy.getSize(new Vector3())
  return {
    height: bounds.isEmpty() ? 0 : bounds.max.y,
    width: x,
    depth: z,
    midAxis: [x, y, z].sort((a, b) => a - b)[1],
    diameter: tree ? stemDiameter(wood) : null,
    crown: tree && leaf ? (leaf.x + leaf.z) / 4 : null,
    blade: bladeSpan({ foliage, leaves }),
    triangles: (wood.index.count + foliage.index.count) / 3,
    leaves,
  }
}
