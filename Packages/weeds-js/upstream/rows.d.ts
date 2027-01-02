import type {BufferGeometry,Camera,Group,InstancedMesh,Material} from 'three'
import type {LeafOptions} from './transmission.js'

export const rowReach: Readonly<Record<'near'|'mid'|'far'|'stand',number>>
export interface RowLevel {geometries:BufferGeometry[],upTo:number}
export function rowLevels(species:string,options?: {
  reach?: Partial<typeof rowReach>
  variants?: number[]
  [option:string]: unknown
}): RowLevel[]
export interface RowCropOptions extends LeafOptions {
  crops: {levels:RowLevel[],row:number,step:number,scale?:[number,number],loose?:number}[]
  sample(x:number,z:number,out:{crop:number,y:number,thin:number}): void
  /** Replaces the built-in shader. The owner supplies its lighting. */
  material?: Material
  turn?: number | number[]
  tile?: number
  stir?: number
  cull?: boolean
  ceiling?: number
  seed?: number
  castShadow?: boolean
  receiveShadow?: boolean
}
export function createRowCrops(options: RowCropOptions): {
  group: Group
  meshes: InstancedMesh[][][]
  update(camera:Camera): boolean
  refresh(): void
  dispose(): void
}
