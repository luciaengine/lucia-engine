import {Matrix4,Vector2,Vector3} from 'three'
import {makeFrame,orient,smooth,TAU} from './frame.js'
const {cos,sin,atan2,hypot}=Math

// Place a foot on a trajectory, in metres in the caller's ground chart.
// The two stations bracketing the swing are sampled at mid-stance, so a
// paw stays on one patch of ground even if the body turns above it.
export function footfall(ground,path,phase,holdSurface=false) {
  const centre=new Vector2(),before=new Vector2(),after=new Vector2()
  const a=new Vector2(),b=new Vector2(),uv=new Vector2()
  const heading=new Vector3(),tmp=new Vector3(),frame=makeFrame()
  const forward=new Vector3(),up=new Vector3(),side=new Vector3(),tip=new Vector3()
  let now,period,yaw,rate,radius,pose,override,index,held=phase
  function route(t,out) {
    if(path){
      const p=path(t,out)
      if(p&&p!==out)out.copy(p)
    }
    else out.set(radius*sin(phase+t*rate),-radius*cos(phase+t*rate))
    if(!Number.isFinite(out.x+out.y))throw new RangeError('Expected finite path coordinates in metres')
  }
  function direction(t){
    if(override!=null)return override
    if(!path)return phase+t*rate
    route(t-.002,before);route(t+.002,after)
    if(after.distanceToSquared(before)<=1e-14)return held
    return atan2(after.y-before.y,after.x-before.x)
  }
  function start(body,input,seconds,cycle,distance,turnRadius){
    pose=body
    index=0
    now=seconds
    period=cycle
    rate=distance/cycle/turnRadius
    radius=distance?turnRadius:0
    override=input.heading
    route(now,centre)
    yaw=held=direction(now)
    ground.sample(centre.x,centre.y,now,frame)
    pose.position.copy(frame.position)
    pose.heading=yaw
    pose.uv??=new Vector2()
    pose.uv.copy(centre)
    heading.copy(frame.forward).multiplyScalar(cos(yaw)).addScaledVector(frame.across,sin(yaw))
    orient(pose,frame.up,heading)
    if(!path)return distance/cycle
    route(now-.002,before);route(now+.002,after)
    return hypot(after.x-before.x,after.y-before.y)*250
  }
  function station(t,x,z,out,pin){
    const facing=pin?.heading??direction(t)
    if(pin)out.set(pin.x,pin.z)
    else route(t,out)
    const c=cos(facing),s=sin(facing)
    out.x+=c*x-s*z;out.y+=s*x+c*z
    return facing
  }
  function local(out,v){
    return out.set(v.dot(pose.forward),v.dot(pose.up),v.dot(pose.across))
  }
  function place(paw,x,z,beat,duty,lift,weight=1,sweep=0,advance=smooth(duty,1,beat)){
    const t=now+(duty*.5-beat)*period
    const alpha=station(t,x,z,a,path?.stance?.(index++,beat,duty,t))
    const beta=advance>0?station(t+period,x,z,b):alpha
    const f=alpha+atan2(sin(beta-alpha),cos(beta-alpha))*advance
    uv.copy(a)
    if(advance>0)uv.lerp(b,advance)
    if(weight<1){
      station(now,x,z,b)
      uv.lerp(b,1-weight)
    }
    uv.x-=sin(f)*sweep;uv.y+=cos(f)*sweep
    const stamp=holdSurface&&weight>0?t+advance*period:now
    ground.sample(uv.x,uv.y,stamp,frame)
    paw.toe.copy(frame.position).addScaledVector(frame.up,lift)
    paw.up.copy(frame.up)
    paw.planted=paw.toeDown=lift<1e-8&&(beat<=duty||!weight)
    heading.copy(frame.forward).multiplyScalar(cos(f)).addScaledVector(frame.across,sin(f))
    local(forward,heading);local(up,paw.up)
    side.crossVectors(forward,up).normalize()
    forward.crossVectors(up,side)
    local(tip,tmp.subVectors(paw.toe,pose.position))
    return tip
  }
  const pitch=new Matrix4()
  function roll(matrix,pivot,angle){
    matrix.makeBasis(forward,up,side).multiply(pitch.makeRotationZ(angle))
    matrix.setPosition(tmp.copy(pivot).applyMatrix4(matrix).negate().add(tip))
  }
  return {start,place,roll}
}
