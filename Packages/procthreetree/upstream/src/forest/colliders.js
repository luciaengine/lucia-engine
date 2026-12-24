import { Box3, Euler, Matrix4, Vector3 } from 'three'
import { plantKind } from '../catalog.js'
import { createTreeColliders } from '../colliders.js'
import { grow } from '../grow.js'

// Default forest models have already discarded the growth grids. Recreate
// just the CPU geometry from the model's actual recipe, once per variant.
function capsulesFor(tree, mode) {
  if (plantKind[tree.recipe.species] !== 'tree') return []
  if (tree.children[0].geometry.lodGrids) return createTreeColliders(tree, mode).capsules
  const { wood, foliage } = grow(tree.recipe)
  try {
    const bounds = new Box3().setFromBufferAttribute(wood.attributes.position)
    bounds.union(new Box3().setFromBufferAttribute(foliage.attributes.position))
    const source = { recipe: tree.recipe, bounds, children: [{ geometry: wood }] }
    return createTreeColliders(source, mode).capsules
  } finally {
    wood.dispose()
    foliage.dispose()
  }
}

// The projected bounds can reach well beyond the origin of a leaning tree.
function bounds() {
  return { minX: Infinity, minZ: Infinity, maxX: -Infinity, maxZ: -Infinity }
}

function expand(box, minX, minZ, maxX, maxZ) {
  box.minX = Math.min(box.minX, minX)
  box.minZ = Math.min(box.minZ, minZ)
  box.maxX = Math.max(box.maxX, maxX)
  box.maxZ = Math.max(box.maxZ, maxZ)
}

function index(items) {
  const node = bounds()
  for (const b of items) expand(node, b.minX, b.minZ, b.maxX, b.maxZ)
  if (items.length <= 8) node.items = items
  else {
    const axis = node.maxX - node.minX > node.maxZ - node.minZ ? 'minX' : 'minZ'
    items.sort((a, b) => a[axis] - b[axis])
    const mid = items.length >> 1
    node.left = index(items.slice(0, mid))
    node.right = index(items.slice(mid))
  }
  return node
}

function overlaps(box, x, z, radius) {
  return box.minX <= x + radius && box.maxX >= x - radius &&
    box.minZ <= z + radius && box.maxZ >= z - radius
}

function touches({ start, end, radius }, x, z, reach) {
  const dx = end[0] - start[0],
    dz = end[2] - start[2]
  x -= start[0]
  z -= start[2]
  const length2 = dx * dx + dz * dz
  const t = length2 ? Math.max(0, Math.min(1, (x * dx + z * dz) / length2)) : 0
  return (x - t * dx) ** 2 + (z - t * dz) ** 2 <= (radius + reach) ** 2
}

// Snapshot the plan in forest-local metres. Neither draw order nor camera LOD
// affects instance IDs. Rebuild the index if the placement itself changes.
export function createForestColliders(forest, mode = 'trunk') {
  if (!['none', 'trunk', 'branches'].includes(mode)) throw RangeError('Invalid collision mode')
  const models = new Map()
  const items = []
  const matrix = new Matrix4(),
    lean = new Matrix4(),
    rotation = new Euler(),
    point = new Vector3()
  let count = 0, transforms
  const instances = mode === 'none' ? [] : forest.plan.instances
  for (const [instance, item] of instances.entries()) {
    const tree = forest.models[item.model]
    if (!models.has(tree)) models.set(tree, capsulesFor(tree, mode))
    const capsules = models.get(tree)
    if (!capsules.length) continue
    // Same rotation order and float precision as batchFor in render.js.
    if (item.rotation) matrix.makeRotationFromEuler(rotation.set(...item.rotation))
    else matrix.makeRotationY(item.yaw)
    if (item.lean) matrix.multiply(lean.makeRotationZ(item.lean))
    matrix.scale(point.set(item.width, item.height, item.depth)).setPosition(item.x, item.y, item.z)
    transforms ??= new Float32Array(instances.length * 16)
    matrix.toArray(transforms, instance * 16)
    matrix.fromArray(transforms, instance * 16)
    const scale = Math.max(Math.abs(item.width), Math.abs(item.height), Math.abs(item.depth))
    const box = bounds()
    for (const { start, end, radius } of capsules) {
      const r = radius * scale
      point.fromArray(start).applyMatrix4(matrix)
      expand(box, point.x - r, point.z - r, point.x + r, point.z + r)
      point.fromArray(end).applyMatrix4(matrix)
      expand(box, point.x - r, point.z - r, point.x + r, point.z + r)
    }
    items.push(Object.assign(box, { instance, scale, capsules }))
    count += capsules.length
  }
  const root = index(items)
  // Keep hot placements across queries without allocating a separate JS
  // object for every capsule in a 100,000-tree stand.
  const cache = new Map()
  function placed({ instance, scale, capsules }) {
    if (cache.has(instance)) return cache.get(instance)
    matrix.fromArray(transforms, instance * 16)
    const endpoint = (p) => Object.freeze(point.fromArray(p).applyMatrix4(matrix).toArray())
    const result = capsules.map(({ start, end, radius, part }) =>
      Object.freeze({ instance, start: endpoint(start), end: endpoint(end), radius: radius * scale, part }),
    )
    if (cache.size === 128) cache.delete(cache.keys().next().value)
    cache.set(instance, result)
    return result
  }
  const stack = []
  function query(x, z, radius, out = []) {
    if (![x, z, radius].every(Number.isFinite) || radius < 0) {
      const key = !Number.isFinite(x) ? 'query.x' : !Number.isFinite(z) ? 'query.z' : 'query.radius'
      throw RangeError('Invalid forest ' + key)
    }
    out.length = stack.length = 0
    stack.push(root)
    while (stack.length) {
      const node = stack.pop()
      if (!overlaps(node, x, z, radius)) continue
      if (node.items) {
        for (const item of node.items) {
          if (!overlaps(item, x, z, radius)) continue
          for (const capsule of placed(item)) if (touches(capsule, x, z, radius)) out.push(capsule)
        }
      } else stack.push(node.right, node.left)
    }
    return out
  }
  return { mode, count, query }
}
