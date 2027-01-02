import {identifyPlant} from './taxonomy.js'
import * as T from 'three/webgpu'
import {attribute,positionGeometry,normalGeometry,transformNormalToView,vec2,vec3,normalize,
  mix,float,smoothstep,sin,texture,max} from 'three/tsl'
import {positive,unit,fieldState,LeafMaterial,centroid,maps} from './foliage.js'
import {getHedgePlan,hedgeProfiles} from './hedge-plan.js'
import {getPlantTemplate,getPlantMap} from './geometry.js'

const textures=new Map()
function detail(species,material){
  let entry=textures.get(species)
  if(!entry){
    const {data,width,height}=getPlantMap(species)
    const map=new T.DataTexture(data,width,height)
    map.wrapS=map.wrapT=T.RepeatWrapping
    map.generateMipmaps=true
    map.anisotropy=4
    map.minFilter=T.LinearMipmapLinearFilter
    map.magFilter=T.LinearFilter
    map.needsUpdate=true
    textures.set(species,entry={map,users:0})
  }
  entry.users++
  function release(){
    material.removeEventListener('dispose',release)
    if(--entry.users===0){entry.map.dispose();textures.delete(species)}
  }
  material.addEventListener('dispose',release)
  return entry.map
}

function hedgeMaterial(species,u,height){
  const mat=new LeafMaterial({side:T.DoubleSide})
  const organ=attribute('organ','vec4'),hinge=attribute('hinge','vec4')
  const leaf=organ.x,local=positionGeometry.sub(hinge.xyz)
  const base=organ.w,scale=u.height.div(height).mul(u.growth)
  const phase=hinge.x.mul(4.7).add(hinge.z.mul(7.21)).add(u.time.mul(2.07))
  const tilt=sin(phase).mul(u.wind.clamp(-1,1)).mul(u.gusts).mul(.086)
  // Clippers leave a stiff, continuous silhouette. Only the fringe moves.
  const y=positionGeometry.y.sub(base).add(local.x.mul(tilt).mul(leaf))
  mat.positionNode=vec3(positionGeometry.x,base.add(y.mul(scale)),positionGeometry.z)
  const n=normalGeometry
  const normal=vec3(n.x,n.y.div(max(scale,.001)).add(leaf.mul(.14)),n.z)
  mat.normalNode=normalize(centroid(transformNormalToView(normal)))
  const fresh=attribute('tint','vec4'),old=attribute('ripeTint','vec3')
  const dry=u.stress.mul(.76).add(u.autumn.mul(hedgeProfiles[species].turn??.21)).add(smoothstep(.69,1,u.ripe).mul(.22)).saturate()
  const color=mix(fresh.rgb,old,dry).mul(float(1).sub(u.wet.mul(.24)))
  const tex=texture(detail(species,mat),centroid(vec2(organ.z,organ.y).mul(1.63)))
  const shade=tex.r.sub(hedgeProfiles[species].tile??.63).mul(1.48).add(1)
  const warm=tex.g.sub(.5)
  const glaze=vec3(warm.mul(.47).add(1),1,tex.b.mul(.32).add(.84)).mul(shade)
  mat.colorNode=centroid(color).mul(mix(glaze,vec3(1),centroid(leaf)))
  mat.surface(fresh.a.mul(leaf),mix(.68,.92,leaf),.16,u.wet,
    {u,species,evergreen:species!=='hornbeamHedge'})
  mat.fieldNode=maps(u,tilt,leaf,float(0),u.wet,u.stress,u.ripe)
  return mat
}

const levels=['stand','far','mid','near']
function tier(lod){
  if(lod==null||lod==='auto')return null
  const selected=Number.isInteger(lod)?levels[lod+1]:lod
  if(!levels.includes(selected)||lod===-1)throw new RangeError('Invalid hedge detail level')
  return selected
}

// A complete run uses one draw. Pass a prepared plan and span index to
// manage individual pieces in an editor. Each tier is built at most once.
export function createHedge(options={}){
  const plan=options.plan??getHedgePlan(options)
  const {species,height}=plan
  if(options.species&&options.species!==species)throw new RangeError('Hedge plan and species must match')
  const {span,quality=1,distance=48,windDirection=[.93,.36],castShadow=false,receiveShadow=true}=options
  if(span!=null&&(!Number.isInteger(span)||!plan.spans[span]))throw new RangeError('Unknown hedge span')
  positive(distance,'distance')
  const fixed=tier(options.lod)
  const profile=hedgeProfiles[species]
  const group=new T.Group()
  group.name=profile.label
  identifyPlant(group,species)
  const state=fieldState(group,windDirection,height,options)
  const {u}=state
  u.growth.value=unit(options.growth??1,'growth')
  const bounds=new T.Box3(),point=new T.Vector3()
  for(const s of span==null?plan.spans:[plan.spans[span]]){
    bounds.expandByPoint(point.fromArray(s.bounds.min))
    bounds.expandByPoint(point.fromArray(s.bounds.max))
  }
  const mat=hedgeMaterial(species,u,height)
  const meshes=new Map(),clip=new T.Matrix4(),frustum=new T.Frustum(),view=new T.Box3()
  let active,disposed=false
  function load(lod){
    if(meshes.has(lod))return meshes.get(lod)
    const raw=getPlantTemplate(species,{plan,span,lod})
    const geometry=new T.BufferGeometry()
    for(const [key,a] of Object.entries(raw.attributes))geometry.setAttribute(key,a)
    geometry.setIndex(raw.index)
    geometry.userData.spans=raw.spans
    geometry.boundingBox=bounds.clone()
    const mesh=new T.Mesh(geometry,mat)
    identifyPlant(mesh,species)
    mesh.receiveShadow=receiveShadow;mesh.castShadow=castShadow
    mesh.frustumCulled=false;mesh.visible=false
    mesh.name=profile.label+' · '+lod
    meshes.set(lod,mesh);group.add(mesh)
    return mesh
  }
  function update(camera,time,wind=.55,contact=null,debug=false){
    if(disposed||bounds.isEmpty())return
    const eye=state.update(camera,time,wind,contact,debug)
    view.copy(bounds)
    view.max.y+=Math.max(0,u.height.value-height)+.015
    const d=view.distanceToPoint(eye)
    clip.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse).multiply(group.matrixWorld)
    frustum.setFromProjectionMatrix(clip,camera.coordinateSystem,camera.reversedDepth)
    // A hedge out of the picture may still throw its shadow into it.
    const visible=d<distance&&u.growth.value>0&&(castShadow||frustum.intersectsBox(view))
    if(active)active.visible=false
    if(!visible)return
    const range=quality===2?d*.53:d
    const next=fixed??(range>profile.standAt?'stand':range>profile.mid?'far':quality&&range<profile.detail?'near':'mid')
    active=load(next)
    active.visible=true
  }
  return {group,plan,bounds,update,setConditions:state.setConditions,
    setGrowth(value){u.growth.value=unit(value,'growth')},
    setHeight(value){u.height.value=positive(value,'height')},
    dispose(){
      if(disposed)return
      disposed=true
      group.removeFromParent()
      for(const m of meshes.values())m.geometry.dispose()
      meshes.clear();group.clear();mat.dispose()
    }}
}
