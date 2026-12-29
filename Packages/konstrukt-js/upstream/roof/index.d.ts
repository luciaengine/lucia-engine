import type { BufferGeometry, Color, Group, Material, Matrix4, Vector3 } from 'three'

/**
 * Steps any roof into overlapping courses: cuts every triangle at multiples of `course` in its V coordinate, V being metres up the slope,
 * and lifts the lower edge of each strip by `lift` metres. Curved roofs work too. Returns a new geometry; the lower side of the roof is not kept.
 */
export function courses(geometry: BufferGeometry, course: number, lift?: number): BufferGeometry
export interface Valley { a: Vector3; b: Vector3; n1: Vector3; n2: Vector3 }
/** Finds every sloping line where two roof slopes meet hollow, even if they simply run through each other. Takes a geometry or a flat list of corners, nine numbers per triangle. `upward` is the smallest upward part of a normal, `area` the smallest triangle in square metres. */
export function findValleys(source: BufferGeometry | ArrayLike<number>, options?: { upward?: number; area?: number; touch?: number; shortest?: number }): Valley[]
/** Four-cornered faces of sheet-metal gutters in valleys, for your own mesh. `width` of one wing, `lift` above the slope. */
export function valleyFaces(valleys: readonly Valley[], options?: { width?: number; lift?: number; welt?: number }): Vector3[][]
/** The same gutters as one geometry with UVs in metres. */
export function valleyGutters(valleys: readonly Valley[], options?: { width?: number; lift?: number; welt?: number }): BufferGeometry
export type RoofPoint = readonly [number, number, number] | readonly number[]
export type TileKind = 'beaver' | 'diamond' | 'square' | 'roman' | 'hollow'
export type RoofZone = 'tile' | 'slate' | 'bed' | 'mortar' | (string & {})
export interface RoofPalette { base: number[]; old: number[]; fresh: number[]; oldShare: number; freshShare: number }
export const roofPalettes: { clay: RoofPalette; roman: RoofPalette; slate: RoofPalette }
/** `width` is the spacing along a course, `gauge` the visible height of one, metres. `bond` shifts every other course by a share of the width, half by default. */
export const tileKinds: Readonly<Record<TileKind, { width: number; gauge: number; length: number; zone: RoofZone; palette: RoofPalette; jitter: number; bond?: number; rise?: number; make(low?: boolean, head?: number): BufferGeometry }>>

export class TileRoof {
  constructor(options?: { detail?: 'full' | 'low' })
  /** Number of laid tiles, hollow ones included. */
  readonly tiles: number
  /** By kind. Tiles with a shortened head have their length in millimetres in the name, such as `beaver-200`. */
  readonly instances: ReadonlyMap<string, { zone: RoofZone; geometry: BufferGeometry; matrices: Matrix4[]; colours: Color[] }>
  readonly surfaces: ReadonlyMap<RoofZone, number[][]>
  /** `skip` gets metres along the course and up the slope from the lowest corner. `bed: null` leaves the closed surface out. `size` scales the tile, `cut` narrows the last tile of a course to the edge. */
  plane(polygon: readonly RoofPoint[], options?: { kind?: TileKind; palette?: RoofPalette; seed?: number; bed?: RoofZone | null; sag?: number; skip?: (along: number, up: number) => boolean; size?: number; cut?: boolean }): { normal: Vector3; along: Vector3; up: Vector3 }
  ridge(from: RoofPoint, to: RoofPoint, options?: { up?: RoofPoint; seed?: number; gauge?: number; lift?: number; scale?: number; palette?: RoofPalette; mortar?: RoofZone | null; tone?: number }): this
  turned(profile: readonly (readonly [number, number])[], options?: { centre?: RoofPoint; sides?: number; from?: number; to?: number; ribs?: boolean; ribScale?: number; seed?: number; kind?: TileKind; palette?: RoofPalette; bed?: RoofZone | null }): this
  surface(zone: RoofZone): BufferGeometry
  toGroup(materials: Readonly<Record<string, Material>>, options?: { name?: string }): Group
}
