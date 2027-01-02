import type {BufferGeometry,Camera,Group,Mesh,Object3D,Vector3} from 'three'
import type {Node} from 'three/webgpu'
import type {LeafOptions} from './transmission.js'
import type {SurfaceField,plantSeasons,getHedgePlan,getHopPlan,createFieldPattern} from './geometry.js'

export * from './geometry.js'
export type {LeafOptions} from './transmission.js'

type Settings = Record<string,unknown>
type Profiles = Readonly<Record<string,Readonly<Settings>>>
type Wind = {x:number,z:number,offsetX?:number,offsetZ?:number,gusts?:number}
type Actor = {x:number,y:number,z:number,id?:number|string,radius?:number,height?:number,up?:number[]|Vector3,teleport?:boolean}
type Contact = {x:number,y?:number,z:number,strength?:number,radius?:number}
type Sample = (x:number,z:number) => number
type Growth = (xz:Node<'vec2'>,growth:Node<'float'>,time:Node<'float'>) => Node<'float'>
interface Random {():number,copy():Random}
export interface GrassWind extends Required<Wind> {
  advance(seconds:number,x?:number,z?:number): GrassWind
}
export interface PlantContacts {
  readonly count:number
  readonly capacity:number
  advance(seconds:number,actors:Actor[]): PlantContacts
  sample(index:number,out?:Settings): Actor & {fromX:number,fromY:number,fromZ:number}
  clear(): PlantContacts
}
export interface Conditions {
  season?: typeof plantSeasons[number]
  maturity?: number
  wetness?: number
  drought?: number
  fruit?: number
}
export interface FieldOptions extends LeafOptions,Conditions {
  species?: string
  seed?: number
  height?: number
  quality?: number
  extent?: number
  growth?: number
  density?: number
  distance?: number
  contacts?: PlantContacts
  /** Plants closer to the camera than this, in metres, dissolve. Default 0 */
  lens?: number
  castShadow?: boolean
  receiveShadow?: boolean
  heightAt?: Sample
  densityAt?: Sample
  heightScaleAt?: Sample
  windExposureAt?: Sample
  shadeAt?: Sample
  [option:string]: unknown
}
export interface Field {
  group: Group
  update(camera:Camera,seconds:number,wind?:number|Wind,contact?:Contact|null,debug?:boolean|string,growBudget?:number): void
  setHeight(meters:number): void
  setGrowth(growth:number,cut?:number): void
  setConditions(options:Conditions): void
  dispose(): void
}
interface GroundField extends Field {
  groundColorNode(xz:Node<'vec2'>,soil?:Node<'vec3'>): Node<'vec3'>
}
export interface Grass extends GroundField {
  readonly pending:boolean
  setGrowthNode(fn?:Growth|null): void
}
export interface Stand extends GroundField {
  readonly clearance:number
  readonly pattern:ReturnType<typeof createFieldPattern>|null|undefined
  setFruitAt(index:number,amount:number): void
  hasRootNear(x:number,z:number,radius:number): boolean
}
export const grassProfiles:Profiles, cropProfiles:Profiles, tallGrassProfiles:Profiles, understoryProfiles:Profiles, wildPlantProfiles:Profiles
export const arableProfiles:Profiles, biomeProfiles:Profiles, vineyardProfile:Readonly<Settings>
export function random(seed:number): Random
export function createPlantContacts(options?:{capacity?:number,recovery?:number,maxTrail?:number,teleportDistance?:number,swing?:number,maxWake?:number}): PlantContacts
export function createGrassWind(x?:number,z?:number): GrassWind
export function createGrass(options?:FieldOptions & {style?:string|number,growthNode?:Growth|null}): Grass
export function createCrop(options?:FieldOptions): Stand
export const createWildflowers:typeof createCrop, createTallGrass:typeof createCrop, createUnderstory:typeof createCrop, createWildPlant:typeof createCrop
export function createVineyard(options?:FieldOptions): GroundField & {layout:ReturnType<typeof vineyardLayout>}
export function createWallPlant(options?:FieldOptions): Field & {outline:unknown}
export function createHedge(options?:FieldOptions): Field & {plan:ReturnType<typeof getHedgePlan>,bounds:unknown}
export function createHopYard(options?:FieldOptions): Stand & {plan:ReturnType<typeof getHopPlan>}
export function createBiome(options?:FieldOptions & {biome?:string}): GroundField & {sample(x:number,z:number): Settings}
export function createMixedField(options?:FieldOptions): GroundField & {sample(x:number,z:number): Settings}
export function createSurfaceCover(options:FieldOptions & {geometry?:BufferGeometry,surface?:Mesh,field?:SurfaceField}):
  Pick<SurfaceField,'setGrowth'|'setConditions'|'advance'|'fill'|'clear'> & {
    group: Group
    stats: {lod:string,draws:number,triangles:number,tufts:number,coverage:number}
    field: SurfaceField
    paint(hit:Vector3|number[]|{point:Vector3,faceIndex?:number|null,object?:Object3D},stroke?:Settings): number
    update(camera:Camera): void
    setLOD(level:'auto'|'near'|'mid'|'far'): void
    setDebug(mode?:string): void
    dispose(): void
  }
export function createSurfaceProxy(root:Object3D,options?:{maxTriangles?:number}): Mesh
export function sampleClimberPath(path:number[][],spacing?:number): {length:number,samples:Vector3[]}
export function createMarginProfile(options?:Settings): {grass:FieldOptions,crop:FieldOptions,wildflowers:FieldOptions,sample(x:number,z:number): Settings,width:number}
export function createTrackProfile(options?:Settings): Settings & {sample(x:number,z:number): Settings}
export function vineyardLayout(options?:Settings): {training:string,rowSpacing:number,spacing:number,vinesPerBay:number,span:number,headHeight:number,postHeight:number}
export function windowBoxLayout(options?:{width?:number,seed?:number}): {width:number,depth:number,roots:Record<string,Settings[]>}
export function scatterFieldPoisson2D(kernels:object,options?:Settings): {points:Float32Array,count:number}
