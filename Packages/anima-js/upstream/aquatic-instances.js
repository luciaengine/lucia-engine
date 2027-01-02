import { BufferAttribute, BufferGeometry, DynamicDrawUsage, Group, InstancedMesh, Matrix4, Vector3 } from 'three'
import { makeFrame, mod, orient, TAU } from './frame.js'
import { swimRig } from './swim.js'
import { bellRig, starRig } from './coast.js'
import { crabRig } from './crab.js'

// Sample the actual skin once at group creation. Position and normal deltas
// are ordinary relative morph targets on both renderers. Only the instance
// matrices and a few phase weights change after this.
function bake(geo,stroke,frames,targets) {
  const out=new BufferGeometry()
  out.setIndex(geo.index.clone())
  for(const name of ['position','normal','color'])out.setAttribute(name,geo.attributes[name].clone())
  if(geo.attributes.uv)out.setAttribute('uv',geo.attributes.uv.clone())
  out.morphTargetsRelative=true
  const {position,normal,skinIndex,skinWeight}=geo.attributes
  const points=out.morphAttributes.position=[],normals=out.morphAttributes.normal=[]
  const matrix=new Matrix4(),p=new Vector3(),n=new Vector3()
  for(let f=0;f<targets;f++){
    const skin=f===frames?stroke(0,0):stroke(TAU*f/frames)
    const dp=new BufferAttribute(new Float32Array(position.count*3),3)
    const dn=new BufferAttribute(new Float32Array(position.count*3),3)
    for(let i=0;i<position.count;i++){
      const e=matrix.elements
      e.fill(0)
      for(let j=0;j<4;j++){
        const w=skinWeight.getComponent(i,j)
        if(!w)continue
        const src=skin[skinIndex.getComponent(i,j)].elements
        for(let l=0;l<16;l++)e[l]+=w*src[l]
      }
      p.fromBufferAttribute(position,i).applyMatrix4(matrix)
      n.fromBufferAttribute(normal,i).transformDirection(matrix)
      dp.setXYZ(i,p.x-position.getX(i),p.y-position.getY(i),p.z-position.getZ(i))
      dn.setXYZ(i,n.x-normal.getX(i),n.y-normal.getY(i),n.z-normal.getZ(i))
    }
    points.push(dp);normals.push(dn)
  }
  return out
}

export function makeAquaticInstances(parent,model,capacity,velocity=false){
  if(!parent?.isObject3D||!model?.anchors?.aquatic||!Number.isSafeInteger(capacity)||capacity<1||capacity>8192)
    throw new TypeError('Expected an aquatic model, parent and capacity from 1 to 8192')
  const stroke=model.motion==='pulse'?bellRig(model):model.motion==='sidestep'?crabRig(model):
    model.key==='common-starfish'?starRig(model):swimRig(model)
  const frames=model.motion==='sidestep'?16:model.motion==='pulse'?12:8
  // The bind mesh has two fully spread hind webs. During a seal's
  // glide both fold, so interpolate towards that pose at low amplitude.
  const targets=frames+Number(model.key==='harbour-seal')
  const root=new Group(),parts=[],inverse=new Matrix4(),identity=new Matrix4(),matrix=new Matrix4(),body=makeFrame(),size=new Vector3()
  const stats={visible:0,near:0,close:0,far:0,culled:0,triangles:0,calls:0}
  const blend={morphTargetInfluences:new Float32Array(targets)}
  function level(lod){
    const part=lod.parts[0],geo=bake(part.geo,stroke,frames,targets)
    const mesh=new InstancedMesh(geo,part.mat,capacity)
    mesh.instanceMatrix.setUsage(DynamicDrawUsage)
    mesh.setMorphAt(0,blend)
    mesh.name=lod.key+(lod.lod===1?'/far':'/near')
    mesh.receiveShadow=true
    mesh.frustumCulled=mesh.visible=false
    root.add(mesh)
    parts.push({...part,geo,mesh,coarse:lod.lod===1})
    // The node renderer selects a uniform instead of the instance texture
    // when compiling a single copy. Keep that variant on its own object.
    const single=capacity===1?mesh:new InstancedMesh(geo,part.mat,1)
    single.name=mesh.name+'/one'
    single.morphTargetInfluences=new Array(targets).fill(0)
    single.frustumCulled=single.visible=false
    if(single!==mesh){single.setMorphAt(0,blend);root.add(single)}
    return {mesh,single,lod,geo,used:0}
  }
  const main=level(model),far=model.distant?level(model.distant):null
  const levels=far?[main,far]:[main]
  let view,open=false,disposed=false,local=false,limit=0
  root.visible=false;root.name=model.key;parent.add(root)
  function reset(next=null){
    if(disposed)throw new Error('Disposed animal group')
    root.visible=false;root.updateWorldMatrix(true,false)
    local=!identity.equals(root.matrixWorld)
    if(local){
      if(!(root.matrixWorld.determinant()>0))throw new RangeError('Mirrored or singular parent')
      inverse.copy(root.matrixWorld).invert()
    }
    view=next
    limit=far&&view?(model.span*view.nearSpans)**2:Infinity
    stats.visible=stats.near=stats.close=stats.far=stats.culled=stats.triangles=stats.calls=0
    for(let k=0;k<levels.length;k++){
      const l=levels[k]
      l.mesh.visible=l.single.visible=false
      l.used=0
    }
    open=true
  }
  function place(pose){
    if(!open)throw new Error('Call reset() before place()')
    if(!pose||pose.visible===false)return null
    const {position,forward,up,cycle=0,amplitude=1,scale=1,aspect=1}=pose
    if(view&&!view.visible(position,model.radius*scale*Math.max(1,aspect))){stats.culled++;return null}
    if(stats.visible>=capacity)throw new RangeError(model.key+' capacity exceeded')
    if(!(scale>0&&aspect>0)||!Number.isFinite(position.lengthSq()+forward.lengthSq()+up.lengthSq()+cycle+amplitude+scale+aspect))
      throw new TypeError('Invalid aquatic pose')
    const l=far&&view&&view.eye.distanceToSquared(position)>limit?far:main
    if(velocity){
      // In a world-space school the velocity already supplies the pitched
      // tangent. Roll the other two axes around it without an Euler round trip.
      const {x,y,z}=forward,h=Math.sqrt(x*x+z*z),d=Math.sqrt(h*h+y*y)
      const u=h>1e-10?x/h:1,w=h>1e-10?z/h:0
      const p=d>1e-10?y/d:0,q=d>1e-10?h/d:1,s=Math.sin(pose.bank),c=Math.cos(pose.bank)
      matrix.set(u*q,-u*p*c-w*s, u*p*s-w*c,position.x,
                   p,       q*c,      -q*s,position.y,
                 w*q,-w*p*c+u*s, w*p*s+u*c,position.z,
                   0,         0,         0,1)
    }else{
      orient(body,up,forward,pose.bank,pose.pitch)
      matrix.makeBasis(body.forward,body.up,body.across).setPosition(position)
    }
    if(local)matrix.premultiply(inverse)
    if(scale!==1||aspect!==1)matrix.scale(size.set(scale*aspect,scale,scale))
    l.mesh.setMatrixAt(l.used,matrix)
    // Periodic Catmull-Rom interpolation keeps speed continuous through
    // the midline crossing, even in a slow pan past the distant group.
    const p=mod(cycle,1)*frames,i=Math.floor(p),t=p-i,s=1-t,w=blend.morphTargetInfluences
    w.fill(0)
    w[(i+frames-1)%frames]=-.5*t*s*s*amplitude
    w[i]=(1+t*t*(1.5*t-2.5))*amplitude
    w[(i+1)%frames]=(1+s*s*(1.5*s-2.5))*amplitude
    w[(i+2)%frames]=-.5*s*t*t*amplitude
    if(targets>frames)w[frames]=1-amplitude
    l.mesh.setMorphAt(l.used++,blend)
    stats.visible++
    if(l.lod.lod===1)stats.far++
    else stats.near++
    return position
  }
  function finish(){
    if(!open)throw new Error('Call reset() before finish()')
    open=false
    for(let k=0;k<levels.length;k++){
      const {mesh,single,lod,used}=levels[k]
      if(!used)continue
      const draw=used===1?single:mesh
      if(used===1){
        mesh.getMorphAt(0,single)
        if(mesh!==single){
          mesh.getMatrixAt(0,matrix);single.setMatrixAt(0,matrix);single.setMorphAt(0,single)
          single.castShadow=mesh.castShadow;single.receiveShadow=mesh.receiveShadow
        }
      }
      draw.count=used
      draw.instanceMatrix.needsUpdate=draw.morphTexture.needsUpdate=true
      draw.visible=true
      stats.calls++;stats.triangles+=lod.parts[0].triangles*used
    }
    root.visible=stats.visible>0
    return stats
  }
  function dispose(){
    if(disposed)return
    disposed=true;open=false
    for(const {mesh,single,geo} of levels){
      mesh.dispose()
      if(single!==mesh)single.dispose()
      geo.dispose()
    }
    root.removeFromParent();root.clear()
  }
  return {model,root,parts,stats,reset,place,finish,dispose}
}
