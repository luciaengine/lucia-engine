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
export function growTree(form: 'willow', options?: TreeOptions & {detail?: WillowDetail}): Willow
export function growTree(form?: string | Record<string, unknown>, options?: TreeOptions): Tree & {nodes: number}
export function growPollard(options?: PollardOptions): Willow
export function growConifer(options?: Record<string, unknown>): Tree
export function growCypress(options?: Record<string, unknown>): Tree
export function plantTrees(prototypes: Tree[], places: TreePlace[], materials: {wood: Material, leaves: Material}): Group
