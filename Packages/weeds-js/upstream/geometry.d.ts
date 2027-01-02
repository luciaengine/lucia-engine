import type {BufferAttribute,BufferGeometry,Vector3} from 'three'

type Settings = Record<string,unknown>
type Profiles = Readonly<Record<string,Readonly<Settings>>>
type Taxon = {scientificName:string,nameScope:string,kingdom?:string}
type Sample = (x:number,z:number) => number
type Roots = Record<string,({x:number,z:number} & Settings)[]>
export const plantSeasons: readonly ('peak'|'spring'|'summer'|'autumn'|'winter')[]
export const plantTaxa: Readonly<Record<string,Taxon>>
export const plantCatalog: Readonly<Record<string,Taxon & {
  species:string,label:string,group:string,variants:number,lods:readonly string[],distances:readonly number[]
  height:number,materialMap:string|null,profile:Readonly<Settings>,stand:boolean
}>>
export const surfaceProfiles: Profiles, hedgeProfiles: Profiles, cultivationStyles: Profiles
export interface PlantData extends Taxon {
  species:string
  lod:string
  attributes: Record<'position'|'color'|'normal'|'uv'|'joint'|'transmission',Float32Array> & {organ:Uint8Array}
  components: Readonly<Record<string,number>>
  index: Uint16Array | Uint32Array
  material: {map:string|null,roughness:number,metalness:number,organs:readonly string[],vertexColors:true,doubleSided:true}
  bounds: {min:number[],max:number[]}
}
export function createPlantGeometry(species:string,options?:Settings): BufferGeometry
export function createStandGeometry(species:string,options?:Settings): BufferGeometry
export function getPlantData(species:string,options?:Settings): PlantData & {variant:number}
export function getStandData(species:string,options?:Settings): PlantData & {roots:number}
export function getPlantTemplate(species:string,options?:Settings): Settings & {
  attributes:Record<string,BufferAttribute>,index:BufferAttribute,start:number,count:number,material:PlantData['material']
}
export function getPlantMap(name:string): {data:Uint8Array,width:number,height:number,format:string,wrap:string,channels:string[]}
export function getBedPlan(options?:Settings): {biome:string,seed:number,length:number,rowSpacing:number,rows:Settings[],roots:Roots}
export function getLagoonPlan(options:Settings): {biome:string,seed:number,waterLevel:number,center:number[],extent:number,roots:Roots}
export function getHopPlan(options?:Settings): {posts:unknown[],wires:unknown[],cords:unknown[],bay:number,pitch:number,rowSpacing:number,height:number}
export function getHedgePlan(options?:Settings): Settings & {species:string,width:number,height:number,spans:Settings[],length:number}
export function createObstacleMask(discs:{x:number,z:number,radius:number}[],options?:Settings): {densityAt:Sample,heightScaleAt:Sample}
export function createFieldPattern(options?:Settings): Settings & {sample(x:number,z:number): Settings}
export interface SurfaceField {
  readonly growth:number
  readonly revision:number
  paint(point:Vector3|number[],stroke?:Settings): number
  setGrowth(growth:number): void
  setConditions(options:{wetness?:number,shade?:number,drought?:number}): void
  clear(): void
  fill(options?:Settings): void
  advance(seconds:number,options?:{spread?:number,recovery?:number}): boolean
  snapshot(): Settings
  restore(snapshot:Settings): void
  coverage(): number
}
export function createSurfaceField(options?:Settings): SurfaceField
export function getSurfaceData(field:SurfaceField,options?:Settings): {
  lod:string,index:Uint16Array|Uint32Array,attributes:Record<string,Float32Array>,components:Record<string,number>,tufts:Settings[]
}
