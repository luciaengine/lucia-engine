import type { Frame, Kind, Matrix, Plan, Point, State } from './plan.js'
export interface HostConditions { frame?: Frame, wetness?: number, snow?: number, dirt?: number }
export interface Print { object: string, part: string, at: Point, normal: Point, radius: number }
export interface Patch extends Print { wetness: number, snow: number, dirt: number }
export type Effect = Print & { type: 'press' } | Print & { type: 'track', from: Point, distance: number } |
  { type: 'drip', object: string, part: string, at: Point, direction: Point, litres: number }
export interface Bicycle {
  slot?: number, radius?: number, tyre?: number, barWidth?: number, wheelbase?: number, occupied?: number[]
}
export type Fit = { ok: false, reason: 'occupied' | 'wheel' | 'clearance' } |
  { ok: true, slot: number, front: Point, rear: Point, entry: Point, direction: Point }
export function effectsBetween<K extends Kind>(plan: Plan<K>, previous: Partial<State<NoInfer<K>>>,
  current: Partial<State<NoInfer<K>>>, host?: HostConditions): { patches: Patch[], events: Effect[] }
export function stack(plans: readonly Plan[], frame?: Frame): Array<{id: string, matrix: Matrix}>
export function fitBicycle(plan: Plan<'bikeRack'>, bike?: Bicycle): Fit
