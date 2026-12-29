import type { BufferGeometry, Camera, Group, Material } from 'three'
import type { Tree, TreeOptions, TreePlace } from './trees.js'

export const groveReach: Readonly<Record<'full'|'mid'|'low'|'far',number>>
export interface GroveLevel {
  tree: Tree
  upTo: number
  wood?: Material
  leaves?: Material
}
export function growLevels(form?: string, options?: TreeOptions, reach?: Record<string, number>): GroveLevel[]
export function createGrove(species: (GroveLevel | {
  card: {geometry: BufferGeometry, material: Material, shadow?: Material}
  upTo: number
})[][], places: TreePlace[], options?: {
  wood?: Material
  leaves?: Material
  glow?: number
  slack?: number
  cull?: boolean
}): {
  group: Group
  levelOf(index: number): number
  update(camera: Camera, seconds?: number, wind?: {x: number, z: number}): number
  set(options?: {glow?: number}): void
  dispose(): void
}
