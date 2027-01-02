import { Bone, BufferAttribute, BufferGeometry, DetachedBindMode, Group, Matrix4, Skeleton, SkinnedMesh, Vector3 } from 'three'
import { makeFrame, orient } from './frame.js'

// A small block of distant skins or nearby wing panels shares one draw.
// Only the index offsets and the four local bone indices differ between
// copies. Allocate the next block only when it becomes visible.
function sharedSkin(geo,n,joints) {
  const out=new BufferGeometry(),vertices=geo.attributes.position.count
  for(const [name,attr] of Object.entries(geo.attributes)) {
    const data=new attr.array.constructor(attr.array.length*n)
    for(let i=0;i<n;i++) {
      const start=i*attr.array.length
      data.set(attr.array,start)
      if(name==='skinIndex'&&i)for(let k=start;k<start+attr.array.length;k++)data[k]+=i*joints
    }
    out.setAttribute(name,new BufferAttribute(data,attr.itemSize,attr.normalized))
  }
  const count=geo.index.count,indices=new Uint16Array(count*n)
  for(let i=0;i<n;i++)for(let j=0;j<count;j++)indices[i*count+j]=geo.index.getX(j)+vertices*i
  out.setIndex(new BufferAttribute(indices,1))
  out.setDrawRange(0,0)
  return out
}

export function makeSkinGroup(parent,model,capacity,batchFar=false,packNear=1) {
  const size=model.anchors.skin,root=new Group(),parts=[]
  const inverse=new Matrix4(),identity=new Matrix4(),body=makeFrame(),scale=new Vector3()
  const stats={visible:0,near:0,close:0,far:0,culled:0,triangles:0,calls:0}
  const placement=new Matrix4(),owned=[]
  const levels=[model,model.distant,model.close].map(lod=>{
    if(!lod)return null
    const geo=lod.parts[0].geo
    const limit=lod.lod===1?(batchFar?16:1):packNear
    const batch=limit>1&&geo.index?
      Math.max(1,Math.min(capacity,limit,Math.floor(240/size),Math.floor(65534/geo.attributes.position.count))):1
    return {lod,slots:[],used:0,batch}
  })
  root.name=model.key
  root.visible=false
  parent.add(root)
  function allocate(level) {
    const {lod,slots,batch}=level
    const part=lod.parts[0]
    const copies=Math.min(batch,capacity-slots.length*batch)
    const skeleton=new Skeleton(Array.from({length:size*copies},()=>new Bone()))
    const geo=copies>1?sharedSkin(part.geo,copies,size):part.geo
    if(copies>1)owned.push(geo)
    const mesh=new SkinnedMesh(geo,part.mat)
    mesh.bindMode=DetachedBindMode
    mesh.bind(skeleton,identity)
    mesh.name=lod.key+'/coat/'+(lod.lod===1?'far':lod===model.close?'close':'near')+'/'+slots.length
    mesh.visible=mesh.frustumCulled=mesh.matrixAutoUpdate=false
    mesh.castShadow=slots[0]?.castShadow??false
    mesh.receiveShadow=true
    root.add(mesh)
    slots.push(mesh)
    parts.push({...part,geo,mesh,coarse:lod.lod===1})
    return mesh
  }
  for(const level of levels) if(level) allocate(level)
  let view,open=false,disposed=false
  function reset(next=null) {
    if(disposed) throw new Error('Disposed animal group')
    root.visible=false
    root.updateWorldMatrix(true,false)
    if(!(root.matrixWorld.determinant()>0)) throw new RangeError('Mirrored or singular parent')
    inverse.copy(root.matrixWorld).invert()
    view=next
    stats.visible=stats.near=stats.close=stats.far=stats.culled=stats.triangles=stats.calls=0
    for(const level of levels) if(level) {
      for(let i=0;i*level.batch<level.used;i++) level.slots[i].visible=false
      level.used=0
    }
    open=true
  }
  function place(pose) {
    if(!open) throw new Error('Call reset() before place()')
    if(!pose||pose.visible===false) return null
    if(view&&!view.visible(pose.position,model.radius*(pose.scale??1)*Math.max(1,pose.aspect??1))) {stats.culled++;return null}
    if(stats.visible>=capacity) throw new RangeError(model.key+' capacity exceeded')
    if(!Number.isFinite(pose.position.lengthSq()+pose.forward.lengthSq()+pose.up.lengthSq())||
        pose.skin&&pose.skin.length!==size) throw new TypeError('Invalid skinned pose')
    orient(body,pose.up,pose.forward,pose.bank,pose.pitch)
    const d2=view?view.eye.distanceToSquared(pose.position):0
    const level=levels[1]&&view&&d2>(view.nearSpans*model.span)**2?levels[1]:
      levels[2]&&(!view||d2<(view.closeSpans*model.span)**2)?levels[2]:levels[0]
    const slot=Math.floor(level.used/level.batch),at=level.used%level.batch
    const mesh=level.slots[slot]??allocate(level)
    const packed=mesh.skeleton.bones.length>size
    const frame=packed?placement:mesh.matrix
    frame.makeBasis(body.forward,body.up,body.across).setPosition(pose.position).premultiply(inverse)
    if(pose.scale!=null||pose.aspect!=null) {
      const height=pose.scale??1,length=height*(pose.aspect??1)
      if(!(height>0&&length>0&&Number.isFinite(height+length))) throw new RangeError('Invalid animal scale')
      frame.scale(scale.set(length,height,height))
    }
    mesh.matrixWorldNeedsUpdate=true
    for(let i=0;i<size;i++) {
      const m=pose.skin?pose.skin[i]:identity
      if(!m?.isMatrix4||!(m.determinant()>0)) throw new RangeError('Invalid joint '+i)
      const joint=mesh.skeleton.bones[at*size+i].matrixWorld
      if(packed)joint.multiplyMatrices(frame,m)
      else joint.copy(m)
    }
    if(packed)mesh.geometry.setDrawRange(0,(at+1)*level.lod.parts[0].triangles*3)
    mesh.visible=true
    level.used++
    stats.visible++
    if(!at)stats.calls++
    if(level===levels[2]) stats.close++
    stats.triangles+=level.lod.parts[0].triangles
    if(level.lod.lod===1) stats.far++
    else stats.near++
    return pose.position
  }
  function finish() {
    if(!open) throw new Error('Call reset() before finish()')
    open=false
    for(const level of levels)if(level)for(let i=0;i*level.batch<level.used;i++)level.slots[i].skeleton.update()
    root.visible=stats.visible>0
    return stats
  }
  function dispose() {
    if(disposed) return
    disposed=true
    open=false
    root.removeFromParent()
    for(const {mesh} of parts) mesh.skeleton.dispose()
    for(const geo of owned)geo.dispose()
    owned.length=0
    root.clear()
  }
  return {model,root,parts,stats,reset,place,finish,dispose}
}
