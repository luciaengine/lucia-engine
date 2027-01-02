import { BufferAttribute, BufferGeometry, DoubleSide, MeshStandardMaterial } from 'three'

const parts = new WeakMap(),
  materials = new WeakMap()

// Vertices of sawn and broken ends carry this mark in the last component of
// `joint`. Their texture coordinates belong to the atlas of cut wood.
export const isEndGrain = (geometry, i) => geometry.attributes.joint?.getZ(i) < 0

// Draws the same vertices through two index lists: the bark and the ends. Each
// is `partial`, so files can leave out what only the other one uses.
function split(geometry) {
  if (parts.has(geometry)) return parts.get(geometry)
  const indices = geometry.index.array
  const ends = [],
    bark = []
  for (let i = 0; i < indices.length; i += 3)
    (isEndGrain(geometry, indices[i]) ? ends : bark).push(indices[i], indices[i + 1], indices[i + 2])
  const part = (list) => {
    const g = new BufferGeometry().setIndex(new BufferAttribute(indices.constructor.from(list), 1))
    for (const [key, attribute] of Object.entries(geometry.attributes)) g.setAttribute(key, attribute)
    g.userData = geometry.userData
    g.partial = true
    return g
  }
  const pair = ends.length ? [part(bark), part(ends)] : null
  parts.set(geometry, pair)
  return pair
}

function endMaterial(maps) {
  if (!materials.has(maps)) {
    const { albedo, normal, orm, emissive } = maps
    materials.set(maps, new MeshStandardMaterial({
      name: 'cut',
      map: albedo,
      normalMap: normal,
      roughnessMap: orm,
      metalnessMap: orm,
      aoMap: orm,
      ...(emissive && { emissiveMap: emissive, emissive: 0xffffff }),
      metalness: 1,
      side: DoubleSide,
      vertexColors: true,
    }))
  }
  return materials.get(maps)
}

// The bark shader draws bark and cut wood in one pass. Files, engines and other
// renderers take a mesh with an ordinary material for each, named `bark` and
// `cut`. A tree without cut or broken ends returns its own meshes.
export function woodParts(tree) {
  const maps = tree.maps?.cut
  return tree.children.flatMap((mesh) => {
    const pair = maps && mesh.name === 'bark' && split(mesh.geometry)
    if (!pair) return [mesh]
    const material = endMaterial(maps)
    material.toneMapped = mesh.material.toneMapped
    // Skeletons, transforms and the rest stay those of the whole mesh.
    const part = (name, geometry, material) => Object.assign(Object.create(mesh), { name, geometry, material })
    return [part('bark', pair[0], mesh.material), part('cut', pair[1], material)]
  })
}
