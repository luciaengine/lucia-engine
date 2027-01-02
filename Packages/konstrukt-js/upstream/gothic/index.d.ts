import type { DataTexture, Vector3 } from 'three'
import type { Arris, FacadeMesh, Frame } from '../facade/index.js'

type Zone = string
/** Point on plan: x and z in metres. */
export type PlanPoint = readonly [number, number]
export type Plan = readonly PlanPoint[]
/** Point on a front: s along it, y up. */
export type FrontPoint = readonly [number, number]
export type Position = readonly [number, number, number]
/** Opening with its middle `s`, sill `y`, width and full height including the head. */
export interface GothicOpening { s: number; y: number; w: number; h: number; head?: string; rise?: number; n?: number }
export interface TraceryOptions { lights?: number; transoms?: readonly number[]; bar?: number; depth?: number; d?: number; zone?: Zone; glass?: Zone; inside?: Zone | null; light?: 'pointed' | 'ogee' | 'trefoil'; foils?: boolean | 'packed'; bead?: boolean }
export interface BattlementOptions { solid?: number; merlon?: number; width?: number; gap?: number; thickness?: number; d?: number; zone?: Zone; string?: boolean; pierced?: boolean }

/** One light of a tracery window, counted from the left and from the bottom. */
export interface WindowLight { col: number; row: number; cols: number; rows: number; s0: number; s1: number; y0: number; y1: number }
/** Lights and round foils as [s, y, radius]. */
export interface WindowGrid { lights: WindowLight[]; eyes: [number, number, number][] }

export function rect(x0: number, z0: number, x1: number, z1: number): [number, number][]
export function ngon(cx: number, cz: number, half: number, n?: number, turn?: number): [number, number][]
export function sides(plan: Plan): Frame[]
export function offset(plan: Plan, d: number): [number, number][]
export function prism(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, profile: readonly FrontPoint[], zone?: Zone, options?: { edge?: Arris }): void
export function floor(mesh: FacadeMesh, plan: Plan, y: number, zone: Zone, options?: { up?: boolean; holes?: readonly Plan[] }): void
export function wall(mesh: FacadeMesh, frame: Frame, y0: number, y1: number, openings?: readonly GothicOpening[], options?: { zone?: Zone; s0?: number; s1?: number; reveal?: number; outline?: readonly FrontPoint[]; d?: number; revealZone?: Zone }): void
export function traceryWindow(mesh: FacadeMesh, frame: Frame, opening: GothicOpening, options?: TraceryOptions): WindowGrid
export function window(mesh: FacadeMesh, frame: Frame, opening: GothicOpening, options?: TraceryOptions & { hood?: boolean; sill?: boolean; order?: boolean; label?: boolean; returns?: number }): WindowGrid
export function labelMould(mesh: FacadeMesh, frame: Frame, opening: GothicOpening, options?: { zone?: Zone; width?: number; depth?: number; drop?: number }): void
export function battlement(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: BattlementOptions): void
export function crown(mesh: FacadeMesh, plan: Plan, y: number, options?: BattlementOptions & { profile?: readonly FrontPoint[] }): void
export function band(mesh: FacadeMesh, plan: Plan, y: number, options?: { depth?: number; height?: number; zone?: Zone }): void
export function plinth(mesh: FacadeMesh, plan: Plan, y: number, options?: { depth?: number; height?: number; zone?: Zone; closed?: boolean }): void
export function rake(mesh: FacadeMesh, frame: Frame, from: FrontPoint, to: FrontPoint, options?: { solid?: number; merlon?: number; pitch?: number; share?: number; thickness?: number; d?: number; zone?: Zone; back?: number }): void
export function crockets(mesh: FacadeMesh, frame: Frame, curve: readonly FrontPoint[], options?: { size?: number; pitch?: number; d?: number; zone?: Zone; skip?: number; from?: number; to?: number }): void
/** Points [x, y] of an arc, angles in degrees. */
export function bend(x: number, y: number, r: number, from: number, to: number, n?: number): [number, number][]
/** String course as [out, up]: hollow below, roll, weathered top. */
export function stringProfile(depth?: number, options?: { hollow?: number; weather?: number }): [number, number][]
export function copingProfile(thickness: number, height?: number, out?: number): [number, number][]
/** Label over an arch or gable as [offset, depth] for `strip`, between the edges a and b and from the wall d0 out to d1. */
export function labelProfile(a: number, b: number, d0: number, d1: number): [number, number][]
/** Rings of a curled leaf, ready for `loft`: x along the edge it grows from, y away from it, z across. */
export function leafRings(size?: number, options?: { across?: number; lobes?: number; width?: number }): Vector3[][]
/** Foliated capital with two rounds of leaves. `position` is its foot, `spread` the width of the abacus in shaft radii; `sides` 0 makes the abacus round. */
export function leafCapital(mesh: FacadeMesh, position: Position, options?: { radius?: number; height?: number; spread?: number; leaves?: number; sides?: number; turn?: number; zone?: Zone }): void
export function crocketShape(mesh: FacadeMesh, size: number, zone: Zone): void
export function whorl(mesh: FacadeMesh, position: Position, radius: number, size: number, count: number, zone: Zone, turn?: number, options?: { across?: number; lobes?: number; width?: number }): void
export function leafFinial(mesh: FacadeMesh, position: Position, height: number, zone?: Zone): void
export function pinnacle(mesh: FacadeMesh, position: Position, options?: { size?: number; shaft?: number; spire?: number; crocket?: number; rows?: number; turn?: number; zone?: Zone; carving?: Zone; panels?: boolean; sides?: number }): void
/** `stages` lists [top height, projection] from the ground up. */
export function buttress(mesh: FacadeMesh, frame: Frame, s: number, width: number, y0: number, stages: readonly FrontPoint[], options?: { zone?: Zone; slope?: number; back?: number; gablet?: boolean; flat?: boolean; carving?: Zone }): void
export function blindPanels(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y0: number, y1: number, options?: { count?: number; bar?: number; depth?: number; zone?: Zone; head?: string; loops?: readonly number[]; loop?: { y: number; w: number; h: number; head?: string } | null; field?: Zone; d?: number; glass?: Zone }): void
/** Returns the innermost opening and its depth `d`, ready for a door. */
export function portal(mesh: FacadeMesh, frame: Frame, opening: GothicOpening, options?: { orders?: number; step?: number; depth?: number; zone?: Zone; shaft?: number; foot?: number; carving?: Zone }): GothicOpening & { d: number }
export function oriel(mesh: FacadeMesh, plan: Plan, y0: number, y1: number, options?: { corbel?: number; windows?: ((side: number, frame: Frame) => readonly ({ o: GothicOpening } & TraceryOptions)[]) | null; parapet?: number; zone?: Zone; reach?: number; /** Zone of the flat roof, `lead` by default. */ roof?: Zone; crownOptions?: BattlementOptions }): void
export function ogeeHood(mesh: FacadeMesh, frame: Frame, opening: GothicOpening, options?: { grow?: number; lift?: number; width?: number; depth?: number; crocket?: number; finial?: number; d?: number; zone?: Zone; field?: boolean; returns?: number; eye?: boolean; carving?: Zone }): void

export interface Rose { circle: { s: number; y: number; r: number }; lights: [number, number][][] }
/** Flamboyant rose in an opening, or in a circle { s, y, r } with its middle at y. `hub` is a share of the radius, `cusps` 0 to 1. */
export function roseWindow(mesh: FacadeMesh, frame: Frame, opening: GothicOpening | { s: number; y: number; r: number }, options?: { petals?: number; hub?: number; bar?: number; depth?: number; d?: number; zone?: Zone; glass?: Zone; inside?: Zone | null; cusps?: number; ring?: boolean; detail?: number }): Rose
/** Flying buttress in the plane of `frame`, from the pier up to the wall; both points lie on its upper edge. */
export function flyer(mesh: FacadeMesh, frame: Frame, pier: FrontPoint, wall: FrontPoint, options?: { width?: number; drop?: number; crown?: number; zone?: Zone; coping?: number; open?: boolean; n?: number }): void
/** Steps before a door, `y` is the top one. */
export function perron(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: { count?: number; rise?: number; tread?: number; zone?: Zone }): void

export function facing(x: number, z: number, nx: number, nz: number, half: number): Frame
export function inward(plan: Plan): Frame[]
export function tudorArch(half: number, rise: number, options?: { haunch?: number; n?: number }): [number, number][]
export function archway(s: number, y: number, spring: number, curve: readonly FrontPoint[]): [number, number][]
export function archPath(s: number, y: number, spring: number, curve: readonly FrontPoint[], grow?: number): [number, number][]
/** `rolls` holds [distance from the opening, radius, depth] of every shaft. */
export function archMoulding(mesh: FacadeMesh, frame: Frame, s: number, y: number, spring: number, curve: readonly FrontPoint[], rolls: readonly Position[], options?: { zone?: Zone; caps?: boolean; base?: number }): void
export function rib(mesh: FacadeMesh, points: readonly Vector3[], width: number, depth: number, zone: Zone, up: Vector3 | ((point: Vector3, index: number) => Vector3)): void
/** Returns the curve of every rib. */
export function fan(mesh: FacadeMesh, foot: Vector3, ends: readonly Vector3[], options?: { sweep?: number; steps?: number; web?: Zone; zone?: Zone; width?: number; depth?: number; rings?: readonly number[]; ribs?: number; start?: number }): Vector3[][]
export function boss(mesh: FacadeMesh, position: Position, radius: number, zone?: Zone): void
export function timberTruss(mesh: FacadeMesh, frame: Frame, s: number, options?: { half?: number; foot?: number; plate?: number; ridge?: number; hammer?: number; collar?: number; thickness?: number; zone?: Zone }): void
export function pierced(mesh: FacadeMesh, frame: Frame, from: FrontPoint, to: FrontPoint, options?: { height?: number; count?: number; thickness?: number; zone?: Zone }): void

/** Heraldic tincture by name or a colour like 0xaa2030. */
export type Tincture = string | number
export type Shape = readonly FrontPoint[]
export type Paint = Tincture | ((x: number, y: number) => readonly number[])
export const TINCTURES: Record<string, number>
export const CHARGES: Record<string, (painting: Painting, tincture: Paint, detail?: Paint) => void>
/** Picture of w x h units with y up. */
export class Painting {
  constructor(w: number, h: number, scale: number)
  w: number; h: number; scale: number; nx: number; ny: number; data: Uint8Array
  /** Several shapes at once cut holes into each other. */
  fill(shapes: Shape | readonly Shape[], colour: Paint, share?: number): this
  clip(shapes: Shape | readonly Shape[], draw: (painting: Painting) => void): this
  place(x: number, y: number, size: number, draw: (painting: Painting) => void, flip?: 1 | -1): this
  zoom(w: number, draw: (painting: Painting) => void): this
  line(points: Shape, width: number, colour: Paint, options?: { closed?: boolean; share?: number }): this
}
export function limb(points: Shape, widths: readonly number[], steps?: number): [number, number][]
export type Field = Tincture | readonly [string, Tincture, Tincture, (number | Tincture)?]
/** [name, tincture, number or places as [x, y, size], detail]. */
export type Charge = readonly [string, Tincture, (number | readonly Position[])?, Paint?]
export interface CoatOptions { field?: Field; quarterly?: readonly Coat[]; grid?: readonly [number, number]; of?: readonly Coat[]; impaling?: Coat | null; over?: Coat; charges?: readonly Charge[] }
export type Coat = Field | CoatOptions
export function coat(painting: Painting, coat: Coat, rect: readonly [number, number, number, number]): void
export function escutcheon(x: number, y: number, w: number): [number, number][]
export function shieldOf(painting: Painting, coat: Coat, x: number, y: number, w: number, options?: { line?: number }): Painting
export interface GlassFigure { robe?: Tincture; mantle?: Tincture; lining?: Tincture; collar?: Tincture; trim?: Tincture; hair?: Tincture; beard?: number; head?: 'mitre' | 'crown' | 'cowl' | 'tonsure' | 'hat' | 'veil' | 'helm'; halo?: Tincture; left?: Held; right?: Held; turn?: number; girdle?: Tincture; stole?: Tincture }
export type Held = 'book' | 'crozier' | 'cross' | 'sceptre' | 'sword' | 'scroll' | 'pen' | 'dove' | 'child' | 'bless'
export function figure(painting: Painting, figure?: GlassFigure): void
export function hatched(painting: Painting, x0: number, y0: number, x1: number, y1: number, pitch?: number): void
export function borders(painting: Painting, options?: { width?: number; tie?: number; a?: Paint; b?: Paint }): number
export function canopy(painting: Painting, x: number, y: number, w: number, h: number): void
export function figurePanel(painting: Painting, figure: GlassFigure, options?: { ground?: Tincture; above?: Tincture; pedestal?: Tincture; top?: number; name?: boolean }): void
export function armsPanel(painting: Painting, coat: Coat, options?: { helm?: boolean; crest?: string | null; at?: number; cap?: number; metal?: Tincture }): void
export function quarryPanel(painting: Painting, options?: { pitch?: number; tones?: readonly Tincture[]; sign?: string | null; signs?: readonly Tincture[]; strewn?: readonly [string, Tincture]; border?: readonly [Tincture, Tincture, Tincture]; width?: number }): void
export function eyePanel(painting: Painting, coat: Coat, options?: { leaf?: Tincture; ground?: Tincture; count?: number }): void
export function mellow(painting: Painting, seed?: number, amount?: number): Painting
/** `paint` draws the picture. If it returns a generator, `paintSheet` runs that and pauses wherever it pauses. */
export interface GlassPicture { w: number; h: number; scale?: number; paint: (painting: Painting) => unknown }
export interface GlassCell extends GlassPicture { name: string; x: number; y: number; nx: number; ny: number; uv: [number, number, number, number] }
export interface GlassSheet { width: number; height: number; cells: Record<string, GlassCell> }
export function glassSheet(pictures: Record<string, GlassPicture>, options?: { scale?: number; gap?: number }): GlassSheet
export function paintSheet(sheet: GlassSheet, options?: { coarse?: 1 | 2 | 4 }): Generator<undefined, DataTexture, unknown>
export function pane(mesh: FacadeMesh, frame: Frame, rect: readonly [number, number, number, number], cell: GlassCell, options?: { d?: number; back?: boolean; zone?: Zone; outline?: readonly FrontPoint[] }): void
export function glaze(mesh: FacadeMesh, frame: Frame, grid: WindowGrid, sheet: GlassSheet, pick: (light: { col?: number; row?: number; cols?: number; rows?: number; eye?: number }) => string | null | undefined, options?: { back?: boolean; d?: number; zone?: Zone; overlap?: number }): void
