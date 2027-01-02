// What leaves and bark show from one to five metres away, added to standard materials of the classic renderer: veins, a quilted
// blade, spots and dry tips, furrows, cork and lichen. Meant for trees and shrubs grown with `detail: 'close'`, whose texture
// coordinates name the place on each blade. Everything fades with the size of a pixel, so nothing shimmers in the distance.
import {DataTexture,Material,LinearFilter,LinearMipmapLinearFilter,NoColorSpace,RGBAFormat} from 'three'
import {createPlantGeometry,getPlantMap} from './geometry.js'

const COMMON=`
  varying vec2 vWeed;
  float weedHash(vec2 p){vec3 q=fract(vec3(p.xyx)*.1031);q+=dot(q,q.yzx+33.33);return fract((q.x+q.y)*q.z);}
  float weedNoise(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(weedHash(i),weedHash(i+vec2(1,0)),f.x),mix(weedHash(i+vec2(0,1)),weedHash(i+vec2(1)),f.x),f.y);}
  float weedCells(vec2 p){vec2 i=floor(p),f=fract(p);float a=9.,b=9.;for(int y=-1;y<2;y++)for(int x=-1;x<2;x++){vec2 g=vec2(x,y),o=g+vec2(weedHash(i+g),weedHash(i+g+37.))-f;float d=dot(o,o);if(d<a){b=a;a=d;}else b=min(b,d);}return sqrt(b)-sqrt(a);}
  vec3 weedBump(vec3 n,float dx,float dy){vec3 a=dFdx(-vViewPosition),b=dFdy(-vViewPosition),r=cross(b,n),s=cross(n,a);float det=dot(a,r);return normalize(max(abs(det),1e-12)*n-sign(det)*(dx*r+dy*s));}`

const LEAF=`
  float weedH=0.;
  if(vWeed.y>-.5){
    float id=floor(vWeed.x),x=(fract(vWeed.x)-.5)/.48,t=vWeed.y,px=max(fwidth(t),fwidth(vWeed.x))*7.,near=1.-smoothstep(.06,.3,px),v=abs(x);
    // Side veins leave the middle rib in turn on both sides and bow towards the tip.
    float s=t*8.-v*(1.5-.45*v)+(x>0.?.5:0.)+.12*(weedNoise(vec2(t*6.+id,v*3.))-.5),d=abs(fract(s)-.5)*2.,line=(1.-smoothstep(.05,.13+px,d))*(1.-.6*v),rib=1.-smoothstep(.025,.055+px*.2,v*(.5+t));
    float vein=max(line*.75,rib)*near,fine=weedNoise(vec2(x*17.+id*7.,t*34.))-.5,age=weedHash(vec2(id,3.));
    #ifdef WEEDS_LEAF_LIGHT
      weedsVein=vein;
    #endif
    diffuseColor.rgb*=1.+near*(fine*.16-.05*(1.-d));diffuseColor.rgb=mix(diffuseColor.rgb,diffuseColor.rgb*vec3(1.42,1.3,1.18)+vec3(.012,.014,.004),vein*.42);
    float spot=smoothstep(.8,.86,weedNoise(vec2(x*4.+id*3.1,t*8.+id)))*step(.84,age),dry=smoothstep(.72,1.05,t+.25*v+.2*(weedNoise(vec2(x*5.,t*9.+id))-.5))*step(.93,age);
    diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.2,.115,.035),max(spot*.75,dry*.8));
    weedH=near*(d*.00032-rib*.0006+fine*.00022);
  }`

const BARK=`
  float weedH=0.;
  {
    float px=max(fwidth(vWeed.x),fwidth(vWeed.y)),near=1.-smoothstep(.002,.012,px);
    // Long plates between furrows that part and join, crossed by short breaks.
    vec2 bend=vec2(weedNoise(vWeed*vec2(14.,9.)),weedNoise(vWeed*vec2(11.,17.)+5.))-.5;
    float furrow=weedCells(vWeed*vec2(46.,9.)+bend*vec2(1.6,.8)),split=weedCells(vWeed*vec2(95.,34.)+bend*2.5+9.),fine=weedNoise(vWeed*vec2(380.,90.))-.5;
    float crack=max(1.-smoothstep(.0,.34,furrow),.45*(1.-smoothstep(.0,.2,split)));
    float moss=smoothstep(.6,.78,weedNoise(vWeed*vec2(11.,6.))*.7+weedNoise(vWeed*vec2(47.,39.))*.3);
    diffuseColor.rgb*=1.+near*(.2-.62*crack+fine*.45);diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.27,.29,.2)*(1.+fine*.5),moss*.34*(1.-crack));
    weedH=near*(-crack*.0042+fine*.0008+moss*.0006);
  }`

// The key of a host, or the text of its hook where it has none of its own: that is what Three.js would have compared.
const hostKey=(material,hook,key)=>key===Material.prototype.customProgramCacheKey?String(hook??''):key.call(material)

const details=new WeakMap()
function claim(material,tag,label){
  if(!material?.isMaterial)throw new TypeError('material must be a material')
  const have=details.get(material)
  if(have?.tag===tag)return false
  if(have)throw new RangeError('A material already has '+have.label+' detail')
  details.set(material,{tag,label});return true
}

function patch(material,body,key,label){
  if(!claim(material,key,label))return material
  const before=material.onBeforeCompile,name=material.customProgramCacheKey
  material.onBeforeCompile=(s,r)=>{
    before?.call(material,s,r)
    s.vertexShader=s.vertexShader.replace('#include <common>','#include <common>\nvarying vec2 vWeed;').replace('#include <begin_vertex>','#include <begin_vertex>\nvWeed=uv;')
    s.fragmentShader=s.fragmentShader.replace('#include <common>','#include <common>'+COMMON).replace('#include <color_fragment>','#include <color_fragment>'+body)
      .replace('#include <normal_fragment_maps>','#include <normal_fragment_maps>\nnormal=weedBump(normal,dFdx(weedH),dFdy(weedH));')
  }
  const own=hostKey(material,before,name)
  material.customProgramCacheKey=()=>'weedsjs-close-'+key+own
  material.needsUpdate=true
  return material
}

/**
 * Adds veins, quilting, spots and dry tips to the leaf material of a level grown with `detail: 'close'`. Returns the material.
 * A material takes its detail once; calling it again leaves the material as it is.
 */
export const closeLeaves=material=>patch(material,LEAF,'leaf','leaf')
/** Adds furrows, cork and lichen to the wood material of a level grown with `detail: 'close'`. Returns the material. */
export const closeBark=material=>patch(material,BARK,'bark','bark')

const maps=new Map()
// One map per kind of leaf, freed with the last material that holds it. `hold` takes it again should a material return.
function detailMap(name,material){
  let entry=maps.get(name)
  if(!entry){
    const {data,width,height}=getPlantMap(name),t=new DataTexture(new Uint8Array(data),width,height,RGBAFormat)
    t.colorSpace=NoColorSpace;t.minFilter=LinearMipmapLinearFilter;t.magFilter=LinearFilter;t.generateMipmaps=true;t.anisotropy=8;t.needsUpdate=true
    maps.set(name,entry={texture:t,users:0})
  }
  let held=false
  function release(){
    held=false;material.removeEventListener('dispose',release)
    if(--entry.users===0){entry.texture.dispose();if(maps.get(name)===entry)maps.delete(name)}
  }
  function hold(){
    if(held)return
    held=true;entry.users++;material.addEventListener('dispose',release)
  }
  hold()
  return{texture:entry.texture,hold}
}
const GARDEN={
  gardenLeaf:`float rib=q.r,vein=q.b,puff=q.g-.443;diffuseColor.rgb*=1.+puff*1.1;diffuseColor.rgb=mix(diffuseColor.rgb,diffuseColor.rgb*1.35+vec3(.07,.085,.05),clamp(rib*.8+vein*.34,0.,1.));diffuseColor.rgb*=1.-.16*q.a;weedH=puff*.0045+rib*.0022-vein*.0016;`,
  tissue:`float vein=q.g;diffuseColor.rgb*=.94+.3*vein;weedH=vein*.0009;`
}
/**
 * The leaf detail of a plant from `weedsjs/geometry` on a material of the classic renderer: ribs, veins and puckered blades
 * of garden vegetables. Returns the material, unchanged for species whose map it does not know and for a material that
 * already carries this detail.
 */
export function closePlant(material,species){
  const {map}=createPlantGeometry(species,{lod:'far'}).userData.material
  if(!Object.hasOwn(GARDEN,map))return material
  if(!claim(material,map,map==='gardenLeaf'?'garden leaf':'tissue'))return material
  const {texture,hold}=detailMap(map,material),before=material.onBeforeCompile
  const own=hostKey(material,before,material.customProgramCacheKey)
  material.onBeforeCompile=(s,r)=>{
    before?.call(material,s,r);hold();s.uniforms.weedMap={value:texture}
    const organ=s.vertexShader.includes('attribute float organ;')?'':'attribute float organ;'
    s.vertexShader=s.vertexShader.replace('#include <common>','#include <common>\n'+organ+'varying vec2 vWeed;varying float vOrgan;').replace('#include <begin_vertex>','#include <begin_vertex>\nvWeed=uv;vOrgan=organ;')
    // Head leaves of cabbages count as leaves, stems, bulbs and flowers do not.
    s.fragmentShader=s.fragmentShader.replace('#include <common>','#include <common>\nvarying float vOrgan;uniform sampler2D weedMap;'+COMMON).replace('#include <color_fragment>',`#include <color_fragment>
      float weedH=0.;vec4 q=texture2D(weedMap,vWeed);if(abs(vOrgan-1.)<.3${map==='gardenLeaf'?'||abs(vOrgan-2.)<.3':''}){
        ${GARDEN[map]}
        #ifdef WEEDS_LEAF_LIGHT
          weedsVein=${map==='gardenLeaf'?'rib+.785*vein':'(vein-.52)*4.'};
        #endif
      }`)
      .replace('#include <normal_fragment_maps>','#include <normal_fragment_maps>\nnormal=weedBump(normal,dFdx(weedH),dFdy(weedH));')
  }
  material.customProgramCacheKey=()=>'weedsjs-garden-'+map+own
  material.needsUpdate=true
  return material
}
