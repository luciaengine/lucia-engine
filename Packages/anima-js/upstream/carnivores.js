import { Matrix4, Vector2, Vector3 } from 'three'
import { canineStride, hurdle } from './canine-strides.js'
import { mouseDive } from './fox-pounce.js'
import { gapLeap } from './feline-leap.js'
import { raccoonStride } from './raccoon-strides.js'
import { restPosture, restGeometry } from './companion-rest.js'
import { foxFlight, raccoonTravel, bearTravel, walk, farmDogs, canidKey, canidTravel, felineKey, felineTrotTravel } from './wildlife-gaits.js'
import { bearStride, bearSwing, bearLift, bearRoll, makeBearFore } from './bear-strides.js'
import { sampleWildPredatorTrack } from './wild-predator-tracks.js'
import { solver, greater } from './joints.js'
import { catRun, catTrot, dogRun, step, trot, readTrack, catAngles, catHindStep } from './stride-tracks.js'
import { companionLookDown, pounceTrack, barkCycle, puppySniff, groundScent, tailWag,
  groomCycle, catStalk, colliePressure, pantBreath, foxHeadDip } from './companion-tracks.js'
import { clamp, followPath, makeFrame, makeSurface, mod, offset, orient, smooth, TAU } from './frame.js'

export const carnivoreActions=Object.freeze(['walk','stalk','trot','run','jump','sit','groom','sleep','idle'])
const rising=Object.freeze([...carnivoreActions,'rise'])
const hunting=Object.freeze([...rising,'pounce'])
const panting=Object.freeze([...rising,'pant'])
const rearing=Object.freeze(['walk','trot','run','sit','rear','sleep','idle'])
export function carnivoreGaits(key) {
  if(key==='brown-bear')return rearing
  if(farmDogs.has(key))return Object.freeze([...panting,'bark',...(key==='border-collie'?['herd']:[])])
  if(key==='red-fox'||felineKey(key))return hunting
  return key==='wolf'?panting:canidKey(key)?rising:carnivoreActions
}
// Duration, speed in design units, fore and hind stance, hind lead.
// The table sets the travel distance. Contacts still solve in world space.
const gaits={
  walk:[.706,.53,.638,.61,.233],
  stalk:[1.18,.212,.719,.687,.232],
  trot:[.496,1.02,.443,.418,.493],
  run:[.393,2.07,.241,.224,0],
  herd:[1.6,.096,.614,.649,.163]
}
// Same-side forepaw return on the long unobstructed wolf walk.
const walkCycleSeconds=Object.freeze({wolf:1.32})
const {sin,cos,sqrt,min,max}=Math
const v=p=>new Vector3().fromArray(p)
const interpolate=(a,b,u)=>a+(b-a)*u
const bell=(a,b,t)=>sin(Math.PI*clamp((t-a)/(b-a)))**2
const takeoff=0.96,cycle=3.64

// A small cyclic jump circuit for the study. A host-supplied path replaces
// horizontal travel. The actual flight uses constant vertical acceleration.
function traverse(t,flight,brake=.163,lead=.137) {
  const d=t-takeoff
  const whole=flight+(lead+brake)/2
  if(d<0) return max(0,d+lead)**2/(2*lead*whole)
  if(d<=flight) return (lead*0.5+d)/whole
  return 1-max(0,brake+flight-d)**2/(2*brake*whole)
}

// The difference between the two included angles fixes the angle between
// the femur and metatarsus. Sum those vectors into a single virtual link,
// solve the resulting triangle against the planted pad, then unfold it.
// This preserves lengths on slopes and allows both joints to yield together.
function hindTilt(A,D,femur,tibia,metatarsus,phase) {
  const knee=readTrack(catAngles,phase,1,true)*angleUnit
  const heel=readTrack(catAngles,phase,2,true)*angleUnit
  return pairedTilt(A,D,femur,tibia,metatarsus,knee-heel,1)
}
function pairedTilt(A,D,femur,tibia,metatarsus,offset,side) {
  const x=femur+metatarsus*cos(offset),y=metatarsus*sin(offset)
  const link=sqrt(x*x+y*y),span=max(.00001,A.distanceTo(D))
  const ratio=(link*link+span*span-tibia*tibia)/(2*link*span)
  const direction=Math.atan2(D.x-A.x,A.y-D.y)
  const angle=direction+side*Math.acos(clamp(ratio,-.973,.989))-Math.atan2(y,x)
  return -angle-offset
}
function trackedTilt(a,b,c,shin,A,D,fore,distal,proximal,feline) {
  // The canine hand ends at the digit. Here the last link ends at
  // the pad, so remove a share of the forward angle at the wrist.
  const finger=fore&&!feline?.693*distal-.205:distal
  const offset=finger-proximal
  const tip=pairedTilt(A,D,a.distanceTo(b),b.distanceTo(c),shin,offset,fore?-1:1)
  return -finger+clamp(tip+finger,-.636,.636)*.51
}

const angleUnit=Math.PI/1800

export function makeCarnivore({model,ground=makeSurface(),path,activity='walk',phase=0}={}) {
  const {key}=model
  const fox=key==='red-fox',bear=key==='brown-bear',short=key==='dachshund'
  const berner=key==='bernese-mountain-dog',farmDog=key==='farm-dog',terrier=key==='farm-terrier',lab=key==='labrador',puppy=key==='puppy'
  const airedale=key==='airedale-terrier',chow=key==='chow-chow',pom=key==='pomeranian',spitz=chow||pom
  const bandit=key==='raccoon'||key==='raccoon-dog'
  // Short necks fold the ears into the shoulders if the head curls far round.
  const thickNeck=key==='brown-bear'||key==='raccoon'
  const dog=farmDogs.has(key),drop=berner||farmDog||lab||puppy||terrier||airedale
  const kitten=key.endsWith('kitten'),persian=key.startsWith('persian-')
  const siam=key.startsWith('siamese-'),forest=key.startsWith('norwegian-')
  const feline=felineKey(key)
  const canine=!feline&&!bear&&!bandit
  const canid=canidKey(key)
  const allowed=carnivoreGaits(key)
  const posture=restPosture(feline,canid)
  const anchors=model.anchors,scale=anchors.scale
  const hips=v(anchors.hips),chest=v(anchors.chest),neck=v(anchors.neck),head=v(anchors.head)
  const ears=anchors.ears.map(v),eyes=anchors.eyes.map(v),jaw=v(anchors.jaw)
  const neckReach=head.distanceTo(chest),tongue=anchors.tongue?v(anchors.tongue):null
  const legs=anchors.legs.map(l=>l.map(v))
  const half=hips.clone().lerp(chest,0.5)
  const restSpan=(chest.x-hips.x)*.5
  const tempo=anchors.tempo??(fox?1.07:1)
  const stride=short?.563:terrier?.827:puppy?.728:berner?.96:lab?1.02:farmDog?1.04:airedale?.96:chow?.83:pom?.76:bear?.896:bandit?.784:fox?1.043:canine?1.106:walk[key]/(scale*gaits.walk[0]*gaits.walk[1])
  const leg=-model.foot/(.215*scale)
  const H=-model.foot
  const bearFore=bear?makeBearFore(H):null
  const trackPower=short?.547:puppy?.78:terrier?.88:berner?.91:lab?.96:airedale?.98:chow?.74:pom?.8:bear?.56:bandit?.757:persian?.822:kitten?.915:1
  const retrieverClock=.33+.67*sqrt(H/.503)
  const bed=restGeometry(key,H,legs[0])
  // A forward-facing chin rests on a different part of the ruff.
  const cushion=persian?kitten?-.004:-.073:key==='lynx'?.031:key==='wildcat'?.019:forest?-.004:kitten?.002:-.002
  const sitPitch=clamp(leg,.621,1)*(short?.511:bear?.496:bandit?.521:.661)
  const seatFore=half.x+cos(sitPitch)*restSpan-.02*scale+.211*H
  const seatHind=half.x-cos(sitPitch)*restSpan+.008*scale+(short?.443:bear?.434:.457)*H
  const toeLength=legs.map(([,,,d,e])=>e.x-d.x+(d.y+H)*(bear?2.301:bandit?2.492:feline?1.74:2.245))
  const poseScale=scale*(short?.456:bear?.523:bandit?.721:persian?.771:1)
  const rollScale=short?.46:bandit?.69:bear?.418:persian?.802:1
  const nose=anchors.nose?v(anchors.nose):new Vector3(fox?.259:.241,fox?.003:.014,0).multiplyScalar(scale)
  const tail=v(anchors.tail),link=anchors.tailLength/8
  const skin=Array.from({length:anchors.skin},()=>new Matrix4())
  const {delta,segment,elbow,extend}=solver(skin)
  const paws=legs.map(([,,,d],i)=>({position:new Vector3(),toe:new Vector3(),up:new Vector3(),planted:false,
    bindSole:new Vector3(d.x,model.foot,d.z),bindToe:new Vector3(d.x+toeLength[i],model.foot,d.z)}))
  const wildTrack={},diveTrack=fox?{}:null
  const pose=Object.assign(makeFrame(),{phase,skin,transforms:{body:new Matrix4()},paws,flight:0,rise:0})
  const hip=new Vector3(),rib=new Vector3(),skull=new Vector3(),scruff=new Vector3(),mid=new Vector3()
  const temp=new Vector3(),temp2=new Vector3(),target=new Vector3(),size=new Vector3(),hinge=new Vector3(),tip=new Vector3()
  const A=new Vector3(),B=new Vector3(),C=new Vector3(),D=new Vector3()
  const armA=new Vector3(),armB=new Vector3(),armC=new Vector3(),armD=new Vector3()
  const front=new Vector3(),across=new Vector3(),up=new Vector3(),world=new Vector3(),axis=new Vector3()
  const soleFrame=makeFrame(),toeHeading=new Vector3(),nextHeading=new Vector3()
  const contactNormal=new Vector3(),foreAxis=new Vector3(),sideAxis=new Vector3(),heel=new Vector3()
  const here=new Vector2(),next=new Vector2(),then=new Vector2(),prev=new Vector2()
  const defaultTravel=canid?.3*sqrt(H/.54):sqrt((key==='lynx'?.346:bandit?.153:persian?.153:forest?.24:siam?.261:.218)*scale*8/9.81)
  const gapTravel=sqrt(8*.234*H/9.81)
  const attentionRate=kitten?1.26:persian?.89:forest?.94:siam?1.09:1
  let travel=defaultTravel
  const distance=canid?3.541*H:(key==='lynx'?1.418:1.04)*stride*scale*(ground.center&&model.span<1?.68:1)
  let mode,gait,time,heading,period,speed,radius,shortLeap,spanning,mousing
  function route(t,out) {
    if(path)return followPath(path,t,out)
    if(mode==='jump') {
      const n=Math.floor(t/cycle),at=mod(t,cycle)
      const f=mousing?traverse(at,travel,.062,.141):spanning?traverse(at,travel,.657*travel,.51*travel):
        canid?traverse(at,travel,.182*travel,.184*travel):traverse(at,travel,shortLeap?.091:.119)
      const yaw=n*Math.PI/2
      return out.set((f-0.5)*cos(yaw)+0.5*sin(yaw),(f-0.5)*sin(yaw)-0.5*cos(yaw)).multiplyScalar(mousing?1.967*H:spanning?3.48*H:shortLeap?.793*distance:distance)
    }
    if(!speed)return out.set(0,0)
    const r=radius
    const a=phase+t*speed/r
    return out.set(r*sin(a),-r*cos(a))
  }
  function direction(t) {
    if(!path) {
      if(mode==='jump') return (Math.floor(t/cycle)+smooth(2.07,cycle-0.08,mod(t,cycle)))*Math.PI/2
      return speed?phase+t*speed/radius:heading
    }
    route(t-0.006,prev);route(t+0.006,next)
    return next.distanceToSquared(prev)>1e-12?Math.atan2(next.y-prev.y,next.x-prev.x):heading
  }
  // Evaluate the socket at the middle of stance, not under today's body.
  // This holds a paw at one point of the terrain for its complete contact.
  function support(t,x,z,out,normal,facing,station) {
    const a=station?.heading??direction(t),c=cos(a),s=sin(a)
    if(station)then.set(station.x,station.z)
    else route(t,then)
    const X=then.x+x*c-z*s,Z=then.y+x*s+z*c
    if(normal&&ground.sample){
      ground.sample(X,Z,time,soleFrame)
      normal.copy(soleFrame.up)
      facing.copy(soleFrame.forward).multiplyScalar(c).addScaledVector(soleFrame.across,s)
      return out.copy(soleFrame.position)
    }
    normal?.copy(pose.up)
    facing?.copy(pose.forward).multiplyScalar(cos(a-heading)).addScaledVector(pose.across,sin(a-heading))
    return ground.point(X,Z,time,out)
  }
  function local(out,point) {
    temp.subVectors(point,pose.position)
    return out.set(temp.dot(pose.forward),temp.dot(pose.up),temp.dot(pose.across))
  }
  return function sample(frame) {
    time=frame.seconds
    mode=frame.gait??activity
    const hunt=mode==='pounce'||frame.actionStyle==='pounce'
    if(mode==='pounce'&&(fox||feline))mode='jump'
    mousing=mode==='jump'&&fox&&hunt
    travel=frame.jumpSeconds??(mousing?foxFlight:feline&&!hunt?gapTravel:defaultTravel)
    if(!(Number.isFinite(travel)&&travel>0))throw new RangeError('Expected positive jump duration')
    shortLeap=mode==='jump'&&feline&&hunt
    spanning=mode==='jump'&&feline&&!shortLeap
    // Direct pose scrubbing must follow the same horizontal route as the
    // requested flight phase, even when the host clock is elsewhere.
    if(!path&&mode==='jump'&&frame.jumpPhase!=null)time=takeoff+travel*frame.jumpPhase
    if(!allowed.includes(mode)) mode='walk'
    gait=gaits[mode]
    const ursine=bear&&gait?bearStride[mode]:null
    const rac=key==='raccoon'&&gait?raccoonStride[mode]:null
    const catJog=feline&&mode==='trot'
    const strideFit=catJog?catTrot:canid?canineStride(mode):null
    const timing=ursine??rac??strideFit
    const wildWalk=mode==='walk'?sampleWildPredatorTrack(key,'walk',frame.actionTime??time):null
    const measuredWalk=mode==='walk'?(wildWalk?.period??walkCycleSeconds[key]):null
    period=path&&gait&&frame.strideSeconds!=null?frame.strideSeconds:
      rac?.period??ursine?.period??measuredWalk??(catJog?catTrot.period*tempo:strideFit&&dog?strideFit.period*retrieverClock:(gait?.[0]??1)*tempo)
    speed=(gait?.[1]??0)*stride*scale/tempo*(kitten&&mode==='run'?.923:1)
    if(strideFit&&dog&&!path)speed=strideFit.length*H/period
    if(ursine&&!path)speed=bearTravel(mode)/period
    if(rac&&!path)speed=raccoonTravel(mode)/period
    if(catJog&&!path)speed=felineTrotTravel(key)/period
    radius=model.span*(mode==='run'?3.34:mode==='trot'?2.63:1.762)
    if(key==='domestic-cat'||fox)radius=ground.center?.45:mode==='run'?1.59:mode==='trot'?1.06:.68
    if(!path&&speed&&key!=='domestic-cat'&&!fox){
      const turns=max(1,Math.round(16*speed/(TAU*radius)))
      radius=16*speed/(TAU*turns)
      period=16/Math.round(16/period)
    }
    heading=frame.heading??phase
    route(time,here)
    heading=direction(time)
    const c=cos(heading),s=sin(heading)
    const x=here.x,z=here.y,dx=scale*0.106,dz=scale*0.068
    ground.point(x,z,time,pose.position)
    ground.point(x+dx*c,z+dx*s,time,front).sub(ground.point(x-dx*c,z-dx*s,time,temp))
    ground.point(x-dz*s,z+dz*c,time,across).sub(ground.point(x+dz*s,z-dz*c,time,temp))
    up.crossVectors(across,front)
    orient(pose,up,front)
    let weight=gait?clamp(frame.strideWeight??1):0
    if(path&&gait&&!frame.turning) weight*=smooth(0.00005,0.0016*scale,next.distanceTo(prev))
    const cycleAt=frame.stridePhase??time/period+phase/TAU
    const beat=TAU*cycleAt
    const running=mode==='run',herding=mode==='herd'&&key==='border-collie',stalk=mode==='stalk'||herding?1:0
    const barking=mode==='bark'
    const restPose=posture?.(mode,frame.actionTime??time,frame.actionTime??time,frame.actionRemaining)
    const recline=restPose?.recline
    const nap=restPose?(canid||recline?restPose.root-restPose.seat:0):mode==='sleep'?1:0
    const groom=mode==='groom'?1:0
    const rear=mode==='rear'?smooth(.311,1.52,mod(time,8))*(1-smooth(5.761,7.36,mod(time,8))):0
    const pantPhase=mode==='pant'?mod((frame.actionTime??time)*3.91+phase/TAU,1):0
    const pant=mode==='pant'?.832+.00372*readTrack(pantBreath,pantPhase,0,true):0
    const approach=herding||stalk&&feline
    // First follow the recorded pass, then let the shoulders settle.
    const herdTime=herding?mod(frame.actionTime??time,8):0
    const herdPhase=herding?(herdTime<=5?herdTime*.2:1-smooth(5,8,herdTime)):0
    const sit=restPose?feline&&!recline?restPose.root:restPose.seat:mode==='sit'||groom?1:0,rest=sit+nap
    const tailRest=restPose?restPose.tail:rest
    const chin=(canid||recline)&&restPose?restPose.chin:nap
    const jumping=mode==='jump'
    const jumpTime=jumping?(frame.jumpPhase==null?mod(time,cycle)-takeoff:frame.jumpPhase*travel):-3
    const f=jumpTime/travel
    const striking=shortLeap
    // The marker clock starts on the last hind push. Keep each side's
    // release, the leading wrist and the two late hind contacts separate.
    const vault=jumping&&canid&&!mousing
    const dive=mousing?mouseDive(f,diveTrack):null
    const diveMix=dive?.mix??0
    const tick=f*36
    const spinal=clamp((tick+18)/60)
    const leap=vault?smooth(-27,-13,tick)*(1-smooth(38,54,tick)):0
    const backScale=min(1,.521*H/restSpan)
    const headDir=leap?.001*readTrack(hurdle.back,spinal,4):0
    // Map the crouch and recovery around the host's ballistic interval.
    const cross=spanning?smooth(-1.693,-.858,f)*(1-smooth(1.48,2.573,f)):0
    const stretch=clamp((f+1)/2.6)
    const launch=striking?clamp((f+.36)/1.68):0
    const pounce=striking?smooth(-.52,-.126,f)*(1-smooth(1.17,1.64,f)):0
    const lift=smooth(-0.15,0.017,jumpTime)
    const land=smooth(travel-0.03,travel+0.164,jumpTime)
    const airborne=lift*(1-land)
    const prep=bell(-0.49,0.035,jumpTime),brace=bell(travel-0.01,travel+0.315,jumpTime)
    const rise=4.905*max(0,jumpTime*(travel-jumpTime))
    // Preserve the parabolic flight and its take-off / touchdown velocity.
    // The leg spring travels a short distance on either side of flight,
    // instead of stopping the chest instantly on the first landing frame.
    const impact=4.905*travel,loadSpan=min(.102,.672*H/impact)
    const dt=max(0,-jumpTime,jumpTime-travel)
    const absorb=-impact*dt*clamp(1-dt/loadSpan)**2
    const breath=interpolate(sin(3.37*time+phase),sin(2.32*time+phase),nap)
    const run=running?weight:0
    const sniff=dog&&(mode==='walk'||mode==='idle')?clamp(frame.sniff??0):0
    const wildForageTrack=clamp(frame.sniff??0)>0&&(mode==='walk'||mode==='idle')?
      sampleWildPredatorTrack(key,'forage',frame.actionTime??time,wildTrack):null
    const wildForage=wildForageTrack?clamp(frame.sniff??0):0
    const foraging=wildForage?wildForage*(1-.846*wildTrack.level):0
    const forageBend=foraging?foraging*(fox?.153+.16*wildTrack.shoulder:
      bear?.083+.22*wildTrack.shoulder:.062+.223*wildTrack.shoulder):0
    const sniffPhase=sniff?mod((frame.actionTime??time)/(puppy?.8:3.34),1):0
    const scentHeight=sniff?puppy?.000844*readTrack(puppySniff,sniffPhase,1,true):
      .157+.000613*readTrack(groundScent,sniffPhase,1,true):0
    const searchTurn=sniff&&!puppy?sniff*(.00125*readTrack(groundScent,sniffPhase,2,true)-.261):0
    const prowlPhase=feline&&stalk?clamp((frame.actionTime??time)/2.4):0
    const dip=max(clamp(frame.lookDown??0),companionLookDown(key,mode,frame.actionTime??time),sniff)
    const foxTilt=foxHeadDip(key,mode,frame.actionTime??time)
    const crouch=(herding?.31:approach?.41:sniff?short?.358:puppy?.674:.589:1)*smooth(0.25,1,dip)*(1-0.8*brace)*(1-airborne)
    const trotting=mode==='trot'
    // The following hind paw must not clip the hand as it leaves
    // the same track. Use a constant stance offset, not a velocity
    // correction that would move the foot after contact.
    const spacing=catJog?clamp(
      .42*felineTrotTravel(key)+.214*H-(legs[0][3].x-legs[2][3].x),0,.258*H)*weight:
      strideFit&&trotting?clamp(
        .53*(path?canidTravel(key,mode):speed*period)+.259*H-(legs[0][3].x-legs[2][3].x),0,(airedale?.425:.393)*H)*weight:0
    const track=running?(feline?catRun:dogRun):trotting?trot:step
    const unit=mod(cycleAt,1)
    // A watch dog barks from a planted stance. Once it faces the
    // observer its stride clock stops, while the two calls continue.
    // Retain the lab's paired-call clock, mapping frames 57 and 72 to
    // the two calls. Closing the jaw lags the upward pitch of the muzzle.
    const barkPhase=barking?clamp((mod(frame.actionTime==null?time/tempo+phase/TAU:frame.actionTime/1.12,1)-.185)*39/28+.25):0
    const barkPulse=barking?clamp((.01*readTrack(barkCycle,barkPhase,0)-.249)/.751):0
    const callAngle=barking?.001*readTrack(barkCycle,barkPhase,1):0
    const power=run*trackPower
    const drive=strideFit?weight*trackPower:0
    const retreat=running?.062:catJog?.063:trotting?.017:0
    const rumpShift=rac?.001*weight*readTrack(rac.back,unit,1,true):
      ursine?weight*bearLift(mode,unit,1):strideFit?drive*(.00091*readTrack(strideFit.back,unit,1,true)-retreat):
      running?power*readTrack(track.back,unit,1,true):0
    const withersShift=rac?.001*weight*readTrack(rac.back,unit,0,true):
      ursine?weight*bearLift(mode,unit,0):strideFit?drive*(.00091*readTrack(strideFit.back,unit,2,true)-retreat):
      running?power*readTrack(track.back,unit,2,true):0
    const pollShift=rac?0:ursine?weight*bearLift(mode,unit,2):running?power*readTrack(track.back,unit,3,true):strideFit?.736*withersShift:0
    const stepping=feline&&mode==='walk'
    const hindLead=trotting?gait[4]:fox?.259:kitten?.143:stepping?.217:siam?.208:gait?.[4]??0
    const hindBeat=beat+TAU*hindLead
    const vertical=stepping?H*weight*trackPower:0
    const pelvisRise=-vertical*.0302*cos(2*hindBeat-.672)
    const chestRise=vertical*.0264*cos(2*hindBeat-.319)
    const bob=stepping?.5*(pelvisRise+chestRise):running||timing?.5*H*(rumpShift+withersShift):
      -H*trackPower*weight*(trotting?.046:stalk?.014:.022)*cos(beat*2-(trotting?2.534:1.923))
    const restLevel=short?.707:bear?.747:bandit?.692:canine?.643:persian?.729:forest?.625:kitten?.618:.571
    const napLevel=bed?.level??(bear?anchors.restHeight??.709:.66)
    let h=H+bob+poseScale*(.0017*breath-(herding?.018:approach?.03:.043)*stalk+.009*barkPulse
      +(rac?.029*stalk*weight:0)-(short?.04:.07)*prep-(short?.018:.053)*brace+.01*airborne-.031*crouch)+rise+absorb
      +H*((restLevel-1)*sit+(napLevel-1)*nap)
    if(mousing){
      // A fixed launch clock is optional. Substitute the host's flight
      // height without changing fore/hind timing or the loaded hocks.
      const offset=rise-4.905*foxFlight**2*max(0,f*(1-f))
      const idle=H+.0017*breath*poseScale-.031*crouch*poseScale
      h=interpolate(idle,H*dive.height+offset,diveMix)
    }
    if(vault)h=H*(1-.139*prep-.119*brace)+rise+absorb+.0017*breath*poseScale
    if(spanning){
      // A preparatory crouch, followed by a much smaller compression
      // between the first and last contacts. Preserve flight velocity.
      const compress=(persian?.226:.386)*bell(-1.771,.014,f)+(persian?.099:forest?.124:.145)*bell(.997,2.015,f)
      h=H*(1-compress)+rise+absorb+.0017*breath*poseScale*(1-cross)
    }
    if(leap){
      // Remove the reference parabola (300 ms at 540 mm) before applying
      // the host's ballistics. The measured shoulder / pelvis difference
      // still drives pitch and the compression just after touchdown.
      const level=.001*readTrack(hurdle.back,spinal,0)
      const refRise=.8175*max(0,f*(1-f))
      // The torso markers sit above the anatomical limb sockets. Settle
      // into the hocks and allow the shoulders to carry the first impact.
      const offset=.107*bell(-11,13,tick)+.058*bell(27,42,tick)
      h=interpolate(h,rise+H*(level-refRise-offset)-half.y,leap)
    }
    pose.position.addScaledVector(pose.up,h)
    pose.seconds=frame.seconds
    pose.gait=mode
    pose.rise=rise
    pose.heading=heading
    pose.uv??=new Vector2()
    pose.uv.copy(here)
    pose.state=restPose?restPose.stage:jumping?(jumpTime< -0.47?'watching':jumpTime<0?'crouching':f<0.44?'launch':f<1?'reaching':
      jumpTime<travel+0.32?'landing':'watching'):mode
    pose.action=({stretching:'Stretching',lying:'Lying down',waking:'Waking up',sitting:'Sitting down',settling:feline?'Sitting down':'Lying down',rising:'Getting up',rear:'Standing up',pant:'Panting',bark:'Barking',herd:'Herding',walk:'Walking',stalk:'Stalking',trot:'Trotting',run:'Running',sit:'Sitting',sleep:'Sleeping',groom:'Grooming',idle:'Listening',
      watching:'Watching',crouching:'Crouching',launch:'Leaping',reaching:'Reaching',landing:'Landing'})[pose.state]
    if(rac&&trotting){
      pose.state='fast-walk'
      pose.action='Fast walk'
    }
    if(ursine&&mode!=='walk'){
      pose.state=running?'cantering':'running-walk'
      pose.action=running?'Cantering':'Running walk'
    }
    // Pelvis and scapula move out of phase. Use the horizontal body frame
    // for the pads, leaving the back and the neck free to flex independently.
    const nod=vault||mousing?0:interpolate((short?.593:1)*(airborne*(.36-.98*smooth(.024,1.13,f))+.08*prep-.19*brace),
      pounce?.001*readTrack(pounceTrack,launch,0):0,pounce)
    const launchPitch=diveMix?diveMix*dive.pitch:spanning?cross*(.001*readTrack(gapLeap.body,stretch,0)-Math.atan2(chest.y-hips.y,2*restSpan)
      +(persian?kitten?.36:.309:forest?.108:.036)*bell(.839,1.976,f)):
      leap?interpolate(nod,.001*backScale*readTrack(hurdle.back,spinal,1)
      -Math.atan2(chest.y-hips.y,2*restSpan),leap):nod
    const pitch=launchPitch+sitPitch*sit+clamp(leg,.621,1)*(-.064*stalk-.19*crouch*(1-diveMix)+.057*barkPulse)+1.146*rear
      -(herding?.000376*readTrack(colliePressure,herdPhase,0):0)-forageBend
      -(feline&&stalk?.000522*readTrack(catStalk,prowlPhase,0)-.057:0)
      -(sniff?sniff*(puppy?.00032*readTrack(puppySniff,sniffPhase,0,true)-.054:
        (short?.000144:.000341)*readTrack(groundScent,sniffPhase,0,true)-(short?.043:.069)):0)
    const twist=weight*(stepping?.059:running?.018:trotting?.043:kitten?.089:persian?.079:siam?.057:.071)*sin(beat+.23)
    const pelvicRoll=stepping?-.097*weight*sin(beat+.077):twist
    const pelvicYaw=stepping?.072*weight*cos(beat-.931):-twist
    const fold=diveMix?diveMix*(.077*bell(-.613,.016,f)+.091*bell(-.26,1.219,f)+.12*bell(.879,1.712,f)):rac?.001*weight*readTrack(rac.back,unit,3,true):
      cross?.001*cross*readTrack(gapLeap.body,stretch,1):
      leap?leap*backScale*clamp(.000814*readTrack(hurdle.back,spinal,2),-.046,.099):
      strideFit?-.000715*drive*readTrack(strideFit.back,unit,0,true):
      running&&!ursine?(1-readTrack(track.back,unit,0,true))*power:pounce?.283*pounce*(1-.001*readTrack(pounceTrack,launch,5)):0
    const wide=restSpan*(1-fold)
    const centreX=half.x+H*diveMix*(.038*bell(-.49,.136,f)+.059*bell(.892,1.51,f))-(1-cos(pitch))*wide*rear+H*(.047*sit-.076*rear)+H*(restPose?.lean??0)
    const centreY=sin(pitch)*wide*rear-H*foraging*(fox?.127:bear?.041:.076)
    hip.set(centreX+.008*sit*scale-cos(pitch)*wide,hips.y+centreY-sin(pitch)*wide,-twist*wide)
    rib.set(centreX-.02*sit*scale+cos(pitch)*wide,chest.y+centreY+sin(pitch)*wide+.002*breath*scale,twist*wide)
    // The pelvis gathers under the trunk as the hands take weight.
    // In a walk the two ends of the spine change height in opposition.
    const counter=stepping?.5*(chestRise-pelvisRise):H*(running||timing?.5*(withersShift-rumpShift):
      (trotting?.009:.027)*weight*trackPower*sin(beat*2-.506))
    rib.y+=counter
    hip.y-=counter
    if(sit){
      hip.y=H*(short?.501:bear?(anchors.restHip??.581):bandit?(key==='raccoon'?.599:.582):key==='border-collie'?.38:berner?.402:puppy?.407:terrier?.381:chow?.522:pom?.624:canine?.363:persian?kitten?.565:.532:forest?kitten?.445:.413:kitten?.354:key==='wildcat'?.363:.33)-h
      if(restPose){
        const lift=((nap?napLevel:1)-restLevel)*sit
        hip.y=interpolate(hips.y+H*lift,hip.y,sit)
        if(canid)hip.y+=H*sit*(drop?.024:.012)
      }
      if(anchors.haunchClearance)hip.y=max(hip.y,anchors.haunchClearance-h)
      hip.x-=H*.059*sit
      rib.y+=H*(short?.028:bear?.019:bandit?.069:canine?.074:.137)*sit
    }
    if(restPose){
      // Transfer the hindquarter roll and the two different elbow
      // timings through a short thoracic shift, keeping the pads free.
      hip.z+=H*restPose.lateral
      hip.y+=H*.12*(rest-restPose.hip)
      const reach=rest-.5*(restPose.elbows[0]+restPose.elbows[1])
      rib.y+=H*(.27*reach-.698*restPose.shoulder)
      rib.x+=H*.083*reach
    }
    if(nap&&bed)hip.y+=nap*bed.hip
    if(recline){
      const offset=nap-restPose.hip
      rib.y+=.031*nap*H
      hip.y+=H*.052*restPose.gather
      if(sit){
        hip.y+=H*sit*(1-sit)*.031
      }else{
        hip.y+=(H*(1-napLevel)-bed.hip)*offset
        rib.y+=H*(1-napLevel)*(nap-restPose.rib)
      }
    }
    mid.copy(hip).lerp(rib,0.5)
    mid.y+=scale*(0.007*rest+0.013*(prep+brace)+0.011*run)+H*.557*fold-H*.052*nap
    if(leap)mid.y+=leap*(H*.0006*readTrack(hurdle.back,spinal,3)-.013*scale*(prep+brace)-H*.557*fold)
    if(rac)mid.y+=H*weight*(running?.013:.063)
    if(spanning)mid.y-=.013*scale*(prep+brace)
    const slope=Math.atan2(rib.y-hip.y,rib.x-hip.x)-Math.atan2(chest.y-hips.y,chest.x-hips.x)
    delta(0,hips,hip,pelvicRoll,pelvicYaw,slope*.77+.977*fold)
    delta(1,half,mid,0,-twist,slope,size.set(1-fold*.816,1+0.012*breath,1+0.01*breath))
    delta(2,chest,rib,stepping?-.414*pelvicRoll:-twist,twist,slope*.7-.677*fold)
    // In a face wash the elbow stays down and the nose comes to the
    // paw. Solving backwards from the head puts the carpus on top of
    // the shoulder and makes the elbow swing across the ribcage.
    const washing=feline&&groom
    const groomPhase=washing?mod((frame.actionTime??time)/3.2+phase/TAU,1):0
    const sweep=washing?.01*readTrack(groomCycle,groomPhase,0,true):0
    const liftPaw=washing?.01*readTrack(groomCycle,groomPhase,1,true):0
    const nodPaw=washing?.01*readTrack(groomCycle,groomPhase,2,true):0
    const cheek=washing?clamp(.01*readTrack(groomCycle,groomPhase,3,true)):0
    const wash=washing?clamp(.011*readTrack(groomCycle,groomPhase,4,true)):groom*(.5+.5*sin(7.14*time+phase))
    const turnPaw=washing?.01*readTrack(groomCycle,groomPhase,5,true):0
    if(washing) {
      const [a,b,c,d]=legs[1]
      // Lower the elbow first, then roll the carpus up along the cheek.
      // Moving the arm by joint angles keeps all three segment lengths.
      const swing=.098+.067*sweep-.025*liftPaw
      const raise=.492+.218*liftPaw+.071*cheek
      armA.copy(a).applyMatrix4(skin[2])
      armA.x+=.048*H
      // A short-faced adult Persian raises its forearm a little higher
      // to meet the cheek rather than folding the chin into the ruff.
      armA.y+=H*(persian&&!kitten?.119:.057)
      armA.z+=.038*H
      armB.set(sin(swing),-cos(swing),.123+.07*cheek).setLength(a.distanceTo(b)).add(armA)
      armC.set(cos(raise),sin(raise),-.05+.265*cheek).setLength(b.distanceTo(c)).add(armB)
      armD.set(.893+.147*sweep,-.38-.204*cheek,-.287+.258*cheek).setLength(c.distanceTo(d)).add(armC)
    }
    // At rest a cat fixes on a point. One ear catches the cue before
    // the head turns, then the scruff takes up the remaining rotation.
    const listening=feline&&(!nap||recline)&&!washing&&!jumping&&!gait&&frame.lookYaw==null
    let listen=0,swivel=0,tiltHead=0,follow=0
    if(listening) {
      const u=time*attentionRate+phase*1.73
      const beat=mod(u,5.83),bank=Math.floor(u/5.83)
      const seed=sin(2.647*bank+phase)
      const direction=cos(bank*2.39+phase)<0?-1:1
      const delay=1.98+.53*seed
      const strength=direction*(.327+.123*seed)
      const orient=smooth(.49,.843,beat)
      const release=smooth(delay,delay+.765,beat)
      const glance=bell(3.43,4.78,beat)
      listen=strength*(orient-release-.39*glance)+.011*sin(time*2.13+phase)
      follow=strength*(smooth(.59,1.02,beat)-smooth(delay+.11,delay+.9,beat)-.31*glance)
      swivel=direction*(bell(.218,.755,beat)-.59*bell(3.26,3.83,beat))
      tiltHead=.041*direction*bell(.817,delay+.17,beat)
      if(recline){
        const r=restPose.cover
        listen=interpolate(listen,-.152-.151*chin,r)
        follow=interpolate(follow,listen,r)
        swivel*=1-.772*r
        tiltHead*=1-r
      }
    }
    const search=sin(1.37*time+phase)*0.43+0.57*sin(0.82*time-0.24)
    const interest=jumping?1-airborne:1-weight
    const look=diveMix?(1-diveMix)*(frame.lookYaw??.45*interest*search):washing?-.31+.188*cheek-.044*turnPaw:listening?listen:(frame.lookYaw??((.07+.38*interest)*search))*(1-chin)-chin*(canid?.534:thickNeck?bear?.11:.31:.82)-groom*.32+searchTurn
      +(wildForage&&frame.lookYaw==null?wildForage*clamp((wildTrack.turn+(fox?.083:bear?.041:.143))*2.49,-.277,.277):0)
    if(washing){
      // Paw and muzzle have different clocks within a stroke. Let the raised
      // foreleg pass outside the whiskers while the chin dips underneath.
      target.copy(armC).lerp(armD,.381-.284*sweep+.355*cheek)
      target.x+=H*(.047+.056*cheek)
      target.y+=H*(.153+.07*nodPaw-.064*liftPaw-.079*cheek-.044*wash)
      target.z-=H*(.043+.284*cheek)
      const gaze=-.664+.132*nodPaw-.073*cheek
      delta(4,nose,target,-.098+.141*turnPaw+.159*cheek,look,gaze)
      skull.copy(head).applyMatrix4(skin[4])
      // A Persian's short muzzle and a kitten's long skull cannot both
      // hit the exact projected point. Give up depth before neck length.
      temp.copy(skull).sub(rib)
      const stretch=temp.length()/neckReach
      if(stretch<.89||stretch>1.1) {
        temp.setLength(neckReach*clamp(stretch,.89,1.1)).add(rib)
        delta(4,head,skull.copy(temp),-.098+.141*turnPaw+.159*cheek,look,gaze)
      }
    } else {
      const reach=(1-.8*pounce)*airborne*(.015+.022*smooth(0,.5,f))
      skull.copy(rib)
      skull.x+=head.x-chest.x+poseScale*(-.051*sit+.015*stalk+reach-.018*nap-.016*wash-.012*dip-.052*rear)
      skull.y+=head.y-chest.y+poseScale*(.041*sit-.064*nap-.047*stalk-.066*airborne-.092*dip+.063*rear
        -.045*groom-.018*wash-.004*sin(beat*2)*weight+.006*interest*sin(1.92*time))
      skull.y+=H*(pollShift-withersShift)-.62*counter*(1-run)
      skull.x+=H*.12*power
      if(chin&&!recline)skull.y=interpolate(skull.y,(bed?.chin??H*(bear?anchors.restHead??.487:.406))-h,chin)
      if(thickNeck)skull.x+=H*(bear?.137:.094)*nap
      // Lay the chin on the forepaws and keep the ears clear of the ruff.
      if(spitz)skull.x+=H*.16*nap
      if(nap&&anchors.chinDepth)skull.y=max(skull.y,anchors.chinDepth-h)
      if(listening){
        const radius=(head.x-chest.x)*.46
        skull.x-=radius*(1-cos(follow))
        skull.z-=radius*sin(follow)
      }else skull.z-=scale*(.039*sin(look)+.026*nap-.022*groom)
      let gaze=-.031+(drop?.064:0)+callAngle*.683-.094*power+.042*(withersShift-rumpShift)+.207*rear+.08*pant-.079*stalk-(short?.072:.124)*nap
        -.35*groom-.29*wash-(approach?.109:.57)*dip-.57*foxTilt-.109*airborne+.04*sin(time*2.7+phase)*interest+.02*weight*cos(beat*2)
        -(wildForage?wildForage*(wildTrack.headDip*(fox?4.44:bear?3.691:3.208)+.179):0)
        +(pounce?pounce*(.061+.000657*readTrack(pounceTrack,launch,4)):0)
        +(herding?.33*(.615-.001*readTrack(colliePressure,herdPhase,2)):pant?.001*readTrack(pantBreath,pantPhase,1,true):0)
      if(leap){
        // The markers lie on the temple and high on the withers. Transfer
        // their excursion from the neutral angle of this neck. Otherwise
        // the muzzle drops into the wrists on short, thick-necked breeds.
        const neutral=Math.atan2(head.y-chest.y,head.x-chest.x)
        const angle=.312+.214*(neutral-.541)+headDir*backScale+(spitz?.13:0)+(pom?.28*bell(0,30,tick):chow?.06*bell(0,30,tick):0)
        temp.set(cos(angle),sin(angle),0).multiplyScalar(neckReach).add(rib)
        skull.lerp(temp,leap)
        gaze=interpolate(gaze,-.114+.564*headDir,leap)
      }
      if(diveMix){
        // Allow for the apparent shortening as the head tips down.
        // Leave a path behind the chin for the folded wrists.
        const tuck=bell(.009,1.396,f)
        const tilt=dive.neck+.357*tuck+.144*bell(.742,1.208,f)
        temp.set(cos(tilt),sin(tilt),0).multiplyScalar(neckReach*(1+.068*tuck)).add(rib)
        skull.lerp(temp,diveMix)
        gaze=interpolate(gaze,dive.gaze+.196*tuck+.158*bell(.78,1.141,f),diveMix)
      }
      if(cross){
        const angle=.158+.000743*readTrack(gapLeap.body,stretch,2)
          +(persian?.184:forest?.099:0)*bell(.939,1.764,f)
          +(persian?.127:forest?.052:0)*bell(-.115,1.01,f)
        temp.set(cos(angle),sin(angle),0).multiplyScalar(neckReach).add(rib)
        skull.lerp(temp,cross)
        gaze=interpolate(gaze,.001*readTrack(gapLeap.body,stretch,3),cross)
      }
      if(rac){
        const angle=.001*readTrack(rac.back,unit,2,true)-.009*stalk
        const reach=sqrt(max(0,neckReach**2-(skull.z-rib.z)**2))
        skull.x=interpolate(skull.x,rib.x+reach*cos(angle),weight)
        skull.y=interpolate(skull.y,rib.y+reach*sin(angle),weight)
        gaze=interpolate(gaze,.001*readTrack(rac.back,unit,4,true)-.106*stalk,weight)
      }
      if(restPose&&canid){
        skull.y+=H*.296*restPose.turn
        gaze+=.453*restPose.turn
        const reach=temp.subVectors(skull,rib).length()
        if(reach>neckReach*1.117)skull.copy(temp.setLength(neckReach*1.117)).add(rib)
      }
      if(restPose&&feline){
        skull.y+=H*(restPose.turn-.967*restPose.dip)
        const d=temp.subVectors(skull,rib).length()
        if(d>neckReach*1.12)skull.copy(temp.setLength(neckReach*1.12)).add(rib)
        gaze-=restPose.dip*1.67
        if(recline&&restPose.cover){
          const q=restPose.cover
          const reach=sqrt(max(0,neckReach**2-(skull.z-rib.z)**2))
          const height=interpolate(H*1.155+head.y,bed.chin+H*cushion,restPose.lower)+H*restPose.lift
          const y=-greater(-.956*reach,-greater(height-rib.y-h,-.693*reach,.086*H),.094*H)
          skull.y=interpolate(skull.y,rib.y+y,q)
          skull.x=interpolate(skull.x,rib.x+sqrt(max(0,reach**2-y*y)),q)
          gaze=interpolate(gaze,-.173-.183*restPose.lower+.611*restPose.lift,q)
        }
      }
      delta(4,head,skull,listening?tiltHead:.068*search*interest*(1-nap)*(1-diveMix)+.064*nap,look,
        listening?gaze-.034*sin(time*2.7+phase)+.083*Math.abs(follow):gaze)
      if(diveMix&&f>.786){
        // The film ends in soft snow. On firm terrain keep the nose at
        // the surface and flex the neck through the remaining impact.
        temp2.copy(nose).applyMatrix4(skin[4]).sub(skull)
        const engage=smooth(.874,1.039,f)*diveMix
        const reach=sqrt(max(0,neckReach**2-(skull.z-rib.z)**2))
        const initial=skull.x
        const dy=skull.y-rib.y
        for(let i=0;i<2;i++){
          const sx=skull.x+temp2.x,sz=skull.z+temp2.z
          ground.point(x+c*sx-s*sz,z+s*sx+c*sz,time,world)
          const floor=world.sub(pose.position).dot(pose.up)
          const fall=floor+H*.102-rib.y-temp2.y
          const height=greater(dy,fall,.041*H)
          const y=clamp(interpolate(height,fall,engage),-.986*reach,.826*reach)
          skull.y=interpolate(rib.y+dy,rib.y+y,diveMix)
          skull.x=interpolate(initial,rib.x+sqrt(max(0,reach**2-y*y)),engage)
        }
        delta(4,head,skull,.068*search*interest*(1-diveMix),look,gaze)
      }else if(wildForage){
        // Fit the projected paw-to-nose distance with a constant neck
        // radius. A ledge in the raccoon clip hides both forefeet.
        // Query the actual ground in front of this animal at that point.
        temp2.copy(nose).applyMatrix4(skin[4]).sub(skull)
        const height=H*(fox?.082+.841*wildTrack.level:bear?.082+.347*wildTrack.level:.111+.793*wildTrack.level)
        const neckSpan=sqrt(max(0,neckReach**2-(skull.z-rib.z)**2))
        const dy=skull.y-rib.y,startX=skull.x
        for(let i=0;i<2;i++){
          const sx=skull.x+temp2.x,sz=skull.z+temp2.z
          ground.point(x+c*sx-s*sz,z+s*sx+c*sz,time,world)
          const floor=world.sub(pose.position).dot(pose.up)
          const drop=clamp(height+floor-rib.y-temp2.y,-.812*neckSpan,.72*neckSpan)
          const y=interpolate(dy,drop,wildForage)
          skull.y=rib.y+y
          skull.x=interpolate(startX,rib.x+sqrt(max(0,neckSpan**2-y*y)),smooth(0,.35,wildForage))
        }
        delta(4,head,skull,.068*search*interest*(1-wildForage),look,gaze)
      }else if(approach||sniff>0){
        // Intersect the calibrated muzzle line with the neck sphere. Even
        // a low approach needs the eyes on the quarry, not on the ground.
        temp2.copy(nose).applyMatrix4(skin[4]).sub(skull)
        const grade=herding?.001*readTrack(colliePressure,herdPhase,1):
          approach?.00054*readTrack(catStalk,prowlPhase,1)+.14*dip:0
        const reach=neckReach*neckReach-(skull.z-rib.z)**2
        const dy=approach?-grade*temp2.x-temp2.y:
          interpolate(skull.y-rib.y,H*scentHeight-h-rib.y-temp2.y,sniff)
        const span=1+grade*grade
        const dx=(grade*dy+sqrt(max(0,span*reach-dy*dy)))/span
        const blend=approach?1:smooth(0,.271,sniff)
        skull.x=interpolate(skull.x,rib.x+dx,blend)
        skull.y=interpolate(skull.y,rib.y+dy-grade*dx,blend)
        delta(4,head,skull,.068*search*interest,look,gaze)
      }
    }
    const neckYaw=listening?.24*follow+.12*look:look*.48
    const neckAngle=Math.atan2(skull.y-rib.y,skull.x-rib.x)-Math.atan2(head.y-chest.y,head.x-chest.x)
    scruff.copy(rib).lerp(skull,0.428)
    scruff.y-=0.003*scale
    if(spitz){
      // The deep ruff sinks with the head instead of closing over the ears.
      scruff.y-=H*.17*chin
      scruff.x-=H*.07*chin
    }
    if(feline&&(!nap||recline)){
      // Distribute motion across the same material point on the ribs and
      // skull. The chin can turn without dragging a strip of chest sideways.
      temp.copy(neck).applyMatrix4(skin[2])
      temp2.copy(neck).applyMatrix4(skin[4])
      scruff.lerp(temp.lerp(temp2,.43),washing?.24:.5)
    }
    delta(3,neck,scruff,tiltHead*.27,neckYaw,neckAngle*(feline&&(!nap||recline)?.53:.68))
    const blink=max(smooth(.39,.944,chin),washing?.608+.334*max(cheek,wash):.54*wash,bell(0.1,0.267,mod(time+phase+1.54,4.173)),bell(2.1,2.27,mod(time+phase,7.621)))
    for(let i=0;i<2;i++) {
      const side=i*2-1
      const twitch=bell(0,0.263,mod(time+1.37*i+phase,3.892))
      const pull=stalk*0.25+airborne*0.34+nap*0.24+barkPulse*.31
      const turn=swivel*(swivel*side<0?.29:.085)
      const swing=drop?weight*(.079+.107*run)*sin(beat-.64+side*.31):0
      const folded=drop||short
      delta(5+i,ears[i],ears[i],-side*(folded?-.032+.118*twitch+.104*pull:.041+.23*twitch+pull),-.41*look+side*.13*twitch+turn,
        (listening?.033:.092)*sin(1.4*time+i)+swing+(folded?.39:1)*pull-.34*Math.abs(turn)).premultiply(skin[4])
      // Retract the glint into the eyelids, especially on the last
      // frames of a blink seen at grazing incidence.
      temp.copy(eyes[i])
      temp.y-=.000794*scale*blink
      temp.x-=.000776*scale*blink
      temp.z-=side*.000438*scale*blink
      delta(7+i,eyes[i],temp,0,0,0,size.set(1,1-.981*blink,1)).premultiply(skin[4])
    }
    delta(9,jaw,jaw,0,0,-.16*wash-(feline?.07:.147)*run-.106*(frame.bite??0)-.268*pant-.422*barkPulse).premultiply(skin[4])
    if(tongue){
      if(washing&&wash>0){
        // Locate the contact on the actual moving wrist. Do not copy the
        // projected chin's depth into a long-haired cat or a smaller kitten.
        target.copy(armC).lerp(armD,.32-.25*sweep)
        target.y+=.047*H
        temp.copy(tongue).applyMatrix4(skin[9])
        target.sub(temp).clampLength(0,.129*H).multiplyScalar(smooth(.04,.77,wash)).add(temp)
        axis.copy(target).sub(temp)
        skin[38].copy(skin[9])
        skin[38].elements[12]+=axis.x
        skin[38].elements[13]+=axis.y
        skin[38].elements[14]+=axis.z
      }else if(pant){
        const lag=.001*readTrack(pantBreath,pantPhase,2,true)
        target.copy(tongue)
        const length=nose.x-head.x
        target.x+=.185*length
        target.y-=length*(.223+lag)
        delta(38,tongue,target,0,0,-.958+lag*2).premultiply(skin[9])
      }else skin[38].copy(skin[9])
    }
    // The tail is an eight-link chain. Each tangent is evaluated at a
    // delayed phase. Maintain length and lift the tip clear of the ground.
    hinge.copy(tail)
    const tailBase=leap?.001*readTrack(hurdle.back,spinal,5):0
    const tailTip=leap?.001*readTrack(hurdle.back,spinal,6):0
    tip.copy(hinge).applyMatrix4(skin[0])
    const tailHeight=tip.y+h
    for(let i=0;i<8;i++) {
      const u=(i+0.5)/8
      const quiet=canine||bandit||bear?
        (short?-.04:terrier?.551:lab?-.18:puppy?.19:fox?-.54:key==='shepherd-dog'?-.518:dog?-.633:bear?-.742:-.872)
          +(key==='shepherd-dog'?.241*u+.864*u*u:.346*u)+.076*cos(time*2.761-u*2.87):
        key==='lynx'?-.64+.157*sin(time*1.72):
        persian?-.631+.153*u+.118*sin(1.186*time-u*2.091+phase):
        forest?-.534+.334*u+.217*sin(1.123*time-2.821*u+phase):
        (siam?.336:kitten?.289:-.17)+1.12*u+.57*sin(1.13*time-u*3.04+phase)
      const carry=feline&&trotting?interpolate(quiet,-.76+.199*u+.057*sin(beat-2.27*u),weight*.81):quiet
      const trail=interpolate(carry,-.16-.18*cos(Math.PI*u)+run*(.214*sin(beat-2.1*u)+.133*u),max(stalk,run,.877*crouch))
      // The traced tail base overtakes the pelvis during the descent.
      // Its tip follows with a lag instead of rotating as a single rod.
      const lag=smooth(-.21,1,f-.37*u)
      const spring=!feline?.31+.37*sin(f*Math.PI-u*2.26):
        .821+1.244*lag-.618*u+.281*sin(f*3.56-3.49*u)
      const follow=smooth(-.147+.045*u,.048+.064*u,jumpTime)*
        (1-smooth(travel-.053+.062*u,travel+.172+.072*u,jumpTime))
      let pitch=interpolate(trail,spring,follow*(feline?1:.76))
      if(pounce){
        const rootPitch=.001*readTrack(pounceTrack,clamp(launch-.25*u),6)
        const tailLift=kitten?.63*bell(.21,1.585,f-.17*u):0
        pitch=interpolate(pitch,rootPitch+tailLift+.171*u,pounce)
      }
      if(rac){
        const lag=unit-.184*u
        const tilt=running?-.26+.191*sin(TAU*lag+.962):-.818+.178*u+.051*cos(2*TAU*lag)
        pitch=interpolate(pitch,tilt,weight)
      }
      if(diveMix)pitch=interpolate(pitch,interpolate(dive.brush,dive.tip,smooth(.152,.874,u)),diveMix)
      if(leap)pitch=interpolate(pitch,interpolate(tailBase,tailTip,smooth(.178,.812,u)),leap)
      if(cross){
        const at=clamp((44+65*f)/143)
        const base=readTrack(gapLeap.tail,at,0),tip=readTrack(gapLeap.tail,at,1)
        pitch=interpolate(pitch,.001*interpolate(base,tip,smooth(.168,.951,u)),cross)
      }
      pitch=interpolate(pitch,-.657+.713*u,tailRest)
      // A docked terrier tail stands on the croup. It dips a little at speed.
      if(airedale)pitch=interpolate(pitch,1.13-.29*run-.16*crouch+.13*u+.04*sin(time*2.761-u*2.87),1-.86*tailRest)
      const wave=(persian?.117:feline?.239:.157)*sin(2.62*time-3.8*u+phase)+.12*weight*sin(beat-3.5*u)+
        (short&&!gait&&mode!=='jump'?(1-rest)*(.00074+.00062*u)*readTrack(tailWag,mod(time*1.63-.193*u+phase/TAU,1),0,true):
         dog?(.141+.513*pant)*sin(10.47*time-u*1.93+phase):0)
      const yaw=wave*(1-.724*leap)*(1-.871*tailRest)+tailRest*(.12+(canid?2.176:2.724)*smooth(-.043,.927,u))
        +(persian?.119:forest?.259:feline?.47:.193)*u*u*sin(time*4.43-u*2.75)*(1-tailRest*.854)
      if(spitz){
        // The plume follows the line of the back in every action. Roll it
        // forward through more than a right angle. Euler angles keep the
        // hair from twisting as the links pass over the vertical.
        const curl=(chow?1.06:.92)+(chow?2.46:2.34)*smooth(-.06,chow?.62:.54,u)-(chow?.34:.12)*smooth(.6,1,u)
        const carry=curl-(chow?1.02:.68)*sit*smooth(.05,.7,u)+slope*(.35+.65*u)-.07*run*(1-u)+.035*sin(beat*2-2.4*u)*weight+.02*breath
        const lean=(chow?.34:.16)*smooth(.1,.8,u)+.4*wave*(1-.8*tailRest)*(1-.5*u)
        target.set(-cos(lean)*cos(carry),sin(carry),sin(lean)*cos(carry)).multiplyScalar(link).add(tip)
        delta(10+i,hinge,tip,0,lean,-carry)
        tip.copy(target)
        hinge.x-=link
        continue
      }
      const clearance=anchors.brush?anchors.brush*(short?1.12:persian||forest?1.537:feline?1.158:berner?1.53:1.284):scale*(fox?.049:.018)
      if(tailRest&&bed){
        // Lay the brush down progressively. A fixed angular curl can
        // leave a short canine tail suspended alongside the haunch.
        const lower=tailHeight-clearance
        const reach=clamp(2.195*lower/(8*link),.524,1)
        const height=clearance+lower*(1-smooth(-.212,reach,(i+1)/8))
        const drop=Math.asin(clamp((height-h-tip.y)/link,-.921,.48))
        pitch=interpolate(pitch,drop,tailRest*.87)
      }
      pitch=max(pitch,Math.asin(clamp((clearance-h-tip.y)/link,-1,1)))
      target.set(-cos(yaw)*cos(pitch),sin(pitch),sin(yaw)*cos(pitch)).multiplyScalar(link).add(tip)
      temp.copy(hinge)
      temp.x-=link
      segment(10+i,hinge,temp,tip,target)
      tip.copy(target)
      hinge.copy(temp)
    }

    for(let i=0;i<4;i++) {
      const [a,b,c0,d]=legs[i],fore=i<2,side=i%2?1:-1,id=18+i*4
      A.copy(a).applyMatrix4(skin[fore?2:0])
      const pad=paws[i],sole=d.y-model.foot
      const pivot=!!rac||!!ursine&&fore
      const paw=fore&&recline?restPose.paw[i]:0
      const reachArc=paw?restPose.arc[i]*smooth(0,.026,paw)*smooth(1,.974,paw):0
      pad.up.copy(pose.up)
      toeHeading.copy(pose.forward)
      let roll=0,flex=0,planted=true,carpus=0,arc=0,limbPhase=0
      const ref=strideFit?.limbs[i]
      let loadPhase=0,free=0
      const strideX=d.x+(fore?(feline?.017:.002):(key==='shepherd-dog'?-.064:canine?-.026:stepping?0:.012))*H*weight
        +(fore?.476:-.524)*spacing
        +(rac?(fore?running?-.14:-.09:running?.098:.048)*weight*H:0)
        +(ursine?(fore?running?-.414:trotting?-.371:-.318:-.061)*weight*H:0)
      const strideZ=d.z*(1-(fore?(fox?.343:canine?.241:kitten?.207:.179):fox?.052:canine?.061:kitten?-.073:.082)*weight)
        +(ref&&trotting?(fore?-side:side)*(catJog?.035:.022)*weight*H:0)
        // A galloping cat lands with its hind prints outside the forefeet.
        +(running&&feline?side*(fore?-.023:.126)*weight*H:0)
        +(rac?side*(fore?-.056:running?.094:.027)*weight*H:0)
        +(ursine?side*(fore?.097:.051)*weight*H:0)
      if(gait&&weight>0) {
        const duty=timing?timing.duty[i]:(stepping?fore?.526:.541:gait[fore?2:3])+(running?(feline?0:.025):
          persian?.027:kitten?.016:siam?-.011:0)
        // A kitten starts with the hind paws further out and a more
        // lateral sequence. Adult cats track closer to the front prints.
        const lead=timing?-timing.land[i]:running?-track.land[i]:(i%2?.5:0)+(fore?0:hindLead)
        const u=limbPhase=mod(cycleAt+lead,1)
        const t=time+(duty*.5-u)*period
        support(t,strideX,strideZ,world,pad.up,toeHeading,path?.stance?.(i,u,duty,t))
        planted=u<=duty
        if(ursine||rac){
          loadPhase=min(1,u/duty)
          free=planted?0:(u-duty)/(1-duty)
        }
        let lift=0
        if(!planted) {
          const s=(u-duty)/(1-duty),swingTrack=rac?fore?rac.hand:rac.heel:ref?ref.swing:fore?track.front:stepping?catHindStep:track.hind
          const swing=ursine?bearSwing(fore,s,0):(rac||ref)?.001*readTrack(swingTrack,s,0):readTrack(swingTrack,s,0)+(running?
            (fore?.045*bell(.38,1,s):-.146*bell(-.021,.597,s)*smooth(0,.113,s))*trackPower:0)
          support(t+period,strideX,strideZ,target,contactNormal,nextHeading)
          pad.up.lerp(contactNormal,swing).normalize()
          toeHeading.lerp(nextHeading,swing)
          world.lerp(target,swing)
          const wave=sin(s*Math.PI)
          const amount=weight*(stalk?.618:1)
          flex=wave*wave*weight
          arc=smooth(0,.224,s)*(1-smooth(.763,1,s))*weight
          // The roll raises the ankle above the toe. Keep the remaining
          // measured clearance independent of pad length on a wide paw.
          if(ursine){
            lift=H*amount*ursine.gain*max(0,bearSwing(fore,s,1))
            if(!fore){
              roll=-.48*amount*bell(0,.84,s)
              carpus=-.267-.676*wave
            }
          }else if(rac){
            lift=H*amount*rac.lift*max(0,.001*readTrack(swingTrack,s,1))
            carpus=.001*readTrack(swingTrack,s,2)
          }else if(ref){
            const soft=smooth(0,catJog?.254:.177,s)*(1-smooth(.794,1,s))
            const load=amount*trackPower
            roll=clamp(.001*readTrack(swingTrack,s,2),-2.57,.431)*soft*amount*rollScale*(fore?.579:.48)
            lift=H*load*max(0,.001*readTrack(swingTrack,s,1))
          }else{
            roll=readTrack(swingTrack,s,2)*rollScale*amount*(running?(fore?.754:.704):trotting?.663:.609)
            if(!fore&&running)roll*=.461+.539*smooth(.116,.431,s)
            if(stepping&&!fore)roll=readTrack(swingTrack,s,2)*amount*rollScale
            carpus=stepping&&!fore?0:readTrack(swingTrack,s,3)
            if(!fore&&running){
              // A low hock trails the stifle, then folds towards the pad
              // under the abdomen. Keep the ankle behind the knee.
              carpus+=(feline?.368:.484)*bell(-.041,.416,s)
                -(feline?.284:.723)*bell(.315,.948,s)
            }
            if(stepping&&!fore){
              // The reconstructed curve measures total ankle elevation.
              const rollHeight=max(0,sole*(cos(roll)-1)-toeLength[i]*sin(roll))
              lift=max(0,readTrack(swingTrack,s,1)*H*amount-rollHeight)
            }else lift=max(0,readTrack(swingTrack,s,1))*H*amount*(running?(fore?persian?.561:.732:.523):trotting?(fore?.814:.584):fore?.805:.516)
          }
        }
        if(rac){
          // Spread a small heel rise over the end of stance. Keep
          // the digits fixed until the paw is free of the terrain.
          const hold=smooth(fore?.718:.553,1,loadPhase)*(1-smooth(.032,.657,free))
          roll=-weight*((fore?.396:.49)*hold+(fore?.137:.226)*flex)
        }
        if(ursine&&fore){
          // The hand turns inward before taking weight. Hold that yaw
          // throughout stance, even on a changing heading.
          const yaw=ursine.fore[10][5]*.000578*(1-.64*flex)
          toeHeading.applyAxisAngle(pad.up,side*weight*yaw)
          roll=weight*bearRoll(ursine.fore,loadPhase,free)
        }
        local(D,world)
        D.y+=sole+lift+(pivot?0:max(0,sole*(cos(roll)-1)-toeLength[i]*sin(roll)))
        if(!planted)D.z=interpolate(D.z,d.z+side*flex*H*((ref||feline)&&(trotting||running)?fore?-.01:.133:fore?.039:.078),arc)
        if((ref||feline||rac)&&!fore&&!planted&&(trotting||running)){
          // Passing feet share most of their silhouette in the side
          // view. Put only the free hind pad outside the front print.
          // Ease out before touchdown so the held station is unchanged.
          local(temp2,paws[i-2].position)
          const across=side*(D.z-temp2.z)
          const gap=clamp((bandit?.224:feline&&running?.233:.19)*H-across,0,feline||bandit?.219*H:.17*H)
          const near=smooth(.52,.189,Math.abs(D.x-temp2.x)/H)*
            smooth(.392,.118,Math.abs(D.y-sole-temp2.y)/H)
          const u=(limbPhase-duty)/(1-duty)
          D.z+=side*gap*near*weight*smooth(0,.2,u)*(1-smooth(.813,1,u))
        }
      } else if(jumping) {
        const leave=mousing?travel*(fore?-2.793+.088*side:-.112+.112*side)/11.7:spanning?travel*gapLeap.leave[i]:vault?travel*hurdle.leave[i]/36:fore?-.159-.015*side:0
        const touch=mousing?travel*(fore?11.907+.134*side:17.137+.392*side)/11.7:spanning?travel*gapLeap.touch[i]:vault?travel*hurdle.touch[i]/36:travel+(fore?striking?.014*(1+side):.009*side:.105+.012*side)
        const base=time-jumpTime-takeoff
        const before=mousing?smooth(leave,leave+travel*(fore?.173:.145),jumpTime):
          spanning?smooth(leave,leave+travel*(fore?.284:.216),jumpTime):
          vault?smooth(hurdle.leave[i],hurdle.leave[i]+(fore?8:7),tick):smooth(leave,leave+.14,jumpTime)
        const after=mousing?smooth(touch-travel*(fore?.119:.341),touch,jumpTime):
          spanning?smooth(touch-travel*(fore?.226:.418),touch,jumpTime):
          vault?smooth(hurdle.touch[i]-(fore?7:13),hurdle.touch[i],tick):smooth(touch-(striking&&fore?.104:.134),touch,jumpTime)
        const extend=smooth(-0.025,travel*0.78,jumpTime)
        const heel=d.x
        const held=jumpTime<=leave+1e-9
        planted=held||jumpTime>=touch-1e-9
        if(planted) {
          if(held)support(base+.45,heel,d.z,world,pad.up,toeHeading)
          else {
            // Turn in a sequence of planted diagonal pairs with distinct
            // heel lifts. The last station is also the next jump's first.
            const turn=clamp((time-base-2.07)/(cycle-2.15),0,1)*3
            const step=min(2,Math.floor(turn))
            const lag=i===1||i===2?0.44:0.018
            const u=clamp((turn-step-lag)/0.532)
            const a=base+2.07+step*(cycle-2.15)/3
            support(a,heel,d.z,world,pad.up,toeHeading)
            support(a+(cycle-2.15)/3,heel,d.z,target,contactNormal,nextHeading)
            const weight=smooth(0,1,u)
            world.lerp(target,weight)
            pad.up.lerp(contactNormal,weight).normalize()
            toeHeading.lerp(nextHeading,weight)
            world.addScaledVector(pose.up,0.023*scale*bell(0,1,u))
            roll=-0.26*bell(0,0.7,u)
            planted=u===0||u===1
          }
          local(D,world)
          D.y+=sole
        } else {
          support(base+.45,heel,d.z,world,pad.up,toeHeading)
          local(D,world)
          D.y+=sole
          const launchFloor=D.y
          let clearance=0
          const tuck=bell(0.59,1.34,f)
          if(mousing){
            arc=before*(1-after)
            const paired=fore?smooth(.085,.669,f):0
            carpus=fore?dive.frontTilt-.168*paired:dive.backTilt
            target.copy(fore?rib:hip)
            target.x+=H*((fore?dive.frontX-.222*paired-.093*bell(.798,1.101,f):dive.backX)+side*.023)
            target.y-=H*(fore?dive.frontDown+.163*paired:dive.backDown)
            target.z=d.z+side*H*(fore?.035+.084*paired+.036*bell(.808,1.124,f):.051)
          }else if(vault){
            // Preserve a separate humerus, radius and carpus direction (or
            // thigh, shank and hock) even when the paw crosses the elbow.
            // Recompose with this rig's lengths, then solve the actual print.
            const rows=fore?hurdle.front:hurdle.rear
            const u=clamp(fore?(tick+18)/54:(tick+3)/51)
            const lane=i%2*3
            const upper=.001*readTrack(rows,u,lane),lower=.001*readTrack(rows,u,lane+1)
            carpus=-.001*readTrack(rows,u,lane+2)
            const gap=.001*readTrack(rows,u,6)
            const ab=a.distanceTo(b),bc=b.distanceTo(c0),cd=c0.distanceTo(d)
            target.copy(A)
            target.x+=ab*sin(upper)+bc*sin(lower)-cd*sin(carpus)
            target.y-=ab*cos(upper)+bc*cos(lower)+cd*cos(carpus)
            target.z=interpolate(d.z,side*H*gap,fore?.496:.619)
            // The hound's radius and tibia are much longer relative to the
            // proximal bones than those of the shorter-legged variants.
            // Retain pad reach and height as well as the segment directions.
            const slot=i%2?9:7
            const length=.001*readTrack(rows,u,slot)
            const above=.001*readTrack(rows,u,slot+1)
            target.x=interpolate(target.x,(fore?rib:hip).x+H*length,fore?.669:.856)
            clearance=H*max(0,above-.021)+(rise-.8175*H*max(0,f*(1-f)))

            arc=before*(1-after)
          }else if(spanning){
            const lane=fore?4:7
            const length=a.distanceTo(b)+b.distanceTo(c0)+c0.distanceTo(d)
            const x=.001*readTrack(gapLeap.body,stretch,lane)
            const y=.001*readTrack(gapLeap.body,stretch,lane+1)
            carpus=.001*readTrack(gapLeap.body,stretch,lane+2)
            arc=before*(1-after)
            target.copy(A)
            const open=fore?bell(-.476,1.189,f):0
            target.x+=length*(x*(1+.133*open)+side*.036)
            // Keep the moving wrist outside the long hair under the chin.
            const guard=fore?(persian?.182:forest?.105:0)*bell(-.759,.036,f)
              +(persian&&kitten?.065:0)*open:0
            target.y-=length*(y+(fore?.044:.019)+guard)
            target.z=interpolate(d.z,side*H*(fore?.091:.155),.619)
          }else if(fore&&striking){
            // In the side view the two wrists converge at full reach and
            // split again on landing. A frontal kitten view supplies the
            // lateral spread. Approach the planted point only at the end.
            const gap=.001*readTrack(pounceTrack,launch,3)
            const x=.001*readTrack(pounceTrack,launch,1)-side*.357*gap
            const y=.001*readTrack(pounceTrack,launch,2)
            target.set(1.766*x*H,-(.153+.916*y)*H,side*H*.073*bell(.14,1.235,f)).add(A)
          }else target.set((fore?.051+.096*extend:-.163+.132*tuck)*scale,
            (fore?-.076-.064*extend:-.139+.082*extend-.041*tuck)*scale,0).add(A)
          D.lerp(target,before)
          support(base+2.07,heel,d.z,world,contactNormal,nextHeading)
          pad.up.lerp(contactNormal,smooth(0,1,f)).normalize()
          toeHeading.lerp(nextHeading,smooth(0,1,f))
          local(temp2,world)
          temp2.y+=sole
          if(!spanning&&!vault&&!mousing&&fore&&after>0){
            // A ground target is stationary only from contact onwards.
            // Retain the remaining body travel until the wrist opens.
            route(time+touch-jumpTime,then)
            const lead=(then.x-here.x)*c+(then.y-here.y)*s
            temp2.x-=lead*(1-smooth(touch-.037,touch,jumpTime))
          }
          D.lerp(temp2,after)
          if(!vault&&!spanning&&!mousing)D.y+=.019*scale*(bell(0,1,before)+bell(0,1,after))
          D.y=max(D.y,interpolate(launchFloor,temp2.y,smooth(0,1,f)))
          flex=before*(1-after)
          roll=flex*(fore?-0.7+0.43*extend:-1.84+0.86*tuck)
          if(mousing){
            roll=flex*(fore?-.649-.824*carpus:-1.958-.947*carpus)
            const floor=interpolate(launchFloor,temp2.y,smooth(0,1,f))
            const toes=max(0,sole*(cos(roll)-1)-toeLength[i]*sin(roll))
            D.y=greater(D.y,floor+toes+(fore?.016:.081)*H*flex,(fore?.012:.034)*H*flex)
          }
          if(fore&&striking)roll=flex*(-.307+.231*bell(.087,1.18,f))
          if(spanning){
            roll=flex*(fore?-.768-.82*carpus:-1.067-.62*carpus)
            const height=interpolate(launchFloor,temp2.y,smooth(0,1,f))
            const lifting=max(0,sole*(cos(roll)-1)-toeLength[i]*sin(roll))
            D.y=max(D.y,height+lifting+H*.047*flex)
          }
          if(vault){
            const curl=smooth(0,fore?7:11,tick-hurdle.leave[i])*(1-after)
            roll=curl*(fore?-.496-.557*carpus:-1.491-.628*carpus)
            const height=interpolate(launchFloor,temp2.y,smooth(0,1,f))
            const release=smooth(0,3.75,tick-hurdle.leave[i])*smooth(0,5.15,hurdle.touch[i]-tick)
            const tuck=max(0,sole*(cos(roll)-1)-toeLength[i]*sin(roll))
            const lift=release*max(.027*H,clearance)
            D.y=interpolate(height+lift+(fore?.297:.765)*tuck,D.y,flex*(fore?.613:.352))
            // The ruff occupies more of the folded wrist's arc on these builds.
            if(fore)D.y-=H*arc*(pom?.38:chow?.31:bandit?.263:berner?.206:.137)*bell(-17,21,tick)
          }
        }
      } else {
        const step=restPose?.feet[i]??rest
        const seat=restPose?.print[i]??sit
        const bedX=fore&&bed?bed.reach:d.x+(fore?bear?.091:.049:bear?.084:.043)*scale
        const restingX=interpolate(recline?fore?d.x+.077*H:bedX+.133*H:bedX,fore?seatFore:seatHind,seat)
        let px=interpolate(d.x,restingX,step)
        if(paw)px=interpolate(px,a.x+.108*H+(persian?.919:forest?.954:.979)*(a.distanceTo(b)+b.distanceTo(c0)+c0.distanceTo(d)),paw)
        const pz=d.z*(1+interpolate(recline&&fore?.163:.481,fore?.027:.115,seat)*step)+side*H*(.071*paw+.116*reachArc-.052*smooth(.464,1,paw))
        support(time,px,pz,world,pad.up,toeHeading)
        if(recline&&fore)toeHeading.applyAxisAngle(pad.up,side*(.732*(1-paw)-.103*paw)*(1-seat)*step)
        if(paw&&paw<1){
          planted=false
          world.addScaledVector(pose.up,.094*H*reachArc)
          roll=.379*reachArc
        }
        const motion=seat>0&&seat<1?seat:step
        if(restPose&&motion>0&&motion<1){
          const arc=4*motion*(1-motion)
          world.addScaledVector(pose.up,H*(fore?.091:.116)*arc*(seat>0&&seat<1?.481:1))
          roll=-(fore?.211:.14)*arc
          planted=false
        }
        local(D,world)
        D.y+=sole
        if(rear>0&&fore){
          target.set(.044,-.138,.014*side).multiplyScalar(scale).add(A)
          D.lerp(target,rear)
          roll=-.624*rear
          flex=.329*rear
          planted=false
        }else if(washing&&i===1) {
          D.copy(armD)
          roll=-.176-.207*cheek-.051*wash
          toeHeading.copy(pose.forward).addScaledVector(pose.across,-.369).normalize()
          planted=false
        }else if(groom&&i===1) {
          D.copy(nose)
          D.x-=.012*scale;D.y-=.013*scale;D.z=.014*scale
          D.applyMatrix4(skin[4])
          D.y-=scale*(0.012+0.014*(1-wash))
          roll=0.42+0.21*wash
          planted=false
        }
      }
      if(!planted&&jumping){
        const y=ground.point(here.x,here.y,time,temp).sub(pose.position).dot(pose.up)
        D.y=max(D.y,y+sole+max(0,sole*(cos(roll)-1)-toeLength[i]*sin(roll)))
      }
      // Keep the whole paw facing its planted heading, even when the spine
      // is travelling round a bend. Rotate around the ankle on release.
      offset(pad.position,pose,D.x,D.y-sole,D.z)
      contactNormal.set(pad.up.dot(pose.forward),pad.up.dot(pose.up),pad.up.dot(pose.across))
      if(toeHeading.lengthSq()<1e-8)toeHeading.copy(pose.forward)
      foreAxis.set(toeHeading.dot(pose.forward),toeHeading.dot(pose.up),toeHeading.dot(pose.across))
        .projectOnPlane(contactNormal).normalize()
      sideAxis.crossVectors(foreAxis,contactNormal)
      D.y-=sole
      D.addScaledVector(contactNormal,sole)
      target.copy(foreAxis).multiplyScalar(cos(roll)).addScaledVector(contactNormal,sin(roll))
      heel.copy(contactNormal).multiplyScalar(cos(roll)).addScaledVector(foreAxis,-sin(roll))
      if(pivot&&roll){
        // Rotate about the grounded toe. Both components are in the
        // footprint basis, so a change of incline cannot drag the claw.
        D.addScaledVector(foreAxis,toeLength[i]).addScaledVector(target,-toeLength[i])
        D.addScaledVector(heel,sole).addScaledVector(contactNormal,-sole)
        temp.copy(D).addScaledVector(heel,-sole)
        offset(pad.position,pose,temp.x,temp.y,temp.z)
      }
      const transform=skin[id+3].makeBasis(target,heel,sideAxis)
      axis.copy(d).applyMatrix4(transform)
      transform.setPosition(axis.subVectors(D,axis))
      // The scapula slides on the rib cage while the pad travels. The
      // socket and the elbow do not rotate around the same point.
      const excursion=D.x-A.x
      if(ursine&&fore)A.x+=.024*H*weight
      else if(ref&&fore) {
        const slide=H*.001*readTrack(ref.joints,limbPhase,2,true)
        A.x+=interpolate(clamp(excursion,-.158*scale,.158*scale)*.337,slide,drive*.891)
      }else A.x+=clamp(excursion,-.158*scale,.158*scale)*(fore?striking?.276:.337:catJog?.261:.137)*(1-.913*rest)*(1-(fore?.723:.836)*arc)
      A.y+=H*(fore?.052:.018)*flex*trackPower
      if(paw){A.y+=.038*H*reachArc;A.x+=.028*H*paw}
      if(nap&&fore&&!bed)A.y+=H*(short?.041:bear?(anchors.restElbow??.009):bandit?.048:canine?.018:.074)*nap
      if(nap&&!fore)A.y+=H*nap*(siam?kitten?.048:.094:fox?.073:0)
      if(sit&&fore)A.y+=H*(short?.042:bear?.019:bandit?.065:canine?.077:.111)*sit
      if(restPose&&fore)A.y+=H*.095*(rest-restPose.elbows[i])
      const shin=c0.distanceTo(d)
      let tilt=(fore?-.283:chow?-.27:-.449)-flex*(fore?.348:.267)+
        clamp(-excursion/scale*(fore?4.6:3.37),-.64,1.02)-nap*.861
      if(fore&&sit&&!groom)tilt=interpolate(tilt,-.131,sit)
      if(!fore&&(rest||restPose))tilt=interpolate(tilt,-1.271-.219*sit,restPose?.hock??rest)
      if(fore&&bed&&nap){
        if(recline){
          // Solve the folded wrist from elbow height. Using the same
          // angle for every chest lifts the elbow above a Siamese shoulder.
          const tuck=smooth(.324,.939,min(nap,restPose.rib))
          const upper=a.distanceTo(b),forearm=b.distanceTo(c0)
          const drop=-greater(-.876*upper,H*(persian?.166:.127)-A.y-h,.096*H)
          const dx=A.x-D.x-sqrt(max(0,upper**2-drop**2))
          const dy=A.y-D.y-drop
          const d2=dx*dx+dy*dy
          const alpha=Math.acos(clamp((d2+shin**2-forearm**2)/(2*shin*sqrt(max(d2,1e-10))),-.96,.98))
          const folded=clamp(Math.atan2(dx,dy)+alpha,-1.421,.826)
          tilt=interpolate(tilt,folded,tuck)
          if(paw)tilt=interpolate(tilt,-1.36,smooth(0,.241,paw))
        }else tilt=interpolate(tilt,bed.angle,nap)
      }
      if(fore&&restPose&&canid)tilt+=.571*(rest-restPose.elbows[i])
      // The centre of a folded hock still needs room for skin and fur.
      // Keep that clearance without raising a planted paw off the floor.
      if((rest||restPose)&&!fore&&anchors.hockRadius){
        const lift=clamp((anchors.hockRadius-sole)/shin,0,.92)
        tilt=max(tilt,-Math.acos(lift))
      }
      if(ref&&drive){
        const distal=.001*readTrack(ref.joints,limbPhase,0,true)
        const proximal=.001*readTrack(ref.joints,limbPhase,1,true)
        const preferred=trackedTilt(a,b,c0,shin,A,D,fore,distal,proximal,feline)
        tilt=interpolate(tilt,preferred,(fore?.924:.933)*drive)
      }else if(arc)tilt=interpolate(tilt,carpus,vault||mousing||spanning?arc:arc*(fore?.851:.891)*trackPower)
      if(rac&&!fore){
        // A low heel rolls off behind the hip before swinging forward.
        const level=running?-.873:-1.043
        tilt=interpolate(tilt,level+.421*smooth(.464,.979,loadPhase)*(1-smooth(.09,.547,free)),weight*(1-arc))
      }
      if(stepping&&!fore&&weight) {
        const axisBeat=TAU*limbPhase
        const reach=readTrack(catAngles,limbPhase,0,true)*angleUnit
        const ab=readTrack(catAngles,limbPhase,3,true)*angleUnit
        // The socket advances together with its own side of the pelvis.
        // Fine adjustment follows the measured hip rather than the pad.
        const thigh=a.distanceTo(b),axis=2.031+.052*cos(2*axisBeat+.393)-reach
        const slide=H*.06*cos(axisBeat+.333)
        const x=hip.x+a.x-hips.x+slide
        const y=hip.y+a.y-hips.y+.0156*H*cos(axisBeat+.126)
        A.x=interpolate(A.x,x,weight)
        A.y=interpolate(A.y,y,weight)
        A.z+=side*H*weight*(.032*sin(axisBeat+1.079)+.114*(ab-.081))
        const preferred=hindTilt(A,D,thigh,b.distanceTo(c0),shin,limbPhase)
        // Retarget a smaller portion of the hip arc after the effective
        // reach has been set by the ground. Do not prescribe a root path.
        const kneeX=A.x+thigh*sin(axis)
        const kneeY=A.y-thigh*cos(axis)
        target.set(kneeX,kneeY,A.z+side*thigh*sin(ab))
        elbow(b,c0,d,target,D,temp2,true,side,0,false,true)
        const follow=Math.atan2(temp2.x-D.x,temp2.y-D.y)
        tilt=interpolate(tilt,preferred+.191*clamp(follow-preferred,-.26,.26),weight)
      }
      const dz=c0.z-d.z,planar=timing||vault||mousing||spanning?sqrt(max(0,shin*shin-dz*dz)):shin
      C.set(planar*sin(tilt),planar*cos(tilt),dz).add(D)
      const reach=a.distanceTo(b)+b.distanceTo(c0)
      // During compression the scapula glides above the loaded elbow.
      if(fore&&diveMix){
        const pinch=(.391-.027*smooth(.902,1.12,f))*H-A.y+C.y
        A.y+=.5*(pinch+sqrt(pinch*pinch+H*H*.004))*diveMix
      }
      if(fore&&spanning){
        const compression=smooth(.914,1.241,f)*(1-smooth(1.426,1.937,f))
        const pinch=.366*H-A.y+C.y
        A.y+=.5*(pinch+sqrt(pinch*pinch+H*H*.0031))*compression
      }
      if(fore&&!ursine&&(running||vault)){
        // When the carpus comes back under a compact rib cage, allow
        // upward scapular glide before the elbow can fold through itself.
        const pinch=(vault?.075+.26*smooth(22,40,tick):rac?.326:.219)*H-A.y+C.y
        A.y+=.5*(pinch+sqrt(pinch*pinch+H*H*.0031))*(vault?leap:weight)
      }
      if(washing&&i===1) {
        A.copy(armA)
        B.copy(armB)
        C.copy(armC)
      } else if(ursine&&fore&&weight>0){
        bearFore(ursine,i===0,loadPhase,free,weight,legs[i],A,B,C,D)
      } else {
        extend(A,C,D,reach,shin)
        elbow(a,b,c0,A,C,B,fore,side,.51*rest,groom&&i===1,!!gait||vault||mousing||spanning||!fore&&!!(rest||restPose),
          recline&&i===2?.704*restPose.gather:0)
        if(paw&&B.y+h<H*(persian?.209:.169)){
          // Change the bend plane as the elbow opens. The inside of the
          // arm clears the breast before the toes settle on the deck.
          const phase=smooth(0,.154,paw)
          axis.subVectors(C,A).normalize()
          hinge.subVectors(B,A).projectOnPlane(axis)
          const radius=hinge.length()
          temp.copy(B).sub(hinge)
          const y=sqrt(max(1e-8,1-axis.y*axis.y))
          const elbowY=-h+H*(persian?.166:.127)
          const height=clamp((greater(elbowY,B.y,.041*H)-temp.y)/y,-.998*radius,.998*radius)
          target.set(0,1,0).projectOnPlane(axis).normalize()
          sideAxis.crossVectors(axis,target)
          target.multiplyScalar(height).addScaledVector(sideAxis,side*sqrt(max(0,radius*radius-height*height)))
          hinge.lerp(target,phase).setLength(radius)
          B.copy(temp).add(hinge)
        }
      }
      // In projection the near and far paws can merge. Guard against the
      // resulting high-knee solution with a second two-link solve from the
      // thigh to the fixed pad. Preserve the three segment lengths.
      if(gait&&!fore&&B.y>A.y-.317*H){
        const dz=B.z-A.z
        const reach=a.distanceTo(b)
        const drop=min(.59*reach,H*(feline?.181:.216))
        const strength=smooth(.317*H,drop-.074*H,A.y-B.y)
        target.set(sqrt(max(0,reach*reach-dz*dz-drop*drop)),-drop,dz).add(A)
        elbow(b,c0,d,target,D,temp2,true,side,0,false,true)
        if(temp2.y>D.y){
          C.lerp(temp2,strength*smooth(0,.098*H,temp2.y-D.y))
          C.sub(D).setLength(shin).add(D)
          elbow(a,b,c0,A,C,B,false,side,0,false,true)
        }
      }
      if(skin.length>=38) {
        const top=fore?chest:hips
        const root=fore?rib:hip
        const shoulder=axis.subVectors(A,fore?rib:hip).sub(temp.subVectors(a,top))
        shoulder.multiplyScalar(.419).add(root)
        const swing=Math.atan2(B.x-A.x,A.y-B.y)-Math.atan2(b.x-a.x,a.y-b.y)
        delta(34+i,top,shoulder,stepping&&!fore?.684*pelvicRoll:0,fore?-twist:pelvicYaw,.741*slope+(fore&&approach?.166:.36)*swing)
      }
      segment(id,a,b,A,B)
      segment(id+1,b,c0,B,C)
      segment(id+2,c0,d,C,D)
      target.copy(pad.bindToe).applyMatrix4(skin[id+3])
      offset(pad.toe,pose,target.x,target.y,target.z)
      if(bear||key==='raccoon')pad.toeDown=planted
      pad.planted=planted&&!(pivot&&roll)
    }
    return pose
  }
}
