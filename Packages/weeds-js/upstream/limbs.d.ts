/** Records are packed in flat arrays; see the lengths here. */
export const limbLayout: Readonly<{path:number,bounds:number,ring:number,sample:number,shoot:number,segment:number,pose:number,row:number,tips:number}>

/** One point on a centreline. The first node has parent -1. */
export interface LimbNode {
  x: number
  y: number
  z: number
  /** Radius of the wood in metres. */
  radius: number
  /** Index of a node earlier in the list. */
  parent: number
  kids?: readonly number[]
  [key: string]: unknown
}
/** Typed arrays only, so a rig can be cloned, stored or sent from a worker. */
export interface LimbRig {
  readonly joints: number
  readonly box: ArrayLike<number>
  /** The limb number of every shoot, in the order given. */
  readonly shootLimb: Float32Array
  readonly [key: string]: unknown
}
export function growLimbs(nodes: readonly LimbNode[], options?: {
  /** Height in metres up to which wood can bend. Defaults to 2.8. */
  reach?: number
  /** Wood thicker than this radius stays rigid. Defaults to 0.05 m. */
  solid?: number
  /** Shorter twigs follow their parent. Defaults to 0.16 m. */
  shortest?: number
  /** Leafy ends with a few outer points each. They bend on a joint of their own. */
  shoots?: readonly {at: readonly [number,number,number], points: readonly (readonly [number,number,number])[]}[]
}): LimbRig
/** The limb number of every group of points: 0 is rigid, the fraction lies between two joints. */
export function bindLimbs(rig: LimbRig, points: ArrayLike<number>, options?: {stride?: number, offset?: number, group?: number}): Float32Array

export interface LimbBody {
  id: unknown
  /** The lowest point of a capsule in world metres. */
  x: number
  y: number
  z: number
  radius: number
  /** Full length, both caps included. */
  height: number
  /** Axis of the capsule. Defaults to +Y. */
  up?: ArrayLike<number> | {x: number, y: number, z: number}
}
export interface LimbPlant {
  rig: LimbRig | null
  /** World to plant, column major. */
  inverse: ArrayLike<number> & {[index: number]: number}
  /** Written by the motion: -1 at rest, otherwise an index into `slots`. */
  slot: number
}
export interface LimbState {
  /** Wood samples a body touches, limbs away from rest and the largest turn in radians. */
  contacts: number
  bent: number
  angle: number
}
export interface LimbMotion {
  readonly poses: Float32Array
  readonly joints: number
  readonly capacity: number
  readonly slots: readonly {readonly index: number, readonly first: number, readonly plant: LimbPlant | null, /** Grows with every new pose. */ readonly version: number}[]
  readonly state: Readonly<LimbState>
  readonly moving: boolean
  /** Returns false while nobody is near and everything rests. */
  update(seconds: number, bodies: readonly LimbBody[], plants: readonly LimbPlant[], count?: number): boolean
  /** Where a resting point of a plant is now. */
  locate(slot: number, limb: number, x: number, y: number, z: number, out?: number[]): number[]
  reset(plants?: readonly LimbPlant[]): void
}
export function createLimbMotion(rigs: readonly (LimbRig | null | undefined)[], options?: {
  /** Plants that can move at once. Defaults to 4. */
  capacity?: number
  /** Bodies that count. Defaults to 4. */
  bodies?: number
  /** Seconds of its own way that a body pushes ahead. Defaults to 0.14. */
  recovery?: number
  /** Fixed step of the springs in seconds. */
  tick?: number
}): LimbMotion
