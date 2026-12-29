import type { Group, Matrix4, Object3D } from 'three'
import type { Anchor, Box, Contact, Frame, Kind, Matrix, Plan, Point, Pose, State, Surface } from './plan.js'
import type { MaterialProvider, Overrides, Slot } from './materials.js'
import type { GraphicsProvider } from './signs.js'

export type LOD = 'near' | 'mid' | 'far'
export interface BuildOptions { lod?: LOD, materials?: MaterialProvider | Overrides, graphics?: GraphicsProvider }
export interface Part {
  id: string, rig: string, slot: Slot, first: number, count: number, min: Point, max: Point
}
export interface Stats { drawCalls: number, triangles: number, vertices: number, bytes: number, buffers: number }
export interface Model<K extends Kind = Kind> {
  readonly plan: Plan<K>
  readonly group: Group
  readonly lod: LOD
  readonly parts: Part[]
  readonly state: State<K>
  readonly pose: Pose<K>
  readonly anchors: Anchor[]
  readonly contacts: Contact[]
  readonly surfaces: Surface[]
  readonly collision: Box[]
  readonly spaces: Box[]
  readonly stats: Stats
  setState(patch: Partial<State<K>>): Pose<K>
  describe(frame?: Frame): Pose<K>
  dispose(): void
}
export interface Instance { id: string, matrix: Matrix | Matrix4 }
export interface Batch {
  readonly group: Group
  readonly ids: string[]
  readonly stats: Stats
  idAt(mesh: Object3D, index: number): string | undefined
  dispose(): void
}
export interface Prepared<K extends Kind = Kind> {
  readonly plan: Plan<K>
  readonly stats: Stats
  instantiate(rows: Instance[]): Batch
  dispose(): void
}
export interface Builders<Allowed extends Kind = Kind> {
  buildObject<K extends Allowed>(plan: Plan<K>, options?: BuildOptions): Model<K>
  prepareObject<K extends Allowed>(plan: Plan<K>, options?: BuildOptions): Prepared<K>
}
