import * as T from 'three'
import { createSurface } from './surface.js'
import { growHanging } from './grow.js'
import { hangingMaps } from './texture.js'
import { hangingPlant, hangingSettings } from './plants.js'

function texture(data, width, height, name, color = false) {
  const map = new T.DataTexture(data, width, height)
  map.name = name
  map.minFilter = T.LinearMipmapLinearFilter
  map.magFilter = T.LinearFilter
  map.generateMipmaps = true
  map.anisotropy = 8
  if (color) map.colorSpace = T.SRGBColorSpace
  map.needsUpdate = true
  return map
}

// Grows hanging and climbing plants over painted discs on any surface.
//
// options.area: [x, y, z, nx, ny, nz, radius] discs on the surface
// options.roots: the same form, for vines that climb by themselves from these points
// options.plants: [{ name, amount, colour }], see hangingPlants
// surface: a createSurface() result, or a Float32Array of world-space triangles
// ground(x, z): the height at which strands stop
//
// Returns a mesh, or null when nothing fits. Call mesh.dispose() when it is done.
export function createHangingPlants(options, surface, ground) {
  if (!surface?.raycast) surface = createSurface(surface)
  const { plants } = hangingSettings(options)
  const grown = growHanging(options, surface, ground)
  if (!grown) return null
  const geometry = new T.BufferGeometry()
  const set = (name, data, size, normalized) =>
    geometry.setAttribute(name, new T.BufferAttribute(data, size, normalized))
  set('position', grown.position, 3)
  set('normal', grown.normal, 3)
  set('uv', grown.uv, 2, true)
  set('color', grown.color, 4, true)
  set('_wind', grown.wind, 4, true)
  set('_hang', grown.hang, 4, true)
  geometry.setIndex(new T.BufferAttribute(grown.index, 1))
  const maps = hangingMaps(plants),
    { width, height } = maps
  // Occlusion, roughness and metalness. Every plant has one gloss, so a few pixels do.
  const size = 16,
    gloss = new Uint8Array(size * size * plants.length * 4)
  plants.forEach(({ name }, row) => {
    const value = Math.round(255 * hangingPlant.get(name).gloss)
    for (let i = 0; i < size * size; i++) gloss.set([255, value, 0, 255], 4 * (row * size * size + i))
  })
  const orm = texture(gloss, size, size * plants.length, 'ORM')
  const material = new T.MeshStandardMaterial({
    name: 'leaf',
    map: texture(maps.albedo, width, height, 'Leaves', true),
    normalMap: texture(maps.normal, width, height, 'Normals'),
    // Rows run downwards, so the green channel is reversed without tangents.
    normalScale: new T.Vector2(1, -1),
    roughnessMap: orm,
    metalnessMap: orm,
    aoMap: orm,
    metalness: 1,
    vertexColors: true,
    alphaTest: 0.43,
    side: T.DoubleSide,
  })
  const mesh = new T.Mesh(geometry, material)
  mesh.name = 'Hanging plants'
  mesh.castShadow = mesh.receiveShadow = true
  mesh.stats = {
    leaves: grown.leaves,
    flowers: grown.flowers,
    triangles: grown.triangles,
    thinned: !!grown.thinned,
  }
  mesh.dispose = () => {
    geometry.dispose()
    for (const map of [material.map, material.normalMap, orm]) map.dispose()
    material.dispose()
  }
  return mesh
}
