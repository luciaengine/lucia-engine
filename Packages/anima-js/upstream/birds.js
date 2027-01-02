import { Matrix4, Vector2, Vector3 } from 'three'
import { animalSpecies } from './animals.js'
import { makeFrame, orient, offset, smooth, TAU, followPath } from './frame.js'
import { makeBirdSupport } from './bird-support.js'
import { birdLegs,birdSteps,foldDigits } from './bird-legs.js'
import { makePaddles } from './bird-paddles.js'
import { yardBirdWaterTrack, goslingScan } from './yard-bird-tracks.js'
import { birdFlightTrack, flightGuide, buzzardGlide } from './bird-flight-tracks.js'
import { birdGroundTrack,birdWaterTrack,sampleBirdGroundTrack,perchedGaze,pigeonGaze,wagtailPitch } from './bird-behavior-tracks.js'
import { gamebirdKeys, yardSwimmers, youngBirdKeys, makeGamebird } from './gamebirds.js'

// These rest on a perch and walk over open ground to feed. Other perching
// birds hop there, which the walking gait cannot show.
export const strollingBirdKeys=new Set(['magpie','starling'])

// Adult birds on the ground or water take wing when a frame asks for flight.
// Flight has its own silhouette, so its sampler is built on first use.
function takingWing(sample,options) {
  const {model,ground,water}=options
  if(youngBirdKeys.has(model.key)||typeof (ground??water)?.sample!=='function')return sample
  let air
  return frame=>frame.gait==='flight'?
    (air??=makeBird({...options,activity:'flight',ground:ground??water}))(frame):sample(frame)
}

export function makeBird(options={}) {
  const {model,ground,water,bed,perch,path,phase=0,wingControl}=options
  let {activity}=options
  if(gamebirdKeys.has(model?.key))return makeGamebird(options)
  if(yardSwimmers.has(model?.key)&&['ground','walk','alert','forage'].includes(activity))
    return takingWing(makeGamebird(options),options)
  const entry=animalSpecies[model.key], profile=entry.profile
  activity=activity??entry.activity
  const {key}=model
  if(youngBirdKeys.has(model.key)&&['flight','flush'].includes(activity))throw new RangeError('Downy young birds cannot fly')
  const flight=activity==='flight', branch=activity==='perch', swim=activity==='swim', wade=activity==='wade'
  if (!flight&&activity!==entry.habitat&&!(activity==='ground'&&strollingBirdKeys.has(key))) throw new RangeError('Unsupported bird activity')
  if (path!=null&&typeof path!=='function') throw new TypeError('Expected path(seconds, outVector2)')
  const surface=swim||wade?water:ground
  if (branch?typeof perch!=='function':typeof surface?.sample!=='function') {
    throw new TypeError('Expected '+(branch?'perch':swim||wade?'water':'ground')+' for '+activity)
  }
  if(wade&&bed!=null&&typeof bed.sample!=='function') throw new TypeError('Expected bed surface for wade')
  const support=activity==='ground'?ground:wade?bed:null
  const plant=support?makeBirdSupport(model,support):null
  const {length:L,span:S,beat}=entry
  const flyHigh=['kite','soar','stork','crane','gull'].includes(profile)
  const quick=['swift','swallow','martin','tern','kingfisher'].includes(profile)
  const owl=profile==='owl', swan=!!model.anchors.airHead
  const young=youngBirdKeys.has(model.key),yard=yardSwimmers.has(model.key),upright=model.anchors.upright?.[0]??0
  const waterTrack=yardBirdWaterTrack(model.key)??birdWaterTrack(model.key)
  const groundTrack=birdGroundTrack(key),groundSample={}
  const {width:[az,ay],head:headAt,feet:hipAt}=model.anchors
  const base=makeFrame(),heading=new Vector3(),uv=new Vector2(),before=new Vector2(),after=new Vector2()
  const head=new Vector3().fromArray(headAt),hip=new Vector3().fromArray(hipAt)
  const airHead=swan?new Vector3().fromArray(model.anchors.airHead):null
  const neck=model.parts.find(p=>p.part==='neck')?.pivot
  const movement=new Matrix4(),temp=new Matrix4(),v=new Vector3()
  const transforms={}
  for(const p of model.parts) transforms[p.part]=new Matrix4().setPosition(p.pivot)
  const pose={...makeFrame(),phase,flight:flight?1:0,bank:0,pitch:0,seconds:0,transforms,
    state:activity,action:flight?'Flying':branch?'Perched':swim?'Swimming':wade?'Wading':'Standing',uv}
  const wings=[]
  if(swan) transforms[flight?'neck':'neckAir']=null
  if(swan&&flight) transforms.body=null
  const tucked=model.anchors.tuckedHead
  if(tucked) transforms[flight?'neck':'tuckedNeck']=null
  if (flight) transforms.mantle=null
  for (const [s,id] of [[-1,'L'],[1,'R']]) {
    const arm='arm'+id, hand='hand'+id
    const shoulder=model.parts.find(p=>p.part===arm).pivot
    const wrist=model.parts.find(p=>p.part===hand).pivot
    if (flight) wings.push({s,shoulder,delta:wrist.clone().sub(shoulder),arm:transforms[arm],hand:transforms[hand]})
    else transforms[arm]=transforms[hand]=null
  }
  const legs=swim&&!model.anchors.webbed?null:[new Matrix4(),new Matrix4()]
  const trailing=!!transforms.trailing&&flight
  if(transforms.trailing) transforms.trailing=trailing?legs:null
  transforms.feet=trailing?null:legs
  const solveLegs=birdLegs(model,transforms)
  const walking=legs&&model.anchors.digit&&!flight&&!branch
  const steps=walking&&!wingControl?.externalFeet?birdSteps(model,entry,support||surface,path,phase):null
  const paddle=model.anchors.webbed&&makePaddles(model,L,phase,flight)
  const tail=model.parts.find(p=>p.part==='tail').pivot
  // Swimming birds sit deep in their plumage. Refit the airborne
  // silhouette about the neck socket and keep the full cervical span.
  // The head is positioned by that same joint, including on the runner.
  const stream=flight&&neck&&['duck','goose','grebe'].includes(profile)
  const neckAxis=stream?Math.atan2(head.y-neck.y,head.x-neck.x):0
  const headForm=stream?new Vector3(yard?.965:.906,yard?.862:profile==='duck'?.652:.776,yard?.94:.864):null
  const airRoot=stream?neck.clone():null
  if(stream){
    const body=transforms.body
    body.makeScale(1,upright?.988:yard?.784:.772,.929)
    if(upright)body.multiply(temp.makeRotationZ(-upright*.97))
    body.elements[13]=ay*.088
    airRoot.applyMatrix4(body)
  }
  const track=birdFlightTrack(key),hz=(track?.wingbeatHz??beat)*TAU
  const guide=flight?flightGuide(profile):null
  const pigeon=profile==='pigeon'||profile==='dove'
  const columba=!flight&&(pigeon||profile==='dove')
  const gaze=branch&&!columba?perchedGaze(entry):null
  const glance={}
  const falcon=profile==='falcon'||profile==='hawk'
  let nodBeat=0,tailBeat=0
  const glide=flyHigh||owl?.98:quick?.82:profile==='falcon'?.63:.21
  // Fit the quarter-chord rise and sweep at half-span and at the tip.
  // Larger owls take the tawny posture on their own shoulder geometry.
  const barn=key==='barn-owl'
  const glideArm=owl?barn?.022:-.008:profile==='gull'||profile==='tern'?.121:.197
  const glideSweep=owl?barn?.019:.053:-.033
  const glideFlex=owl?barn?-.075:-.004:profile==='gull'||profile==='tern'?-.217:0
  const glideHand=owl?barn?.245:.19:-.03
  const patrolRadius=Math.min(3.12,0.63+S*2.15)
  const speed=TAU/(quick?3.29:flyHigh?7.34:4.65+L)
  const cycle=profile==='wagtail'?5.72:Math.max(1.42,3.8-1.6*L)

  function soaring(t,wind,facing=phase) {
    const a=t*speed+phase, c=Math.cos(a), s=Math.sin(a)
    const r=patrolRadius
    let dx=c,dz=0.71*s
    if (path) {
      followPath(path,t,uv)
      followPath(path,t-0.007,before)
      followPath(path,t+0.007,after)
      if(!Number.isFinite(uv.x+uv.y+before.x+before.y+after.x+after.y))
        throw new RangeError('Bird path must return finite metre coordinates')
      dx=after.x-before.x
      dz=after.y-before.y
      if(dx*dx+dz*dz<=1e-14) {dx=Math.cos(facing);dz=Math.sin(facing)}
    } else uv.set(r*s,-0.71*r*c)
    surface.sample(uv.x,uv.y,t,base)
    const stroke=wingControl?.stroke??(hz*t+phase)
    const pause=wingControl?.glide??(wingControl?.clearance??1)*(track?.soarCycles?buzzardGlide(stroke):
      glide*smooth(-.15,.55,Math.sin(2.1*a+phase)))
    const turn=Math.cos(a*2+phase)
    const height=(quick?0.36:0.41+S*0.68)+S*(0.104*Math.sin(2*a)+0.015*Math.sin(stroke-1.2)*(1-pause))
    offset(pose.position,base,0,height,0)
    if(wind) pose.position.addScaledVector(wind,Math.min(L*0.061,0.023)*turn)
    heading.copy(base.forward).multiplyScalar(dx).addScaledVector(base.across,dz)
    orient(pose,base.up,heading)
    pose.bank=-0.16-0.145*(1-turn)+(quick?0.083:0)*Math.sin(3*a)
    pose.pitch=stream||swan?.034*Math.cos(2*a)-.012:0.088*Math.cos(2*a)-0.073
    pose.action=pause>0.71?'Gliding':turn< -0.54?'Banking':'Flying'
    const active=(1-pause)*(wingControl?.power??1)
    const q=guide(stroke)
    // Keep the eye steady against the faster wing-driven pitch change.
    pose.strokePitch=falcon?.57*q[6]*active:0
    pose.pitch+=pose.strokePitch
    nodBeat=falcon?-pose.strokePitch-.43*q[7]*active:pigeon?active*q[6]:0
    tailBeat=falcon?.38*q[6]*active:pigeon?active*q[7]:0
    const strokeAngle=active*q[0]+glideArm*pause+(wingControl?.lift??0)
    // Braking raises the whole stroke plane while the bird is still
    // flapping. Ease into the shoulder limit before opposing hands cross.
    const angle=strokeAngle>1.039?1.039+.154*Math.tanh((strokeAngle-1.039)/.154):strokeAngle
    const innerSweep=active*q[1]+glideSweep*pause
    const innerPitch=active*q[2]
    const flex=active*q[3]+pause*(glideFlex+(owl?.012:.043)*Math.sin(t*2.21+phase))
    const outerSweep=active*q[4]+glideHand*pause
    const outerPitch=active*q[5]
    for(const {s,arm,hand,shoulder,delta} of wings) {
      arm.makeRotationX(-s*angle).multiply(temp.makeRotationY(s*innerSweep))
        .multiply(temp.makeRotationZ(innerPitch)).setPosition(shoulder)
      v.copy(delta).applyMatrix4(arm)
      hand.copy(arm).multiply(temp.makeRotationX(-s*flex))
        .multiply(temp.makeRotationY(s*outerSweep))
        .multiply(temp.makeRotationZ(outerPitch))
        .setPosition(v)
    }
  }

  function settled(frame,t) {
    const a=t*(swim?0.61:0.7)+phase
    if (branch) {
      const socket=perch(frame)
      if(!socket) return false
      orient(pose,socket.up,socket.forward)
      offset(pose.position,socket,-hip.x,-model.foot,0)
    } else {
      const r=swim?Math.min(0.94,L*1.52):wade?0.39:Math.min(L,0.39)
      uv.set(Math.sin(a)*r,-0.49*r*Math.cos(a))
      if(path) {
        followPath(path,t,uv);followPath(path,t-.007,before);followPath(path,t+.007,after)
        if(!Number.isFinite(uv.x+uv.y+before.x+before.y+after.x+after.y))throw new RangeError('Bird path must return finite metre coordinates')
      }
      const site=support||surface
      site.sample(uv.x,uv.y,t,base)
      heading.copy(base.forward).multiplyScalar(Math.cos(a)).addScaledVector(base.across,0.49*Math.sin(a))
      // A path that stands still has no tangent. Keep the host's facing.
      if(path) {
        const moving=after.distanceToSquared(before)>1e-14,face=frame.heading??phase
        heading.copy(base.forward).multiplyScalar(moving?after.x-before.x:Math.cos(face))
          .addScaledVector(base.across,moving?after.y-before.y:Math.sin(face))
      }
      orient(pose,base.up,heading)
      const y=swim?ay*((swan?0.224:0.285)+(waterTrack?.heave??0.029)*Math.sin(t*3.71+phase)): -model.foot*(wade&&!bed?0.797:1)
      offset(pose.position,base,0,y,0)
    }
    const inspect=Math.cos(t*1.34+phase)
    pose.action=branch?(inspect>0.36?'Looking around':'Perched'):swim?
      (!young&&inspect< -0.7&&(waterTrack?.headDip??1)>.24?'Dabbling':'Swimming'):
      wade?'Wading':'Walking'
    pose.pitch=swim?(waterTrack?.pitch??0.027)*Math.sin(t*3.21+phase)-(waterTrack?.dip??(young?0.028:.16))*smooth(0.7,1,-inspect):0
    if(upright&&swim) {
      movement.makeRotationZ(-upright*.81)
      transforms.body.copy(movement)
      transforms.mantle.copy(movement)
    }
    return true
  }
  // A grounded or perched adult takes wing when a frame asks for flight.
  const canLeave=!flight&&!youngBirdKeys.has(key)&&typeof (ground??water)?.sample==='function'
  let air
  return frame=>{
    if(canLeave&&frame.gait==='flight')
      return (air??=makeBird({...options,activity:'flight',ground:ground??water}))(frame)
    const t=pose.seconds=frame.seconds
    if(!Number.isFinite(t)) throw new TypeError('Expected finite elapsed seconds')
    if (flight) soaring(t,frame.wind,frame.heading)
    else if (!settled(frame,t)) return null
    const observed=groundTrack&&!flight&&(!branch||wingControl?.feeding)?sampleBirdGroundTrack(key,t,groundSample):null
    const sway=Math.sin(t*2.49+phase)
    const tick=t+phase
    const cue=columba?pigeonGaze(glance,tick,branch?0:wingControl?.walkAmount??1):gaze?.(tick)
    const look=cue?.yaw??((owl?.443:.237)*Math.sin(t*1.29+phase+.66*sway))
    const dip=swim?(waterTrack?.headDip??(young?.14:1))*smooth(0.68,1,-Math.cos(t*1.34+phase)):0
    const gosling=swim&&key==='gosling',scanTime=t+phase/TAU*3.2
    const nod=(cue?.pitch??(gosling?.718*goslingScan(scanTime,0):branch?.116*Math.cos(t*4.25+phase):.066*Math.cos(t*cycle+phase)))+
      (wingControl?.nod??0)+nodBeat+(observed?.headDip??0)*(groundTrack?.headAngle??0)
    if(observed)pose.action=observed.action
    if(swan) {
      const show=swim?smooth(0.33,0.96,Math.sin(t*0.571+phase-1.22)):0
      const turn=0.081*Math.sin(t*1.14+phase)*Number(swim)
      const lean=0.041-0.079*sway+0.346*dip*(1-show)
      movement.identity()
      // Bring the poll slightly back and the shoulders up during display.
      if(swim) {
        movement.elements[4]=lean-show*0.152
        movement.elements[5]=1-0.106*show-0.06*dip
        movement.elements[6]=turn
        transforms.mantle.makeScale(1-0.078*show,1+0.436*show,1+0.127*show)
        if (show>0.37) pose.action='Arching wings'
      }
      if(flight) v.copy(airHead)
      else {
        transforms.neck.copy(movement).setPosition(neck)
        v.subVectors(head,neck).applyMatrix4(movement).add(neck)
      }
      transforms.head.makeRotationY(look*(flight?0.16:1.26)).multiply(temp.makeRotationZ(
        flight?nod*0.44+0.129:nod-0.306-0.184*show-0.376*dip*(1-show))).setPosition(v)
    } else if(tucked&&flight){
      v.fromArray(tucked)
    } else if(neck) {
      const extend=flight?(['crane','stork','cormorant'].includes(profile)?-1.071:pigeon?-.827:-.47):
        swim?-0.14+0.08*sway-0.63*dip:0.032*sway
      movement.makeRotationZ(extend+(gosling?3.7*goslingScan(scanTime,1):0))
      if(columba)movement.makeRotationY(cue.turn).multiply(temp.makeRotationZ(cue.bend))
      if(stream) {
        const pitch=profile==='duck'?.099:.073
        const reach=yard?1.016:profile==='duck'?1.108:1.04
        const depth=yard?.88:profile==='duck'?.657:.848
        // Change the cross-section in a basis aligned with the neck.
        transforms.neck.makeRotationZ(pitch+.013*sway)
          .multiply(temp.makeScale(reach,depth,depth))
          .multiply(temp.makeRotationZ(-neckAxis)).setPosition(airRoot)
        v.subVectors(head,neck).applyMatrix4(transforms.neck)
      }else if(upright&&swim) {
        // The runner's trunk lies down on water while its long neck
        // remains above the shoulders. Counter the trunk angle at this
        // joint; a dabble lowers the bill without submerging the skull.
        movement.makeRotationZ(extend+upright*.81-.42*dip)
        transforms.neck.copy(movement).premultiply(transforms.body)
          .setPosition(v.copy(neck).applyMatrix4(transforms.body))
        v.subVectors(head,neck).applyMatrix4(transforms.neck)
      }else {
        transforms.neck.copy(movement).setPosition(neck)
        v.subVectors(head,neck).applyMatrix4(movement).add(neck)
      }
    } else {
      v.copy(head)
      if(branch&&cue){
        // Translate only the mobile skull. The mantle and foot sockets
        // stay on the perch through each rapid gaze change.
        v.y+=ay*(cue.lift??0)
        v.z-=ay*(owl?.14:.067)*Math.sin(look)
      }
      if(flight&&owl){
        // Fold the neck into the back. A perched owl has its eyes well
        // above the leading edge. In flight they move ahead of the chest.
        const k=smooth(.04,.96,wingControl?.unfold??1)
        transforms.body.makeScale(1+.108*k,1-.347*k,1-.062*k)
          .multiply(temp.makeRotationZ(-.241*k))
        v.x+=ay*.702*k
        v.y-=ay*1.155*k
      }else if(flight){
        const k=wingControl?.settle??1
        v.y-=ay*(quick?0.54:0.368)*k
        v.x+=ay*0.146*k
      }
    }
    if(!swan) transforms.head.makeRotationY(flight?look*(.16+.84*(1-(wingControl?.settle??1))):look).multiply(temp.makeRotationZ(nod-dip*0.56)).setPosition(v)
    if(cue?.roll)transforms.head.multiply(temp.makeRotationX(cue.roll))
    if(stream)transforms.head.scale(headForm)
    const flick=!flight&&key==='white-wagtail'
    const cock=profile==='wren'?-0.92:profile==='wagtail'?wagtailPitch(tick):swim&&!swan?-0.137:0.137
    const rest=cock+(flick?0:.049*sway),folded=1-(wingControl?.settle??1)
    transforms.tail.makeRotationY(0.09*sway).multiply(temp.makeRotationZ(flight?(tailBeat-pose.pitch)*(1-folded)+rest*folded:rest)).setPosition(tail)
    if(upright&&swim)transforms.tail.premultiply(transforms.body)
    if(stream||flight&&owl)transforms.tail.setPosition(v.copy(tail).applyMatrix4(transforms.body))
    if(flight) transforms.tail.multiply(temp.makeScale(1,1,1+(1-folded)*(.08+0.32*glide+0.63*(wingControl?.lift??0))))
    if(steps)steps(pose,t,plant,undefined,undefined,frame.heading)
    else if(legs&&!walking) for(let j=0;j<2;j++) {
      const sign=j*2-1,theta=t*cycle+phase+j*Math.PI
      if(trailing) {
        legs[j].makeRotationZ(0.025+0.016*Math.sin(theta)).setPosition(hip.x,hip.y,sign*az*0.305)
        continue
      }
      if(paddle) {
        paddle(t,transforms.body,legs[j],j)
        continue
      }
      // Original one-piece feet in older packs.
      if(model.anchors.webbed) {
        const kick=0.5+0.5*Math.sin(theta*1.37-sign*0.7)
        legs[j].makeRotationZ(flight?-1.421+0.022*Math.sin(theta):-0.08-kick*1.21)
          .multiply(temp.makeScale(1,flight?0.927:1,flight?0.441:0.354+0.646*kick))
          .setPosition(hip.x-(flight?az*0.714:0),hip.y+az*(flight?0.062:0),sign*az*0.364)
        if(upright&&swim) {
          v.copy(hip).applyMatrix4(transforms.body)
          legs[j].setPosition(v.x,v.y,sign*az*.364)
        }
        continue
      }
      const lift=flight||branch?0:Math.max(0,Math.sin(theta))
      const gait=flight?pigeon?-1.66:entry.habitat==='wade'?-1.31:-1.42:branch?0:(wade?0.106:0.29)*Math.cos(theta)
      const height=flight?1:(1-0.204*lift)/Math.cos(gait)
      legs[j].makeRotationZ(gait).multiply(temp.makeScale(1,height,1))
        .setPosition(hip.x,hip.y+(flight&&pigeon?.19*ay:0),sign*az*0.356)
      if(flight)foldDigits(legs[j],model.anchors,gait,1)
    }
    if(plant&&(!walking||steps)) plant(pose,t,base)
    if(!model.anchors.digit||!wingControl?.externalFeet)solveLegs?.(transforms,0,paddle?1:0)
    return pose
  }
}
