import type {BufferGeometry,ColorRepresentation,InstancedMesh,Material,Matrix4} from 'three'
import type {LeafOptions} from './transmission.js'

export const coatForms: readonly string[]
export const coatDetail: Readonly<Record<'full'|'mid'|'low',number>>
export interface CoatOptions {
  leaf?: string
  detail?: keyof typeof coatDetail
  size?: number
  density?: number
  seed?: number
  depth?: number
  clump?: number
  allow?: (x: number,y: number) => number
  openings?: {x0:number,x1:number,y0:number,y1:number}[]
  ragged?: number
  lying?: boolean
  colours?: ColorRepresentation[]
}
export interface CoatFace extends CoatOptions {width:number, height:number, matrix?:Matrix4}
export function coatBlade(leaf?: string,size?: number): BufferGeometry
export function growCoat(options: CoatFace): {count:number, matrices:Float32Array, colours:Float32Array}
export function boxFaces(options: {length:number,width:number,height:number,overlap?:number}): CoatFace[]
export function createCoat(faces: CoatFace[],options: CoatOptions & LeafOptions & {material:Material}): InstancedMesh
