import type { BufferGeometry, ColorRepresentation, Group, Material } from 'three'

export type WillowSeason = 'spring' | 'summer' | 'autumn' | 'winter' | number
export type WillowDetail = 'close' | 'full' | 'mid' | 'low' | 'far'
export interface Tree {
  wood: BufferGeometry
  leaves: BufferGeometry
  nodes?: number
}
export interface Willow extends Tree {
  nodes: number
  setSeason(season: WillowSeason): void
}
export interface TreeOptions {
  seed?: number
  density?: number
  season?: WillowSeason
  detail?: WillowDetail | 'horizon'
  form?: Record<string, unknown>
  blossom?: number
  blossomColour?: ColorRepresentation
  fruit?: number
  fruitColour?: ColorRepresentation
}
export interface PollardOptions extends Pick<TreeOptions, 'seed' | 'density' | 'season'> {
  detail?: WillowDetail
  height?: number
  trunk?: number
  girth?: number
  rods?: number
  spread?: number
  leaf?: [number, number]
  green?: ColorRepresentation[]
  bark?: ColorRepresentation
}
export interface TreePlace {
  at: [number, number, number]
  tree?: number
  scale?: number
  tall?: number
  tone?: number
  turn?: number
}
export const treeForms: Record<string, Record<string, unknown>>
export function growTree(form: string | undefined, options: MatureOptions & {detail:'mature'}): MatureTree
/** A willow bears no fruit: a `fruit` above zero throws. `blossom` has no effect on it. */
export function growTree(form: 'willow', options?: TreeOptions & {detail?: WillowDetail}): Willow
export function growTree(form?: string | Record<string, unknown>, options?: TreeOptions): Tree & {nodes: number}
export function growPollard(options?: PollardOptions): Willow
export function growConifer(options?: Record<string, unknown>): Tree
export function growCypress(options?: Record<string, unknown>): Tree
export function plantTrees(prototypes: Tree[], places: TreePlace[], materials: {wood: Material, leaves: Material, translucency?: number}): Group

export type Broadleaf = 'linden' | 'horseChestnut' | 'plane' | 'oak' | 'birch' | 'beech'
export interface MatureForm {
  profile?: Broadleaf
  spread: number
  leader: number
  rise: number
  crook: number
  girth: number
  leaf: [number, number, number]
  outline: number[]
  green: number
  bark: number
  skin: 'furrows' | 'scales' | 'plates' | 'diamonds' | 'smooth'
  fingers?: number
  drop?: number
  floor?: number
  scaffoldRise?: number
  strand?: number
  tiers?: number
  arms?: number
  seedBalls?: boolean
  mantle?: boolean
  candles?: boolean
  relief?: number
  mass?: number
  cluster?: number
  layers?: number
  middleTint?: [number,number,number]
  coverage?: number
  farTint?: [number,number,number]
}
export const matureForms: Record<Broadleaf, MatureForm> & Record<string, MatureForm>
export interface MatureOptions {
  /** Scale the exported seasonal transmission ratios, 0 to 1. */
  translucency?: number
  seed?: number
  age?: number
  height?: number
  season?: 'spring' | 'summer' | 'autumn' | 'winter'
  shape?: 'natural' | 'clipped' | 'pollard'
  wind?: [number, number]
  lift?: number
  moss?: boolean | number
  rootOffsets?: number[]
  neighbours?: [number, number, number][]
  form?: Partial<MatureForm>
}
export interface TreeArrays { position: number[], color: number[] }
/** Keep this object for live groves. Serialization builds the offline wood
 * arrays and omits the private branch graph needed for distance levels. */
export interface MatureTree {
  kind: string
  height: number
  season: NonNullable<MatureOptions['season']>
  wood: TreeArrays & {normal: number[]}
  twigs: (TreeArrays & {index: number[], woodIndices: number, blades: number[]})[]
  instances: [variant:number,x:number,y:number,z:number,yaw:number,pitch:number,r:number,g:number,b:number][]
  leafCount: number
  surface: {
    thickness:number, roughness:number, backRoughness:number, translucency:number
    back:[number,number,number], through:[number,number,number]
  }
  ground: {
    pockets?: {at:[number,number,number], radius:number, amount:number}[]
    mound?: {at:[number,number,number], rise:number, run:number}[]
    earth: {at:[number,number,number], radius:number, amount:number}
    litter: {at:[number,number,number], kind:string, amount:number}[]
  }
}
export function growMatureTree(kind?: string, options?: MatureOptions): MatureTree
