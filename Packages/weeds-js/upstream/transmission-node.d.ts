import type {Node,NodeMaterial} from 'three/webgpu'
import type {LeafMaterialOptions} from './transmission.js'
export {leafOptics,leafTransmittance} from './transmission.js'
export type {LeafOptions,LeafMaterialOptions} from './transmission.js'

export interface LeafLight {
  /** Incident RGB after shadowing. All directions are normalized in view space. */
  lightColor: Node<'vec3'>
  lightDirection: Node<'vec3'>
  transmittance: Node<'vec3'>
  vein?: Node<'float'> | number
  normal?: Node<'vec3'>
  view?: Node<'vec3'>
  albedo?: Node<'vec3'>
}
export function leafTransmissionNode(input: LeafLight): Node<'vec3'>
export function applyLeafTransmissionNode<T extends NodeMaterial>(material: T,
  options?: LeafMaterialOptions & Partial<Pick<LeafLight,'transmittance'|'vein'>>): T
