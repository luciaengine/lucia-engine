import type { ColorRepresentation, Group, Material, Object3D } from 'three'

/** Distance to the break in metres: positive where the masonry stands, negative where it is gone. */
export type Keep = (x: number, y: number, z: number) => number
export interface BreakOptions {
  /** Thickness of the broken walls. Default 0.7. */
  thick?: number
  /** Names of meshes, or of their material if a mesh has none, that are walls and get a core. Everything else is only cut. */
  walls?: RegExp
  /** Material of the rough core. Without one a plain stone colour is used. */
  core?: Material
  /** How uneven the edge is; 0 gives a clean cut. Default 1. */
  ragged?: number
}
export interface DebrisKind {
  /** Width, height and length of a piece. */
  size: readonly [number, number, number]
  count: number
  colours: readonly ColorRepresentation[]
  /** 0 lies flat, 1 tumbles freely. Default 1. */
  tilt?: number
  /** How far the corners leave the box. Default 0.32. */
  rough?: number
  roughness?: number
}
/** [x, z, height, radius, power] */
export type HeapCone = readonly [number, number, number, number, number?]

/** Broken copy of a finished group. The source stays as it is; materials are shared. */
export function breakGroup(source: Object3D, keep: Keep, options?: BreakOptions): Group
/** The same work as a generator with many short steps; it returns the group. */
export function breakSteps(source: Object3D, keep: Keep, options?: BreakOptions): Generator<undefined, Group, unknown>
/** Height of a heap over the ground. */
export function heap(cones: readonly HeapCone[], options?: { rough?: number }): (x: number, z: number) => number
/** Pieces scattered over a heap inside [x0, z0, x1, z1], one instanced mesh for each kind. */
export function debris(height: (x: number, z: number) => number, box: readonly [number, number, number, number], kinds: readonly DebrisKind[], options?: { seed?: number; ground?: (x: number, z: number) => number; material?: Material; gain?: number }): Group
/** Smooth value noise, 0 to 1. */
export function noise3(x: number, y: number, z: number): number
