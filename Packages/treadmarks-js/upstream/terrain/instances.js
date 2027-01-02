import {
  Color, Euler, InstancedBufferAttribute, InstancedMesh, Matrix4, Quaternion, StreamDrawUsage, Vector3,
} from 'three'
import { hash } from './profiles.js'

// The renderer consumes ranges on the next draw. Keep the union if several
// simulation ticks or cameras precede that draw.
function edits(attr, capacity) {
  attr.setUsage(StreamDrawUsage)
  const blocks = new Uint8Array(Math.ceil(capacity / 16))
  const ranges = Array.from(blocks, () => ({ start: 0, count: 0 }))
  let changed = false
  function mark(i) {
    if (!changed && attr.updateRanges.length === 0) blocks.fill(0)
    blocks[i >> 4] = 1
    changed = true
  }
  function flush() {
    if (!changed) return 0
    const list = attr.updateRanges
    changed = false
    list.length = 0
    let bytes = 0
    for (let i = 0; i < blocks.length;) {
      if (!blocks[i]) { i++; continue }
      const start = i
      do i++; while (i < blocks.length && blocks[i])
      const range = ranges[list.length]
      range.start = start * 16 * attr.itemSize
      range.count = Math.min(capacity, i * 16) * attr.itemSize - range.start
      list.push(range)
      bytes += range.count * 4
    }
    attr.needsUpdate = true
    return bytes
  }
  return { mark, flush, bytes: blocks.byteLength }
}

// Group updates by a few adjacent slots. Pending writes survive several
// substeps and are consumed by the renderer at its next draw.
export function instances(group, geometry, material, capacity, palette, seed, name, tint = false, variation = 1, trackLift = false) {
  // Stay out of Three's small-instance uniform buffer path. On WebGL2
  // a single block may be as small as 16 KiB and is rewritten as a whole.
  const mesh = new InstancedMesh(geometry, material, Math.max(1025, capacity))
  mesh.count = 0
  // Slots in use. The mesh draws a new one only after its matrix is published.
  let used = 0
  mesh.name = name
  mesh.frustumCulled = false
  mesh.castShadow = !material.transparent
  mesh.receiveShadow = true
  const colour = palette && new Color()
  function dye(i, value) {
    colour.setHex(palette[Math.floor(hash(i, seed, 41) * palette.length)])
    const intensity = .63 + .57 * hash(i, seed, 217)
    mesh.setColorAt(i, colour.multiplyScalar((1 - variation + intensity * variation) * value))
  }
  if (palette) for (let i = 0; i < capacity; i++) dye(i, 1)
  group.add(mesh)
  const matrix = new Matrix4(), hidden = new Matrix4(), euler = new Euler(), quaternion = new Quaternion()
  const collapsed = new Vector3(.00001, .00001, .00001)
  const size = new Vector3(), position = new Vector3()
  const attr = mesh.instanceMatrix, matrices = edits(attr, capacity)
  const colours = tint ? edits(mesh.instanceColor, capacity) : null
  const lifted = trackLift ? new InstancedBufferAttribute(new Float32Array(capacity), 1) : null
  const offsets = lifted && edits(lifted, capacity)
  if (lifted) geometry.setAttribute('tmLift', lifted)
  function lift(i, height) {
    const value = Math.fround(Math.max(0, height))
    if (lifted.array[i] === value) return
    lifted.array[i] = value
    offsets.mark(i)
  }
  const shade = tint ? new Uint8Array(capacity).fill(255) : null
  function stain(i, value) {
    const tone = Math.min(255, Math.round(value * 255))
    if (tone === shade[i]) return
    shade[i] = tone
    dye(i, tone / 255)
    colours.mark(i)
  }
  // r185/186 copy the ranges to an internal interleaved buffer. They clear
  // the copy only. Retiring the source here also handles the first upload.
  mesh.onAfterRender = () => {
    attr.clearUpdateRanges()
    mesh.instanceColor?.clearUpdateRanges()
    lifted?.clearUpdateRanges()
  }
  function pose(i, x, y, z, ax, ay, az, sx, sy, sz, drape = false) {
    position.set(x - group.position.x, y, z - group.position.z)
    size.set(sx, sy, sz)
    quaternion.setFromEuler(euler.set(ax, ay, az, 'YXZ'))
    matrix.compose(position, quaternion, size)
    // Keep the slot and its colour through a fold. A tiny nonzero scale
    // keeps the normal transform finite while the conforming mesh draws it.
    const transform = drape ? hidden.copy(matrix).scale(collapsed) : matrix
    if (i < used) {
      // A neighbouring tile may have moved while this blade is still held
      // down. Compare at the exact precision of its GPU attribute.
      let j = 0
      while (j < 16 && attr.array[i * 16 + j] === Math.fround(transform.elements[j])) j++
      if (j === 16) return matrix.elements
    } else used = i + 1
    mesh.setMatrixAt(i, transform)
    matrices.mark(i)
    return matrix.elements
  }
  function trim(count) {
    used = count
    mesh.count = Math.min(mesh.count, count)
  }
  function flush() {
    mesh.count = used
    return matrices.flush() + (colours?.flush() ?? 0) + (offsets?.flush() ?? 0)
  }
  let bytes = attr.array.byteLength + (mesh.instanceColor?.array.byteLength ?? 0) + matrices.bytes
  if (tint) bytes += colours.bytes + shade.byteLength
  if (offsets) bytes += offsets.bytes
  for (const a of Object.values(geometry.attributes)) bytes += a.array.byteLength
  bytes += geometry.index?.array.byteLength ?? 0
  return {
    mesh, pose, trim, stain, shade, lift: lifted && lift, flush, bytes,
    move(i, x, z) {
      attr.array[i * 16 + 12] = x - group.position.x
      attr.array[i * 16 + 14] = z - group.position.z
      matrices.mark(i)
    },
    dispose(releaseMaterial = true) {
      mesh.removeFromParent()
      mesh.dispose()
      geometry.dispose()
      if (releaseMaterial) material.dispose()
    },
  }
}
