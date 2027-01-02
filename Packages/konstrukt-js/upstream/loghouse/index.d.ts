import type { Vector3 } from 'three'
import type { FacadeMesh } from '../facade/index.js'
import type { RoomMaterial, RoomOpening } from '../terrain/webgpu.js'

export interface LogHouseOpening extends RoomOpening {
  /** Middle along the wall, seen from outside, from its left corner. */
  s: number
  /** Sill above the floor. */
  y: number
  w: number
  h: number
  /** Boarded door instead of a window. */
  door?: boolean
}
export interface LogHouseOptions {
  rooms?: RoomMaterial
  /** Middle of the house at floor level. Default [0, 0, 0]. */
  position?: readonly [number, number, number]
  /** Turn about the vertical in radians. At 0 the front looks along +z. */
  turn?: number
  width?: number
  depth?: number
  /** Floor to eaves. The logs fill it in whole courses. */
  height?: number
  /** Diameter of a log. */
  log?: number
  /** How far the logs pass the corners. */
  ends?: number
  /** How far the walls go below the floor. */
  base?: number
  openings?: Partial<Record<'front' | 'right' | 'back' | 'left', readonly LogHouseOpening[]>>
  roof?: 'hipped' | 'gabled'
  /** Degrees. */
  pitch?: number
  eaves?: number
  /** Length of a hip as a share of the depth, 0 to 0.5. */
  hip?: number
  /** Width of the roof boards. */
  board?: number
  /** Small open gable with bell and vane on the ridge. */
  bell?: boolean
  seed?: number
}
export interface LogHouseSurvey { top: number; ridge: number; bell: Vector3 | null; outline: [number, number][] }
/** Material zones that `toGroup` needs: log, logEnd, chink, board, window, iron. */
export const logHouseZones: readonly string[]
export function logHouse(mesh: FacadeMesh, options?: LogHouseOptions): LogHouseSurvey
