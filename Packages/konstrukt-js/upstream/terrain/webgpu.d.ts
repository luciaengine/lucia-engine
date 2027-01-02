import type { MeshBasicNodeMaterial, Node, Texture } from 'three/webgpu'
import type { RoomPeriod } from '../rooms/index.js'
export { createWetness } from '../index.js'

export type RoomKind = 'medieval' | 'renaissance' | 'baroque' | '19th-century' | 'workshop' | 'modern'
export interface RoomLighting {
  /** 1 is day, 0 is night. The lamps brighten as daylight falls. */
  daylight?: number
  /** Fraction of rooms with a light, 0 to 1. Default .3. */
  litShare?: number
  /** Exposure difference in stops between outdoors and the room in full sun. 0–10, default 3.5. */
  dayExposure?: number
  /** Factor on everything painted here, for scenes that are not exposed near 1. A host environment keeps its own units. Default 1. */
  exposure?: number
}
export interface RoomOptions extends RoomLighting, RoomPeriod {
  kind?: RoomKind
  seed?: number
  /** Mean depth in metres. Default 3.8. */
  depth?: number
  /** Metres to the end of the fade to the distant colour. Default 48. */
  fadeDistance?: number
  glass?: 'crown' | 'cylinder' | 'clear'
  bars?: 'lead' | 'timber' | 'none'
  /** Reflected by the glass alone, instead of the scene's environment. Null gives the painted street. */
  environment?: Texture | Node | ((direction: Node<'vec3'>, roughness: Node<'float'>) => Node<'vec3'>) | null
  /** Finished panels from konstruktjs/rooms, or a promise of them. They fix the lamp in the picture, so paint them with the same `lamp` or `year`. */
  panels?: Uint8Array | Promise<Uint8Array>
}
export interface RoomMaterial extends MeshBasicNodeMaterial {
  readonly isRoomMaterial: true
  /** Optional emissive node for surfaces carrying [roomId, kind index + 1 or 0, strength] in roomSpill. */
  readonly spillNode: Node<'vec3'>
  /** Settles when promised panels are in place. Until then the rooms are dark. */
  readonly ready: Promise<void>
  /** Uniform-only update. Omitted values stay as they were. */
  setLighting(values: RoomLighting): this
}
export interface RoomOpening {
  /** Override the material's kind on this opening without splitting the batch. */
  roomKind?: RoomKind
  /** A repeatable 24-bit address. Defaults to the position of the sill. */
  roomId?: number
}
/** Opaque window. Use normalised UVs, bottom left to top right, on a standalone pane. */
export function createRoomMaterial(options?: RoomOptions): RoomMaterial
