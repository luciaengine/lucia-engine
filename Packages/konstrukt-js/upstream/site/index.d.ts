import type { BufferGeometry, Group, Material, Matrix4, MeshStandardMaterial, Vector3 } from 'three'

export type SiteMaterial = 'pole' | 'plank' | 'timber' | 'rope' | 'concrete' | 'brickwork' | 'brick' | 'rebar' | 'iron' | 'earth' | 'felt' | 'render' | 'panel' | (string & {})
/** Level of the ground in the frame of the part. */
export type SiteGround = (x: number, z: number) => number
type Point = readonly number[]
/** One factor, or one for each of red, green and blue. */
export type SiteTint = number | readonly [number, number, number]
interface Piece { tint?: SiteTint; shift?: number; courses?: boolean }

export class Sitework {
  /** `sides` of a pole, 7 by default. `lashings: false` leaves out the ropes for views from far away. */
  constructor(options?: { seed?: number; sides?: number; lashings?: boolean })
  frame: Matrix4
  at(matrix?: Matrix4 | null): this
  skin(material: SiteMaterial, rows: [Vector3, Vector3, number, number][][], tint?: SiteTint): this
  /** Flat convex face, corners anticlockwise as seen from outside. */
  face(material: SiteMaterial, points: readonly (Point | Vector3)[], options?: { tint?: SiteTint; grain?: Point; shift?: number }): this
  /** Convex face with a thickness. `depth` leads from the outer face to the back. */
  slab(material: SiteMaterial, points: readonly Point[], depth: Point, options?: { tint?: SiteTint; grain?: Point; shift?: number }): this
  block(material: SiteMaterial, centre: Vector3, x: Vector3, y: Vector3, z: Vector3, options?: Piece): this
  box(material: SiteMaterial, x: number, y: number, z: number, w: number, h: number, d: number, options?: Piece): this
  beam(material: SiteMaterial, a: Point, b: Point, w?: number, h?: number, options?: Piece): this
  pole(material: SiteMaterial, a: Point, b: Point, r0?: number, r1?: number, options?: { bow?: number; sides?: number; tint?: number }): this
  lash(p: Point, a: Point, b: Point, r?: number): this
  geometries(): Map<string, BufferGeometry>
  /** One geometry for a plain material with `vertexColors`: tone of the material times tint of the piece, linear. */
  painted(tones?: Readonly<Record<string, readonly [number, number, number]>>): BufferGeometry
  toGroup(materials: Readonly<Record<string, Material>>): Group
}
/** Mean linear colour of every material. */
export const siteTones: Readonly<Record<string, readonly [number, number, number]>>
export function poleScaffold(s: Sitework, options: { from?: number; to: number; height: number; gap?: number; width?: number; bay?: number; lift?: number; ground?: SiteGround; boards?: number; missing?: number; ladders?: boolean }): number[]
export function concreteFrame(s: Sitework, options: { from?: number; to: number; depth: number; bays: number; rows?: number; levels: readonly number[]; done?: (bay: number) => number; filled?: number }): void
export function hoarding(s: Sitework, options: { from?: number; to: number; z?: number; height?: number; gate?: readonly [number, number]; ground?: SiteGround; board?: number }): void
export function brickStack(s: Sitework, options?: { x?: number; y?: number; z?: number; length?: number; width?: number; layers?: number; brick?: readonly [number, number, number] }): void
export function boardStack(s: Sitework, options?: { x?: number; y?: number; z?: number; length?: number; across?: number; layers?: number; board?: readonly [number, number] }): void
export type ShedEnd = 'boards' | 'gable' | 'render' | 'open'
/** Long shed on posts, open to the front. `eave` is the top of the wall plate, the ridge lies `rise` above it. `ends` for both, or [left, right]. */
export function openShed(s: Sitework, options?: { x?: number; y?: number; z?: number; length?: number; depth?: number; eave?: number; rise?: number; bay?: number; roof?: 'felt' | 'boards'; back?: 'boards' | 'open'; ends?: ShedEnd | readonly [ShedEnd, ShedEnd]; overhang?: number; stock?: number; ground?: SiteGround; tint?: SiteTint; detail?: 'full' | 'low' }): void
/** Drying stack of sawn boards along x, centred at `x`, `z`. Returns its height without the cover. */
export function lumberStack(s: Sitework, options?: { x?: number; y?: number; z?: number; length?: number; width?: number; layers?: number; board?: readonly [number, number]; sticker?: readonly [number, number]; cover?: boolean; leaning?: number; tint?: SiteTint; detail?: 'full' | 'low' }): number
/** Plain painted panel on posts with struts behind. */
export function billboard(s: Sitework, options?: { x?: number; y?: number; z?: number; width?: number; height?: number; up?: number; tint?: SiteTint; ground?: SiteGround; detail?: 'full' | 'low' }): void
/** Boarded hut with a door and a window in its front. `door` and `window` are places along the front from 0 to 1, or false. `eave` is the lower edge of the roof at the wall. */
export function gardenHut(s: Sitework, options?: { x?: number; y?: number; z?: number; length?: number; depth?: number; eave?: number; rise?: number; form?: 'gable' | 'lean'; roof?: 'felt' | 'boards' | 'metal'; door?: number | false; window?: number | false; overhang?: number; board?: number; tint?: SiteTint; trim?: SiteTint; pipe?: boolean; ground?: SiteGround; detail?: 'full' | 'low' }): void
/** Round posts with woven wire along x. `mesh` is the width of a mesh, 0 leaves the straight wires only. */
export function wireFence(s: Sitework, options: { from?: number; to: number; z?: number; height?: number; bay?: number; mesh?: number; gate?: readonly [number, number]; ground?: SiteGround; tint?: SiteTint; detail?: 'full' | 'low' }): void
export function heap(s: Sitework, options?: { x?: number; z?: number; radius?: number; height?: number; material?: SiteMaterial; ground?: SiteGround; seed?: number }): void
export function derrick(s: Sitework, options?: { x?: number; y?: number; z?: number; height?: number; jib?: number; turn?: number; hook?: number; guy?: number; load?: boolean }): { hook: number[] }
/** Needs a browser canvas. */
export function createSiteMaterials(): Record<string, MeshStandardMaterial>

export type SitePoint = [number, number, number]
export interface LadderRoute { start: SitePoint; end: SitePoint }
export interface TimberLadderOptions {
  x?: number; y?: number; z?: number; heading?: number; height?: number; run?: number
  rungs?: 'round' | 'split'; age?: number; detail?: 'full' | 'low'
}
export function timberLadder(s: Sitework, options?: TimberLadderOptions): LadderRoute
export interface TimberScaffoldOptions {
  bays?: number; lifts?: number; bay?: number; lift?: number; gap?: number
  form?: 'straight' | 'corner' | 'tower'; age?: number; irregularity?: number
  ladderBays?: readonly number[]; rungs?: 'round' | 'split'; detail?: 'full' | 'low'
  decks?: boolean; braces?: boolean; guards?: boolean; toeBoards?: boolean; putlogHoles?: boolean; hoist?: boolean
}
interface ScaffoldLocation { bay: number; lift: number }
export interface TimberScaffoldData {
  decks: (ScaffoldLocation & { corners: SitePoint[] })[]
  ladders: (ScaffoldLocation & LadderRoute)[]
  holes: (ScaffoldLocation & { centre: SitePoint; back: SitePoint })[]
}
export function timberScaffold(s: Sitework, options?: TimberScaffoldOptions): TimberScaffoldData
