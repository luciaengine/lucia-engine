import { Matrix4, Vector3 } from 'three'
import { makeFrame, mod, orient, smooth, TAU } from './frame.js'
import { advance, crawlPeriod, glowStep, glowTrace, litterPath, peristalsis } from './litter-tracks.js'

const anchor = (model, name) => {
  const point = model.anchors?.[name]
  if (!Array.isArray(point) || point.length !== 3 || !point.every(Number.isFinite)) {
    throw new TypeError('Missing litter anchor: ' + name)
  }
  return point
}
const partMap = model => new Map(model.parts.map(part => [part.part, part]))

function makeEarthworm({ model, ground, phase }) {
  const part=partMap(model),length=model.span
  if(part.get('rings')?.copies!==19 || part.get('clitellum')?.copies!==3 ||
    !part.has('head')||!part.has('body')) throw new TypeError('Invalid earthworm model parts')
  const count=24,pitch=length/count, radius=.41
  const keys=new Float64Array(7),along=new Float64Array(count+1)
  const matrices=Array.from({length:count},()=>new Matrix4())
  const joints=Array.from({length:count+1},makeFrame)
  const widths=new Float64Array(count+1)
  const transforms={body:matrices[0],rings:[...matrices.slice(1,16),...matrices.slice(19,23)],
    clitellum:matrices.slice(16,19),head:matrices[23]}
  const pose={...makeFrame(),seconds:0,phase,flight:0,bank:0,pitch:0,transforms}
  const groundFrame=makeFrame(),direction=makeFrame(),scale=new Vector3()
  const hanging=new Vector3()
  const forward=new Vector3(),up=new Vector3(),position=new Vector3(),inverse=new Matrix4()
  // The head follows a continuous trail. A wave travels backwards down the
  // animal, narrowing each section as it extends. No velocity-derived yaw
  // at rest and no rigid tube connecting the two ends.
  return frame=>{
    const t=pose.seconds=frame.seconds
    if(!Number.isFinite(t)) throw new TypeError('Expected finite frame seconds')
    const clock=t/crawlPeriod+phase/TAU,travel=t*advance/crawlPeriod
    const turn=travel*length/radius+phase
    peristalsis(clock,keys,along)
    const lifted=frame.suspension??0
    const cs=Math.cos(turn),sn=Math.sin(turn)
    ground.sample(radius*sn,radius*(1-cs),t,groundFrame)
    forward.copy(groundFrame.forward).multiplyScalar(cs).addScaledVector(groundFrame.across,sn)
    orient(pose,groundFrame.up,forward)
    pose.position.copy(groundFrame.position).addScaledVector(pose.up,-model.foot)
    inverse.makeBasis(pose.forward,pose.up,pose.across).setPosition(pose.position).invert()
    for(let i=0;i<=count;i++){
      const u=i/count, arc=along[i], before=Math.max(0,i-1),after=Math.min(count,i+1)
      // A section trades length for cross-sectional area. Average the
      // stretch across each junction to keep both adjoining rings flush.
      const elongation=(along[after]-along[before])*count/(after-before)
      const wiggle=length*litterPath(travel+arc+.462)
      const a=turn+arc*length/radius,r=radius-wiggle
      const at=joints[i]
      ground.sample(r*Math.sin(a),radius-r*Math.cos(a),t,at)
      widths[i]=Math.sqrt(.923/elongation)*(0.683+0.317*smooth(0,0.24,u))*(1-0.193*smooth(0.82,1,u))
      at.position.addScaledVector(at.up,-model.foot*widths[i]*(i>=16&&i<=19?1.084:1))
      if(lifted>0) {
        // Two hanging halves meet at the bill. Parametrise the catenary
        // by arc length so bending the worm preserves the ring spacing.
        const s=(u-.5)*length*.946,k=lifted*10.8/length
        const across=Math.asinh(k*s)/k,drop=(1-Math.hypot(1,k*s))/k
        const sway=s*.124*Math.sin(12.76*t+phase+4.4*u)
        hanging.copy(pose.position).addScaledVector(pose.forward,across)
          .addScaledVector(pose.up,drop).addScaledVector(pose.across,sway)
        at.position.lerp(hanging,Math.min(1,lifted*2.7))
      }
    }
    for(let i=0;i<count;i++){
      const a=joints[i],b=joints[i+1]
      forward.subVectors(b.position,a.position)
      up.addVectors(a.up,b.up).normalize()
      // Keep local X precisely tangent to both endpoints, including slopes.
      up.projectOnPlane(forward).normalize()
      orient(direction,up,forward)
      position.lerpVectors(a.position,b.position,0.5)
      const width=(widths[i]+widths[i+1])*0.5
      scale.set(forward.length()/pitch,width,width)
      matrices[i].makeBasis(direction.forward,direction.up,direction.across)
        .scale(scale).setPosition(position).premultiply(inverse)
    }
    const stretch=(along[count]-along[count-4])*6
    pose.state=stretch>.951?'lengthen':stretch<.896?'pull':'rest'
    pose.action=pose.state==='lengthen'?'Lengthening':pose.state==='pull'?'Pulling':'Holding'
    return pose
  }
}

// A sampler without site data shows the animal's characteristic display.
export function canSignal({hour, sunrise=6, sunset=19, artificialLight, weather}) {
  return !artificialLight && weather!=='rain' && (hour==null || hour>=sunset || hour<sunrise)
}

function makeGlowworm({ model, ground, phase }) {
  const part=partMap(model)
  if(part.get('rings')?.copies!==9||part.get('legs')?.copies!==6||
    part.get('antennae')?.copies!==2||!part.has('head')||!part.has('lantern')){
    throw new TypeError('Invalid glow-worm model parts')
  }
  const rings=Array.from({length:9},()=>new Matrix4())
  const legs=Array.from({length:6},()=>new Matrix4())
  const antennae=Array.from({length:2},()=>new Matrix4())
  const body=new Matrix4(),head=new Matrix4(),lantern=new Matrix4()
  const pose={...makeFrame(),seconds:0,phase,flight:0,bank:0,pitch:0,glow:1,
    transforms:{body,head,lantern,legs,antennae,rings}}
  const base=makeFrame(),heading=new Vector3(),temp=new Matrix4(),scale=new Vector3()
  const headAt=part.get('head').pivot
  const legAt=legs.map((_,i)=>anchor(model,'leg'+i))
  const antennaAt=antennae.map((_,i)=>anchor(model,'antenna'+i))
  // Eight rotated passes fit a closed path without reversing the walk.
  const step=TAU/8,halfCot=.5/Math.tan(step*.5)
  const ox=.333*halfCot-.607*.5,oz=-.607*halfCot-.333*.5
  const headLocal=new Matrix4()
  return frame=>{
    const t=pose.seconds=frame.seconds
    if(!Number.isFinite(t)) throw new TypeError('Expected finite frame seconds')
    const clock=t+15.8*phase/TAU,lap=Math.floor(clock/15.8),local=clock-lap*15.8
    const u=Math.max(0,Math.min(1,(local-3.74)/8.32))
    const move=smooth(0,.086,u)*(1-smooth(.91,1,u))
    const turn=lap*step,cs=Math.cos(turn),sn=Math.sin(turn)
    const forward=ox+glowTrace(u,0),across=oz+glowTrace(u,1)
    const a=turn+glowTrace(u,2)+(step-.165)*smooth(.58,1,u)
    ground.sample(model.span*(cs*forward-sn*across),model.span*(cs*across+sn*forward),t,base)
    heading.copy(base.forward).multiplyScalar(Math.cos(a)).addScaledVector(base.across,Math.sin(a))
    orient(pose,base.up,heading)
    pose.position.copy(base.position).addScaledVector(base.up,-model.foot)
    const nod=Math.sin(t*1.36+phase)
    pose.state=move<0.15?'glow':'creep'
    pose.glow=canSignal(frame)?1:0
    pose.action=pose.state==='glow'?(pose.glow?'Holding a steady glow':'Resting'):'Creeping'
    const neck=move*(glowTrace(u,3)-.082)
    head.makeRotationY(neck).multiply(temp.makeRotationZ(.073*nod)).setPosition(headAt)
    headLocal.copy(head).multiply(temp.makeTranslation(-headAt.x,-headAt.y,-headAt.z))
    const near=glowTrace(u,4),mid=glowTrace(u,5),tail=glowTrace(u,6)
    const pitch=.00208*(1+move*.72*glowTrace(u,7)),arch=glowTrace(u,8)
    // The wingless female raises the end of the abdomen, exposing the
    // ventral light organs. Keep the final two tergites and light together.
    let x=0.0061,y=0,z=0
    for(let i=0;i<9;i++){
      const bend=(1.03+.162*nod)*(1-move)*smooth(3.21,8,i)+
        move*(arch*(.5-i/8)+.06*smooth(0,8,i))
      const trail=near+(mid-near)*smooth(0,4,i)+(tail-mid)*smooth(4,8,i)
      const yaw=move*trail+(1-move)*.098*Math.cos(.476*i-.89*t+phase)*smooth(0,6,i)
      const dx=-pitch*Math.cos(bend)*Math.cos(yaw),dy=pitch*Math.sin(bend),dz=pitch*Math.sin(yaw)*Math.cos(bend)
      const taper=1-0.297*smooth(4,8,i)
      if(i===8) lantern.makeRotationY(yaw).multiply(temp.makeRotationZ(-bend)).setPosition(x,y,z)
      rings[i].makeRotationY(yaw).multiply(temp.makeRotationZ(-bend))
        .scale(scale.set(pitch/.00208,0.966*taper,taper)).setPosition(x+dx/2,y+dy/2,z+dz/2)
      x+=dx
      y+=dy
      z+=dz
    }
    if(!pose.glow)lantern.scale(scale.setScalar(.024))
    for(let i=0;i<6;i++){
      const side=i%2?1:-1,pair=Math.floor(i/2)
      const cycle=mod((u*208-30)/42-(pair===1?.36:pair===2?.029:0)+(side<0?.5:0),1)
      const lift=move*smooth(.744,.87,cycle)*(1-smooth(.87,1,cycle))
      const angle=(side<0?Math.PI:0)+side*(.452*(1-pair)+.546*glowStep(cycle)*move)-.316
      legs[i].makeRotationY(angle).multiply(temp.makeRotationX(-0.174*lift)).setPosition(...legAt[i])
    }
    for(let i=0;i<2;i++){
      const side=i?1:-1
      antennae[i].makeRotationY(-side*(0.53+0.115*Math.sin(1.33*t+phase+side)))
        .multiply(temp.makeRotationZ(0.142*Math.sin(1.8*t+phase+i)))
        .setPosition(...antennaAt[i]).premultiply(headLocal)
    }
    return pose
  }
}

/** Makes the restrained crawling motions used by the soil-litter models. */
export function makeLitter({ model, ground, phase = 0 } = {}) {
  if (!model || !['earthworm', 'glow-worm'].includes(model.key) || !Array.isArray(model.parts) ||
    !Number.isFinite(model.foot) || !(model.span > 0) || !Number.isFinite(phase) ||
    typeof ground?.sample !== 'function') {
    throw new TypeError('Expected an earthworm or glow-worm model and a sampled ground surface')
  }
  return model.key === 'earthworm'
    ? makeEarthworm({ model, ground, phase })
    : makeGlowworm({ model, ground, phase })
}
