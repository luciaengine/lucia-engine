import { Matrix4, Quaternion, Vector2, Vector3 } from 'three'
import { clamp, makeFrame, makeSurface, mod, orient, smooth, TAU } from './frame.js'
import { scull, sticklePitch, swimBend } from './freshwater-tracks.js'

const rigs={
  roach:{bones:8,route:.24,depth:.55,amplitude:.32,beat:2.45},
  stickleback:{bones:13,route:.39,depth:.58,amplitude:.43,beat:5.7},
}
const X=new Vector3(1,0,0),Y=new Vector3(0,1,0),Z=new Vector3(0,0,1)
const bends=[0,.18,.41,.63,.87,1],sways=[-.18,.24,.39,.55,.73,1]

function fromPath(path,t,out){
  const result=path(t,out)
  if(result?.isVector2) out.copy(result)
  else if(Array.isArray(result)) out.set(result[0],result[1])
  return out
}
function dart(t,phase){
  const at=mod(t+phase*.47,5.9)
  return smooth(.58,.82,at)*(1-smooth(1.02,1.31,at))
}

export function makeFreshwater({model,water,ground,phase=0,path}={}){
  const spec=rigs[model?.key]
  if(!spec||!Number.isFinite(phase)||!(model.span>0)||!Number.isFinite(model.foot)||
    model.anchors?.skin!==spec.bones||model.anchors.spine?.length!==6||model.anchors.pectoral?.length!==2||
    (model.key==='stickleback'&&model.anchors?.dorsalRoots?.length!==3))
    throw new TypeError('Expected a skinned freshwater fish and finite phase')
  if(path!=null&&typeof path!=='function') throw new TypeError('Expected path(seconds, outVector2)')
  const surface=water?.sample?water:ground?.sample?ground:makeSurface()
  const skin=Array.from({length:spec.bones},()=>new Matrix4())
  const pose={...makeFrame(),phase,seconds:0,uv:new Vector2(),skin,state:'schooling',action:'Cruising',flight:0,rise:0,bank:0,pitch:0}
  const base=makeFrame(),uv=new Vector2(),before=new Vector2(),after=new Vector2()
  const heading=new Vector3(),offset=new Vector3()
  const q=new Quaternion(),sweep=new Quaternion(),one=new Vector3(1,1,1)
  const roach=model.key==='roach',stick=spec.bones>8
  const rig=model.anchors
  const pectoralPivots=rig.pectoral.map(p=>new Vector3(...p))
  const spinePivots=rig.spine.map(x=>new Vector3(x,0,0))
  const dorsalPivots=rig.dorsalRoots.map(p=>new Vector3(...p))
  const pelvicPivots=rig.pelvic.map(p=>new Vector3(...p))
  const angles=new Float64Array(6),local=new Matrix4()
  // Attach rigid fins to the same interpolated bend as the trunk.
  function fin(id,pivot,axis,angle,yaw=0,roll=0) {
    let i=0
    while(i<4&&pivot.x<rig.spine[i+1])i++
    const k=clamp((rig.spine[i]-pivot.x)/(rig.spine[i]-rig.spine[i+1]))
    const a=skin[i].elements,b=skin[i+1].elements,e=local.elements
    for(let j=0;j<16;j++)e[j]=a[j]+k*(b[j]-a[j])
    writeBone(id,pivot,axis,angle,yaw,roll).premultiply(local)
  }
  function writeBone(id,at,axisVector,angle,yaw=0,roll=0){
    const matrix=skin[id]
    q.setFromAxisAngle(axisVector,angle)
    if(yaw)q.premultiply(sweep.setFromAxisAngle(Y,yaw))
    if(roll)q.multiply(sweep.setFromAxisAngle(X,roll))
    offset.copy(at).applyQuaternion(q).negate().add(at)
    return matrix.compose(offset,q,one)
  }
  function route(t,out){
    if(path) return fromPath(path,t,out)
    const angle=t*spec.route+phase
    return out.set(.15*Math.cos(angle),.15*Math.sin(angle))
  }
  return frame=>{
    const seconds=frame?.seconds
    if(!Number.isFinite(seconds)) throw new TypeError('Expected finite elapsed seconds')
    route(seconds,uv);route(seconds-.008,before);route(seconds+.008,after)
    if(![uv.x,uv.y,before.x,before.y,after.x,after.y].every(Number.isFinite))
      throw new RangeError('Fish path must return finite metre coordinates')
    const dx=after.x-before.x,dz=after.y-before.y,speed=Math.hypot(dx,dz)/.016
    const stationary=!!path&&speed<.001
    const yaw=speed>1e-5?Math.atan2(dz,dx):frame.heading??phase*.18
    // Compare the incident and departing tangents at the station.
    let curvature=spec.route*.16
    if(path) {
      route(seconds-.08,before);route(seconds+.08,after)
      const ax=uv.x-before.x,az=uv.y-before.y,bx=after.x-uv.x,bz=after.y-uv.y
      curvature=stationary?0:Math.atan2(ax*bz-az*bx,ax*bx+az*bz)
    }
    surface.sample(uv.x,uv.y,seconds,base)
    heading.copy(base.forward).multiplyScalar(Math.cos(yaw)).addScaledVector(base.across,Math.sin(yaw))
    const darting=stick&&!stationary?dart(seconds,phase):0
    const cruise=clamp(speed/.055,.26,1.38)
    const sway=Math.sin(seconds*TAU*(spec.beat*.27)+phase)*.034
    const pitch=stick?sticklePitch(seconds+phase*.47,stationary):.014*Math.sin(seconds*TAU*.41+phase)
    const depth=-(model.span*spec.depth)+.0028*Math.sin(seconds*2.7+phase)+.0018*Math.sin(seconds*1.1+phase*.5)+Math.min(0,pitch)*model.span*.37
    pose.position.copy(base.position).addScaledVector(base.up,depth)
    pose.seconds=seconds;pose.uv.copy(uv);pose.rise=depth
    pose.bank=clamp(-curvature*2.1,-.16,.16)+.028*Math.sin(seconds*1.8+phase)
    pose.pitch=pitch+.022*Math.sin(seconds*1.31+phase)
    // The skin batch applies bank and pitch once, after path orientation.
    orient(pose,base.up,heading)
    const beat=TAU*spec.beat*seconds+phase,u=mod(beat/TAU,1)
    const amp=spec.amplitude*(stationary?.28:.49+.51*cruise)*(1+.25*darting)
    const turn=clamp(curvature*.71,-.36,.36)
    for(let i=0;i<6;i++)angles[i]=sway*sways[i]+amp*swimBend(u,i)+turn*bends[i]
    // The local change of heading adds to the predecessor's angle. This
    // carries the entire tail downstream instead of rotating it in place.
    writeBone(0,spinePivots[0],Y,angles[0])
    for(let i=1;i<6;i++) writeBone(i,spinePivots[i],Y,angles[i]-angles[i-1]).premultiply(skin[i-1])
    const pectoralHz=roach?1.55:3.125,pecBeat=TAU*pectoralHz*seconds+phase
    for(let side=0;side<2;side++){
      const sign=side===0?1:-1
      if(roach){
        fin(6+side,pectoralPivots[side],X,sign*.20*Math.sin(pecBeat+side*.12))
      }else{
        const cycle=mod(pecBeat/TAU+side*.019,1),reach=scull(cycle)
        // The visible ray sweeps down and out from a fixed root.
        // Fold the fan against the side in a burst.
        const open=1-.76*darting
        fin(6+side,pectoralPivots[side],Z,(.17+.84*reach)*open,
          sign*(.13+.39*scull(mod(cycle+.21,1)))*open,sign*(.09-.28*reach)*open)
      }
    }
    if(stick){
      for(let i=0;i<3;i++){
        const index=8+i,pivot=dorsalPivots[i]
        fin(index,pivot,Z,.012*Math.sin(beat*.39+i*.14)+.49*darting)
      }
      for(let i=0;i<2;i++){
        const index=11+i,pivot=pelvicPivots[i]
        fin(index,pivot,X,(i===0?1:-1)*(.08*Math.sin(pecBeat*.72+i)+.10*darting))
      }
    }
    if(stationary){
      pose.state=stick?'hovering':'holding-position'
      pose.action=stick?'Hovering':'Holding position'
    }else if(darting>.44){pose.state='darting';pose.action='Darting'}
    else if(Math.abs(curvature)>.22){pose.state='turning';pose.action='Turning'}
    else{pose.state='schooling';pose.action='Cruising'}
    pose.speed=speed;pose.phase=phase;pose.flight=0
    return pose
  }
}
