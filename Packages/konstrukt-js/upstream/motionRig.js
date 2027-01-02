import { Group, Matrix4, Vector3 } from 'three'
import { partition, sectionMesh } from './sections.js'
import { describePose } from './placement.js'
import { doorPose, ventPose } from './workshop/hinges.js'
import { linkMachine, machineChannels } from './machines/motion.js'
import { markRigDynamic } from './rigGroup.js'
import { craneChannels, linkCrane, linkShip, shipChannels } from './river/motion.js'

const point = p => [p?.x, p?.y, p?.z].every(Number.isFinite)
const radians = Math.PI / 180

function mechanisms(plan) {
  const parts = []
  function hinge(id, data, min, max) {
    if (!point(data.pivot) || !point(data.axis) || Math.abs(new Vector3().copy(data.axis).lengthSq() - 1) > 1e-6)
      throw new TypeError('Expected a measured hinge pivot and unit axis.')
    parts.push({id, min, max, initial:data.angle, unit:'deg', partIds:data.partIds,
      pivot:new Vector3().copy(data.pivot), axis:new Vector3().copy(data.axis).normalize()})
  }
  if (plan.kind === 'playFrame' && plan.playFrame?.mode === 'swing') {
    for (const seat of plan.playFrame.seats) hinge(seat.id, seat, -45, 45)
  } else if (plan.kind === 'vault' && plan.vault?.mode === 'sluice') {
    for (const g of plan.vault.gates) {
      parts.push({id:g.id, min:0, max:g.maxLift, initial:g.lift, unit:'m', partIds:g.partIds})
    }
  } else if (plan.kind === 'greenhouse' && plan.greenhouse) {
    const {door, vents} = plan.greenhouse
    if (door?.mode === 'leaf') hinge('door', door, 0, 95)
    vents.forEach((v,i) => hinge('vent-' + i, v, 0, 45))
  } else if (plan.kind === 'waterMill' && plan.waterMill) {
    // One turn either way. A host clock wraps its angle with % 360.
    hinge('wheel', plan.waterMill.wheel, -360, 360)
  }
  if (!parts.length) throw new TypeError('Use a swing, sluice, greenhouse or water mill with moving parts.')
  return parts
}

function check(control, value) {
  if (!Number.isFinite(value)) throw new TypeError('Expected a finite value for ' + control.id + '.')
  if (value < control.min || value > control.max)
    throw new RangeError(control.id + ' must stay between ' + control.min + ' and ' + control.max + ' ' + control.unit + '.')
}

function posedPlan(plan, byId) {
  if (plan.playFrame) {
    const seats = plan.playFrame.seats.map(s => ({...s, angle:byId.get(s.id).value}))
    return {...plan, playFrame:{...plan.playFrame, angle:seats[0].angle, seats}}
  }
  if (plan.vault) {
    const v = plan.vault, soffit = v.soffit.slice()
    const gates = v.gates.map(g => {
      const lift = byId.get(g.id).value, bottomY = v.floorY + lift
      const blockingPlane = g.blockingPlane.map(p => ({...p, y:bottomY}))
      soffit[g.soffitIndex] = blockingPlane
      return {...g, lift, bottomY, topY:bottomY + g.height, blockingPlane}
    })
    return {...plan, vault:{...v, gateLift:gates[0].lift, gates, soffit}}
  }
  if (plan.waterMill) {
    const {wheel} = plan.waterMill
    return {...plan, waterMill:{...plan.waterMill, wheel:{...wheel, angle:byId.get('wheel').value}}}
  }
  const g = plan.greenhouse
  const pose = (id, leaf, fn) => {
    const c = byId.get(id)
    return !c || c.initial === c.value ? leaf : fn(leaf, c.value, c.transform)
  }
  return {...plan, greenhouse:{...g, doorAngle:byId.get('door')?.value??g.doorAngle,
    ventAngle:byId.get('vent-0')?.value??g.ventAngle, door:pose('door', g.door, doorPose),
    vents:g.vents.map((v,i) => pose('vent-' + i, v, ventPose))}}
}

/** A posed view of a compiled model. The host owns the clock, any parent
 * transform and the source materials. No timers, physics or implicit rebuild. */
export function createMotionRig(model) {
  if (!model?.group?.isGroup || !Array.isArray(model.plan?.parts)) throw new TypeError('Supply a built structure.')
  const ship = model.plan.kind === 'shipMill'
  const crane = model.plan.ruinBridge?.hoist
  if (model.plan.ruinBridge && !crane) throw new TypeError('The plain bridge has no crane.')
  const machine = model.plan.treadwheelCrane ?? model.plan.lineShaft ?? model.plan.houseHoist
  const controls = machine ? machineChannels(machine) : ship ? shipChannels(model.plan) : crane ? craneChannels(model.plan) : mechanisms(model.plan)
  const owners = new Map(), byId = new Map()
  for (const [i,c] of controls.entries()) {
    if (!c.id || byId.has(c.id) || !Number.isFinite(c.max) || c.max < c.min ||
        !Array.isArray(c.partIds) || !c.partIds.length) throw new TypeError('Invalid motion channel.')
    check(c, c.initial)
    byId.set(c.id, c)
    for (const id of c.partIds) {
      if (owners.has(id)) throw new TypeError('A moving part can belong to only one channel.')
      owners.set(id, i + 1)
    }
  }
  const batches = partition(model, owners, controls.length)
  const group = model.group.clone(false), buffers = [], displacements = new Map()
  const channels = Object.freeze(controls.map(c => {
    const {id, unit, min, max, initial, partIds, pivot} = c
    c.value = initial
    c.node = new Group()
    c.node.name = id
    c.transform = new Matrix4()
    if (pivot) {
      c.node.position.copy(pivot)
      c.inversePivot = new Matrix4().makeTranslation(-pivot.x, -pivot.y, -pivot.z)
    }
    group.add(c.node)
    for (const part of partIds) displacements.set(part, c.transform)
    return Object.freeze({id, unit, min, max, initial, partIds:Object.freeze([...partIds]),
      get value() { return c.value }})
  }).filter((_, i) => !controls[i].driven))
  const linked = machine ? linkMachine(model.plan, byId) : ship ? linkShip(model.plan, byId) : crane ? linkCrane(model.plan, byId) : null
  for (const {mesh, sections} of batches.values()) {
    for (const [slot, parts] of sections.entries()) {
      if (!parts.length) continue
      const c = controls[slot - 1], child = sectionMesh(mesh, parts, c?.pivot)
      // Keep opaque pieces sharing one material in a stable draw order.
      // Otherwise the seats can swap depth order and retain the other
      // pose's matrix on WebGPU (r185). Leave glass sorted by distance.
      if (c && !child.material.transparent) child.renderOrder += slot
      buffers.push(child.geometry)
      const owner = c?.node ?? group
      owner.add(child)
    }
  }
  markRigDynamic(group)
  let disposed = false
  function active() {
    if (disposed) throw new Error('The motion rig has been disposed.')
  }
  // Solve the absolute pose from the original build, including non-zero
  // starting angles. Going backwards and resetting have identical precision.
  function move(c, value) {
    if (value === c.value) return
    const delta = value - c.initial
    c.value = value
    if (linked) return
    if (c.axis) {
      c.node.quaternion.setFromAxisAngle(c.axis, delta * radians)
      c.transform.makeRotationFromQuaternion(c.node.quaternion).setPosition(c.pivot).multiply(c.inversePivot)
    } else {
      c.node.position.y = delta
      c.transform.makeTranslation(0, delta, 0)
    }
  }
  function set(values) {
    active()
    if (!values || typeof values !== 'object' || Array.isArray(values)) throw new TypeError('Supply named motion values.')
    const entries = Object.entries(values)
    for (const [id, value] of entries) {
      const c = byId.get(id)
      if (!c || c.driven) throw new RangeError('Unknown motion channel ' + id + '.')
      check(c, value)
    }
    linked?.validate?.(entries)
    for (const [id, value] of entries) move(byId.get(id), value)
    linked?.update()
  }
  function reset() {
    active()
    for (const c of controls) move(c, c.initial)
    linked?.update()
  }
  function describe(matrix, include) {
    active()
    return describePose(linked ? linked.pose() : posedPlan(model.plan, byId), matrix, include, displacements)
  }
  function dispose() {
    if (disposed) return
    disposed = true
    for (const geometry of buffers) geometry.dispose()
  }
  const rig = {group, channels, set, reset, describe, dispose}
  if (ship) rig.advance = (seconds, flowSpeed, waterLevel) => set(linked.advance(seconds, flowSpeed, waterLevel))
  return rig
}
