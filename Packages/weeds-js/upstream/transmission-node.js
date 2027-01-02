import {attribute,diffuseColor,float,mix,normalView,positionViewDirection,varying,vec3} from 'three/tsl'
import {leafTransmittance,plantLayout} from './leaf-optics.js'
export {leafOptics,leafTransmittance} from './leaf-optics.js'

// All vectors are in view space. lightColor already contains visibility.
// Some crown normals point away from the viewer even on a front face.
export function leafTransmissionNode({lightColor,lightDirection,transmittance,vein=0,
  normal=normalView,view=positionViewDirection,albedo=diffuseColor.rgb}){
  const nl=normal.dot(lightDirection)
  const back=normal.dot(view).lessThan(0).select(nl,nl.negate()).saturate()
  const forward=view.dot(lightDirection).negate().saturate()
  const square=forward.mul(forward)
  const lobe=square.mul(square).mul(.62).add(.38)
  const open=vein===0?back:back.mul(float(vein).saturate().mul(-.82).add(1))
  // Scale all channels together. Clamping each one would turn yellow into cyan.
  const pass=transmittance.max(0),room=albedo.oneMinus().saturate().div(pass.max(1e-4))
  const fit=room.r.min(room.g).min(room.b).min(1)
  return lightColor.mul(pass.mul(fit)).mul(open.mul(lobe).mul(1/Math.PI))
}

const applied=new WeakSet()

/** Extend a lit node material. Set plant for baked WeedsJS plant geometries. */
export function applyLeafTransmissionNode(material,{species,translucency=1,season='summer',plant=false,tissue=false,vein=0,transmittance}={}){
  if(!material?.isNodeMaterial||!material.lights)throw new TypeError('Expected a lit node material')
  const pigment=vec3(...leafTransmittance(species,translucency,season))
  if(applied.has(material)||translucency===0)return material
  let pass=transmittance?transmittance.mul(translucency):pigment
  // A petal filters light with its own pigment.
  const petalPass=()=>{
    const tint=vec3(...leafTransmittance('petal',translucency))
    if(!material.vertexColors)return tint
    const c=attribute('color','vec3')
    return tint.mul(c.div(c.r.max(c.g).max(c.b).max(1e-3)))
  }
  if(plant){
    const kind=attribute('organ','float'),thin=attribute('transmission','float')
    const layout=plantLayout(species)
    let leaf=kind.equal(1)
    if(layout==='vine')leaf=kind.equal(2)
    else if(layout!=='climber')leaf=leaf.or(kind.equal(9)).or(kind.equal(2))
    if(layout==='maize')leaf=leaf.or(kind.equal(6))
    const petal=layout==='vine'?null:kind.equal(3)
    const tissue=leaf.select(pass,vec3(0))
    pass=varying((petal?petal.select(petalPass(),tissue):tissue).mul(thin))
  }else if(tissue){
    const uv=attribute('uv','vec2'),extra=uv.y.equal(-1)
    const petal=petalPass()
    pass=varying(extra.and(uv.x.equal(-1)).select(petal,extra.and(uv.x.equal(-2)).select(vec3(0),pass)))
  }else if(species==='willow'&&material.vertexColors){
    const base=attribute('color','vec3'),turn=base.r.sub(base.g).mul(5).saturate()
    pass=varying(mix(pass,vec3(...leafTransmittance(species,translucency,'autumn')),turn))
  }
  const setup=material.setupLightingModel
  material.leafTransmissionNode=pass
  material.setupLightingModel=function(builder){
    const model=setup.call(this,builder),direct=model.direct
    model.direct=function(input,b){
      direct.call(this,input,b)
      input.reflectedLight.directDiffuse.addAssign(leafTransmissionNode({...input,transmittance:pass,vein}))
    }
    return model
  }
  applied.add(material)
  material.needsUpdate=true
  return material
}
