import type { CollectionSpecs } from './generated/plans.js'
/** Rigid, right-handed local frame in metres. Arrays read X, Y, Z. */
export type Point = [number, number, number]
export type Pair = [number, number]
export type Matrix = [number, number, number, number, number, number, number, number,
  number, number, number, number, number, number, number, number]
export interface Frame { origin: Point, x: Point, y: Point, z: Point }
export interface Panel { id: string, at: Point, width: number, height: number, rig?: string, yaw?: number, arcRadius?: number }
// Core kinds. Collection kinds come from the generated CollectionSpecs.
interface Specs extends CollectionSpecs {
  hoe: ['garden', {}, {socket: number, shaftRadius: number}]
  shovel: ['garden', {}, {socket: number, shaftRadius: number}]
  broom: ['garden', {}, {socket: number, shaftRadius: number}]
  bucket: ['garden', {handle: number, fill: number}, {pivot: Point, capacity: number, radius: number, topRadius: number, base: number, lip: number}]
  hose: ['garden', {}, {radius: number, length: number, path: Point[]}]
  hoseReel: ['garden', {turn: number}, {pivot: Point, radius: number}]
  stepLadder: ['garden', {fold: number}, {length: number, angle: number, pad: number}]
  toolRack: ['garden', {}, {spacing: number, count: number}]
  foldingTable: ['market', {fold: number}, {length: number, width: number, height: number, top: number, frameX: number, footZ: number, openAngle: number, closedAngle: number}]
  stool: ['market', {}, {seatHeight: number, seatRadius: number, footRadius: number, seatThickness: number, stackPitch: number, stackYaw: number, legRadius: number}]
  mug: ['market', {}, {radius: number, base: number, lip: number, capacity: number, handleReach: number}]
  basket: ['market', {}, {bottom: Pair, rim: Pair, bodyHeight: number, handleRise: number, baseY: number, capacity: number}]
  fruitCrate: ['market', {}, {length: number, width: number, stackPitch: number, capacity: number, grid: Pair, pitch: Pair, gripWidth: number}]
  sack: ['market', {}, {capacity: number, height: number, width: number, tieY: number, baseY: number, baseRadius: number, shoulderY: number}]
  scale: ['market', {load: number}, {capacity: number, platformY: number, dialRadius: number, dialCenter: Point, needleLength: number}]
  handcart: ['market', {distance: number, steer: number}, {bed: Point, wheelRadius: number, wheelCenterY: number, wheelTrack: number, wheelbase: number, rearZ: number, frontZ: number, handleY: number, handleZ: number, turnPivot: Point, capacity: number}]
  gloves: ['market', {}, {pairSpacing: number, palmHeight: number, fingerLength: number}]
  milkCan: ['market', {}, {radius: number, base: number, lip: number, height: number, capacity: number, handleY: number}]
  bottle: ['market', {}, {capacity: number, radius: number}]
  chalkboard: ['market', {fold: number}, {length: number, angle: number}]
  marketStall: ['market', {}, {counterHeight: number, counter: Pair}]
  wireBin: ['street', {pull: number}, {opening: Point, insertPull: number, clearance: Point}]
  ashBin: ['street', {lid: number}, {radius: number, body: Point, panel: Pair}]
  dustbin: ['street', {lid: number}, {radius: number, bodyHeight: number, handleSpan: number, capacity: number}]
  mailbox: ['street', {flap: number}, {slot: Pair, slotHeight: number, postHeight: number, flapPivot: Point}]
  bikeRack: ['street', {}, {slots: number, slotCenters: Pair, wheelRadius: number, wheelWidth: number, entryZ: number, stopZ: number}]
  bikeHoop: ['street', {}, {width: number, height: number, pipeRadius: number}]
  bollard: ['street', {}, {height: number, baseRadius: number, shaftRadius: number}]
  posterStand: ['street', {}, {display: Pair, displayCenter: Point}]
  posterColumn: ['street', {}, {radius: number, panelHeight: number}]
  timetable: ['street', {}, {panel: Pair, panelCenter: Point}]
  stopSign: ['street', {}, {signCenter: Point, signRadius: number, nameCenter: Point}]
  newsBox: ['street', {hatch: number}, {hatchPivot: Point, displayCenter: Point}]
  phoneBooth: ['street', {door: number}, {doorway: Pair, doorPivot: Point, insidePhone: Point}]
  handPump: ['street', {stroke: number}, {footSpan: number, spout: Point, leverPivot: Point, leverLength: number}]
  wheelbarrow: ['garden', {lift: number, distance: number, load: number}, {radius: number, axle: Point, feet: Point, grip: Point, capacity: number}]
  spade: ['garden', {}, {socket: number, shaftRadius: number}]
  rake: ['garden', {}, {socket: number, shaftRadius: number}]
  wateringCan: ['garden', {tilt: number, fill: number}, {radius: number, base: number, lip: number, capacity: number, outlet: Point}]
  crate: ['garden', {bottles: number}, {stackPitch: number, grid: Pair, pitch: Pair, gripWidth: number, capacity: number}]
  foldingChair: ['garden', {fold: number}, {halfRail: number, openAngle: number, closedAngle: number, foot: number, seatDepth: number}]
}
export type Kind = keyof Specs
export type Family = Specs[Kind][0]
export type InFamily<F extends Family> = { [K in Kind]: Specs[K][0] extends F ? K : never }[Kind]
export type State<K extends Kind = Kind> = Specs[K][1] & { up: Point }
export type Measures<K extends Kind = Kind> = Specs[K][2] & { panels?: Panel[] }
export type Finish = 'pine' | 'oxblood' | 'sea' | 'butter' | 'sage' | 'ivory' | 'ink' | `#${string}`
export type Construction = 'riveted' | 'welded'
export interface Style {
  region?: string
  year?: number
  finishes?: readonly Finish[]
  construction?: Construction
  kinds?: readonly Kind[]
  availability?: Partial<Record<Kind, false | { from?: number, until?: number, regions?: readonly string[] }>>
}
export interface PlanOptions<K extends Kind = Kind> {
  id?: string
  seed?: number
  style?: Style
  finish?: Finish
  repaired?: boolean
  wear?: number
  path?: K extends 'hose' ? Point[] : never
  /** Dimensions in metres or whole item counts. Set cane or tray to 1 to select that variant. `bar` is the reach of the wagon pole, `split` 0 stacks round logs. */
  measures?: K extends 'foldedNewspaper' ? Partial<Pick<Measures<'foldedNewspaper'>, 'copies'>> :
    K extends 'woodenBarrow' ? Partial<Pick<Measures<'woodenBarrow'>, 'planks'>> :
    K extends 'suitcase' ? Partial<Pick<Measures<'suitcase'>, 'cane'>> :
    K extends 'foldedTowels' ? Partial<Pick<Measures<'foldedTowels'>, 'towels'>> :
    K extends 'teaService' ? Partial<Pick<Measures<'teaService'>, 'tray'>> :
    K extends 'hewnBeam' ? Partial<Measures<'hewnBeam'>> : K extends 'ladderWagon' ? Partial<Pick<Measures<'ladderWagon'>, 'bar'>> : K extends 'logStack' ? Partial<Pick<Measures<'logStack'>, 'split'>> : never
  state?: Partial<State<K>>
}
export interface Plan<K extends Kind = Kind> {
  revision: 1
  attachment?: { mode: 'hung' | 'leaning' | 'mounted', fixture: string }
  kind: K
  family: Specs[K][0]
  id: string
  seed: number
  size: Point
  measures: Measures<K>
  style: {region: string, year: number, finish: Finish, construction: Construction, wear: number, repaired: boolean}
  state: State<K>
}
export interface Orientation { id: string, rig: string, position: Point, direction: Point, up: Point }
export interface Anchor extends Orientation { role: string }
export interface Contact extends Orientation { radius: number, active: boolean, role: 'ground' | 'wall' | 'hook' }
export interface Surface extends Orientation { size: Pair }
export interface Box extends Orientation { size: Point }
export interface Liquid { up: Point, level: number, radius: number, taper: number, base: number, litres: number, overflow: number }
/** A candle in the requested frame. Colour is sRGB and strength is relative to one candle. */
export interface Flame { id: string, position: Point, color: number, strength: number }
export interface PoseData<K extends Kind = Kind> {
  state: State<K>
  rigs: Record<string, Frame>
  anchors: Anchor[]
  contacts: Contact[]
  surfaces: Surface[]
  collision: Box[]
  spaces: Box[]
  water?: Liquid
  /** Litres the vessel holds or currently contains. */
  litres?: number
  cargo?: {litres: number, depth: number, heap: number}
  handleHeight?: number
  wheelAngle?: number
  foldAngle?: number
  needleAngle?: number
  turnRadius?: number | null
  insertPullDistance?: number
  wheelSlots?: Array<{ id: string, x: number, radius: number, width: number }>
  glassSlot?: 'window'
  strokeAngle?: number
  /** Height of the water surface above the keel of a boat. */
  draught?: number
  flames?: Flame[]
  travel?: number
  bailAngle?: number
  resting?: boolean
}
export type Pose<K extends Kind = Kind> = PoseData<K> & (
  K extends 'poleLantern' | 'paperLantern' | 'lanternString' ? { flames: Flame[] } :
  K extends 'festivalCart' ? { travel: number, turnRadius: number | null } :
  K extends 'washingPlank' ? { bailAngle: number, resting: boolean } :
  K extends 'wateringCan' ? { water: Liquid & { outletHead: number } } :
  K extends 'bucket' ? { water: Liquid } :
  K extends 'handcart' ? { wheelAngle: number, turnRadius: number | null } :
  K extends 'wheelbarrow' ? { wheelAngle: number, cargo: {litres: number, depth: number, heap: number} } :
  K extends 'foldingTable' ? { foldAngle: number } :
  K extends 'scale' ? { needleAngle: number } :
  K extends 'wireBin' ? { insertPullDistance: number } :
  K extends 'handPump' ? { strokeAngle: number } : {})
export const kinds: readonly Kind[]
export const weinstrasse: Readonly<Required<Pick<Style, 'region' | 'year' | 'finishes' | 'construction'>>>
export function availableKinds(style?: Style): Kind[]
export function familyOf<K extends Kind>(kind: K): Specs[K][0]
export function familyOf(kind: string): Family | undefined
/** Slug of the collection that supplies a kind, undefined for a core kind. */
export function collectionOf(kind: string): string | undefined
export function planObject<K extends Kind>(kind: K, options?: PlanOptions<NoInfer<K>>): Plan<K>
export function checkPlan<K extends Kind>(plan: Plan<K>): Plan<K>
export function checkPlan(plan: unknown): Plan
export function readState<K extends Kind>(plan: Plan<K>, patch?: Partial<State<NoInfer<K>>>): State<K>
export function describeObject<K extends Kind>(plan: Plan<K>, patch?: Partial<State<NoInfer<K>>>, frame?: Frame): Pose<K>
export function toMatrix(frame: Frame): Matrix
export function waterPlane(measures: Pick<Measures<'wateringCan'>, 'base' | 'lip' | 'capacity' | 'radius'> & { topRadius?: number }, fill: number, up: Point): Liquid
