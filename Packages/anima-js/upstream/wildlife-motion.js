import { CylinderGeometry, Group, InstancedMesh, Matrix4, MeshStandardMaterial, Quaternion, Vector3 } from 'three'
import { animalSpecies } from './animals.js'
import { makeAnimalMotion } from './animal-motion.js'
import { gaitTransition } from './stride-blend.js'
import { makeAnimalGroup } from './batching.js'
import { makeBird } from './birds.js'
import { liveSite } from './wildlife-sites.js'
import { suspendSmall, suspendedPaws } from './mammals.js'
import { gamebirdKeys, gamebirdLaunchStroke, youngBirdKeys, yardSwimmers } from './gamebirds.js'
import { pivotRadius, strideLength, travelGait } from './wildlife-gaits.js'
import { makeBirdSupport } from './bird-support.js'
import { birdLegs,birdSteps,foldDigits } from './bird-legs.js'
import { liftWebbedFeet } from './bird-paddles.js'
import { birdFlightTrack } from './bird-flight-tracks.js'
import { birdGait } from './bird-hops.js'
import { makeBirdContacts } from './bird-contacts.js'
import { grainDip, ducklingDip, bankReach } from './yard-bird-tracks.js'
import { pigeonDip } from './bird-behavior-tracks.js'
import { waderStrike } from './bird-strike.js'
import { beePitch, blueFold, mothAim } from './insect-flight-tracks.js'
import { clamp, makeFrame, makeSurface, offset, orient, smooth, TAU } from './frame.js'

const {sin,cos,hypot,min,max,abs}=Math
const Up=new Vector3(0,1,0)
const flat=makeSurface()
const getPart=(m,name)=>m.parts.find(p=>p.part===name)

// Terrain normals locate feet. Aloft, use the actual vertical of the
// mapping instead. A steep bank must not throw a bird sideways by its
// altitude or rotate the flock when it crosses a ripple.
function sampleSurface(chart,p,a,t,base) {
  const level=p.air&&!p.water&&chart.frame?smooth(.045,.174,a.y):0
  if(level===1&&chart.point) {
    chart.point(a.x,a.z,t,base.position)
    if(chart.center)base.up.subVectors(base.position,chart.center).normalize()
    else base.up.copy(chart.frame.up)
    return orient(base,base.up,chart.frame.forward)
  }
  chart.sample(a.x,a.z,t,base)
  if(level) {
    const vertical=chart.center?base.across.subVectors(base.position,chart.center).normalize():chart.frame.up
    base.up.lerp(vertical,level)
    orient(base,base.up,chart.frame.forward)
  }
  return base
}

const smallPrey=key=>animalSpecies[key].pack==='mammals'||animalSpecies[key].pack==='farmSmall'
const activeClimb=a=>a.climb&&(a.climb.trunk||a.climb.stage!=='approach')&&a.captor==null?a.climb:null

// The rig traverses metres along the trunk. Its solver sees the trunk as
// another support surface, so it places the actual skinned paws there.
// The body takes a rounded path through the corner while individual paws
// reach the ground or bark on either side of the joint.
function climbingSurface(ground,world,actor) {
  const raw={position:{},normal:{},tangent:{}}
  const basis=makeFrame(),frame=makeFrame()
  const n=new Vector3(),tangent=new Vector3()
  const before=new Vector3(),corner=new Vector3(),after=new Vector3()
  function sample(u,v,t,out=basis) {
    const route=activeClimb(actor)
    if(!route)return ground.sample(u,v,t,out)
    const {length,nx,nz}=route
    const progress=clamp(u/length)
    const {position,normal,tangent:along}=world.sampleClimb(route,progress,t,raw)
    if(u<0) {
      ground.sample(position.x-u*nx+v*nz,position.z-u*nz-v*nx,t,out)
      tangent.copy(out.forward).multiplyScalar(-nx).addScaledVector(out.across,-nz)
      return orient(out,out.up,tangent)
    }
    ground.sample(position.x,position.z,t,out)
    const {forward,up,across}=out
    out.position.addScaledVector(up,position.y)
    n.copy(forward).multiplyScalar(normal.x).addScaledVector(up,normal.y).addScaledVector(across,normal.z)
    tangent.copy(forward).multiplyScalar(along.x).addScaledVector(up,along.y).addScaledVector(across,along.z)
    orient(out,n,tangent)
    out.position.addScaledVector(out.across,v).addScaledVector(out.forward,max(0,u-length))
    return out
  }
  function point(u,v,t,out) {
    const route=activeClimb(actor)
    if(!route)return ground.point(u,v,t,out)
    const floor=route.lead*.54,wall=route.lead*1.34
    if(u<=-floor||u>=wall)return out.copy(sample(u,v,t,frame).position)
    before.copy(sample(-floor,v,t,frame).position)
    corner.copy(sample(0,v,t,frame).position)
    after.copy(sample(wall,v,t,frame).position)
    const k=(u+floor)/(wall+floor)
    return out.copy(before).multiplyScalar((1-k)**2)
      .addScaledVector(corner,2*k*(1-k)).addScaledVector(after,k*k)
  }
  return {frame:ground.frame,point,sample}
}

function extremity(model,part='head') {
  const geo=getPart(model,part)?.geo.attributes.position
  const p=new Vector3()
  if(!geo) return p
  let k=0
  for(let i=1;i<geo.count;i++) if(geo.getX(i)>geo.getX(k)) k=i
  return p.fromBufferAttribute(geo,k)
}

// Feed an independently steering animal into the same rigs used in the
// specimen lab. The simulation owns the root. The sampler owns the joints.
// Solve on a copy of the ground expressed in the current rig's metres.
// Scaling only the root after solving makes foals float on a slope and
// changes the reach of every leg whenever the body crouches.
function fittedSurface(surface,a,frame) {
  function local(out) {
    out.sub(frame.position)
    const forward=out.dot(frame.forward)
    return out.multiplyScalar(1/a.rigScale)
      .addScaledVector(frame.forward,forward*(1/a.rigLength-1/a.rigScale)).add(frame.position)
  }
  function lookup(x,z,t,out,sample) {
    if(a.rigScale===1&&a.rigLength===1)
      return sample?surface.sample(x,z,t,out):surface.point(x,z,t,out)
    const dx=x-a.x,dz=z-a.z,c=cos(a.heading),s=sin(a.heading)
    const d=(dx*c+dz*s)*(a.rigLength-a.rigScale)
    const u=a.x+dx*a.rigScale+c*d,v=a.z+dz*a.rigScale+s*d
    if(!sample)return local(surface.point(u,v,t,out))
    surface.sample(u,v,t,out)
    local(out.position)
    return out
  }
  return {frame:surface.frame,center:surface.center,
    point:(x,z,t,out)=>lookup(x,z,t,out,false),
    sample:(x,z,t,out=makeFrame())=>lookup(x,z,t,out,true)}
}
function sizePoint(point,a,frame) {
  point.sub(frame.position)
  const along=point.dot(frame.forward)
  return point.multiplyScalar(a.rigScale)
    .addScaledVector(frame.forward,along*(a.rigLength-a.rigScale)).add(frame.position)
}

// The same bird can be supported by its feet and the water simultaneously.
// Blend the articulated parts in a narrow band around its own draft. Only
// a crossing bird pays for both solvers. No history is needed for a seek.
function shoreline(model){
  const downy=model.key==='duckling'||model.key==='gosling'
  const head=new Vector3(...model.anchors.head)
  const neck=new Vector3(...model.anchors.neck)
  const d=head.clone().sub(neck),nod=new Matrix4()
  const response=model.key==='duckling'?1:.617
  const ball=model.anchors.paddleTip?new Vector3(...model.anchors.ball):null
  const pad=new Vector3(),tip=new Vector3(),shift=new Vector3()
  const half=new Quaternion().setFromAxisAngle(new Vector3(0,0,1),-1.17)
  const toward=new Quaternion()
  const p=new Vector3(),s=new Vector3(),q=new Quaternion()
  const v=new Vector3(),u=new Vector3(),r=new Quaternion()
  function joint(ground,water,k){
    if(!ground||!water)return
    ground.decompose(p,q,s)
    water.decompose(v,r,u)
    ground.compose(p.lerp(v,k),q.slerp(r,k),s.lerp(u,k))
  }
  return (pose,swim,k,base,frame,height)=>{
    const a=pose.transforms,b=swim.transforms
    joint(a.body,b.body,k)
    joint(a.mantle,b.mantle,k)
    joint(a.neck,b.neck,k)
    joint(a.head,b.head,k)
    joint(a.tail,b.tail,k)
    pose.pitch+=k*(swim.pitch-pose.pitch)
    if(downy){
      // A simple blend of the two head pivots detaches the bill from
      // the neck. Use the measured reach, keep the head rigid and fit
      // the actual neck between the torso and the resulting socket.
      const dip=bankReach(k,1)*response,reach=bankReach(k,0)*response
      a.neck.multiply(nod.makeRotationZ(dip))
      p.copy(neck).applyMatrix4(a.body)
      a.neck.setPosition(p)
      v.copy(d).applyMatrix4(a.neck).sub(p)
      const n=a.neck.elements,gain=reach/d.lengthSq()
      n[0]+=gain*v.x*d.x;n[4]+=gain*v.x*d.y
      n[1]+=gain*v.y*d.x;n[5]+=gain*v.y*d.y
      n[2]+=gain*v.z*d.x;n[6]+=gain*v.z*d.y
      a.head.multiply(nod.makeRotationZ(.431*dip)).setPosition(v.copy(d).applyMatrix4(a.neck))
    }
    for(let i=0;i<2;i++){
      const leg=a.feet[i],blade=b.feet[i]
      if(!ball){joint(leg,blade,k);continue}
      // A folded web can pass 180 degrees relative to a walking toe.
      // Steer via the downward attitude so interpolation cannot flip to
      // the other side of the hip. Blend the joint, not the mesh origin.
      pad.copy(ball).applyMatrix4(leg).lerp(tip.copy(ball).applyMatrix4(blade),k)
      leg.decompose(p,q,s)
      blade.decompose(v,r,u)
      toward.slerpQuaternions(half,r,k)
      q.slerp(half,k).slerp(toward,k)
      leg.compose(shift.set(0,0,0),q,s.lerp(u,k))
      leg.setPosition(pad.sub(tip.copy(ball).applyMatrix4(leg)))
    }
    pose.position.lerp(p.copy(base.position).addScaledVector(base.up,height),k)
    orient(pose,v.lerpVectors(pose.up,frame.up,k).normalize(),
      u.lerpVectors(pose.forward,frame.forward,k).normalize())
    if(k>.5){pose.action=swim.action;pose.state=swim.state}
  }
}
function birdRig(model,actor,site,frame,path,world,contacts,source) {
  const a=actor,entry=animalSpecies[a.key],p=world.profiles[a.key]
  const wingControl={glide:0,lift:0,nod:0,power:1,stroke:0,externalFeet:true}
  const cfg={model,ground:flat,water:flat,perch:()=>flat.frame,path,phase:a.phase,wingControl}
  const young=youngBirdKeys.has(a.key),yard=yardSwimmers.has(a.key)
  const flight=young?null:makeBird({...cfg,activity:'flight'})
  const groundBird=gamebirdKeys.has(a.key)
  const rest=makeBird({...cfg,activity:entry.habitat,ground:groundBird?site:flat})
  const walk=yard?makeBird({...cfg,activity:'walk',ground:site}):null
  const wade=yard?shoreline(model):null
  const clear=yard?liftWebbedFeet(model):null
  const solveLegs=birdLegs(model)
  const steps=!groundBird&&model.anchors.digit?birdSteps(model,entry,site,path,a.phase):null
  const track=birdFlightTrack(a.key),rate=track?.wingbeatHz??entry.beat
  const canCoast=track?.soarCycles||['owl','gull','tern','swift','martin','swallow'].includes(entry.profile)
  const fold=contacts&&model.parts.find(q=>q.part==='mantle'),folded=new Matrix4()
  const gaze=new Quaternion(),aim=new Quaternion(),eye=new Vector3()
  const hip=new Vector3().fromArray(model.anchors.feet)
  const foot=model.foot,armL=getPart(model,'armL'),armR=getPart(model,'armR')
  const wrists=[getPart(model,'handL').pivot.clone().sub(armL.pivot),
    getPart(model,'handR').pivot.clone().sub(armR.pivot)]
  const talons=new Vector3(),tip=extremity(model)
  const thrust=entry.habitat==='wade'&&waderStrike(model,tip)
  const temp=new Matrix4(),spin=new Matrix4(),sc=new Vector3(),v=new Vector3()
  const transform=new Matrix4(),basis=makeFrame()
  const legs=entry.habitat==='ground'||entry.habitat==='perch'||entry.habitat==='wade'?makeBirdSupport(model,site):null
  const beak=new Vector3()
  const flyHunter=p.attack==='dive'
  const billHunter=flyHunter&&['kingfisher','common-tern','black-headed-gull','cormorant'].includes(a.key)
  const shoulder=new Vector3(...model.anchors.head).sub(hip)
  const billLength=hypot(tip.x,tip.y),neckLength=hypot(shoulder.x,shoulder.y)
  const billTilt=Math.atan2(tip.y,tip.x),neckTilt=Math.atan2(shoulder.y,shoulder.x)
  const perch=new Vector3()
  let unfold=0,last=-Infinity
  return function sample(input,base) {
    const t=input.seconds,age=t-a.since
    const terrestrial=groundBird||yard&&input.immersion<1
    const dt=max(0,min(0.25,t-last))
    const circling=p.aloft&&a.y>0.076&&!['sleep','watch','shelter'].includes(a.state)&&
      !(a.patch!=null&&a.state==='rest')
    const target=contacts?Number(contacts.flying(source,t)):young?0:circling||a.state==='dive'?1:a.state==='peck'||a.state==='eat'?0:a.wing
    unfold=last===-Infinity||dt>=0.18?target:clamp(target,unfold-6.72*dt,unfold+(contacts?11.8:7.61)*dt)
    last=t
    const open=unfold>0.035
    const grip=flyHunter&&(a.state==='carry'||a.state==='dive'||a.state==='recover')
    const strike=a.attack??a.recentStrike
    const load=grip&&!billHunter?smooth(0.125,0.419,t-(strike?.start??t))*(1-smooth(0.27,0.97,a.state==='dive'?0:age)):0
    const nearFloor=1-smooth(0.045,model.span*0.49,a.y)
    const exit=a.state==='carry'||a.state==='recover'||a.state==='flush'
    const flare=grip||exit?nearFloor:0
    const scrape=0.66*nearFloor
    // Keep beat phase continuous across the contact tick. The first
    // strong downstroke starts only after the talons have closed.
    const beat=rate*TAU,regular=t*beat+a.phase
    const contact=strike?strike.start+strike.duration:t
    const align=Math.PI/2-(contact+.109)*beat-a.phase
    // Keep a decaying phase offset even when the actor changes state
    // immediately after a miss. Resetting at the state boundary snaps
    // the primaries by up to half a turn.
    const sync=flyHunter&&strike?smooth(0,.248,t-strike.start)*(1-smooth(.294,1.016,t-contact)):0
    const armPhase=regular+Math.atan2(sin(align),cos(align))*sync
    const spearing=thrust&&strike?.style==='peck'&&t-strike.start<strike.duration+.675&&
      (a.state==='peck'||a.state==='eat'||a.state==='recover')
    const peck=a.state==='peck'?smooth(0.008,0.139,age):
      a.state==='eat'&&p.attack==='peck'?1-smooth(0.019,0.225,age):0
    wingControl.stroke=armPhase
    if(contacts) {
      // The raised wing starts its first downstroke at toe-off. Merge the
      // phase into the free-running beat during the flight.
      const {launch}=source
      if(launch&&t<launch.at+1.8) {
        const d=1.15-launch.at*beat-a.phase
        wingControl.stroke=max(t,launch.at)*beat+a.phase+Math.atan2(sin(d),cos(d))*(1-smooth(.5,1.8,t-launch.at))
      }
      wingControl.settle=unfold
    }
    wingControl.unfold=unfold
    wingControl.feeding=a.state==='peck'||a.state==='eat'||a.state==='feed'
    wingControl.walking=a.moving>.009||input.turning
    if(entry.profile==='pigeon')wingControl.walkAmount=smooth(.008,.22*entry.length,hypot(a.vx,a.vz))
    wingControl.clearance=1-nearFloor
    if(track?.launchHz&&model.anchors.webbed&&a.state==='flush'){
      // Brief climbing effort, then merge onto the free-running clock
      // before the end of the escape. Never reset phase on a state change.
      wingControl.stroke+=TAU*(track.launchHz-rate)*age*(1-smooth(.38,1.52,age))
    }
    wingControl.glide=a.state==='dive'?0.77*(1-nearFloor):a.state==='carry'?0.38*smooth(0.78,1.52,age):
      a.state==='pursue'&&flyHunter?0.76:
      canCoast&&!grip&&!exit?null:0
    wingControl.power=1+0.236*Number(exit)-0.57*nearFloor
    // The folded wing leaves the flank before it rises.
    const bark=contacts?contacts.closing(a,source,t):0
    if(contacts)wingControl.power*=smooth(0,.72,unfold)*(1-.81*bark)
    wingControl.lift=(scrape+0.059*flare)*(contacts?smooth(.1,.9,unfold):1)+.47*bark*unfold
    wingControl.nod=a.state==='sleep'?-0.51:a.state==='dive'?-0.25:a.state==='pursue'?-0.16:0
    if(terrestrial){
      const fleeing=a.state==='flush'&&!young
      wingControl.flush=fleeing&&open?1-smooth(.071,.469,age):0
      if(fleeing)wingControl.stroke=gamebirdLaunchStroke(t,rate,a.phase,a.since,.19,track?.launchHz)
      const moving=wingControl.walking
      input.gait=a.state==='dust-bathe'||a.state==='display'?a.state:
        peck||a.state==='feed'?'forage':moving?'walk':'alert'
      input.peck=peck||(a.state==='feed'?a.key==='domestic-pigeon'?pigeonDip(age):a.key==='duckling'?ducklingDip(age/1.82):groundBird?
        grainDip((age%2.24)/2.24):Math.pow(max(0,sin(age*8.15)),2):0)
      input.strideWeight=moving?1:0
    }
    const evaluate=open?flight:yard&&terrestrial?walk:rest
    const pose=evaluate(input)
    if(contacts&&open&&unfold<1) {
      // Hand the resting gaze over to the flight attitude and back.
      const from=rest(input).transforms.head,to=pose.transforms.head,k=smooth(0,1,unfold)
      gaze.setFromRotationMatrix(from).slerp(aim.setFromRotationMatrix(to),k)
      v.setFromMatrixPosition(from).lerp(eye.setFromMatrixPosition(to),k)
      to.makeRotationFromQuaternion(gaze).setPosition(v)
    }
    if(yard)pose.afloat=input.afloat
    if(terrestrial&&!open) {
      // The ground sampler already placed its toes and bill on the local
      // chart. Preserve its hip bob and neck solve in a living scene.
      sizePoint(pose.position,a,frame).addScaledVector(base.up,a.y)
      if(yard&&input.immersion>0)wade(pose,rest(input),input.immersion,base,frame,
        a.y+model.anchors.width[1]*.26*a.rigScale)
      if(yard&&input.immersion>0&&input.bed)clear?.(pose,input.bed,a.rigScale)
      if(yard&&input.immersion>0)solveLegs?.(pose.transforms,0,model.anchors.paddleTip?input.immersion:0)
      pose.scale=a.rigScale
      pose.grip??=new Vector3()
      beak.copy(tip).applyMatrix4(pose.transforms.head)
      offset(pose.grip,pose,beak.x*a.rigLength,beak.y*a.rigScale,beak.z*a.rigScale)
      return pose
    }
    pose.flight=unfold
    pose.uv.set(a.x,a.z)
    pose.scale=a.rigScale
    pose.bank=a.bank*unfold*(1-nearFloor)
    const pitch=(a.pitch+(open?pose.strokePitch??0:0))*(1-flare)
    pose.pitch=open?pitch+(billHunter&&grip?-0.626:0.128)*flare:yard?pose.pitch:0
    pose.position.copy(base.position).addScaledVector(base.up,a.y+
      (entry.habitat==='swim'&&!open?model.anchors.width[1]*.26:-foot)*a.rigScale)
    orient(pose,frame.up,frame.forward)
    const M=pose.transforms
    const walking=contacts&&!open&&!a.climb&&!source.hop&&!source.recentHop&&hypot(a.vx,a.vz)>.012
    if(open&&unfold<0.999) {
      // The wrist follows the moved upper arm. Sweep the primaries back
      // along the flanks during the final fraction of a landing.
      for(let j=0;j<2;j++) {
        const tag=j?'R':'L',s=j?1:-1
        const arm=M['arm'+tag],hand=M['hand'+tag]
        const close=1-smooth(0,1,unfold),w=1-close
        const hinge=getPart(model,'arm'+tag).pivot
        arm.multiply(temp.makeRotationY(-s*close*1.308)).scale(sc.set(1,1,0.18+0.82*w))
        arm.setPosition(hinge)
        v.copy(wrists[j]).applyMatrix4(arm)
        hand.multiply(temp.makeRotationY(-s*close*1.484)).scale(sc.set(1,1,0.21+0.79*w)).setPosition(v)
      }
    }
    if(steps&&M.feet&&!open&&(!contacts||walking)) {
      const plant=legs&&a.y<.01&&a.rigScale>.99
      steps(pose,t,plant,input.pathDistance,hypot(a.vx,a.vz)/a.rigLength,input.heading)
      if(plant)legs(pose,t,base)
    }else if(M.feet&&!model.anchors.webbed) {
      const dist=a.distance/max(0.027,entry.length*0.372)
      const walk=clamp(a.moving/max(0.079,p.speed))*Number(!open)
      const spread=grip&&!billHunter?(a.state==='dive'?smooth(0.023,0.286,age):1-0.58*smooth(0.14,0.72,age)):0
      for(let j=0;j<2;j++) {
        const footstep=TAU*dist+j*Math.PI
        const gesture=walk*0.426*cos(footstep)
        const lift=walk*max(0,sin(footstep))*0.24
        const pull=grip&&a.state==='carry'?0.64*smooth(0.269,0.79,age):1.31
        const ang=open?(-pull*(1-spread)+0.287*spread)*unfold:gesture
        const shape=open?1:(1-lift)/max(0.4,cos(ang))
        M.feet[j].makeRotationZ(ang).scale(sc.set(1,shape,1))
          .setPosition(hip.x,hip.y,(j?1:-1)*model.anchors.width[0]*(0.35-0.174*spread))
        if(open&&a.state!=='carry')foldDigits(M.feet[j],model.anchors,ang,unfold*(1-spread))
      }
      if(!open&&legs&&a.y<0.01&&a.rigScale>0.99) legs(pose,t,base)
    }
    if(contacts&&M.feet&&!contacts.trunk(pose,a,source,t))contacts.ground(pose,base,a,source,t,open,unfold,!!walking)
    if(!open&&M.mantle&&entry.habitat!=='swim') M.mantle.makeTranslation(getPart(model,'mantle').pivot)
    // The folded wing shrinks into the shoulder while the arm grows out of it.
    if(open&&contacts&&unfold<.48&&fold) {
      const k=1-smooth(.12,.48,unfold)
      M.mantle=folded.makeScale(k,k,k).setPosition(fold.pivot)
    }
    if(thrust)pose.neckSkin=null
    if(thrust&&!open&&a.state==='pursue'){
      thrust(pose,0,.521,0,0,min(age,.29))
    }else if(spearing&&!open){
      const inWater=strike.billY<0
      const depth=inWater?(input.waterLevel+strike.billY)/a.rigScale:.003
      thrust(pose,t-strike.start,strike.reach/a.rigLength,depth,strike.angle-a.heading,strike.watch)
    }else if(peck>0&&!thrust) {
      // Solve a two-link triangle from the hip through the head to the
      // target. The bill reaches the worm while both toes stay planted.
      const dx=(strike?.reach??p.reach)/a.rigScale-hip.x,dy=foot-hip.y+0.002
      const radius=clamp(hypot(dx,dy),abs(neckLength-billLength)+.0001,neckLength+billLength-.0001)
      const cosine=(radius*radius+neckLength**2-billLength**2)/(2*radius*neckLength)
      const tilt=Math.atan2(dy,dx)+Math.acos(clamp(cosine,-1,1))
      const dip=(tilt-neckTilt)*peck
      transform.makeTranslation(hip.x,hip.y,0).multiply(spin.makeRotationZ(dip))
        .multiply(temp.makeTranslation(-hip.x,-hip.y,0))
      if(!M.body) M.body=new Matrix4()
      M.body.copy(transform)
      for(const key of ['tail','mantle','neck']) M[key]?.premultiply(transform)
      const pivot=v.copy(shoulder).add(hip).applyMatrix4(transform)
      const angle=Math.atan2(dy-neckLength*sin(tilt),dx-neckLength*cos(tilt))-billTilt
      M.head.makeRotationZ(angle*peck).setPosition(pivot)
    } else if(!open&&!yard&&M.body) M.body.identity()
    if(flyHunter&&!billHunter&&M.feet) {
      talons.set(0,foot-hip.y,0).applyMatrix4(M.feet[0])
      talons.z=0
      beak.copy(talons)
    } else beak.copy(tip).applyMatrix4(M.head)
    orient(basis,pose.up,pose.forward,pose.bank,pose.pitch)
    basis.position.copy(pose.position)
    pose.grip??=new Vector3()
    offset(pose.grip,basis,beak.x*a.rigLength,beak.y*a.rigScale,beak.z*a.rigScale)
    if(load>0) {
      const other=world.get(a.target??a.carry)
      const height=other?clamp(world.profiles[other.key].reach*.88,.012,.046):.004
      // The ground reference is the sole. Load the top of the prey,
      // then ease the foot constraint out during the first wingbeats.
      const gap=perch.subVectors(pose.grip,base.position).dot(base.up)-a.y
      const shift=(height-gap)*load
      pose.position.addScaledVector(base.up,shift)
      pose.grip.addScaledVector(base.up,shift)
    }
    if(M.feet&&!model.anchors.webbed)solveLegs?.(M)
    return pose
  }
}


export function makeWildlifePose({world,actor,model,ground=flat,water=ground}={}) {
  if(!world?.profiles?.[model?.key]||actor?.key!==model.key) throw new TypeError('Expected a matching regional animal and actor')
  const key=actor.key,entry=animalSpecies[key],p=world.profiles[key]
  // A sculpt may have a longer spine than the standard mesh. Match its
  // proportions only around the change of model, including the stride and
  // planted contact frame. Keep the simulation and its colliders unchanged.
  const length=model.anchors?.maturityLength
  const gait=entry.kind==='bird'&&model.anchors?.digit&&model.anchors.hock?birdGait(key,p):null
  const a=gait||length>0&&(p.juvenile||actor.grewFrom)?Object.create(actor):actor
  const chart=p.water?water:ground
  const {motion}=entry
  const small=entry.pack==='mammals'
  const tracked=small||['hoof','stride','prowl','amble','bound','paddle'].includes(motion)
  const shoreBird=yardSwimmers.has(key)
  const wader=entry.habitat==='wade'
  const prints=entry.kind==='bird'&&!!model.anchors?.digit&&!gamebirdKeys.has(key)&&entry.habitat!=='swim'
  const groundStride=tracked||shoreBird||gamebirdKeys.has(key)||prints
  const benthic=key==='shore-crab'||key==='common-starfish'
  const native=tracked||benthic||['reptiles','gastropods'].includes(entry.pack)
  const aquatic=motion==='paddle'||key==='otter'
  const base=makeFrame(),frame=makeFrame(),axis=new Vector3()
  const mouth=new Vector3(),tip=entry.motion==='hop'?extremity(model):null
  const climbing=p.climb?climbingSurface(ground,world,a):null
  let attack=null,now=0,climb=null,heading=0
  // Local linear continuation is used for swing placement. During a
  // committed leap keep both launch and landing stations fixed.
  function path(t,out) {
    if(attack?.style==='snap'||attack?.style==='bite'||a.captor!=null)return out.set(a.x,a.z)
    if(attack?.style==='pounce') {
      const transfer=clamp((t-attack.start-attack.windup)/attack.effort)
      return out.set(attack.x+(attack.tx-attack.x)*transfer,attack.z+(attack.tz-attack.z)*transfer)
    }
    const dt=(t-now)/a.rigLength
    if(climb)return out.set(a.climbTravel+dt*a.climbSpeed,0)
    if(groundStride) {
      // A collision can push the root sideways or briefly backwards. Its
      // velocity alone must never flip the skeleton by half a turn.
      const turn=clamp(a.turnRate*(t-now),-.817,.817),h=a.heading+.5*turn
      const length=dt*hypot(a.vx,a.vz)*(1-turn*turn/24)
      return out.set(a.x+length*cos(h),a.z+length*sin(h))
    }
    return out.set(a.x+dt*a.vx,a.z+dt*a.vz)
  }
  // Keep the original mid-stance station while the actor brakes or
  // changes direction. Each rig remembers only four contacts. Work in map
  // coordinates so contacts follow a deforming ground and survive growth.
  const stations=tracked||prints?Array.from({length:prints?2:4},()=>({stamp:-Infinity})):null
  if(stations)path.stance=(i,u,duty,t)=>{
    const foot=stations[i],span=now-foot.stamp,dt=t-now
    // The carrier owns the trajectory now. A carried actor's stride
    // phase stops advancing, so a held print would never be released.
    if(a.captor!=null){foot.stamp=-Infinity;foot.hold=false;return}
    const fresh=span<0||span>.112||u<foot.u-.25||foot.gait!==input.gait
    if(fresh) {
      // A late sample in swing has no old footprint to reconstruct. Use
      // the normal unpinned route until we see an actual touchdown.
      foot.hold=u<=duty
      if(foot.hold) {
        const turn=clamp(a.turnRate*dt,-.73,.73),h=a.heading+.5*turn
        const reach=dt*hypot(a.vx,a.vz)*(1-turn*turn/24)
        foot.px=a.x+reach*cos(h)
        foot.pz=a.z+reach*sin(h)
        foot.yaw=a.heading+turn
      }
    }
    foot.u=u;foot.stamp=now;foot.gait=input.gait
    if(!foot.hold)return
    foot.heading=foot.yaw
    if(u>duty){
      // A late acceleration can leave the old station beyond the reach of
      // the leg. Fade that history out as soon as the toe has rolled off.
      const k=smooth(duty,duty+.58*(1-duty),u)
      if(k===1)return
      const turn=clamp(a.turnRate*dt,-.817,.817),h=a.heading+.5*turn
      const reach=dt*hypot(a.vx,a.vz)*(1-turn*turn/24)
      const angle=a.heading+(abs(a.turnRate*dt)>.817?.5:1)*turn-foot.yaw
      foot.heading+=k*Math.atan2(sin(angle),cos(angle))
      foot.x=foot.px+k*(a.x+reach*cos(h)-foot.px)
      foot.z=foot.pz+k*(a.z+reach*sin(h)-foot.pz)
    }else{foot.x=foot.px;foot.z=foot.pz}
    const dx=foot.x-a.x,dz=foot.z-a.z,c=cos(a.heading),s=sin(a.heading)
    const adjust=(dx*c+dz*s)*(1/a.rigLength-1/a.rigScale)
    foot.x=a.x+dx/a.rigScale+c*adjust
    foot.z=a.z+dz/a.rigScale+s*adjust
    return foot
  }
  const resize=p.juvenile||a.grewFrom||a.rigScale!==1
  const rigGround=climbing??ground
  const supportGround=resize?fittedSurface(rigGround,a,frame):rigGround
  const opts={model,ground:native?supportGround:flat,water:aquatic?water:flat,perchSurface:flat,
    flower:()=>flat.frame,perch:()=>flat.frame,home:flat.frame,phase:a.phase}
  if(native||entry.kind==='fish'||entry.pack==='twilight'||entry.pack==='coast') opts.path=path
  const trunk=gait?.climb?{climb:null,captor:null}:null,bark=trunk&&climbingSurface(ground,world,trunk)
  const contacts=gait?makeBirdContacts({model,gait,sample:(at,t,out)=>sampleSurface(chart,p,at,t,out),
    bark:(route,u,v,t,out)=>{trunk.climb=route;return bark.sample(u,v,t,out)}}):null
  const bird=entry.kind==='bird'?birdRig(model,a,chart===ground||shoreBird?supportGround:chart,frame,path,world,contacts,actor):null
  const evaluate=bird?null:makeAnimalMotion(opts)
  const input={seconds:0,wind:new Vector3(),season:'summer',weather:'sun',hour:14}
  const lookBase=makeFrame(),matrix=new Matrix4()
  const support=makeFrame()
  const latch=new Vector3()
  // The field samplers return world-space feet. A chart controlled by a
  // wildlife actor needs its own tripod contacts, including when inverted.
  // Ashore a paddler steps with its distance over ground, in the water with
  // the simulation's clock. Adding the increments keeps the phase whole when
  // the stride length or the element changes.
  let stride,swum,walked
  function paddlePhase(a,afloat,length) {
    if(stride===undefined||a.distance<walked)stride=afloat?a.stridePhase:a.phase/TAU+a.distance/a.rigLength/length
    else stride+=afloat?a.stridePhase-swum:(a.distance-walked)/a.rigLength/length
    swum=a.stridePhase
    walked=a.distance
    return stride
  }
  function insectFeet(pose,pace) {
    const stride=model.span*.346,weight=smooth(.00024,p.speed*.58,pace)
    const damp=p.submerged||p.water
    const c=cos(a.heading),s=sin(a.heading)
    for(let i=0;i<pose.feet.length;i++) {
      const f=pose.feet[i],phase=a.distance/stride+a.phase/TAU+.5*f.tripod
      const u=phase-Math.floor(phase),swing=smooth(.62,1,u)
      const shift=stride*(.31-u+swing)*weight
      const x=f.x+shift,z=f.z
      chart.sample(a.x+c*x-s*z,a.z+s*x+c*z,now,support)
      f.planted=!damp&&(weight<.01||u<=.62)
      f.lift=model.span*.046*weight*sin(Math.PI*swing)
      f.position.copy(support.position).addScaledVector(support.up,a.y+f.lift+(damp?(f.y??0):0))
      f.up.copy(support.up)
    }
  }
  // A hover feeder stays airborne with its proboscis on the blossom.
  // A bee or butterfly puts its feet down, then opens the wings before
  // departure. Rebuild the contact after culling or a previous visit.
  const visitor=entry.kind==='insect'&&p.air&&p.food?.includes('flower')
  const moth=key==='hawk-moth',hover=key==='hoverfly'
  const bee=key==='bumblebee'||key==='honeybee'||key==='red-mason-bee'
  const winged=motion==='flutter'
  const contact=visitor&&(moth?model.anchors.proboscis:model.anchors.landing)
  const flowerContact=contact?new Vector3():null
  function visitFlower(pose,age,seconds){
    const patch=a.patch==null?null:world.getPatch(a.patch)
    const dock=patch?.kind==='flower'&&(a.state==='feed'||a.state==='forage')
    const feeding=dock&&a.state==='feed',takeoff=seconds-(a.flowerOffAt??-Infinity)
    const lift=smooth(0,.274,takeoff)
    const approach=dock?(feeding?1:1-smooth(.008,.113,hypot(a.x-patch.x,a.z-patch.z,a.y-patch.y))):0
    const weight=max(approach,1-lift)
    if(contact&&weight){
      pose.contact=flowerContact.fromArray(contact).multiplyScalar(weight*a.rigScale)
      pose.position.addScaledVector(base.up,model.foot*weight*a.rigScale)
    }else pose.contact=null
    if(hover||moth){
      pose.flight=max(pose.flight,weight)
      if(hover){
        pose.position.addScaledVector(base.up,weight*(.023+model.foot+.00079*sin(seconds*7)))
          .addScaledVector(frame.forward,-.009*weight)
      }else if(weight){
        axis.copy(frame.forward).addScaledVector(frame.across,-weight*mothAim(seconds/1.28+a.phase/TAU))
        orient(pose,base.up,axis)
        pose.pitch+=weight*(-.276+.039*sin(4.5*seconds)-pose.pitch)
      }
      return
    }
    const settled=feeding?smooth(0,.163,age):0
    if(feeding)pose.flight=1-settled
    else if(takeoff<.23)pose.flight=smooth(0,.108,takeoff)
    else if(dock)pose.flight=1
    if(bee||winged){
      const quiet=feeding?settled:1-lift
      pose.pitch*=1-quiet
      pose.bank*=1-quiet
      if(bee&&takeoff>=0&&takeoff<.375&&!feeding)pose.pitch+=.53*beePitch(takeoff/.375)
      if(pose.stroke){
        const relax=feeding?age:0
        const rest=key==='common-blue'?blueFold((relax%1.43)/1.43):winged?.74:.135
        pose.wingAngle=rest+(winged?.39-rest:.09-rest)*pose.flight
        pose.wingSweep=pose.flight*(winged?.093:.246)
        pose.probe=settled
      }
    }
  }
  const predator=motion==='stride'
  const transition=model.anchors.skin&&tracked?gaitTransition(model,motion,a):null
  return function sample(seconds=world.time) {
    now=seconds
    if(gait)contacts.locate(a,actor,seconds)
    else if(a!==actor){
      const blend=p.juvenile?smooth(.32,1,a.age):1-smooth(1,1.47,a.age)
      a.rigLength=actor.rigLength*(1+blend*(length-1))
    }
    const age=seconds-a.since
    climb=bird?null:activeClimb(a)
    heading=climb?a.climbYaw:a.heading
    const speed=(climb?abs(a.climbSpeed):hypot(a.vx,a.vz))/a.rigLength
    const pace=hypot(speed,a.turnRate*(climb?p.reach*.64:pivotRadius(p)))
    if(climb)climbing.sample(a.climbTravel,0,seconds,base)
    else sampleSurface(chart,p,a,seconds,base)
    // A shore species can use both charts. Comparing along the local
    // normal also works on the far side of a planet. In shallow water
    // the ground still supports the feet, even when the actor is eating.
    if(wader){
      input.waterLevel=0
      if(ground!==water&&(a.state==='peck'||a.recentStrike?.billY<0&&age<.7)){
        water.sample(a.x,a.z,seconds,support)
        input.waterLevel=clamp(axis.subVectors(support.position,base.position).dot(base.up),0,-model.foot*.71)
      }
    }
    let afloat=shoreBird&&ground===water
    let diveDepth=0
    if(aquatic||shoreBird) {
      if(shoreBird)input.immersion=1
      if(ground!==water){
        ground.sample(a.x,a.z,seconds,support)
        const depth=axis.subVectors(base.position,support.position).dot(base.up)
        const draft=shoreBird?(-model.foot-model.anchors.width[1]*.26):-model.foot*(key==='otter'?1.21:1.116)
        afloat=depth>draft*a.rigScale
        if(key==='otter'&&afloat)diveDepth=clamp(-a.y,0,max(0,depth+1.54*model.foot*a.rigScale))
        if(shoreBird){
          const level=depth/max(.0001,draft*a.rigScale)
          // A separate ankle needs room for a half-turn, not just
          // enough depth to float the trunk.
          input.immersion=model.anchors.paddleTip?smooth(.64,1.76,level):smooth(.68,1.42,level)
          input.bed=support
        }
        if(shoreBird?!input.immersion:!afloat)sampleSurface(ground,p,a,seconds,base)
      }
      input.afloat=afloat
    }
    axis.copy(base.forward).multiplyScalar(cos(heading)).addScaledVector(base.across,sin(heading))
    orient(frame,base.up,axis)
    frame.position.copy(base.position)
    input.seconds=seconds
    input.actionTime=max(0,age)
    input.actionRemaining=undefined
    if(a.state==='roll'||a.state==='wallow'||a.state==='dust-bathe'){
      const dust=a.state==='dust-bathe',duration=a.until-a.since
      if(duration<(dust?11.999:15.999)){
        const left=max(0,a.until-seconds)
        if(duration<=(dust?4.25:5.43))input.actionTime=min(input.actionTime,left)
        else input.actionRemaining=left
      }
    }
    input.heading=heading
    input.pathDistance=a.distance/a.rigLength
    if(groundStride) {
      input.turning=abs(a.turnRate)*pivotRadius(p)>.011
      const length=strideLength(key,p,a.state,climb?p.speed:speed,afloat)
      input.stridePhase=aquatic?paddlePhase(a,afloat,length):a.stridePhase
      input.strideSeconds=pace>.005?clamp(length/pace,small||key==='house-mouse'?.064:.132,2.4):undefined
    }
    if(entry.motion==='signal'||entry.motion==='glimmer'){
      const site=world[liveSite]?.()??world.site
      input.hour=site.hour
      input.sunrise=site.sunrise
      input.sunset=site.sunset
      input.weather=site.weather
      input.artificialLight=site.artificialLight||!a.active
    }
    if(key==='earthworm')input.suspension=a.captor!=null&&
      world.profiles[world.get(a.captor)?.key]?.attack==='peck'?smooth(.06,.206,age):0
    if(entry.motion==='signal')input.wingOpen=clamp(max(a.y>0.035?1:0,a.wing))
    if(entry.motion==='hawking'||entry.motion==='signal') {
      input.bank=a.bank
      input.pitch=a.pitch
    }
    if(entry.kind==='reptile') input.bite=a.state==='snap'?smooth(-.004,.114,age):
      a.state==='eat'?1-smooth(.047,.39,age):0
    input.alarm=a.state==='withdraw'||a.state==='freeze'?1:a.alert*0.56
    if(entry.pack==='gastropods'){
      // An animal can be startled again halfway through emerging.
      // Evaluate both phases from event times, including after culling.
      const open=key==='roman-snail'?7.6:4.29
      if(a.state==='withdraw'){
        const from=a.previousCalmAt>0?1-clamp((a.since-a.previousCalmAt)/open):0
        input.alarm=from+(1-from)*clamp(age/(key==='roman-snail'?.776:2.28))
      }else input.alarm=a.calmAt>0?1-clamp((seconds-a.calmAt)/open):0
    }
    const strike=a.attack??a.recentStrike
    attack=strike&&seconds-strike.start<strike.duration+(key==='red-fox'?.573:.239)?strike:null
    const feeding=a.state==='eat'||a.state==='feed'||a.state==='bite'
    const sleeping=a.state==='sleep'||a.state==='rest'
    const watching=a.state==='freeze'||a.alert>.41
    const moving=pace>max(.004,p.speed*.047)
    if(tracked){
      input.gait=moving?travelGait(key,p,a.state,speed,afloat):'idle'
      input.strideWeight=smooth(.001,p.speed*.337,pace)
      if(p.climb) {
        input.onTrunk=climb
        input.climbing=climb?smooth(-climb.lead*.82,climb.lead*.62,a.climbTravel):0
        input.climbCorner=climb?smooth(-climb.lead,-climb.lead*.35,a.climbTravel)*
          (1-smooth(climb.lead*.56,climb.lead*1.41,a.climbTravel)):0
      }
      if(climb) {
        input.gait=motion==='bound'?'bound':'walk'
        input.strideWeight*=.72
      }else if(aquatic) {
        if(feeding) input.gait='forage'
        else if(!moving&&watching)input.gait='alert'
        else if(!moving&&sleeping&&!afloat&&key==='otter')input.gait='rest'
        if(!moving)input.strideWeight=0
        input.lookDown=feeding?smooth(-.04,.146,age)*(afloat?.46:.934):undefined
        if(key==='otter'){
          const strike=afloat&&a.state==='bite',hold=afloat&&a.state==='eat'&&a.carry!=null
          const u=strike?clamp(age/(a.attack?.duration??.19)):0
          input.submerged=clamp(diveDepth/(-model.foot*.967*a.rigScale))
          input.feedingFish=hold&&world.get(a.carry)?.key==='roach'
          input.bite=strike?smooth(.012,.471,u)*(1-.61*smooth(.691,1,u)):
            hold?.39*(1-smooth(.242,.729,age)):0
          input.jawAim=strike?smooth(.002,.501,u):hold?1-smooth(.323,.784,age):0
          if(strike||hold){
            input.gait='swim'
            input.lookDown=0
            input.lookYaw=0
          }else input.lookYaw=undefined
        }
      } else if(motion==='hoof') {
        input.suckle=0
        if(a.state==='suckle'&&a.milkPoint){
          const point=a.milkPoint
          ground.point(point.x,point.z,seconds,latch)
          latch.sub(base.position).addScaledVector(base.up,point.y)
          const x=latch.dot(frame.forward)/a.rigLength
          const y=latch.dot(frame.up)/a.rigScale
          const z=latch.dot(frame.across)/a.rigScale
          input.milkPoint=latch.set(x,y,z)
          input.suckle=smooth(.03,.61,age)*smooth(0,.61,a.until-seconds)
        }
        if(['roll','wallow','ruminate'].includes(a.state))input.gait=a.state
        else if(feeding) input.gait=p.family==='pig'?'root':'graze'
        else if(!moving&&watching)input.gait='alert'
        else if(sleeping){
          input.gait='rest'
          if(a.state==='sleep')input.actionRemaining=a.active?max(0,a.until-seconds):Infinity
        }
      } else if(key==='hedgehog') {
        if(watching||a.state==='withdraw')input.gait='curl'
        else if(feeding)input.gait='forage'
        input.lookDown=a.state==='eat'?1.06+.069*sin(17.2*seconds):a.state==='bite'?smooth(0,.098,age):undefined
        input.lookYaw=attack||a.state==='eat'?0:undefined
      } else if(key==='european-mole'&&a.state==='burrow')input.gait='dig'
      else if(!predator) {
        if(feeding) input.gait='forage'
        else if(!moving&&watching)input.gait='alert'
        else if(sleeping&&motion==='prowl')input.gait='rest'
      }
    }
    if(predator) {
      if(attack?.style==='pounce') input.gait='jump'
      else if(a.state==='herd'||a.state==='stalk')input.gait=a.state
      else if(a.state==='bark')input.gait='bark'
      else if(a.state==='sleep') input.gait='sleep'
      else if(a.state==='rest'&&a.hunger<.63)input.gait='sit'
      if(!a.active&&input.gait==='sleep')input.actionRemaining=Infinity
      else if(a.active&&(input.gait==='sit'||input.gait==='sleep')&&a.until>a.since)
        input.actionRemaining=max(0,a.until-seconds)
      input.actionStyle=attack?.style
      input.sniff=a.state==='forage'?smooth(0,.29,age):0
      input.bite=a.state==='eat'?0.49+0.49*sin(14*seconds):0
      input.lookDown=a.state==='eat'||a.state==='feed'?smooth(-.038,0.168,age)*(.946+.048*sin(seconds*11)):a.state==='stalk'||a.state==='herd'?.215:0
      input.lookYaw=a.state==='eat'||a.state==='stalk'||attack?0.026*sin(3.21*seconds):undefined
      input.jumpSeconds=attack?.effort
      if(attack) input.jumpPhase=(now-attack.start-attack.windup)/attack.effort
      else input.jumpPhase=undefined
    }
    if(entry.motion==='hop') {
      const hop=a.hop??a.recentHop
      input.hopPhase=hop?(now-hop.at)/hop.duration:-.74
      input.hopDistance=hop?hypot(hop.tx-hop.x,hop.tz-hop.z)/a.rigLength:0
      input.hopRise=hop?max(0,a.y-hop.y-(hop.ty-hop.y)*clamp(input.hopPhase))/a.rigScale:0
    }
    if(a.captor!=null&&tracked){
      input.gait='idle'
      input.strideWeight=0
      input.afloat=false
    }
    transition?.begin(input)
    const pose=bird?bird(input,base):evaluate(input)
    if(!pose) return null
    if(!bird) {
      if(entry.motion==='hop')pose.rise=a.y
      const burrow=a.state==='burrow'?smooth(0,0.47,age)*model.span*0.089:0
      if(!native) {
        orient(pose,frame.up,frame.forward)
        let height=a.y-burrow-(p.submerged?0:model.foot*a.rigScale)
        if(model.anchors.aquatic&&p.submerged){
          const margin=model.span*.55*max(a.rigScale,a.rigLength)
          height=min(height,-margin)
          if(ground!==water){
            ground.sample(a.x,a.z,seconds,support)
            const depth=axis.subVectors(base.position,support.position).dot(base.up)
            if(depth<2*margin)return null
            height=max(height,margin-depth)
          }
        }
        pose.position.copy(base.position).addScaledVector(base.up,height)
        if(pose.feet?.length&&entry.kind==='insect') {
          pose.contact=null
          insectFeet(pose,pace)
        }
        if(entry.kind==='insect'&&p.air) {
          pose.flight=clamp(max(a.y>0.035&&a.state!=='feed'?1:0,a.wing))
          if(visitor)visitFlower(pose,age,seconds)
          else pose.contact=null
        }
      } else {
        // The swim rig has already lowered its torso during the kick.
        // Only add depth beyond that drop, up to the local bed.
        const height=climb||predator&&attack?.style==='pounce'?0:key==='otter'&&a.y<0?
          -diveDepth-model.foot*.967*a.rigScale*input.submerged:a.y
        if(resize) {
          sizePoint(pose.position,a,frame)
          if(pose.paws)for(const paw of pose.paws) {
            sizePoint(paw.position,a,frame)
            if(paw.toe)sizePoint(paw.toe,a,frame)
          }
        }
        pose.position.addScaledVector(base.up,height-burrow)
        if(!climb&&!benthic&&pace<0.003&&entry.pack!=='reptiles') orient(pose,frame.up,frame.forward)
      }
      if(aquatic)pose.afloat=afloat
      transition?.end(pose,base)
      if(tracked&&model.anchors.nose) {
        mouth.fromArray(model.anchors.nose)
        if(predator) {
          const s=model.anchors.scale
          mouth.x-=.009*s
          mouth.y-=.014*s
        }else if(motion==='bound'||key==='hedgehog')mouth.y-=.012*model.anchors.scale
        if(key==='otter'&&model.anchors.lip){
          mouth.fromArray(model.anchors.lip)
          axis.copy(mouth).applyMatrix4(pose.skin[9])
          mouth.applyMatrix4(pose.skin[4]).lerp(axis,.5)
          if(pose.meal)mouth.lerp(pose.meal.grip,pose.meal.transfer)
        }else mouth.applyMatrix4(pose.skin[9]??pose.skin[4])
      } else if(key==='harbour-seal'){
        mouth.fromArray(model.anchors.nose).applyMatrix4(pose.skin[4])
      } else if(entry.kind==='reptile') {
        mouth.fromArray(model.anchors.snout).applyMatrix4(pose.skin[model.anchors.headBone])

      } else if(tip&&pose.transforms?.head) {
        if(a.state==='tongue') pose.transforms.head.multiply(matrix.makeRotationZ(0.12))
        mouth.copy(tip).applyMatrix4(pose.transforms.head)
      } else mouth.set(min(p.reach,0.4*model.span),0,0)
      orient(lookBase,pose.up,pose.forward,pose.bank,pose.pitch)
      lookBase.position.copy(pose.position)
      pose.grip??=new Vector3()
      offset(pose.grip,lookBase,mouth.x*a.rigLength,mouth.y*a.rigScale,mouth.z*a.rigScale)
    }
    pose.scale=a.rigScale
    pose.aspect=a.rigLength/a.rigScale
    if(a.state==='nurse')pose.action='Nursing'
    if(a.state==='suckle')pose.action='Suckling'
    if(a.state==='seek-milk')pose.action='Approaching mother'
    pose.visible=!a.hidden&&!a.removed
    pose.state=a.state
    pose.seconds=seconds
    if(a.captor!=null) {
      const carrier=world.get(a.captor)
      if(carrier&&smallPrey(a.key)) {
        const hang=smooth(0,0.26,seconds-a.since)
        suspendSmall(pose,model,hang,.214*sin(9*age)*hang)
      }
    }
    return pose
  }
}


// An optional batched Three.js layer. Loading, world time and budgets stay
// with the host. A missing pack is reported, not synchronously fetched.
export function makeWildlifeLayer({parent,world,models,ground=flat,water=ground,batchFar=true,castShadow=false}={}) {
  if(!parent?.isObject3D||!world?.actors||!(models instanceof Map)) throw new TypeError('Expected a scene, wildlife world and loaded models')
  const root=new Group()
  root.name='Wildlife'
  parent.add(root)
  const rigs=new Map(),groups=new Map(),poses=new Map(),requested=new Map(),missing=new Set(),counts=new Map()
  const visual={},chartPoint=makeFrame(),grasp=new Vector3()
  const origin=new Vector3(),anchor=new Vector3(),point=new Vector3(),norm=new Vector3(),direction=new Vector3(),base=makeFrame()
  const stats={visible:0,near:0,close:0,far:0,calls:0,triangles:0,culled:0,sampled:0,missing:0}
  const keys=['visible','near','close','far','calls','triangles','culled']
  const q=new Quaternion(),size=new Vector3(),matrix=new Matrix4(),inverse=new Matrix4()
  let disposed=false,tongues
  function line(a,b,f,n) {
    if(!tongues) {
      tongues=new InstancedMesh(new CylinderGeometry(0.00094,0.0014,1,6),
        new MeshStandardMaterial({color:0xbe6462,roughness:0.47}),64)
      tongues.name='Frog tongues'
      tongues.frustumCulled=false
      root.add(tongues)
    }
    direction.subVectors(b,a)
    const length=direction.length()*f
    if(length<0.0001||n>=64) return n
    direction.normalize()
    point.copy(a).addScaledVector(direction,length*0.5)
    matrix.compose(point,q.setFromUnitVectors(Up,direction),size.set(1,length,1))
    tongues.setMatrixAt(n,matrix.premultiply(inverse))
    return n+1
  }
  function update(view=null,seconds=world.elapsed) {
    if(disposed) throw new Error('Disposed wildlife layer')
    for(const k of keys) stats[k]=0
    stats.sampled=stats.missing=0
    poses.clear();requested.clear();missing.clear()
    counts.clear()
    const time=max(0,seconds-1/30)
    for(const [id,rig] of rigs) {
      if(world.get(id)!==rig.actor||models.get(rig.actor.key)!==rig.model) rigs.delete(id)
    }
    for(const a of world.actors) {
      if(a.hidden||a.removed) continue
      const model=models.get(a.key)
      if(!model){missing.add(a.key);stats.missing++;continue}
      const rule=world.profiles[a.key],chart=rule.water?water:ground
      world.interpolate(a.id,visual,seconds)
      // Reject ground animals with one height lookup. Allow for any slope
      // by expanding the sphere from the contact point to the model centre.
      let radius=model.radius*1.52*max(1,a.rigLength,a.rigScale)
      if(view&&chart.point&&visual.y===0) {
        chart.point(visual.x,visual.z,time,origin)
        radius+=abs(model.foot)
        anchor.copy(origin)
      } else {
        sampleSurface(chart,rule,visual,time,base)
        origin.copy(base.position).addScaledVector(base.up,visual.y-model.foot)
        anchor.copy(base.position).addScaledVector(base.up,visual.y)
      }
      if(view&&!view.visible(origin,radius)) {stats.culled++;continue}
      let rig=rigs.get(a.id)
      if(!rig||rig.model!==model) {
        const display=Object.create(a)
        rig={actor:a,model,display,sample:makeWildlifePose({world,actor:display,ground,water,model}),next:-Infinity,
          state:null,pose:null,center:anchor.clone()}
        rigs.set(a.id,rig)
      }
      const distance=view?view.eye.distanceTo(origin)/(model.span*a.rigLength):0
      const moving=a.carry!=null||a.captor!=null||a.attack||a.hop||a.alarm!=null||activeClimb(a)
      const interval=moving||distance<14?0:distance<37?1/15:distance<82?1/8:1/4
      if(!rig.pose||a.state!==rig.state||seconds+1e-8>=rig.next||seconds<rig.at||!interval) {
        Object.assign(rig.display,visual)
        rig.pose=rig.sample(time)
        rig.next=seconds+interval
        rig.at=seconds
        rig.state=a.state
        rig.center.copy(anchor)
        stats.sampled++
      } else {
        norm.subVectors(anchor,rig.center)
        rig.pose.position.add(norm)
        rig.pose.grip?.add(norm)
        if(rig.pose.feet)for(const foot of rig.pose.feet)foot.position.add(norm)
        if(rig.pose.paws)for(const paw of rig.pose.paws){paw.position.add(norm);paw.toe?.add(norm)}
        rig.center.copy(anchor)
      }
      if(!rig.pose?.visible) continue
      poses.set(a.id,rig.pose)
      counts.set(a.key,(counts.get(a.key)??0)+1)
    }
    root.updateWorldMatrix(true,false)
    inverse.copy(root.matrixWorld).invert()
    let n=0
    for(const [id,pose] of poses) {
      const a=world.get(id)
      if(a.captor!=null) {
        const owner=poses.get(a.captor)
        if(owner?.grip) {
          const age=time-a.since,settle=smooth(0,0.246,age)
          const host=world.get(a.captor),profile=world.profiles[host.key]
          const leap=profile.attack==='pounce',tongue=profile.attack==='tongue'
          const hanging=profile.attack==='peck'&&a.key==='earthworm'
          const grab=tongue?smooth(-.037,.078,age):leap?smooth(.036,.32,age):smooth(-.026,.091,age)
          const pickup=a.pickup
          const fish=world.profiles[a.key].submerged
          const catchAtBill=fish&&profile.attack==='peck'
          const meal=fish&&owner.meal
          const floor=fish?0:models.get(a.key).foot*a.rigScale
          if(pickup) {
            const chart=world.profiles[a.key].water?water:ground
            chart.sample(pickup.x,pickup.z,time,chartPoint)
            grasp.copy(chartPoint.position).addScaledVector(chartPoint.up,pickup.y-floor)
            direction.copy(chartPoint.forward).multiplyScalar(cos(pickup.heading)).addScaledVector(chartPoint.across,sin(pickup.heading))
            const angle=Math.atan2(owner.forward.dot(chartPoint.across),owner.forward.dot(chartPoint.forward))+
              (hanging?1.109:0)
            const turn=Math.atan2(sin(angle-pickup.heading),cos(angle-pickup.heading))
            direction.applyAxisAngle(chartPoint.up,-turn*(hanging?smooth(.045,.194,age):settle))
            if(meal)direction.applyAxisAngle(chartPoint.up,1.379*smooth(.107,.472,age))
            if(catchAtBill)direction.applyAxisAngle(chartPoint.up,.551*smooth(.033,.276,age))
          } else direction.copy(owner.forward)
          if(hanging)orient(pose,owner.up,direction)
          else orient(pose,owner.up,direction,0.13*settle,settle*(-0.19+0.078*sin(9*time)))
          pose.position.copy(owner.grip).addScaledVector(pose.up,fish?0:models.get(a.key).foot*0.57)
          if(pickup)pose.position.lerp(grasp,1-grab)
          if(tongue) {
            n=line(owner.grip,pose.position,1,n)
            pose.scale*=1-0.98*smooth(.054,.17,age)
          }
          if(profile.attack==='peck') {
            if(catchAtBill){
              const pass=smooth(.449,.761,age)
              pose.scale*=1-.984*pass
              pose.position.lerp(point.setFromMatrixPosition(owner.transforms.head)
                .applyMatrix4(matrix.makeBasis(owner.forward,owner.up,owner.across).setPosition(owner.position)),.968*pass)
            }else pose.scale*=1-0.86*smooth(0.21,0.744,age)
            if(!fish&&pickup)pose.position.addScaledVector(chartPoint.up,max(0,-floor*pose.scale-
              point.subVectors(pose.position,chartPoint.position).dot(chartPoint.up)))
          }
          if(profile.attack==='snap'||profile.attack==='bite') {
            const swallow=meal?meal.swallow:smooth(.104,.749,age)
            pose.scale*=1-.897*swallow
            const span=models.get(a.key).span*pose.scale
            pose.position.addScaledVector(owner.forward,(meal?.26*(1-smooth(.088,.46,age)):fish?.26:.31)*span*grab)
            pose.position.addScaledVector(owner.up,(fish?-.009:-.058)*span*grab)
            if(meal)pose.position.addScaledVector(owner.forward,-.067*swallow*host.rigScale)
          }
          if(pose.paws&&smallPrey(a.key))suspendedPaws(pose,models.get(a.key))
          if(pose.feet)for(const f of pose.feet) {
            offset(f.position,pose,f.x,f.y??models.get(a.key).foot,f.z)
            f.up.copy(pose.up)
            f.planted=false
          }
        }
      }
      if(a.state==='tongue'&&pose.grip) {
        const b=poses.get(a.target)
        if(b) n=line(pose.grip,b.position,smooth(0.009,0.067,time-a.since),n)
      }
    }
    if(tongues) {
      tongues.count=n
      tongues.visible=n>0
      if(n) {tongues.instanceMatrix.needsUpdate=true;stats.calls++;stats.triangles+=tongues.geometry.index.count*n/3}
    }
    for(const [key,count] of counts) {
      let slot=groups.get(key)
      if(!slot||slot.capacity<count||slot.group.model!==models.get(key)) {
        const capacity=2**Math.ceil(Math.log2(count))
        slot?.group.dispose()
        const group=makeAnimalGroup(root,models.get(key),capacity,{batchFar})
        if(castShadow) for(const row of group.parts) row.mesh.castShadow=!row.side&&!row.coarse
        slot={group,capacity}
        groups.set(key,slot)
      }
      requested.set(key,slot.group)
      slot.group.reset(view)
    }
    for(const [id,pose] of poses) requested.get(world.get(id).key).place(pose)
    for(const [key,{group}] of groups) {
      if(!requested.has(key)) {
        if(group.model!==models.get(key)) {
          group.dispose()
          groups.delete(key)
          continue
        }
        if(!group.root.visible) continue
        group.reset(view)
      }
      const report=group.finish()
      for(const k of keys) stats[k]+=report[k]
    }
    return stats
  }
  function dispose() {
    if(disposed)return
    disposed=true
    for(const {group} of groups.values()) group.dispose()
    tongues?.geometry.dispose();tongues?.material.dispose();tongues?.dispose()
    groups.clear();rigs.clear();poses.clear();requested.clear();missing.clear();counts.clear()
    root.removeFromParent()
  }
  return {root,stats,poses,missing,update,dispose}
}
