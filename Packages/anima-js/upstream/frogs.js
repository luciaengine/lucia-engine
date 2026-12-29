import { Matrix4, Quaternion, Vector2, Vector3 } from 'three'
import { clamp, makeFrame, orient, smooth, TAU, mod } from './frame.js'
import { readTrack } from './stride-tracks.js'

const Z=new Vector3(0,0,1), Y=new Vector3(0,1,0),route=0.17
const profiles={
  'common-frog': { period:5.4,hop:0.102,height:0.035,duration:0.52,settle:0.13 },
  'tree-frog': { period:4.8,hop:0.083,height:0.034,duration:0.42,settle:0.11 },
  'marsh-frog': { period:6.1,hop:0.142,height:0.046,duration:0.59,settle:0.17 },
}

// Marked in profile at four-frame intervals. Hip-to-eye inclination,
// ankle distance and slope, toe angle, wrist bearing and wrist reach.
// Angles in mrad, distances relative to hip-to-eye length x 1000.
// The footage is slowed down. Only pose order drives this chart.
const hop=[
  [  530,  320, -760,  830,  -50,  420],
  [  482,  368, -928,  550,   30,  380],
  [  478,  500, -902,  210,  110,  348],
  [  435,  638, -842,   75,  392,  363],
  [  398,  865, -747, -150,  630,  385],
  [  330,  850, -660, -270,  840,  430],
  [  257,  903, -627, -530,  830,  367],
  [  190,  843, -560, -630,  783,  407],
  [  130,  570, -430, -670,  770,  400],
  [   70,  497, -273, -247,  663,  510],
  [  -50,  363,  -93,   -7,  697,  537],
  [ -100,  280,  210,  290,  830,  610],
  [ -217,  230,  267,  447,  633,  440],
  [ -210,  223,  133,  647,  573,  347],
  [ -110,  270, -320,  830,  110,  280]
]

// Solve the elbow or knee on the intersection of two spheres. Each
// segment keeps its rest length and the pole follows its original side.
function limb(pivots,transforms,first,second,last){
  const root=pivots[first],hinge=pivots[second],end=pivots[last]
  const u=hinge.clone().sub(root),v=end.clone().sub(hinge)
  const l=u.length(),r=v.length()
  u.normalize();v.normalize()
  const ray=new Vector3(),pole=ray.clone(),joint=ray.clone(),to=ray.clone()
  const q=new Quaternion()
  return (goal,fold)=>{
    ray.subVectors(goal,root)
    const dLen=Math.max(ray.length(),Math.abs(l-r)+1e-6)
    // Approach full reach with a soft limit. The knee pole stays
    // defined through the last few degrees of straightening.
    const cap=(l+r)*.996,zone=.108*cap
    const length=dLen>cap-zone?cap-zone*Math.exp((cap-zone-dLen)/zone):dLen
    ray.normalize()
    goal.copy(root).addScaledVector(ray,length)
    pole.copy(u)
    pole.y+=fold
    pole.projectOnPlane(ray).normalize()
    const mid=(l*l-r*r+length*length)/(2*length)
    joint.copy(root).addScaledVector(ray,mid).addScaledVector(pole,Math.sqrt(Math.max(0,l*l-mid*mid)))
    q.setFromUnitVectors(u,to.subVectors(joint,root).normalize())
    transforms[first].makeRotationFromQuaternion(q).setPosition(root)
    q.setFromUnitVectors(v,to.subVectors(goal,joint).normalize())
    transforms[second].makeRotationFromQuaternion(q).setPosition(joint)
  }
}

function legsFor(name,side,pivots,transforms,size){
  const hind='hind-'+name,ankle='hindfoot-'+name
  const fore='fore-'+name,palm='palm-'+name
  const rear=limb(pivots,transforms,hind,'shank-'+name,ankle)
  // Older packs have one rigid arm per side.
  const arm=pivots[palm]&&limb(pivots,transforms,fore,'radius-'+name,palm)
  const hip=pivots[hind],shoulder=pivots[fore],end=new Vector3(),rotation=new Matrix4()
  const wrist=arm&&pivots[palm].clone().sub(shoulder)
  const pin=end.clone(),toeOffset=new Vector3(.03687,-.00325,side*.00693).multiplyScalar(size)
  const contact=toeOffset.clone().add(pivots[ankle])
  return (guide,backGround,frontGround)=>{
    const {stretch,slope,toe,swing,reach,pitch,weight,drop,release,catching}=guide
    const c=Math.cos(pitch),s=Math.sin(pitch)
    end.copy(pivots[ankle])
    // Keep the ankle behind the hip through push-off. Fold before the
    // hands reach the landing, while the body continues on its parabola.
    const distance=size*(.0136+.045*stretch)
    end.x+=(hip.x-distance*Math.cos(slope)-end.x)*weight
    end.y+=(hip.y-distance*(1-.241*release)*Math.sin(slope)-end.y)*weight+backGround
    end.z-=side*size*.0104*stretch
    if(release<1){
      // Hold the middle toe at its launch station as the knee unfolds.
      const turn=guide.depart
      const x=guide.flat?contact.x-guide.depart:contact.x*Math.cos(turn)-(route-contact.z)*Math.sin(turn)
      const z=guide.flat?contact.z:contact.z+(route-contact.z)*(1-Math.cos(turn))-contact.x*Math.sin(turn)
      pin.set(x,contact.y+backGround-guide.rise,z).sub(toeOffset).applyAxisAngle(Z,-pitch)
      end.lerp(pin,1-release)
    }
    end.y=Math.max(end.y,(backGround-drop+.00387*size-s*end.x)/c)
    rear(end,.49*stretch)
    // The metatarsus rolls off the surface before trailing the ankle.
    // Limit downward flex by the room below the joint, including pitch.
    const room=drop+s*end.x+c*end.y-backGround
    const swingClearance=1-.64*smooth(.274,.551,guide.phase)*smooth(.795,.587,guide.phase)
    const flex=Math.min(.531*toe,.956,Math.asin(clamp((room/size-.00386)/.040,0,.891)))*swingClearance
    const yaw=release*toe*(1.076-.413*smooth(.513,.877,guide.phase))
    transforms[ankle].makeRotationZ(-pitch)
      .multiply(rotation.makeRotationY(-side*yaw)).multiply(rotation.makeRotationZ(-flex)).setPosition(end)
    if(!arm){
      transforms[fore].makeRotationZ(.51*swing).setPosition(end.copy(shoulder).addScaledVector(Y,frontGround))
      return
    }
    end.copy(wrist).applyAxisAngle(Z,swing)
    end.x*=reach;end.y*=reach
    end.add(shoulder)
    if(catching>0){
      const turn=guide.arrive
      const x=guide.flat?pivots[palm].x+guide.arrive:pivots[palm].x*Math.cos(turn)+(route-pivots[palm].z)*Math.sin(turn)
      const z=guide.flat?pivots[palm].z:pivots[palm].z+(route-pivots[palm].z)*(1-Math.cos(turn))+pivots[palm].x*Math.sin(turn)
      pin.set(x,pivots[palm].y+frontGround-guide.rise,z).applyAxisAngle(Z,-pitch)
      end.lerp(pin,catching)
    }
    const floor=(frontGround-drop+.00179*size-s*end.x)/c
    end.y=Math.max(floor,end.y+frontGround*(1-catching))
    arm(end,0)
    // A flat palm catches the landing. The digits point down only while
    // clear of the surface.
    const clearance=drop+s*end.x+c*end.y-frontGround
    const point=Math.min(.59*weight,Math.max(0,(clearance/size-.00179)/.015))
    transforms[palm].makeRotationZ(-pitch-point).setPosition(end)
  }
}

export function makeFrog({model,ground,phase=0}={}) {
  const spec=profiles[model?.key]
  if(!spec||!Number.isFinite(phase)||!Number.isFinite(model.foot)||typeof ground?.sample!=='function')
    throw new TypeError('Expected a frog, a sampled ground surface and a finite phase')
  const pivots={},transforms={}
  for(const p of model.parts){
    if(!p.pivot?.isVector3) throw new TypeError('Invalid frog pivot')
    pivots[p.part]=p.pivot
    transforms[p.part]=new Matrix4().setPosition(p.pivot)
  }
  const size=model.span/0.084
  const pose={...makeFrame(),seconds:0,phase,flight:0,rise:0,pitch:0,bank:0,transforms,uv:new Vector2()}
  const base=makeFrame(),sample=makeFrame(),heading=new Vector3(),temp=new Vector3()
  const guide={pitch:0,weight:0,slope:0,stretch:0,toe:0,swing:0,reach:0,drop:0,
    phase:0,flat:false,depart:0,arrive:0,rise:0,release:0,catching:0}
  const legs=[-1,1].map(side=>legsFor(side<0?'left':'right',side,pivots,transforms,size))
  const start=0.34,duration=spec.duration/spec.period,end=start+duration
  return frame=>{
    const t=pose.seconds=frame.seconds
    if(!Number.isFinite(t)) throw new TypeError('Expected finite frame seconds')
    const clock=t/spec.period+phase/TAU,u=frame.hopPhase==null?mod(clock,1):
      start+clamp(frame.hopPhase,-0.79,1.44)*duration
    const travel=clamp((u-start)/duration),air=4*travel*(1-travel)
    // Only the airborne phase advances the ground track.
    const angle=(Math.floor(clock)+travel)*spec.hop/route+phase
    const cs=Math.cos(angle),sn=Math.sin(angle)
    pose.uv.set(route*sn,route*(1-cs))
    ground.sample(pose.uv.x,pose.uv.y,t,base)
    heading.copy(base.forward).multiplyScalar(cs).addScaledVector(base.across,sn)
    orient(pose,base.up,heading)
    const prep=smooth(start-0.084,start,u)*(1-smooth(start,start+0.037,u))
    const land=smooth(end-0.015,end,u)*(1-smooth(end,end+spec.settle,u))
    const crouch=0.0025*size*(prep+land)
    pose.rise=frame.hopRise??spec.height*air
    pose.flight=air
    const weight=smooth(0,.106,travel)*smooth(1,.831,travel)
    const pitch=pose.pitch=weight*.704*(.001*readTrack(hop,travel,0)-.311)
    guide.pitch=pitch;guide.weight=weight
    guide.stretch=weight*clamp((readTrack(hop,travel,1)-320)/583)
    guide.slope=-.001*readTrack(hop,travel,2)-pitch
    guide.toe=weight*(Math.PI*.5-.001*readTrack(hop,travel,3))
    guide.swing=weight*(.001*readTrack(hop,travel,4)+.05)
    guide.reach=1+weight*clamp((readTrack(hop,travel,5)-420)/510,-.19,.318)
    guide.drop=pose.rise-model.foot
    guide.phase=travel
    // The local loop follows an arc. A wildlife jump uses the actual
    // straight take-off and landing stations, including short strikes.
    guide.flat=frame.hopDistance!=null
    const path=guide.flat?frame.hopDistance:spec.hop/route
    guide.depart=travel*path
    guide.arrive=(1-travel)*path
    guide.rise=pose.rise
    guide.release=smooth(.192,.462,travel)
    guide.catching=smooth(.719,.906,travel)
    pose.position.copy(base.position).addScaledVector(base.up,guide.drop)
    const breath=Math.sin(3.21*t+phase)
    transforms.body.makeScale(1,1+0.017*breath,1).setPosition(0,-crouch,0)
    transforms.throat.makeScale(1,1+0.135*breath,1+0.036*breath)
      .setPosition(temp.copy(pivots.throat).addScaledVector(Y,-crouch))
    transforms.head.makeRotationZ(0.033*Math.sin(t*2.56+phase)+0.085*prep-0.071*land)
      .setPosition(temp.copy(pivots.head).addScaledVector(Y,-crouch))
    function height(x,z) {
      ground.sample(pose.uv.x+cs*x-sn*z,pose.uv.y+sn*x+cs*z,t,sample)
      return temp.subVectors(sample.position,base.position).dot(base.up)*(1-air)
    }
    for(let i=0;i<2;i++){
      const side=i*2-1
      legs[i](guide,height(-.027*size,side*.031*size),height(.019*size,side*.023*size))
    }
    pose.state=air>0?'leaping':prep>0.42?'crouching':land>0.31?'landing':'resting'
    pose.action=air>0?'Leaping':prep>0.42?'Crouching':land>0.31?'Settling':'Watching'
    return pose
  }
}
