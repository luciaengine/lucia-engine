import type {BufferGeometry,ColorRepresentation,DataTexture,Material,Vector3,Vector4} from 'three'
import type {LeafOptions} from './transmission.js'

interface TextureOptions {
  size?: number
  seed?: number
  leaflets?: number
  widest?: number
  breadth?: number
  teeth?: number
  cutoff?: number
}
interface Pixels {data:Uint8Array,width:number,height:number}
interface Shoot {position:number[],quaternion:number[],size:number[],color?:number[]}
interface Exposure {open:number,toward:number[]}
export function palmatePixels(options?: TextureOptions): Pixels & {mipmaps:Pixels[]}
export function createPalmateTexture(options?: TextureOptions): DataTexture
export function crownLight(shoots: Pick<Shoot,'position'|'size'>[],options?: {cell?:number,reach?:number,block?:number}): Exposure[]
export function growPalmateLeaves(shoots: Shoot[],options?: {
  seed?:number,keep?:number,scale?:number,face?:number,droop?:number,cells?:1|2|4,shade?:number,color?:ColorRepresentation,light?:Exposure[]
}): BufferGeometry
export function createPalmateWind(material: Material,options?: LeafOptions & {
  strength?: number
  lift?: number
  direction?: [number,number]
}): {
  uniforms: {uPalmWind:{value:Vector4},uPalmTime:{value:number},uPalmPass:{value:Vector3}}
  update(seconds:number,force?:number): void
}
