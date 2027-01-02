import { Matrix4, Quaternion, Vector2, Vector3 } from 'three'
import { clamp, makeFrame, makeSurface, mod, odometer, orient, smooth, TAU } from './frame.js'
import { aquaticPose, onPath } from './swim.js'

const {cos,sin,sqrt,atan2,hypot}=Math
const stride=.022,duty=.62,Y=new Vector3(0,1,0)

export function crabRig(model){
  const rig=model.anchors
  if(rig.legs?.length!==8||rig.skin!==27||rig.pincers?.length!==2)throw new TypeError('Expected eight articulated legs')
  const skin=Array.from({length:rig.skin},()=>new Matrix4())
  const legs=rig.legs.map(leg=>{
    const a=new Vector3(...leg.hip),b=new Vector3(...leg.knee),c=new Vector3(...leg.ankle),d=new Vector3(...leg.tip)
    return {a,b,c,d,first:a.distanceTo(b),second:b.distanceTo(c),toe:d.clone().sub(c),
      offset:.5*((leg.row+(leg.side<0?1:0))%2)+.028*leg.row}
  })
  const direction=new Vector3(),perp=new Vector3(),from=new Vector3(),to=new Vector3()
  const end=new Vector3(),ankle=new Vector3(),knee=new Vector3(),q=new Quaternion()
  const socket=new Vector3(),sample=makeFrame()
  function segment(id,a,b,c,d){
    from.subVectors(b,a).normalize()
    to.subVectors(d,c).normalize()
    q.setFromUnitVectors(from,to)
    const matrix=skin[id].makeRotationFromQuaternion(q)
    from.copy(a).applyMatrix4(matrix).negate().add(c)
    matrix.setPosition(from)
  }
  return (phase,surface=null,pose=null)=>{
    const cycle=phase/TAU
    for(let i=0;i<8;i++){
      const leg=legs[i],{a,b,c,d,first,second,offset}=leg
      const u=mod(cycle+offset,1),recovery=smooth(duty,1,u)
      // The tarsal tip travels backwards in the body frame by exactly
      // the distance covered while it bears weight on the substrate.
      const sweep=stride*(.5*duty-u+recovery)
      end.copy(d);end.z+=sweep
      if(surface){
        const x=pose.uv.x+pose.headingCos*end.x-pose.headingSin*end.z
        const z=pose.uv.y+pose.headingSin*end.x+pose.headingCos*end.z
        surface.sample(x,z,pose.seconds,sample)
        from.subVectors(sample.position,pose.position)
        end.set(from.dot(pose.forward),from.dot(pose.up),from.dot(pose.across))
        pose.support[i]=u<=duty
      }
      end.y+=.0047*sin(Math.PI*recovery)**2
      ankle.copy(end).sub(leg.toe)
      direction.subVectors(ankle,a)
      const reach=clamp(direction.length(),Math.abs(first-second)+1e-7,first+second-1e-7)
      direction.normalize()
      ankle.copy(a).addScaledVector(direction,reach)
      end.copy(ankle).add(leg.toe)
      const along=(reach*reach+first*first-second*second)/(2*reach)
      perp.copy(Y).addScaledVector(direction,-direction.y).normalize()
      knee.copy(a).addScaledVector(direction,along).addScaledVector(perp,sqrt(Math.max(0,first*first-along*along)))
      const id=1+3*i
      segment(id,a,b,a,knee)
      segment(id+1,b,c,knee,ankle)
      segment(id+2,c,d,ankle,end)
    }
    for(let i=0;i<2;i++){
      const side=i?-1:1
      socket.fromArray(rig.pincers[i])
      const matrix=skin[25+i].makeRotationX(side*(.091+.089*sin(phase+i*1.67)))
      matrix.setPosition(from.copy(socket).applyMatrix4(matrix).negate().add(socket))
    }
    return skin
  }
}

export function makeCrab({model,ground,path,phase=0}){
  const chart=ground??makeSurface(),pose=aquaticPose(model,phase),base=makeFrame()
  const step=crabRig(model),before=new Vector2(),after=new Vector2(),axis=new Vector3()
  pose.support=new Array(8)
  const walked=odometer()
  return frame=>{
    const t=frame?.seconds
    if(!Number.isFinite(t))throw new TypeError('Expected finite elapsed seconds')
    let heading=frame.heading??0,distance=.074*sin(.72*t+phase),speed=.05328*cos(.72*t+phase)
    if(path){
      onPath(path,t,pose.uv);onPath(path,t-.012,before);onPath(path,t+.012,after)
      const dx=after.x-before.x,dz=after.y-before.y
      speed=hypot(dx,dz)/.024
      heading=(speed>.00001?atan2(dz,dx):frame.heading??Math.PI/2)-Math.PI/2
      const travelled=walked(t,speed)
      distance=frame.pathDistance??travelled
    }else pose.uv.set(-distance*sin(heading),distance*cos(heading))
    pose.seconds=t;pose.speed=Math.abs(speed)
    pose.headingCos=cos(heading);pose.headingSin=sin(heading)
    chart.sample(pose.uv.x,pose.uv.y,t,base)
    axis.copy(base.forward).multiplyScalar(cos(heading)).addScaledVector(base.across,sin(heading))
    orient(pose,base.up,axis)
    pose.position.copy(base.position).addScaledVector(base.up,-model.foot)
    pose.cycle=mod(frame.stridePhase??(distance/stride+phase/TAU),1)
    pose.skin=step(pose.cycle*TAU,chart,pose)
    pose.state=pose.speed>.002?'sidestepping':'resting'
    pose.action=pose.speed>.002?'Walking sideways':'Resting'
    return pose
  }
}
