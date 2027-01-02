import {Matrix4,Quaternion,Vector2,Vector3} from 'three'
import {makeFrame,orient,makeSurface,smooth,clamp,TAU,followPath} from './frame.js'
import {solver} from './joints.js'
import {emergeLength,feelerGuide,slugRecoil,trailPhase} from './mollusc-tracks.js'

export function makeGastropod({model,ground=makeSurface(),path,phase=0}={}) {
  const {spine,tentacles,skin:size}=model.anchors
  if(!spine?.length||tentacles?.length!==4||size!==spine.length+5) throw new TypeError('Expected a gastropod rig')
  const slug=model.key==='red-slug'
  const skin=Array.from({length:size},()=>new Matrix4())
  const {delta}=solver(skin)
  const pose=Object.assign(makeFrame(),{phase,skin,flight:0,bank:0,pitch:0})
  const base=makeFrame(),world=makeFrame(),inverse=new Matrix4(),basis=new Matrix4()
  const at=new Vector2(),before=at.clone(),after=at.clone()
  const current=new Vector3(),target=current.clone(),front=current.clone(),scale=current.clone()
  const q=new Quaternion()
  const mantle=model.anchors.shellAperture?new Vector3().fromArray(model.anchors.shellAperture):null
  const support=new Quaternion(),seat=new Vector3()
  const pivots=tentacles.map(p=>new Vector3().fromArray(p))
  const points=spine.map(x=>new Vector3(x,0,0))
  function cursor(t,out) {
    if(path) followPath(path,t,out)
    else {
      const turn=t*(slug?0.049:0.029)+phase
      out.set(0.155*Math.sin(turn),0.155*(1-Math.cos(turn)))
    }
  }
  return function sample(frame) {
    const t=frame.seconds,a=clamp(frame.alarm??0)
    cursor(t,at);cursor(t-0.008,before);cursor(t+0.008,after)
    if(!Number.isFinite(at.x+at.y+before.x+before.y+after.x+after.y+a)) throw new TypeError('Invalid glide')
    const yaw=before.distanceToSquared(after)>1e-14?Math.atan2(after.y-before.y,after.x-before.x):frame.heading??phase
    const c=Math.cos(yaw),s=Math.sin(yaw)
    ground.sample(at.x,at.y,t,base)
    front.copy(base.forward).multiplyScalar(c).addScaledVector(base.across,s)
    orient(pose,base.up,front)
    pose.position.copy(base.position)
    inverse.makeBasis(pose.forward,pose.up,pose.across).setPosition(pose.position).invert()
    pose.seconds=t
    pose.alarm=a
    pose.state=a>0.42?'withdraw':'glide'
    pose.action=a>0.42?'Withdrawing':'Gliding'
    const wave=TAU*t/(slug?1.981:2.536)+phase
    const n=spine.length,span=spine[n-1]-spine[0]
    const search=trailPhase(t+phase,slug)
    const advance=span*feelerGuide(slug,search,3)*(1-a)
    const probe=span*feelerGuide(slug,search,2)*(1-a)
    const recoil=slug&&a?span*slugRecoil(a,0):0
    const width=slug&&a?slugRecoil(a,1):0
    for(let i=0;i<n;i++) {
      const u=i/(n-1),x=spine[i],f=wave-u*TAU*1.382
      const shrink=smooth(0.58,1,u)
      // Keep neighbouring stations ordered as both ends draw inward.
      const retract=slug?recoil*(.59-u-.13*shrink):-.018*a*shrink
      const reach=x+.000798*Math.sin(f)+retract+advance*shrink
      const lateral=probe*shrink+.00176*Math.sin(1.462*t-3.77*u+phase)*(shrink*(1-a)+(1-u)**3)
      ground.sample(at.x+c*reach-s*lateral,at.y+s*reach+c*lateral,t,world)
      front.copy(world.forward).multiplyScalar(c).addScaledVector(world.across,s)
      orient(world,world.up,front)
      basis.makeBasis(world.forward,world.up,world.across).setPosition(world.position).premultiply(inverse)
      target.setFromMatrixPosition(basis)
      q.setFromRotationMatrix(basis)
      scale.set(1,1+.043*Math.cos(f)-(slug?.126:.272)*a*shrink,
        1+.039*Math.cos(f+.46)+width*(.4+.58*Math.sin(Math.PI*u)))
      current.copy(points[i]).multiply(scale).applyQuaternion(q)
      target.sub(current)
      skin[i].compose(target,q,scale)
    }
    if(mantle) {
      // Distribute the weight over the mantle instead of balancing the
      // whole shell on a single undulating station. Keep its shape rigid.
      seat.set(0,0,0)
      for(let i=5;i<=9;i++) {
        skin[i].decompose(target,q,scale)
        support.slerp(q,1/(i-4))
        seat.add(current.copy(mantle).applyMatrix4(skin[i]))
      }
      seat.multiplyScalar(.2).sub(current.copy(mantle).applyQuaternion(support))
      skin[n].makeRotationFromQuaternion(support).setPosition(seat)
    }
    for(let i=0;i<4;i++) {
      const point=pivots[i],sgn=i%2?1:-1
      const u=clamp((point.x-spine[0])/(spine.at(-1)-spine[0]))*(n-1)
      const id=Math.min(n-2,Math.floor(u))
      current.copy(point).applyMatrix4(skin[id])
      current.lerp(target.copy(point).applyMatrix4(skin[id+1]),u-id)
      const extended=slug?1-smooth(i<2?.04:0,i<2?.74:.53,a):emergeLength(1-a,i)
      const close=.069+.931*extended,eye=i<2
      // The top view gives azimuth only. Dampen the oblique slug view
      // and retain a little unmeasured vertical exploration. Both
      // stalks rotate about the actual deformed surface of the head.
      const guide=feelerGuide(slug,search,i%2)
      const heading=slug?.587+.451*guide:.123+.771*guide
      const yaw=eye?sgn*((slug?.54:.64)-heading):.137*Math.cos(1.43*t+phase+2.831*i)
      const raise=eye?(slug?-.224:-.067)+.069*Math.sin(1.233*t+i*2.712+phase):
        .124*Math.sin(1.233*t+i*2.712+phase)
      delta(n+1+i,point,current,sgn*(.049*Math.sin(1.753*t+i*2.176+phase)+.13*a),
        yaw*extended,raise-.32*(1-extended),scale.setScalar(close))
    }
    return pose
  }
}
