import type {Matrix4} from 'three'
import type {Node} from 'three/webgpu'
import type {PlantContacts} from './field.js'

/** Plant contact for your own node materials. */
export function plantContactNodes(controller: PlantContacts): {
  /**
   * The bent position of a vertex, after wind. point and root are positions in
   * the space of the mesh and height is the length of the plant, as a float.
   * slope is the ground gradient in x and z, level if left out.
   */
  bend(point: Node, root: Node, height: Node, slope?: Node | null): Node
  /** Once a frame after advance, with the world matrix of the meshes. */
  update(world?: Matrix4): void
}
