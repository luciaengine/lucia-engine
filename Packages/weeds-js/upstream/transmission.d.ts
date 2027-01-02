import type {Material} from 'three'

export interface LeafOptions {
  /** 0 disables transmitted sunlight. 1 uses the natural species preset (default). */
  translucency?: number
}
export interface LeafMaterialOptions extends LeafOptions {
  species?: string
  /** Read the existing organ and transmission attributes on baked plant geometry. */
  plant?: boolean
  /** Use the tissue markers on mixed tree and shrub sheets. */
  tissue?: boolean
  season?: 'peak' | 'spring' | 'summer' | 'autumn' | 'winter'
}
type RGB = [number,number,number]
type Palette = Readonly<RGB>
export const leafOptics: Readonly<Record<string,
  Readonly<{rgb: Palette, thickness: number}> |
  Readonly<{microns: number, spring: Palette, summer: Palette, autumn: Palette, reliefTint?: Palette, summerProjection?: number}>>>
export function leafTransmittance(species?: string, translucency?: number, season?: LeafMaterialOptions['season']): RGB
export const leafTransmissionGLSL: string
export function applyLeafTransmission<T extends Material>(material: T & {isNodeMaterial?:never}, options?: LeafMaterialOptions): T

type Shader = Parameters<Material['onBeforeCompile']>[0]
/** @internal Shared by the classic renderers. */
export function patchLeafShader(shader: Pick<Shader,'fragmentShader'>,
  options?: {pass?:string,vein?:string,normal?:string,before?:string}): void
/** @internal */
export function bindLeafColour(shader: Shader, options: LeafMaterialOptions): string
/** @internal */
export function leafVariant<T extends Material>(material:T, options: LeafMaterialOptions): T
