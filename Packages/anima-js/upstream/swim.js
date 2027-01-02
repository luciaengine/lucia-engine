import { Matrix4, Vector2, Vector3 } from 'three'
import { clamp, makeFrame, makeSurface, mod, orient, smooth, TAU } from './frame.js'
import { rayRig, rayStroke } from './ray.js'
import { sealRig, sealStroke } from './seal.js'

const {sin,cos,sqrt,atan2,hypot,abs,min,max}=Math
// Hz, wave length in body lengths, one-sided tail excursion in body
// lengths, growth of the envelope and cruise speed in lengths/s.
// See docs/MOTION.md for measurement conditions and substitutions.
export const strokes={
  'atlantic-herring':{hz:1.4,wave:1,tip:.10,power:2.16,speed:.96},
  'brown-trout':{hz:3.06,wave:1,tip:.1175,power:1.89,speed:2.36},
  'atlantic-mackerel':{hz:1.42,wave:.96,tip:.11,power:2.4,speed:1.42*.83},
  'atlantic-cod':{hz:2.78,wave:.77,tip:.07,power:1.73,speed:2.78*.25/.42},
  'european-sea-bass':{hz:1.89,wave:.96,tip:.098,power:2.04,speed:1},
  'european-eel':{hz:2.8,wave:.85,tip:.10,power:1.11,speed:1},
}

// Evaluate transverse displacements first. Recover the longitudinal
// coordinates from segment length, then rotate each section along the
// local tangent. The same solver supplies the instance morph targets.
export function swimRig(model){
  if(model.motion==='undulate')return rayRig(model)
  if(model.key==='harbour-seal')return sealRig(model)
  const {spine,pectoral,skin:size}=model.anchors,spec=strokes[model.key],length=model.span
  if(!spec||!spine||size!==spine.length+2||pectoral?.length!==2)throw new TypeError('Expected an articulated swimmer')
  const count=spine.length,skin=Array.from({length:size},()=>new Matrix4())
  const z=new Float64Array(count),x=new Float64Array(count),slope=new Float64Array(count)
  const envelope=new Float64Array(count),lag=new Float64Array(count),bend=new Float64Array(count)
  const local=new Matrix4(),flap=new Matrix4(),pivot=new Vector3()
  for(let i=0;i<count;i++){
    const u=.5-spine[i]/length
    envelope[i]=length*spec.tip*(model.key==='european-eel'?.106+.894*(abs(u-.1)/.9)**spec.power:
      .046+.64*max(0,.20-u)+.954*clamp((u-.20)/.80)**spec.power)
    lag[i]=(1-u)*TAU/spec.wave
    bend[i]=length*(u-.37)**2
  }
  function stroke(phase,amplitude=1,turn=0){
    x[0]=spine[0]
    for(let i=0;i<count;i++){
      z[i]=amplitude*envelope[i]*sin(phase+lag[i])+turn*bend[i]
      if(i){
        const d=spine[i-1]-spine[i]
        slope[i]=clamp((z[i]-z[i-1])/d,-.97,.97)
        z[i]=z[i-1]+slope[i]*d
        x[i]=x[i-1]-d*sqrt(1-slope[i]**2)
      }
    }
    const offset=x[count>>1]-spine[count>>1]
    for(let i=0;i<count;i++){
      const s=i===0?slope[1]:i===count-1?slope[i]:.5*(slope[i]+slope[i+1]),c=sqrt(1-s*s)
      skin[i].set(c,0,s,x[i]-offset-c*spine[i], 0,1,0,0, -s,0,c,z[i]+s*spine[i], 0,0,0,1)
    }
    for(let j=0;j<2;j++){
      const at=pectoral[j],side=j?-1:1
      let i=0
      while(i+2<count&&at[0]<spine[i+1])i++
      const k=clamp((spine[i]-at[0])/(spine[i]-spine[i+1]))
      for(let m=0;m<16;m++)local.elements[m]=skin[i].elements[m]*(1-k)+skin[i+1].elements[m]*k
      // An outward scull about the socket. Fold the rays into the flank
      // on acceleration, with more braking area on the inside of a turn.
      const fan=max(.01,.12+.065*sin(phase+.17*j)-.44*(amplitude-1)+side*.32*turn)
      const fin=skin[count+j].makeRotationY(side*fan).multiply(flap.makeRotationZ(.07*cos(phase-.61)))
      pivot.fromArray(at).applyMatrix4(fin).negate()
      fin.setPosition(at[0]+pivot.x,at[1]+pivot.y,at[2]+pivot.z).premultiply(local)
    }
    return skin
  }
  return stroke
}

export function aquaticPose(model,phase){
  return {...makeFrame(),seconds:0,phase,flight:0,uv:new Vector2(),rise:0,bank:0,pitch:0,speed:0,
    cycle:0,state:'',action:'',skin:Array.from({length:model.anchors.skin},()=>new Matrix4())}
}

export function onPath(path,t,out){
  const point=path(t,out)
  if(point?.isVector2)out.copy(point)
  else if(Array.isArray(point))out.set(point[0],point[1])
  if(!Number.isFinite(out.x+out.y))throw new RangeError('Expected finite path coordinates')
  return out
}

export function makeSwimmer({model,water,ground,bed,path,current,depth,phase=0}){
  const ray=model.motion==='undulate',seal=model.key==='harbour-seal',trout=model.key==='brown-trout'
  const spec=ray?rayStroke:seal?sealStroke:strokes[model.key],stroke=swimRig(model)
  const chart=water??ground??makeSurface(),length=model.span,pose=aquaticPose(model,phase)
  const before=new Vector2(),after=new Vector2(),base=makeFrame(),floor=makeFrame(),dir=new Vector3()
  const vx=current?.x??(trout?-spec.speed*length:0),vz=current?.z??0,flow=hypot(vx,vz)
  if(!Number.isFinite(flow)||path!=null&&typeof path!=='function'||depth!=null&&!(depth>0&&Number.isFinite(depth)))
    throw new TypeError('Invalid swim path, current or depth')
  const upstream=flow>1e-8?atan2(-vz,-vx):0,ux=cos(upstream),uz=sin(upstream)
  // Match the two station-holding trials at 2.36 and 3.14 lengths/s.
  const effort=trout?clamp((flow/length-2.36)/.78,0,1):0
  const rate=trout?clamp(flow/(spec.speed*length),.38,1)+effort*.33/spec.hz:1
  const dart=trout&&!path
  function route(t,out){
    if(path)return onPath(path,t,out)
    if(dart){
      const u=mod(t+.47*phase,7),d=length*1.12*(smooth(2.42,2.96,u)-smooth(3.21,5.63,u))
      return out.set(ux*d-uz*.11*d,uz*d+ux*.11*d)
    }
    const angle=t*spec.speed*.5+phase
    return out.set(2*length*sin(angle),2*length*(1-cos(angle)))
  }
  return frame=>{
    const t=frame?.seconds
    if(!Number.isFinite(t))throw new TypeError('Expected finite elapsed seconds')
    const uv=route(t,pose.uv)
    route(t-.018,before);route(t+.018,after)
    const dx=(after.x-before.x)/.036,dz=(after.y-before.y)/.036
    const speed=hypot(dx,dz),swim=hypot(dx-vx,dz-vz)
    const yaw=swim>1e-6?atan2(dz-vz,dx-vx):frame.heading??upstream
    const cross=(uv.x-before.x)*(after.y-uv.y)-(uv.y-before.y)*(after.x-uv.x)
    const turn=clamp(cross/(.036**2*max(.0001,speed*speed)) * 13,-.17,.17)
    const at=t+.47*phase,u=mod(at,7)
    // Integrate the extra cycles. The clock stays monotonic on both
    // shoulders of the burst and closes exactly over the seven seconds.
    const extra=dart?2*(Math.floor(at/7)+smooth(2.31,3.04,u)):0
    const burst=dart?smooth(2.27,2.53,u)*(1-smooth(2.89,3.13,u)):0
    const cycle=t*spec.hz*rate+phase/TAU+extra
    const glide=ray||seal?smooth(3.21,3.8,u)*(1-smooth(4.4,5.04,u)):0
    const gain=trout?(flow<.001&&speed<.001?.28:1+.145*max(effort,burst)):swim<.001?.32:1-.83*glide
    const blink=seal?1-smooth(.019,.126,abs(mod(at,5.34)-2.15)):0
    pose.skin=stroke(TAU*cycle,gain,turn,blink)
    pose.amplitude=gain
    pose.cycle=mod(cycle,1)
    pose.seconds=t;pose.speed=speed
    pose.bank=-turn*1.52+.023*sin(t*2.7+phase)
    pose.pitch=.013*sin(t*1.91+phase)+.055*burst
    chart.sample(uv.x,uv.y,t,base)
    const pad=length*.55
    let drop=max(pad,(depth??.82*length)+length*.019*sin(t*1.66+phase))
    if(bed){
      bed.sample(uv.x,uv.y,t,floor)
      drop=min(drop,dir.subVectors(base.position,floor.position).dot(base.up)-pad)
      if(drop<pad)return null
    }
    pose.position.copy(base.position).addScaledVector(base.up,-drop)
    pose.rise=-drop
    dir.copy(base.forward).multiplyScalar(cos(yaw)).addScaledVector(base.across,sin(yaw))
    orient(pose,base.up,dir)
    if(glide>.26){pose.state='gliding';pose.action='Gliding'}
    else if(burst>.16){pose.state='darting';pose.action='Darting'}
    else if(speed<.001){pose.state='holding-position';pose.action='Holding position'}
    else if(dart){pose.state='recovering';pose.action='Returning to station'}
    else if(abs(turn)>.14){pose.state='turning';pose.action='Turning'}
    else {pose.state=model.motion==='school'?'schooling':'swimming';pose.action='Cruising'}
    return pose
  }
}
