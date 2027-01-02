import type { DataTexture, InstancedBufferGeometry, Mesh, Object3D, Vector2 } from 'three'
import type { Node, NodeMaterial, WebGPURenderer } from 'three/webgpu'
import type {
  GroundEffects as ClassicEffects, GroundEffectsOptions, ImprintMap, ImprintMark,
  ImprintSourceContact, ImpactUniforms, ContactFrame, SurfaceMarks,
} from '../index.js'

export * from '../index.js'

export interface GroundEffects extends Omit<ClassicEffects, 'cloud'> {
  cloud: Mesh<InstancedBufferGeometry, NodeMaterial>
}
export function createGroundEffects(parent: Object3D, options?: GroundEffectsOptions): GroundEffects

export interface ImprintFieldOptions {
  /** Lower left of the usable chart, in metres. */
  x?: number
  z?: number
  /** Includes one apron texel at each end. Defaults to 258. */
  edge?: number
  /** Pixels per metre. Defaults to 64. */
  rate?: number
  /** Seconds until pressure and rim refill. Defaults to 60. */
  traceDuration?: number
  /** Bounded mark history. Defaults to 256. */
  capacity?: number
}

export interface UploadStats {
  readonly writes: number
  readonly bytes: number
  readonly pages: number
}

export interface ImprintField {
  readonly x: number
  readonly z: number
  readonly edge: number
  readonly rate: number
  readonly traceDuration: number
  readonly texture: DataTexture
  readonly clock: Vector2
  readonly stats: UploadStats
  stamp(mark: ImprintMark): boolean
  contact(hit: ImprintSourceContact & ContactFrame, chart?: ImprintMap): boolean
  contact(hit: ImprintSourceContact, chart: ImprintMap): boolean
  update(dt: number): void
  /** Flush before rendering. The returned statistics are reused. */
  flush(renderer: WebGPURenderer): UploadStats
  clear(): void
  dispose(): void
}
export function createImprintField(options?: ImprintFieldOptions): ImprintField

type Scalar = number | Node<'float'>
export interface ImprintSample {
  ink: Node<'vec4'>
  seconds: Node<'float'>
  trough: Node<'float'>
  lip: Node<'float'>
}
export function sampleImprintNode(field: ImprintField, at: Node<'vec2'>): ImprintSample
export function imprintFilmNode(
  colour: Node<'vec3'> | Node<'color'>, roughness: Scalar, ink: Node<'vec4'>,
  seconds: Scalar, surfaceWet: Scalar, opacity: Scalar,
): { colour: Node<'vec3'>; roughness: Node<'float'>; height: Node<'float'> }
export function contactWaveNode(
  uniforms: ImpactUniforms, at: Node<'vec3'>, up: Node<'vec3'>, pixel: Scalar,
): Node<'vec4'>

export interface ImprintOptions {
  field: ImprintField
  waves?: ImpactUniforms
  /** Chart in metres, defaults to world XZ before displacement. */
  chart?: Node<'vec2'>
  /** Unit world-space up for the rings. Defaults to the geometry normal. */
  up?: Node<'vec3'>
  surfaceWet?: Scalar
  /** Puddle mask. Suppresses transfer and admits waves. */
  water?: Scalar
  opacity?: Scalar
  /** Trough and displaced lip amplitudes in metres. */
  depth?: Scalar
  rim?: Scalar
  /** Set false for a host that already displaces the mesh. */
  displace?: boolean
}
/** Attach to the supplied material in place. The returned function restores it. */
export function attachImprints(material: NodeMaterial, options: ImprintOptions): () => void

import type { MeshStandardNodeMaterial } from 'three/webgpu'
import type { SnowContact as Snow, TerrainOptions as Options, TerrainTracks as Tracks } from '../terrain/index.js'

export type SnowContact<M extends MeshStandardNodeMaterial = MeshStandardNodeMaterial> = Snow<M>
export type TerrainOptions<M extends MeshStandardNodeMaterial = MeshStandardNodeMaterial> = Options<M> & {
  /** Batch many scattered edits on native WebGPU. Use ranges to force Three's regular uploads. */
  upload?: 'auto' | 'ranges'
}
export type TerrainTracks<M extends MeshStandardNodeMaterial = MeshStandardNodeMaterial> = Tracks<M>
export function createTerrainTracks<M extends MeshStandardNodeMaterial>(options: TerrainOptions<M>): TerrainTracks<M>

/** Colour, roughness and height of hard ground under its marks. */
export function marksFilmNode(colour: Node<'vec3'>, roughness: Scalar, marks: Node<'vec4'>, relief?: Scalar): {
  colour: Node<'vec3'>
  roughness: Node<'float'>
  height: Node<'float'>
  rubber: Node<'float'>
  soil: Node<'float'>
  water: Node<'float'>
  cut: Node<'float'>
}
export function sampleMarksNode(marks: SurfaceMarks, at: Node<'vec2'>, far?: SurfaceMarks): Node<'vec4'>
/** Shows the marks on a standard node material. Call the result to take them off. */
export function attachMarks(material: MeshStandardNodeMaterial, options: {
  marks: SurfaceMarks
  /** A longer, coarser map of the same contacts, shown where `marks` ends. */
  far?: SurfaceMarks
  /** Place on the plane of the marks. Defaults to world x and z. */
  chart?: Node<'vec2'>
  /** 0 in a pore, 1 on top of a stone. */
  relief?: Scalar
  bump?: number
  /** Ground that is always dirty or wet, as the same four shares. */
  base?: Node<'vec4'>
}): (() => void) & { readonly film: ReturnType<typeof marksFilmNode> }
