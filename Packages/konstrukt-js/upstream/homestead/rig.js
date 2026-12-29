import { Group, Matrix4, Vector3 } from 'three'
import { partition, sectionMesh } from '../sections.js'
import { gateClearWidth } from './fence.js'
import { describePose } from '../placement.js'
import { markRigDynamic } from '../rigGroup.js'

function checkAngle(angle) {
  if (!Number.isFinite(angle)) throw new TypeError('Expected a finite gate angle in degrees.')
  if (Math.abs(angle) > 105) throw new RangeError('Gate angles must lie between -105 and 105 degrees.')
}

const point = p => p && Number.isFinite(p.x) && Number.isFinite(p.y) && Number.isFinite(p.z)

// Validate all ownership and index ranges before allocating any GPU resources.
// Batch 0 holds the fence and the fixed halves of the hinges.
function splitPlan(model) {
  const {plan, group} = model ?? {}
  const measured=plan?.kind==='post-rail'&&plan.joinery?.layout==='gate'
  if ((!measured&&!['yardFence', 'estateFence', 'gardenPortal', 'arborGate'].includes(plan?.kind))
    || !group?.isGroup || !Array.isArray(plan.parts) || plan.gates?.length !== 1)
    throw new TypeError('Use a yardFence, estateFence, gardenPortal, arborGate or a measured post-rail gate.')
  const [gate] = plan.gates
  if (!Number.isFinite(gate?.width) || gate.width <= 0 || !Array.isArray(gate.leaves)
    || ![1, 2].includes(gate.leaves.length)) throw new TypeError('Invalid gate layout.')
  const maxAngle = gate.maxAngle ?? 105
  const swing=measured?plan.joinery.swing:null
  if(measured&&(!swing||!point(swing.hinge)||!point(plan.joinery.tangent)||
    ![swing.span,swing.depth,swing.strapDepth].every(x=>Number.isFinite(x)&&x>0)||
    gate.leaves.length!==1||maxAngle>90||gate.leaves[0]?.angle!==0))
    throw new TypeError('Invalid measured gate layout.')
  if (!Number.isFinite(maxAngle) || maxAngle < 0 || maxAngle > 105) throw new RangeError('Invalid gate swing.')
  const moving = new Map()
  for (const [i, leaf] of gate.leaves.entries()) {
    if (!leaf?.id || (i && gate.leaves[0].id === leaf.id) || !point(leaf.hinge) || !point(leaf.tip) || !Number.isFinite(leaf.width)
      || leaf.width <= 0 || !Array.isArray(leaf.partIds) || !leaf.partIds.length)
      throw new TypeError('Invalid gate leaf.')
    checkAngle(leaf.angle)
    if (Math.abs(leaf.angle) > maxAngle) throw new RangeError('Gate angle exceeds the available swing.')
    for (const id of leaf.partIds) {
      if (moving.has(id)) throw new TypeError('A gate part cannot belong to two leaves.')
      moving.set(id, i + 1)
    }
  }
  if(measured && !moving.has('gate-latch')) throw new TypeError('Missing measured gate latch.')
  for (const part of plan.parts) {
    const slot = moving.get(part.id)
    if (slot ? gate.leaves[slot - 1].id !== part.parent : gate.leaves.some(leaf => leaf.id === part.parent))
      throw new TypeError('Invalid gate part ownership.')
  }
  const batches = partition(model, moving, gate.leaves.length, !measured)
  return {gate, batches, maxAngle, swing, moving}
}

/** A local-space view of a built gate. The source owns all materials. */
export function createGateRig(model) {
  const {gate, batches, maxAngle, swing, moving} = splitPlan(model)
  const group = model.group.clone(false)
  const leaves = gate.leaves.map(({id, angle, hinge, tip}) => {
    const pivot = new Group()
    pivot.name = id
    pivot.position.copy(hinge)
    group.add(pivot)
    return {id, group: pivot, angle, hinge: {...hinge}, tip: {...tip}}
  })
  const buffers = []
  let latch,closedLatch
  for (const {mesh, sections} of batches.values()) {
    for (const [slot, parts] of sections.entries()) {
      if (!parts.length) continue
      const leaf = leaves[slot - 1]
      const bolt=swing&&leaf&&parts.find(p=>p.id==='gate-latch')
      if(bolt){
        latch=sectionMesh(mesh,[bolt],leaf.hinge)
        latch.name=bolt.id
        closedLatch=latch.position.clone()
        buffers.push(latch.geometry)
        leaf.group.add(latch)
      }
      const child = sectionMesh(mesh, bolt?parts.filter(p=>p!==bolt):parts, leaf?.hinge)
      buffers.push(child.geometry)
      const owner = leaf?.group ?? group
      owner.add(child)
    }
  }
  markRigDynamic(group)
  // Always rotate from the pose that was actually built, even if it was open.
  // Never accumulate floating point error by integrating frame deltas.
  const rest = leaves.map(({angle, hinge, tip}) => ({angle, x: tip.x - hinge.x, z: tip.z - hinge.z}))
  const width = gate.width, leafWidth = gate.leaves[0].width
  let clearWidth = swing?0:gateClearWidth(width, leafWidth, leaves)
  let disposed = false
  function rotate(i, angle) {
    const leaf = leaves[i], base = rest[i]
    if (leaf.angle === angle) return
    const yaw = (i === 0 && !swing ? -1 : 1) * (angle - base.angle) * Math.PI / 180
    leaf.angle = angle
    leaf.group.rotation.y = yaw
    const c = Math.cos(yaw), s = Math.sin(yaw)
    leaf.tip.x = leaf.hinge.x + c * base.x + s * base.z
    leaf.tip.z = leaf.hinge.z + c * base.z - s * base.x
    if(swing){
      // Take up 1 mm of the 2 mm board-side allowance as the latch
      // releases. Its far corner would otherwise scrape the keeper.
      const slide=.001*Math.min(1,angle/2)
      latch.position.copy(closedLatch).addScaledVector(model.plan.joinery.tangent,-slide)
      const bolt=(swing.span-slide)*c+swing.strapDepth*s
      const brace=leafWidth*c+swing.depth*s
      clearWidth=Math.max(0,swing.span-Math.max(bolt,brace))
    }
  }
  function setAngles(first, second = first) {
    if (disposed) throw new Error('The gate rig has been disposed.')
    checkAngle(first)
    checkAngle(second)
    if ((swing&&(first<0||second<0))||Math.abs(first) > maxAngle || Math.abs(second) > maxAngle)
      throw new RangeError('Gate angle exceeds the available swing.')
    if (leaves[0].angle === first && (leaves.length === 1 || leaves[1].angle === second)) return
    rotate(0, first)
    if (leaves.length === 2) rotate(1, second)
    if(!swing)clearWidth = gateClearWidth(width, leafWidth, leaves)
  }
  function dispose() {
    if (disposed) return
    disposed = true
    for (const geometry of buffers) geometry.dispose()
  }
  function describe(matrix, include) {
    if (disposed) throw new Error('The gate rig has been disposed.')
    const turns = leaves.map(({group:{position:p,rotation}}) => rotation.y === 0 ? null
      : new Matrix4().makeTranslation(p)
        .multiply(new Matrix4().makeRotationY(rotation.y))
        .multiply(new Matrix4().makeTranslation(-p.x,-p.y,-p.z)))
    const plan = {...model.plan, gates:[{...gate, clearWidth,
      leaves: gate.leaves.map((leaf,i) => ({...leaf,angle:leaves[i].angle,tip:{...leaves[i].tip}}))
    }]}
    const plain = ({x,y,z}) => ({x,y,z})
    let bolt
    if (swing && turns[0]) {
      // The mesh has already taken up the latch clearance in the leaf frame.
      // Keep the keeper mount on the post while the bolt and board plane turn.
      const turn=turns[0], fit=model.plan.joinery, fill=fit.infill
      const slide=latch.position.clone().sub(closedLatch)
      bolt=turn.clone().multiply(new Matrix4().makeTranslation(slide))
      const at=(p,m=turn)=>plain(new Vector3().copy(p).applyMatrix4(m))
      plan.joinery={...fit,
        ...(fit.latch ? {latch:{...fit.latch,position:at(fit.latch.position,bolt)}} : {}),
        ...(fill ? {infill:{...fill,from:at(fill.from),to:at(fill.to),
          normal:plain(new Vector3().copy(fill.normal).transformDirection(turn))}} : {})}
    }
    const displacements = new Map()
    for (const [id, slot] of moving) {
      const turn = swing && id === 'gate-latch' && bolt ? bolt : turns[slot - 1]
      if (turn) displacements.set(id, turn)
    }
    return describePose(plan, matrix, include, displacements)
  }
  return {group, leaves, get clearWidth() { return clearWidth }, setAngles, describe, dispose}
}
