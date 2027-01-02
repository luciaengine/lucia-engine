import * as T from 'three/webgpu'
import {attribute,uniform,texture,vec3,float,dot,mix,smoothstep,normalLocal,normalView,transformNormalToView,positionGeometry,positionLocal} from 'three/tsl'
import {positive,unit} from './seed.js'
import {applyLeafTransmissionNode,leafTransmittance} from './transmission-node.js'
import {uploadPrefix} from './foliage.js'
import {point3} from './surface-net.js'
import {requireStaticMesh} from './surface-proxy.js'
import {createSurfaceField} from './surface-field.js'
import {surfaceBuffers} from './surface-geometry.js'
import {identifyPlant} from './taxonomy.js'
import {surfacePixels} from './surface-map.js'

let detail,users=0
function grain(material){
  if(!detail){
    const {data,width,height}=surfacePixels()
    detail=new T.DataTexture(data,width,height)
    detail.wrapS=detail.wrapT=T.RepeatWrapping
    detail.generateMipmaps=true
    detail.minFilter=T.LinearMipmapLinearFilter;detail.magFilter=T.LinearFilter
    detail.anisotropy=4;detail.needsUpdate=true
  }
  users++
  material.addEventListener('dispose',function release(){
    material.removeEventListener('dispose',release)
    if(--users===0){detail.dispose();detail=null}
  })
  return detail
}

// Three projections without UVs or tangents. The last two channels
// carry signed texture-space gradients in the same frame as the pigment.
export function surfacePrint(map,p,n){
  const w=n.pow2().pow2()
  const mask=w.div(w.x.add(w.y).add(w.z).max(.001))
  const x=texture(map,p.zy),y=texture(map,p.xz),z=texture(map,p.xy)
  const dx=x.ba.sub(128/255).mul(mask.x)
  const dy=y.ba.sub(128/255).mul(mask.y)
  const dz=z.ba.sub(128/255).mul(mask.z)
  const slope=vec3(dy.x.add(dz.x),dx.y.add(dz.y),dx.x.add(dy.y))
  const sample=x.rg.mul(mask.x).add(y.rg.mul(mask.y)).add(z.rg.mul(mask.z))
  return {slope,sample}
}

export function grainNormal(slope,axis=normalLocal){
  const n=axis.normalize()
  const tangent=slope.sub(n.mul(dot(n,slope)))
  return transformNormalToView(n.sub(tangent)).normalize()
}

function matMaterial(far,relief,tile,debug,fade,translucency){
  const mat=new T.MeshStandardNodeMaterial({roughness:.899,metalness:0})
  mat.polygonOffset=true;mat.polygonOffsetFactor=-1;mat.polygonOffsetUnits=-1
  const root=attribute('root','vec3'),axis=attribute('baseNormal','vec3')
  const layer=attribute('layer','vec4'),tone=attribute('pigment','vec3')
  const mass=layer.x,wet=layer.y
  let pigment=tone,opacity=smoothstep(.119,.293,mass.add(fade).sub(1)),rough=float(.956).sub(wet.mul(.289))
  if(!far){
    const distant=attribute('distant','vec4')
    const map=grain(mat),p=mix(root,positionLocal,.782).div(tile)
    const {sample,slope}=surfacePrint(map,p,mix(axis,normalLocal,.842))
    const weave=mix(sample.r,sample.g,layer.z).sub(.493).mul(relief)
    mat.normalNode=grainNormal(slope.mul(Math.min(1.71,.221/tile)).mul(relief),mix(axis,normalLocal,relief))
    const sheen=normalView.z.abs().oneMinus().pow(3.2).mul(layer.w).mul(.362)
    pigment=mix(distant.rgb,tone.mul(weave.mul(1.419).add(1).max(.197)).mul(sheen.add(1)),relief)
    rough=rough.add(weave.mul(-.135)).clamp(.48,.993)
    const breakup=weave.mul(.33).add(sample.g.sub(.5).mul(.094).mul(relief))
    opacity=smoothstep(.119,.293,mix(distant.w,mass,relief).add(breakup.mul(smoothstep(.036,.202,mass))))
    mat.positionNode=mix(root.add(axis.mul(.00169)),positionGeometry,relief)
  }
  const biomass=mix(vec3(.016,.029,.026),vec3(.764,.948,.225),mass)
  const water=mix(vec3(.279,.117,.038),vec3(.047,.646,.977),wet)
  const tint=debug.equal(1).select(biomass,water)
  mat.colorNode=debug.equal(0).select(pigment,tint.mul(.167))
  mat.emissiveNode=debug.equal(0).select(vec3(0),tint.mul(.791))
  mat.roughnessNode=rough
  mat.opacityNode=debug.equal(0).select(opacity,1)
  mat.alphaTest=.46
  if(translucency){
    // The mat is backed by the support. Only its sparse fringe is thin.
    const colour=mix(vec3(...leafTransmittance('lichen')),vec3(...leafTransmittance('moss')),layer.w)
    const fringe=debug.equal(0).select(mass.oneMinus().saturate().mul(.42),0)
    applyLeafTransmissionNode(mat,{translucency,transmittance:colour.mul(fringe)})
  }
  return mat
}

// Scale about the tuft's mount, before Three applies the instance matrix.
class TuftMaterial extends T.MeshStandardNodeMaterial {
  static get type(){return 'SurfaceTuftMaterial'}
  setupPosition(builder){
    positionLocal.mulAssign(this.sprout)
    return super.setupPosition(builder)
  }
}

const noPick=()=>{}
function bufferGeometry(meta,far){
  const geometry=new T.BufferGeometry()
  for(const name of ['position','normal','color','layer','root','baseNormal']){
    const b=new T.BufferAttribute(meta[name],name==='layer'?4:3)
    if(name!=='root'&&name!=='baseNormal')b.setUsage(T.DynamicDrawUsage)
    geometry.setAttribute(name==='color'?'pigment':name,b)
  }
  if(!far)geometry.setAttribute('distant',new T.BufferAttribute(new Uint8Array(meta.layer.length),4,true).setUsage(T.DynamicDrawUsage))
  geometry.setIndex(new T.BufferAttribute(meta.index,1).setUsage(T.DynamicDrawUsage))
  return geometry
}
function tuftGeometry(template){
  const geometry=new T.BufferGeometry()
  for(const name of ['position','normal','color'])geometry.setAttribute(name,new T.BufferAttribute(template[name],3))
  geometry.setIndex(new T.BufferAttribute(template.index,1))
  return geometry
}

// Store the far mesh's interpolated color and coverage at the same
// barycentric positions as the finer mesh. This four-byte target is
// populated only on entering the transition band or after an edit.
function blendTarget(mesh,coat,far,net){
  const dest=mesh.geometry.attributes.distant,a=dest.array
  const {baseCount,count,parents}=net
  for(let i=0;i<baseCount;i++){
    for(let k=0;k<3;k++)a[4*i+k]=Math.round(255*Math.min(1,far.color[3*i+k]))
    a[4*i+3]=Math.round(255*far.layer[4*i])
  }
  for(let i=baseCount;i<count;i++){
    const j=(i-baseCount)*2,x=4*parents[j],y=4*parents[j+1]
    for(let k=0;k<4;k++)a[4*i+k]=(a[x+k]+a[y+k]+1)>>1
  }
  dest.needsUpdate=true
  // Extend the trimmed range only where the low-pass mask grows across
  // an edge. Keep its tail available to the full-surface inspector.
  const index=coat.index
  let size=coat.count
  for(let k=size;k<index.length;k+=3){
    if(Math.max(a[4*index[k]+3],a[4*index[k+1]+3],a[4*index[k+2]+3])<34)continue
    for(let j=0;j<3;j++){
      const saved=index[k+j]
      index[k+j]=index[size+j];index[size+j]=saved
    }
    size+=3
  }
  if(size>coat.count)mesh.geometry.index.needsUpdate=true
  return size
}

// Compact the visible mounts before submitting a near batch. Retain the
// last slot order so small camera movements need no new buffer upload.
function selectMounts(batch,part,eye,frustum,limit,ortho,refresh){
  const {matrix,color,count}=batch,slots=part.userData.slots
  const m=part.instanceMatrix,c=part.instanceColor
  let n=0,changed=false
  for(let i=0;i<count;i++){
    const t=16*i,x=matrix[t+12],y=matrix[t+13],z=matrix[t+14]
    const dx=ortho?ortho.x:eye.x-x,dy=ortho?ortho.y:eye.y-y,dz=ortho?ortho.z:eye.z-z
    const u=matrix[t+4],v=matrix[t+5],w=matrix[t+6]
    const face=u*dx+v*dy+w*dz
    // Keep silhouettes and their shadows on rounded and folded surfaces.
    if(face<0&&face*face>.118*(u*u+v*v+w*w)*(dx*dx+dy*dy+dz*dz))continue
    let visible=true
    for(const plane of frustum.planes){
      const a=plane.normal
      if(a.x*x+a.y*y+a.z*z+plane.constant < -limit){visible=false;break}
    }
    if(!visible)continue
    if(refresh||slots[n]!==i+1){
      slots[n]=i+1;changed=true
      for(let j=0;j<16;j++)m.array[n*16+j]=matrix[t+j]
      for(let j=0;j<3;j++)c.array[n*3+j]=color[i*3+j]
    }
    n++
  }
  if(refresh)slots.fill(0,n)
  part.count=n;part.visible=n>0
  if(changed){
    const ranges=part.userData.ranges??=[{start:0,count:0},{start:0,count:0}]
    uploadPrefix(m,ranges[0],n*m.itemSize);uploadPrefix(c,ranges[1],n*c.itemSize)
  }
  return n
}

// The mount can include shear from a scaled, rotated parent. Keep the
// exact inverse matrix and refresh its world transform for ray hits even
// before the first scene render, or just after a rigid host moves.
class SurfaceMount extends T.Group {
  updateWorldMatrix(parents,children){
    super.updateWorldMatrix(parents,children,true)
  }
}

// Attach the returned group to the source mesh. Its static linear transform
// is baked into the metric sampling frame once and cancelled on the child.
// Movement of a rigid host then carries every tuft and edit with it.
export function createSurfaceCover(options={}){
  const {surface,field:prepared,quality=1,castShadow=false,receiveShadow=true,translucency=1}=options
  unit(translucency,'translucency')
  if(surface)requireStaticMesh(surface)
  const matrix=new T.Matrix4(),group=new SurfaceMount()
  group.name='Surface vegetation'
  if(surface){
    surface.updateWorldMatrix(true,false,true)
    if(options.matrix){
      if(!options.matrix.isMatrix4)throw new TypeError('Expected a surface matrix')
      matrix.copy(options.matrix)
    }else matrix.copy(surface.matrixWorld).setPosition(0,0,0)
    if(!Number.isFinite(matrix.determinant())||matrix.determinant()===0)throw new RangeError('Degenerate surface transform')
    group.matrix.copy(prepared?.net.matrix??matrix).invert()
    group.matrixAutoUpdate=false
  }
  const field=prepared??createSurfaceField({...options,geometry:surface?.geometry??options.geometry,matrix:surface?matrix:options.matrix})
  const get=surfaceBuffers(field,options)
  const detailed=quality!==0&&options.maxTufts!==0&&options.detailDensity!==0
  const near=positive(options.near??1.75,'near'),far=positive(options.far??6.3,'far')
  const distance=positive(options.distance??34,'distance'),tile=positive(options.textureScale??.175,'textureScale')
  if(!(near<far&&far<distance))throw new RangeError('Expected near < far < distance')
  const fade=uniform(1),relief=uniform(1),sprout=uniform(1),debug=uniform(0)
  const limit=.123*Math.max(1,options.thickness??1)
  const bounds=field.net.bounds.clone().expandByScalar(limit)
  const eye=new T.Vector3(),clip=new T.Matrix4(),frustum=new T.Frustum()
  const lastClip=new T.Matrix4(),back=new T.Vector3(),inverse=new T.Matrix4()
  const coats=new Map(),parts=new Map()
  const stats={lod:'hidden',triangles:0,draws:0,tufts:0,samples:field.net.count,area:field.net.surfaceArea,coverage:0,updates:0}
  let mode,blending=false,lastDebug=-1,previous='',revision=-1,tuftMat,disposed=false
  function setLOD(value){
    if(!['auto','near','mid','far'].includes(value))throw new RangeError('Invalid surface detail level')
    mode=value
  }
  function setDebug(value='none'){
    const id=['none','coverage','moisture'].indexOf(value)
    if(id===-1)throw new RangeError('Invalid surface view')
    debug.value=id
  }
  setLOD(options.lod??'auto')
  function add(mesh,name){
    mesh.name=name;mesh.raycast=noPick
    mesh.castShadow=castShadow;mesh.receiveShadow=receiveShadow
    mesh.frustumCulled=false;group.add(mesh)
    return mesh
  }
  function upload(lod,ortho){
    const {coat,tufts}=get(lod)
    const fresh=revision!==field.revision||previous!==lod
    let triangles=0,draws=0,detailCount=0
    for(const child of group.children)child.visible=false
    const base=lod==='far'?'far':'mid'
    const farTier=base==='far'
    let mesh=coats.get(base)
    if(!mesh){
      mesh=add(new T.Mesh(bufferGeometry(coat,farTier),matMaterial(farTier,relief,tile,debug,fade,translucency)),'Living mat')
      coats.set(base,mesh)
    }
    const geo=mesh.geometry
    if(mesh.userData.revision!==field.revision){
      for(const k of ['position','normal','pigment','layer'])geo.attributes[k].needsUpdate=true
      geo.index.needsUpdate=true
      mesh.userData.revision=field.revision
    }
    if(blending&&mesh.userData.blendVersion!==field.revision){
      mesh.userData.blendCount=blendTarget(mesh,coat,get('far').coat,field.net)
      mesh.userData.blendVersion=field.revision
    }
    geo.setDrawRange(0,debug.value?coat.index.length:blending?mesh.userData.blendCount:coat.count)
    mesh.visible=geo.drawRange.count>0
    if(mesh.visible){draws++;triangles+=geo.drawRange.count/3}
    for(const batch of tufts){
      if(!batch.count)continue
      if(!tuftMat){
        tuftMat=new TuftMaterial({roughness:.851,side:T.DoubleSide,vertexColors:true})
        tuftMat.sprout=sprout
        if(translucency){
          const colours=new Map()
          const pass=uniform(new T.Vector3()).onObjectUpdate(({object})=>{
            const name=object.name
            if(!colours.has(name))colours.set(name,new T.Vector3(...leafTransmittance(name)))
            return colours.get(name)
          })
          applyLeafTransmissionNode(tuftMat,{translucency,transmittance:pass})
        }
      }
      let part=parts.get(batch.species)
      if(!part||part.instanceMatrix.count!==batch.capacity){
        if(part){part.removeFromParent();part.dispose();part.geometry.dispose()}
        part=add(new T.InstancedMesh(tuftGeometry(batch.template),tuftMat,batch.capacity),batch.species)
        identifyPlant(part,batch.species)
        part.instanceMatrix.setUsage(T.DynamicDrawUsage)
        part.instanceColor=new T.InstancedBufferAttribute(new Float32Array(batch.capacity*3),3).setUsage(T.DynamicDrawUsage)
        part.userData.slots=new Uint32Array(batch.capacity)
        parts.set(batch.species,part)
      }
      const count=selectMounts(batch,part,eye,frustum,limit,ortho,fresh)
      if(!count)continue
      draws++;detailCount+=count
      triangles+=count*batch.template.index.length/3
    }
    if(fresh){stats.updates++;stats.coverage=field.coverage()}
    Object.assign(stats,{lod,triangles,draws,tufts:detailCount})
  }
  function update(camera){
    if(disposed)return
    group.updateWorldMatrix(true,false)
    camera.getWorldPosition(eye)
    inverse.copy(group.matrixWorld).invert();eye.applyMatrix4(inverse)
    const d=bounds.distanceToPoint(eye)
    clip.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse).multiply(group.matrixWorld)
    frustum.setFromProjectionMatrix(clip,camera.coordinateSystem,camera.reversedDepth)
    const hidden=field.growth===0||d>=distance||!frustum.intersectsBox(bounds)
    const auto=mode==='auto'
    const lod=hidden?'hidden':debug.value?'mid':!auto?mode:d>far?'far':d<near&&detailed?'near':'mid'
    sprout.value=auto?1-T.MathUtils.smoothstep(d,.643*near,near):1
    relief.value=debug.value?0:auto?1-T.MathUtils.smoothstep(d,Math.max(near,.716*far),far):1
    fade.value=auto?1-T.MathUtils.smoothstep(d,Math.max(far,.861*distance),distance):1
    const blend=lod==='mid'&&!debug.value&&relief.value<1
    if(blend===blending&&previous===lod&&revision===field.revision&&lastDebug===debug.value&&(lod!=='near'||clip.equals(lastClip)))return
    blending=blend;lastDebug=debug.value
    if(lod==='near')lastClip.copy(clip)
    if(hidden){
      for(const child of group.children)child.visible=false
      Object.assign(stats,{lod,draws:0,triangles:0,tufts:0,coverage:field.coverage()})
    }else{
      const ortho=camera.isOrthographicCamera?camera.getWorldDirection(back).negate().transformDirection(inverse):null
      upload(lod,ortho)
    }
    previous=lod;revision=field.revision
  }
  function paint(hit,stroke={}){
    if(disposed)return 0
    if(hit?.object&&surface&&hit.object!==surface)return 0
    const p=group.worldToLocal(point3(hit?.point??hit))
    return field.paint(p,{faceIndex:hit?.faceIndex,...stroke})
  }
  function dispose(){
    if(disposed)return
    disposed=true;group.removeFromParent()
    for(const mesh of coats.values()){mesh.geometry.dispose();mesh.material.dispose()}
    for(const part of parts.values()){part.geometry.dispose();part.dispose()}
    tuftMat?.dispose();parts.clear();coats.clear();group.clear()
    Object.assign(stats,{lod:'hidden',draws:0,triangles:0,tufts:0})
  }
  return {group,field,stats,paint,update,dispose,setLOD,setDebug,
    advance:field.advance,setConditions:field.setConditions,setGrowth:field.setGrowth,clear:field.clear,fill:field.fill}
}
