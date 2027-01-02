import type { Group, Material } from 'three'
import type { FacadeMesh } from '../facade/index.js'

export type WheelZone = 'wood' | 'wet' | 'iron' | 'stone' | 'water'
export type WaterPoint = readonly [number, number, number]
export interface WheelOptions { radius?: number; width?: number; /** Depth of the bucket ring. */ shroud?: number; buckets?: number; arms?: number; /** Radius of the axle tree. */ axle?: number; /** Axle beyond the wheel on each side. */ reach?: number; /** Throw of a crank on the +x end, 0 for none. */ crank?: number }
export const waterWheelZones: readonly WheelZone[]
/** Overshot wheel round the x axis with its middle at the origin. */
export function overshotWheel(mesh: FacadeMesh, options?: WheelOptions): { end: number; pin: number }
export interface LaunderOptions { width?: number; depth?: number; /** Share of the depth that is full of water, 0 for a dry trough. */ fill?: number; board?: number; ground?: ((x: number, z: number) => number) | null; /** Distance of the trestles. */ pitch?: number; clear?: number }
/** Open trough of planks on trestles. Points are [x, y, z] with y at the floor of the trough. */
export function launder(mesh: FacadeMesh, line: readonly WaterPoint[], options?: LaunderOptions): FacadeMesh
export function waterFall(mesh: FacadeMesh, from: WaterPoint, direction: readonly [number, number], options?: { width?: number; speed?: number; to?: number; steps?: number; thick?: number }): FacadeMesh
export interface PumpingWheelOptions extends WheelOptions { ground?: (x: number, z: number) => number; pump?: boolean; materials?: Partial<Record<WheelZone, Material>> }
export interface PumpingWheel { group: Group; wheel: Group; end: number; /** The rocking beam, the end of the crank pin and the places of the pumps; absent without `pump`. */ beam?: Group; pin?: number; pumps?: number[]; /** Releases the geometries and the own materials. */ dispose(): void; /** Turns the wheel to an angle in radians and moves the pump with it. */ set(angle: number): PumpingWheel }
export function createPumpingWheel(options?: PumpingWheelOptions): PumpingWheel
