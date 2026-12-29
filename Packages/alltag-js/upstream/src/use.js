import { describeObject, toMatrix } from './plan.js'
import { number, identity, sub, hinge, compose, Y, O, checkFrame } from './math.js'

// The host controls time, the weather field, decals and actual liquid transfer.
// Compare absolute poses so that replaying a sample cannot accrue more tracks.
export function effectsBetween(plan,previous,current,{frame=identity,wetness=0,snow=0,dirt=0}={}) {
  number(wetness,'wetness',0,1)
  number(snow,'snow',0,1)
  number(dirt,'dirt',0,1)
  const before=describeObject(plan,previous,frame),after=describeObject(plan,current,frame)
  const patches=[],events=[]
  const contactById=new Map(before.contacts.filter(c=>c.active).map(c=>[c.id,c]))
  for (const c of after.contacts) {
    if (!c.active) continue
    const base={object:plan.id,part:c.id,at:c.position,normal:c.up,radius:c.radius}
    patches.push({...base,wetness,snow,dirt})
    const start=contactById.get(c.id)
    if (!start) events.push({type:'press',...base})
    else if (/^(tyre|wheel\.)/.test(c.id)&&Math.hypot(...sub(start.position,c.position))>1e-7) {
      events.push({type:'track',...base,from:start.position,distance:Math.hypot(...sub(start.position,c.position))})
    }
  }
  if (after.water) {
    const outlet=after.anchors.find(a=>a.role==='outlet')
    const rim=after.anchors.find(a=>a.role==='spill')
    const litres=Math.max(0,before.water.litres-after.water.litres)
    const overflow=outlet?Math.min(litres,Math.max(0,after.water.overflow-before.water.overflow)):litres
    for (const [source,amount] of [[rim,overflow],[outlet,litres-overflow]]) {
      if (source&&amount>1e-5) events.push({type:'drip',object:plan.id,part:source.id,
        at:source.position,direction:source.direction,litres:amount})
    }
  }
  return {patches,events}
}

// Equal construction keys and an available register are required before
// copies can be nested. A full return box cannot support another box.
export function stack(plans,frame=identity) {
  checkFrame(frame)
  const rows=[]
  let next=frame
  for (const [i,plan] of plans.entries()) {
    if (i&&(plans[0].kind!==plan.kind||plans[0].style.construction!==plan.style.construction))
      throw new RangeError('Incompatible stack')
    if (!plan.measures.stackPitch) throw new RangeError('Object is not stackable')
    rows.push({id:plan.id,matrix:toMatrix(next)})
    const anchor=describeObject(plan).anchors.find(a=>a.role==='stack')
    if (!anchor&&i+1<plans.length) throw new RangeError('Stack register is occupied')
    next=compose(next,hinge(Y,plan.measures.stackYaw??0,O,[0,plan.measures.stackPitch,0]))
  }
  return rows
}

export function fitBicycle(plan,{slot=0,radius=.34,tyre=.042,barWidth=.61,wheelbase=1.07,occupied=[]}={}) {
  if (plan.kind!=='bikeRack') throw new TypeError('Expected a bike rack')
  const m=plan.measures
  if (!Number.isInteger(slot)||slot<0||slot>=m.slots) throw new RangeError('Invalid slot: expected an integer in [0, '+(m.slots-1)+']')
  const x=m.slotCenters[slot]
  for (const [name,value] of [['radius',radius],['tyre',tyre],['barWidth',barWidth],['wheelbase',wheelbase]]) number(value,name,.001,3)
  if (occupied.includes(slot)) return {ok:false,reason:'occupied'}
  if (radius<m.wheelRadius-.055||radius>m.wheelRadius+.026||tyre>m.wheelWidth) return {ok:false,reason:'wheel'}
  if (barWidth>.7||wheelbase+2*radius>2) return {ok:false,reason:'clearance'}
  const front=describeObject(plan).anchors.find(a=>a.role==='wheel'&&Math.abs(a.position[0]-x)<.001)
  if (!front) throw new Error('Missing wheel socket')
  return {ok:true,slot,front:[x,radius,front.position[2]],rear:[x,radius,front.position[2]+wheelbase],
    entry:[x,radius,m.entryZ+radius],direction:[0,0,-1]}
}
