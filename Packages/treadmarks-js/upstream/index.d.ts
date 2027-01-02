import type { DataTexture, Object3D, Points, Quaternion, Vector2, Vector3, Vector4 } from 'three'

export type SurfaceMaterial =
  | 'stone'
  | 'asphalt'
  | 'earth'
  | 'grass'
  | 'leaves'
  | 'mud'
  | 'sand'
  | 'wetSand'
  | 'snow'
  | 'water'

export type TyreKind = 'bike' | 'van' | 'truck' | 'unimog' | (string & {})

export interface ContactFrame {
  position: Vector3
  up: Vector3
  forward: Vector3
  right: Vector3
}

export interface Footing {
  sinkDepth?: number
  excavated?: number
  grip?: number
  slide?: number
  resistance?: number
}
export interface SurfaceQuery extends ContactFrame, Footing {
  material: SurfaceMaterial
  hard: boolean
  submerged: boolean
  depth: number
  cover: number
  wet: number
}

export interface CoatingState {
  water: number
  mud: number
  snow: number
  leaves: number
  transferWater: number
  transferMud: number
  transferSnow: number
  transferLeaves: number
  pressure: number
}

export interface FootfallSurfaceQuery extends SurfaceQuery {
  time: number
  side: -1 | 1
  speed: number
  age: number
  landing: boolean
  impact: number
}

export interface FootfallContact extends FootfallSurfaceQuery, CoatingState {
  id: number
}

export interface FootfallState {
  pos: Vector3
  dir: Vector3
  speed?: number
  heading?: number
  paused?: boolean
}

export type FootJoint = Vector3 | Object3D | null | undefined
export type FeetProvider = () => readonly [FootJoint, FootJoint]
export type FootfallSampler = (hit: FootfallSurfaceQuery, state: FootfallState) => boolean

export interface FootfallStreamOptions {
  feet?: FeetProvider
  sample: FootfallSampler
  onStep: (hit: FootfallContact) => void
}

export interface FootfallStream {
  update(state: FootfallState, dt: number, time: number, grounded?: boolean): void
  reset(): void
}

export function footfallStream(options: FootfallStreamOptions): FootfallStream

export interface TyreWheel {
  id: number
  kind: TyreKind
  radius: number
  width: number
  front?: boolean
  occupied?: boolean
  parked?: boolean
  /** Signed radians per second. Positive turns move the tyre forward. */
  angularSpeed?: number
  position: Vector3
  up: Vector3
  forward: Vector3
  axle?: Vector3
  center?: Vector3
}

export interface WheelContactGeometry {
  axle: Vector3
  center: Vector3
  radius: number
  width: number
}

export function wheelContactPoint(wheel: WheelContactGeometry, normal: Vector3, out: Vector3): Vector3

export interface TyreSurfaceQuery extends ContactFrame, Footing {
  position: Vector3
  up: Vector3
  material: SurfaceMaterial
  hard: boolean
  submerged: boolean
  depth: number
  cover: number
  wet: number
  tyre: true
  id: number
  kind: TyreKind
  front?: boolean
  width: number
  radius: number
  pitch: number
  age: number
  speed: number
  time: number
  sector: number
  reverse: boolean
  slip: number
  spinSpeed: number
  travel: number
}

export interface TyreRollContact extends TyreSurfaceQuery, CoatingState {
  forward: Vector3
  right: Vector3
  gap: number
}

export interface TyreReader {
  visit(visitWheel: (wheel: TyreWheel) => void): void
}

export interface TyreStreamStats {
  sampled: number
  rejected: number
  emitted: number
  maxGap: number
}

export interface TyreStreamOptions<TState extends object = TyreUpdateState> {
  capacity?: number
  sample: (hit: TyreSurfaceQuery, state: TState, wheel: TyreWheel) => boolean
  onRoll: (hit: TyreRollContact) => void
}

export interface TyreUpdateState {
  paused?: boolean
}

export interface TyreStream<TState extends object = TyreUpdateState> {
  stats: TyreStreamStats
  update(reader: TyreReader, state: TState, dt: number, time: number, grounded?: boolean): void
  reset(): void
}

export function tyreStream<TState extends object = TyreUpdateState>(options: TyreStreamOptions<TState>): TyreStream<TState>

export interface SoleContact {
  time: number
  side: number
  material: SurfaceMaterial
  hard?: boolean
  submerged?: boolean
  wet?: number
  depth?: number
  cover?: number
  impact?: number
  water?: number
  mud?: number
  snow?: number
  leaves?: number
  transferWater?: number
  transferMud?: number
  transferSnow?: number
  transferLeaves?: number
  pressure?: number
}

export interface Soles {
  touch(hit: SoleContact): void
  reset(): void
}

export function createSoles(): Soles

export interface ImprintMap {
  u: number
  v: number
  ax: number
  az: number
  bx: number
  bz: number
}

export interface ImprintCommon {
  age: number
  pressure: number
  water: number
  mud: number
  snow: number
  leaves?: number
  side: number
  heel: number
  breadth: number
}

export interface ImprintMark extends ImprintMap, ImprintCommon {
  tyre: boolean
  pitch?: number
  length?: number
  profile?: number
  wheelId?: number
  sector?: number
  reverse?: boolean
}

export interface ImprintContactData extends ImprintCommon {
  leaves: number
  tyre: boolean
  pitch: number
  length: number
  profile: number
  wheelId: number
  sector: number
  reverse: boolean
}

export interface ImprintSourceContact {
  tyre?: boolean
  id?: number
  position?: Vector3
  up?: Vector3
  forward?: Vector3
  right?: Vector3
  material?: SurfaceMaterial
  hard?: boolean
  submerged?: boolean
  wet?: number
  depth?: number
  cover?: number
  time?: number
  speed?: number
  landing?: boolean
  impact?: number
  age?: number
  pressure?: number
  side?: number
  water?: number
  mud?: number
  snow?: number
  leaves?: number
  width?: number
  pitch?: number
  kind?: TyreKind
  sector?: number
  reverse?: boolean
  transferWater?: number
  transferMud?: number
  transferSnow?: number
  transferLeaves?: number
}

export function imprintFromContact<T extends Partial<ImprintMap>>(
  hit: ImprintSourceContact,
  mark: T,
): T & ImprintContactData
export function imprintFromContact(hit: ImprintSourceContact): ImprintContactData & Partial<ImprintMap>

export interface ImprintTile {
  x: number
  z: number
  pixels: Uint8Array
}

export function imprintTile(
  tile: ImprintTile,
  mark: ImprintMark,
  film: boolean,
  edge: number,
  rate: number,
  traceDuration: number,
): void

export const imprintFilmGLSL: string
export const waterLife: number
export const mudLife: number
export const snowLife: number

export interface ImpactUniforms {
  impactCount: { value: number }
  impacts: { value: Vector4[] }
  impactRadius: { value: Float32Array }
}

export interface ImpactWaves {
  impact(position: Vector3, energy: number, age?: number): void
  update(dt: number): void
  uniforms: ImpactUniforms
  reset(): void
}

export function impactWaves(): ImpactWaves
export const impulseNormals: string
export const maxRings: 12

export const materialKinds: Readonly<{
  dust: 0
  leaf: 1
  clod: 2
  drop: 3
  snow: 4
  chunk: 5
  sand: 6
  slurry: 7
}>

export type ParticleKind = typeof materialKinds[keyof typeof materialKinds]

export interface GroundEffectStats {
  alive: number
  peak: number
  steps: number
  landings: number
  rings: number
  emitted: Uint32Array
}

export interface ParticleBasis extends Footing {
  slip?: number
  right: Vector3
  forward: Vector3
  width?: number
  depth?: number
}

export interface GroundEffectsOptions {
  capacity?: number
  seed?: number
  gravity?: number
}

export interface GroundEffects {
  cloud: Points
  stats: GroundEffectStats
  uniforms: ImpactUniforms
  tyre(
    kind: ParticleKind,
    amount: number,
    light: number,
    basis: ParticleBasis,
    speed: number,
    lag: number,
    origin: Vector3,
    normal: Vector3,
    random?: () => number,
  ): void
  wheel(hit: WheelEffectHit, light?: number, dt?: number): void
  footfall(hit: FootfallEffectHit, light?: number, dt?: number): void
  scuff(hit: ScuffHit, light?: number, dt?: number): void
  ring(at: Vector3, energy: number, age?: number): void
  clear(): void
  update(dt: number): void
  dispose(): void
}

export function createGroundEffects(parent: Object3D, options?: GroundEffectsOptions): GroundEffects

export interface WheelEffectHit extends ContactFrame, Footing {
  spinSpeed?: number
  slip?: number
  position: Vector3
  up: Vector3
  speed: number
  material: SurfaceMaterial
  depth: number
  wet: number
  width: number
  cover: number
  age: number
  submerged?: boolean
}

export interface ScuffHit extends ContactFrame, Footing {
  kind?: string
  width?: number
  material: SurfaceMaterial
  submerged?: boolean
  speed: number
  age?: number
}

export interface FootfallEffectHit extends ScuffHit {
  side: number
  speed: number
  impact: number
  material: SurfaceMaterial
  landing: boolean
  age?: number
  wet?: number
  depth?: number
  cover?: number
}

export type StepSoundMaterial = 'water' | 'snow' | 'mud' | 'leaves' | 'asphalt' | 'stone' | 'grass' | 'earth' | 'sand' | 'wetSand'

export interface FootstepSoundHit extends Footing {
  tyre?: boolean
  spinSpeed?: number
  speed?: number
  submerged?: boolean
  id: number
  material: SurfaceMaterial
  depth: number
  landing?: boolean
  impact?: number
  age?: number
}

export function fillStep(data: Float32Array, rate: number, key: StepSoundMaterial, variant: number, sinkDepth?: number): void
export const duration: 0.31
export function footSound(
  ctx: AudioContext,
  bus?: AudioNode,
  track?: (source: AudioBufferSourceNode, nodes: GainNode[]) => void,
): { (hit: FootstepSoundHit): void; dispose(): void }

export interface GroundPoint {
  height: number
  normal: [number, number, number]
  material: SurfaceMaterial
  hard: boolean
  wet: number
  cover: number
  waterDepth: number
  sinkDepth: number
  resistance: number
  slide: number
  grip: number
}

export interface ProjectedMark {
  x: number
  z: number
  dx: number
  dz: number
  fromX?: number
  fromZ?: number
}

export interface SurfaceStamp extends ProjectedMark {
  kind: 'foot' | 'tyre' | 'body' | 'sledge'
  width?: number
  length?: number
  pressure: number
  impact: number
  side: -1 | 1
  drag: boolean
  travel: number
  slip: number
}

export interface ContactGround {
  surfaceAt(x: number, z: number, out: { normal: [number, number, number] }): GroundPoint | null
  stamp(mark: SurfaceStamp): boolean
}

export interface GroundHit extends ContactFrame, Footing {
  kind?: string
  tyre?: boolean
  pressure?: number
  width?: number
  length?: number
  pitch?: number
  side?: number
  impact?: number
  landing?: boolean
  drag?: boolean
  travel?: number
  slip?: number
  submerged?: boolean
  hard?: boolean
  material?: SurfaceMaterial
  cover?: number
  wet?: number
  depth?: number
}

export interface GroundContactsOptions<T extends GroundHit = GroundHit> {
  ground: ContactGround
  project(hit: T, mark: ProjectedMark): void
  place(hit: T, sample: GroundPoint): void
}

export interface GroundContacts<T extends GroundHit = GroundHit> {
  sample(hit: T): boolean
  press(hit: T): boolean
}
export function createGroundContacts<T extends GroundHit = GroundHit>(options: GroundContactsOptions<T>): GroundContacts<T>

export * from './terrain/index.js'

/** A rolling body. Without a width it is a ball, otherwise a wheel turning about its local X axis. */
export interface RollingBody {
  /** Borrowed. Read on every call. */
  position: Vector3
  quaternion: Quaternion
  radius: number
  width?: number
  /** Curvature across a wheel, one over metres. */
  crown?: number
}
export const pieceState: { readonly free: 0; readonly stuck: 1; readonly falling: 2; readonly lying: 3 }
export interface PickupPiece {
  readonly state: 0 | 1 | 2 | 3
  /** The host's own number for this piece. */
  readonly ref: number
  readonly length: number
  readonly breadth: number
  /** Fixed in the frame of the body while stuck. Local Y points into the body, local Z along the piece. */
  readonly anchor: Vector3
  readonly heading: Quaternion
  readonly position: Vector3
  readonly quaternion: Quaternion
  /** Curvature along the roll and across it, one over metres, and the angle from local X to the axle. */
  readonly curve: number
  readonly cross: number
  readonly axle: number
  /** Share that has let go, and the direction in the piece where it starts. */
  readonly peel: number
  readonly edge: number
  /** One against the body, zero once it is free in the air. */
  readonly grip: number
  /** Turns of the body since it was caught. */
  readonly turned: number
  readonly yaw: number
  /** Zero to one over the last centimetres of the fall. */
  readonly near: number
  readonly phase: number
}
export interface PickupHost {
  /** Ground below a stuck piece. NaN for none. */
  height(x: number, z: number): number
  /** Fill the pose in which a piece would lie here. Angles in YXZ order. */
  rest(piece: PickupPiece, x: number, z: number, yaw: number, out: { y: number; tilt: number; roll: number }): void
  /** Return true to take the piece over. Otherwise it stays in the pool as lying. */
  land(piece: PickupPiece): boolean
}
export interface Pickup {
  readonly pieces: readonly PickupPiece[]
  readonly stats: { readonly stuck: number; readonly falling: number; readonly lying: number; readonly caught: number; readonly shed: number }
  readonly active: boolean
  /** Stick a piece at its world pose to the body. Null without room or contact. Pass a lying piece to catch it again. */
  grab(body: RollingBody, ref: number, position: Vector3, quaternion: Quaternion, length: number, breadth: number, strength?: number, piece?: PickupPiece | null): PickupPiece | null
  /** One tick after the body moved. Null if there is no body. */
  update(dt: number, body: RollingBody | null, host: PickupHost): void
  /** Write the world poses of stuck pieces for the pose that is drawn. */
  follow(body: RollingBody): void
  release(piece: PickupPiece): void
  /** Free a slot without a fall. */
  drop(piece: PickupPiece): void
  letGo(): void
  /** Call after the body jumped, so the jump is not read as speed. */
  teleport(): void
  clear(): void
  /** The seeded sequence of this pool. */
  random(): number
}
export function createPickup(options?: {
  capacity?: number
  /** Most pieces on the body at a time. */
  limit?: number
  seed?: number
  gravity?: number
  /** Terminal speed of a falling piece in metres per second. */
  fallSpeed?: number
}): Pickup

/** A contact on hard ground. Distances in metres. */
export interface SurfaceContact {
  x: number
  z: number
  /** Heading of the wheel or runner. Defaults to -z. */
  dx?: number
  dz?: number
  kind?: 'tyre' | 'runner' | 'ball'
  /** `road` is a grooved car tyre, `truck` a field tyre with lugs. */
  tread?: 'road' | 'truck'
  width?: number
  length?: number
  /** Metres between two blocks around the wheel. */
  pitch?: number
  /** Metres of tread that came round since the start. Forwards is positive. */
  travel?: number
  /** Share of the way that slides, if the wheel gives no `travel`. 1 is a locked wheel. */
  slip?: number
  /** 1 is the usual wheel load. */
  load?: number
  /** Soil and water on the tread, from 0 to 1. */
  soil?: number
  water?: number
}
/** What one call of `drag` did. The record is reused. */
export interface SurfaceSlide {
  /** Metres of sliding. */
  readonly slip: number
  /** Warmth of the sliding rubber, from 0 to 1. */
  readonly heat: number
  /** Square metres of new rubber at full cover. */
  readonly rubber: number
  readonly x: number
  readonly z: number
  readonly dirX: number
  readonly dirZ: number
}
export interface SurfaceShares { rubber: number; soil: number; water: number; scratch: number }
export interface SurfaceMarks {
  /** Linear RGBA8: rubber, soil, water, scratch. */
  readonly texture: DataTexture
  readonly x: number
  readonly z: number
  readonly width: number
  readonly length: number
  readonly cell: number
  /** The covered part of z, from and to. */
  readonly extent: Vector2
  readonly loop: number
  /** Strokes that can still be drawn again. */
  readonly strokes: number
  /** Centres a map with a `loop` on a new z. What was marked there before is drawn again. */
  follow(z: number): void
  /** Strokes drawn so far stay through `clear`. Needs a `loop`. False forgets all strokes. */
  keep(on?: boolean): void
  /** Something still dries. */
  readonly drying: boolean
  readonly active: boolean
  drag(slot: number, contact: SurfaceContact, end?: boolean): SurfaceSlide
  /** Dries water and fades marks. Once per simulation step. */
  update(seconds: number): void
  fill(paint: (x: number, z: number, out: SurfaceShares) => void): void
  read(x: number, z: number, out?: SurfaceShares): SurfaceShares | null
  /** Uploads what changed. Once per picture, before drawing. Returns bytes. */
  flush(renderer: object): number
  clear(): void
  dispose(): void
}
/** Marks on ground too hard to dent, for any receiver that maps to a plane. */
export function createSurfaceMarks(options?: {
  /** Centre of the covered rectangle. */
  x?: number
  z?: number
  width?: number
  length?: number
  cell?: number
  contacts?: number
  seed?: number
  /** Seconds until a full film of water has dried. */
  drying?: number
  /** Seconds until the darkest mark has gone. */
  fading?: number
  /** Share of rubber that a slide leaves. 0 for hard wheels. */
  rubber?: number
  /** Length after which the road repeats, in metres. The map then wanders along z with `follow`. */
  loop?: number
  /** Strokes to remember around the loop. Defaults to 6000. */
  history?: number
}): SurfaceMarks
export const surfaceMarksGLSL: string
