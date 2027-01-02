import { Matrix4, Vector3 } from 'three'
import { makeFrame, makeSurface, mod, orient, smooth, TAU } from './frame.js'
import { aquaticPose, onPath } from './swim.js'
import { makeCrab } from './crab.js'

const {sin,cos,hypot}=Math
function contraction(t){
  const u=mod(t,1)
  return smooth(0,.33,u)*(1-smooth(.33,.79,u))
}

export function bellRig(model){
  const {bell,arms,skin:size}=model.anchors
  if(size!==27||bell?.length!==8||arms?.length!==4)throw new TypeError('Expected an articulated bell')
  const skin=Array.from({length:size},()=>new Matrix4())
  return phase=>{
    const t=phase/TAU
    for(let i=0;i<8;i++){
      const u=i/7,pulse=contraction(t-.056*u)
      // The lip tucks in past the broadest point of the contracted bell.
      const width=1-pulse*(.063+.187*u**3.8)
      const lift=pulse*(.006-.021*u*u)
      skin[i].makeScale(width,1,width).setPosition(0,lift,0)
    }
    const edge=skin[7].elements
    for(let i=1;i<=3;i++){
      const lag=i/3,pulse=contraction(t-.056-.11*lag)
      const width=edge[0]*(1-.088*lag*pulse)
      skin[7+i].makeScale(width,1,width).setPosition(lag*.003*sin(phase-lag),edge[13]+lag*.006*pulse,0)
    }
    for(let i=0;i<4;i++)for(let j=0;j<4;j++){
      const u=(j+1)/4,drift=sin(phase-2.37*u+i*.58)*.006*u
      const curl=contraction(t-.034-.208*u),width=1-u*.31*curl
      skin[11+i*4+j].makeScale(width,1,width)
        .setPosition(drift,.006*curl-.003*u*sin(phase-1.6*u),.005*u*cos(phase+i-2*u))
    }
    return skin
  }
}

function makeJelly({model,water,ground,path,phase=0}){
  const chart=water??ground??makeSurface(),base=makeFrame(),pose=aquaticPose(model,phase)
  const bell=bellRig(model),heading=new Vector3()
  return frame=>{
    const t=frame?.seconds
    if(!Number.isFinite(t))throw new TypeError('Expected finite elapsed seconds')
    const cycle=.75*t+phase/TAU,pulse=contraction(cycle),u=mod(cycle,1)
    if(path)onPath(path,t,pose.uv)
    else pose.uv.set(.21*sin(.17*t+phase),.108*sin(.33*t+phase))
    chart.sample(pose.uv.x,pose.uv.y,t,base)
    const rise=-.21+.037*sin(.49*t+phase)+.018*(smooth(.12,.59,u)-u)
    pose.position.copy(base.position).addScaledVector(base.up,rise)
    const yaw=frame.heading??.25*sin(.32*t+phase)
    heading.copy(base.forward).multiplyScalar(cos(yaw)).addScaledVector(base.across,sin(yaw))
    orient(pose,base.up,heading)
    pose.seconds=t;pose.rise=rise;pose.cycle=u;pose.pulse=pulse
    pose.pitch=.126*sin(.87*t+phase);pose.bank=.072*cos(1.47*t+phase)
    pose.skin=bell(cycle*TAU)
    if(u<.33){pose.state='contracting';pose.action='Contracting'}
    else if(u<.79){pose.state='refilling';pose.action='Refilling'}
    else {pose.state='gliding';pose.action='Gliding'}
    return pose
  }
}

export function starRig(model){
  const {arms,stations,skin:size}=model.anchors
  if(arms?.length!==5||stations?.length!==5||size!==21)throw new TypeError('Expected five starfish arms')
  const skin=Array.from({length:size},()=>new Matrix4())
  const sample=makeFrame(),p=new Vector3(),local=new Vector3(),axis=new Vector3()
  return (phase,surface=null,pose=null,heading=0)=>{
    for(let i=0;i<5;i++){
      const a=i*TAU/5,x=cos(a),z=sin(a)
      const dx=cos(a+heading),dz=sin(a+heading)
      axis.set(-z,0,x)
      let prev=0
      for(let j=1;j<=4;j++){
        const r=stations[j],m=skin[i*4+j],beat=phase+i*TAU*.4-j*.57
        let lift=.0027*(j/4)**4*Math.max(0,sin(beat))**3
        if(surface){
          surface.sample(pose.uv.x+r*dx,pose.uv.y+r*dz,pose.seconds,sample)
          lift+=p.subVectors(sample.position,pose.position).dot(pose.up)-model.foot
        }
        const slope=Math.atan2(lift-prev,r-stations[j-1])
        m.makeRotationAxis(axis,slope)
        const reach=r+.00063*j/4*sin(beat)
        local.set(x*r,model.foot,z*r).applyMatrix4(m)
        m.setPosition(x*reach-local.x,model.foot+lift-local.y,z*reach-local.z)
        prev=lift
      }
    }
    return skin
  }
}

function makeStarfish({model,ground,path,phase=0}){
  const chart=ground??makeSurface(),pose=aquaticPose(model,phase),base=makeFrame()
  const arms=starRig(model),heading=new Vector3()
  return frame=>{
    const t=frame?.seconds
    if(!Number.isFinite(t))throw new TypeError('Expected finite elapsed seconds')
    const yaw=frame.heading??0,d=.00112*t
    if(path)onPath(path,t,pose.uv)
    else pose.uv.set(d*cos(yaw),d*sin(yaw))
    chart.sample(pose.uv.x,pose.uv.y,t,base)
    pose.position.copy(base.position).addScaledVector(base.up,-model.foot)
    heading.copy(base.forward).multiplyScalar(cos(yaw)).addScaledVector(base.across,sin(yaw))
    orient(pose,base.up,heading)
    pose.seconds=t;pose.cycle=mod(t/8.2+phase/TAU,1)
    pose.skin=arms(TAU*pose.cycle,chart,pose,yaw)
    pose.state='creeping';pose.action='Creeping'
    return pose
  }
}

export function makeCoast(options){
  if(options.path!=null&&typeof options.path!=='function')throw new TypeError('Expected a chart path')
  if(options.model.key==='moon-jellyfish')return makeJelly(options)
  if(options.model.key==='shore-crab')return makeCrab(options)
  if(options.model.key==='common-starfish')return makeStarfish(options)
  throw new TypeError('Expected a coastal animal')
}
