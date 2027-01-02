import * as T from 'three/webgpu'
import {
  uniform, vec2, vec3, vec4, float, dot, sin, length, max, abs, fwidth, mix, varying,
  normalView, positionView, positionViewDirection, diffuseColor, roughness, screenCoordinate, bool
} from 'three/tsl'

import {random,finite,positive,unit} from './seed.js'
import {contactUniforms} from './contact-node.js'
import {seasonName,seasonalDrying} from './seasons.js'
import {leafTransmissionNode,leafTransmittance} from './transmission-node.js'
export {random,cellSeed,finite,positive,unit} from './seed.js'

// Integer IDs for the bounded square [-limit, limit). Fall back to
// coordinate pairs when a product could round two tiles to the same ID.
// Uploads the filled front of a reused buffer. `range` belongs to the caller and is handed in again each time,
// so that walking allocates nothing. The renderer clears the list after the upload.
export function uploadPrefix(buffer,range,count){
  range.start=0;range.count=count
  buffer.updateRanges.length=0;buffer.updateRanges.push(range)
  buffer.needsUpdate=true
}

export function tileKeyFor(limit){
  const width=limit*2
  if(!Number.isSafeInteger(limit)||!Number.isSafeInteger(width*width))return (x,z)=>x+':'+z
  return (x,z)=>(x+limit)*width+(z+limit)
}

// Optional shared weather state for a changing wind. Offsets integrate the
// smoothed vector, so turning a gust does not rotate a world-sized wave or
// restart it at the origin. Advance this object once per host frame.
export function createGrassWind(x=0,z=0){
  const wind={
    x:finite(x,'wind.x'), z:finite(z,'wind.z'), offsetX:0, offsetZ:0, gusts:1,
    advance(deltaSeconds,targetX=wind.x,targetZ=wind.z){
      if(finite(deltaSeconds,'deltaSeconds')<0)throw new RangeError('deltaSeconds must be nonnegative')
      finite(targetX,'targetX')
      finite(targetZ,'targetZ')
      if(deltaSeconds===0)return wind
      const response=4.8, alpha=-Math.expm1(-response*deltaSeconds)
      const dx=(targetX-wind.x)*alpha, dz=(targetZ-wind.z)*alpha
      // Exact integral of a first-order response for a constant target.
      wind.offsetX+=2*(targetX*deltaSeconds-dx/response)
      wind.offsetZ+=2*(targetZ*deltaSeconds-dz/response)
      wind.x+=dx
      wind.z+=dz
      if(!targetX&&!targetZ&&Math.hypot(wind.x,wind.z)<.0005){
        wind.offsetX+=2*wind.x/response
        wind.offsetZ+=2*wind.z/response
        wind.x=wind.z=0
      }
      return wind
    }
  }
  return wind
}


// World weather is shared, but every plot owns its local transform and uniforms.
export function fieldState(group,windDirection,height,conditions={}){
  const {translucency=1,lens=0}=conditions
  const direction=new T.Vector2(...windDirection)
  positive(direction.length(),'windDirection length')
  direction.normalize()
  const u={
    translucency:unit(translucency,'translucency'),lens:finite(lens,'lens'),
    time:uniform(0),wind:uniform(.65),direction:uniform(direction),eye:uniform(new T.Vector3()),
    flowX:uniform(new T.Vector4()),flowZ:uniform(new T.Vector4()),drift:uniform(new T.Vector2()),
    height:uniform(height),growth:uniform(1),gusts:uniform(1),
    contact:uniform(new T.Vector2()),press:uniform(0),radius:uniform(.53),debug:uniform(0),
    wet:uniform(0),stress:uniform(0),ripe:uniform(.5),
    winter:uniform(0),autumn:uniform(0),fruit:uniform(1)
  }
  let current='peak'
  function setConditions({wetness=u.wet.value,drought=u.stress.value,maturity=u.ripe.value,
    season=current,fruit=u.fruit.value}={}){
    // Validate the entire change before touching uniforms.
    unit(wetness,'wetness')
    unit(drought,'drought')
    unit(maturity,'maturity')
    unit(fruit,'fruit')
    current=seasonName(season)
    u.winter.value=Number(season==='winter')
    u.autumn.value=seasonalDrying(season)
    u.fruit.value=fruit
    u.wet.value=wetness
    u.stress.value=drought
    u.ripe.value=maturity
  }
  setConditions(conditions)
  const localContact=new T.Vector3(), localWind=new T.Vector3()
  const defaultDirection=direction.clone()
  const inverse=new T.Matrix4()
  if(conditions.contacts!=null)u.contacts=contactUniforms(conditions.contacts,inverse)
  function update(camera,time,wind=.65,contact=null,debug=false){
    const eye=u.eye.value
    camera.getWorldPosition(eye)
    group.updateWorldMatrix(true,false)
    inverse.copy(group.matrixWorld).invert()
    if(u.contacts)u.contacts.update(group.matrixWorld)
    eye.applyMatrix4(inverse)
    u.time.value=finite(time,'time')
    // A scalar follows the field's own bearing. A vector is horizontal
    // weather in world space. Project both the force and the sampling frame.
    const fx=u.flowX.value,fz=u.flowZ.value,drift=u.drift.value
    if(typeof wind==='number'){
      u.gusts.value=1
      direction.copy(defaultDirection)
      u.wind.value=finite(wind,'wind')
      drift.copy(direction).multiplyScalar(1.3)
      fx.set(1,0,0,-drift.x*time)
      fz.set(0,0,1,-drift.y*time)
    }else{
      const x=finite(wind.x,'wind.x'), z=finite(wind.z,'wind.z')
      u.gusts.value=T.MathUtils.clamp(finite(wind.gusts??1,'wind.gusts'),0,1)
      const strength=Math.hypot(x,z)
      localWind.set(x,0,z).transformDirection(inverse)
      direction.set(localWind.x,localWind.z)
      u.wind.value=strength*direction.length()
      direction.normalize()
      const m=group.matrixWorld.elements
      drift.set(2*x,2*z)
      const ox=wind.offsetX??drift.x*time, oz=wind.offsetZ??drift.y*time
      fx.set(m[0],m[4],m[8],m[12]-finite(ox,'wind.offsetX'))
      fz.set(m[2],m[6],m[10],m[14]-finite(oz,'wind.offsetZ'))
    }
    u.press.value=T.MathUtils.clamp(contact?.strength??0,0,1)
    if(contact){
      localContact.set(contact.x,contact.y??group.matrixWorld.elements[13],contact.z)
      localContact.applyMatrix4(inverse)
      u.contact.value.set(localContact.x,localContact.z)
      u.radius.value=Math.max(.05,contact.radius??.53)
    }
    u.debug.value=debug==='surface'?2:debug==='normals'?3:debug?1:0
    return eye
  }
  return {u,update,setConditions,get season(){return current}}
}

export function gustNode(root,u,lag,ripple=1){
  const wx=dot(root.xyz,u.flowX.xyz).add(u.flowX.w).add(u.drift.x.mul(lag))
  const wz=dot(root.xyz,u.flowZ.xyz).add(u.flowZ.w).add(u.drift.y.mul(lag))
  const eddy=sin(wz.mul(1.39).sub(wx.mul(.28)))
  const front=sin(wx.mul(1.29).add(wz.mul(.52)).add(eddy.mul(1.26)))
  const breeze=sin(wz.mul(2.43).sub(wx.mul(1.82)).add(eddy.mul(.84)))
  // Heavier seed heads retain the large traveling front but respond less
  // to the small, fast ripple. The wind field itself stays shared.
  const gust=front.mul(.315).add(breeze.mul(.145*ripple)).mul(u.gusts).add(.51)
  return gust
}

// Centroid interpolation keeps MSAA samples on narrow leaves.
export const centroid=node=>varying(node).setInterpolation('perspective','centroid')
export const pigment=value=>vec3(...new T.Color(value).toArray())
export const maps=(u,wind,patch,push,wet,stress,ripe)=>centroid(vec4(
  u.debug.greaterThan(1.5).select(vec3(wet,stress,ripe),vec3(wind.saturate(),patch,push)),u.debug
))

// The host supplies lights, shadows, fog and output transforms. Broad, filtered
// highlights keep thin backlit leaves legible while the camera is moving.
class LeafLighting extends T.LightingModel {
  constructor(material){
    super()
    this.optics=material.opticsNode
    this.cuticle=material.cuticleNode
    this.pass=material.leafTransmissionNode
    this.vein=material.veinNode
    this.blade=material.bladeNormalNode
  }
  direct({lightDirection,lightColor,reflectedLight}){
    const {x:exposure,y:cover,z:wet}=this.optics
    const nl=dot(normalView,lightDirection)
    const wrap=mix(nl.mul(.69).add(.31).saturate(),nl.saturate(),cover)
    const beam=lightColor.mul(exposure.saturate())
    const incoming=beam.mul(1/Math.PI)
    const half=positionViewDirection.add(lightDirection)
    const nh=dot(normalView,half).div(max(.001,length(half))).saturate()
    const g2=nh.mul(nh),g4=g2.mul(g2),g8=g4.mul(g4),g16=g8.mul(g8)
    const edge=float(1).sub(abs(dot(positionViewDirection,normalView)).saturate())
    const film=wet.mul(float(1).sub(cover))
    let spec=mix(g8,g16.mul(g16),film).mul(film.mul(.32).add(.009))
      .mul(edge.mul(edge).mul(1.25).add(.54)).mul(nl.saturate())
    // Waxy cuticles have a tighter highlight within the broad sky
    // reflection. Thin leaves keep their original response.
    if(this.cuticle){
      const g32=g16.mul(g16),g64=g32.mul(g32)
      const glint=g64.mul(g64).mul(this.cuticle).mul(film).mul(.458).mul(nl.saturate())
      spec=spec.add(glint)
    }
    // Divide the light left after the wet highlight between the two faces.
    const filmShare=spec.saturate(),remaining=beam.mul(filmShare.oneMinus())
    reflectedLight.directSpecular.addAssign(incoming.mul(filmShare))
    const reflection=diffuseColor.rgb.saturate().mul(wrap).mul(film.mul(-.055).add(1))
    reflectedLight.directDiffuse.addAssign(remaining.mul(reflection).mul(1/Math.PI))
    if(this.pass)reflectedLight.directDiffuse.addAssign(leafTransmissionNode({
      lightColor:remaining,lightDirection,transmittance:this.pass,vein:this.vein,normal:this.blade
    }))
  }
  indirect({context}){
    const sky=context.irradiance.add(context.iblIrradiance)
    context.reflectedLight.indirectDiffuse.addAssign(
      sky.mul(diffuseColor.rgb).mul(context.ambientOcclusion).mul(1/Math.PI)
    )
    // A wet leaf catches a soft reflection of the sky at grazing angles.
    // Keep this response light-dependent, attenuated in the inner canopy.
    const facing=abs(dot(positionViewDirection,normalView)).saturate()
    const rim=float(1).sub(facing)
    const film=this.optics.z.mul(this.optics.x).mul(float(1).sub(this.optics.y))
    const reflectivity=film.mul(rim.mul(rim).mul(.073).add(.012))
    const reflected=context.radiance?context.radiance.add(context.irradiance.mul(1/Math.PI)):sky.mul(1/Math.PI)
    context.reflectedLight.indirectSpecular.addAssign(reflected.mul(reflectivity).mul(context.ambientOcclusion))
  }
}

export class LeafMaterial extends T.MeshStandardNodeMaterial {
  static get type(){return 'FieldLeafMaterial'}
  setupVariants(){roughness.assign(float(.91).sub(this.opticsNode.z.mul(.54)))}
  setupLightingModel(){return new LeafLighting(this)}
  setupLighting(builder){
    const lit=super.setupLighting(builder)
    const mode=this.fieldNode.a
    const diagnostic=mode.greaterThan(2.5).select(normalView.mul(.5).add(.5),this.fieldNode.rgb)
    return mode.greaterThan(.5).select(diagnostic,lit)
  }
  surface(thin,exposure,cover,wet,{u,species,petal,evergreen,skin,vein}={}){
    const enabled=thin!==0&&u.translucency>0
    // Whatever comes this close to the camera dissolves, pixel by pixel.
    if(u?.lens>0){
      const grain=dot(screenCoordinate.xy.floor(),vec2(.06711056,.00583715)).fract().mul(52.9829189).fract()
      this.maskNode=positionView.length().smoothstep(u.lens*.55,u.lens).greaterThan(grain.mul(.998).add(.001))
      this.maskShadowNode=bool(true)
    }
    // Keep the four existing optics components. The sign of thinness
    // distinguishes petals without sending another colour per vertex.
    const amount=enabled&&petal?petal.select(thin.negate(),thin):thin
    const optics=centroid(enabled?vec4(exposure,cover,wet,amount):vec3(exposure,cover,wet))
    const variation=fwidth(normalView)
    const aa=float(1).div(dot(variation,variation).mul(4).add(1))
    const film=skin?optics.z.mul(skin.polish.add(1)).saturate():optics.z
    if(skin)this.cuticleNode=skin.finish
    this.opticsNode=vec3(optics.xy,film.mul(aa))
    if(enabled){
      const leaf=new T.Vector3(...leafTransmittance(species,u.translucency))
      const pass=uniform(leaf)
      if(!evergreen){
        const turned=new T.Vector3(...leafTransmittance(species,u.translucency,'autumn'))
        pass.onRenderUpdate(()=>u.autumn.value>0?turned:leaf)
      }
      const flower=petal&&vec3(...leafTransmittance('petal',u.translucency))
      this.leafTransmissionNode=petal?optics.w.lessThan(0).select(flower,pass).mul(abs(optics.w)):pass.mul(optics.w)
      if(vein)this.veinNode=this.veinNode?this.veinNode.max(vein):vein
    }
  }
}

// A single-channel litter pattern on the receiving ground. One filtered
// sample for the entire mix, independent of plant count. No terrain texture
// is allocated unless a host actually asks for the ground material.
let relief,readers=0
export function groundDetail(){
  if(relief){readers++;return relief}
  const n=256,rng=random(37921),data=new Float32Array(n*n)
  const pixels=new Uint8Array(n*n)
  for(const size of [32,16,8,4,2]){
    const pitch=n/size,grid=Float32Array.from({length:pitch*pitch},()=>rng()-.5)
    for(let i=0;i<n;i++){
      const y=i/size,a=Math.floor(y),b=(a+1)%pitch
      for(let j=0;j<n;j++){
        const x=j/size,u=Math.floor(x),v=(u+1)%pitch
        const l=T.MathUtils.lerp(grid[a*pitch+u],grid[a*pitch+v],x-u)
        const r=T.MathUtils.lerp(grid[b*pitch+u],grid[b*pitch+v],x-u)
        data[i*n+j]+=T.MathUtils.lerp(l,r,y-a)*(size===32?62:49)
      }
    }
  }
  // Flecks of flattened grass follow a loose local lay.
  for(let i=0;i<7900;i++){
    const x=rng()*n,y=rng()*n,a=Math.sin(x*Math.PI/64)+Math.cos(y*Math.PI/32)+rng()*2
    const u=Math.cos(a),v=Math.sin(a),steps=2+rng()*6
    const light=(rng()-.46)*93
    for(let j=0;j<steps;j++){
      const ix=Math.floor(x+u*j+n)%n,iy=Math.floor(y+v*j+n)%n
      data[iy*n+ix]+=light*(1-j/steps)
    }
  }
  for(let i=0;i<data.length;i++)pixels[i]=T.MathUtils.clamp(126+data[i]+(rng()-.5)*54,0,255)
  relief=new T.DataTexture(pixels,n,n,T.RedFormat)
  relief.name='Grass litter'
  relief.wrapS=relief.wrapT=T.RepeatWrapping
  relief.generateMipmaps=true
  relief.minFilter=T.LinearMipmapLinearFilter
  relief.magFilter=T.LinearFilter
  relief.needsUpdate=true
  readers++
  return relief
}

export function releaseGroundDetail(){
  if(--readers===0){relief.dispose();relief=null}
}
