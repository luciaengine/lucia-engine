// The ankle sits behind the line from the leg socket to the digits.
// Build the two exposed sections once per sampler. The original toe
// matrix stays authoritative for grip, water, flight and curved ground.
import { Matrix4, Quaternion, Vector2, Vector3 } from 'three'
import { TAU,followPath,makeFrame,mod,smooth } from './frame.js'
import { pigeonHold,storkStep } from './yard-bird-tracks.js'

// Predict the middle of stance on the same path used by the trunk.
// Read a planted foot at the current surface time, even when the path
// station is in the past. This keeps both yaw and position on the print.
export function birdSteps(model,entry,site,path,phase) {
  const {feet:[x0,y0],width:[az]}=model.anchors
  const length=y0-model.foot
  const wade=entry.habitat==='wade',radius=wade?.39:Math.min(entry.length,.39)
  const pigeon=entry.profile==='pigeon'
  const stride=length*(wade?.923:1.518),duty=wade?.695:pigeon?.679:.606
  const rotate=new Matrix4(),ball=model.anchors.ball[1]
  const toeLength=model.anchors.digit[0]
  const neckRise=pigeon?model.anchors.head[1]-model.anchors.neck[1]:0
  const rate=Math.round(TAU*radius/stride)*.7/TAU
  const at=new Vector2(),lo=new Vector2(),hi=new Vector2(),sample=makeFrame()
  const toe=new Vector3(),landing=new Vector3(),bearing=new Vector3(),turn=new Vector3()
  const footLift=[0,0],support=[true,true]
  let facing=phase
  function print(now,dt,side,station,point,dir) {
    let a
    if(station){
      at.set(station.x,station.z)
      a=station.heading
    }else if(path) {
      const t=now+dt
      followPath(path,t,at);followPath(path,t-.007,lo);followPath(path,t+.007,hi)
      if(!Number.isFinite(at.x+at.y+lo.x+lo.y+hi.x+hi.y))throw new RangeError('Bird path must return finite metre coordinates')
      a=hi.distanceToSquared(lo)>1e-14?Math.atan2(hi.y-lo.y,hi.x-lo.x):facing
    }else{
      const angle=(now+dt)*.7+phase
      at.set(radius*Math.sin(angle),-.49*radius*Math.cos(angle))
      a=Math.atan2(.49*Math.sin(angle),Math.cos(angle))
    }
    const c=Math.cos(a),s=Math.sin(a)
    site.sample(at.x+x0*c-side*s,at.y+x0*s+side*c,now,sample)
    point.copy(sample.position)
    dir.copy(sample.forward).multiplyScalar(c).addScaledVector(sample.across,s)
  }
  return function steps(pose,t,plant,distance,speed,heading) {
    facing=heading??phase
    const travel=(distance==null?t*rate:distance/stride)+phase/TAU
    const weight=speed==null?1:smooth(0,.27*length,speed)
    const period=speed==null?1/rate:stride/Math.max(speed,length*.79)
    if(pigeon&&neckRise>0&&weight>0){
      const theta=.7*t+phase
      const step=speed==null?.35*radius/rate*Math.hypot(Math.cos(theta),.49*Math.sin(theta)):.5*stride
      const dx=pigeonHold(travel)*step*weight
      pose.transforms.head.elements[12]+=dx
      pose.transforms.neck.elements[4]+=dx/neckRise
    }
    pose.support=support
    pose.footLift=footLift
    for(let i=0;i<2;i++){
      const side=az*.334*(i?1:-1),leg=pose.transforms.feet[i]
      const u=mod(travel+i*.5,1),dt=(.5*duty-u)*period
      let x=x0,z=side,lift=0,yaw=0,roll=0
      if(weight>0){
        print(t,dt,side,path?.stance?.(i,u,duty,t+dt),toe,bearing)
        if(u>duty){
          const k=(u-duty)/(1-duty),swing=wade?storkStep(k,0):smooth(0,1,k)
          print(t,dt+period,side,null,landing,turn)
          const span=Math.min(1,toe.distanceTo(landing)/(.61*length))
          toe.lerp(landing,swing)
          bearing.lerp(turn,swing)
          if(wade){
            const pad=weight*span*length*storkStep(k,1)
            // Roll the long toes down while leaving clearance below
            // the lowest claw. Unroll them before taking weight again.
            roll=-Math.asin(Math.min(.794,.592*pad/toeLength))
            lift=pad+toeLength*Math.sin(roll)
          }else lift=weight*span*length*.281*Math.sin(Math.PI*k)**1.68
        }
        toe.sub(pose.position)
        x+=weight*(toe.dot(pose.forward)-x)
        z+=weight*(toe.dot(pose.across)-z)
        yaw=weight*Math.atan2(bearing.dot(pose.across),bearing.dot(pose.forward))
      }
      support[i]=lift===0
      footLift[i]=lift
      leg.makeRotationY(-yaw)
      if(roll)leg.multiply(rotate.makeRotationZ(roll))
      const m=leg.elements
      leg.setPosition(x-ball*m[4],y0+ball*(1-m[5])+(plant?0:lift-toeLength*Math.sin(roll)),z-ball*m[6])
    }
  }
}


// Rotate the digits about the ball after the leg swings clear. Rotating
// about the hip alone leaves the long middle toe pointing at the ground.
// Preserve the loaded talon pose and the ankle of older, one-piece rigs.
export function foldDigits(foot,anchors,angle,k) {
  if(!anchors.digit||k<=0)return
  const m=foot.elements,b=anchors.ball[1],hip=anchors.feet
  const x=m[12]+b*m[4],y=m[13]+b*m[5],z=m[14]
  const target=angle+(-2.976-angle)*k
  foot.makeRotationZ(target)
  foot.setPosition(x+(hip[0]+b*.813-x)*k-b*m[4],
    y+(hip[1]+anchors.width[1]*.139-y)*k-b*m[5],z)
}

// The swan has a separate, shallower flight body. Move the hidden
// thigh socket with the leg folded back against the rump.
export function airLeg(root,width) {
  root.x=-.567*width[2]
  root.y=.059*width[1]
}

export function birdLegs(model,transforms) {
  const {hock,ball,feet,width}=model.anchors
  if(!hock||!ball)return null
  if(transforms&&!transforms.feet){
    transforms.tibia=transforms.shank=null
    return null
  }
  const restA=new Vector3(...feet),restB=new Vector3(...hock),restC=new Vector3(...ball)
  const upper=restB.clone(),lower=restC.clone().sub(restB)
  const a=upper.length(),b=lower.length()
  upper.normalize()
  lower.normalize()
  const axis=new Vector3(),pole=new Vector3(),q=new Quaternion()
  const A=new Vector3(),B=new Vector3(),C=new Vector3()
  if(transforms){
    transforms.tibia=[new Matrix4(),new Matrix4()]
    transforms.shank=[new Matrix4(),new Matrix4()]
  }
  const reach=a+b,fold=Math.abs(a-b)
  const dir=new Vector3()
  function segment(m,bind,start,end){
    q.setFromUnitVectors(bind,dir.subVectors(end,start).normalize())
    m.makeRotationFromQuaternion(q).setPosition(start)
  }
  return function solve(t,tuck=0,afloat=0){
    if(!t.feet)return
    for(let i=0;i<2;i++){
      const side=i?1:-1
      const toes=t.feet[i]
      A.copy(restA)
      A.z=side*width[0]*.334
      if(t.body)A.applyMatrix4(t.body)
      else if(t.neckAir)airLeg(A,width)
      C.copy(restC).applyMatrix4(toes)
      axis.subVectors(C,A)
      const length=axis.length()
      if(length<.000001)axis.set(0,-1,0)
      else axis.divideScalar(length)
      // Let the knee slide inside the feathered thigh. Smoothly approach
      // both limits to keep the hock from reversing at full extension.
      const e=.897*reach,f=fold+.121*reach,r=.089*reach
      const soft=length>e?e+r*(1-Math.exp((e-length)/r)):
        length<f?f-r*(1-Math.exp((length-f)/r)):length
      // Paddling supplies a reachable arc with its own extension limit.
      // Return the hip to the socket continuously as the load comes off.
      const d=soft+afloat*(Math.max(fold,Math.min(length,reach))-soft)
      A.addScaledVector(axis,length-d)
      const along=(a*a+d*d-b*b)/(2*d)
      const radius=Math.sqrt(Math.max(0,a*a-along*along))
      // In a dust hollow the lower leg swings across the breast and
      // its projection can vanish. Keep the bend pointing backwards.
      pole.set(axis.y*(1-tuck)-tuck,-axis.x*(1-tuck)+.17*tuck,side*.116)
        .projectOnPlane(axis).normalize()
      B.copy(A).addScaledVector(axis,along).addScaledVector(pole,radius)
      segment(t.tibia[i],upper,A,B)
      segment(t.shank[i],lower,B,C)
    }
  }
}
