import type { BufferGeometry, Camera, ColorRepresentation, DataTexture, Group, InstancedMesh, Mesh, MeshStandardMaterial, MeshStandardMaterialParameters, Vector3 } from 'three'

type Point = Vector3 | readonly [number, number, number]
/** [s, y] on a front, metres. */
export type WallPoint = readonly [number, number]
/** Any vertical working plane: s along the wall, y up, d out of it. `Frame` of `konstruktjs/facade` fits. */
export interface WallFrame { at(s: number, y: number, d?: number): Vector3 }

export type PlasterName =
  | 'smooth' | 'trowelSmoothed' | 'trowelDrawn' | 'trowelThrown'
  | 'sprayed' | 'crankSprayed' | 'trickled' | 'nested' | 'rodBeaten' | 'broomThrown'
  | 'stippled' | 'nailBoard' | 'scratched' | 'stoneFaced' | 'lambsTail' | 'erlwein'
  | 'combed' | 'broomed'
  | 'scoredAshlar' | 'ashlar' | 'diamondAshlar' | 'groovedRustication'
export type PlasterGroup = 'smooth' | 'thrown' | 'worked' | 'drawn' | 'ashlar'
export type PlasterDetail = 'ultra' | 'high' | 'medium' | 'low'
export type PlasterWeathering = 'new' | 'light' | 'moderate' | 'heavy'

/** Metres. `depth` is how far joints lie behind the face, `rise` the height of a diamond, `bond` the shift of every second course. */
export interface Ashlar { course: number; length: number; joint: number; depth: number; bevel: number; rise: number; bond: number; upright: boolean }
export interface PlasterFinish {
  readonly german: string
  readonly group: PlasterGroup
  readonly tile: string
  readonly colour: number
  /** First and last year of use, roughly. */
  readonly span: readonly [number, number]
  readonly peak: readonly [number, number]
  readonly regions: readonly string[]
  readonly uses: readonly string[]
  /** False where sources do not settle the name, look or date. */
  readonly sure: boolean
  readonly ashlar?: Readonly<Partial<Ashlar>>
}
/** Each from 0 to 1. */
export interface PlasterAge { cracks: number; patches: number; loss: number; damp: number; runoff: number; soot: number; fade: number }

export const plasterFinishes: Readonly<Record<PlasterName, PlasterFinish>>
export const plasterNames: readonly PlasterName[]
export const plasterWeathering: Readonly<Record<PlasterWeathering, Readonly<PlasterAge>>>
export const plasterDetail: Readonly<Record<PlasterDetail, { readonly size: number; readonly age: number; readonly steps: number; readonly near: number }>>
/** Finishes that fit, best first. */
export function pickPlasters(wanted?: { year?: number; region?: string; use?: string; sure?: boolean }): { name: PlasterName; score: number }[]

export interface PlasterTile {
  readonly name: string
  readonly size: number
  /** Metres covered by one repeat. */
  readonly width: number
  readonly height: number
  readonly rows: number
  readonly columns: number
  /** Metres from the deepest to the highest point. */
  readonly relief: number
  readonly slope: number
  readonly spread: number
  readonly pitch: number
  /** RGBA: slope along u, slope along v, height, tone. */
  readonly data: Uint8Array
}
export const tileNames: readonly string[]
export function plasterTile(name: string, options?: { size?: number; seed?: number }): PlasterTile
export function plasterAge(options?: { size?: number; seed?: number }): { readonly size: number; readonly data: Uint8Array }

export interface PlasterSet {
  tile(name: string, size?: number): PlasterTile & { readonly texture: DataTexture }
  age(size?: number): DataTexture
  sand(): DataTexture
  readonly bytes: number
  dispose(): void
}
export function createPlasterSet(options?: { seed?: number }): PlasterSet

export interface PlasterOptions extends Omit<MeshStandardMaterialParameters, 'color'> {
  finish?: PlasterName
  colour?: ColorRepresentation
  /** Undercoat, seen where paint has worn off and along the edge of losses. */
  base?: ColorRepresentation
  weathering?: PlasterWeathering
  age?: Partial<PlasterAge>
  seed?: number
  detail?: PlasterDetail
  /** Degrees by which the work is turned, 90 for an upright comb. */
  turn?: number
  /** Changes block measures or adds joints to any finish; `null` removes them. */
  ashlar?: Partial<Ashlar> | null
  masonry?: 'brick' | 'rubble'
  masonColour?: ColorRepresentation
  mortarColour?: ColorRepresentation
  /** Height of the ground, in world units, for damp and splashes. */
  ground?: number
  /** Reads the ground from a vertex attribute `plasterGround` instead. */
  groundAttribute?: boolean
  variation?: number
  /** World units in one metre. */
  unit?: number
  /** Where the joints start, in world units. */
  origin?: readonly [number, number, number]
  shared?: PlasterSet
}
export interface Plaster {
  readonly finish: PlasterFinish
  readonly ashlar: Ashlar | null
  readonly detail: PlasterDetail
  readonly tile: PlasterTile & { readonly texture: DataTexture }
  readonly seed: number
  /** For any flat wall, no UVs needed. */
  readonly material: MeshStandardMaterial
  /** Without upright joints, for reveals. */
  readonly reveal: MeshStandardMaterial
  /** For UVs in metres. */
  readonly curved: MeshStandardMaterial
  /** For UVs in metres, without drawn joints. */
  readonly plain: MeshStandardMaterial
  readonly age: PlasterAge
  setAge(change: Partial<PlasterAge>): void
  textureBytes(): number
  dispose(): void
}
export function createPlaster(options?: PlasterOptions): Plaster

export interface WallCorner { s: number; normal: Point; from?: number; to?: number; strip?: boolean }
/** Wedge-shaped blocks round an arch. Metres on the front, angles in degrees from the right. A `rise` above `r` makes it pointed; `r` is then half the width. */
export interface WallArch { s: number; y: number; r: number; rise?: number; from?: number; to?: number; width?: number; stones?: number }
export interface EdgeOptions { width?: number; cell?: number; bevel?: number; roughness?: number }
export interface PlasterEdge { path: readonly Point[]; a: Point | readonly Point[]; b: Point | readonly Point[]; start?: Point }

export function plasterRelief(options: { frame: WallFrame; outline: readonly WallPoint[]; holes?: readonly (readonly WallPoint[])[]; plaster: Plaster; lift?: number; ends?: boolean; corners?: readonly WallCorner[]; arches?: readonly WallArch[]; origin?: WallPoint }): Mesh<BufferGeometry, MeshStandardMaterial>
export function plasterEdges(plaster: Plaster, edges: readonly PlasterEdge[], options?: EdgeOptions): Mesh<BufferGeometry, MeshStandardMaterial>
export function openingEdge(frame: WallFrame, outline: readonly WallPoint[], options?: { d?: number; skipSill?: boolean }): PlasterEdge[]

export interface PlasterWall { readonly group: Group; readonly triangles: { readonly near: number; readonly far: number }; update(camera: Camera): void; dispose(): void }
export function createPlasterWall(options: { frame: WallFrame; outline: readonly WallPoint[]; holes?: readonly (readonly WallPoint[])[]; plaster: Plaster; reveal?: number; revealPlaster?: Plaster; corners?: readonly WallCorner[]; arches?: readonly WallArch[]; near?: number; edge?: EdgeOptions; skipSill?: boolean; origin?: WallPoint }): PlasterWall

/** A sheet of render with real thickness and a rounded rim: bands, infill between timbers, render that runs out against stone. Metres. */
export function createPlasterPanel(options: { frame: WallFrame; outline: readonly WallPoint[]; holes?: readonly (readonly WallPoint[])[]; plaster: Plaster; d?: number; thickness?: number; rim?: number; swell?: number; waver?: number; foot?: number; seed?: number }): Mesh<BufferGeometry, MeshStandardMaterial>
/** The band round an opening as an outline for `createPlasterPanel`, open at the sill. */
export function openingBand(outline: readonly WallPoint[], width?: number): WallPoint[]

export function wallUVs(geometry: BufferGeometry, options?: { crease?: number }): BufferGeometry

export interface SillStreak { frame: WallFrame; s: number; y: number; w: number; h?: number; d?: number; strength?: number }
export function createSillStreaks(places: readonly SillStreak[], options?: { strength?: number; seed?: number; colour?: readonly [number, number, number] }): { readonly mesh: InstancedMesh; setStrength(strength: number): void; dispose(): void }
