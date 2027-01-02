// Closed coats of leaves for the classic WebGLRenderer: climbers on whole facades and the skin of clipped hedges. Every blade
// is real, hangs from its stalk and overlaps the one below. Metres, x along the face, y up, z out of it. Needs only Three.js.
import * as THREE from 'three'
import {applyLeafTransmission} from './transmission.js'
import {applyLeafTransmissionNode} from './transmission-node.js'
import {positive,unit} from './seed.js'

/** Half outlines from the stalk to the tip in units of the blade length, with the fold along the middle and the droop of the tip. */
const FORMS={
  bostonIvy:{half:[[0,-.02],[.22,.1],[.44,-.02],[.5,-.34],[.27,-.42],[.2,-.62],[0,-1]],fold:.32,droop:.22,colours:[0x46582f,0x546a38,0x647a42,0x3c4f2b,0x72854a]},
  ivy:{half:[[0,-.04],[.2,.1],[.46,-.16],[.42,-.36],[.24,-.44],[.17,-.7],[0,-1]],fold:.2,droop:.1,colours:[0x2f4524,0x3a5229,0x4a6433,0x263a1e]},
  box:{half:[[0,0],[.24,-.22],[.3,-.55],[.17,-.88],[0,-1]],fold:.28,droop:.1,colours:[0x34461f,0x3f5526,0x4c632d,0x2b3b1a]},
  hornbeam:{half:[[0,0],[.22,-.12],[.33,-.42],[.25,-.72],[0,-1]],fold:.24,droop:.16,colours:[0x42592a,0x506a32,0x5f7a3c,0x374c24]}
}
export const coatForms=Object.freeze(Object.keys(FORMS))
const form=name=>{if(!Object.hasOwn(FORMS,name))throw new RangeError('Unknown leaf '+name);return FORMS[name]}
/** Shares of the leaves in each detail. The blades grow as their number falls, so the coat stays closed. */
export const coatDetail=Object.freeze({full:1,mid:.4,low:.14})

/** One blade, stalk at the origin and tip towards -y. */
export function coatBlade(leaf='bostonIvy',size=.13){
  const {half,fold,droop}=form(leaf),pos=[],nor=[];positive(size,'Leaf size')
  for(const s of [-1,1])for(let i=1;i<half.length-1;i++){
    const tri=[half[0],half[i],half[i+1]];if(s>0)tri.reverse()
    for(const [x,y] of tri){pos.push(s*x*size,y*size,(-Math.abs(x)*fold-y*y*droop)*size);nor.push(s*x*.5,.12,1)}
  }
  const g=new THREE.BufferGeometry(),n=pos.length/3
  g.setAttribute('position',new THREE.Float32BufferAttribute(pos,3));g.setAttribute('normal',new THREE.Float32BufferAttribute(nor,3))
  g.setAttribute('uv',new THREE.BufferAttribute(new Float32Array(n*2),2));g.setAttribute('color',new THREE.BufferAttribute(new Float32Array(n*3).fill(1),3))
  g.normalizeNormals();return g
}

// Mixed well enough that ten numbers in a row for one leaf show no pattern on the wall.
function stream(seed){let a=seed>>>0;return()=>{a=a+0x6d2b79f5|0;let t=Math.imul(a^a>>>15,1|a);t=t+Math.imul(t^t>>>7,61|t)^t;return((t^t>>>14)>>>0)/4294967296}}
// Smooth noise over the plane that repeats after 64 cells.
function noise(seed){
  const r=stream(seed),grid=Float32Array.from({length:4096},r),at=(i,j)=>grid[(j&63)*64+(i&63)]
  return(x,y)=>{const i=Math.floor(x),j=Math.floor(y);let s=x-i,t=y-j;s*=s*(3-2*s);t*=t*(3-2*t);return(at(i,j)*(1-s)+at(i+1,j)*s)*(1-t)+(at(i,j+1)*(1-s)+at(i+1,j+1)*s)*t}
}
const clamp=(v,a,b)=>Math.max(a,Math.min(b,v))

/**
 * Leaves for a face of `width` by `height`. `allow(x,y)` returns 0 to 1, how likely a leaf grows there. `openings` are
 * `{x0,x1,y0,y1}` cut by hand, with margins `ragged` metres deep. `clump` is the width of the cushions of an old coat, 0 leaves
 * it smooth. `lying` spreads the blades to all sides, for a face that looks up. Returns `{count, matrices, colours}`, column-major matrices and linear colours for instancing.
 */
export function growCoat({width,height,leaf='bostonIvy',detail='full',density=300,depth=.16,clump=0,size=.13,seed=1,allow=()=>1,openings=[],ragged=.12,lying=false,colours}={}){
  positive(width,'Width');positive(height,'Height');positive(density,'Density')
  if(!(depth>=0&&clump>=0&&ragged>=0))throw new RangeError('Depth, clump and ragged must not be negative')
  if(!Object.hasOwn(coatDetail,detail))throw new RangeError('Unknown detail '+detail)
  const r=stream(seed),range=(a,b)=>a+(b-a)*r(),swell=noise(seed+1),fine=noise(seed+2),margin=noise(seed+3),tones=(colours??form(leaf).colours).map(c=>new THREE.Color(c))
  const share=coatDetail[detail],step=1/Math.sqrt(density*share),grow=1/Math.sqrt(share)
  const spots=clump?Array.from({length:4096},()=>[r(),r(),range(.55,1)]):[]
  // Rounded cushions round scattered centres, fuller below than above.
  const relief=(u,v)=>{
    const X=u/clump,Y=v/clump,i=Math.floor(X),j=Math.floor(Y);let best=0
    for(let a=i-1;a<=i+1;a++)for(let b=j-1;b<=j+1;b++){const [cx,cy,high]=spots[(b&63)*64+(a&63)],dy=Y-b-cy;best=Math.max(best,high*(1-((X-a-cx)**2+(dy*(dy<0?1.15:.8))**2)))}
    return Math.sqrt(best)
  }
  const open=(u,v)=>openings.some(o=>{const cut=(margin(u*4.3,v*4.3)-.4)*2*ragged;return u>o.x0+cut&&u<o.x1-cut&&v>o.y0+cut&&v<o.y1-Math.max(0,cut)*2})
  const matrices=[],shades=[],e=new THREE.Euler(0,0,0,'ZXY'),q=new THREE.Quaternion(),m=new THREE.Matrix4(),p=new THREE.Vector3(),k=new THREE.Vector3(),c=new THREE.Color()
  for(let y=0;y<height;y+=step)for(let x=0;x<width;x+=step){
    const u=x+r()*step,v=y+r()*step
    if(u>width||v>height||r()>unit(allow(u,v),'allow')||open(u,v))continue
    const old=swell(u,v)*.7+fine(u*3.4,v*3.4)*.3,n=clump?relief(u,v)*.65+old*.35:old,s=range(.65,1.2)*grow
    if(lying)e.set(range(-.45,.25),range(-.4,.4),range(-Math.PI,Math.PI));else e.set(-range(.1,.75),range(-.6,.6),range(-.7,.7))
    if(clump){const d=.06,f=depth*.8/d,here=relief(u,v);e.x+=clamp((relief(u,v+d)-here)*f,-.7,.9);e.y-=clamp((relief(u+d,v)-here)*f,-.8,.8)}
    m.compose(p.set(u,v,.02+depth*n*range(.65,1.05)),q.setFromEuler(e),k.set(s,s,s));matrices.push(...m.elements)
    c.copy(tones[Math.floor(r()*tones.length)]).multiplyScalar(range(.7,1.15)*(clump?.35+.95*n:.55+.6*n));shades.push(c.r,c.g,c.b)
  }
  return{count:shades.length/3,matrices:new Float32Array(matrices),colours:new Float32Array(shades)}
}

/** The four flanks and the top of a clipped hedge or a box of green, from [0,0,0] along x, `width` centred on z. */
export function boxFaces({length,width,height,overlap=.045}){
  positive(length,'Length');positive(width,'Width');positive(height,'Height')
  // Every face reaches a little past the edges, so that no bare line shows along them.
  const w=width/2,o=overlap,face=(x,y,z,turn,tilt,a,b)=>({matrix:new THREE.Matrix4().makeRotationY(turn).multiply(new THREE.Matrix4().makeRotationX(tilt)).setPosition(x,y,z),width:a+2*o,height:b})
  return[face(-o,0,w,0,0,length,height+o),face(length+o,0,-w,Math.PI,0,length,height+o),face(0,0,-w-o,-Math.PI/2,0,width,height+o),face(length,0,w+o,Math.PI/2,0,width,height+o),{...face(-o,height,w+o,0,-Math.PI/2,length,width+2*o),lying:true}]
}

// Preserve the supplied material on the first coat. If it is reused with
// different settings, clone just that variant, without the first coat's hook.
const coats=new WeakMap()
function coatMaterial(material,species,translucency){
  if(material.isNodeMaterial?!material.lights:
    !(material.isMeshStandardMaterial||material.isMeshLambertMaterial||material.isMeshPhongMaterial))return material
  const first=coats.get(material)
  let target=material
  if(first){
    if(first.species===species&&first.translucency===translucency)return material
    target=material.clone()
    Object.assign(target,first.hooks)
  }else{
    const {onBeforeCompile,customProgramCacheKey,setupLightingModel}=material
    const hooks=material.isNodeMaterial?{setupLightingModel}:{onBeforeCompile,customProgramCacheKey}
    coats.set(material,{species,translucency,hooks})
  }
  const apply=target.isNodeMaterial?applyLeafTransmissionNode:applyLeafTransmission
  return apply(target,{species,translucency})
}

/**
 * One instanced mesh for all `faces`, each `{matrix, width, height, ...}` with the options of `growCoat`, over the common
 * `options`. Use a double-sided leaf material. The host retains ownership.
 */
export function createCoat(faces,{material,leaf='bostonIvy',size=.13,seed=1,translucency=1,...options}={}){
  unit(translucency,'translucency')
  if(!material)throw new RangeError('A coat needs a material')
  if(!faces.length)throw new RangeError('A coat needs a face')
  const rows=faces.map(({matrix,...face},i)=>({matrix,...growCoat({...options,leaf,size,seed:seed+i*101,...face})})),count=rows.reduce((n,r)=>n+r.count,0)
  const blades=coatMaterial(material,leaf,translucency)
  const mesh=new THREE.InstancedMesh(coatBlade(leaf,size),blades,Math.max(1,count)),m=new THREE.Matrix4()
  if(blades!==material)mesh.addEventListener('dispose',()=>blades.dispose())
  mesh.name='leaf coat';mesh.count=count;mesh.castShadow=mesh.receiveShadow=true;mesh.instanceColor=new THREE.InstancedBufferAttribute(new Float32Array(Math.max(1,count)*3),3)
  let at=0
  for(const row of rows){
    for(let i=0;i<row.count;i++){m.fromArray(row.matrices,i*16);if(row.matrix)m.premultiply(row.matrix);m.toArray(mesh.instanceMatrix.array,(at+i)*16)}
    mesh.instanceColor.array.set(row.colours,at*3);at+=row.count
  }
  mesh.computeBoundingSphere();return mesh
}
