import type { Matrix4, Vector3 } from 'three'
import type { Detail, FacadeMesh, Frame, Zone } from '../facade/index.js'

type Point = [number, number]
export type CarvedOrder = 'corinthian' | 'ionic'
/** A straight line to [offset, height] or a named curve to that point. */
export type MouldingStep = readonly [number, number] | readonly ['recta' | 'reversa' | 'ovolo' | 'cove', number, number] | readonly ['torus', number, number, number?]
/** Section of a moulding from its foot at the wall to the top, for `FacadeMesh.run` and `ledge`. */
export function moulding(start: readonly [number, number], ...steps: MouldingStep[]): Point[]
/** Sections [radius, y] for `FacadeMesh.lathe`. */
export function atticBase(radius: number, height?: number): Point[]
export function shaft(radius: number, height: number, options?: { taper?: number }): Point[]
export function vaseProfile(height?: number, width?: number): Point[]

/** Closed or open skin with one value of `shade` per vertex, darker in hollows. */
export interface CarvedSurface { position: number[][]; normal: number[][]; shade: number[]; index: number[] }
/** Carved capital without its abacus, standing on y = 0. Shared between equal calls, so do not change it. */
export function capital(order: CarvedOrder, options?: { radius?: number; height?: number; width?: number; detail?: Detail }): CarvedSurface
/** Adds a carved surface; its shade needs a material with `vertexColors`. */
export function addSurface(mesh: FacadeMesh, surface: CarvedSurface, zone?: Zone): FacadeMesh
export function carvedColumn(mesh: FacadeMesh, position: Vector3 | { x: number; y: number; z: number }, options?: { height?: number; radius?: number; order?: CarvedOrder; taper?: number; zone?: Zone; carving?: Zone; detail?: Detail; turn?: number }): void
export function vaseBaluster(mesh: FacadeMesh, matrix: Matrix4, options?: { height?: number; width?: number; zone?: Zone; detail?: Detail }): void
/** `rise` is the height gained between s0 and s1. */
export function vaseBalustrade(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: { height?: number; depth?: number; width?: number; pitch?: number; rise?: number; d?: number; zone?: Zone; detail?: Detail }): void
/** Upright section [d, y] moved along points in space; d points to the right of the travel. List the section so that it climbs on the side of greater d. */
export function sweep(mesh: FacadeMesh, line: readonly Vector3[], section: readonly (readonly [number, number])[], zone?: Zone, options?: { crease?: number }): FacadeMesh
/** Balustrade along points in space, for curved and winding stairs. The points are its foot; `cap` is the zone of the handrail. */
export function rampBalustrade(mesh: FacadeMesh, line: readonly Vector3[], options?: { height?: number; depth?: number; width?: number; pitch?: number; zone?: Zone; cap?: Zone; detail?: Detail }): void
export function modillions(mesh: FacadeMesh, frame: Frame, s0: number, s1: number, y: number, options?: { reach?: number; width?: number; height?: number; pitch?: number; d?: number; zone?: Zone }): void

export interface ClayOptions { /** Width of the blend with what is there. */ k?: number; /** Removes instead of adding. */ cut?: boolean }
/** Volumes that melt into each other or are cut out, turned into one clean surface. `fold` maps mirrored space onto the part that is modelled. */
export class Clay {
  constructor(options?: { fold?: (x: number, y: number, z: number) => [number, number, number] })
  /** Signed distance, negative inside; `reach` round `centre` bounds the volume. */
  solid(distance: (x: number, y: number, z: number) => number, centre: readonly number[], reach: number, options?: ClayOptions): this
  ball(centre: readonly number[], radius: number | readonly number[], options?: ClayOptions & { turn?: readonly [number, number, number] }): this
  /** Tube through points with one radius or one per point. */
  limb(points: readonly (readonly number[])[], radius: number | readonly number[], options?: ClayOptions): this
  /** Surface inside a box, open where the box cuts it. `mirror` lists axes of symmetry, `error` in metres thins even parts. */
  mesh(low: readonly number[], high: readonly number[], step: number, options?: { cavity?: number; mirror?: readonly (0 | 1 | 2)[]; error?: number }): CarvedSurface
}
/** Fewer triangles where a surface is even. */
export function thin(surface: CarvedSurface, error: number): CarvedSurface
