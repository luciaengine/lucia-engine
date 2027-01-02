import type { BufferGeometry, CubeTexture, Group, Material, Matrix4, Mesh, MeshStandardMaterial, Vector4 } from 'three'
import type { GroundPoint, SurfaceStamp } from '../index.js'

export type Soil = 'snow' | 'mud' | 'sand' | 'wetSand' | 'earth' | 'grass' | 'leaves'
export type FootProfile = 'boot' | 'barefoot' | 'hoof' | 'paw'

export interface TerrainStamp extends Partial<SurfaceStamp> {
  x: number
  z: number
  /** Stance from heel strike (0) to push-off (1). Stream successive phases on the same slot. Default 1. */
  phase?: number
  profile?: FootProfile
  gait?: 'walk' | 'run' | 'limp'
  /** Side carrying less weight when limping. */
  favour?: -1 | 1
  /** Signed longitudinal grade. Positive climbs into the forefoot. */
  slope?: number
  /** Toe or sole slide, in metres. */
  slide?: number
  /** Metres per second. */
  speed?: number
  /** Wheel yaw relative to the path, in radians. */
  steer?: number
  /** Signed lateral load transfer. Positive loads the right side. */
  transfer?: number
  /** Initial load and transfer for a wheel or runner sweep. Automatic in track(). */
  fromPressure?: number
  fromTransfer?: number
  /** Rolling distance at the start of a truck sweep, in metres. Automatic in track(). */
  fromTravel?: number
  tread?: 'bike' | 'van' | 'truck'
  /** Tread repeat in metres. */
  pitch?: number
}

export interface TerrainFoliage {
  leaves?: number
  grass?: number
  size?: readonly [number, number]
  /** Defaults to the initial terrain centre. */
  centre?: readonly [number, number]
  /** Approximate time to recover, in seconds, after the initial hold. */
  recovery?: number
  density?(x: number, z: number, kind: 'grass' | 'leaves'): number
}

/** Borrowed until the callback returns. Coordinates and diameters in metres. */
export interface PowderImpulse {
  readonly position: readonly [number, number, number]
  readonly direction: readonly [number, number, number]
  /** Airborne tracer mass in kg. */
  readonly mass: number
  readonly grain: number
  readonly looseness: number
}
export interface SnowContact<M extends Material = MeshStandardMaterial> {
  /** Optional borrowed material for displaced solids. Receives no per-instance tint. */
  clumpMaterial?: M
  /** Fraction of the surface supported by bonds, from loose to packed. */
  cohesion?: number
  /** Fresh bulk density in kg per cubic metre. */
  density?: number
  /** Representative grain diameter in metres. */
  grain?: number
  onImpulse?(impulse: PowderImpulse): void
}

export interface TerrainOptions<M extends Material = MeshStandardMaterial> {
  /** Borrowed for the lifetime of these tracks. */
  material: M
  kind?: Soil
  /** Use external to leave a state-reading host material untouched. */
  materialMode?: 'standalone' | 'external'
  /** World bounds of a changed block. Sample the finished mesh after flush returns. */
  onReliefChange?(minX: number, minZ: number, maxX: number, maxZ: number, cell: number): void
  /** Opt into cohesive snow, contact impulses and weathering of tracks. */
  snow?: SnowContact<M>
  height?(x: number, z: number, cell: number): number
  seed?: number
  detail?: number
  wetness?: number
  centre?: readonly [number, number]
  /** Square grid intervals, a multiple of 48. */
  resolution?: number
  /** Near to far rectangular intervals. Overrides resolution. */
  layout?: ReadonlyArray<readonly [number, number]>
  /** Spacing of the smallest cells, in metres. */
  cell?: number
  levels?: number
  /** Depth at unit load in metres. */
  sink?: number
  /** Thickness of the top layer in metres. */
  cover?: number
  /** Angle of repose of loose dry sand in degrees. */
  repose?: number
  /** Maximum number of awake tiles per level per 30 Hz solver step. */
  tileBudget?: number
  /** Seconds between two solutions of the water table in wet clay. Default 0, every step. */
  waterInterval?: number
  /** Half-life of trapped pore water in active solver seconds. Zero releases it immediately. */
  seepage?: number
  /** Expressible fraction of collapsed pore space, scaled by wetness. Mud defaults to .405 and wet sand to .093. */
  poreWater?: number
  /** Optional linear sky and shoreline probe for wet mud. The caller retains ownership. */
  waterEnvironment?: CubeTexture
  /** Borrowed world-to-unit-sphere transform of a nearby object that blocks the sky in pools. */
  waterOccluder?: Matrix4
  /** Capacity for persistent solids. Zero disables debris. */
  fragments?: number
  /** Number of simultaneous slots accepted by track(). */
  contacts?: number
  foliage?: TerrainFoliage | null
}

export interface TerrainPoint extends GroundPoint {
  material: Soil
  pressure: number
  damage: number
  /** External mode offers signed height change in metres. Positive is a bank. */
  heightChange?: number
  /** External mode. Normalized pressure retained at the surface. */
  compaction?: number
  /** External mode. Fraction of the underlying layer exposed by the cut. */
  exposedLayer?: number
  /** External mode. Retained water equivalent in metres, excluding standing water. */
  poreWater?: number
  /** External mode. Fraction loosened by the contact, from zero to one. */
  looseness?: number
  /** Local coverage under settled snow clumps. */
  debris?: number
}

export interface SoilVolume {
  /** Cubic metres, measured on the composite simulation grid. */
  cut: number
  bank: number
  compressed: number
  /** Net external input on a weatherable snow bed, relative to the undisturbed blanket. */
  refilled?: number
  /** Combined free and retained pore water, in cubic metres. */
  water: number
}

export interface TerrainStats {
  readonly pressedCells: number
  readonly activeTiles: number
  readonly changedTiles: number
  readonly uploadBytes: number
  readonly airborne: number
  /** Wet clods held by the tread before separation. */
  readonly sticking: number
  readonly settled: number
  readonly foldedLeaves: number
  /** Pressed leaves whose two halves have separated. */
  readonly brokenLeaves: number
  readonly bentGrass: number
  readonly tornGrass: number
}

/** A loose leaf of the bed. Borrowed until the visitor returns. */
export interface LooseLeaf {
  readonly id: number
  /** Outline: beech, oak, maple or willow. */
  readonly kind: number
  readonly x: number
  readonly y: number
  readonly z: number
  readonly yaw: number
  readonly length: number
  readonly breadth: number
  /** Scale of the relief, and the angle of each half about the midrib. */
  readonly thin: number
  readonly fold: number
  readonly load: number
  /** Linear colour without the shade that pressure and depth in the pile add, which is `tone`. */
  readonly r: number
  readonly g: number
  readonly b: number
  readonly tone: number
}
/** Angles in YXZ order, with the yaw that was asked for. */
export interface LeafPose { y: number; tilt: number; roll: number; fold: number; thin: number; tone: number }

export interface TerrainTracks<M extends Material = MeshStandardMaterial> {
  readonly mesh: Mesh<BufferGeometry, M>
  readonly group: Group
  readonly stats: TerrainStats
  /** Borrowed contact pulses in mesh-local metres. Null on beds without wet clay. */
  readonly rings: {
    /** Each xyzw vector holds x, z, age in seconds and strength. A negative strength selects the impact duration. */
    readonly waves: readonly Readonly<Vector4>[]
    readonly duration: number
    readonly impactDuration: number
    readonly active: boolean
  } | null
  /** False when no simulation, cover, wake or publication work is pending. */
  readonly active: boolean
  /** Multiply the signed depth in tmBed.y by -sink for height change in metres. */
  readonly sink: number
  readonly bytes: Readonly<Record<'geometry' | 'simulation' | 'water' | 'tiles' | 'contacts' | 'grain' | 'debris' | 'foliage' | 'staging', number>>
  /** Uses borrowed storage when out is omitted. Height excludes free water. */
  surfaceAt(x: number, z: number, out?: { normal: [number, number, number] }): TerrainPoint | null
  stamp(mark: TerrainStamp): boolean
  /** Accumulate a sweep. Set end on the final sample before reusing a slot. */
  track(slot: number, mark: TerrainStamp, end?: boolean): boolean
  /** Visit each leaf whose centre a contact of this width passed between two points. Return true to take it off the bed. Returns the number taken. */
  sweepLeaves(fromX: number, fromZ: number, x: number, z: number, width: number, visit: (leaf: LooseLeaf) => boolean): number
  /** How a leaf would lie on top of the bed at a place. Null outside the planted area. */
  previewLeaf(id: number, x: number, z: number, yaw: number, load: number, out: LeafPose): LeafPose | null
  /** Put a taken leaf down. False outside the planted area, where the caller keeps it. */
  layLeaf(id: number, x: number, z: number, yaw: number, load?: number): boolean
  /** Put a taken leaf back where it lay when the bed was planted. */
  returnLeaf(id: number): boolean
  /** Requires snow options. Downwind velocity (m/s) and fresh thickness rate (m/s). */
  setSnowWeather(windX?: number, windZ?: number, accumulation?: number): void
  focus(x: number, z: number): boolean
  /** Uses borrowed storage when out is omitted. */
  volume(out?: Partial<SoilVolume>): SoilVolume
  advance(seconds: number): void
  flush(): void
  update(seconds?: number): void
  reset(): void
  dispose(): void
}

export function createTerrainTracks<M extends MeshStandardMaterial>(options: TerrainOptions<M>): TerrainTracks<M>
