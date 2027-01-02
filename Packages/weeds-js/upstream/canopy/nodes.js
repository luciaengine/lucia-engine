import {Color,MeshStandardNodeMaterial,DoubleSide,CustomBlending,OneFactor,OneMinusDstAlphaFactor,ZeroFactor} from 'three/webgpu'
import {Fn,attribute,instanceIndex,int,bool,ivec2,float,vec2,vec3,vec4,textureLoad,texture,texture3D,uniform,
  If,Loop,Break,Discard,modelViewMatrix,positionView,positionWorld,positionViewDirection,normalView,modelWorldMatrixInverse,transformNormalToView,
  varying,frontFacing,fract,sin,context,uv,lightPosition,lightTargetPosition,mix,dot,cross,
  specularColor,specularColorBlended,specularF90,cameraViewMatrix,normalWorld,pmremTexture,materialEnvIntensity} from 'three/tsl'
import {sinus,shortEar} from './blades.js'
import {leafFinish} from './lamina.js'
import {slots,variantCount} from './shoots.js'
import {packetCount} from './tree.js'
import {cells} from './volume.js'
import {views,viewCount,columns} from './pictures.js'
import {grid} from './impostor.js'

// One foliage draw covers every tree of a distance band, whatever its
// species. The vertex stage looks up tree, shoot and leaf in three tables.
export const tableWidth=1536 // 512 records of three texels
const record=(table,i,k)=>textureLoad(table,ivec2(i.mod(512).mul(3).add(k),i.div(512)))
const rotate=(q,v)=>v.add(cross(q.xyz,cross(q.xyz,v).add(v.mul(q.w))).mul(2))
const hash=Fn(([p])=>{
  const q=fract(p.xyx.mul(vec3(.1031,.1030,.0973))).toVar()
  q.addAssign(dot(q,q.yzx.add(33.33)))
  return fract(q.x.add(q.y).mul(q.z))
},{p:'vec2',return:'float'})
const noise3=Fn(([p])=>{
  const i=p.floor().toVar(),f=p.fract().toVar(),w=f.mul(f).mul(f.mul(-2).add(3)).toVar()
  const at=(x,y,z)=>hash(vec2(i.x.add(x).add(i.z.add(z).mul(37)),i.y.add(y).add(i.z.add(z).mul(17))))
  return mix(mix(mix(at(0,0,0),at(1,0,0),w.x),mix(at(0,1,0),at(1,1,0),w.x),w.y),
    mix(mix(at(0,0,1),at(1,0,1),w.x),mix(at(0,1,1),at(1,1,1),w.x),w.y),w.z)
},{p:'vec3',return:'float'})
// Where the rows of a mesh start in the table of places, and how many shoots
// each tree draws. Kept with the mesh, so that all levels share one shader.
const ownRows=()=>({first:uniform(0,'int').onObjectUpdate(({object})=>object.userData.first??0),
  per:uniform(1,'int').onObjectUpdate(({object})=>object.userData.per??1)})
const towards=light=>lightPosition(light).sub(lightTargetPosition(light)).normalize()
// Turn about the trunk, and back.
const spin=(w,c,s)=>vec3(w.x.mul(c).add(w.z.mul(s)),w.y,w.z.mul(c).sub(w.x.mul(s)))
const unspin=(w,c,s)=>vec3(w.x.mul(c).sub(w.z.mul(s)),w.y,w.z.mul(c).add(w.x.mul(s)))

export function sharedNodes(tables){
  const air=uniform(tables.air),eye=uniform(tables.eye)
  const treeAt=(slot,k)=>textureLoad(tables.places,ivec2(int(k),slot))
  const boxAt=(k,tree)=>textureLoad(tables.boxes,ivec2(int(k),int(tree)))
  // Trunk and limb sway as one field over the resting tree.
  const sway=Fn(([p,phase,flex,height,root])=>{
    const t=air.w,h=p.y.div(height).max(0)
    const gust=sin(t.mul(.62).sub(root.x.mul(.045).add(root.z.mul(.06)))).mul(.5).add(.5).toVar()
    const lean=h.mul(h).mul(height).mul(.011).mul(gust.mul(1.1).add(.35).add(sin(t.mul(1.5).add(root.x)).mul(.22)))
    const limb=flex.min(1.6).mul(height).mul(.0085)
    const swing=sin(t.mul(1.9).add(phase)).mul(.6).add(sin(t.mul(3.1).add(phase.mul(1.7))).mul(.4)).mul(gust.mul(.8).add(.3))
    const across=vec3(air.z.negate(),0,air.x)
    return air.xyz.mul(lean.add(limb.mul(swing.add(.45)))).add(across.mul(limb.mul(sin(t.mul(2.3).add(phase.mul(2.1))).mul(.35))))
      .add(vec3(0,1,0).mul(limb.mul(swing).mul(air.xyz.length()).mul(.35)))
  })
  // box0: low corner and size. box1: leaf area per metre, layer, species.
  function field(box0,box1,p){
    const q=p.sub(box0.xyz).div(box0.w).clamp(.5/cells,1-.5/cells)
    // Bare crowns let the light in.
    const v=texture3D(tables.volume,vec3(q.xy,q.z.add(box1.y).div(tables.layers))).level(0),full=tables.year.w
    return vec2(v.r.mul(full),mix(float(1),v.g,full))
  }
  // Share of sunlight that reaches p, in seven growing steps to the light.
  const sunlight=Fn(([p,L,box0,box1,flat])=>{
    const step=box0.w.div(20).toVar(),depth=float(0).toVar()
    let from=.06
    for(const to of [.35,.8,1.5,2.6,4.3,6.8,10]){
      const q=p.add(L.mul(step.mul((from+to)/2))).toVar(),g=q.sub(box0.xyz).div(box0.w)
      const inside=g.greaterThan(0).all().and(g.lessThan(1).all())
      depth.addAssign(inside.select(field(box0,box1,q).r.mul(to-from),0))
      from=to
    }
    return depth.mul(step).mul(box1.x).mul(1.25).mul(mix(flat.y,flat.x,L.y.mul(L.y))).negate().exp()
  })
  const sprung=tables.sprung&&{...tables.sprung,first:slot=>int(textureLoad(tables.sprung.rows,ivec2(0,slot)).x).toVar(),
    packet:(tree,pack)=>{const j=int(tree).mul(packetCount).add(pack);return textureLoad(tables.sprung.packets,ivec2(j.mod(512),j.div(512))).x}}
  return {air,eye,treeAt,boxAt,sway,field,sunlight,sprung}
}

// Seen edge on, a rough surface mirrors far more light than leaves do, which
// hide each other at that angle. Without this the crown turns grey.
function dull(m,share,rim=1){
  const setup=m.setupSpecular
  m.setupSpecular=function(){
    setup.call(this)
    specularColor.mulAssign(share);specularColorBlended.mulAssign(share);specularF90.mulAssign(float(share).mul(rim))
  }
}

// Light on the far side of a leaf, and light the ground sends up. Both come
// from what the scene has: its hemisphere lights, its environment, or else a
// lawn under the suns of the scene.
function surroundings(material,builder,own){
  const lights=(material.lightsNode??builder.lightsNode)?.getLights?.()??[],hemispheres=lights.filter(l=>l.isHemisphereLight),suns=lights.filter(l=>l.isDirectionalLight)
  const follow=(light,colour)=>uniform(new Color()).onRenderUpdate((_,self)=>{self.value.copy(light[colour]).multiplyScalar(light.intensity)})
  const environment=material.envNode??builder.environmentNode
  let far=null,up=null
  const add=(a,b)=>a?a.add(b):b
  for(const l of hemispheres){
    const ground=follow(l,'groundColor')
    far=add(far,mix(ground,follow(l,'color'),normalWorld.y.negate().mul(.5).add(.5)));up=add(up,ground)
  }
  if(environment){
    const map=environment.isTextureNode&&!environment.isPMREMNode?pmremTexture(environment.value):environment
    const from=d=>map.context({getUV:()=>d,getTextureLevel:()=>float(1)}).rgb.mul(Math.PI).mul(materialEnvIntensity)
    far=add(far,from(normalWorld.negate()));up=add(up,from(vec3(0,-1,0)))
  }
  if(!up)for(const l of suns)up=add(up,uniform(new Color()).onRenderUpdate((_,self)=>{
    const a=l.position,b=l.target.position,d=a.distanceTo(b)||1,y=Math.max(0,a.y-b.y)/d
    self.value.copy(l.color).multiplyScalar(l.intensity*(y+.12)).multiply(lawn)
  }))
  return {far,up:own.w.greaterThan(.5).select(own.xyz,up??vec3(0))}
}
const lawn=new Color(.10,.12,.045)

// Direct light through a crown: the share of sun from the volume, reflection
// on the lit face and transmission through the blade.
function lightThrough(m,{sunAt,through,glaze,bounce,shadowAt,below,skin,occluded,ground}){
  const setup=m.setupLightingModel
  m.setupLightingModel=function(builder){
    const model=setup.call(this,builder),direct=model.direct,indirect=model.indirectDiffuse,{far,up}=surroundings(this,builder,ground)
    // The sky shines through the blades as well as onto them. That keeps a
    // crown green when it stands dark against a bright evening.
    model.indirectDiffuse=function(b){
      const {irradiance,reflectedLight}=b.context
      if(glaze)reflectedLight.indirectDiffuse.addAssign(irradiance.mul(glaze).div(Math.PI))
      if(through)reflectedLight.indirectDiffuse.addAssign((far??irradiance).mul(through).mul(.55).div(Math.PI))
      // The share of the sky says nothing about light from the ground, which
      // comes in from below. three.js multiplies by the former later on.
      reflectedLight.indirectDiffuse.addAssign(up.mul(below).mul(skin).div(occluded.max(.1)).div(Math.PI))
      indirect.call(this,b)
    }
    model.direct=function(input,b){
      const {lightDirection:L,lightColor,reflectedLight,lightNode}=input
      const sun=lightNode?.light?.isDirectionalLight?sunAt(lightNode.light):null
      const lit=sun?lightColor.mul(sun.lit).toVar():lightColor
      if(through){
        const back=normalView.dot(L).negate().saturate()
        const forward=positionViewDirection.dot(L).negate().saturate().pow(5)
        reflectedLight.directDiffuse.addAssign(lit.mul(through).mul(back.add(forward.mul(.35))).div(Math.PI))
      }
      // Light scattered between the leaves keeps the shade green.
      if(sun&&bounce)reflectedLight.indirectDiffuse.addAssign(lightColor.mul(bounce).mul(sun.share.max(1e-4).pow(.3).mul(sun.share.mul(-.8).add(1)).mul(.92).add(.08)).div(Math.PI))
      direct.call(this,{...input,lightColor:lit},b)
    }
    return model
  }
  // The volume already holds the shade of the crown itself. Look up the
  // shadow map from outside the crown, for everything else in the scene.
  m.contextNode=context({getShadow:({light,shadowColorNode})=>light.isDirectionalLight?
    shadowColorNode.context({shadowPositionWorld:shadowAt(light)}):shadowColorNode})
}

// Distance along the light until a ray leaves the ball around the crown.
function exit(box0,p,rest,scale){
  const radius=box0.w.mul(.56),o=p.sub(box0.xyz.add(box0.w.mul(.5)))
  const b=o.dot(rest),c=o.dot(o).sub(radius.mul(radius))
  return b.mul(b).sub(c).max(0).sqrt().sub(b).max(0).mul(scale)
}

// Where the leaves of a shoot hand over to its picture, seen from the eye. One
// leaf after the other changes sides, by its own random number. A small tree
// has small leaves, so its pictures take over sooner.
const handover=(distance,near,scale)=>distance.div(near.mul(scale.min(1))).smoothstep(.72,1)

// Alpha only picks the samples. Written to the target as well, it would let
// the page behind the canvas shine through.
const cutOut=m=>Object.assign(m,{alphaToCoverage:true,blending:CustomBlending,blendSrc:OneFactor,blendDst:ZeroFactor,
  blendSrcAlpha:OneMinusDstAlphaFactor,blendDstAlpha:OneFactor})

// Whether a leaf has dropped, or has not opened yet, by its own number.
const fallen=(tables,number,seed)=>number.mul(7.31).add(seed).fract().lessThan(tables.year.z)

// Negative indices refer to the small dynamic list of lateral shoots.
// Both leaves and stems use the same record and the same season seed.
function closePacket(tables,tree,pack){
  const fit=attribute('socket','vec2'),alternate=int(fit.x)
  const socket=pack.lessThan(0).or(alternate.greaterThan(0)),j=int(tree).mul(packetCount).add(pack.max(0))
  const local=pack.negate().sub(1).max(alternate)
  const get=(k,original=record(tables.packets,j,k))=>socket.select(record(tables.laterals,local,k),original).toVar()
  const original=record(tables.packets,j,0).toVar(),a=get(0,original)
  // The card and the leaf draw must make their distance decisions
  // from the same unshifted packet. Laterals have no distant card.
  return [a,get(1),get(2),fit.y,pack.lessThan(0).select(a.xyz,original.xyz)]
}

// A spray hangs on one joint, with its foot and its heading.
function bendPacket(sprung,first,limb,anchor,rotation){
  const position=anchor.xyz.toVar()
  sprung.bend(first,limb,{position,rotation})
  anchor.assign(vec4(position,anchor.w))
}
// A blade moves as a whole first. Only then its edges follow the surface.
function pushed(bodies,middle,point){
  const p=point.add(bodies.clearance(middle,.02)).toVar()
  return p.add(bodies.clearance(p,.004))
}

// Same bend as shootPoint. The positive Z side of the spray faces the sky.
const shootPoint=(p,cut)=>vec3(p.x.mul(cut.mul(-.55).add(1)),p.y.mul(cut.oneMinus()),
  p.z.mul(cut.mul(-.32).add(1)).add(cut.mul(p.y.mul(.36).mul(p.y.sub(.66)).sub(p.x.mul(p.x).mul(.22)))))

// Support wood uses the actual endpoint weights. Sharing the wind field
// keeps the last ring on the first internode of the shoot as the tree sways.
export function twigMaterial(tables,shared){
  const {treeAt,boxAt,sway,field,air,sunlight,sprung,eye}=shared
  const m=new MeshStandardNodeMaterial({roughness:.72})
  const base=attribute('baseEnd','vec4'),tip=attribute('tipEnd','vec4'),wind=attribute('growth','vec4')
  const link=attribute('link','vec4'),corner=attribute('position','vec3')
  const rest=varying(vec3(),'t_rest'),poseAt=varying(vec4(),'t_pose')
  const box0=varying(vec4(),'t_box0'),box1=varying(vec4(),'t_box1')
  const normal=varying(vec3(),'t_normal'),sky=varying(float(),'t_sky'),colour=varying(vec3(),'t_colour')
  m.positionNode=Fn(()=>{
    const place=int(link.x),root=treeAt(place,0).toVar(),pose=treeAt(place,1).toVar()
    const b0=boxAt(0,pose.w).toVar(),b1=boxAt(1,pose.w).toVar(),h=tables.height.element(int(pose.w))
    const u=base.xyz.toVar(),v=tip.xyz.toVar(),a=vec3().toVar(),b=vec3().toVar(),size=link.z.toVar()
    const first=sprung?.first(place),joint=sprung&&attribute('joint','vec2')
    If(wind.w.lessThanEqual(0),()=>{
      if(sprung){sprung.bend(first,joint.x,{position:u});sprung.bend(first,joint.y,{position:v})}
      a.assign(u.add(sway(u,wind.x,wind.y,h,root.xyz)))
      b.assign(v.add(sway(v,wind.x,wind.z,h,root.xyz)))
    }).Else(()=>{
      const pack=int(link.y),[anchor,q,shoot,cut]=closePacket(tables,pose.w,pack)
      if(sprung)bendPacket(sprung,first,joint.x,anchor,q)
      const seed=hash(vec2(float(pack.mod(61)),float(pack.div(61))))
      const stalk=wind.w.equal(2),drop=stalk.and(fallen(tables,link.w,seed))
      size.mulAssign(drop.select(0,anchor.w))
      const turn=p=>anchor.xyz.add(rotate(q,shootPoint(p,cut).mul(anchor.w)))
      u.assign(turn(base.xyz));v.assign(turn(tip.xyz).add(rotate(q,wind.xyz.mul(link.z).mul(anchor.w))))
      // The stalk endpoint and the blade base must nod as one, at any
      // intermediate distance and for any placement scale.
      const nod=sin(air.w.mul(2.7).add(seed.mul(6.28)).add(shoot.y)).mul(air.xyz.length().min(2)).mul(.05)
      const offset=sway(anchor.xyz,shoot.y,shoot.z,h,root.xyz)
      const bend=p=>p.add(offset).add(vec3(0,1,0).mul(p.sub(anchor.xyz).length().mul(nod)))
      a.assign(bend(u));b.assign(bend(v))
    })
    if(shared.lens>0){
      const from=spin(mix(a,b,corner.y).mul(vec3(1,pose.z,1)),pose.x,pose.y).mul(root.w).add(root.xyz).sub(eye).length()
      size.mulAssign(from.smoothstep(shared.lens*.6,shared.lens))
    }
    const axis=b.sub(a).normalize().toVar()
    const x=cross(axis.y.abs().greaterThan(.9).select(vec3(0,0,1),vec3(0,1,0)),axis).normalize().toVar()
    const radial=x.mul(corner.x).add(cross(x,axis).mul(corner.z)).toVar()
    const r=mix(base.w,tip.w,corner.y).mul(size)
    const p=mix(a,b,corner.y).add(radial.add(axis.mul(corner.y.sub(.5))).mul(r))
    const slope=base.w.sub(tip.w).mul(size).div(b.sub(a).length().max(.0001))
    normal.assign(spin(radial.add(axis.mul(slope)).normalize(),pose.x,pose.y))
    const local=mix(u,v,corner.y).add(radial.mul(r)).toVar(),open=field(b0,b1,local).g.toVar()
    rest.assign(local);sky.assign(open);box0.assign(b0);box1.assign(b1);poseAt.assign(vec4(pose.xy,root.w,wind.w))
    const paint=k=>textureLoad(tables.species,ivec2(int(k),int(b1.z)))
    const fresh=paint(7).toVar(),aged=paint(8).rgb,bud=paint(9).rgb
    const red=fresh.a.mul(open.smoothstep(.33,.86)).mul(.77)
    const mature=mix(fresh.rgb,bud,red)
    const tone=mix(mature,aged,r.smoothstep(.0008,.0038).mul(.85).add(.11))
    const type=wind.w
    colour.assign(type.equal(2).select(paint(10).rgb,
      type.equal(3).select(bud,type.equal(4).select(bud.mul(vec3(1.34,1.58,1.35)),
      type.equal(5).select(mix(bud,aged,.54).mul(.73),tone)))))
    const put=p=>spin(p.mul(vec3(1,pose.z,1)),pose.x,pose.y).mul(root.w).add(root.xyz)
    const world=put(p)
    return sprung?first.greaterThanEqual(0).select(world.add(sprung.bodies.clearance(put(mix(a,b,corner.y)),.012)),world):world
  })()
  m.normalNode=transformNormalToView(normal).normalize()
  // Small pale lenticels, fixed to the resting shoot. Fade before a dot
  // is smaller than the pixel. Keep scales distinct from green petioles.
  const skin=Fn(()=>{
    const cell=rest.xy.add(rest.z.mul(vec2(.67,-.51))).mul(vec2(255,385)).toVar()
    const jitter=vec2(hash(cell.floor()),hash(cell.floor().add(83)))
    const at=cell.fract().sub(.5).sub(jitter.sub(.5).mul(.46))
    const visible=positionView.length().mul(tables.pixel).smoothstep(.00018,.00085).oneMinus()
    const spot=at.mul(vec2(5.2,8.5)).length().smoothstep(.40,1).oneMinus().mul(visible)
    const blotch=noise3(rest.mul(124)).mul(.36).add(.81)
    return mix(colour.mul(blotch),vec3(.62,.54,.35),poseAt.w.lessThan(1.5).select(spot.mul(.82),0))
  })().toVar()
  m.colorNode=vec4(skin,1)
  m.roughnessNode=poseAt.w.equal(3).or(poseAt.w.equal(4)).select(.39,.66)
  m.aoNode=sky.mul(.52).add(.48)
  const suns=new Map()
  function sunAt(light){
    if(!suns.has(light)){
      const L=modelWorldMatrixInverse.mul(vec4(towards(light),0)).xyz.normalize(),ray=unspin(L,poseAt.x,poseAt.y)
      const share=varying(sunlight(rest,ray,box0,box1,tables.projection),'t_sun'+suns.size)
      suns.set(light,{share,rest:ray,lit:share})
    }
    return suns.get(light)
  }
  lightThrough(m,{sunAt,ground:tables.ground,occluded:m.aoNode,skin,below:normal.y.oneMinus().mul(.16).add(.08),
    bounce:skin.mul(vec3(.32,.43,.22)),shadowAt:light=>positionWorld.add(towards(light).mul(exit(box0,rest,sunAt(light).rest,poseAt.z)))})
  return m
}

export function leafMaterial(tables,shared,{detail=false}={}){
  const {eye,air,treeAt,boxAt,sway,field,sprung}=shared
  const corner=attribute('position','vec3'),slot=attribute('slot','float'),link=attribute('link','vec4')
  const pack=int(link.y),place=int(link.x),v=leafVaryings()
  const across=varying(vec3(),'v_across')
  const m=cutOut(new MeshStandardNodeMaterial({side:DoubleSide,roughness:.5,metalness:0}))
  m.positionNode=Fn(()=>{
    const root=treeAt(place,0).toVar(),pose=treeAt(place,1).toVar(),look=treeAt(place,2).toVar()
    const [a,q,b,cut,foot]=closePacket(tables,pose.w,pack),origin=foot.toVar(),first=sprung?.first(place)
    if(sprung)bendPacket(sprung,first,attribute('joint','float'),a,q)
    const box0=boxAt(0,pose.w).toVar(),box1=boxAt(1,pose.w).toVar(),kind=box1.z
    const element=int(kind).mul(variantCount+1).add(int(b.x)).mul(slots).add(int(slot))
    const e=record(tables.shoots,element,0).toVar(),r=record(tables.shoots,element,1).toVar(),s=record(tables.shoots,element,2).toVar()
    const stem=e.w.greaterThan(.5),seed=hash(vec2(float(pack.mod(61)),float(pack.div(61))))
    const c=pose.x,d=pose.y
    const from=spin(origin.mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz).sub(eye).length().toVar()
    // A lateral has no picture. Its own weight fades each blade at
    // the petiole while its woody sockets remain at their fitted sites.
    const lateral=pack.lessThan(0)
    const gone=lateral.not().and(handover(from,tables.near,root.w).greaterThan(s.w.mul(.98).add(.01)))
    const size=gone.or(stem.not().and(fallen(tables,s.w,seed))).select(0,a.w.mul(lateral.select(link.z,1)))
    const petiole=rotate(r,vec3(0,stem.select(0,s.x.mul(link.w)),0))
    const socket=shootPoint(e.xyz,cut).toVar()
    const centre=a.xyz.add(rotate(q,socket.add(petiole).mul(a.w))).toVar()
    const distance=spin(centre.mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz).sub(eye).length().toVar()
    const near=distance.smoothstep(2.4,4).oneMinus().mul(stem.select(0,1)).toVar()
    const flavour=s.w.add(seed).fract().toVar()
    const growth=near.mul(flavour.sub(.5)).mul(.18).add(1).toVar()
    // A blade right in front of the camera draws back to its stalk.
    if(shared.lens>0)growth.mulAssign(distance.smoothstep(shared.lens*.6,shared.lens))
    const L=s.x.mul(size).mul(growth).toVar()
    // Multisampling catches its share of twigs thinner than a pixel. A small
    // floor only keeps them from flickering.
    const W=stem.select(s.y.mul(size).max(size.greaterThan(0).select(distance.mul(tables.pixel).mul(.14).div(root.w),0)).mul(link.z.oneMinus()),s.y.mul(size).mul(growth)).toVar()
    // Ease both meshes towards the same plane before exchanging them.
    // The stalk stays put. Flexible edges rise and turn around the midrib.
    const lime=box1.w.equal(2).and(stem.not())
    const curl=s.z.mul(stem.select(0,1)),x=corner.x,y=corner.y.sub(lime.select(sinus,0)),w=x.abs(),turn=flavour.mul(6.2832)
    const rise=detail?from.div(tables.arched.mul(root.w.min(1)).max(.001)).smoothstep(.72,1).oneMinus().toVar():float(0)
    const z=corner.z.mul(W).mul(.18).sub(y.mul(y).mul(L).mul(.32).mul(curl))
    const arch=y.mul(L).mul(curl).mul(.30)
    const flat=vec2(x.mul(-leafFinish.slope),curl.mul(y).mul(.64))
    let lift=arch.negate(),slope=flat
    if(detail){
      const phase=y.mul(16).add(turn).add(x.mul(1.3)),across=y.mul(6).add(turn),twist=y.mul(4).add(turn)
      const fold=sin(across).mul(.027).add(.092).add(sin(phase).mul(.041)),roll=sin(twist).mul(.045)
      lift=w.mul(fold).add(x.mul(roll)).mul(rise).mul(W).sub(arch.mul(mix(float(1),y,rise)))
      const dx=x.sign().mul(fold).add(roll).add(w.mul(.0533).mul(phase.cos())).mul(-2)
      const dy=w.mul(across.cos().mul(.162).add(phase.cos().mul(.656))).add(x.mul(.18).mul(twist.cos()))
      slope=mix(flat,vec2(dx,curl.mul(.60).mul(y).sub(s.y.div(s.x.max(.001)).mul(dy))),rise)
    }
    const lean=turn.cos().mul(.078).mul(y)
    const p=vec3(x.mul(.5).add(lean.mul(y).mul(near)).mul(W),y.mul(L),mix(z,lift,near))
    const adjusted=vec2(slope.x,slope.y.sub(lean.mul(2).mul(slope.x).mul(s.y).div(s.x.max(.001)).mul(rise)))
    const n=vec3(adjusted,1)
    const local=rotate(r,p).toVar()
    // A flat fallback twig follows the same two ends as the round one.
    const tip=shootPoint(e.xyz.add(local.div(a.w.max(.0001))),cut).sub(socket).mul(a.w)
    const turned=rotate(q,stem.select(tip,local)).toVar(),N=rotate(q,rotate(r,n)).normalize().toVar(),axis=rotate(q,rotate(r,vec3(0,0,1))).toVar()
    const sky=field(box0,box1,centre).g.toVar()
    // Flutter turns each blade about its stalk, strongest at the tip.
    const t=air.w,power=air.xyz.length().min(2)
    const flick=sin(t.mul(s.w.mul(4).add(6)).add(s.w.mul(40)).add(b.y)).mul(power).mul(stem.select(0,.2))
    turned.addAssign(axis.mul(flick.mul(corner.y).mul(L)))
    const nod=sin(t.mul(2.7).add(seed.mul(6.28)).add(b.y)).mul(power).mul(.05)
    const rest=centre.add(turned).add(vec3(0,1,0).mul(centre.sub(a.xyz).length().mul(nod)))
    const moved=rest.add(sway(a.xyz,b.y,b.z,tables.height.element(int(pose.w)),root.xyz))
    const out=outward(field,box0,box1,centre)
    across.assign(spin(rotate(q,rotate(r,vec3(1,0,0))),c,d))
    v.N.assign(spin(N,c,d));v.rest.assign(centre);v.at.assign(corner)
    v.meta.assign(vec4(e.w,s.w,b.w,seed));v.box0.assign(box0);v.box1.assign(box1)
    v.crown.assign(vec4(c,d,look.x,look.y));v.blade.assign(vec4(W.div(L.max(1e-6)),distance,root.w,near))
    v.out.assign(vec4(spin(out.add(vec3(0,.02,0)),c,d),sky))
    // Place within the shoot, seen as a ball of leaves.
    v.ball.assign(vec4(centre.sub(a.xyz).sub(rotate(q,vec3(0,.36,0).mul(a.w))).div(a.w.mul(.5)),0))
    const world=spin(moved.mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz).toVar()
    if(sprung){
      // What the limbs leave inside a body slides out, blade by blade.
      const middle=spin(centre.add(moved.sub(centre.add(turned))).mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz).toVar()
      world.assign(first.greaterThanEqual(0).select(pushed(sprung.bodies,middle,world),world))
    }
    return size.greaterThan(0).select(world,vec3(0,-1e5,0))
  })()
  const face=transformNormalToView(v.N).normalize().toVar(),stem=v.meta.x.greaterThan(.5)
  // Tangent frame of this blade rather than the crown. Vein relief stays
  // attached as the shoot turns. Pigment spots get their own offset.
  const relief=Fn(()=>{
    const x=v.at.x,y=v.at.y,h=v.meta.y.add(v.meta.w).fract(),layer=int(v.box1.z.add(.5))
    const turn=h.mul(6.2832),t=y.add(sin(y.mul(11).add(turn)).mul(x).mul(.017))
    const lod=v.blade.y.mul(tables.pixel).mul(3750).max(1).log2()
    const sample=at=>texture(tables.veins,at).depth(layer).level(lod)
    const ribs=sample(vec2(x.mul(.5).add(.5),t)).toVar()
    const marks=sample(vec2(x.mul(.344).add(.354).add(h.mul(.289)),y.mul(.72).add(h.mul(3.127).fract().mul(.28)))).a
    const stain=mix(marks.clamp(.27,.71),marks,h.mul(9.3).fract().smoothstep(.66,.93))
    return vec4(ribs.rgb,stain)
  })().toVar()
  const upper=Fn(()=>{
    const along=cross(face,transformNormalToView(across)).normalize()
    const slope=relief.xy.mul(2).sub(1).mul(v.blade.w).mul(.64)
    return face.add(cross(along,face).mul(slope.x)).add(along.mul(slope.y)).normalize()
  })().toVar()
  // The G channel carries the near outline. Opposite lobes advance by
  // different amounts, with the largest differences away from the midrib.
  const edge=Fn(()=>{
    const x=v.at.x,y=v.at.y,a=x.abs(),side=x.sign(),w=y.mul(y.oneMinus())
    const h=v.meta.y.add(v.meta.w).fract(),turn=h.mul(6.2832),type=v.box1.w
    const row=v.box1.z.add(.5).div(tables.outlines.image.height)
    const read=t=>texture(tables.outlines,vec2(t.clamp(0,1).mul(63/64).add(.5/64),row)).level(0)
    const old=read(y.add(w.mul(x.mul(.09).sub(a.mul(.36))))).r
    const bend=sin(turn.mul(3)).mul(.055).add(.09)
    const wave=sin(y.mul(16).add(turn.mul(5))),oak=type.lessThan(.5)
    const stagger=wave.mul(.097).add(sin(y.mul(27).add(turn)).mul(.043)).mul(side).add(sin(y.mul(11).add(turn.mul(3))).mul(.066))
    const t=y.add(w.mul(x.mul(bend).sub(a.mul(oak.select(.31,.43))).add(oak.select(stagger,side.mul(.056).mul(wave)))))
    const tooth=type.lessThan(.5).select(.006,type.lessThan(1.5).select(.012,type.lessThan(2.5).select(.031,.039)))
    const teeth=y.mul(27).add(sin(y.mul(61).add(turn)).mul(.18)).add(turn).fract().mul(2).sub(1).abs().oneMinus()
    const ripple=sin(y.mul(23).add(turn.mul(3)).add(side.mul(2))).mul(.034).add(sin(y.mul(39).add(turn)).mul(.017))
    const dy=y.sub(.23).sub(h.mul(17.3).fract().mul(.56)).div(.039)
    const eaten=h.greaterThan(.84).and(side.equal(h.greaterThan(.92).select(1,-1)))
    const bite=eaten.select(dy.mul(dy).oneMinus().max(0).sqrt().mul(.171),0)
    const blade=read(t).g.mul(ripple.add(1).sub(teeth.mul(tooth))).toVar()
    // Signed distance to the close contour. Mirror lamina.margin. Sample
    // the margin in blade space so zooming can't expose outline texels.
    const refined=vec2(blade,0).toVar()
    If(type.greaterThan(.5).and(v.blade.y.lessThan(1.48)),()=>{
      const close=v.blade.y.smoothstep(.72,1.48).oneMinus()
      const serrated=blade.mul(y.mul(16).smoothstep(0,1).sqrt()).mul(y.oneMinus().mul(32).smoothstep(0,1))
      const u=y.add(w.mul(x.mul(.044).add(sin(turn).mul(.035)))).toVar(),u5=u.mul(u).mul(u).mul(u).mul(u)
      const arc=u.mul(u.oneMinus()).mul(u5.mul(u5).oneMinus()).max(0).sqrt().mul(2)
      const scallop=sin(y.mul(49).add(turn).add(side.mul(2))).mul(.012).add(sin(y.mul(31).add(turn.mul(3))).mul(.007))
      const oval=arc.mul(u.mul(-.14).add(1.07)).mul(u.smoothstep(.83,1).mul(-.34).add(1)).mul(scallop.add(1))
      const beech=type.lessThan(1.5)
      refined.x.assign(mix(blade,beech.select(oval,serrated),close))
      const s=y.mul(86).add(side.mul(.27)).add(h.mul(11)).toVar()
      const gap=s.add(sin(s.mul(2.31)).mul(.17)).add(sin(s.mul(4.3)).mul(.09)).fract().sub(.5).abs()
      const hair=gap.mul(-7).add(1).max(0).mul(sin(s.mul(4.8)).mul(.009).add(.019)).mul(w.mul(24).smoothstep(0,1))
      refined.y.assign(beech.select(hair.mul(v.blade.y.smoothstep(.36,.68).oneMinus()),0))
    })
    // The lower edge folds back on either side of the petiole. Keep
    // the sinus and the short point through the flat mesh handover.
    const shift=x.smoothstep(0,.42).mul(shortEar).mul(y.oneMinus().pow(3))
    const root=a.div(.42).oneMinus().max(0)
    const heart=read(y.sub(shift)).r.mul(ripple.add(1).sub(teeth.mul(tooth))).sub(a).sub(bite)
      .min(y.sub(shift).sub(root.mul(root).mul(sinus)).mul(2))
    const lime=type.greaterThan(1.5).and(type.lessThan(2.5))
    return vec2(lime.select(heart,mix(old,refined.x.sub(bite),v.blade.w).sub(a)),refined.y)
  })().toVar()
  const pixel=edge.x.fwidth().max(1e-4),hair=edge.y.mul(pixel.smoothstep(.012,.036).oneMinus())
  const fringe=stem.select(0,hair.mul(86).saturate().mul(edge.x.smoothstep(-.003,.009).oneMinus()))
  const solid=stem.select(1,edge.x.add(hair).div(pixel).add(.5).clamp(0,1))
  m.maskNode=solid.greaterThan(.06);m.opacityNode=solid
  return dressLeaf(m,tables,shared,v,{upper,fringe,twig:v.meta.x.greaterThan(.5).select(1,0),h:v.meta.y,ball:v.ball.xyz,relief})
}

// Outward direction from the light itself: the way the sky opens.
function outward(field,box0,box1,centre){
  const g=box0.w.div(cells).mul(1.3),open=o=>field(box0,box1,centre.add(o)).g
  return vec3(open(vec3(g,0,0)).sub(open(vec3(g.negate(),0,0))),open(vec3(0,g,0)).sub(open(vec3(0,g.negate(),0))),open(vec3(0,0,g)).sub(open(vec3(0,0,g.negate()))))
}
function leafVaryings(){
  const v={}
  for(const [name,type] of Object.entries({N:vec3(),at:vec3(),rest:vec3(),meta:vec4(),box0:vec4(),box1:vec4(),crown:vec4(),blade:vec4(),out:vec4(),ball:vec4()}))
    v[name]=varying(type,'v_'+name)
  return v
}

/** Shoots as pictures: one quad each, in the plane its picture was taken in. */
export function shootMaterial(tables,shared,quick=null){
  const {eye,air,treeAt,boxAt,sway,field,sprung}=shared,v=leafVaryings()
  const m=cutOut(quick?.material??new MeshStandardNodeMaterial({side:DoubleSide,roughness:.5,metalness:0}))
  const corner=attribute('position','vec3'),{first:offset,per}=ownRows(),pack=int(instanceIndex).mod(per),place=int(instanceIndex).div(per).add(offset)
  const sheet=varying(vec4(),'v_sheet'),turn=varying(vec4(),'v_turn'),facing=varying(vec3(),'v_facing')
  const put=shadow=>Fn(()=>{
    const root=treeAt(place,0).toVar(),pose=treeAt(place,1).toVar(),look=treeAt(place,2).toVar()
    const first=int(pose.w).mul(packetCount).add(pack)
    const a=record(tables.packets,first,0).toVar(),q=record(tables.packets,first,1).toVar(),b=record(tables.packets,first,2).toVar()
    const box0=boxAt(0,pose.w).toVar(),box1=boxAt(1,pose.w).toVar(),c=pose.x,d=pose.y,foot=a.xyz.toVar()
    if(sprung&&!quick)bendPacket(sprung,sprung.first(place),sprung.packet(pose.w,pack),a,q)
    const seed=hash(vec2(float(pack.mod(61)),float(pack.div(61))))
    // Continuous thinning. The shoots a tree keeps grow by the factor that was
    // measured to hold its coverage, the others shrink away.
    const keep=look.w.mul(packetCount).sub(float(pack)).div(look.w.mul(packetCount*.04).max(1)).add(1).clamp(0,1)
    const size=a.w.mul(look.w.greaterThan(.999).select(1,keep)).mul(look.z).toVar()
    const inverse=vec4(q.xyz.negate(),q.w),middle=a.xyz.add(rotate(q,vec3(0,.36,0).mul(size))).toVar()
    const world=spin(middle.mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz).toVar(),gap=eye.sub(world),distance=gap.length().toVar()
    // Light looks along its own axis, the eye from where it stands.
    const seen=shadow?modelWorldMatrixInverse.mul(vec4(cameraViewMatrix.element(0).z,cameraViewMatrix.element(1).z,cameraViewMatrix.element(2).z,0)).xyz.normalize():gap.div(distance)
    const local=rotate(inverse,unspin(seen,c,d)).toVar()
    const best=float(-2).toVar(),which=float(0).toVar(),V=vec3(0,0,1).toVar()
    views.forEach((w,i)=>{
      const fit=dot(local,vec3(...w)),wins=fit.greaterThan(best).toVar()
      which.assign(wins.select(i,which));V.assign(wins.select(vec3(...w),V));best.assign(best.max(fit))
    })
    const X=cross(V.z.abs().lessThan(.95).select(vec3(0,0,1),vec3(0,1,0)),V).normalize().toVar(),Y=cross(V,X).toVar()
    const number=int(b.x).mul(viewCount).add(int(which)).toVar(),frame=textureLoad(tables.frames,ivec2(number,int(box1.z))).toVar()
    const skew=textureLoad(tables.frames,ivec2(number.add(variantCount*viewCount),int(box1.z))).toVar()
    const st0=frame.xy.add(corner.xy.mul(frame.zw)),xy=skew.xy.mul(st0.x).add(skew.zw.mul(st0.y)).toVar()
    const flat=X.mul(xy.x).add(Y.mul(xy.y))
    const spot=a.xyz.add(rotate(q,flat).mul(size)).toVar()
    const nod=sin(air.w.mul(2.7).add(seed.mul(6.28)).add(b.y)).mul(air.xyz.length().min(2)).mul(.05)
    const moved=spot.add(vec3(0,1,0).mul(spot.sub(a.xyz).length().mul(nod))).add(sway(a.xyz,b.y,b.z,tables.height.element(int(pose.w)),root.xyz))
    const st=corner.xy.mul(.5).add(.5).add(vec2(float(number.mod(columns)),float(number.div(columns)))).div(vec2(float(columns),tables.rows))
    sheet.assign(vec4(st,box1.z,shadow||quick?float(1):handover(spin(foot.mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz).sub(eye).length(),tables.near,root.w)))
    v.meta.assign(vec4(0,0,b.w,seed))
    if(!shadow&&quick){
      // In a packed first view the last component carries signed skylight.
      // Keep the phase and the movement identical to the full stand.
      const out=spin(middle.sub(box0.xyz.add(box0.w.mul(.5))),c,d)
      v.out.assign(vec4(out.normalize(),b.w.abs().sub(1).div(255)))
      v.crown.assign(vec4(c,d,look.x,look.y))
    }else if(!shadow){
      turn.assign(q);facing.assign(rotate(q,V))
      v.rest.assign(spot);v.at.assign(vec3(0));v.box0.assign(box0);v.box1.assign(vec4(box1.xyz,look.w.oneMinus()))
      v.crown.assign(vec4(c,d,look.x,look.y));v.blade.assign(vec4(size,distance,root.w,0))
      v.out.assign(vec4(spin(outward(field,box0,box1,middle).add(vec3(0,.02,0)),c,d),field(box0,box1,spot).g))
      v.ball.assign(vec4(spot.sub(middle).div(size.max(1e-4).mul(.5)),0))
    }
    const place3=spin(moved.mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz)
    return size.greaterThan(.001).and(sheet.w.greaterThan(0)).select(place3,vec3(0,-1e5,0))
  })()
  m.positionNode=put(false);m.castShadowPositionNode=put(true)
  // Take derivatives before any lanes leave the fragment shader.
  const du=sheet.xy.dFdx().toVar(),dv=sheet.xy.dFdy().toVar()
  const read=map=>texture(map,sheet.xy).depth(int(sheet.z.add(.5))).grad(du,dv)
  const mask=read(tables.masks).toVar()
  if(quick)return quick.finish(m,tables,v,mask)
  const chart=read(tables.normals).toVar(),cover=mask.a.max(.004),h=chart.a.div(cover)
  const lost=fallen(tables,h,v.meta.w).toVar(),wooden=mask.r.div(cover).clamp(0,1)
  // A leaf shows here once its mesh has gone.
  const mine=sheet.w.greaterThanEqual(1).or(sheet.w.greaterThan(h.mul(.98).add(.01)))
  // Sharp where a texel covers several pixels, the mean where it is smaller.
  // Equal alpha picks equal samples, so stacked quads would leave the same
  // gaps open. The lower threshold makes up for that.
  const width=mask.a.fwidth().clamp(.02,.75)
  const solid=mask.a.sub(mix(.5,.18,width.smoothstep(.06,.36))).div(width).add(.5).clamp(0,1).toVar()
  const twigs=mask.b.mul(5).min(1)
  m.maskNode=Fn(()=>{
    // Empty in both masks. The leaf number, normal, species and lighting
    // are immaterial here. Preserve exposed twigs during leaf fall.
    const possible=solid.max(tables.year.z.greaterThan(0).select(twigs,0))
    If(possible.lessThanEqual(.06),()=>{Discard()})
    return mine.and(lost.select(twigs,solid).greaterThan(.06))
  })()
  m.maskShadowNode=Fn(()=>{
    // In summer every leaf is present. The depth pass needs just the mask.
    const a=mask.a.toVar()
    If(tables.year.z.greaterThan(0),()=>{a.assign(lost.select(mask.b,a))})
    return a.greaterThan(.4)
  })()
  m.opacityNode=lost.select(twigs,solid)
  const n=chart.rgb.mul(2).sub(256/255).div(cover),depth=mask.g.div(cover).mul(2).sub(1).mul(tables.reach)
  const N=spin(rotate(turn,n),v.crown.x,v.crown.y),ball=v.ball.xyz.add(facing.mul(depth.mul(2)))
  const upper=transformNormalToView(N).normalize().toVar()
  return dressLeaf(m,tables,shared,v,{upper,twig:lost.select(1,wooden),h,ball})
}

/** Whole trees as pictures: one quad each, lit by the same volume. */
export function farMaterial(tables,shared,{bark}){
  const {eye,treeAt,boxAt,field}=shared,v=leafVaryings()
  const m=cutOut(new MeshStandardNodeMaterial({side:DoubleSide,roughness:.6,metalness:0}))
  const corner=attribute('position','vec3'),place=int(instanceIndex).add(ownRows().first),last=grid-1
  const spots=[0,1,2].map(i=>varying(vec4(),'v_spot'+i)),weights=varying(vec3(),'v_weights'),tree=varying(vec4(),'v_tree'),towardsEye=varying(vec3(),'v_towards')
  const view=g=>{
    const q=g.div(last).mul(2).sub(1),x=q.x.add(q.y).mul(.5),z=q.x.sub(q.y).mul(.5)
    return vec3(x,x.abs().add(z.abs()).oneMinus(),z).normalize()
  }
  const axes=d=>{
    const l=vec2(d.x,d.z).length(),r=l.lessThan(1e-3).select(vec3(1,0,0),vec3(d.z,0,d.x.negate()).div(l.max(1e-3))).toVar()
    return [r,cross(d,r).toVar()]
  }
  const put=shadow=>Fn(()=>{
    const root=treeAt(place,0).toVar(),pose=treeAt(place,1).toVar(),look=treeAt(place,2).toVar()
    const box0=boxAt(0,pose.w).toVar(),box1=boxAt(1,pose.w).toVar(),ball=textureLoad(tables.balls,ivec2(int(pose.w),0)).toVar(),c=pose.x,d=pose.y
    const middle=spin(ball.xyz.mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz).toVar(),gap=eye.sub(middle),distance=gap.length().toVar()
    const seen=shadow?modelWorldMatrixInverse.mul(vec4(cameraViewMatrix.element(0).z,cameraViewMatrix.element(1).z,cameraViewMatrix.element(2).z,0)).xyz.normalize():gap.div(distance)
    const raw=unspin(seen,c,d),D=vec3(raw.x,raw.y.max(0),raw.z).normalize().toVar()
    // The three stored directions around this one.
    const k=D.x.abs().add(D.y).add(D.z.abs()).reciprocal(),g=vec2(D.x.add(D.z),D.x.sub(D.z)).mul(k).mul(.5).add(.5).mul(last).toVar()
    const cell=g.floor().clamp(0,last-1).toVar(),f=g.sub(cell).toVar(),right=f.x.greaterThan(f.y)
    const corners=[cell,cell.add(right.select(vec2(1,0),vec2(0,1))),cell.add(1)]
    const [R,U]=axes(D),P=R.mul(corner.x).add(U.mul(corner.y)).mul(ball.w).toVar()
    corners.forEach((at,i)=>{
      const V=view(at).toVar(),[r,u]=axes(V),q=P.sub(D.mul(P.dot(V).div(D.dot(V).max(.2))))
      spots[i].assign(vec4(q.dot(r).div(ball.w),q.dot(u).div(ball.w),at))
    })
    const w=right.select(vec3(f.x.oneMinus(),f.x.sub(f.y),f.y),vec3(f.y.oneMinus(),f.y.sub(f.x),f.x)).max(0),sharp=w.mul(w).mul(w)
    weights.assign(sharp.div(sharp.x.add(sharp.y).add(sharp.z)))
    tree.assign(vec4(pose.w,ball.w,look.w,0));towardsEye.assign(D)
    v.rest.assign(ball.xyz.add(P));v.at.assign(vec3(0));v.meta.assign(vec4(0));v.box0.assign(box0);v.box1.assign(vec4(box1.xyz,1))
    v.crown.assign(vec4(c,d,look.x,look.y));v.blade.assign(vec4(1,distance,root.w,0));v.out.assign(vec4(0));v.ball.assign(vec4(0))
    return spin(ball.xyz.add(P).mul(vec3(1,pose.z,1)),c,d).mul(root.w).add(root.xyz)
  })()
  m.positionNode=put(false);m.castShadowPositionNode=put(true)
  const read=map=>spots.map((s,i)=>{
    const inside=s.xy.abs().lessThan(.985).all().select(1,0)
    const at=s.xy.clamp(-1,1).mul(.5).add(.5).add(s.zw.add(.5).floor()).div(grid)
    const w=[weights.x,weights.y,weights.z][i].mul(inside)
    // Uncovered texels hold the middle of the range, not zero.
    return texture(map,at).depth(int(tree.x.add(.5))).mul(w)
  }).reduce((a,b)=>a.add(b))
  const mask=read(tables.farMasks).toVar(),chart=read(tables.farNormals).toVar(),cover=mask.a.max(.004),all=weights.x.add(weights.y).add(weights.z)
  const width=mask.a.fwidth().clamp(.02,.75),solid=mix(mask.a.sub(.5).div(width.max(.3)).add(.5).clamp(0,1),mask.a,width.smoothstep(.12,.4)).mul(tree.z).mul(mask.r.div(cover).clamp(0,1).oneMinus().mul(tables.year.z.min(1)).oneMinus())
  m.maskNode=solid.greaterThan(.05);m.maskShadowNode=mask.a.greaterThan(.4);m.opacityNode=solid
  const n=chart.rgb.mul(2).sub(all.mul(256/255)).div(cover),depth=mask.g.div(cover).clamp(0,1).mul(2).sub(1).mul(tree.y)
  const rest=v.rest.xyz.add(towardsEye.mul(depth)).toVar(),upper=transformNormalToView(spin(n,v.crown.x,v.crown.y)).normalize().toVar()
  const lit={...v,rest,meta:vec4(0,0,mask.b.div(cover),0),
    out:vec4(spin(outward(field,v.box0,v.box1,rest).add(vec3(0,.02,0)),v.crown.x,v.crown.y),field(v.box0,v.box1,rest).g).toVar()}
  return dressLeaf(m,tables,shared,lit,{upper,twig:mask.r.div(cover).clamp(0,1),h:chart.a.div(cover).clamp(0,1),// Leaves in sight lie on the near side of their shoot.
    ball:towardsEye.mul(.85),far:{bark,shift:spin(towardsEye.mul(depth),v.crown.x,v.crown.y).mul(v.blade.z)}})
}

function dressLeaf(m,tables,shared,v,{upper,twig,h:number,ball,relief,far,fringe}){
  const {sunlight}=shared,box0=v.box0,box1=v.box1,sky=v.out.w,kind=box1.z
  const pigment=(k,kind)=>textureLoad(tables.species,ivec2(int(k),int(kind.add(.5))))
  // A vein can perturb a grazing normal past the eye. Use the actual
  // side of a close triangle to decide which cuticle is visible.
  const facingEye=upper.dot(positionViewDirection)
  const detail=relief?v.blade.w:float(0)
  const top=relief?detail.greaterThan(0).select(frontFacing,facingEye.greaterThan(0)):facingEye.greaterThan(0)
  const crownNormal=transformNormalToView(v.out.xyz).normalize()
  // How much of its own shoot lies between a leaf and the light. The volume
  // knows the mean, this adds the difference between its near and far side.
  const behind=L=>{
    const b=ball.dot(L),c=ball.dot(ball).sub(1)
    return b.mul(b).sub(c).max(0).sqrt().sub(b).max(0).sub(1).mul(-1.15).exp()
  }
  // Size of a pixel at the leaf, which also holds for long lenses.
  const grain=v.blade.y.mul(tables.pixel),coarse=grain.smoothstep(.004,.05)
  // Don't turn all the blades in one picture towards the same half-vector.
  m.normalNode=mix(top.select(upper,upper.negate()),crownNormal,leafFinish.crown).normalize()
  // Fall back to the mean optical thickness and stain, not a colourless
  // cuticle. The two spare alpha channels travel with the species palette.
  const meanRib=pigment(1,kind).a,meanStain=pigment(2,kind).a
  const rib=relief?mix(meanRib,relief.z,detail):meanRib
  const stain=relief?mix(meanStain,relief.a,detail):meanStain
  // Colour: species, then tree, shoot and leaf. Sun leaves are lighter and
  // yellower, shade leaves deeper and cooler.
  const tint=Fn(()=>{
    const h=number.add(v.meta.w).fract().toVar(),lightness=sky.smoothstep(.06,.6)
    const c=mix(vec3(.88,.94,.88),vec3(1.10,1.03,.84),lightness).toVar()
    c.mulAssign(mix(vec3(1),pigment(3,kind).rgb,v.meta.z.smoothstep(.55,1).mul(lightness).mul(.32)))
    c.mulAssign(vec3(h.mul(.42).add(.80),h.mul(.30).add(.86),h.mul(.4).add(.80)))
    c.mulAssign(h.mul(91.7).fract().greaterThan(.988).select(vec3(1.8,1.2,.7),vec3(1)))
    c.mulAssign(mix(vec3(1),vec3(1.16,1.05,.86),v.crown.z)).mulAssign(v.crown.w)
    // Tiny foot shoots see the open sky in the coarse light volume even
    // though the stem shades them. Suppress the yellow sun-leaf tint.
    c.mulAssign(v.meta.z.lessThan(0).select(vec3(.48,.73,.76),vec3(1)))
    const fresh=tables.year.y.smoothstep(.10,.59).oneMinus()
    const base=mix(vec3(1),vec3(...leafFinish.fresh),fresh)
    const g=stain.clamp(.22,.78).sub(.5)
    let colour=base.mul(g.mul(.82).add(1)).mul(vec3(g.mul(.79).add(1),1,g.mul(.55).add(1)))
    if(relief){
      const fleck=stain.smoothstep(.73,.97),rust=stain.smoothstep(.10,.25).oneMinus()
      colour=mix(mix(colour,vec3(2.42,1.63,.43),fleck),vec3(.89,.38,.28),rust)
    }
    // Small loss of projected light in folds no longer resolved by the
    // averaged blade, stronger on the transmitting side.
    const folds=mix(top.select(leafFinish.filtered,leafFinish.backFiltered),1,detail)
    const overlap=coarse.mul(leafFinish.overlap).oneMinus()
    return c.mul(mix(colour,vec3(1.76,1.62,.76),rib.mul(.85))).mul(folds).mul(overlap)
  })().toVar()
  // Autumn takes a crown limb by limb and leaf by leaf, the lit ones first:
  // green, then the yellow and at last the brown of the species. Young leaves
  // are thin and light.
  const {year,autumn}=tables
  const turn=year.y.mul(1.62)
  const stage=autumn?turn.add(v.crown.z.mul(autumn.x).add(autumn.y)):turn
  const late=stage.sub(v.meta.z.max(0).mul(.5)).sub(number.mul(31.7).add(v.meta.w).fract().mul(.5))
    .sub(v.crown.z.oneMinus().mul(.45).sub(.12)).sub(sky.smoothstep(.06,.6).oneMinus().mul(.25)).toVar()
  const aged=(green,share)=>mix(mix(green.mul(mix(vec3(1),vec3(1.42,1.30,.80),year.x)),pigment(5,kind).rgb.mul(share),late.smoothstep(0,.45)),pigment(6,kind).rgb.mul(share),late.smoothstep(.5,1.15))
  const upside=aged(pigment(0,kind).rgb,1).toVar(),inner=aged(pigment(2,kind).rgb,vec3(1.05,.95,.7)).toVar()
  const face=mix(upside,aged(pigment(1,kind).rgb,vec3(.95,1,1.5)),top.select(0,leafFinish.backMix))
  const skin=mix(face.mul(tint),far?far.bark:pigment(4,kind).rgb,twig)
  m.colorNode=vec4(fringe?mix(skin,vec3(.38,.43,.22),fringe):skin,1)
  // Preserve the sun spark on individual waxy leaves. Averaged normals
  // and leaf numbers must not resurrect full dielectric F0 and F90.
  const gloss=pigment(0,kind).w,blur=v.blade.y.smoothstep(.48,1.42)
  const wax=mix(gloss,stain.mul(.118).add(.31).add(blur.mul(leafFinish.softRough)),detail)
  const peak=mix(leafFinish.faceSpec,leafFinish.softSpec,blur)
  const strength=mix(leafFinish.baseSpec,peak,number.smoothstep(leafFinish.glintStart,1))
  const incidence=m.normalNode.dot(positionViewDirection).saturate()
  m.roughnessNode=mix(top.select(wax,leafFinish.backRough).add(coarse.mul(leafFinish.blur)),.9,twig)
  dull(m,mix(top.select(strength,leafFinish.backSpec),.1,twig).mul(incidence),leafFinish.f90)
  const open=sky.pow(1.05).mul(behind(vec3(0,1,0)).min(1.3)).mul(.86).add(.14).min(1)
  m.aoNode=open.add(open.oneMinus().mul(.22).mul(twig.oneMinus()))
  const through=inner.mul(tint).mul(twig.oneMinus()).mul(rib.mul(-.78).add(1))
  // Mirror sky irradiance through the same AO on meshes and cards.
  const facing=facingEye.saturate(),ray=upper.mul(facing.mul(2)).sub(positionViewDirection)
  const skyward=ray.dot(cameraViewMatrix.mul(vec4(0,1,0,0)).xyz).saturate().pow(3)
  const glaze=top.select(facing.oneMinus().pow(4).mul(leafFinish.rim).add(leafFinish.sky).mul(skyward).mul(twig.oneMinus()),0)
  const suns=new Map()
  function sunAt(light){
    if(!suns.has(light)){
      // Back into the resting tree, where the volume lives.
      const L=modelWorldMatrixInverse.mul(vec4(towards(light),0)).xyz.normalize(),rest=unspin(L,v.crown.x,v.crown.y)
      const own=sunlight(v.rest,rest,box0,box1,tables.projection),share=(far?own:varying(own,'v_sun'+suns.size)).mul(behind(rest)).min(1).toVar()
      // Sun flecks: a leaf is in the light or in the shade of another one.
      // The share of lit leaves equals the share of light.
      const dice=number.mul(57.3).add(v.meta.w.mul(13.1)).fract()
      const fleck=share.sub(dice).mul(3.2).add(.5).clamp(0,1)
      suns.set(light,{share,rest,lit:mix(share,fleck,far?twig.oneMinus().mul(.55):.82)})
    }
    return suns.get(light)
  }
  lightThrough(m,{sunAt,through,glaze,ground:tables.ground,occluded:m.aoNode,skin:upside.add(inner).mul(tint),below:v.rest.y.sub(box0.y).div(box0.w).max(0).mul(-5).exp().mul(.26).add(sky.mul(.06)),bounce:upside.add(inner).mul(tint).mul(twig.oneMinus().mul(.7).add(.3)).mul(tables.glow),
    shadowAt:light=>(far?positionWorld.add(far.shift):positionWorld).add(towards(light).mul(exit(box0,v.rest,sunAt(light).rest,v.blade.z)))})
  return m
}

export function barkMaterial(tables,shared,{charts,colour:paint,grain=1,leaf}){
  const {treeAt,boxAt,sway,field,sunlight,sprung}=shared
  const m=new MeshStandardNodeMaterial({roughness:.9,metalness:0})
  const bough=attribute('bough','vec4'),place=int(instanceIndex).add(ownRows().first)
  const p0=varying(vec3(),'w_p'),crown=varying(vec4(),'w_crown'),box0=varying(vec4(),'w_b0'),box1=varying(vec4(),'w_b1')
  const graftIn=attribute('graft','vec3'),graft=varying(graftIn,'w_graft'),wood=varying(vec4(),'w_wood'),N=varying(vec3(),'w_N'),sky=varying(float(),'w_sky'),shift=varying(vec2(),'w_shift')
  const put=shadow=>Fn(()=>{
    const root=treeAt(place,0).toVar(),pose=treeAt(place,1).toVar(),p=attribute('position','vec3').toVar(),n=attribute('normal','vec3').toVar(),rest=p.toVar()
    if(sprung)sprung.bend(sprung.first(place),attribute('limb','float'),{position:p,normal:n})
    if(!shadow){
      const look=treeAt(place,2).toVar()
      const outside=p.add(n.mul(.12)).toVar(),b0=boxAt(0,pose.w).toVar(),b1=boxAt(1,pose.w).toVar()
      p0.assign(outside);crown.assign(vec4(pose.xy,look.xy));box0.assign(b0);box1.assign(b1)
      sky.assign(field(b0,b1,outside).g)
      // No two trees show the same stretch of bark.
      shift.assign(hash(root.xz.mul(.37)).mul(vec2(7,11)).fract().mul(graftIn.z.lessThan(-.5).select(0,1)))
      wood.assign(vec4(bough.z,bough.w,root.w,rest.y));N.assign(spin(n,pose.x,pose.y))
      // Blades that are not wanted stay under the ground.
      p.y.subAssign(graftIn.z.lessThan(-.5).select(graftIn.z.lessThan(-2.5).select(graftIn.x.lessThan(tables.litter).select(1,0),graftIn.z.lessThan(-1.5).select(tables.soil,tables.grass)).oneMinus().mul(.6),0))
    }
    const moved=p.add(sway(p,bough.x,bough.y,tables.height.element(int(pose.w)),root.xyz))
    return spin(moved.mul(vec3(1,pose.z,1)),pose.x,pose.y).mul(root.w).add(root.xyz)
  })()
  m.positionNode=put(false)
  if(tables.separate)m.castShadowPositionNode=put(true)
  // Thin wood carries finer, shallower bark.
  const own=uv().add(shift),other=graft.xy.add(shift),age=wood.x.smoothstep(.015,.22)
  // Two limbs keep their own bark up to the line where they meet.
  const joint=wood.y.smoothstep(.8,1).mul(graft.z.greaterThan(.3).select(.2,1))
  const outer=transformNormalToView(N).normalize().toVar(),away=positionView.length()
  // How the chart runs over the surface: view space gradients of its axes.
  const px=positionView.dFdx().toVar(),py=positionView.dFdy().toVar(),ax=cross(py,outer).toVar(),ay=cross(outer,px).toVar(),area=px.dot(ax).toVar()
  const flow=c=>{
    const du=c.dFdx().toVar(),dv=c.dFdy().toVar(),k=area.sign().div(area.abs().max(1e-14))
    return {du,dv,U:ax.mul(du.x).add(ay.mul(dv.x)).mul(k).toVar(),V:ax.mul(du.y).add(ay.mul(dv.y)).mul(k).toVar()}
  }
  // Where a root or limb leaves the stem, the ridges of both charts interlock:
  // the higher one shows, with an advantage that passes from one to the other.
  const mine=flow(own),theirs=flow(other),relief=(c,r)=>texture(charts.colour,c).grad(r.du,r.dv).a
  const stem=graft.z.greaterThan(.001).and(relief(other,theirs).add(graft.z.smoothstep(0,1).mul(2.4).sub(1.2)).greaterThan(relief(own,mine))).select(1,0).toVar()
  // mix, not select: slopes taken inside a branch are undefined at its edge.
  const flat=mix(own,other,stem).toVar(),run=Object.fromEntries(['du','dv','U','V'].map(k=>[k,mix(mine[k],theirs[k],stem).toVar()]))
  const blade=graft.z.lessThan(-.5),earth=graft.z.lessThan(-1.5).and(graft.z.greaterThan(-2.5)),leafy=graft.z.lessThan(-2.5),close=away.smoothstep(5,9).oneMinus().mul(age).mul(blade.select(0,1)).toVar()
  // Depth of the furrows in metres, from the size of the chart on the wood.
  const deep=run.U.length().max(1e-4).reciprocal().mul(charts.relief.mul(.8))
  // Chart steps per metre of depth along a direction in view space.
  const slide=(w,least)=>vec2(w.dot(run.U),w.dot(run.V)).div(w.dot(outer).abs().max(least))
  const high=p=>texture(charts.colour,p).grad(run.du,run.dv).a
  // Walk the view ray down to the bark, so that furrows have depth. The mesh
  // stands for the highest ridges. The stem curves away under the ray, which
  // may leave again through a furrow without meeting wood: there the outline
  // is open, and the ridges stand out against what lies behind. The depth of
  // the ray after s metres is s c - k s s / 2, with the curvature k of a
  // cylinder (Policarpo and Oliveira, Relief Mapping of Non-Height-Field
  // Surface Details, 2006, and Relief Mapping with Correct Silhouettes, 2005).
  const facing=positionViewDirection.dot(outer).toVar(),turn=vec2(facing.dFdx(),facing.dFdy()).negate().toVar()
  const sunk=Fn(()=>{
    const p=flat.toVar(),level=float(1).toVar()
    If(close.greaterThan(.01),()=>{
      const depth=deep.mul(close).mul(wood.y.abs().smoothstep(.1,.6).mul(-.2).add(1)).max(1e-4).toVar()
      const w=positionViewDirection.negate(),c=w.dot(outer).negate().max(.02).toVar(),up=w.dot(run.V.normalize())
      const round=c.mul(c).add(up.mul(up)).oneMinus().max(0).div(wood.x.max(.05).mul(wood.z)).max(1e-3).toVar()
      // Swellings are flatter than the stem. How fast the surface turns away
      // along the ray can be read from the picture.
      const seen=turn.x.mul(w.dot(ax)).add(turn.y.mul(w.dot(ay))).mul(area.sign()).div(area.abs().max(1e-14)).toVar(),k=seen.clamp(round.mul(.12),round).toVar()
      const rest=c.mul(c).sub(k.mul(depth).mul(2)).toVar()
      const far=rest.greaterThan(0).select(depth.mul(2).div(c.add(rest.max(0).sqrt())),c.mul(2).div(k)).min(.5).toVar()
      const way=vec2(w.dot(run.U),w.dot(run.V)).mul(far).div(20).toVar(),before=vec2(1,1).toVar(),open=float(1).toVar()
      // Keep the 20 ray steps in one shader loop. Stop sampling at the
      // first crossing, using the same interpolation as the outline.
      Loop({start:1,end:20,condition:'<='},({i})=>{
        const step=float(i),s=far.mul(step.div(20)),q=flat.add(way.mul(step)),h=high(q).toVar()
        const now=s.mul(c).sub(k.mul(s).mul(s).mul(.5)).div(depth).oneMinus().toVar()
        If(h.greaterThanEqual(now),()=>{
          const over=h.sub(now),under=before.y.sub(before.x).max(0)
          const t=over.div(over.add(under).max(1e-4))
          p.assign(q.sub(way.mul(t)));level.assign(mix(now,before.y,t));open.assign(0)
          Break()
        })
        before.assign(vec2(h,now))
      })
      If(open.greaterThan(.5),()=>{p.assign(flat.add(way.mul(20)));
        // Only the true outline opens. In the dent before a swelling the stem
        // turns back towards the eye, and a hole would show the sky.
        level.assign(c.mul(c).greaterThan(k.mul(depth).mul(.4)).or(seen.lessThan(round.mul(.5))).or(wood.y.greaterThan(.01)).select(0,-1))})
    })
    return vec3(p,level)
  })().toVar()
  const at=sunk.xy,read=(map,c,r)=>texture(map,c).grad(r.du,r.dv)
  const tone=read(charts.colour,at,run).toVar(),surface=read(charts.surface,at,run).toVar(),hollow=surface.z
  // Cork from close by. It keeps to the unshifted surface: on the walls of a
  // furrow the shifted place hardly moves and would smear. The faces of the
  // plates are weathered smooth, the furrows stay rough.
  const fine=vec2(5,10),near=away.smoothstep(1.6,5).oneMinus().mul(age.mul(.75).add(.25)).mul(grain),worn=tone.a.smoothstep(.45,.72)
  const spot=mix(flat,at,.25).mul(fine),spread={du:run.du.mul(fine),dv:run.dv.mul(fine)}
  const cork=read(charts.cork.surface,spot,spread),crumb=read(charts.cork.colour,spot,spread)
  m.normalNode=Fn(()=>{
    const slope=surface.xy.mul(2).sub(1).mul(age.mul(.7).add(.3)).add(cork.xy.mul(2).sub(1).mul(near).mul(worn.mul(-.35).add(1.6)))
    return blade.select(outer,outer.add(run.U.normalize().mul(slope.x)).add(run.V.normalize().mul(slope.y)).normalize())
  })()
  // Fallen leaves, one to a cell of the patch: colour and cover.
  const dead=Fn(()=>{
    const q=own.div(.125).toVar(),cell=q.floor(),h=hash(cell.add(.5)).toVar(),k=hash(cell.yx.add(17.3)).toVar(),turn=h.mul(6.2832)
    const f=q.sub(cell).sub(.5).sub(vec2(h,k).sub(.5).mul(.3)).toVar(),x=f.x.mul(turn.cos()).add(f.y.mul(turn.sin())),y=f.y.mul(turn.cos()).sub(f.x.mul(turn.sin())).add(.36)
    const t=y.div(.72),edge=texture(tables.outlines,vec2(t.clamp(0,1).mul(63/64).add(.5/64),box1.z.add(.5).div(tables.outlines.image.height))).level(0).r.mul(leaf.wide*.36).max(x.abs().lessThan(.008).select(.01,0)).sub(x.abs())
    const brown=tables.year.y.mul(.9).sub(.45).add(k.sub(.5).mul(.9)).clamp(0,1)
    const c=mix(vec3(...leaf.gold),vec3(...leaf.rust),brown).mul(h.mul(.5).add(.45)).mul(x.abs().smoothstep(0,.02).mul(.25).add(.75))
    return vec4(c,edge.greaterThan(0).and(t.greaterThan(0)).and(t.lessThan(1)).and(hash(cell.add(71)).lessThan(.62)).select(1,0))
  })().toVar()
  const base=Fn(()=>{
    const c=mix(paint.mul(.62).mul(tone.r.mul(.4).add(.8)),paint.mul(tone.rgb.mul(tone.rgb).mul(2)),age).toVar()
    c.mulAssign(mix(vec3(1),crumb.rgb.mul(crumb.rgb).mul(4),near.mul(worn.mul(-.35).add(.85))))
    // Moss sits on the weather side of the foot and on low, level limbs.
    const cover=noise3(p0.mul(vec3(3.1,2.2,3.1))).mul(.6).add(noise3(p0.mul(17)).mul(.4))
    // Moss keeps to the weather side, thickest in the lowest half metre.
    const weather=N.x.negate().mul(.8).add(N.z.mul(.35)),foot=wood.w.div(.55).oneMinus().clamp(0,1),level=N.y.smoothstep(.35,.9)
    const wet=weather.smoothstep(.1,.85).mul(foot.mul(.75).add(wood.w.div(3).oneMinus().clamp(0,1).mul(.28))).add(level.mul(.55)).add(foot.mul(.12))
    const moss=wet.add(cover.sub(.55).mul(1.1)).add(tone.a.sub(.5).mul(-.25)).smoothstep(.42,.85).mul(tables.moss)
    c.assign(mix(c,vec3(.046,.056,.017).mul(cover.add(.6)),moss.mul(.8)))
    // A film of green algae on the weather side, thinner with height, and
    // crusts of pale lichen with sharp edges on what stands out.
    const film=weather.smoothstep(-.1,1).mul(noise3(p0.mul(vec3(2.1,.9,2.1)).add(3)).smoothstep(.34,.66)).mul(wood.w.div(9).oneMinus().clamp(.3,1)).add(noise3(p0.mul(23)).sub(.5).mul(.25)).clamp(0,1).mul(age)
    c.assign(mix(c,c.mul(vec3(.60,.78,.34)).add(vec3(.012,.018,.003)),film.mul(grain<1?.42:.55)))
    const crust=noise3(p0.mul(4.1).add(9)).mul(.34).add(noise3(p0.mul(14)).mul(.40)).add(noise3(p0.mul(47)).mul(.26)),kind=noise3(p0.mul(9).add(40))
    const pale=crust.smoothstep(.575,.60).mul(weather.mul(.35).add(.75).clamp(.35,1)).mul(tone.a.smoothstep(.35,.6)).mul(moss.oneMinus()).mul(age)
    c.assign(mix(c,mix(vec3(.30,.31,.26),vec3(.27,.31,.20),kind.smoothstep(.45,.6)).mul(crumb.g.mul(.9).add(.5)),pale.mul(grain<1?.16:.5)))
    // Old wounds, slow stains and paler plates keep the stem from being even.
    c.mulAssign(noise3(p0.mul(vec3(1.3,.55,1.3))).mul(.5).add(.75))
    // Dirt gathers where roots and limbs meet.
    c.mulAssign(joint.mul(-.3).add(1))
    // Damp soil darkens the noses of the roots.
    c.mulAssign(mix(vec3(.40,.35,.29),vec3(1),wood.w.add(cover.mul(.5)).smoothstep(.12,.95)))
    // Soil and crumbled leaves cling to the lowest hand's breadth, with a
    // ragged edge that runs higher in the furrows.
    const soil=wood.w.add(tone.a.sub(.5).mul(.05)).sub(cover.mul(.16)).smoothstep(-.03,.045).oneMinus()
    c.assign(mix(c,vec3(.034,.028,.019).mul(cover.mul(.9).add(.5)),soil.mul(.92)))
    // Ease the bark on finger-thick branches into the older twig colour.
    const tip=textureLoad(tables.species,ivec2(int(8),int(box1.z.add(.5)))).rgb
    const young=wood.x.smoothstep(.005,.025).oneMinus().mul(away.smoothstep(3.5,5).oneMinus())
    c.assign(mix(c,tip.mul(tone.r.mul(.52).add(.75)),young))
    // Sun-bleached fractures on short dead spurs. Other grafts are positive.
    const snapped=graft.z.lessThan(0).and(graft.z.greaterThan(-.5))
    c.assign(mix(c,vec3(.21,.194,.166).mul(tone.r.mul(.5).add(.74)),snapped.select(graft.z.mul(-2.5),0)))
    // Bare earth under the tree, with crumbs, old leaves and thin grass where
    // it runs out into the lawn.
    const crumbs=noise3(p0.mul(vec3(60,60,60))).toVar(),litter=noise3(p0.mul(vec3(41,20,47)).add(noise3(p0.mul(19)).mul(3))).toVar()
    const earthy=mix(vec3(.030,.024,.016),vec3(.075,.056,.034),cover.mul(.5).add(crumbs.mul(.5))).toVar()
    earthy.assign(mix(earthy,vec3(.098,.070,.041).mul(crumbs.mul(.7).add(.5)),litter.smoothstep(.55,.75).mul(.6)))
    earthy.assign(mix(vec3(.038,.040,.018),earthy,graft.x.add(crumbs.sub(.5).mul(.035)).add(cover.sub(.5).mul(.07)).smoothstep(.012,.085)))
    c.assign(blade.select(leafy.select(dead.rgb,earth.select(earthy.mul(.72),mix(vec3(.045,.072,.018),vec3(.105,.140,.040),graft.x.mul(.7).add(graft.y.mul(.4)).clamp(0,1)))),c))
    return c
  })().toVar()
  m.colorNode=vec4(base,1)
  // The soil frays out instead of ending in a line.
  const solid=Fn(()=>{
    const show=float(1).toVar()
    If(leafy,()=>{show.assign(dead.a)}).ElseIf(earth,()=>{
      const edge=noise3(p0.mul(38)).mul(.75).add(noise3(p0.mul(vec3(110,20,110))).mul(.5)).mul(.075).sub(.004)
      show.assign(graft.x.greaterThan(edge).select(1,0))
    })
    return show.greaterThan(.5)
  })()
  m.maskNode=solid.and(sunk.z.greaterThan(-.5))
  // The separate caster range ends before any soil, litter or blade.
  m.maskShadowNode=tables.separate?bool(true):solid
  m.roughnessNode=surface.w
  dull(m,.35)
  // The sky a tear still sees, and light that its walls hand on: the fit of
  // Jimenez, Wu, Pesce and Jarabo (Practical Realtime Strategies for Accurate
  // Indirect Occlusion, 2016) for the reflectance of bark. It never ends at 0.
  const cave=mix(float(1),hollow,age).toVar(),lit=base.dot(vec3(.2126,.7152,.0722))
  const handed=cave.max(cave.mul(lit.mul(2.0404).sub(.3324)).add(lit.mul(-4.7951).add(.6417)).mul(cave).add(lit.mul(2.7552).add(.6903)).mul(cave)).toVar()
  // Thin end twigs sit between leaves, not at the bottom of a bark furrow.
  const twig=wood.x.smoothstep(.012,.042).oneMinus().mul(blade.select(0,1))
  m.aoNode=sky.pow(.9).mul(.83).add(.17).mul(handed).max(twig.mul(away.smoothstep(3.5,5).oneMinus().mul(.19).add(.32)))
  // Ridges throw their shade into the furrows next to them.
  const furrow=L=>Fn(()=>{
    const free=float(1).toVar()
    If(close.greaterThan(.01),()=>{
      const l=modelViewMatrix.mul(vec4(L,0)).xyz.normalize(),step=slide(l,.3).mul(deep).mul(close).toVar(),from=sunk.z.max(tone.a).toVar()
      for(const t of [.06,.14,.26,.42,.62]){
        const h=high(at.add(step.mul(t))),clear=from.add(t)
        free.assign(free.min(clear.sub(h).mul(7).add(1).clamp(0,1)))
      }
    })
    return free
  })()
  const suns=new Map()
  function sunAt(light){
    if(!suns.has(light)){
      const L=modelWorldMatrixInverse.mul(vec4(towards(light),0)).xyz.normalize(),rest=unspin(L,crown.x,crown.y)
      const share=varying(sunlight(p0,rest,box0,box1,tables.projection),'w_sun'+suns.size)
      // Dappled light. The spots are projected along the ray, so that they
      // run across a limb instead of sticking to it.
      const u=cross(rest,vec3(.21,.31,.92)).normalize(),w=cross(rest,u),spot=vec3(p0.dot(u),p0.dot(w),0)
      // A ridge that leans to the sun stays dark on the far side of the limb.
      const facing=blade.select(1,N.normalize().dot(L).smoothstep(0,.14))
      const pattern=noise3(spot.mul(7.3)).mul(.6).add(noise3(spot.mul(19).add(4)).mul(.4)).sub(.5).mul(1.9).add(.5)
      suns.set(light,{share,rest,lit:share.sub(pattern).mul(3).add(.5).clamp(0,1).mul(mix(float(1),hollow,.35)).mul(furrow(L)).mul(facing)})
    }
    return suns.get(light)
  }
  lightThrough(m,{sunAt,ground:tables.ground,occluded:m.aoNode,skin:base,below:p0.y.max(0).mul(-.22).exp().mul(.5).mul(N.y.oneMinus().mul(.5)),bounce:base.mul(vec3(.26,.28,.17)),
    shadowAt:light=>positionWorld.add(towards(light).mul(exit(box0,p0,sunAt(light).rest,wood.z)))})
  return m
}
