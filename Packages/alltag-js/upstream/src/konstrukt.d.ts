import type { Site } from './placement.js'
interface XYZ { x: number, y: number, z: number }
interface Mark { id?: string, role?: string }
interface Connector extends Mark { position?: XYZ, direction?: XYZ, width?: number, boreDiameter?: number }
interface Surface extends Mark { points?: readonly XYZ[] }
interface Track { sections?: readonly { left: XYZ, right: XYZ }[], trackWidth?: number }
type Outline = ReadonlyArray<XYZ | readonly number[]>
/** A structural subset of a KonstruktJS placement. Requires no runtime import from KonstruktJS. */
export interface Structure {
  colliders?: ReadonlyArray<Mark & { matrix?: { elements: ArrayLike<number> }, center?: XYZ, size?: XYZ }>
  footings?: readonly { position?: XYZ }[]
  surfaces?: readonly Surface[]
  wallAnchors?: readonly Connector[]
  connectors?: readonly Connector[]
  passages?: ReadonlyArray<Surface & { direction?: XYZ, width?: number }>
  openings?: ReadonlyArray<Connector & { clearWidth?: number, widthM?: number, clearance?: number }>
  road?: { sections?: readonly { center: XYZ, across: XYZ }[], width?: number, overallWidth?: number }
  stonePath?: Track
  driveway?: Track
  roundabout?: { ring?: Outline, approaches?: readonly Outline[] }
  culvert?: { deckPanels?: readonly Surface[] }
  shelter?: { accessClearance?: readonly Surface[] }
  plaza?: { outline?: Outline }
}
export type AdaptedSite = Required<Pick<Site, 'id' | 'sockets' | 'surfaces' | 'occupied' | 'paths' | 'walls'>>
export function fromKonstrukt(placement: Structure, options?: {id?: string}): AdaptedSite
