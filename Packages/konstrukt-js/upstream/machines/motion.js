import { Matrix4 } from 'three'
import { sawPose } from './frame-saw.js'
import { hammerPose } from './hammer.js'
import { xyz } from '../crossings/geometry.js'
import { matrixSections } from '../river/motion.js'
import { runningLine, wind } from './line.js'
import { rad, shift, vector } from './parts.js'

const driven = (id, partIds) => ({id,partIds,min:0,max:0,initial:0,driven:true})

export function machineChannels(machine) {
  const {brake:b, drum, head, heel, lower, line} = machine
  const stop = [
    {id:'brake', min:0, max:b.stop, initial:b.travel, unit:'m', partIds:b.partIds},
    driven('brake-screw',b.screwIds)
  ]
  if (machine.shaft) {
    const {wheel,shaft,hammer,saw}=machine
    return [{id:'wheel', min:-360, max:360, initial:wheel.angle, unit:'deg', partIds:wheel.partIds},
      ...stop,driven('shaft',shaft.partIds),driven('hammer',hammer.partIds),
      driven('sash',saw.sashIds),driven('pitman',saw.rodIds)]
  }
  return [
    {id:'lift', min:0, max:machine.maxLift, initial:machine.lift, unit:'m', partIds:machine.hookIds},
    ...stop,
    driven('windlass',drum.partIds), driven('head',head.partIds), driven('heel',heel.partIds),
    ...(lower ? [driven('lower',lower.partIds)] : []), driven('line',[line.id])
  ]
}

function control(byId, b, driver) {
  const pivot = matrixSections(byId), brake = byId.get('brake')
  const spin = pivot('brake-screw',b.pivot,b.axis), screw = byId.get('brake-screw').transform
  const offset = vector(b.axis)
  let travel = b.travel
  // A held brake must be released before a new drive position is requested.
  function validate(entries) {
    if (brake.value !== b.stop) return
    const release = entries.some(([id,value]) => id === 'brake' && value < b.stop)
    if (!release && entries.some(([id,value]) => id === driver && value !== byId.get(driver).value))
      throw new RangeError('Release the brake before moving the drive.')
  }
  function adjust() {
    if (travel === brake.value) return
    travel = brake.value
    const d = travel - b.travel
    offset.copy(b.axis).multiplyScalar(d)
    brake.transform.makeTranslation(offset)
    spin(d * Math.PI * 2 / b.pitch)
    screw.elements[12] += offset.x
    screw.elements[13] += offset.y
    screw.elements[14] += offset.z
    brake.node.matrixWorldNeedsUpdate = true
    byId.get('brake-screw').node.matrixWorldNeedsUpdate = true
  }
  const posedBrake = () => ({ ...b, travel, pivot:xyz(shift(b.pivot,b.axis,travel-b.travel)) })
  return {pivot,validate,adjust,posedBrake}
}

function linkShaft(plan, byId) {
  const h=plan.lineShaft, {wheel,shaft,hammer,saw}=h
  const {pivot,validate,adjust,posedBrake}=control(byId,h.brake,'wheel')
  const roll=pivot('wheel',wheel.pivot,wheel.axis)
  const spin=pivot('shaft',shaft.pivot,shaft.axis)
  const rock=pivot('hammer',hammer.pivot,hammer.axis)
  const frame=byId.get('sash').transform, rod=byId.get('pitman').transform, input=byId.get('wheel')
  const axis=vector(saw.axis), undo=new Matrix4().makeTranslation(vector(saw.crank).negate())
  let state=h, angle=wheel.angle
  function update() {
    adjust()
    if (angle===input.value) return
    angle=input.value
    const turn=-angle*h.gear.ratio
    const hit=hammerPose(hammer,turn*rad), cut=sawPose(saw,turn*rad)
    roll((angle-wheel.angle)*rad)
    spin((turn-shaft.angle)*rad)
    rock((hit.angle-hammer.angle)*rad)
    frame.makeTranslation(0,cut.pin.y-saw.pin.y,0)
    rod.makeRotationAxis(axis,(cut.angle-saw.angle)*rad).setPosition(vector(cut.crank)).multiply(undo)
    for (const c of byId.values()) c.node.matrixWorldNeedsUpdate = true
    state=angle===wheel.angle ? h : {...h,wheel:{...wheel,angle},shaft:{...shaft,angle:turn},
      hammer:{...hammer,...hit},saw:{...saw,...cut}}
  }
  const pose=()=>({...plan,lineShaft:{...state,brake:posedBrake()}})
  return {validate,update,pose}
}

export function linkMachine(plan, byId) {
  if (plan.lineShaft) return linkShaft(plan,byId)
  const h = plan[plan.kind], {drum,head,heel,lower} = h
  const {pivot,validate,adjust,posedBrake} = control(byId,h.brake,'lift')
  const lift = byId.get('lift'), line = byId.get('line')
  const roll = pivot('windlass',drum.pivot,drum.axis)
  const turn = [pivot('heel',heel.pivot,drum.axis),pivot('head',head.pivot,drum.axis)]
  const returnWheel = lower && pivot('lower',lower.pivot,drum.axis)
  let y = h.lift, state = h, bounds
  function update() {
    adjust()
    if (lift.value === y) return
    y = lift.value
    const motion = runningLine(h,y), dy = y - h.lift
    bounds = wind(h,motion,line.node.children[0],plan.detail === 'full')
    lift.transform.makeTranslation(0,dy,0)
    roll(motion.turn - drum.angle * rad)
    for (const spin of turn) spin(motion.spin - head.angle * rad)
    if (lower) returnWheel(dy / lower.radius,dy)
    for (const c of byId.values()) c.node.matrixWorldNeedsUpdate = true
    const block=xyz(motion.block)
    state = dy === 0 ? h : {...h,lift:y,rope:motion.rope,block,
      drum:{...drum,angle:motion.turn/rad},head:{...head,angle:motion.spin/rad},heel:{...heel,angle:motion.spin/rad},
      hook:{...h.hook,y:h.hook.y+dy},...(lower ? {lower:{...lower,pivot:block,angle:y/lower.radius/rad,
        bearings:lower.bearings.map(b=>({...b,position:{...b.position,y:b.position.y+dy}}))}} : {})}
  }
  function pose() {
    const parts = state === h ? plan.parts : plan.parts.map(p=>p.id === h.line.id ?
      {...p, bounds, from:state.rope.ends[0], to:state.rope.ends[1]} : p)
    return {...plan,parts,[plan.kind]:{...state,brake:posedBrake()}}
  }
  return {validate,update,pose}
}

export function placeMachine(h, at, direction) {
  const brake = b => ({...b,axis:direction(b.axis),pivot:at(b.pivot),face:at(b.face),
    partIds:[...b.partIds],screwIds:[...b.screwIds]})
  const spindle = s => ({...s,pivot:at(s.pivot),partIds:[...s.partIds],
    ...(s.axis ? {axis:direction(s.axis)} : {}),
    bearings:s.bearings.map(b=>({...b,position:at(b.position),...(b.center ? {center:at(b.center)} : {})}))})
  if (h.shaft) {
    const {saw,hammer,gear,wheel}=h
    return {...h,brake:brake(h.brake),wheel:spindle(wheel),shaft:spindle(h.shaft),
      waterY:at({...wheel.pivot,y:h.waterY}).y,
      gear:{...gear,center:at(gear.center),pinion:at(gear.pinion)},
      hammer:{...spindle(hammer),anvil:at(hammer.anvil),dogs:hammer.dogs.map(at),
        heel:at(hammer.heel),strike:at(hammer.strike)},
      saw:{...saw,axis:direction(saw.axis),pivot:at(saw.pivot),pin:at(saw.pin),crank:at(saw.crank),
        eyes:[...saw.eyes],sashIds:[...saw.sashIds],rodIds:[...saw.rodIds],
        guides:saw.guides.map(g=>({...g,from:at(g.from),to:at(g.to)}))}}
  }
  return {...h,block:at(h.block),hook:at(h.hook),hookIds:[...h.hookIds],
    lowY:at({...h.block,y:h.lowY}).y,brake:brake(h.brake),line:{...h.line},
    drum:spindle(h.drum),heel:spindle(h.heel),head:spindle(h.head),
    ...(h.lower ? {lower:spindle(h.lower),tie:at(h.tie)} : {}),
    ...(h.landing ? {landing:at(h.landing)} : {}),
    ...(h.wheel ? {wheel:{...h.wheel,pivot:at(h.wheel.pivot)}} : {}),
    rope:{...h.rope,path:h.rope.path.map(at),ends:h.rope.ends.map(at),tangent:at(h.rope.tangent)}}
}
