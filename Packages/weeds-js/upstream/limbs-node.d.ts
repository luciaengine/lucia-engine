import type {DataArrayTexture} from 'three'
import type {Node} from 'three/webgpu'
import type {LimbMotion} from './limbs.js'

export interface LimbPose {
  q: Node
  move(point: Node): Node
  turn(direction: Node): Node
}
export function limbNodes(motion: LimbMotion): {
  map: DataArrayTexture
  /** `first` is `slots[plant.slot].first`, or -1 while the plant rests. */
  pose(first: Node, limb: Node): LimbPose
  /** Bends TSL variables in place. Use the same call for the shadow position. */
  bend(first: Node, limb: Node, target: {position: Node, normal?: Node, rotation?: Node}): void
  /** Call after an update that returned true. Sends only the plants that moved. */
  upload(): void
  dispose(): void
}
export function bodyNodes(capacity?: number): {
  /** Lower cap centre, unit axis, straight length and radius. */
  set(index: number, x: number, y: number, z: number, ux: number, uy: number, uz: number, length: number, radius: number): void
  clear(from?: number): void
  /** The offset that moves a point out of every body. */
  clearance(point: Node, pad?: number): Node
}
