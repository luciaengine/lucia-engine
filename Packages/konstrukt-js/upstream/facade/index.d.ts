import type { Group, Material, Matrix4, MeshStandardMaterial, MeshStandardMaterialParameters, Texture, Vector3 } from 'three'
import type { RoomMaterial, RoomOpening } from '../terrain/webgpu.js'

/** [s, y] on a front, metres. */
export type FrontPoint = readonly [number, number]
/** [x, z] on plan, metres. */
export type PlanPoint = readonly [number, number]
export type Zone = 'brick' | 'rubbed' | 'stone' | 'plinth' | 'slate' | 'metal' | 'wood' | 'sash' | 'glass' | 'room' | 'curtain' | 'iron' | 'gilt' | (string & {})
export type Detail = 'full' | 'low'

/** Vertical working plane: s from left to right seen from outside, y up, d out of the wall. */
export class Frame {
  constructor(a: PlanPoint, b: PlanPoint, y?: number)
  readonly length: number
  at(s: number, y: number, d?: number): Vector3
  out(d: number, s?: number): Frame
  matrix(s: number, y: number, d?: number): Matrix4
}
/** Front that curves in plan. A positive `sag` recedes in the middle, a negative one bows outwards. `s` runs along the curve. */
export class ArcFrame extends Frame {
  constructor(a: PlanPoint, b: PlanPoint, sag: number, options?: { y?: number; step?: number })
  readonly radius: number
  readonly step: number
  out(d: number, s?: number): ArcFrame
  /** Unit direction [x, z] along the front at s. */
  axes(s: number): [number, number]
  /** The line with a point at every cut of the curve. */
  split(line: readonly FrontPoint[], closed?: boolean): FrontPoint[]
}
/** The same outline moved out by c, in by a negative c, with mitred corners. */
export function grow(outline: readonly FrontPoint[], c: number): [number, number][]
/** Worked arris: the radius of a rounded one, or a profile as [inset, depth below the front], from the face to the side. */
export type Arris = number | readonly (readonly [number, number])[]
export class FacadeMesh {
  constructor(options?: { rooms?: RoomMaterial })
  readonly triangles: number
  polygon(points: readonly Vector3[], zone: Zone, holes?: readonly (readonly Vector3[])[]): this
  face(frame: Frame, outline: readonly FrontPoint[], zone: Zone, options?: { d?: number; holes?: readonly (readonly FrontPoint[])[]; reveal?: number; revealZone?: Zone }): this
  slab(frame: Frame, outline: readonly FrontPoint[], d0: number, d1: number, zone: Zone, options?: { holes?: readonly (readonly FrontPoint[])[]; back?: boolean; edge?: Arris; holeEdge?: Arris; backEdge?: Arris; turned?: boolean }): this
  box(frame: Frame, s0: number, s1: number, y0: number, y1: number, d0: number, d1: number, zone: Zone): this
  loft(rings: readonly (readonly Vector3[])[], zone: Zone, options?: { closed?: boolean; wrap?: boolean; crease?: number; caps?: boolean; turned?: boolean }): this
  /** Moulding along a plan line; profile rows are [out, up]. */
  run(line: readonly PlanPoint[], profile: readonly (readonly [number, number])[], zone: Zone, options?: { closed?: boolean; y?: number; caps?: boolean }): this
  /** Moulding along a curve on a front; profile rows are [offset, out]. */
  strip(frame: Frame, curve: readonly FrontPoint[], profile: readonly (readonly [number, number])[], zone: Zone, options?: { closed?: boolean; caps?: boolean; scale?: ((t: number) => number) | null; crease?: number }): this
  lathe(position: readonly [number, number, number] | number[], profile: readonly (readonly [number, number])[], zone: Zone, options?: { sides?: number; turn?: number; from?: number; to?: number; crease?: number }): this
  /** Everything `build` adds gets the vertex colour `tint`, a factor on the colour of the material, and UVs moved by `shift` metres. The material needs `vertexColors`. */
  paint(tint: readonly [number, number, number] | null, shift: readonly [number, number] | null, build: (mesh: FacadeMesh) => void): this
  /** Builds a part once and draws it instanced at every matrix. */
  repeat(name: string, build: (mesh: FacadeMesh) => void, matrix: Matrix4): this
  /** Turns all repeated parts into plain triangles. `repeat` does this for parts inside a part. */
  bake(): this
  toGroup(materials: Readonly<Record<string, Material>>, options?: { name?: string; scale?: number }): Group
}

export type GothicHead = 'pointed' | 'ogee' | 'trefoil'
export interface Opening extends RoomOpening { s: number; y: number; w: number; h: number; head?: 'flat' | 'round' | 'segment' | GothicHead; rise?: number; n?: number }
interface Placed { d?: number; zone?: Zone }
type Profile = [number, number][]

export function arc(cx: number, cy: number, r: number, from: number, to: number, n?: number, ry?: number): [number, number][]
/** Arch heads run from the left springing over the crown to the right one; the middle of the springing line is [0, 0]. */
export function pointedArch(half: number, rise: number, n?: number): [number, number][]
export function ogeeArch(half: number, rise: number, options?: { turn?: number; n?: number }): [number, number][]
export function trefoilArch(half: number, rise: number, options?: { cusp?: number; height?: number; n?: number }): [number, number][]
/** Closed outlines. `lobe` and `inner` are shares of r. */
export function foil(cx: number, cy: number, r: number, options?: { count?: number; turn?: number; lobe?: number; n?: number }): [number, number][]
export function starOutline(cx: number, cy: number, r: number, options?: { points?: number; inner?: number; turn?: number }): [number, number][]
export function openingOutline(opening: Opening): [number, number][]
export function surround(mesh: FacadeMesh, frame: Frame, opening: Opening, options?: { width?: number; depth?: number; zone?: Zone; ears?: number; sill?: boolean }): void
export function ledge(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, profile: readonly (readonly [number, number])[], zone?: Zone, d?: number): void
export const profiles: {
  sill(depth?: number, height?: number): Profile
  string(depth?: number, height?: number): Profile
  cornice(depth?: number, height?: number): Profile
  base(depth?: number, height?: number): Profile
}
export function dentils(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: Placed & { width?: number; height?: number; depth?: number; pitch?: number; console?: boolean }): void
export function quoins(mesh: FacadeMesh, frame: Frame, s: number, y0: number, y1: number, options?: { side?: 1 | -1 | number; height?: number; pitch?: number; long?: number; short?: number; depth?: number; zone?: Zone }): void
export function balustrade(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: Placed & { height?: number; depth?: number; pitch?: number; detail?: Detail; baluster?: 'turned' | 'colonnette' }): void
export function pier(mesh: FacadeMesh, frame: Frame, s: number, y: number, options?: Placed & { width?: number; height?: number; cap?: number }): void
export function obelisk(mesh: FacadeMesh, frame: Frame, s: number, y: number, options?: Placed & { width?: number; height?: number; ball?: boolean }): void
export function sphere(mesh: FacadeMesh, position: Vector3, r: number, zone?: Zone, sides?: number): void
export function ballFinial(mesh: FacadeMesh, frame: Frame, s: number, y: number, options?: Placed & { width?: number; height?: number }): void
export function finial(mesh: FacadeMesh, frame: Frame, s: number, y: number, options?: Placed & { width?: number; height?: number; ball?: boolean }): void
export function spike(mesh: FacadeMesh, position: Vector3, options?: { height?: number; radius?: number; zone?: Zone; vane?: boolean }): void
export function volute(mesh: FacadeMesh, frame: Frame, options: Placed & { cx: number; cy: number; r: number; turns?: number; start?: number; dir?: number; width?: number; depth?: number; eye?: number; plate?: Zone | null }): void
export function ringsFacing(frame: Frame, cx: number, cy: number, profile: readonly (readonly [number, number])[], sides?: number, ry?: number): Vector3[][]
export function ring(mesh: FacadeMesh, frame: Frame, cx: number, cy: number, r: number, options?: Placed & { width?: number; depth?: number; ry?: number; sides?: number }): void
export function shell(mesh: FacadeMesh, frame: Frame, cx: number, y: number, r: number, options?: Placed & { ribs?: number; depth?: number; ry?: number; detail?: Detail }): void
export function pediment(mesh: FacadeMesh, frame: Frame, cx: number, y: number, w: number, h: number, options?: { depth?: number; type?: 'triangle' | 'round'; bar?: number; zone?: Zone; field?: Zone; back?: number; open?: number }): void
export function column(mesh: FacadeMesh, position: Vector3, options?: { height?: number; radius?: number; zone?: Zone; order?: 'tuscan' | 'ionic' | 'corinthian'; sides?: number; half?: boolean; turn?: number }): void
export function cartouche(mesh: FacadeMesh, frame: Frame, cx: number, cy: number, w: number, h: number, options?: Placed & { depth?: number; field?: Zone; crest?: boolean; oval?: number }): void
export function headMedallion(mesh: FacadeMesh, frame: Frame, cx: number, cy: number, r: number, options?: Placed & { depth?: number }): void
export function scrolledGable(mesh: FacadeMesh, frame: Frame, options: { s: number; half: readonly FrontPoint[]; wall?: Zone; zone?: Zone; thickness?: number; coping?: number; reach?: number; holes?: readonly (readonly FrontPoint[])[]; reveal?: number; revealZone?: Zone; breaks?: readonly number[] }): void
export function windowLights(mesh: FacadeMesh, frame: Frame, opening: Opening, options?: { rooms?: RoomMaterial; d?: number; cols?: number | readonly number[]; rows?: number | readonly number[]; mullion?: number; transom?: number; stone?: Zone; sash?: Zone; glass?: Zone; room?: Zone; curtain?: Zone | null; bars?: number; uprights?: number; stoneDepth?: number; frameWidth?: number; detail?: Detail }): void
export function hoodedDormer(mesh: FacadeMesh, frame: Frame, s: number, y: number, options?: { width?: number; height?: number; depth?: number; roof?: number; wall?: Zone; slate?: Zone; spikeHeight?: number }): void
export function chimney(mesh: FacadeMesh, position: Vector3, options?: { width?: number; depth?: number; height?: number; turn?: number; zone?: Zone; cap?: Zone; panels?: boolean }): void

type GothicOpening = Omit<Opening, 'head'> & { head: GothicHead }
export function hoodMould(mesh: FacadeMesh, frame: Frame, opening: GothicOpening, options?: Placed & { width?: number; depth?: number; gap?: number; drop?: number; returns?: number }): void
/** `twist` is the height of one full turn of a rope moulding; 0 leaves the shaft plain. */
export function colonnette(mesh: FacadeMesh, position: Vector3, options?: { height?: number; radius?: number; capital?: number; base?: number; leaves?: number; twist?: number; strands?: number; turn?: number; zone?: Zone; detail?: Detail }): void
/** `spring`, `rise` and `top` are measured from y. Returns the outlines of all openings. */
export function tracery(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: Placed & { lights?: number; spring?: number; rise?: number; top?: number; shaft?: number; head?: GothicHead; foils?: 'between' | 'above' | null; foilRadius?: number; thickness?: number; bar?: number; ends?: boolean; detail?: Detail }): [number, number][][]
export function piercedParapet(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: Placed & { height?: number; depth?: number; pitch?: number; motif?: 'star' | 'quatrefoil' | 'trefoil'; coping?: number; detail?: Detail }): void
export function balcony(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: { depth?: number; slab?: number; height?: number; consoles?: number; console?: { width?: number; height?: number }; baluster?: 'turned' | 'colonnette'; pitch?: number; zone?: Zone; detail?: Detail }): void
export function billets(mesh: FacadeMesh, frame: Frame, path: readonly FrontPoint[], options?: Placed & { width?: number; pitch?: number; depth?: number; closed?: boolean }): void

export type LeafStyle = 'boards' | 'panel' | 'louvre'
export interface LeafOptions { style?: LeafStyle; thickness?: number; board?: number; pattern?: 'cross' | 'chevron' | 'bands' | null; zone?: Zone; stripe?: Zone; iron?: Zone }
/** Plane of a leaf that hangs at s and has turned `angle` degrees out of the wall. `side` is 1 for a hinge on the left. */
export function hingedFrame(frame: Frame, s: number, y: number, options: { width: number; side?: 1 | -1; angle?: number; d?: number }): Frame
export function boardLeaf(mesh: FacadeMesh, frame: Frame, width: number, height: number, options?: LeafOptions & { side?: 1 | -1 }): void
/** `open` in degrees: 0 is closed, about 176 flat against the wall. */
export function shutters(mesh: FacadeMesh, frame: Frame, opening: Opening, options?: LeafOptions & { open?: number | readonly [number, number]; leaves?: 1 | 2; d?: number }): void
export function casement(mesh: FacadeMesh, frame: Frame, opening: Opening, options?: { rooms?: RoomMaterial; d?: number; wings?: number; transom?: number; rows?: number; cols?: number; open?: number; frameWidth?: number; bar?: number; sash?: Zone; glass?: Zone; room?: Zone; curtain?: Zone | null; drawn?: number }): void
export function boardDoor(mesh: FacadeMesh, frame: Frame, opening: Opening, options?: LeafOptions & { d?: number; leaves?: 1 | 2; hinge?: 'left' | 'right'; open?: number; glass?: Zone; sash?: Zone; room?: Zone }): void
export function gatePier(mesh: FacadeMesh, frame: Frame, s: number, y: number, options?: { width?: number; height?: number; d?: number; base?: number; cap?: number; ball?: number; panel?: boolean; zone?: Zone; trim?: Zone }): void
export function scrollLine(cx: number, cy: number, r0: number, r1: number, start: number, turns: number, n?: number): [number, number][]
export function ironStrap(mesh: FacadeMesh, frame: Frame, line: readonly FrontPoint[], options?: Placed & { width?: number; depth?: number; closed?: boolean }): void
/** `rise` is the height the crown gains or loses towards the middle. */
export function ironGate(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: Placed & { height?: number; rise?: number; crown?: 'flat' | 'swept' | 'arched'; leaves?: 1 | 2; open?: number | readonly [number, number]; pitch?: number; bar?: number; band?: number; rows?: number; volutes?: boolean }): void

/** Colours are sRGB hex values. */
export function createFacadeFinishes(options?: { brick?: number; mortar?: number; stone?: number; plinth?: number; slate?: number; metal?: number; wood?: number; sash?: number; variation?: number; size?: number; seed?: number }): { materials: Record<string, MeshStandardMaterial>; dispose(): void }
/** Carved leaf with a wavy edge, `length` long from (s, y) in direction `angle`; `lift` raises the tip. */
export function leaf(mesh: FacadeMesh, frame: Frame, s: number, y: number, angle: number, length: number, options?: { d?: number; depth?: number; wide?: number; zone?: Zone; lift?: number }): void
/** Stem along a curve with leaves on its sides. It ends in a scroll to the left (1), to the right (-1) or without one (0). */
export function vine(mesh: FacadeMesh, frame: Frame, curve: readonly FrontPoint[], options?: { d?: number; depth?: number; size?: number; pitch?: number; width?: number; zone?: Zone; scroll?: -1 | 0 | 1; sides?: readonly number[]; spread?: number; fine?: number }): void
/** Leafy scroll round a rosette. It starts at `angle` and turns to the left for `dir` 1. */
export function curl(mesh: FacadeMesh, frame: Frame, cx: number, cy: number, r: number, angle?: number, dir?: 1 | -1, options?: { d?: number; depth?: number; turns?: number; size?: number; zone?: Zone }): void
/** Running foliage between two heights, a scroll in every bay. `mirror` lets both halves run away from the middle. */
export function rinceau(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y0: number, y1: number, options?: { d?: number; depth?: number; mirror?: boolean; zone?: Zone }): void
/** Foliage in both corners over a round arch with middle `s`, springing line `y` and outer radius `radius`, in a field from s0 to s1 up to `top`. */
export function spandrelLeaves(mesh: FacadeMesh, frame: Frame, s: number, y: number, radius: number, s0: number, s1: number, top: number, options?: { d?: number; depth?: number; low?: number; zone?: Zone }): void
export function wreath(mesh: FacadeMesh, frame: Frame, cx: number, cy: number, r: number, options?: { d?: number; depth?: number; zone?: Zone }): void
/** Half-round of raised loops round a palmette. */
export function lobedShell(mesh: FacadeMesh, frame: Frame, s: number, y: number, r: number, options?: { lobes?: number; depth?: number; d?: number; ry?: number; zone?: Zone }): void
/** Coat of arms as an ornament: blank shield, helmet, wings, leaves and a ribbon. */
export function achievement(mesh: FacadeMesh, frame: Frame, cx: number, cy: number, w: number, h: number, options?: { d?: number; depth?: number; ribbon?: boolean; wings?: boolean; zone?: Zone }): void
/** Pierced field of overlapping scales, for parapets. */
export function scales(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y0: number, y1: number, options?: { d?: number; thickness?: number; cols?: number; rows?: number; zone?: Zone }): void
/** Strapwork panel with a ring held by clasps, scrolls and a shell. `opening` is its share of the smaller side; `field` closes it. */
export function strapFrame(mesh: FacadeMesh, frame: Frame, cx: number, cy: number, w: number, h: number, options?: { opening?: number; depth?: number; d?: number; zone?: Zone; sunk?: Zone; field?: Zone | null; crest?: boolean; foot?: boolean; oval?: boolean }): void
/** Coursed ashlar computed in the shader, without repetition. `share` is the part of all blocks cut from another stone. Needs UVs in metres and `WebGLRenderer`. */
export function createAshlar(options?: { stone?: number | string; stones?: readonly { color: number | string; share: number }[]; course?: number; length?: readonly [number, number]; joint?: number; variation?: number; relief?: number; roughness?: number; seed?: number }): MeshStandardMaterial
/** Stone with grain, stains, run-offs below ledges and moss, worked out in the shader from the place in the world. Needs `WebGLRenderer`. `ledges` are up to 12 [y, reach, strength], `damp` is [y, fade], `low` and `high` are [y, colour]. `runs` makes the run-offs uneven, `true` takes the defaults. Other options go to the material. */
export function createWeatheredStone(options?: { stone?: number | string; soot?: number | string; moss?: number; mossColor?: number | string; damp?: readonly [number, number]; low?: readonly [number, number | string]; high?: readonly [number, number | string]; ledges?: readonly (readonly [number, number, number])[]; grain?: number; relief?: number; contrast?: number; bedding?: number; undersides?: number; runs?: boolean | RunOffs } & Omit<MeshStandardMaterialParameters, 'color'>): MeshStandardMaterial
/** Where uneven run-offs start: at some of the `places` [x, y, z] just above a ledge, at some `corners` [x, z] below every ledge, the others by chance. The table covers `span` metres (80) of x and z beginning at `from` (-30). */
export interface RunOffs { seed?: number; places?: readonly (readonly [number, number, number])[]; corners?: readonly (readonly [number, number])[]; from?: number; span?: number }
/** Draw the run-offs of a stone made with `runs` again, for example once the balusters stand. */
export function startRunOffs(material: MeshStandardMaterial, options?: RunOffs): void
/** Stone with chisel strokes in level bands, as repeating maps for any renderer. `course` cuts it into bonded blocks of about `length` with a drafted `margin` and a joint. `strokes` is the distance between two strokes, `depth` their height. Colours are sRGB hex values, lengths metres. Needs UVs in metres. */
export function createTooledStone(options?: { size?: number; stone?: number | string; joint?: number | string; course?: number; length?: number; strokes?: number; depth?: number; margin?: number; seed?: number; name?: string }): MeshStandardMaterial
/** Repeating colour, normal and roughness maps from one function; it returns [r, g, b, height in metres, roughness] with r, g, b from 0 to 255. */
export function tileMaps(size: number, width: number, height: number, paint: (u: number, v: number) => readonly number[]): { map: Texture; normalMap: Texture; roughnessMap: Texture; roughness: number }
/** `tileMaps` as a generator that pauses after every `rows` rows (16) and returns the maps. */
export function tileSteps(size: number, width: number, height: number, paint: (u: number, v: number) => readonly number[], rows?: number): Generator<undefined, ReturnType<typeof tileMaps>, void>
/** Repeating value noise from 0 to 1 with n cells per tile. */
export function noiseField(seed: number): (u: number, v: number, n: number) => number

/** Lunette of a vault: middle `s`, width `w`, `rise` above the springing line; `slope` lets it climb, `sides` limits it to one wall. */
export interface VaultBay { s: number; w: number; rise: number; slope?: number; sides?: readonly number[] }
export interface VaultShape { reach: number; point(s: number, l: number, off?: number): Vector3; [key: string]: any }
export function vault(mesh: FacadeMesh, axis: Frame, options: { from: number; to: number; span: number; spring: number; rise: number; bays?: readonly VaultBay[]; zone?: Zone; lunetteZone?: Zone; detail?: Detail }): VaultShape
export function vaultStrip(mesh: FacadeMesh, shape: VaultShape, l0: number, l1: number, profile: readonly (readonly [number, number])[], zone: Zone, n?: number): void
export function vaultOval(mesh: FacadeMesh, shape: VaultShape, s: number, l: number, rs: number, rl: number, options?: { field?: Zone; zone?: Zone; width?: number; depth?: number; sides?: number; rows?: number }): void
export function coffered(mesh: FacadeMesh, shape: VaultShape, s: number, width: number, options?: { drop?: number; from?: number; to?: number; long?: number; square?: number; gap?: number; zone?: Zone; frame?: Zone; bead?: Zone; rosette?: Zone }): void
export function onVault(shape: VaultShape, s: number, l: number, off?: number): Matrix4
export function panelling(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y0: number, y1: number, options?: { cols?: number | readonly number[]; rows?: readonly number[]; d?: number; depth?: number; stile?: number; base?: number; cap?: number; zone?: Zone; field?: Zone }): void
export function curtain(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y0: number, options?: { head?: (s: number) => number; folds?: number; depth?: number; d?: number; zone?: Zone; gather?: number; rows?: number }): void
/** Curtain of heavy cloth: pleated heading, deep uneven folds, optional woven border and tie. */
export function drapery(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y0: number, y1: number, options?: { folds?: number; depth?: number; d?: number; fullness?: number; zone?: Zone; border?: number; borderZone?: Zone; edges?: readonly ('left' | 'right' | 'hem')[]; tie?: { y: number; width: number; side?: 'left' | 'right' } | null; fringe?: number; fringeZone?: Zone; ruffle?: number; ruffleZone?: Zone; seed?: number; rows?: number; detail?: number }): FacadeMesh
/** Row of bound books on a shelf at y. Returns the number of books. */
export function bookRow(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: { height?: readonly [number, number]; thick?: readonly [number, number]; depth?: number; d?: number; sets?: number; space?: number; tidy?: number; seed?: number; zone?: Zone; pages?: Zone; bindings?: readonly number[] | null }): number
/** Maps for the zone `binding`: parameters of a MeshStandardMaterial. */
export function bindingMaps(options?: { size?: number; seed?: number; gold?: number; leathers?: readonly (readonly [number, number])[] }): ReturnType<typeof tileMaps>
/** The paint behind `bindingMaps`, for `tileMaps` or `tileSteps`. */
export function bindingPaint(options?: { seed?: number; gold?: number; leathers?: readonly (readonly [number, number])[] }): (u: number, v: number) => number[]
export function swag(mesh: FacadeMesh, frame: Frame, a: FrontPoint, b: FrontPoint, options?: { sag?: number; height?: number; depth?: number; d?: number; zone?: Zone; folds?: number; n?: number }): void
export function chandelier(mesh: FacadeMesh, position: Vector3, options?: { tiers?: readonly { r: number; y: number; arms: number; lights?: number }[]; height?: number; rod?: number; zone?: Zone; candle?: Zone; flame?: Zone; thickness?: number }): void
export function shadeLamp(mesh: FacadeMesh, position: Vector3, options?: { radius?: number; cord?: number; zone?: Zone; flame?: Zone }): void

/** One stone of a wall. `tone`, `warm` and `wild` are random numbers from 0 to 1, `size` is the width that the dressing may take. */
export interface PlannedStone { outline: [number, number][]; course: number; joint: number; tone: number; warm: number; wild: number; size: number }
export type StoneDressing = 'plain' | 'cushion' | 'boss'
export interface StoneOpening { s: number; y: number; w: number; h: number; head?: 'flat' | 'round' | 'segment'; rise?: number }
/** Stones of a coursed wall. `levels` are the bed joints from bottom to top, `planes` [ns, ny, c] keep what satisfies ns * s + ny * y <= c. */
export function planCourses(options: { s0: number; s1: number; levels: readonly number[]; length?: number; bond?: number; vary?: number; joint?: number; openings?: readonly StoneOpening[]; planes?: readonly (readonly [number, number, number])[]; seed?: number }): PlannedStone[]
/** Wedge stones round an arch with its centre at (s, y), angles in radians. `top` and `limit` end them level and upright. */
export function planVoussoirs(options: { s?: number; y?: number; r0: number; r1: number; from?: number; to?: number; count?: number; joint?: number; top?: number; steep?: number; limit?: number; seed?: number }): PlannedStone[]
/** Section of a dressed stone as [inset, depth below its highest point], from the face to the side. */
export function dressing(kind: StoneDressing, stone?: Partial<Pick<PlannedStone, 'size' | 'wild'>>, options?: { edge?: number; bevel?: number; rise?: number; wide?: number }): [number, number][]
/** Planes of a hipped stone. Points of the faces are [s, y, height above the margin]. */
export function planHip(outline: readonly FrontPoint[], options?: { rise?: number; margin?: number; blunt?: number }): { base: [number, number][]; foot: [number, number][]; faces: [number, number, number][][] }
/** The outline moved inwards, point for point. Edges that are used up shrink to a point. Null when nothing is left. */
export function inset(outline: readonly FrontPoint[], distance: number): [number, number][] | null
/** Builds planned stones from depth d0 to their highest point d1. Tones need a material with `vertexColors`. Returns the number of stones. */
export function layStones(mesh: FacadeMesh, frame: Frame, stones: readonly PlannedStone[], options?: { d0?: number; d1?: number; dress?: StoneDressing | 'diamond'; zone?: Zone; tone?: number; warm?: number; uneven?: number; ground?: number; edge?: number; bevel?: number; rise?: number; wide?: number; margin?: number; blunt?: number }): number
