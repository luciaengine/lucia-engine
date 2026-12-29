import type { Frame, Kind, Matrix, Pair, Plan, PlanOptions, Point, Style } from './plan.js'
export type Rect = [number, number, number, number]
export type Polygon = Pair[]
export type Area = Rect | Polygon
export interface Socket { id: string, role: string, position: Point, direction?: Point, width?: number, boreDiameter?: number }
export interface Wall { id: string, a: Pair, b: Pair, height: number }
export interface SiteSurface { id: string, role?: string, y: number, area: Area, normal?: Point, origin?: Point }
export interface Site {
  id: string
  frame?: Frame
  up?: Point
  bounds?: Area
  areas?: Array<{ id?: string, area: Area, role?: string, yaw?: number }>
  shelters?: Array<{ id?: string, area: Area, yaw?: number }>
  edges?: Area[]
  sockets?: Socket[]
  walls?: Wall[]
  occupied?: Area[]
  paths?: Area[]
  lanes?: Area[]
  sightlines?: Area[]
  doors?: Array<Area | { hinge: Pair, radius: number, from?: number, to?: number }>
  surfaces?: SiteSurface[]
  waiting?: Pair
  heightAt?(x: number, z: number): number
  normalAt?(x: number, z: number): Point
  maxSlope?: number
  tolerance?: number
}
export interface Candidate {
  at?: Pair, height?: number, area?: Area, yaw?: number, socket?: string, wall?: string, along?: number, surface?: string, priority?: number
}
export type Request<K extends Kind = Kind> = K extends Kind ? {
  id: string, kind: K, options?: Omit<PlanOptions<K>, 'seed' | 'id'>, candidates?: Candidate[], prefer?: string, reach?: number
} : never
export interface Placement<K extends Kind = Kind> {
  id: string, siteId: string, plan: Plan<K>, local: Frame, matrix: Matrix,
  mode: 'ground' | 'hung' | 'leaning' | 'resting' | 'mounted' | 'manual', fixture?: string,
  occupied: Polygon[], clearance: Polygon[]
}
export interface PlaceOptions {
  group?: 'auto' | 'yard' | 'market' | 'stop'
  items?: Request[], seed?: number, density?: number, preserve?: Placement[], style?: Style, wear?: number
}
export type Reason = 'density' | 'unavailable' | 'no-water' | 'no-support' | 'no-area' | 'unsuitable-ground' |
  'outside' | 'out-of-reach' | 'blocked' | 'no-waiting-area'
export interface Selection { placed: Placement[], rejected: Array<{ id: string, kind: string, reason: Reason }> }
export function placeSet(site: Site, options?: PlaceOptions): Selection
export function movePlacement<K extends Kind>(row: Placement<K>, local: Frame, frame?: Frame, up?: Point): Placement<K>
