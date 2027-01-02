import {Material,ShaderChunk,Vector3} from 'three'
import {unit} from './seed.js'
import {leafTransmittance,plantLayout} from './leaf-optics.js'
export {leafOptics,leafTransmittance} from './leaf-optics.js'

// Same view-space inputs and energy bound as leafTransmissionNode.
// Give it the direct light *after* the renderer's shadow lookup.
export const leafTransmissionGLSL=`
vec3 weedsLeafTransmission(vec3 N,vec3 V,vec3 L,vec3 lightColor,vec3 albedo,vec3 transmittance,float vein){
  float nl=dot(N,L);
  float back=clamp(dot(N,V)<0.?nl:-nl,0.,1.);
  float forward=clamp(-dot(V,L),0.,1.);
  float square=forward*forward;
  float lobe=.38+.62*square*square;
  // Scale all channels together. Clamping each one would turn yellow into cyan.
  vec3 pass=max(transmittance,0.),room=clamp(1.-albedo,0.,1.)/max(pass,vec3(1e-4));
  pass*=min(1.,min(room.r,min(room.g,room.b)));
  return lightColor*pass*(back*lobe*(1.-.82*clamp(vein,0.,1.))*.31830988618);
}`

export function patchLeafShader(shader,{pass='uWeedsLeaf',vein='weedsVein',normal='geometryNormal',before=''}={}){
  const lights='#include <lights_fragment_begin>',call='RE_Direct( directLight,'
  if(shader.fragmentShader.includes('vec3 weedsLeafTransmission('))return
  const add=src=>src.replaceAll(call,`
    ${before}
    reflectedLight.directDiffuse+=weedsLeafTransmission(${normal},geometryViewDir,directLight.direction,
      directLight.color,diffuseColor.rgb,${pass},${vein});
    ${call}`)
  const src=shader.fragmentShader.replace('#include <common>',`#include <common>
    #define WEEDS_LEAF_LIGHT
    float weedsVein=0.;
    ${leafTransmissionGLSL}`)
  shader.fragmentShader=src.includes(lights)?src.replace(lights,add(ShaderChunk.lights_fragment_begin)):add(src)
}

const applied=new WeakSet()

// Field exports carry organ and thickness. Trees mix petals, fruit and
// blades on a single sheet. Willows update their colours in place.
export function bindLeafColour(shader,{species,translucency=1,plant=false,tissue=false,season='summer'}){
  const tint=(name,at)=>({value:new Vector3(...leafTransmittance(name,translucency,at))})
  shader.uniforms.uWeedsLeaf=tint(species,season)
  let code,inputs=''
  // A petal filters light with its own pigment.
  const petal=`
      #if defined(USE_COLOR) || defined(USE_COLOR_ALPHA)
        if(PETAL)vWeedsPass*=color.rgb/max(max(color.r,color.g),max(color.b,1e-3));
      #endif
    `
  if(plant){
    if(!/\battribute\s+float\s+organ\b/.test(shader.vertexShader))inputs+='attribute float organ;'
    if(!/\battribute\s+float\s+transmission\b/.test(shader.vertexShader))inputs+='attribute float transmission;'
    const layout=plantLayout(species)
    const green=layout==='climber'?'organ==1.':'organ==1.||organ==2.||organ==9.'+(layout==='maize'?'||organ==6.':'')
    code=layout==='vine'?'organ==2.?uWeedsLeaf*transmission:vec3(0.)':
      `transmission*(organ==3.?uWeedsPetal:((${green})?uWeedsLeaf:vec3(0.)));${petal.replace('PETAL','organ==3.')}`
  }else if(tissue){
    code='uv.y==-1.&&uv.x==-1.?uWeedsPetal:(uv.y==-1.&&uv.x==-2.?vec3(0.):uWeedsLeaf);'+petal.replace('PETAL','uv.y==-1.&&uv.x==-1.')
  }else if(species==='willow'){
    inputs+='uniform vec3 uWeedsAutumn;'
    shader.uniforms.uWeedsAutumn=tint(species,'autumn')
    code=`uWeedsLeaf;
      #if defined(USE_COLOR) || defined(USE_COLOR_ALPHA)
        vWeedsPass=mix(uWeedsLeaf,uWeedsAutumn,clamp((color.r-color.g)*5.,0.,1.));
      #endif
    `
  }else{
    shader.fragmentShader='uniform vec3 uWeedsLeaf;\n'+shader.fragmentShader
    return 'uWeedsLeaf'
  }
  shader.uniforms.uWeedsPetal=tint('petal')
  shader.vertexShader=shader.vertexShader.replace('#include <common>',`#include <common>
    ${inputs}
    uniform vec3 uWeedsLeaf,uWeedsPetal;
    varying vec3 vWeedsPass;`).replace('#include <begin_vertex>',`#include <begin_vertex>
    vWeedsPass=${code};`)
  shader.fragmentShader='varying vec3 vWeedsPass;\n'+shader.fragmentShader
  return 'vWeedsPass'
}

// Standard Material.clone() drops shader callbacks. Preserve both the
// callback and the key without changing the source used elsewhere.
export function leafVariant(source,options){
  if(!(source?.isMeshStandardMaterial||source?.isMeshLambertMaterial||source?.isMeshPhongMaterial)||
      source.isNodeMaterial||options.translucency===0||applied.has(source))return source
  const m=source.clone()
  m.onBeforeCompile=source.onBeforeCompile
  m.customProgramCacheKey=source.customProgramCacheKey.bind(source)
  return applyLeafTransmission(m,options)
}

/** Extend a lit classic material, retaining the host shader and program key.
 * plant reads the existing organ and transmission of a baked specimen. */
export function applyLeafTransmission(material,options={}){
  if(!material?.isMaterial||material.isNodeMaterial)throw new TypeError('Expected a classic material')
  const {species,translucency=1,plant,tissue,season}=options
  unit(translucency,'translucency')
  if(applied.has(material)||translucency===0)return material
  const before=material.onBeforeCompile,key=material.customProgramCacheKey
  const original=key===Material.prototype.customProgramCacheKey?String(before):null
  const variant=plant?plantLayout(species):tissue?'mixed':species==='willow'?'willow':'blade'
  material.customProgramCacheKey=function(){
    return (original??key.call(this))+'/weeds-leaf/'+variant
  }
  material.onBeforeCompile=function(shader,renderer){
    before.call(this,shader,renderer)
    if(shader.fragmentShader.includes('vec3 weedsLeafTransmission('))return
    patchLeafShader(shader,{pass:bindLeafColour(shader,{species,translucency,plant,tissue,season})})
  }
  applied.add(material)
  material.needsUpdate=true
  return material
}
