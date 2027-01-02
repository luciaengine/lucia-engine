import {Matrix4,Quaternion,Vector2,Vector3} from 'three'
import {clamp,makeFrame,mod,odometer,orient,smooth,TAU} from './frame.js'
import {solver} from './joints.js'

const {sin,cos,hypot,sqrt,max,min,atan2,abs,floor}=Math
// Lizards take one stride per .72 snout-vent lengths, close to the .71 that
// Van Damme et al. (1998, table 3) give for 2 SVL/s. A fixed length keeps the
// phase a function of distance alone, so it stays continuous at any speed.
const lizardStride=.72
// Their duty factor for P. h. hispanica, 10^-.05 * v^-.25 with v in SVL/s.
// Held at .749 below a walk of 2 SVL/s and at .472 above 12.75.
const lizardDuty=v=>.8913*clamp(v,2,12.75)**-.25
// Peak pitch of a foot that rolls off over its leading toe, in radians, and
// the phase that turns each girdle towards its reaching limb. Both are fitted.
const peel={fore:1.02,hind:.79},girdleLead=.48
const style={
  // The second entry is in SVL for lizards, in metres for the limbless.
  'sand-lizard':[.104,lizardStride,.25,3.21],
  'wall-lizard':[.14,lizardStride,.29,2.88],
  'slow-worm':[.043,.044,.52,3.71],
  'grass-snake':[.266,.071,.962,4.59],
  'smooth-snake':[.139,.066,.829,3.86],
  // Calibrated against the segmented 13-frame midline series from
  // the adder clip in docs/MOTION.md. Mean and peak offsets are .026 and .095 body lengths.
  adder:[.128,.054,.39,4.04]
}
const v=a=>new Vector3(...a)
const angular=a=>atan2(sin(a),cos(a))
const working=(t,active)=>{
  const cycle=active+1.482,ramp=.311
  const lap=floor(t/cycle),u=mod(t,cycle)
  const leading=max(0,ramp-u)
  const trailing=max(0,u-active+ramp)
  return lap*(active-ramp)+(u>=active?active-ramp:
    u-.5*ramp+(leading*leading-trailing*trailing)/(2*ramp))
}
// Small, frame-guided pose tracks keep the head independent of the body wave.
// The wall-lizard keys follow the side/front alternation visible at 1 s
// samples of the Ljubljana wall lizard (58–64 s). An 8 s loop repeats
// the observed scan timing with a restrained, mirrored turn.
const wallHeadTrack=[[0,-.27],[.65,.18],[1,.38],[2,.34],[2.75,.05],[3.3,-.28],
  [4,-.32],[4.65,.13],[5.1,.38],[6,.34],[6.75,.05],[7.3,-.25],[8,-.27]]
// The slow-worm briefly lifts its head and forward neck in the 10–16 s
// section of the recording in docs/MOTION.md, then lowers them before moving on.
const slowHeadTrack=[[0,0],[7,0],[9,.15],[10,.47],[12,.78],[14,.76],[16,.42],[18,.04],[22,0],[24,0]]
function sampleTrack(points,time,period) {
  const u=mod(time,period)
  for(let i=1;i<points.length;i++) {
    const a=points[i-1],b=points[i]
    if(u<=b[0])return a[1]+(b[1]-a[1])*smooth(a[0],b[0],u)
  }
  return points.at(-1)[1]
}

export function makeReptile({model,ground,path,phase=0}={}) {
  const anchors=model?.anchors,tuning=style[model?.key]
  if(!tuning||!Number.isFinite(phase)||!ground?.sample||!ground.point||path!=null&&typeof path!=='function')
    throw new TypeError('Expected a reptile, finite phase, terrain and an optional path')
  const [speed,length,curve,active]=tuning
  const {spineCount:n,skin:count,skinPoints,limbs,headBone,jawBone,tongueBone,lidBones}=anchors
  if(!(n>=32&&count===skinPoints.length&&n+4+3*limbs.length===count))
    throw new TypeError('Incomplete reptile skeleton')
  const rest=skinPoints.map(v),skin=Array.from({length:count},()=>new Matrix4())
  const {delta,segment}=solver(skin),span=model.span,foot=model.foot
  const lizard=limbs.length>0,slow=model.key==='slow-worm'
  const svl=anchors.snout[0]-anchors.tailBase[0],step=lizard?length*svl:length
  // The foot rolls over whichever toe reaches furthest forward.
  const legs=limbs.map(l=>{
    const tip=l.toes.reduce((a,b)=>b[0]>a[0]?b:a),[x,y]=l.rest[2]
    return {...l,rest:l.rest.map(v),lead:l.front?.284:.332,
      peel:l.front?peel.fore:peel.hind,toe:tip[0]-x,rise:y-tip[1]}
  })
  const pose=Object.assign(makeFrame(),{phase,seconds:0,flight:0,bank:0,pitch:0,stride:0,
    skin,uv:new Vector2(),state:'resting',action:'Resting'})
  const front=anchors.headX,neck=anchors.head[0]
  const pivots=rest.slice(0,n).map(p=>p.clone())
  const turns=new Float64Array(n-1)
  // A lizard's trunk bends between two girdles that both follow the route.
  const [hipX,shoulderX]=lizard?[false,true].map(f=>limbs.find(l=>l.front===f).rest[0][0]):[0,0]
  const center=rest.slice(0,n).findIndex(p=>p.x>=hipX)
  const base=makeFrame(),sole=makeFrame(),uv=new Vector2(),before=uv.clone(),after=uv.clone()
  const spot=uv.clone()
  const at=new Vector3(),direction=at.clone(),local=at.clone(),world=at.clone(),tmp=at.clone(),scale=at.clone()
  const axis=at.clone(),normal=at.clone(),pole=at.clone(),A=at.clone(),B=at.clone(),C=at.clone()
  const parent=new Matrix4(),m=new Matrix4(),groundQ=new Quaternion()
  const travel=t=>working(t+phase*.192+.221,active)*speed
  const walked=odometer()
  const radius=lizard?.156:min(.315,span*.597)
  function circuit(s,out) {
    const a=phase+s/radius
    return out.set(radius*sin(a),radius*((lizard?1:.246)-cos(a)))
  }
  function route(t,out) {
    if(!path)return circuit(travel(t),out)
    const result=path(t,out)
    if(result&&result!==out) {
      if(Array.isArray(result))out.fromArray(result)
      else out.copy(result)
    }
    if(!Number.isFinite(out.x+out.y)) throw new RangeError('Reptile path must return finite metre coordinates')
    return out
  }
  function heading(t,fallback) {
    route(t-.005,before);route(t+.005,after)
    if(after.distanceToSquared(before)<1e-14)return fallback
    return atan2(after.y-before.y,after.x-before.x)
  }
  function toPose(p,out) {
    tmp.subVectors(p,pose.position)
    return out.set(tmp.dot(pose.forward),tmp.dot(pose.up),tmp.dot(pose.across))
  }
  let x,z,dx,dz,time,course
  function onGround(u,w,y,out) {
    ground.point(x+u*dx-w*dz,z+u*dz+w*dx,time,world)
    toPose(world,out)
    out.y+=y-foot
  }
  // Find the body station a signed distance along the route. Searching by
  // distance instead of time leaves a print in place while the host speeds
  // up or brakes. Beyond the search window the route continues straight.
  let pace
  function locate(distance,out) {
    const want=abs(distance),way=distance<0?-1:1,limit=6
    let lo=0,hi=limit,near=0,far=0,t=min(limit,want/max(pace,1e-6)),left=want
    for(let i=0;i<12&&want>0;i++) {
      route(time+way*t,out)
      const u=out.x-x,w=out.y-z,chord=hypot(u,w)
      // Length of the arc that leaves the present course and meets this chord.
      const bend=chord>1e-9?(u*dz-w*dx)/chord:0,d=chord*(1+bend*bend/6)
      left=want-d
      if(abs(left)<1e-7||left>0&&t===limit)break
      if(left>0) {lo=t;near=d}
      else {hi=t;far=d}
      const k=far?clamp((want-near)/(far-near),.06,.94):0
      t=far?lo+(hi-lo)*k:min(limit,t*min(4,want/max(d,1e-9)))
    }
    if(!want)out.set(x,z)
    const a=heading(time+way*t,course)
    out.x+=way*left*cos(a);out.y+=way*left*sin(a)
    return a
  }
  // Fore and hind feet follow the bend of the route, as the trunk does.
  function support(progress,distance,w,out) {
    let a
    if(path) a=locate(distance-progress,spot)
    else {
      a=phase+distance/radius
      circuit(distance,spot)
    }
    ground.sample(spot.x-sin(a)*w,spot.y+cos(a)*w,time,sole)
    out.copy(sole.position)
    return a
  }
  function lizardYaw(x,wave,weight) {
    const u=(front-x)/span,tail=smooth(.4,.99,u)
    return (.13+.87*weight)*curve*(1+1.89*tail)*sin(wave-TAU*u*1.61)+
      tail*.335*sin(.838*wave-5.31*u+phase)
  }
  return input=>{
    time=input?.seconds
    if(!Number.isFinite(time))throw new TypeError('Expected finite elapsed seconds')
    route(time,uv);pose.uv.copy(uv)
    x=uv.x;z=uv.y
    course=path?heading(time,input.heading??phase):phase+travel(time)/radius
    pace=path?after.distanceTo(before)*100:100*(travel(time+.005)-travel(time-.005))
    const weight=smooth(.0002,.028,pace)
    const moving=pace>.0007
    const travelled=path?walked(time,pace):travel(time)
    const progress=path?input.pathDistance??travelled:travelled
    const cycle=progress/step
    // The clips show long still periods between head movements. Their frame
    // cadence does not resolve chest expansion reliably, so respiration stays
    // a low-amplitude proxy at the slower visible timescale.
    const breath=.5+.5*sin(TAU*time*(lizard?.17:slow?.12:.105)+phase)
    const breathing=2*breath-1
    const phaseTurn=phase/TAU*(lizard?8:24)
    const scan=lizard?
      sampleTrack(wallHeadTrack,time+phaseTurn,8)*(model.key==='sand-lizard'?.72:1):
      sin(TAU*time/14+phase)*.078+.035*sin(TAU*time/7.8+phase*.57)
    const alert=clamp(input.alarm??0)
    const watch=1-weight
    const look=scan*(.273+.87*watch)*(1-.9*alert)
    const headLift=slow?.235*sampleTrack(slowHeadTrack,time+phaseTurn,24):0
    const lift=smooth(.036,.395,watch)*(.051+.068*breath)+headLift+.11*alert
    const nudge=clamp(input.bite??0)
    const nod=lift+.018*breathing-.243*nudge
    pose.seconds=time;pose.breath=breath;pose.headLook=look;pose.stride=weight
    pose.state=moving?lizard?'walking':'slithering':'resting'
    pose.action=moving?lizard?'Scuttling':'Slithering':'Pausing'
    dx=cos(course);dz=sin(course)
    ground.sample(x,z,time,base)
    direction.copy(base.forward).multiplyScalar(dx).addScaledVector(base.across,dz)
    orient(pose,base.up,direction)
    pose.position.copy(base.position).addScaledVector(pose.up,-foot)
    parent.makeBasis(pose.forward,pose.up,pose.across).setPosition(pose.position).invert()
    // The individual phase may not pull a lizard's girdles out of step.
    const wave=lizard?TAU*(cycle+girdleLead):phase+TAU*(progress/(span*(slow?.716:.517)))
    const neckRow=rest.findIndex(p=>p.x>=neck)
    // Integrate unit tangents, never displace a straight cylinder sideways.
    // The projected length shortens as the S-curve gets deeper. Distances
    // between adjacent stations are preserved throughout the bend.
    let sway=0
    if(lizard) {
      let rows=0
      for(let i=0;i<n-1;i++) {
        const x=.5*(rest[i].x+rest[i+1].x)
        if(x>hipX&&x<shoulderX) {sway+=lizardYaw(x,wave,weight);rows++}
      }
      sway/=rows
    }
    for(let i=0;i<n-1;i++) {
      const along=.5*(rest[i].x+rest[i+1].x)
      const u=(front-along)/span
      const window=1-smooth(neck-span*.121,neck,along)
      let yaw
      if(lizard) {
        // Take out the mean yaw of the trunk, or the shoulders would swing
        // sideways out of reach of the planted forefeet.
        yaw=lizardYaw(along,wave,weight)-sway
      } else {
        const flip=slow?1.39:1.829
        const phaseLag=TAU*u*flip
        const ripple=sin(wave-phaseLag+.246*sin(.716*wave-3.1*u))
        yaw=curve*(.68+.304*weight)*ripple*(.496+.504*smooth(.06,.27,u))
        yaw+=.18*sin(.34*wave-u*4.43)
      }
      // A host route supplies the slowly varying bend under this wave.
      const offset=path&&moving?clamp(along/pace,-2.14,2.14):0
      const tangent=path&&moving?clamp(angular(heading(time+offset,course)-course),-.638,.638):
        lizard&&!path?clamp(along/radius,-.638,.638):0
      turns[i]=window*(yaw+tangent)+(1-window)*look
    }
    pivots[center].set(rest[center].x,0,0)
    for(const dir of [-1,1]) {
      for(let j=center+dir;j>=0&&j<n;j+=dir) {
        const prev=j-dir,t=turns[min(prev,j)],length=rest[j].x-rest[prev].x
        pivots[j].set(pivots[prev].x+length*cos(t),0,pivots[prev].z+length*sin(t))
      }
    }
    for(let i=0;i<n;i++) {
      const r=rest[i],p=pivots[i]
      const middle=lizard?smooth(-.041,.014,r.x):.34
      const rise=middle*(lizard?.00107:.00053)*breathing+
        smooth(neck-span*.117,neck,r.x)*lift*(lizard?.017:.023)
      onGround(p.x,p.z,r.y+rise,p)
    }
    const anchor=max(1,neckRow-1)
    for(let i=0;i<n;i++) {
      const r=rest[i],p=pivots[i]
      if(i>=anchor) {
        // Keep eyes, jaw and tongue on the same rigid skull as its plates.
        if(i===anchor)delta(anchor,r,p,0,-look,nod)
        else skin[i].copy(skin[anchor])
        continue
      }
      const a=pivots[max(0,i-1)],b=pivots[i+1],a0=rest[max(0,i-1)],b0=rest[i+1]
      const tilt=atan2(b.y-a.y,hypot(b.x-a.x,b.z-a.z))-atan2(b0.y-a0.y,b0.x-a0.x)
      const turn=atan2(b.z-a.z,b.x-a.x)
      delta(i,r,p,0,-turn,tilt,scale.set(1,1+.008*breathing,1+.014*breathing))
    }

    const skull=skin[headBone]
    const jaw=rest[jawBone]
    delta(jawBone,jaw,jaw,0,0,-.013*breath-.094*nudge).premultiply(skull)
    const flickAt=mod(time+phase*.389,lizard?4.439:2.983)
    const flick=smooth(.19,.254,flickAt)*(1-smooth(.393,.513,flickAt))
    const fork=rest[tongueBone]
    delta(tongueBone,fork,fork,0,.099*flick*sin(37*time),flick*(-.071+.176*sin(53*time)),
      scale.set(.01+.99*flick,.48+.52*flick,.117+.883*flick)).premultiply(skull)
    const turnAt=mod(time+.561*phase,4.813)
    const blink=(lizard||slow)?smooth(.674,.727,turnAt)*(1-smooth(.743,.806,turnAt)):0
    for(const id of lidBones) {
      const p=rest[id]
      delta(id,p,p,0,0,0,scale.set(1,1-.93*blink,1)).premultiply(skull)
    }
    // Hold each print from touchdown until toe-off. The heel peels away
    // first, over the leading toe, which lets a slow foot trail further.
    // The sample under the ankle also sets the palm's orientation.
    const duty=lizardDuty(pace/svl),still=path&&!moving&&input.pathDistance==null
    for(const l of legs) {
      const [a,b,c]=l.rest,[upper,lower,pad]=l.bones
      const slot=clamp((a.x-rest[0].x)/span,0,1)*(n-1),lo=min(n-2,floor(slot))
      A.copy(a).applyMatrix4(skin[lo]).lerp(at.copy(a).applyMatrix4(skin[lo+1]),slot-lo)
      const beat=mod(cycle+l.phase,1),swing=smooth(duty,1,beat)
      // Touchdown leads the neutral station by a fixed share of the stride.
      // A change of duty may not drag a planted foot.
      let roll=0,yaw
      if(still) yaw=support(progress,progress+c.x,c.z,world)
      else {
        const distance=progress+c.x+(l.lead-beat)*step
        yaw=support(progress,distance,c.z,world)
        roll=beat>duty?1-smooth(0,.73,swing):smooth(.54*duty,duty,beat)
        if(beat>duty) {
          normal.copy(sole.up)
          const next=support(progress,distance+step,c.z,at)
          sole.up.lerpVectors(normal,sole.up,swing).normalize()
          world.lerp(at,swing)
          yaw+=angular(next-yaw)*swing
          const clear=weight*sin(Math.PI*swing)
          world.addScaledVector(sole.up,step*(.2-.17*duty)*clear)
          world.addScaledVector(pose.across,l.side*step*.107*clear)
        }
      }
      // Every chart sample shares one forward axis, up to the ground slope.
      direction.copy(sole.forward).multiplyScalar(cos(yaw)).addScaledVector(sole.across,sin(yaw))
      const tilt=l.peel*roll
      orient(sole,sole.up,direction)
      world.addScaledVector(sole.forward,l.toe*(1-cos(tilt))+l.rise*sin(tilt))
        .addScaledVector(sole.up,l.toe*sin(tilt)+l.rise*cos(tilt)+c.y-foot-l.rise)
      orient(sole,sole.up,sole.forward,0,-tilt)
      toPose(world,C)
      const ab=a.distanceTo(b),bc=b.distanceTo(c)
      axis.subVectors(C,A)
      const length=max(1e-6,axis.length())
      axis.divideScalar(length)
      const d=clamp(length,abs(ab-bc)+.0001,ab+bc-.0001)
      const reach=(ab*ab-bc*bc+d*d)/(2*d)
      pole.set(l.front?-1:1,.233,l.side*.53).projectOnPlane(axis).normalize()
      B.copy(A).addScaledVector(axis,reach*length/d).addScaledVector(pole,sqrt(max(0,ab*ab-reach*reach)))
      segment(upper,a,b,A,B)
      segment(lower,b,c,B,C)
      m.makeBasis(sole.forward,sole.up,sole.across).premultiply(parent)
      groundQ.setFromRotationMatrix(m)
      local.copy(C).sub(at.copy(c).applyQuaternion(groundQ))
      skin[pad].makeRotationFromQuaternion(groundQ).setPosition(local)
    }
    return pose
  }
}
