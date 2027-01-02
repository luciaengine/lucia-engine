import type {BufferGeometry,MeshStandardMaterial,ShaderMaterial,Texture,WebGLRenderer} from 'three'
import type {Tree} from './trees.js'
import type {LeafOptions} from './transmission.js'

export interface TreeCardOptions extends LeafOptions {
  views?: number
  size?: number
  map?: Texture | null
  /** Legacy default when translucency is omitted. */
  glow?: number
  fill?: number
  cutoff?: number
}
export function createTreeCard(renderer: WebGLRenderer,tree: Tree,options?: TreeCardOptions): {
  geometry: BufferGeometry
  material: MeshStandardMaterial
  shadow: ShaderMaterial
  textures: Texture[]
  dispose(): void
}
