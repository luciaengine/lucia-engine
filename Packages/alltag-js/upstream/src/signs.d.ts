import type { Material } from 'three'
import type { Panel, Plan } from './plan.js'
export interface GraphicsProvider { get(plan: Plan, panel: Panel): Material | null | undefined }
export interface Graphics extends GraphicsProvider { dispose(): void }
export interface GraphicsOptions {
  labels?: { returns?: string, vineyard?: string, wine?: string, stop?: string, route?: string, year?: number, stall?: string, paper?: string, prices?: string[], schedule?: string[], board?: string[], plate?: string }
  resolution?: number
  canvas?: () => HTMLCanvasElement | OffscreenCanvas
  /** Return false to fall back to the included motif. Coordinates run from zero to one. */
  draw?(context: CanvasRenderingContext2D | OffscreenCanvasRenderingContext2D, plan: Plan, panel: Panel): boolean | void
}
export function createGraphics(options?: GraphicsOptions): Graphics
