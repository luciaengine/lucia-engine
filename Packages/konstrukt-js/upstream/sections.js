import { BufferAttribute, BufferGeometry } from 'three'

const corners = g => g.index?.count ?? g.attributes.position.count

// Slot zero is fixed. Resolve partition and ownership before allocating any
// GPU resources. End-grain ranges travel with their original timber.
export function partition(model, owners, count, indexed = false) {
  const batches = new Map(), missing = new Set(owners.keys()), seen = new Set()
  for (const mesh of model.group.children) {
    if (!mesh.isMesh || mesh.isInstancedMesh || !mesh.geometry?.attributes.position
      || (indexed && !mesh.geometry.index) || !mesh.material?.isMaterial || batches.has(mesh.name))
      throw new TypeError('Expected the original material batches.')
    const sections = Array.from({length: 1 + count}, () => [])
    batches.set(mesh.name, {mesh, sections, count: 0})
  }
  function add(name, slot, part) {
    const batch = batches.get(name)
    if (!batch || batch.count !== part.triangleStart || !Number.isInteger(part.triangleCount) || part.triangleCount < 1)
      throw new TypeError('Invalid motion triangle range.')
    batch.sections[slot].push(part)
    batch.count += part.triangleCount
  }
  for (const part of model.plan.parts) {
    if (seen.has(part.id)) throw new TypeError('Duplicate motion part.')
    seen.add(part.id)
    const slot = owners.get(part.id) ?? 0
    add(part.material, slot, part)
    if (part.cutCount) add('endgrain', slot, {triangleStart: part.cutStart, triangleCount: part.cutCount})
    missing.delete(part.id)
  }
  if (missing.size) throw new TypeError('Missing moving parts.')
  for (const {mesh, count} of batches.values()) {
    if (count * 3 !== corners(mesh.geometry)) throw new TypeError('Incomplete motion triangle ranges.')
  }
  return batches
}

// Each section gets compact, owned buffers. Sharing a source attribute here
// would also share its GPU lifetime when either geometry is disposed.
export function sectionMesh(source, parts, pivot) {
  const input = source.geometry
  const mesh = source.clone(false)
  if (pivot) mesh.position.sub(pivot)
  // A stone wall or an unshared timber leaf already fills its own batch.
  // Keep the index order and copy its typed buffers directly.
  if (parts.reduce((n, p) => n + p.triangleCount, 0) * 3 === corners(input)) {
    mesh.geometry = input.clone()
    return mesh
  }
  const geometry = new BufferGeometry()
  const vertices = new Map()
  const indices = []
  for (const part of parts) {
    const end = (part.triangleStart + part.triangleCount) * 3
    for (let i = part.triangleStart * 3; i < end; i++) {
      const index = input.index?.array[i] ?? i
      if (!vertices.has(index)) vertices.set(index, vertices.size)
      indices.push(vertices.get(index))
    }
  }
  geometry.setIndex(indices)
  for (const [key, attr] of Object.entries(input.attributes)) {
    const array = new attr.array.constructor(vertices.size * attr.itemSize)
    const out = new BufferAttribute(array, attr.itemSize, attr.normalized)
    for (const [from, to] of vertices) out.copyAt(to, attr, from)
    geometry.setAttribute(key, out)
  }
  geometry.computeBoundingBox()
  geometry.computeBoundingSphere()
  mesh.geometry = geometry
  return mesh
}
