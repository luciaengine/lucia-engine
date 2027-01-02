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
export function createGrove(...args: Parameters<typeof createMatureGrove>): ReturnType<typeof createMatureGrove>
export function createGrove(species: (GroveLevel | {
  card: {geometry: BufferGeometry, material: Material, shadow?: Material}
  upTo: number
})[][], places: TreePlace[], options?: {
  wood?: Material
  leaves?: Material
  glow?: number
  translucency?: number
  slack?: number
  cull?: boolean
}): {
  group: Group
  levelOf(index: number): number
  update(camera: Camera, seconds?: number, wind?: {x: number, z: number}): number
  set(options?: {glow?: number, translucency?: number}): void
  dispose(): void
}

export type MatureMaterial = (
  atlas: import('three').DataTexture,
  wind: import('three').Vector4,
  eye: import('three').Vector3,
  band: import('three').Vector2
) => Material
/** Static crown visibility is baked at construction. Use a multisampled
 * target for fractional coverage along winter shoots. */
export interface MatureGroveOptions {
  /** Scale all prototype transmission ratios, 0 to 1. */
  translucency?: number
  /** Device texture limit in texels. Defaults to 2048. */
  maxTextureSize?: number
  /** Explicit near and far cuts in metres before placement scale. Omit for
   * 32 m and a projection-dependent far cut of at least 110 m at 1080p. */
  reach?: [number,number]
  material?: MatureMaterial
}
export interface MatureGrove {
  group: Group
  /** One [near, middle, far] triangle budget per prototype. */
  triangles: [number,number,number][]
  /** Current additional triangles for nearby shoots across the whole batch. */
  readonly closeTriangles: number
  /** Omit wind to retain the last world vector. A missing component is zero. */
  update(camera: Camera, seconds?: number, wind?: {x?:number,z?:number}): number
  dispose(): void
}
/** Pass the original generated trees. JSON copies are for offline export. */
export function createMatureGrove(trees: import('./trees.js').MatureTree[], places: TreePlace[], options?: MatureGroveOptions): MatureGrove
