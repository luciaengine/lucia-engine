import { Color, DynamicDrawUsage, InstancedMesh, Matrix4 } from 'three'
import { checkProgress, coverLayout, slatProfile } from './workshop/cover.js'
import { markRigDynamic } from './rigGroup.js'
import { workshop } from './workshop/frame.js'

// Compile one neutral slat using the exact same profile, hard edges and UV
// layout as the static pool. Its local origin is the centre of its section.
function template(width, low) {
  const f = workshop('cover', [{ x: -.5, z: 0 }, { x: .5, z: 0 }], {})
  f.sheet('slat', slatProfile(width, low), 0xffffff, 'cover', false)
  const [mesh] = f.finish().group.children
  mesh.material.dispose()
  return mesh.geometry
}

/** A complete local-space view of a pool. Keep the source alive for its
 * materials and stationary geometry. Only the slats use a new GPU buffer. */
export function createCoverRig(model) {
  const { plan, group: source } = model ?? {}
  const { cover, pool } = plan ?? {}
  if (plan?.kind !== 'pool' || cover?.type !== 'slatted' || !source?.isGroup || !pool)
    throw new TypeError('Use a standalone pool with a slatted cover.')
  checkProgress(cover.progress)
  const original = source.children.find(mesh => mesh.name === 'cover')
  const colors = original?.geometry?.attributes.color
  // Four or eight profile corners, each with a side quad and two cap vertices.
  const stride = colors?.count / cover.count
  if (!original?.isMesh || original.isInstancedMesh || !original.material?.isMaterial ||
    ![24, 48].includes(stride) || !Number.isInteger(cover.count) || cover.count < 1 ||
    ![pool.length, pool.rimY, pool.waterY, cover.width].every(Number.isFinite) ||
    pool.length < 4 - 1e-6 || pool.length > 25 + 1e-6 || cover.width <= 0)
    throw new TypeError('Expected the original pool cover batch.')
  const layout = coverLayout(pool)
  if (layout.count !== cover.count) throw new TypeError('Invalid pool cover dimensions.')
  const [a, b] = plan.anchors
  const x = (a.x + b.x) / 2, z = (a.z + b.z) / 2
  const dx = (b.x - a.x) / pool.length, dz = (b.z - a.z) / pool.length

  const group = source.clone(false)
  const geometry = template(cover.width, stride === 24)
  const slats = new InstancedMesh(geometry, original.material, layout.count)
  slats.name = original.name
  // The compiler may have rebased a distant batch for Float32 precision.
  slats.position.copy(original.position)
  const originX = x - slats.position.x, originZ = z - slats.position.z
  slats.castShadow = original.castShadow
  slats.receiveShadow = original.receiveShadow
  slats.visible = original.visible
  slats.layers.mask = original.layers.mask
  slats.renderOrder = original.renderOrder
  slats.instanceMatrix.setUsage(DynamicDrawUsage)
  if (original.material.vertexColors) {
    const tint = new Color()
    for (let i = 0; i < layout.count; i++) slats.setColorAt(i, tint.fromBufferAttribute(colors, i * stride))
  }
  for (const mesh of source.children) group.add(mesh === original ? slats : mesh.clone(false))
  markRigDynamic(group)

  // The axis is the line between the two inside ends of the pool. Reapply
  // absolute poses so that scrubbing backwards never integrates a delta.
  const matrix = new Matrix4()
  const tip = { ...cover.tip }
  let progress, radius, disposed = false
  function place(i, u, y, angle) {
    const c = Math.cos(angle), s = Math.sin(angle)
    matrix.set(
      dx*c, -dx*s, -dz, originX + dx*u,
      s, c, 0, y - slats.position.y,
      dz*c, -dz*s, dx, originZ + dz*u,
      0, 0, 0, 1
    )
    slats.setMatrixAt(i, matrix)
  }
  function setProgress(value) {
    if (disposed) throw new Error('The cover rig has been disposed.')
    checkProgress(value)
    if (value === progress) return
    const pose = layout.pose(value)
    pose.each(place)
    progress = value
    radius = pose.radius
    tip.x = x + dx * pose.tipX
    tip.y = layout.water
    tip.z = z + dz * pose.tipX
    slats.instanceMatrix.needsUpdate = true
    slats.computeBoundingBox()
    slats.computeBoundingSphere()
  }
  function dispose() {
    if (disposed) return
    disposed = true
    group.removeFromParent()
    slats.dispose()
    geometry.dispose()
  }
  setProgress(cover.progress)
  return {
    group, get tip() { return tip }, get progress() { return progress }, get radius() { return radius },
    setProgress, dispose
  }
}
