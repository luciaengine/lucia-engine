import type { BufferGeometry, Group, Material, MeshStandardMaterial } from 'three'
import type { RoomMaterial, RoomOpening } from '../terrain/webgpu.js'

/** `[x, z]` in metres. */
export type PlanPoint = readonly number[]
export type GroundHeight = (x: number, z: number) => number
export type CastleMaterial = 'stone' | 'brick' | 'tiles' | 'rubble' | 'dressed' | 'core' | 'earth' | 'paving' | 'cobbles' | 'slate' | 'lead' | 'thatch' | 'plaster' | 'timber' | 'door' | 'glass' | 'void' | 'iron' | (string & {})
/** Wall coordinates: `u` along the wall, `v` height, `d` depth behind the face. */
export interface WallMap { (u: number, v: number, d?: number): number[]; readonly length: number; readonly du: number; readonly slope: number; normal(u?: number): number[]; tangent(u?: number): number[] }
export interface WallOpening extends RoomOpening { u: number; v: number; w: number; h: number; head?: 'flat' | 'round' | 'pointed' | 'segment'; /** Of a segmental head. */ rise?: number; depth?: number; back?: CastleMaterial | null; trim?: boolean; lights?: number; transom?: number; bars?: number; sill?: boolean }
export interface Parapet { breast: number; merlon: number }
export const PARAPET: Parapet

export class Stonework {
  /** Use the borrowed material on openings with back: 'glass'. */
  constructor(options?: { rooms?: RoomMaterial })
  /** Broken edge as height by position. While it is set, every part keeps only what lies below. */
  cut?: ((x: number, z: number) => number) | null
  /** Leaves out what stands behind openings, for roofless walls. */
  hollow?: boolean
  roofless?: boolean
  /** Level of the fill or floor inside a broken tower. */
  inside?: number
  /** Metres by which the texture of this part is moved. */
  shift: number
  quad(material: CastleMaterial, corners: number[][], uv: number[][], wear?: number[][] | null, normals?: number[][]): void
  panel(material: CastleMaterial, map: WallMap, u0: number, u1: number, v0: number, v1: number, options?: { openings?: WallOpening[]; d?: number; foot?: number; top?: number; trim?: CastleMaterial }): void
  box(material: CastleMaterial, map: WallMap, u0: number, u1: number, v0: number, v1: number, d0: number, d1: number, options?: Record<string, unknown>): void
  extrude(material: CastleMaterial, map: WallMap, u0: number, u1: number, profile: number[][], options?: { caps?: boolean; foot?: number; top?: number }): void
  cap(material: CastleMaterial, outline: readonly PlanPoint[], height: number | GroundHeight, options?: { up?: number; wear?: number[] }): void
  battlement(material: CastleMaterial, map: WallMap, u0: number, u1: number, v: number, options?: { trim?: CastleMaterial; outer?: number; t?: number; breast?: number; merlon?: number; pitch?: number; gap?: number; slits?: number; phase?: string }): void
  corbels(material: CastleMaterial, map: WallMap, u0: number, u1: number, v: number, options?: { project?: number; height?: number; width?: number; pitch?: number }): void
  string(material: CastleMaterial, map: WallMap, u0: number, u1: number, v: number, options?: { project?: number; height?: number; foot?: number; top?: number }): void
  geometries(): Map<string, BufferGeometry>
  toGroup(materials: Readonly<Record<string, Material>>): Group
}
export interface FacingOptions {
  /** Range along the wall, the whole map by default. */
  u?: [number, number]; v: [number, number]
  /** Stones are cut at the rectangle around each opening. */
  openings?: Pick<WallOpening, 'u' | 'v' | 'w' | 'h'>[]
  inside?: (u: number, v: number) => boolean
  course?: [number, number]; length?: [number, number]; fill?: [number, number]; keep?: number; proud?: [number, number]
  /** 0 keeps the courses straight, 1 lets them rise and sink and splits tall stones into two thin ones. */
  rough?: number
  /** Linear RGB. */
  colors?: number[][]; seed?: number
}
type FacingMap = Pick<WallMap, 'length' | 'normal' | 'tangent'> & ((u: number, v: number, d?: number) => number[])
export class StoneFacing {
  readonly count: number
  lay(map: FacingMap, options: FacingOptions): number
  stone(map: FacingMap, u: number, v: number, w: number, h: number, d: number, tone: number[], random?: () => number): void
  geometry(): BufferGeometry
}
export interface AshlarOptions {
  /** Range along the wall, the whole map by default. */
  u?: [number, number]; v: [number, number]
  /** Levels of the bed joints, see `courseLevels`. */
  courses?: number[]; length?: [number, number]; closed?: boolean
  /** Per opening: `jamb` 0 leaves out the frame, `sill` false the sill, `lintel` is its bearing. */
  openings?: (Pick<WallOpening, 'u' | 'v' | 'w' | 'h' | 'head'> & { jamb?: number; sill?: boolean; lintel?: number; rise?: number })[]
  joint?: number; bevel?: number; proud?: [number, number]; jamb?: [number, number]; ring?: number; sill?: number
  tones?: (number | number[])[]; seed?: number; foot?: number; top?: number
  /** Share of the stones with a mason's mark, and which ones. */
  marks?: number; signs?: string[]
}
export interface AshlarStone { d?: number; back?: number; bevel?: number; joint?: number; tone?: number | number[]; proud?: [number, number] }
export class AshlarFacing {
  frontIndex(): Uint32Array
  readonly count: number
  lay(map: FacingMap & { du?: number }, options: AshlarOptions): number
  block(map: FacingMap & { du?: number }, u0: number, u1: number, v0: number, v1: number, options?: AshlarStone & { solid?: boolean }): void
  polygon(map: FacingMap, outline: readonly PlanPoint[], options?: AshlarStone): void
  voussoirs(map: FacingMap, opening: { u: number; v: number; w: number; h: number; head: 'round' | 'pointed'; rise?: number }, options?: AshlarStone & { ring?: number; size?: number }): number
  geometry(): BufferGeometry
}
export function courseLevels(v0: number, v1: number, options?: { height?: [number, number]; seed?: number }): number[]
export const masonMarks: readonly string[]
export function planeMap(from: PlanPoint, to: PlanPoint, options?: { slope?: number }): WallMap
export function roundMap(centre: PlanPoint, radius: number, from?: number, to?: number, options?: { batter?: ((v: number) => number) | null; segment?: number }): WallMap
export function clockwise(outline: PlanPoint[]): number[][]
export function offset(outline: readonly PlanPoint[], distance: number, closed?: boolean): number[][]
export function triangulate(outline: readonly PlanPoint[]): number[][]
export function ring(centre: PlanPoint, radius: number, sides?: number, from?: number): number[][]

interface Finish { wall?: CastleMaterial; trim?: CastleMaterial; roof?: CastleMaterial }
export function quoins(s: Stonework, before: PlanPoint, corner: PlanPoint, after: PlanPoint, v0: number, v1: number, options?: { mat?: CastleMaterial; course?: number; long?: number; short?: number; proud?: number }): void
export function polygonTower(s: Stonework, options: Finish & { outline: PlanPoint[]; base: number; top: number; foot?: number; ground?: GroundHeight | null; sides?: WallOpening[][]; skip?: number[]; bare?: number[]; plinth?: number; plinthHeight?: number; strings?: number[]; quoin?: boolean; slits?: number; turret?: { c: PlanPoint; r?: number; top: number; openings?: WallOpening[] } | null; parapet?: Parapet; wallThickness?: number }): unknown
export function roundTurret(s: Stonework, options: Finish & { c: PlanPoint; r?: number; base: number; top: number; corbel?: number; openings?: WallOpening[] }): unknown
export function drumCluster(s: Stonework, options: Finish & { drums: { c: PlanPoint; r: number; top: number; [key: string]: unknown }[]; base: number; foot: number; ground?: GroundHeight; parapet?: Parapet; slits?: number; batter?: number; batterHeight?: number }): unknown
export function curtainWall(s: Stonework, options: Finish & { line: PlanPoint[]; t: number; top: number | number[]; base: number; ground?: GroundHeight | null; inner?: number | null; slits?: number; parapet?: Parapet; openings?: Record<number, WallOpening[]>; batter?: number; rear?: boolean; buttress?: number; caps?: boolean }): unknown
export function boundaryWall(s: Stonework, options: Finish & { line: PlanPoint[]; ground: GroundHeight; t?: number; height?: number; crenels?: boolean; step?: number; gaps?: unknown[] }): unknown
export function brokenCrown(s: Stonework, line: PlanPoint[], options: { cut: (x: number, z: number) => number; bottom: number; t?: number; top?: number; closed?: boolean; mat?: CastleMaterial; inner?: CastleMaterial; innerFace?: boolean; foot?: number }): void
export function rubbleHeap(s: Stonework, options: { c: PlanPoint; ground: GroundHeight; r?: number; h?: number; seed?: number; blocks?: number; mat?: CastleMaterial }): void
export function earthwork(s: Stonework, options: { line: PlanPoint[]; ground: GroundHeight; closed?: boolean; height?: number; crown?: number; slope?: number; mat?: CastleMaterial }): void
export function stairs(s: Stonework, options: { a: readonly number[]; b: readonly number[]; width?: number; mat?: CastleMaterial; side?: CastleMaterial; down?: number; rise?: number }): unknown
export function ridgedHouse(s: Stonework, options: Finish & { quad: PlanPoint[]; base: number; eaves: number; foot?: number; pitch?: number; openings?: Record<string | number, WallOpening[]>; overhang?: number; verge?: number; chimneys?: { at: number; w?: number; h?: number }[]; parapetGables?: boolean; battlement?: boolean; ground?: GroundHeight | null; quoin?: boolean; gableWall?: CastleMaterial; blind?: number[] }): unknown

/** Lays one roof plane, for example `(corners, { seed }) => roof.plane(corners, { seed })` with a `TileRoof`. Without it the slope gets the material `tiles`. */
export type TileLayer = (corners: number[][], options: { seed: number }) => unknown
interface BrickParts { ground?: number | GroundHeight; height?: number; wall?: CastleMaterial; trim?: CastleMaterial; tiles?: TileLayer | null; seed?: number; /** How far the wall reaches below the ground. */ deep?: number }
export interface TownWallOptions extends BrickParts {
  /** The field lies on the left. */
  line: PlanPoint[]
  t?: number; bay?: number; foot?: CastleMaterial; floor?: CastleMaterial
  parapet?: { t?: number; h?: number }
  arch?: { w?: number; rise?: number; depth?: number; ring?: number; crown?: number } | false
  buttress?: { w?: number; d?: number; every?: number; drop?: number } | false
  /** Slits; `high` and `low` are the sills below the top. */
  loops?: { w?: number; h?: number; high?: number; low?: number } | false
  coping?: { rise?: number; over?: number } | false
  plinth?: { h?: number; d?: number } | false
}
export function townWall(s: Stonework, options: TownWallOptions): { poly: number[][]; y: number[] }[]
export function halfTower(s: Stonework, options: BrickParts & { c: PlanPoint; r?: number; /** Direction of the field in radians, 0 = +x, a quarter turn = +z. */ facing?: number; roof?: { rise?: number; over?: number; sides?: number } | false; rows?: number; slits?: number; lights?: number; bands?: boolean; door?: boolean }): { gun: number; top: number }

/** Needs a browser canvas. */
export function createCastleMaterials(): Record<string, MeshStandardMaterial>
export interface BakedTexture { [map: string]: unknown }
export function masonry(options?: { size?: number; metres?: number; course?: number[]; block?: number[]; joint?: number; wobble?: number; relief?: number; tones?: number[][]; mortar?: number[]; seed?: number }): BakedTexture
export function brickwork(options?: { size?: number; length?: number; header?: number; course?: number; joint?: number; units?: number; tones?: number[][]; burnt?: number; mortar?: number[]; relief?: number; seed?: number }): BakedTexture
export function slates(options?: Record<string, unknown>): BakedTexture
export function boards(options?: Record<string, unknown>): BakedTexture
export function lead(options?: Record<string, unknown>): BakedTexture
export function plaster(options?: Record<string, unknown>): BakedTexture
export function thatch(options?: Record<string, unknown>): BakedTexture
export function cobbles(options?: Record<string, unknown>): BakedTexture
/** Face of one cut stone, no joints. For blocks that are laid one by one. */
export function tooled(options?: { size?: number; metres?: number; strokes?: number; relief?: number; tone?: number[]; seed?: number }): BakedTexture
export function weathered(texture: BakedTexture, options?: { color?: number; stain?: number; moss?: number; patch?: number; bump?: number; side?: number; metalness?: number; roughness?: number }): MeshStandardMaterial

export interface StarFortOptions {
  sides?: number
  sideLength?: number
  /** Salients in perimeter order. Replaces sides and sideLength. */
  outline?: readonly PlanPoint[]
  /** Degrees from the exterior side, once or per front. */
  defenceAngle?: number | readonly number[]
  ravelins?: boolean
  town?: boolean | 'dense'
  orillons?: boolean
  wet?: boolean
  detail?: 'full' | 'low' | 'far'
  seed?: number
}
export interface StarFortPlan {
  tips: number[][]
  fronts: { curtain: [number[], number[]]; angle: number; length: number; ditch: number }[]
  trace: number[][]
  inner: number[][]
  counter: number[][]
  islands: number[][][]
}
export interface FortCourt {
  centre: number[]
  scale: number
  plots: { type: 'barracks' | 'chapel' | 'arsenal' | 'magazine' | 'command' | 'house'; quad: number[][] }[]
}
export interface FortRoute {
  kind: 'gate' | 'stairs' | 'ramp'
  /** World coordinates [x, y, z]. */
  from: number[]
  to: number[]
}
export function starFortPlan(options?: StarFortOptions): StarFortPlan
export function starFort(s: Stonework, options?: StarFortOptions): StarFortPlan & { routes: FortRoute[]; court: FortCourt; inlet?: [number[], number[]] }
export function reflectFortWater(group: Group, plan: StarFortPlan): (() => void) | undefined
