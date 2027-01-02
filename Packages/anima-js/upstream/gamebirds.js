import { Matrix4, Vector2, Vector3 } from 'three'
import { animalSpecies } from './animals.js'
import { makeFrame, orient, offset, smooth, clamp, mod, TAU, followPath } from './frame.js'
import { makeBirdSupport } from './bird-support.js'
import { birdLegs } from './bird-legs.js'
import { pigeonGaze,pigeonDip } from './bird-behavior-tracks.js'
import { birdFlightTrack, galliformStroke, launchSurplus, pigeonClimb, pigeonStroke } from './bird-flight-tracks.js'
import { chickenStep, pigeonHold, grainDip, goslingScan, ducklingDip, runnerLean, yardBirdGait, sampleHenDustTrack, sampleCourtship, peacockTrainRattleHz, peacockTrainShiverHz, peacockWingShakeHz } from './yard-bird-tracks.js'

export const gamebirdKeys=Object.freeze(new Set([
  'pheasant','pheasant-hen','grey-partridge','common-quail','capercaillie',
  'black-grouse','hazel-grouse','rock-ptarmigan',
  'rooster','hen','chick','turkey','guinea-fowl',
  'turkey-hen','turkey-poult','guinea-keet','domestic-quail','domestic-pigeon','indian-peacock','peahen',
]))

export const yardSwimmers=new Set(['domestic-duck','domestic-goose','runner-duck','muscovy-duck','domestic-drake','duckling','gosling'])
export const youngBirdKeys=new Set(['chick','duckling','gosling','turkey-poult','guinea-keet'])
export const dustBathBirds=new Set(['hen','rooster','turkey','turkey-hen','guinea-fowl','domestic-quail','common-quail','peahen'])

const style={
  'domestic-duck':{stride:.812,step:.281,lift:.029,bob:.009,glide:.21,flap:.731,windup:.154},
  'domestic-goose':{stride:.612,step:.332,lift:.057,bob:.012,glide:.28,flap:.798,windup:.211},
  'runner-duck':{stride:1.04,step:.295,lift:.032,bob:.007,glide:.13,flap:.73,windup:.16},
  'muscovy-duck':{stride:.64,step:.266,lift:.037,bob:.009,glide:.35,flap:.79,windup:.24},
  'domestic-drake':{stride:.88,step:.29,lift:.031,bob:.008,glide:.24,flap:.76,windup:.15},
  duckling:{stride:1.74,step:.34,lift:.013,bob:.003,glide:0,flap:.41,windup:.12},
  gosling:{stride:1.39,step:.31,lift:.021,bob:.005,glide:0,flap:.45,windup:.15},
  'turkey-hen':{stride:.66,step:.28,lift:.044,bob:.009,glide:.24,flap:.76,windup:.19},
  'turkey-poult':{stride:1.37,step:.32,lift:.022,bob:.005,glide:0,flap:.50,windup:.13},
  'guinea-keet':{stride:1.72,step:.34,lift:.015,bob:.003,glide:0,flap:.47,windup:.11},
  'domestic-quail':{stride:1.18,step:.35,lift:.019,bob:.004,glide:.08,flap:.90,windup:.09},
  'domestic-pigeon':{stride:.95,step:.32,lift:.022,bob:.006,glide:.23,flap:.80,windup:.10},
  'indian-peacock':{stride:.40,step:.25,lift:.047,bob:.008,glide:.30,flap:.73,windup:.25},
  peahen:{stride:.58,step:.28,lift:.045,bob:.008,glide:.24,flap:.77,windup:.19},
  rooster:{stride:.79,step:.314,lift:.041,bob:.009,glide:.16,flap:.86,windup:.18},
  hen:{stride:.88,step:.309,lift:.036,bob:.008,glide:.14,flap:.74,windup:.16},
  chick:{stride:1.55,step:.31,lift:.012,bob:.003,glide:.09,flap:.95,windup:.12},
  turkey:{stride:.49,step:.25,lift:.053,bob:.011,glide:.31,flap:.72,windup:.23},
  'guinea-fowl':{stride:.97,step:.314,lift:.039,bob:.009,glide:.16,flap:.83,windup:.12},
  pheasant:{stride:0.66,step:0.27,lift:0.044,bob:0.007,glide:0.23,flap:0.8,windup:0.14},
  'pheasant-hen':{stride:0.72,step:0.29,lift:0.042,bob:0.007,glide:0.17,flap:0.76,windup:0.12},
  'grey-partridge':{stride:0.86,step:0.34,lift:0.052,bob:0.009,glide:0.25,flap:0.79,windup:0.1},
  'common-quail':{stride:1.04,step:0.37,lift:0.044,bob:0.008,glide:0.07,flap:0.84,windup:0.08},
  capercaillie:{stride:0.58,step:0.22,lift:0.037,bob:0.006,glide:0.34,flap:0.63,windup:0.15},
  'black-grouse':{stride:0.67,step:0.25,lift:0.042,bob:0.007,glide:0.29,flap:0.71,windup:0.12},
  'hazel-grouse':{stride:0.78,step:0.3,lift:0.047,bob:0.007,glide:0.22,flap:0.76,windup:0.1},
  'rock-ptarmigan':{stride:0.72,step:0.28,lift:0.044,bob:0.007,glide:0.28,flap:0.73,windup:0.13},
}

const clamp01=x=>clamp(x,0,1)
const wrapAngle=x=>Math.atan2(Math.sin(x),Math.cos(x))
const point=(value,label)=>{
  if(!Array.isArray(value)||value.length!==3||!value.every(Number.isFinite))
    throw new TypeError('Expected finite '+label+' anchor')
  return new Vector3().fromArray(value)
}

/** Closed, metre-space low flight path for the 16 s flush study. */
export function makeGamebirdFlightPath({span,center=[0,0],radius,phase=0}={}) {
  if(!(span>0&&Number.isFinite(span))||!Array.isArray(center)||center.length!==2||
    !center.every(Number.isFinite)||!Number.isFinite(phase)) throw new TypeError('Invalid gamebird flight path')
  const limit=Math.min(3.12,0.63+span*2.15)
  const r=radius??Math.min(1.38,limit*0.72)
  if(!(r>0&&r<=limit)) throw new RangeError('Gamebird flight radius exceeds its patch limit')
  const [cx,cz]=center
  return (seconds,out)=>{
    if(!Number.isFinite(seconds)||!out?.isVector2) throw new TypeError('Expected seconds and Vector2 output')
    const a=TAU*seconds/14.15+phase
    return out.set(cx+0.44*r*(Math.sin(a)-Math.sin(phase)),cz+0.18*r*(Math.cos(phase)-Math.cos(a)))
  }
}

/** Align one launch downstroke to ground clearance without a phase jump. */
export function gamebirdLaunchStroke(seconds,beat,phase=0,flushStart=0,blend=0.19,launchHz=beat) {
  if(!Number.isFinite(seconds+beat+phase+flushStart+blend+launchHz)||beat<=0||blend<=0)
    throw new TypeError('Invalid gamebird launch stroke parameters')
  const delta=Math.max(0,launchHz-beat),age=seconds-flushStart
  const regular=seconds*beat*TAU+phase+launchSurplus(age,delta)
  const offset=wrapAngle(Math.PI/2-(flushStart+.105)*beat*TAU-phase-launchSurplus(.105,delta))
  return regular+offset*smooth(0,blend,age)*(1-smooth(.57,1.22,age))
}

export function makeGamebird({model,ground,path,phase=0,activity,wingControl={}}={}) {
  const entry=animalSpecies[model?.key]
  if(!entry||!gamebirdKeys.has(model.key)&&!yardSwimmers.has(model.key)) throw new TypeError('Expected a gamebird model')
  if(!Number.isFinite(phase)) throw new TypeError('Expected finite phase')
  if(path!=null&&typeof path!=='function') throw new TypeError('Expected path(seconds, outVector2)')
  if(typeof ground?.sample!=='function') throw new TypeError('Expected ground for gamebird animation')
  if(!wingControl||typeof wingControl!=='object') throw new TypeError('Expected wingControl object')

  const explicit=activity??entry.activity??entry.habitat
  const mode=explicit==='ground'?'walk':explicit,web=yardSwimmers.has(model.key)
  const young=youngBirdKeys.has(model.key)
  if(!['walk','forage','alert','flush','flight','dust-bathe','display'].includes(mode)) throw new RangeError('Unsupported gamebird activity')
  if(young&&['flight','flush'].includes(mode))throw new RangeError('Downy young birds cannot fly')
  if(mode==='dust-bathe'&&!dustBathBirds.has(model.key))throw new RangeError('This bird does not dust-bathe')
  if(mode==='display'&&!['indian-peacock','turkey','capercaillie','black-grouse'].includes(model.key))throw new RangeError('This bird has no display activity')
  const cfg=style[model.key],gaitTrack=yardBirdGait(model.key),{length:L,span:S}=entry
  const measured=birdFlightTrack(model.key),beat=measured?.wingbeatHz??entry.beat
  const pigeon=entry.profile==='pigeon',joints=new Float64Array(8)
  const glance={}
  const ankle=model.anchors.ball?new Vector3(...model.anchors.ball):null
  const base=makeFrame(),pose={...makeFrame(),phase,flight:0,bank:0,pitch:0,seconds:0,
    transforms:{},uv:new Vector2(),state:mode,action:'Standing'}
  const transforms=pose.transforms
  for(const part of model.parts) transforms[part.part]=new Matrix4().setPosition(part.pivot)
  const part=name=>model.parts.find(p=>p.part===name)
  const headPart=part('head'),neckPart=part('neck'),tailPart=part('tail'),hipPart=part('feet')
  if(!headPart||!tailPart||!hipPart) throw new TypeError('Gamebird model is missing an articulated part')
  const head=point(model.anchors.head,'head')
  const hip=point(model.anchors.feet,'feet'),[az,ay]=model.anchors.width
  const wings=[]
  for(const [side,id] of [[-1,'L'],[1,'R']]) {
    const arm=part('arm'+id),hand=part('hand'+id)
    if(!arm||!hand) throw new TypeError('Gamebird model is missing a wing joint')
    wings.push({side,shoulder:arm.pivot,delta:hand.pivot.clone().sub(arm.pivot),
      arm:transforms[arm.part],hand:transforms[hand.part]})
  }
  const feet=[new Matrix4(),new Matrix4()]
  const footVertices=hipPart.geo?.attributes.position
  const fanPart=part('fan'),sicklePart=part('sickle')
  const tom=model.key==='turkey',lyre=model.key==='black-grouse',peacock=model.key==='indian-peacock'
  const quills=p=>p?(transforms[p.part]=Array.from({length:p.copies??1},()=>new Matrix4())):null
  const fan=quills(fanPart),sickle=quills(sicklePart)
  // A strutting turkey or grouse lowers the folded wing. Only the
  // peacock shakes the spread primaries about a second wrist hinge.
  const drop=tom?.733:lyre?.318:model.key==='capercaillie'?.477:0
  const plumes=model.parts.filter(p=>/^train\d+$/.test(p.part)),train=[]
  for(let j=0;j<plumes.length;j++){
    const {part,pivot,copies}=plumes[j]
    transforms[part]=Array.from({length:copies},(_,k)=>{
      const shaft=new Matrix4()
      train[j+k*plumes.length]={pivot,shaft}
      return shaft
    })
  }
  transforms.feet=feet
  const solveLegs=birdLegs(model,transforms)
  transforms.armL=transforms.handL=transforms.armR=transforms.handR=null
  const support=makeBirdSupport(model,ground)
  const uv=new Vector2(),before=new Vector2(),after=new Vector2()
  const heading=new Vector3(),tmp=new Vector3(),wind=new Vector3()
  const rotate=new Matrix4(),scale=new Vector3(1,1,1)
  const anchor=new Vector2(),launchAt=Number.isFinite(wingControl.flushStart)?wingControl.flushStart:0
  const circuit=makeGamebirdFlightPath({span:S,phase:phase*0.17})
  const flightPath=path??circuit
  // A triggered flush is a closed loop from wherever the bird stands. With a
  // host path the loop rides on the path, so the host keeps moving the bird.
  const takeoff=new Vector2(),circuitHeading=Math.atan2(.18*Math.sin(.17*phase),.44*Math.cos(.17*phase))
  let takeoffHeading=0
  const radius=Math.min(3.12,0.63+S*2.15)
  // The specimen loop keeps a presentation-scaled duration; only the launch
  // event order follows high-speed quail observations, not their milliseconds.
  const clip={windup:0.78+cfg.windup,clearance:2.06,descent:13.92,touchdown:14.94,end:16}
  let automaticFlush=null,lastApproach=0,lastTime=-Infinity,lastFlushSignal=0,strokeStart=null
  const mantlePart=part('mantle')
  const cover=mantlePart?new Matrix4():null
  flightPath(0,anchor)
  if(!Number.isFinite(anchor.x+anchor.y)) throw new RangeError('Gamebird path must return finite metre coordinates')

  const neck=neckPart?.pivot??head
  const bill=point(model.anchors.beak,'beak')
  const shank=hip.y-model.foot
  const chicken=!web&&model.key!=='domestic-pigeon'
  const runner=model.key==='runner-duck'
  const transfer=model.key==='hen'||model.key==='rooster'?1:model.key==='chick'?.862:.608
  const dx=head.x-neck.x,dy=head.y-neck.y,inv=1/Math.max(1e-8,dx*dx+dy*dy)
  const steps=Math.round(16*(gaitTrack?.cycleHz??(.61+1.128*cfg.stride)))
  const gaitCycle=gaitTrack?.cycleHz!=null?steps/16:cfg.stride
  const stride=shank*(.98+cfg.step*1.52)
  const toe=new Vector3(),landingPoint=new Vector3(),stepFrame=makeFrame()
  const transform=new Matrix4(),end=new Vector3(),relative=new Vector3()
  const contact=[true,true],footLift=[0,0]
  const displaySample={},dustSample={}
  let cadence=0,travel=0,arc=0,bob=0,control

  function readPath(seconds,out) {
    if(path) followPath(path,seconds,out)
    else flightPath(seconds,out)
    if(!Number.isFinite(out.x+out.y)) throw new TypeError('Expected finite path coordinates')
    return out
  }

  function walkRoute(q,out) {
    const a=phase+TAU*q/arc
    const radius=stride*arc/TAU
    out.set(radius*Math.sin(a),-radius*Math.cos(a))
    return a
  }

  function startFlush(seconds,kind) {
    automaticFlush=seconds
    if(path) return
    const forage=kind==='forage'
    if(kind==='walk'||forage) {
      arc=forage?10:steps
      takeoffHeading=walkRoute(forage?2*Math.floor(seconds/3.2)+2*smooth(1.47,3.077,mod(seconds,3.2)):seconds*steps/16,takeoff)
    } else {
      takeoff.copy(anchor)
      takeoffHeading=control.heading??phase
    }
  }

  function pathHeading(seconds) {
    readPath(seconds,uv)
    readPath(seconds-.006,before)
    readPath(seconds+.006,after)
    return after.distanceToSquared(before)>1e-14?Math.atan2(after.y-before.y,after.x-before.x):control.heading??phase
  }

  function setSurface(seconds,kind,stage) {
    let a=control.heading??phase
    const forage=kind==='forage',walk=kind==='walk'
    const cycle=mod(seconds,3.2)
    const triggered=kind==='flush'&&automaticFlush!=null
    arc=forage?10:steps
    travel=walk?seconds*steps/16:forage?2*Math.floor(seconds/3.2)+2*smooth(1.47,3.077,cycle):0
    if(path&&control.stridePhase!=null)travel=control.stridePhase
    cadence=travel+.326
    if(path){
      const t=kind==='flush'&&!triggered?0:seconds
      readPath(t,uv)
      readPath(t-.006,before)
      readPath(t+.006,after)
      if(after.distanceToSquared(before)>1e-14)a=Math.atan2(after.y-before.y,after.x-before.x)
    }else if(walk||forage)a=walkRoute(travel,uv)
    else if(triggered) {
      uv.copy(takeoff)
      a=takeoffHeading
    } else {
      uv.copy(anchor)
      if(kind==='flush')a=Math.atan2(.18*Math.sin(.17*phase),.44*Math.cos(.17*phase))
    }
    ground.sample(uv.x,uv.y,seconds,base)
    heading.copy(base.forward).multiplyScalar(Math.cos(a)).addScaledVector(base.across,Math.sin(a))
    orient(pose,base.up,heading)
    const stepping=(walk||forage)&&control.strideWeight!==0
    const bobGuide=stepping&&chicken?chickenStep(cadence,1)*.0081*transfer+.01:
      Math.sin(TAU*travel)**2*(gaitTrack?.bodyBob??.038)
    bob=((stepping?bobGuide:0)-stage*.195)*shank
    offset(pose.position,base,0,-model.foot+bob,0)
    pose.uv.copy(uv)
    pose.pitch=pose.bank=pose.flight=0
    pose.state=kind
    pose.seconds=seconds
  }

  function footprint(q,side,seconds,out) {
    let a
    if(path) {
      const t=seconds+(q-travel)*(control.strideSeconds??16/steps)
      readPath(t-.01,before)
      readPath(t+.01,after)
      a=after.distanceToSquared(before)>1e-12?Math.atan2(after.y-before.y,after.x-before.x):(control.heading??phase)
      readPath(t,after)
    }else a=walkRoute(q,after)
    const x=after.x+hip.x*Math.cos(a)-side*az*.334*Math.sin(a)
    const z=after.y+hip.x*Math.sin(a)+side*az*.334*Math.cos(a)
    ground.sample(x,z,seconds,stepFrame)
    return out.copy(stepFrame.position)
  }

  // The foot remains over a world-space print throughout support. A shear
  // about the hip swings the shank without tipping the toe into the soil.
  function plantFeet(seconds,walking) {
    for(let i=0;i<2;i++){
      const side=i*2-1,gait=mod(cadence+.5*i,1),duty=gaitTrack?.stance??.586
      const step=travel-gait+.5*duty
      let x=0,z=0,lift=0
      contact[i]=true
      if(walking) {
        footprint(step,side,seconds,toe)
        if(gait>duty) {
          const u=(gait-duty)/(1-duty)
          footprint(step+1,side,seconds,landingPoint)
          toe.lerp(landingPoint,smooth(0,1,u))
          lift=Math.min(shank*.381,cfg.lift)*Math.sin(Math.PI*u)**1.619
          contact[i]=false
        }
        relative.subVectors(toe,pose.position)
        x=relative.dot(pose.forward)-hip.x
        z=relative.dot(pose.across)-side*az*.334
      }
      const m=feet[i].identity().setPosition(hip.x,hip.y,side*az*.334).elements
      footLift[i]=lift
      if(solveLegs)m[12]+=x;else m[4]=-x/shank
      if(!solveLegs)m[5]=1-lift/shank
      if(solveLegs)m[14]+=z;else m[6]=-z/shank
    }
    support(pose,seconds,base,bob)
  }
  pose.support=contact
  pose.footLift=footLift

  function strokeAt(seconds,eventStart=null) {
    const manual=Number(wingControl.flush??0)
    if(!Number.isFinite(manual)) throw new TypeError('wingControl.flush must be finite')
    const signal=clamp01(manual)
    if(signal>0.52&&lastFlushSignal<=0.52) strokeStart=seconds
    lastFlushSignal=signal
    const origin=Number.isFinite(wingControl.flushStart)?wingControl.flushStart:eventStart??strokeStart
    return origin==null?seconds*beat*TAU+phase:gamebirdLaunchStroke(seconds,beat,phase,origin,.19,measured?.launchHz)
  }

  function setFeet(seconds,flight,walk,launch,landing) {
    for(let j=0;j<2;j++) {
      const side=j?1:-1
      const theta=seconds*TAU*gaitCycle+phase+j*Math.PI
      const strideAngle=cfg.step*Math.cos(theta)*walk
      const lift=cfg.lift*Math.max(0,Math.sin(theta))*walk
      const launchPush=-0.51*launch*(1-0.3*landing)
      const folded=flight*(1-landing)
      const tuck=-1.24*flight+.18*landing-(ankle?1.57*folded:0)
      const angle=flight?tuck+launchPush:strideAngle+launchPush
      const stretch=flight?1:Math.max(0.66,1-lift/Math.max(0.04,-model.foot))
      feet[j].makeRotationZ(angle).scale(scale.set(1,stretch,1))
        .setPosition(hip.x-0.012*launch,hip.y+0.008*launch,side*az*(0.34+0.035*launch))
      if(ankle&&folded>0){
        // Flex the digits about the ball, rather than letting them dangle
        // below the belly when the leg sweeps back against the plumage.
        const m=feet[j]
        tmp.copy(ankle).applyMatrix4(m)
        m.elements[12]+=folded*(hip.x-.827*ankle.length()-tmp.x)
        m.elements[13]+=folded*(hip.y+.194*ay-tmp.y)
      }
    }
  }

  function animateWings(seconds,flight,launch,landing,stroke,height) {
    const open=clamp01(Math.sqrt(flight)*(1+.91*launch+.38*landing))
    const unfold=smooth(.08,.58,open)
    if(cover&&unfold<.9999){
      transforms.mantle=cover.copy(transforms.body)
        .setPosition(tmp.copy(mantlePart.pivot).applyMatrix4(transforms.body))
        .scale(scale.set(1,1,Math.max(.001,1-unfold)))
    } else transforms.mantle=null
    if(open<0.025) {
      transforms.armL=transforms.handL=transforms.armR=transforms.handR=null
      return
    }
    const power=Number(wingControl.power??1),extraLift=Number(wingControl.lift??0)
    const requestedGlide=wingControl.glide==null?null:Number(wingControl.glide)
    if(!Number.isFinite(power+extraLift+(requestedGlide??0))) throw new TypeError('Gamebird wing controls must be finite')
    const pause=requestedGlide??(.24*cfg.glide+(.77-.46*cfg.glide)*smooth(.842,1,
      .5+.5*Math.sin(seconds*1.84+phase*1.71))*(1-launch)*(1-landing))
    if(pigeon)pigeonStroke(joints,stroke,launch,landing)
    else galliformStroke(joints,stroke)
    // The shoulder starts the recovery before the primaries can
    // reverse. Leave room below the hand during the first and last beat.
    const low=1-smooth(.071,.435,height/S)
    const effort=pigeon?1:cfg.flap*(1.189+.154*launch+.109*landing)
    const active=(1-pause)*clamp(power*effort,0,1.17)*(1-low*.72)
    const raised=low*.39+.217*launch+.154*pause+clamp(extraLift,-.5,1.2)*(pigeon?.74:.18)
    for(const {side,arm,hand,shoulder,delta} of wings) {
      const suffix=side<0?'L':'R'
      transforms['arm'+suffix]=arm
      transforms['hand'+suffix]=hand
      const fold=1-open
      // Pitch the leading edge and gather the wrist on the return.
      // Pitch has the same sign on both sides, sweep and roll mirror.
      const angle=active*joints[0]+raised+(pigeon?.073:.092)*landing
      const sweep=active*joints[1]-.384*fold
      arm.makeRotationX(-side*angle).multiply(rotate.makeRotationY(side*sweep))
        .multiply(rotate.makeRotationZ(active*joints[2])).setPosition(shoulder)
      // Reveal both panels from underneath the folded mantle. Collapsing
      // the span alone rotates the long hand chord through the opposite
      // flank on strongly swept frames.
      if(open<1)arm.scale(scale.setScalar(Math.max(.048,open)))
      // The torso and shoulder roots rotate about the hips during the launch.
      // Apply that same transform before solving the wrist so the wing roots
      // stay on the shoulder instead of sliding off the chest.
      arm.premultiply(transforms.body)
      tmp.copy(delta).applyMatrix4(arm)
      const flex=active*joints[3]+.258*fold
      const handSweep=active*joints[4]-.147*fold
      hand.copy(arm).multiply(rotate.makeRotationX(-side*flex))
        .multiply(rotate.makeRotationY(side*handSweep))
        .multiply(rotate.makeRotationZ(active*joints[5]))
        .setPosition(tmp)
    }
  }

  // Rotate the torso about the hips and the neck about its root. Solve
  // the last few degrees from this bird's bill length, including chicks.
  function reach(amt,out) {
    const bend=-.476*amt,turn=-1.98*amt
    transform.makeRotationZ(bend)
    out.subVectors(neck,hip).applyMatrix4(transform).add(hip)
    tmp.subVectors(head,neck).applyMatrix4(rotate.makeRotationZ(turn))
    out.add(tmp)
    tmp.subVectors(bill,head).applyMatrix4(rotate.makeRotationZ(-1.183*amt))
    return out.add(tmp)
  }
  function headAndTail(seconds,kind,peck,launch,flight,landing,inspect,attention=0) {
    const q=kind==='display'?mod(control.actionTime??(seconds+phase*.17),12):0
    const court=kind==='display'?sampleCourtship(model.key,q,displaySample):null
    const scan=kind==='forage'?.233:kind==='flight'?.417-.367*flight:kind==='alert'?.417:.164
    const watch=pigeon&&attention>0&&pigeonGaze(glance,seconds+phase,
      wingControl.walkAmount??(kind==='walk'||kind==='forage'))
    const mix=watch?(1-peck)*attention:0
    const drift=scan*Math.sin(seconds*(kind==='alert'?1.72:.831)+phase+.24*Math.sin(seconds*1.21))
    const look=drift*(1-peck-mix)+(watch?watch.yaw*mix:0)+(court?.turn??0)
    const extraNod=Number(wingControl.nod??0)
    if(!Number.isFinite(extraNod)) throw new TypeError('Expected finite wing controls')
    const running=kind==='walk'||kind==='forage'
    const probe=running&&!chicken?(model.key==='domestic-pigeon'?.045:(gaitTrack?.headCounter??.08))*Math.sin(2*TAU*travel+.371)*(1-peck):0
    let amount=0
    if(peck>.0001){
      let lo=0,hi=1.242
      for(let j=0;j<10;j++){
        const a=(lo+hi)*.5
        if(reach(a,end).y>model.foot+.002-bob)lo=a
        else hi=a
      }
      amount=peck*(lo+hi)*.5
    }
    const breathing=Math.sin(seconds*2.445+phase)
    const nod=(court?.nod??0)+(watch?watch.pitch*mix:0)+
      (kind==='alert'?.025:.043)*Math.sin(seconds*1.87+phase)*(1-peck-mix)-1.183*amount+
      .103*launch+.096*landing+clamp(extraNod,-1,1)*.22
    const bend=-.476*amount+(running?.024*Math.sin(2*TAU*travel):0)-(pigeon?.047:.151)*launch+.063*landing+(court?.body??0)
    const pivot=transform.makeRotationZ(bend)
    const stepping=web&&running&&control.strideWeight!==0
    if(stepping) {
      const sway=runner?runnerLean(cadence,0):(gaitTrack?.roll??.116)*Math.cos(TAU*travel+.413)
      pivot.multiply(rotate.makeRotationX(sway*(1-peck)))
    }
    // Runners carry the trunk nearly upright on land, then lay it along
    // their flight path. The articulated head follows the rotated roots.
    if(model.anchors.upright&&flight>0)pivot.multiply(rotate.makeRotationZ(-model.anchors.upright[0]*flight))
    tmp.copy(hip).applyMatrix4(pivot)
    pivot.setPosition(tmp.subVectors(hip,tmp))
    transforms.body.copy(pivot)
    if(cover)cover.copy(pivot).setPosition(tmp.copy(mantlePart.pivot).applyMatrix4(pivot))
    const turn=(court?.neck??0)+(watch?watch.bend*mix:0)-1.98*amount+probe-.52*pose.pitch-(pigeon?.079:.21)*launch+.043*landing+.027*breathing*(1-peck)
      -(pigeon?.742*flight*(1-.37*landing):0)
    if(neckPart) {
      tmp.copy(neck).applyMatrix4(pivot)
      transforms.neck.makeRotationY(watch?watch.turn*mix:look*.277).multiply(rotate.makeRotationZ(turn)).setPosition(tmp)
      if(stepping&&runner)transforms.neck.multiply(rotate.makeRotationX(runnerLean(cadence,1)*(1-peck)))
      end.subVectors(head,neck).applyMatrix4(transforms.neck)
    }else end.copy(head)
    transforms.head.makeRotationY(look).multiply(rotate.makeRotationZ(nod-(pigeon?.93:.44)*pose.pitch)).setPosition(end)
    if(watch)transforms.head.multiply(rotate.makeRotationX(watch.roll*mix))
    // In the control chicken the eye barely moves in the image for
    // nearly half a step. Compensate for travel, then carry it forward
    // quickly. Apply the offset along the cervical span so the skull
    // and the upper end of the neck remain coincident.
    const gosling=model.key==='gosling'
    if((chicken||gosling)&&running&&neckPart&&control.strideWeight!==0) {
      const gain=transfer*(1-peck)*stride/(2*128)
      const scanTime=seconds+phase/TAU*3.2
      const x=gosling?.534*L*goslingScan(scanTime,2)*(1-peck):chickenStep(cadence,0)*gain
      const y=gosling?.614*L*goslingScan(scanTime,3)*(1-peck):chickenStep(cadence,2)*gain
      const m=transforms.neck.elements
      m[0]+=dx*inv*x;m[4]+=dy*inv*x
      m[1]+=dx*inv*y;m[5]+=dy*inv*y
      end.subVectors(head,neck).applyMatrix4(transforms.neck)
      transforms.head.setPosition(end)
    }
    if(pigeon&&running&&peck<1&&control.strideWeight!==0) {
      const dx=.5*stride*pigeonHold(cadence)*(1-peck)
      transforms.head.elements[12]+=dx
      transforms.neck.elements[4]+=dx/Math.max(.01,head.y-neck.y)
    }
    const tail=tailPart.pivot
    const signal=inspect&&drop?.41+.182*Math.cos(seconds*2.35+phase):0
    const lift=court?.raise??signal
    const show=court?.spread??(.462*signal)
    const flare=lyre?.34:model.key==='capercaillie'?.23:tom?.63:.116
    transforms.tail.makeRotationY(.082*Math.sin(seconds*.833+phase))
      .multiply(rotate.makeRotationZ(bend*.761-pose.pitch+.041*Math.sin(seconds*1.213+phase)-.33*landing-
        (peacock?.291:lyre?.674:tom?.593:1.021)*lift))
      .setPosition(tmp.copy(tail).applyMatrix4(pivot))
    // Earlier packs have a single fan mesh. Newly articulated coverts
    // stay narrow while their individual rectrices open over them.
    const extra=fan?.147:peacock?0:model.key==='capercaillie'?2.54:1.027
    transforms.tail.scale(scale.set(1,1,1+flare*(flight+.363*Number(inspect))+.45*landing+show*extra))
    if(fan)poseFan(lift,show,flight)
    if(train.length)poseTrain(q,court,flight)
    if(court){
      pose.display=show
      if(court.wing>.001)strutWings(court.wing,q)
      if(!peacock)pose.action=show>.6?'Displaying':q<6?'Raising tail':'Folding tail'
    }
  }

  function poseFan(raise,spread,flight=0) {
    // Movement about the shaft root. A slight difference in camber
    // between adjacent feathers keeps them overlapped at rest.
    const tilt=(tom?1.31:1.593)*(1-raise)+(tom?.312:lyre?.75:.178)*raise+.09*flight
    const angle=(tom?.234:.315)+(tom?1.153:lyre?.73:.891)*spread+.333*flight
    const root=tmp.copy(fanPart.pivot).applyMatrix4(transforms.body)
    for(let i=0;i<fan.length;i++){
      const f=2*i/(fan.length-1)-1
      fan[i].makeRotationZ(tilt+(.115-.064*spread)*f*f+.007*f)
        .multiply(rotate.makeRotationX(f*angle))
        .multiply(rotate.makeRotationY(.209*f-.081))
        .premultiply(transforms.body).setPosition(root)
    }
    if(sickle)for(let i=0;i<sickle.length;i++){
      const sign=i%2?1:-1
      sickle[i].makeRotationZ(tilt-.28-(i<2?.107:0))
        .multiply(rotate.makeRotationX(sign*(.173+.609*spread+(i<2?.17:.044))))
        .multiply(rotate.makeRotationY(i%2?0:Math.PI))
        .premultiply(transforms.body).setPosition(root)
    }
  }

  function strutWings(amount,q) {
    const low=smooth(.04,1,amount)
    if(!peacock){
      if(!cover)return
      // In strut the arm remains folded. The feathered outer face
      // follows the shoulder down, exposing the tips behind the thighs.
      const pivot=wings[0].shoulder
      rotate.makeRotationZ(drop*low)
      tmp.subVectors(mantlePart.pivot,pivot).applyMatrix4(rotate).add(pivot)
      cover.copy(transforms.body).multiply(rotate)
        .scale(scale.set(1,1,1+low*(tom?.036:lyre?.041:.076)))
        .setPosition(tmp.applyMatrix4(transforms.body))
      return
    }
    // Tuck the primaries under the mantle at either end of the gesture.
    // Once exposed the hand and upper wing turn independently.
    const shake=.081*Math.sin(TAU*peacockWingShakeHz*q+phase)
    const open=.014+.986*smooth(0,.84,amount)
    if(cover){
      const fold=1-smooth(.16,.763,amount)
      transforms.mantle=fold>.006?cover.scale(scale.set(.58+.42*fold,.51+.49*fold,fold)):null
    }
    for(const wing of wings){
      const {arm,hand,shoulder,delta,side:s}=wing,id=s<0?'L':'R'
      arm.makeRotationX(s*(.949+shake-.183*(1-low)))
        .multiply(rotate.makeRotationY(s*.092)).multiply(rotate.makeRotationZ(.011))
        .scale(scale.setScalar(open)).setPosition(shoulder).premultiply(transforms.body)
      hand.makeRotationX(s*(1.518+shake)).multiply(rotate.makeRotationY(s*(-1.154-.162*(1-low))))
        .multiply(rotate.makeRotationZ(.331)).scale(scale.setScalar(open)).premultiply(transforms.body)
        .setPosition(end.copy(delta).applyMatrix4(arm))
      transforms['arm'+id]=arm
      transforms['hand'+id]=hand
    }
  }

  function poseTrain(q,court,flight=0) {
    const show=court?.spread??0,raise=court?.raise??0
    const rattle=court?.rattle??0,shiver=court?.shiver??0
    const phaseAt=TAU*peacockTrainRattleHz*q+phase
    if(rattle)transforms.tail.multiply(rotate.makeRotationY(rattle*.002*Math.sin(phaseAt)))
    // Aim the longest quill at the ground in the pitched body frame.
    // Pitch changes the root height as well as the direction of the train.
    const b=transforms.body.elements,tilt=Math.atan2(b[1],b[0])
    const rootY=tmp.copy(train[0].pivot).applyMatrix4(transforms.body).y
    const base=flight?0:bob
    const folded=Math.acos(clamp((model.foot+.011-base-rootY)/model.anchors.train[1],-.95,.95))-tilt
    for(let i=0;i<train.length;i++) {
      const f=i/(train.length-1)*2-1,angle=f*1.216*(.035+.965*show)
      // Outer eyespots travel less than central ones during a rattle.
      // The earlier shiver is a different, slower vibration.
      const shaft=train[i].shaft
      const delay=.006*Math.abs(f),radius=model.anchors.train[1]*(1-.042*f*f)
      const tremor=rattle*(.0017-.0006*Math.abs(f))/radius*Math.sin(phaseAt-TAU*peacockTrainRattleHz*delay)+
        shiver*.009*Math.sin(TAU*peacockTrainShiverHz*(q-delay)+phase)
      shaft.makeRotationZ(folded*(1-raise)+.036*raise+flight*.025-.112*f*f)
        .multiply(rotate.makeRotationX(angle+tremor))
        .scale(scale.setScalar(1-.042*f*f))
        .premultiply(transforms.body)
        .setPosition(tmp.copy(train[i].pivot).applyMatrix4(transforms.body))
    }
    if(court)pose.action=show>.8?'Displaying train':q>6?'Folding train':show>.3?'Opening train':'Raising train'
  }

  function dustBath(seconds) {
    const q=mod(control.actionTime??(seconds+phase*.31),12)
    const out=control.actionRemaining==null?q:Math.max(q,11.94-1.31*control.actionRemaining)
    const trace=sampleHenDustTrack(q,dustSample)
    const settle=smooth(0,.95,q)*(1-smooth(10.3,11.8,out))
    const side=clamp((trace.silhouette-.9)/.54,0,1),shake=clamp((trace.motion-5)/28,0,1)*(1-smooth(10.8,11.8,out))
    const rubbing=settle*(.56+.44*side)*(.9+.1*Math.sin(seconds*2.7+phase)),flick=side*Math.max(0,Math.sin(seconds*8.6+phase))**4
    setSurface(seconds,'dust-bathe',0)
    pose.action=out<.95?'Settling into dust':out<2.4?'Raking dust':out<8.5?'Dust-bathing':out<10.5?'Shaking plumage':'Lifting chest'
    const roll=rubbing+.065*shake*Math.sin(seconds*37)
    const rot=transforms.body.makeRotationX(roll).multiply(rotate.makeRotationZ(-.09*settle+.027*shake*Math.cos(seconds*31)))
    const clearance=Math.hypot(ay*1.13*Math.cos(roll),az*1.03*Math.sin(roll))
    offset(pose.position,base,0,Toward(-model.foot,clearance+.008*L,settle),0)
    pose.pitch=pose.bank=pose.flight=0
    if(cover)transforms.mantle=cover.copy(rot).setPosition(tmp.copy(mantlePart.pivot).applyMatrix4(rot))
    const headTuck=clamp((.36-trace.headRise)/.36,0,1)
    const look=.13*Math.sin(seconds*2.8+phase)
    const rake=settle*(.373+.704*headTuck+.047*(1-side)*Math.sin(seconds*6.2))
    tmp.copy(neck).applyMatrix4(rot)
    transforms.neck.makeRotationZ(-rake).premultiply(rot).setPosition(tmp)
    end.subVectors(head,neck).applyMatrix4(transforms.neck)
    transforms.head.makeRotationY(look).multiply(rotate.makeRotationZ(-settle*.29*headTuck-.14*side*settle*Math.sin(seconds*3.1)))
      .premultiply(rot).setPosition(end)
    transforms.tail.copy(rot).multiply(rotate.makeRotationY(.07*shake*Math.sin(seconds*24)))
      .setPosition(tmp.copy(tailPart.pivot).applyMatrix4(rot))
    for(let i=0;i<2;i++) {
      const sign=i?1:-1,kick=settle*(.42+.25*Math.max(0,Math.sin(seconds*7.9+i*Math.PI)))
      feet[i].makeRotationZ(-kick).multiply(rotate.makeScale(1,1-.57*settle,1))
        .setPosition(hip.x,hip.y+settle*shank*.39,sign*az*.334)
      // The scratch is a swing gesture; clip its sole to the local soil
      // plane after crouching so a bent toe cannot burrow below the litter.
      if(footVertices) {
        const m=feet[i].elements,soil=-Toward(-model.foot,clearance+.008*L,settle)
        let floor=Infinity
        for(let j=0;j<footVertices.count;j++)floor=Math.min(floor,
          footVertices.getX(j)*m[1]+footVertices.getY(j)*m[5]+footVertices.getZ(j)*m[9]+m[13])
        m[13]+=Math.max(0,soil-floor)
      }
      contact[i]=settle<.2;footLift[i]=0
    }
    const open=(side*(.54+.32*flick)+.27*shake)*settle
    if(open>.004) {
      // The wings scoop along the ribs, with the wrists swept back.
      // Keep the sheltered wing close instead of lifting a flight wing
      // above the tilted body. Fade each wrist in under the coverts.
      if(cover)transforms.mantle=cover.copy(rot).scale(scale.set(1,1,1-.136*open))
      for(const wing of wings) {
        const s=wing.side,id=s<0?'L':'R'
        const amount=open*(s<0?.46:1)
        const span=smooth(.001,.144,open)*(.233+.364*amount)
        const angle=.114+amount*(.703+.213*flick)
        transforms['arm'+id]=wing.arm.makeRotationX(-.79*roll-s*angle)
          .multiply(rotate.makeRotationY(-s*(1.337-.514*amount)))
          .scale(scale.setScalar(Math.max(.004,span))).premultiply(rot)
          .setPosition(tmp.copy(wing.shoulder).applyMatrix4(rot))
        end.copy(wing.delta).applyMatrix4(wing.arm)
        transforms['hand'+id]=wing.hand.copy(wing.arm).multiply(rotate.makeRotationX(s*.176))
          .multiply(rotate.makeRotationY(-s*(.204+.157*flick))).setPosition(end)
      }
    }else transforms.armL=transforms.handL=transforms.armR=transforms.handR=null
    if(fan)poseFan(0,0)
    solveLegs?.(transforms,settle)
    return pose
  }
  const Toward=(a,b,u)=>a+(b-a)*u

  function grounded(seconds,kind,clipT=null) {
    transforms.mantle=cover
    transforms.armL=transforms.handL=transforms.armR=transforms.handR=null
    const forage=kind==='forage',walk=kind==='walk'
    let peck=0,stage=0,landing=0
    if(forage) {
      const local=mod(seconds,3.2)
      const dip=(t,hold)=>smooth(0,.202,t)*(1-smooth(.202+hold,.429+hold,t))
      peck=control.peck??(pigeon?pigeonDip(local):model.key==='duckling'?ducklingDip(local/3.2):chicken?grainDip(local/1.47):Math.max(dip(local-.117,.069),dip(local-.81,.044)))
      pose.action=peck>.081?'Pecking':'Foraging'
    } else pose.action=kind==='alert'?'Alert':walk?'Walking':kind==='display'?'Displaying':'Standing'
    if(clipT!=null) {
      stage=smooth(clip.windup-.446,clip.windup-.154,clipT)*(1-smooth(clip.windup-.154,clip.windup,clipT))
      landing=clipT<clip.touchdown?0:1-smooth(clip.touchdown,clip.touchdown+.341,clipT)
      pose.action=clipT<clip.windup-.467?'Alert':clipT<clip.windup?'Crouching':landing>.02?'Landing':'Settling'
    }
    setSurface(seconds,clipT!=null?'flush':kind,stage)
    plantFeet(seconds,(walk||forage)&&control.strideWeight!==0)
    // Ease out of the scan while loading the legs. A nonzero crouch
    // must not drop a full side glance in a single frame.
    const attention=clipT==null?1:clipT<clip.windup?
      1-smooth(clip.windup-.42,clip.windup-.04,clipT):smooth(clip.touchdown,clip.touchdown+.35,clipT)
    headAndTail(seconds,kind,peck,stage,0,landing,kind==='alert'&&clipT==null,attention)
    solveLegs?.(transforms)
    return pose
  }

  function airborne(seconds,clipT=null,windInput=null,clipOrigin=launchAt) {
    let u,launch=0,landing=0,flight=1,airTime=seconds
    if(clipT!=null) {
      u=clamp01((clipT-clip.windup)/(clip.touchdown-clip.windup))
      launch=1-smooth(clip.windup,clip.clearance,clipT)
      flight=smooth(clip.windup,clip.windup+(pigeon?.36:.78),clipT)*(1-smooth(clip.descent,clip.touchdown,clipT))
      landing=smooth(clip.descent,clip.touchdown,clipT)
      airTime=clipT-clip.windup
      if(automaticFlush!=null) {
        const course=path?pathHeading(seconds):takeoffHeading
        const turn=course-circuitHeading,c=Math.cos(turn),s=Math.sin(turn),a=TAU*u+phase*.17
        const x=.44*Math.cos(a),z=.18*Math.sin(a)
        circuit(14.15*u,after)
        if(path) readPath(seconds,uv)
        else uv.copy(takeoff)
        uv.set(uv.x+c*after.x-s*after.y,uv.y+s*after.x+c*after.y)
        heading.set(c*x-s*z,0,s*x+c*z)
      } else if(path) {
        readPath(14.15*u,uv)
        readPath(14.15*u-0.035,before)
        readPath(14.15*u+0.035,after)
        heading.set(after.x-before.x,0,after.y-before.y)
      } else {
        readPath(14.15*u,uv)
        heading.set(0,0,0)
      }
    } else {
      u=0
      const a=seconds*(TAU/(4.8+L))+phase
      if(path) {
        followPath(path,seconds,uv);followPath(path,seconds-0.035,before);followPath(path,seconds+0.035,after)
        if(!Number.isFinite(uv.x+uv.y+before.x+before.y+after.x+after.y))
          throw new RangeError('Gamebird path must return finite metre coordinates')
        heading.set(after.x-before.x,0,after.y-before.y)
      } else {
        const r=Math.min(1.65,radius*0.76)
        uv.set(r*Math.sin(a)-r*Math.sin(phase),0.5*r*(1-Math.cos(a)))
        heading.set(Math.cos(a),0,Math.sin(a))
      }
      if(!path&&uv.length()>radius)uv.setLength(radius)
      flight=1
      launch=clamp01(wingControl.flush??0)
      landing=0
    }
    ground.sample(uv.x,uv.y,seconds,base)
    if(clipT!=null&&!path&&automaticFlush==null) {
      const a=TAU*u+phase*.17
      heading.set(.44*Math.cos(a),0,.18*Math.sin(a))
    }
    // A host path that stands still has no tangent. Keep the host's facing.
    if(path&&heading.lengthSq()<1e-8) {
      const facing=control.heading??phase
      heading.set(Math.cos(facing),0,Math.sin(facing))
    }
    const tangentX=heading.x,tangentZ=heading.z
    if(heading.lengthSq()<1e-8)heading.copy(base.forward)
    else heading.copy(base.forward).multiplyScalar(tangentX).addScaledVector(base.across,tangentZ)
    orient(pose,base.up,heading)
    const rise=clipT==null?1:pigeon?pigeonClimb(airTime):smooth(clip.windup,clip.clearance,clipT)
    const altitude=(.216+S*.694)*rise*(clipT==null?1:1-smooth(clip.descent,clip.touchdown,clipT))
    const flutter=flight*S*(.021*Math.sin(TAU*beat*airTime+phase)+.009*Math.sin(TAU*beat*.51*airTime+.73*phase))
    const bank=clipT==null?0.12*Math.sin(seconds*0.8+phase):0.19*Math.sin(TAU*u+phase*0.17)*(1-0.65*landing)
    const release=clipT==null?1:smooth(clip.windup,clip.windup+.146,clipT)
    const flying=release*(clipT==null?1:1-smooth(clip.touchdown-.183,clip.touchdown,clipT))
    pose.bank=bank*flying
    pose.pitch=clipT==null?.035*Math.sin(seconds*1.3+phase):flying*(.23*launch+(pigeon?.58:-.095)*landing+.035*Math.sin(TAU*u+phase))
    offset(pose.position,base,0,-model.foot+altitude+flutter,0)
    if(windInput?.isVector3) pose.position.addScaledVector(wind.copy(windInput),Math.min(L*.038,.016)*flight)
    pose.uv.copy(uv)
    pose.flight=clamp01(flight)
    pose.state=clipT==null?'flight':'flush'
    pose.action=clipT==null?'Flying':launch>0.2?'Taking off':landing>0.2?'Landing':'Flying'
    pose.seconds=seconds
    const stroke=Number(wingControl.stroke??strokeAt(seconds,clipT==null?null:clipOrigin+clip.windup))
    if(!Number.isFinite(stroke)) throw new TypeError('wingControl.stroke must be finite')
    setFeet(seconds,flight,0,launch*flight,landing*flight)
    contact[0]=contact[1]=false
    footLift[0]=footLift[1]=0
    headAndTail(seconds,'flight',0,launch*release,flight,landing,0)
    animateWings(seconds,flight,launch,landing,stroke,altitude)
    if(pigeon){
      transforms.head.multiply(rotate.makeRotationZ(joints[6]*flight))
      transforms.tail.multiply(rotate.makeRotationZ(joints[7]*flight))
    }
    if(clipT!=null&&clipT>=clip.touchdown) return grounded(seconds,'alert',clipT)
    solveLegs?.(transforms)
    return pose
  }

  return frame=>{
    control=frame
    const seconds=frame?.seconds
    if(!Number.isFinite(seconds)) throw new TypeError('Expected finite elapsed seconds')
    if(frame.actionTime!=null&&!Number.isFinite(frame.actionTime))throw new TypeError('Expected finite local actionTime')
    const requested=frame.gait==='ground'?'walk':frame.gait??mode
    if(drop||peacock)pose.display=0
    pose.seconds=seconds
    if(seconds<lastTime-1e-5) {
      automaticFlush=null
      lastApproach=0
      lastFlushSignal=0
      strokeStart=null
    }
    lastTime=seconds
    const approach=Number(wingControl.approach??0)
    if(!Number.isFinite(approach)||approach<0||approach>1) throw new RangeError('wingControl.approach must be in [0, 1]')
    if(!young&&mode!=='flush'&&requested!=='dust-bathe'&&requested!=='display'&&approach>=0.72&&lastApproach<0.72) startFlush(seconds,requested)
    lastApproach=approach
    const manualFlush=Number(wingControl.flush??0)
    if(!Number.isFinite(manualFlush)) throw new TypeError('wingControl.flush must be finite')
    if(!young&&mode!=='flush'&&requested!=='dust-bathe'&&requested!=='display'&&manualFlush>0.52&&lastFlushSignal<=0.52&&automaticFlush==null) startFlush(seconds,requested)
    if(mode!=='flight'&&mode!=='flush') lastFlushSignal=clamp01(manualFlush)
    if(mode==='flight'||requested==='flight'&&!young&&!web) return airborne(seconds,null,frame.wind)
    if(requested==='dust-bathe') {
      if(!dustBathBirds.has(model.key))throw new RangeError('This bird does not dust-bathe')
      return dustBath(seconds)
    }
    if(requested==='display') {
      if(!['indian-peacock','turkey','capercaillie','black-grouse'].includes(model.key))throw new RangeError('This bird has no display activity')
      return grounded(seconds,'display')
    }
    if(mode==='flush'||requested==='flush'&&!young&&!web) {
      automaticFlush=null
      const start=Number.isFinite(wingControl.flushStart)?wingControl.flushStart:launchAt
      // A set start time has not come yet: the bird waits on the ground.
      const waiting=Number.isFinite(wingControl.flushStart)&&seconds<start
      const clipT=waiting?0:((seconds-start)%clip.end+clip.end)%clip.end
      if(clipT<clip.windup) return grounded(seconds,'alert',clipT)
      if(clipT<clip.touchdown) return airborne(seconds,clipT,frame.wind,start)
      return grounded(seconds,'alert',clipT)
    }
    if(automaticFlush!=null) {
      const clipT=seconds-automaticFlush
      if(clipT<clip.end) {
        if(clipT<clip.windup) return grounded(seconds,'alert',clipT)
        if(clipT<clip.touchdown) return airborne(seconds,clipT,frame.wind,automaticFlush)
        return grounded(seconds,'alert',clipT)
      }
      automaticFlush=null
    }
    return grounded(seconds,requested)
  }
}
