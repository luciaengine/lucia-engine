import { GLTFLoader } from 'three/addons/loaders/GLTFLoader.js'
import { insectLibrary } from './catalog.js'
import { packFiles } from './species.js'
import { animalPackFiles } from './animals.js'

/** A single far GLB retains its baked level for distant populations. */
export async function loadInsectWorld(url, distantUrl = null, manager) {
  const loader = new GLTFLoader(manager)
  const [near, far] = await Promise.all([
    loader.loadAsync(String(url)),
    distantUrl ? loader.loadAsync(String(distantUrl)) : null,
  ])
  return insectLibrary(near, far)
}

/** Load only the requested pack, resolving file names against an asset folder. */
export function loadInsectPack(base, pack, manager) {
  const { near, far } = packFiles(pack)
  const prefix = String(base).replace(/\/?$/, '/')
  return loadInsectWorld(prefix + near, prefix + far, manager)
}
export { loadInsectWorld as loadAnimalWorld }
export function loadAnimalPack(base,pack,manager) {
  const {near,far}=animalPackFiles(pack)
  const prefix=String(base).replace(/\/?$/,'/')
  return loadInsectWorld(prefix+near,prefix+far,manager)
}

/** Individually downloadable near and far pairs in extras/sculpts. */
export const sculptKeys=Object.freeze(['domestic-cat','kitten','persian-cat','norwegian-forest-cat','siamese-cat','horse','foal','cow','roe-fawn','brown-hare','european-bison','brown-bear'])

/** Load only this animal. Both levels share a rest pose and joint palette. */
export async function loadAnimalSculpt(base,key,manager) {
  if(!sculptKeys.includes(key))throw new RangeError('No sculpt for '+key)
  const url=String(base).replace(/\/?$/,'/')+key+'.glb'
  const {scenes}=await new GLTFLoader(manager).loadAsync(url)
  if(scenes.length!==2||scenes.some(({userData},i)=>userData.key!==key||userData.lod!==i))
    throw new TypeError('Expected paired levels for '+key)
  return insectLibrary({scenes:[scenes[0]]},{scenes:[scenes[1]]})
}
