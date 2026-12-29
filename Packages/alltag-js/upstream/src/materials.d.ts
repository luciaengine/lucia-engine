import type { Material } from 'three'
import type { Finish } from './plan.js'
export type Slot = 'wood' | 'zinc' | 'steel' | 'enamel' | 'paint' | 'rubber' | 'cloth' | 'brass' | 'clay' | 'earth' | 'glass' | 'window' | 'water' | 'paper' | 'lacquer' | 'iron' | 'timber' | 'endgrain' | 'hay' | 'wisp' | 'glow'
export type Overrides = Partial<Record<Slot, Material>>
export type Debug = 'beauty' | 'slots' | 'wear' | 'wire'
export interface MaterialOptions {
  size?: 0 | 64 | 128 | 256 | 512 | 1024
  wetness?: number
  overrides?: Overrides
  debug?: Debug
}
export interface MaterialProvider { get(slot: Slot): Material, readonly debug?: Debug }
export interface Palette extends MaterialProvider {
  readonly wetness: number
  setWetness(value: number): void
  dispose(): void
}
export const finishes: Readonly<Record<Exclude<Finish, `#${string}`>, number>>
export const tint: Readonly<Record<Slot, number>>
export function createMaterials(options?: MaterialOptions): Palette
