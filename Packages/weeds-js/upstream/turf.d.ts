import type {Camera,DataTexture,Group,InstancedMesh,Vector4} from 'three'
import type {LeafOptions} from './transmission.js'

interface WindowSize {size:number,cell:number}
interface Ring {reach:number,density:number,parts:number,tile:number}
type Sample = (x:number,z:number,out:{y:number,grow:number,cover:number,dry:number}) => void
export const turfRings: readonly Ring[]
export function createTurfWindow(sample: Sample,options: WindowSize): {
  texture: DataTexture
  box: Vector4
  follow(x:number,z:number,force?:boolean): number
  bareAt(x:number,z:number,side:number): boolean | null
  heightAt(x:number,z:number): number | null
}
export interface TurfOptions extends LeafOptions {
  sample?: Sample
  height?: number
  width?: number
  rings?: readonly Ring[]
  windows?: [WindowSize,WindowSize]
  colour?: string
  uniforms?: Record<string,{value:unknown}>
  ceiling?: number
  seed?: number
  ear?: {from:number,width:number,hue?:number[],nod?:number} | null
  castShadow?: boolean
  receiveShadow?: boolean
}
export function createTurf(options?: TurfOptions): {
  group: Group
  rings: InstancedMesh[]
  update(camera:Camera,seconds?:number,wind?:{x:number,z:number}): number
  refresh(): void
  dispose(): void
}
