import {Matrix4,Quaternion} from 'three'
import {clamp,makeFrame,makeSurface,mod,orient,smooth,TAU} from './frame.js'
import {fallowWalk} from './hoof-tracks.js'
import {readTrack} from './stride-tracks.js'
import {vec,mix} from './stag-shape.js'
import {alertNeck,alertPoll,chin,dock,ear,earAxis,eye,eyeFrame,legs,lip,neck,pitch,poll,
  HEAD,JAW,EAR,EYE,IRIS,LID,TAIL,LEG,WITHERS,THROAT,NAPE,JOINTS} from './stag-skeleton.js'

const {min,max,sin,cos,atan2,hypot,sqrt,PI,floor}=Math
const STRIDE=4/3,RETREAT=7.5,TURN=1.315,SWING=.344
export const drinkingDuration=18
const pulse=(a,b,t)=>sin(PI*clamp((t-a)/(b-a)))**2
const blink=(t,start)=>smooth(start,start+.077,t)*smooth(start+.192,start+.093,t)
const matrix=()=>new Matrix4()
const axisY=vec(0,1,0),axisZ=vec(0,0,1)
const tailTip=vec(-.725,1.078,0)
const ears=[ear(-1),ear(1)],pinnae=[earAxis(-1),earAxis(1)]
const eyes=[eye(-1),eye(1)],orbits=[eyeFrame(-1),eyeFrame(1)]
function tangent(i,k,track=neck) {
  const a=track[max(0,i-1)],b=track[min(9,i+1)]
  return atan2(b[k+1]-a[k+1],b[k]-a[k])
}
const restNeck=neck.map(([x0,y0,x1,y1,r,x2,y2,x3,y3],i)=>{
  const [u,v,x,y,width]=alertNeck[i]
  const tilt=atan2(x1-x0,y0-y1),depth=hypot(x1-x0,y1-y0)
  const angle=atan2(x3-x2,y2-y3)-tilt,alertAngle=atan2(x-u,v-y)-tilt
  const rest=tangent(i,2),slope=tangent(i,0)
  return {
    center:vec((x0+x1)/2,(y0+y1)/2),low:vec((x2+x3)/2,(y2+y3)/2),high:vec((u+x)/2,(v+y)/2),
    keel:vec(x1,y1),crest:vec(x0,y0),tangent:vec(cos(slope),sin(slope)),
    bend:mix(angle,tangent(i,7)-rest,.72),raise:mix(alertAngle,tangent(i,2,alertNeck)-rest,.72),
    angle,alertAngle,
    scale:hypot(x3-x2,y3-y2)/depth,alertScale:hypot(x-u,y-v)/depth,breadth:width/r
  }
})

// Integrate a tangent field once, in stride units. Shorter steps in the
// turn keep the inside forefoot under the shoulder. The tangent at exit
// is parallel to the river. Seeking only reads this small table.
const bendPath=[[0,0,0]]
for(let i=1;i<=128;i++){
  const u=(i-.5)/32,prev=bendPath[i-1]
  const speed=smooth(0,.37,u)*(.514+.392*smooth(2.42,3.54,u))
  const yaw=PI*.5*smooth(0,3,u)
  bendPath.push([prev[0]+cos(yaw)*speed/32,prev[1]+sin(yaw)*speed/32,PI*.5*smooth(0,3,i/32)])
}
function route(c,out) {
  const t=max(0,c-TURN),u=min(.9375,t/4)
  out.x=-.349*smooth(.031,1.099,c)+readTrack(bendPath,u,0)
  out.z=readTrack(bendPath,u,1)+.906*max(0,t-3.75)
  out.yaw=readTrack(bendPath,u,2)
  return out
}

function plan(i) {
  const s=i%2?1:-1,front=i<2,rest=legs[i],p=rest[4]
  const offset=(front?fallowWalk.foreTD:0)+(i%2?.5:0)
  const prints=[]
  const end=Math.ceil((drinkingDuration-RETREAT)/STRIDE)
  for(let k=-1;k<=end;k++){
    const step=route(k===-1?-1:k===0?1.12:TURN+k-1+offset+.5+SWING*.5,{})
    const x=p.x+(k<0?-s*(front?.082:.057):k===0?-s*.035:0)
    const z=p.z+(k<0?s*(front?.073:.017):0)
    step.x+=x*cos(step.yaw)-z*sin(step.yaw)
    step.z+=x*sin(step.yaw)+z*cos(step.yaw)
    step.yaw+=s*(front&&k<0?.126:.033)
    prints.push(step)
  }
  return {offset,prints,sole:vec(p.x,0,p.z),joints:rest.map(()=>vec()),
    upper:rest[0].distanceTo(rest[1]),middle:rest[1].distanceTo(rest[2]),
    lower:rest[2].distanceTo(rest[3]),...makeFrame(),planted:true,swing:0}
}

// Solve the elbow and carpus (or stifle and hock) as two triangles.
// Folding the distal pair shortens the effective second bone. The front
// and hind pairs have opposite poles. On uneven ground the scapula can
// slide down the rib cage without stretching a bone or moving a print.
function legSolver(skin,paws,ground,inverse) {
  const surface=makeFrame(),goal=vec(),along=vec(),pole=vec(),origin=vec()
  const a=vec(),b=vec(),q=new Quaternion(),rotate=matrix()
  function joint(out,p0,p1,v0,v1) {
    q.setFromUnitVectors(a.subVectors(p1,p0).normalize(),b.subVectors(v1,v0).normalize())
    out.makeRotationFromQuaternion(q)
    out.setPosition(a.copy(v0).sub(b.copy(p0).applyQuaternion(q)))
  }
  function triangle(out,from,to,l,r,sign) {
    const d=along.subVectors(to,from).length()
    along.divideScalar(d)
    pole.set(1,0,0).projectOnPlane(along).normalize()
    const x=(d*d+l*l-r*r)/(2*d)
    out.copy(from).addScaledVector(along,x).addScaledVector(pole,sign*sqrt(max(0,l*l-x*x)))
  }
  return function place(i,c) {
    const paw=paws[i],{offset,prints,upper,middle,lower,joints}=paw
    const front=i<2,base=LEG+5*i,rest=legs[i]
    const phase=c<TURN?c-offset:c-TURN-offset
    const k=c<TURN?0:max(0,floor(phase)+1)
    const u=c>=TURN&&phase<0?1:clamp((c<TURN?phase:phase-floor(phase))/SWING)
    const prev=prints[k],next=prints[k+1]
    const f=smooth(0,1,u),swing=sin(PI*u)**2
    const x=mix(prev.x,next.x,f),z=mix(prev.z,next.z,f),yaw=mix(prev.yaw,next.yaw,f)
    ground.sample(x,z,0,surface)
    goal.copy(ground.frame.forward).multiplyScalar(cos(yaw)).addScaledVector(ground.frame.across,sin(yaw))
    orient(paw,surface.up,goal,0,-swing*(front?.41:.29)*sin(u*PI+.68))
    paw.swing=swing
    paw.planted=u<=0||u>=1
    paw.position.copy(surface.position).addScaledVector(surface.up,swing*(front?.095:.079))
    const foot=skin[base+4]
    foot.makeBasis(paw.forward,paw.up,paw.across).setPosition(paw.position)
    foot.multiply(rotate.makeTranslation(-paw.sole.x,0,-paw.sole.z)).premultiply(inverse)
    const socket=joints[0],fetlock=joints[3]
    joints[4].copy(rest[4]).applyMatrix4(foot)
    fetlock.copy(rest[3]).applyMatrix4(foot)
    socket.copy(rest[0]).applyMatrix4(skin[0])
    socket.x+=(fetlock.x-rest[3].x)*(front?.244:.092)
    socket.z+=(fetlock.z-rest[3].z)*.12
    socket.y+=swing*(front?.021:.014)
    const bend=(front?.241:.872)+swing*(front?.99:.497)
    const reach=sqrt(middle*middle+lower*lower+2*middle*lower*cos(bend))
    const distance=origin.subVectors(fetlock,socket).length()
    const slide=max(0,distance-(upper+reach-.012))
    if(slide)socket.addScaledVector(origin,slide/distance)
    triangle(joints[1],socket,fetlock,upper,reach,front?-1:1)
    triangle(joints[2],joints[1],fetlock,middle,lower,front?1:-1)
    for(let j=0;j<4;j++)joint(skin[base+j],rest[j],rest[j+1],joints[j],joints[j+1])
  }
}

const neutral={}
/** Absolute time in seconds. All output vectors and matrices are borrowed. */
export function makeStagMotion({ground=makeSurface(),waterHeight=-.035}={}) {
  if(!Number.isFinite(waterHeight))throw new RangeError('Expected finite water height')
  const skin=Array.from({length:JOINTS},matrix),paws=legs.map((_,i)=>plan(i))
  const pose={...makeFrame(),matrix:matrix(),skin,paws,head:vec(),muzzle:vec(),blink:0,wet:0,
    lift:0,seconds:0,headYaw:0,headPitch:0,jaw:0}
  const inverse=matrix(),m=matrix(),r=matrix(),tmp=vec(),p=vec(),q=vec(),scale=vec()
  const base=makeFrame(),path={},leg=legSolver(skin,paws,ground,inverse)
  const mid=vec(0,.944,0),swing=new Quaternion()
  function pin(out,from,to) {
    out.setPosition(0,0,0)
    out.setPosition(tmp.copy(to).sub(p.copy(from).applyMatrix4(out)))
    return out
  }
  function local(out,axis,angle,center,parent) {
    pin(out.makeRotationAxis(axis,angle),center,center).premultiply(parent)
  }
  function stance(c) {
    route(c,path)
    // Fit the supporting plane over a stride, not the normal of a
    // pebble directly under the spine. Feet still use individual normals.
    const x=path.x,z=path.z,dx=.452*cos(path.yaw),dz=.452*sin(path.yaw)
    ground.point(x+dx,z+dz,0,p)
    ground.point(x-dx,z-dz,0,q)
    base.position.lerpVectors(p,q,.5)
    base.forward.subVectors(p,q)
    ground.point(x-.33*dz,z+.33*dx,0,p)
    ground.point(x+.33*dz,z-.33*dx,0,q)
    base.up.crossVectors(p.sub(q),base.forward).normalize()
    orient(pose,base.up,base.forward)
    pose.position.copy(base.position)
    pose.matrix.makeBasis(pose.forward,pose.up,pose.across).setPosition(pose.position)
    inverse.copy(pose.matrix).invert()
  }
  return function drinking(seconds,controls=neutral) {
    if(!Number.isFinite(seconds))throw new RangeError('Expected finite seconds')
    const t=pose.seconds=clamp(seconds,0,drinkingDuration),c=(t-RETREAT)/STRIDE
    const step=mod(c-TURN,1),walk=smooth(TURN,TURN+.63,c)
    const lift=pose.lift=smooth(3,4.76,t),down=1-lift,arc=sin(PI*lift)
    const sip=.5-.5*cos(TAU*t/.748),gulp=pulse(.28,.92,mod(t,1.496))*down
    const air=sin(TAU*t/2.5+.34),wait=pulse(6.7,7.88,t)
    const weight=.018*sin(TAU*c)*smooth(-.054,.29,c)
    const pitchBody=-.027*down+.012*wait+.35*walk*readTrack(fallowWalk.body,step,3,true)
    const heave=-.027*down+.003*air+.61*walk*readTrack(fallowWalk.body,step,0,true)
    stance(c)
    const trunk=skin[0]
    trunk.makeRotationZ(pitchBody).multiply(m.makeRotationX(.58*weight))
    q.copy(mid).add(tmp.set(.022*down-.025*wait,heave,weight+.005*sin(1.47*t)))
    pin(trunk,mid,q)
    skin[WITHERS].makeTranslation(0,-.021*down,0).premultiply(trunk)
    pin(skin[1].makeScale(1,1+.012*air,1+.026*air),mid,mid).premultiply(trunk)
    for(let i=0;i<4;i++)leg(i,c)
    const look=smooth(4.86,5.75,t)*smooth(8.67,7.34,t)
    const yaw=pose.headYaw=clamp(.015*sin(2.5*t)+.777*look-.069*pulse(4.02,4.86,t)+
      .264*pulse(8.34,10.94,t)+.041*walk*sin(TAU*step)+(controls.headYaw??0),-1.09,1.09)
    const angle=pose.headPitch=clamp(mix(-1.265,pitch,lift)+.034*sin(3.13*t)*lift+
      .072*pulse(4.15,5.12,t)+.058*look-.064*walk+.012*down*sip+(controls.headPitch??0),-1.48,-.17)
    const turn=.47*yaw,advance=mix(.881,alertPoll.x,lift)+.304*arc+.012*air*lift
    const x=.476+(advance-.476)*cos(turn),z=(advance-.476)*sin(turn)
    const height=mix(.413,alertPoll.y,lift)
    const y=height+.64*walk*readTrack(fallowWalk.body,step,2,true)+.012*lift*air
    const head=skin[HEAD]
    head.makeRotationY(-yaw).multiply(r.makeRotationZ(angle-pitch))
    q.copy(lip).sub(poll).applyMatrix4(head)
    q.add(tmp.set(x,y,z)).applyMatrix4(trunk).applyMatrix4(pose.matrix)
    const adjust=clamp(waterHeight-.004+.003*sip-q.y,-.11,.11)*down
    q.set(x,y+adjust,z)
    pin(head,poll,q).premultiply(trunk)
    pose.head.copy(poll).applyMatrix4(head).applyMatrix4(pose.matrix)
    pose.muzzle.copy(lip).applyMatrix4(head).applyMatrix4(pose.matrix)
    for(let j=1;j<=9;j++){
      const a=restNeck[j],u=j/9,w=smooth(0,1,u)
      const reach=mix(a.low.x,a.high.x,lift)+(.304*arc+.012*air*lift)*w
      const sky=mix(a.low.y,a.high.y,lift)+(y-height+adjust)*w
      const swell=.057*gulp*Math.exp(-((u-.56)**2)/.051)+.015*down*sip*u
      const twist=turn*smooth(.03,.89,u)
      q.set(.476+(reach-.476)*cos(twist),sky,(reach-.476)*sin(twist))
      const neckBone=skin[j+1]
      const tilt=a.angle*down+a.alertAngle*lift
      neckBone.makeRotationY(-yaw*w*.86).multiply(r.makeRotationZ(tilt))
      neckBone.scale(scale.set(mix(1,a.alertScale,lift)+swell,
        mix(a.scale,a.alertScale,lift)+swell,mix(1,a.breadth,lift)+swell))
      pin(neckBone,a.center,q).premultiply(trunk)
      // The short inside curve turns farther than the cross-section.
      // Transport its skin normals and the roots of the mane along the
      // ventral tangent, pinned to the same swallowing motion.
      const throat=skin[THROAT+j-1]
      q.copy(a.keel).applyMatrix4(neckBone)
      const bend=a.bend*down+a.raise*lift
      throat.makeRotationY(-yaw*w*.86).multiply(r.makeRotationZ(bend)).premultiply(trunk)
      pin(throat,a.keel,q)
    }
    // At full reach the crest runs much farther than the throat.
    // Keep the dorsal roots and their normals tangent to the actual
    // posed curve through the lift, including under a sideways glance.
    for(let j=1;j<=9;j++){
      const a=restNeck[j],bone=skin[j+1],crest=skin[NAPE+j-1],next=min(j+1,9)
      tmp.copy(restNeck[j-1].crest).applyMatrix4(skin[j===1?WITHERS:j])
      q.copy(restNeck[next].crest).applyMatrix4(skin[next+1]).sub(tmp).normalize()
      p.copy(a.tangent).transformDirection(bone)
      crest.makeRotationFromQuaternion(swing.setFromUnitVectors(p,q)).multiply(bone)
      pin(crest,a.crest,q.copy(a.crest).applyMatrix4(bone))
    }
    pose.jaw=down*(.017*sip+.013*gulp)
    pose.wet=smooth(.15,1.13,t)*smooth(12,4.6,t)
    local(skin[JAW],axisZ,-pose.jaw,chin,head)
    pose.blink=max(blink(t,1.63),blink(t,3.575),blink(t,6.463),blink(t,9.854),blink(t,13.43),blink(t,16.58))
    for(let i=0;i<2;i++){
      const s=i?1:-1
      const alert=i?pulse(3.61,5.51,t):pulse(4.14,6.31,t)
      const flick=i?pulse(.73,1.18,t)+pulse(6.04,6.51,t):pulse(2.45,2.83,t)+pulse(7.23,7.59,t)
      const extra=(i?controls.rightEar:controls.leftEar)??0
      const swivel=clamp(-.126-.433*down+.142*sin(2.4*t+i*3)+.31*alert+.549*flick+extra,-.77,.57)
      // When the poll drops the mane fills the space behind each ear.
      // Splay the bases and turn the cups about their own long axes.
      const spread=clamp(.69*swivel+.309*down,-.55+.431*down,.46)
      const pinna=skin[EAR+i]
      pinna.makeRotationY(s*spread).multiply(r.makeRotationAxis(pinnae[i],s*(swivel-spread)))
      pin(pinna,ears[i],ears[i]).premultiply(head)
      const aim=clamp(.128*pulse(4.51,5.77,t)+.068*sin(t*3.1+s*.33)+(controls.gazeYaw??0),-.27,.27)
      const elevation=clamp(.028*sin(2.91*t+s*.18)+(controls.gazePitch??0),-.19,.19)
      const gaze=skin[EYE+i],{u,v,n}=orbits[i]
      gaze.makeRotationY(-aim).multiply(m.makeRotationAxis(u,-s*elevation))
        .multiply(r.makeRotationZ(.72*(pitch-angle)))
      pin(gaze,eyes[i],eyes[i]).premultiply(head)
      // Roll only the iris around the sight line. The long pupil stays
      // horizontal through the sip, even with a bank and a gaze offset.
      m.multiplyMatrices(pose.matrix,gaze)
      const roll=atan2(-p.copy(u).transformDirection(m).y,q.copy(v).transformDirection(m).y)
      local(skin[IRIS+i],n,s*roll,eyes[i],gaze)
      local(skin[LID+2*i],u,s*.62*pose.blink,eyes[i],head)
      local(skin[LID+2*i+1],u,-s*.36*pose.blink,eyes[i],head)
    }
    const swish=.41*(pulse(1.31,1.94,t)-.42*pulse(1.77,2.21,t)+pulse(7.31,8.06,t))
    local(skin[TAIL],axisZ,-.09-.13*walk-.24*swish,dock,trunk)
    local(skin[TAIL+1],axisY,swish+.19*walk*sin(step*TAU),tailTip,skin[TAIL])
    return pose
  }
}
