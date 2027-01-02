import {identifyPlant} from './taxonomy.js'
import * as T from 'three/webgpu'
import {attribute,positionGeometry,normalGeometry,transformNormalToView,vec3,normalize,
  mix,float,smoothstep,sin,length,cross,dot} from 'three/tsl'
import {finite,positive,unit,fieldState,LeafMaterial,pigment,centroid,gustNode,maps} from './foliage.js'
import {plantCatalog,getPlantTemplate} from './geometry.js'
import {climberTiers} from './climbing.js'
import {attachClimberDetail} from './tissue.js'

function wallMaterial(u,info){
  const vine=info.group==='climber',grape=info.species==='houseVine',rose=info.species==='climbingRose'
  const trained=vine&&!rose
  const support=trained?attribute('attachment','vec4'):null
  const mat=new LeafMaterial({side:T.DoubleSide})
  const organ=attribute('organ','vec4'),hinge=attribute('hinge','vec4')
  const anchor=attribute('anchor','vec3'),tint=attribute('tint','vec4')
  const ripe=attribute('ripeTint','vec3')
  const kind=organ.x,birth=organ.w
  const leaf=kind.equal(1).or(kind.equal(5))
  const age=u.ripe.add(float(.5).sub(birth).mul(.11)).add(u.stress.mul(.22)).saturate()
  let open=smoothstep(birth,birth.add(vine?.062:.19),u.growth)
  if(trained){
    const advance=u.growth.sub(birth).div(hinge.w.max(.000001)).saturate()
    open=hinge.w.greaterThan(0).select(advance,open)
  }
  if(info.profile.blooms){
    const bloom=smoothstep(rose?.066:.12,rose?.218:.4,age).mul(smoothstep(.69,.93,age).oneMinus())
    let fruit=smoothstep(.56,.88,age)
    if(info.species==='clematis')fruit=fruit.max(u.winter)
    open=open.mul(kind.equal(3).select(bloom,kind.equal(4).select(vine?fruit.mul(u.fruit):fruit,1)))
  }
  if(vine&&info.species!=='ivy'){
    let bare=leaf.or(kind.equal(3)).or(kind.equal(7))
    if(info.species!=='clematis')bare=bare.or(kind.equal(4))
    open=open.mul(bare.select(u.winter.oneMinus(),1))
  }else if(!vine)open=open.mul(kind.equal(3).select(u.winter.oneMinus(),1))
  // The runner stays attached. Leaf tips respond to wind as a rotation
  // about their petiole. Veins share the same hinge, phase and rotation.
  const base=rose?kind.equal(3).select(hinge.xyz,anchor):vine?anchor:hinge.xyz
  const pose=rose?kind.equal(3).select(mix(anchor,positionGeometry,smoothstep(.221,.483,age)),positionGeometry):positionGeometry
  const phase=hinge.x.mul(12).add(hinge.y.mul(19)).add(hinge.z.mul(8))
  const pressure=gustNode(hinge,u,.11,.44).mul(u.wind.clamp(-2,2))
  const flutter=sin(u.time.mul(4.35).add(phase)).mul(u.gusts)
  const angle=pressure.mul(u.direction.x.mul(.12).add(flutter.mul(.086))).clamp(-.26,.26)
  const axis=positionGeometry.sub(hinge.xyz)
  const s=sin(angle),c=angle.cos()
  const sway=leaf.select(open,0)
  const plane=trained?normalize(support.xyz):null
  const rotate=v=>trained?v.mul(c).add(cross(plane,v).mul(s)).add(plane.mul(dot(plane,v)).mul(c.oneMinus())):
    vec3(v.x.mul(c).sub(v.y.mul(s)),v.x.mul(s).add(v.y.mul(c)),v.z)
  const p=mix(base,pose,open).add(rotate(axis).sub(axis).mul(sway))
  const growth=vine?float(1):u.growth
  mat.positionNode=p.mul(u.height.div(info.height)).mul(growth)
  const up=leaf.select(.17,.05)
  const n=normalGeometry
  const rolled=rotate(n)
  mat.normalNode=normalize(centroid(transformNormalToView(mix(n,rolled,sway).add(vec3(0,up,.035)))))
  let color=mix(tint.rgb,ripe,smoothstep(grape?.8:.63,grape?1.125:.98,age.add(u.autumn.mul(.52))))
  if(grape){
    const berry=mix(mix(tint.rgb,pigment(0xa34b46),smoothstep(.43,.62,age)),ripe,smoothstep(.56,.82,age))
    color=kind.equal(4).select(berry,color)
  }
  const shade=trained?support.w.mul(.504).add(.681):smoothstep(.008,.113,p.z).mul(.33).add(.77)
  const wet=u.wet.mul(.84)
  mat.colorNode=centroid(color.mul(shade).mul(wet.mul(-.23).add(1)))
  if(trained)attachClimberDetail(mat,organ,grape||info.species==='ivy'||info.species==='bostonIvy')
  const exposure=leaf.select(.92,.73)
  const film=grape?kind.equal(4).select(wet.mul(.4).add(.46),wet):wet
  const petal=kind.equal(3)
  mat.surface(leaf.or(petal).select(tint.a,0),exposure,smoothstep(3,10,length(hinge.xyz.sub(u.eye))).mul(.22),
    trained?film.max(.085):film,{u,species:info.species,petal,evergreen:info.profile.evergreen||info.species==='ivy'})
  mat.fieldNode=maps(u,pressure,shade,float(0),wet,u.stress,age)
  return mat
}

function vector(input,label){
  const xyz=input?.isVector3?input.toArray():input
  if(!Array.isArray(xyz)||xyz.length!==3)throw new TypeError(label+' must be a Vector3 or [x, y, z]')
  return new T.Vector3(...xyz.map(x=>finite(x,label)))
}

// Stable counting sort at upload time. A growing plant submits the live
// prefix plus at most one unfinished bucket, still with a single draw.
function growthRanges(index,organ){
  const n=64,ends=new Uint32Array(n),src=index.array,sorted=new src.constructor(src.length)
  const bucket=i=>T.MathUtils.clamp(Math.floor(organ.getW(src[i])*n),0,n-1)
  for(let i=0;i<src.length;i+=3)ends[bucket(i)]+=3
  for(let i=1;i<n;i++)ends[i]+=ends[i-1]
  const cursor=ends.slice()
  for(let i=src.length-3;i>=0;i-=3){
    const j=cursor[bucket(i)]-=3
    sorted[j]=src[i];sorted[j+1]=src[i+1];sorted[j+2]=src[i+2]
  }
  src.set(sorted)
  return ends
}

// +X right, +Y up, +Z out from the wall. Host transforms still apply.
// The path, its depth samples and any opening mask are evaluated at creation.
export function createWallPlant(options={}){
  const {species='ivy',origin=[0,0,0],normal=[0,0,1],up=[0,1,0],windDirection=[.93,.36],
    quality=1,receiveShadow=true,castShadow=false,growth=1}=options
  const info=plantCatalog[species]
  if(!info||!['wall','climber'].includes(info.group))throw new RangeError('Unknown wall plant')
  if(info.group==='wall'&&options.path!=null)throw new RangeError('Only climbers use a path')
  if(!info.profile.attachment&&(options.support!=null||options.supportAt!=null))throw new RangeError('This species requires a flat guide')
  const y=vector(up,'up'),z=vector(normal,'normal').normalize()
  const x=new T.Vector3().crossVectors(y,z)
  if(x.lengthSq()<1e-10)throw new RangeError('up and normal must define a wall plane')
  x.normalize();y.crossVectors(z,x)
  const group=new T.Group()
  group.name=info.label
  identifyPlant(group,species)
  group.position.copy(vector(origin,'origin'))
  group.quaternion.setFromRotationMatrix(new T.Matrix4().makeBasis(x,y,z))
  const height=positive(options.height??info.height,'height')
  const distance=positive(options.distance??28,'distance')
  const state=fieldState(group,windDirection,height,options)
  const {u}=state
  u.growth.value=unit(growth,'growth')
  const auto=options.lod==null||options.lod==='auto'
  const fixed=typeof options.lod==='string'?info.lods.indexOf(options.lod):options.lod
  const stand=!!info.profile.standAt&&options.lod==='stand'
  if(!auto&&!stand&&(!Number.isInteger(fixed)||!info.lods[fixed]))throw new RangeError('Invalid plant detail level')
  const levels=auto?(quality?[0,1,2]:[0,1]):[stand?'stand':fixed]
  if(auto&&info.profile.standAt)levels.push('stand')
  // Compute one skeleton and one set of surface samples. Delay detailed
  // meshes until needed. Relief under individual blade edges is baked now.
  const bake=auto&&info.group==='climber'?climberTiers(species,options):null
  const lazy=bake&&!options.depthAt
  const mat=wallMaterial(u,info)
  const meshes=new Map(),ranges=new WeakMap(),bounds=new T.Box3()
  let outline=null,active=null
  function load(level){
    if(meshes.has(level))return meshes.get(level)
    const lod=levels[level]
    const raw=bake?bake(lod==='stand'?-1:lod):getPlantTemplate(species,{...options,lod})
    const g=new T.BufferGeometry()
    for(const [key,a] of Object.entries(raw.attributes))g.setAttribute(key,a)
    g.setIndex(raw.index)
    g.setDrawRange(raw.start??0,raw.count??raw.index.count)
    g.computeBoundingBox()
    if(!lazy||!meshes.size)bounds.union(g.boundingBox)
    const mesh=new T.Mesh(g,mat)
    identifyPlant(mesh,species)
    mesh.name=info.label+' · '+(raw.lod??info.lods[lod]??lod)
    mesh.castShadow=castShadow
    mesh.receiveShadow=receiveShadow
    mesh.visible=false
    mesh.frustumCulled=false
    if(info.profile.attachment)ranges.set(mesh,growthRanges(g.index,g.attributes.organ))
    meshes.set(level,mesh)
    group.add(mesh)
    if(!outline&&raw.pathLength!=null){
      outline={length:raw.pathLength,shoots:raw.shootCount,leaves:raw.leafCount,bunches:raw.bunchCount??0}
      if(raw.bloomCount!=null)outline.blooms=raw.bloomCount
      if(raw.attachmentCount!=null)outline.attachments=raw.attachmentCount
    }
    return mesh
  }
  if(lazy)load(levels.length-1)
  else for(let i=0;i<levels.length;i++)load(i)
  let disposed=false
  const local=new T.Vector3(),clip=new T.Matrix4(),frustum=new T.Frustum(),box=new T.Box3()
  function update(camera,seconds,wind=.55,contact=null,debug=false){
    if(disposed)return
    const eye=state.update(camera,seconds,wind,contact,debug)
    const scale=u.height.value/info.height
    const d=bounds.distanceToPoint(local.copy(eye).divideScalar(scale))*scale
    const range=quality===2?d*.5:d
    const level=!auto?0:info.profile.standAt&&range>info.profile.standAt?levels.length-1:
      range>info.distances[0]?0:quality&&range<info.distances[1]?2:1
    clip.multiplyMatrices(camera.projectionMatrix,camera.matrixWorldInverse).multiply(group.matrixWorld)
    frustum.setFromProjectionMatrix(clip,camera.coordinateSystem,camera.reversedDepth)
    box.copy(bounds).expandByPoint(local.set(0,0,0)).expandByScalar(.095)
    box.min.multiplyScalar(scale);box.max.multiplyScalar(scale)
    // A plant out of the picture may still throw its shadow into it.
    const visible=!bounds.isEmpty()&&d<distance&&u.growth.value>0&&(castShadow||frustum.intersectsBox(box))
    if(active)active.visible=false
    if(visible){
      active=load(level);active.visible=true
      const ends=ranges.get(active)
      if(ends){
        const bin=Math.min(ends.length-1,Math.floor(u.growth.value*ends.length))
        active.geometry.setDrawRange(0,ends[bin])
      }
    }
  }
  return {group,outline,update,setConditions:state.setConditions,
    setGrowth(value){u.growth.value=unit(value,'growth')},
    setHeight(value){
      if(info.group==='climber'&&(options.depthAt||options.clearanceAt||options.support||options.supportAt)&&value!==height){
        throw new RangeError('Rebuild fitted climbers at the new height to preserve clearance')
      }
      u.height.value=positive(value,'height')
    },
    dispose(){
      if(disposed)return
      disposed=true
      group.removeFromParent()
      for(const m of meshes.values())m.geometry.dispose()
      meshes.clear()
      group.clear()
      mat.dispose()
    }}
}
