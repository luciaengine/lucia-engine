import {
  Bone,DetachedBindMode,Group,InstancedMesh,Matrix4,Quaternion,Skeleton,SkinnedMesh,SphereGeometry
} from 'three'
import {MeshStandardNodeMaterial} from 'three/webgpu'
import {normalView,positionViewDirection,vec3} from 'three/tsl'
import {clamp,smooth} from './frame.js'
import {solver} from './joints.js'
import {animalSpecies} from './animals.js'
import {Skin,vec} from './stag-shape.js'
import {buildBody} from './stag-body.js'
import {buildHead,chinTrail} from './stag-head.js'
import {coatStag,stagMaterial} from './stag-coat.js'
import {makeStagMotion,drinkingDuration} from './stag-motion.js'
import {pitch,poll,HEAD,JAW,EAR,EYE,TAIL,LEG} from './stag-skeleton.js'

export {makeStagMotion,drinkingDuration}

export const redStag=Object.freeze({
  key:'red-stag',name:'Red deer stag',latin:animalSpecies['red-deer'].latin,kind:'mammal',
  motion:'drinking',height:1.314,duration:drinkingDuration
})

function createLevel(geometry,material,skeleton,level) {
  const mesh=new SkinnedMesh(geometry,material)
  mesh.name=redStag.key+'/'+level
  mesh.bindMode=DetachedBindMode
  mesh.bind(skeleton,new Matrix4())
  mesh.castShadow=mesh.receiveShadow=true
  mesh.frustumCulled=mesh.matrixAutoUpdate=mesh.visible=false
  const triangles=geometry.index.count/3
  const bytes=Object.values(geometry.attributes).reduce((n,a)=>n+a.array.byteLength,geometry.index.array.byteLength)
  return {mesh,triangles,bytes}
}

// Rebase the existing herd palette onto the same pose. Its shorter legs
// and two neck segments have different rest coordinates. Neither the
// catalogue geometry nor the catalogue material is changed or owned here.
function distantLevel(model,paws) {
  const a=model.anchors,material=new MeshStandardNodeMaterial({vertexColors:true,side:model.parts[0].mat.side})
  const bones=Array.from({length:a.skin},()=>new Bone())
  const skeleton=new Skeleton(bones)
  const matrices=bones.map(bone=>bone.matrixWorld),{shaft}=solver(matrices)
  const point=xyz=>vec().fromArray(xyz)
  const base=point(a.neck),nape=point(a.nape),head=point(a.head),limbs=a.legs.map(row=>row.map(point))
  const from=vec(),joint=vec(),to=vec()
  const map=new Uint8Array(a.skin),bind=bones.map(()=>new Matrix4().makeTranslation(0,-model.foot,0))
  function align(i,j,from,to,angle=0) {
    map[i]=j
    bind[i].makeRotationZ(angle)
    bind[i].setPosition(to.clone().sub(vec().fromArray(from).applyMatrix4(bind[i])))
  }
  map[1]=1
  for(const id of [4,5,6,7,8,9,12,13]){
    const target=id===5||id===6?EAR+id-5:id===7||id===8?EYE+id-7:id===9?JAW:HEAD
    align(id,target,a.head,poll,pitch-a.skullTilt)
  }
  map[10]=TAIL
  for(let i=0;i<4;i++){
    align(21+4*i,LEG+5*i+4,a.feet[i],paws[i].sole)
  }
  function apply(skin) {
    for(let i=0;i<bones.length;i++)matrices[i].multiplyMatrices(skin[map[i]],bind[i])
    from.copy(base).applyMatrix4(matrices[2])
    joint.set(.703,1.345,0).applyMatrix4(skin[5])
    to.copy(poll).applyMatrix4(skin[HEAD])
    shaft(3,base,nape,from,joint)
    shaft(11,nape,head,joint,to)
    for(let i=0;i<4;i++){
      const links=limbs[i],target=paws[i].joints,id=18+4*i
      to.copy(links[3]).applyMatrix4(matrices[id+3])
      for(let j=0;j<3;j++)shaft(id+j,links[j],links[j+1],target[j],j===2?to:target[j+1])
      matrices[14+i].copy(matrices[id])
    }
    skeleton.update()
  }
  return {level:createLevel(model.parts[0].geo,material,skeleton,3),apply,
    dispose(){skeleton.dispose();material.dispose()}}
}

// Evaluate the same elapsed-time clip at detachment. A drop retains the
// velocity of the lip at release, even on the first frame after a seek.
function droplets(options) {
  const sample=makeStagMotion(options),height=options.waterHeight??-.035
  // Release, time on the chin, radius, profile stations and side.
  const beads=[
    [3.331,.192,.0042,16.3,19.7,.67],[3.528,.147,.0028,17.1,19.35,-.53],
    [3.914,.286,.0037,15.2,19.29,.91],[4.171,.229,.0032,16.1,18.96,-.77],
    [4.57,.344,.0044,15.3,18.7,.95],[5.13,.321,.0031,16.2,18.51,.64]
  ].map(([time,run,radius,start,end,side])=>({
    time,run,radius,trail:chinTrail(start,end,side),origin:vec(),velocity:vec(),yaw:NaN,pitch:NaN
  }))
  const geo=new SphereGeometry(1,10,7),mat=new MeshStandardNodeMaterial({roughness:.088})
  const profile=geo.attributes.position
  for(let i=0;i<profile.count;i++){
    const y=profile.getY(i),w=1-.23*y
    profile.setXYZ(i,profile.getX(i)*w,y,profile.getZ(i)*w)
  }
  geo.computeVertexNormals()
  const fresnel=normalView.dot(positionViewDirection).abs().oneMinus().pow(3)
  // The dark horizon separates a reflected sky from its inverted
  // image near the bottom of the bead. Keep both at pixel scale.
  const spark=normalView.dot(vec3(.301,.452,.84)).max(0).pow(89)
  const sky=normalView.y.max(0).pow(3).mul(.71)
  const river=normalView.y.negate().max(0).pow(1.7)
  mat.colorNode=vec3(.052,.073,.076).add(fresnel.mul(.39))
  mat.emissiveNode=vec3(.86,.92,.97).mul(sky.add(fresnel.mul(.58)).add(spark.mul(3)))
    .add(vec3(.47,.68,.72).mul(river))
  const mesh=new InstancedMesh(geo,mat,beads.length)
  mesh.name='Muzzle drops'
  mesh.frustumCulled=false
  const pos=vec(),size=vec(),point=vec(),jaw=vec(),q=new Quaternion(),m=new Matrix4()
  function anchor(pose,bead,out) {
    const t=clamp(1+(pose.seconds-bead.time)/bead.run),path=bead.trail
    const u=t*(path.length-1),i=Math.min(Math.floor(u),path.length-2)
    const a=path[i],b=path[i+1],w=a.weight+(b.weight-a.weight)*(u-i)
    point.lerpVectors(a.point,b.point,u-i)
    jaw.copy(point).applyMatrix4(pose.skin[JAW])
    out.copy(point).applyMatrix4(pose.skin[HEAD]).lerp(jaw,w).applyMatrix4(pose.matrix)
    out.y-=bead.radius*(.42*smooth(0,.63,t)+1.27*smooth(.72,1,t))
  }
  function update(pose,controls) {
    const yaw=controls?.headYaw??0,pitch=controls?.headPitch??0
    let count=0
    for(let i=0;i<beads.length;i++){
      const bead=beads[i],dt=pose.seconds-bead.time
      if(dt<=-bead.run||dt>.83)continue
      if(dt<0)anchor(pose,bead,pos)
      else{
        // The bank is static. Only the two head offsets can change
        // the point of release. Avoid solving the rig twice per frame
        // for every airborne drop when the offsets are unchanged.
        if(bead.yaw!==yaw||bead.pitch!==pitch){
          anchor(sample(bead.time-.005,controls),bead,bead.velocity)
          anchor(sample(bead.time,controls),bead,bead.origin)
          bead.velocity.subVectors(bead.origin,bead.velocity).multiplyScalar(200)
          bead.yaw=yaw
          bead.pitch=pitch
        }
        pos.copy(bead.origin).addScaledVector(bead.velocity,dt)
        pos.y-=4.905*dt*dt
      }
      if(pos.y<height)continue
      const r=bead.radius*smooth(-bead.run,-bead.run*.39,dt)
      const stretch=1.12+.78*smooth(-.071,0,dt)-.59*smooth(0,.114,dt)
      size.set(r,r*stretch,r)
      mesh.setMatrixAt(count++,m.compose(pos,q,size))
    }
    mesh.count=count
    mesh.visible=count>0
    if(count)mesh.instanceMatrix.needsUpdate=true
  }
  return {mesh,update,dispose(){mesh.dispose();geo.dispose();mat.dispose()}}
}

/** A single close subject, in the coordinates of the supplied ground. */
export function makeRedStag(options={}) {
  const far=options.far?.distant??options.far
  if(far!=null&&(far.key!=='red-deer'||far.lod!==1||far.anchors?.skin!==34))
    throw new TypeError('Expected the distant red-deer model')
  const root=new Group(),levels=[]
  root.name=redStag.key
  const sample=makeStagMotion(options),pose=sample(0)
  const skeleton=new Skeleton(pose.skin.map(()=>new Bone()))
  const {mat,wet,fall}=stagMaterial()
  for(let i=0;i<3;i++){
    const skin=new Skin(i)
    buildBody(skin)
    buildHead(skin)
    levels.push(createLevel(coatStag(skin),mat,skeleton,i))
  }
  const distant=far?distantLevel(far,pose.paws):null
  if(distant)levels.push(distant.level)
  const drops=droplets(options)
  for(const level of levels)root.add(level.mesh)
  root.add(drops.mesh)
  let current=0,disposed=false
  function apply() {
    const mesh=levels[current].mesh
    mesh.matrix.copy(pose.matrix)
    mesh.matrixWorldNeedsUpdate=true
    mesh.visible=true
    if(current===3)distant.apply(pose.skin)
    else{
      for(let i=0;i<pose.skin.length;i++)skeleton.bones[i].matrixWorld.copy(pose.skin[i])
      skeleton.update()
    }
    drops.mesh.visible=current!==3&&drops.mesh.count>0
  }
  function setLevel(index) {
    if(disposed)throw new Error('Disposed stag')
    if(!Number.isInteger(index)||!levels[index])throw new RangeError('Unavailable stag level')
    if(current===index)return
    levels[current].mesh.visible=false
    current=index
    apply()
  }
  function drinking(seconds,controls) {
    if(disposed)throw new Error('Disposed stag')
    sample(seconds,controls)
    wet.value=pose.wet
    const down=1-pose.lift
    // Let go of the extra sag quickly as the neck swings upright.
    // A linear offset would stretch the mane halfway through the lift.
    fall.value.set(.023*down,-.197*down**3,.007*Math.sin(5.36*pose.seconds))
    drops.update(pose,controls)
    apply()
    return pose
  }
  function dispose() {
    if(disposed)return
    disposed=true
    root.removeFromParent()
    root.clear()
    skeleton.dispose()
    for(let i=0;i<3;i++)levels[i].mesh.geometry.dispose()
    mat.dispose()
    distant?.dispose()
    drops.dispose()
  }
  drinking(0)
  return {key:redStag.key,root,levels,pose,drinking,setLevel,dispose,get level(){return current}}
}
