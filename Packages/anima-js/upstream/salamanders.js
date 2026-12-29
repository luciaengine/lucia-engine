import { Matrix4, Quaternion, Vector2, Vector3 } from 'three'
import { makeFrame, mod, orient, smooth, TAU } from './frame.js'
import { solver } from './joints.js'
import { readTrack } from './stride-tracks.js'

// Dorsal fire salamander, frames 3–27. Remove the turn, then average
// with the reflected opposite half-cycle. Angles in mrad, relative tail
// segments. The last column is eye pitch from a separate side view.
const bends=[
  [  164, -226,   -9,    8], [  210, -300,  158,    8],
  [  208, -263,  100,   -4], [   47, -105,  107,   -4],
  [ -164,  226,    9,  -20], [ -210,  300, -158,    7],
  [ -208,  263, -100,   11], [  -47,  105, -107,   -8]
]
// Integrate a short smooth ramp into and out of a constant-speed walk.
// The plateau is 24 frames at 20 fps per forefoot cycle.
function progress(t){
  if(t<=0)return 0
  if(t>=.088)return t-.044
  const p=t/.088
  return .088*p*p*p*(1-.5*p)
}

const Y=new Vector3(0,1,0),Z=new Vector3(0,0,1)
const charts={
  'fire-salamander': { period:5.7,stride:0.0186,lift:0.0031,tailWave:0.332 },
  'alpine-salamander': { period:6.4,stride:0.0112,lift:0.0021,tailWave:0.303 },
}

// Each diagonal pair lands at a fixed point on the curved trail. Both
// the gait and the caudal wave use metres travelled as their clock, so a
// pause cannot reverse the walking direction or slide a planted foot.
export function makeSalamander({model,ground,phase=0}={}) {
  const spec=charts[model?.key]
  if(!spec||!Number.isFinite(phase)||typeof ground?.sample!=='function')
    throw new TypeError('Expected a salamander and a sampled ground surface')
  const transforms={},pivots={}
  for(const p of model.parts){
    transforms[p.part]=new Matrix4().setPosition(p.pivot)
    pivots[p.part]=p.pivot
  }
  const pose={...makeFrame(),seconds:0,phase,flight:0,bank:0,pitch:0,uv:new Vector2(),transforms}
  const feet=['foreRight','foreLeft','hindRight','hindLeft'].map((name,i)=>{
    const start=pivots[name],toe=new Vector3().fromArray(model.anchors[name+'Toe'])
    const axis=toe.clone().sub(start)
    // The opposite hind foot follows the forefoot by about three frames.
    return {start,axis,toe,name,frame:makeFrame(),phase:[0,.5,.386,-.114][i]}
  })
  const frame=makeFrame(),delta=new Vector3(),target=new Vector3(),hip=new Vector3()
  const bodyOffset=new Vector3(),origin=new Vector3(),q=new Quaternion()
  const {shaft}=solver(transforms)
  const bodyQ=new Quaternion(),yaw=new Quaternion(),tailQ=new Quaternion()
  const {stride,lift,tailWave,period}=spec, radius=0.235
  return input=>{
    const time=pose.seconds=input.seconds
    if(!Number.isFinite(time)) throw new TypeError('Expected finite frame seconds')
    const clock=time/period+phase/TAU,u=mod(clock,1)
    const elapsed=u-.035
    const active=smooth(0,.088,elapsed)*(1-smooth(.632,.72,elapsed))
    const cycle=(Math.floor(clock)+(progress(elapsed)-progress(elapsed-.632))/.632)*3
    const a=cycle*stride/radius
    pose.uv.set(radius*Math.sin(a),radius*(1-Math.cos(a)))
    ground.sample(pose.uv.x,pose.uv.y,time,frame)
    orient(pose,frame.up,delta.copy(frame.forward).multiplyScalar(Math.cos(a)).addScaledVector(frame.across,Math.sin(a)))
    const beat=mod(cycle,1),wave=beat*TAU
    const bend=.001*readTrack(bends,beat,0,true)*active
    let level=0
    for(const limb of feet){
      const offset=cycle+limb.phase
      const step=Math.floor(offset),beat=offset-step,swing=smooth(0.654,1,beat)
      const at=(step+0.327+swing-limb.phase)*stride/radius
      const c=Math.cos(at),s=Math.sin(at)
      const {x,z}=limb.toe
      const xToe=radius*s+x*c-z*s,zToe=radius*(1-c)+x*s+z*c
      ground.sample(xToe,zToe,time,limb.frame)
      level+=delta.subVectors(limb.frame.position,frame.position).dot(frame.up)
      limb.frame.position.addScaledVector(limb.frame.up,lift*Math.sin(Math.PI*swing)**2)
    }
    pose.position.copy(frame.position).addScaledVector(pose.up,level*0.25-model.foot)
    pose.stride=active
    pose.state=active>0.045?'walking':'resting'
    pose.action=pose.state==='walking'?'Stepping':'Resting'
    bodyOffset.set(0,stride*.016*Math.sin(wave*2)*active,stride*.054*Math.sin(wave+.65)*active)
    // The rigid trunk represents the centre of a flexing spine.
    bodyQ.setFromAxisAngle(Y,.593*bend)
    transforms.body.makeRotationFromQuaternion(bodyQ).setPosition(bodyOffset)
    target.copy(pivots.head).applyQuaternion(bodyQ).add(bodyOffset)
    q.setFromAxisAngle(Y,bend)
      .multiply(yaw.setFromAxisAngle(Z,.019*(1-active)*Math.cos(time*2.83+phase)+
        .001*active*readTrack(bends,beat,3,true)))
    transforms.head.makeRotationFromQuaternion(q).setPosition(target)
    target.copy(pivots.tail).applyQuaternion(bodyQ).add(bodyOffset)
    tailQ.copy(bodyQ).multiply(yaw.setFromAxisAngle(Y,tailWave*active*readTrack(bends,beat,1,true)/300))
    transforms.tail.makeRotationFromQuaternion(tailQ).setPosition(target)
    target.copy(pivots.tip).sub(pivots.tail).applyMatrix4(transforms.tail)
    q.copy(tailQ).multiply(yaw.setFromAxisAngle(Y,.001*active*readTrack(bends,beat,2,true)))
    transforms.tip.makeRotationFromQuaternion(q).setPosition(target)
    for(const leg of feet){
      hip.copy(leg.start).applyQuaternion(bodyQ).add(bodyOffset)
      delta.subVectors(leg.frame.position,pose.position)
      target.set(delta.dot(pose.forward),delta.dot(pose.up),delta.dot(pose.across))
      // Each part is pivot-local. Bind the toe without changing girth.
      shaft(leg.name,origin,leg.axis,hip,target)
    }
    return pose
  }
}
