import {DataTexture,LinearFilter,LinearMipmapLinearFilter,RepeatWrapping} from 'three/webgpu'
import {dot,frontFacing,fwidth,max,smoothstep,texture,vec2,vec3,vec4} from 'three/tsl'
import {random} from './seed.js'
import {centroid} from './foliage.js'
import {floretPixels} from './sunflower.js'
import {padPixels} from './aquatics.js'
import {palmatePixels} from './butterbur.js'
import {strapPixels} from './harts-tongue.js'
import {gardenLeafPixels} from './cabbage.js'

import {storagePixels} from './storage.js'
import {producePixels} from './produce.js'
import {climberPixels} from './climber-detail.js'

// Draw dry split fibres into one small wrapping tile. The ground beneath
// a swath remains ordinary soil. Only the raised bundles use this map.
function strawPixels(){
  const n=256,data=new Uint8Array(n*n*4),rng=random(511)
  data.fill(96)
  for(let i=0;i<1750;i++){
    const x=rng()*n,y=rng()*n,theta=1.36*(rng()-.5)+.46*Math.cos(x*Math.PI/64)
    const dx=Math.sin(theta),dy=Math.cos(theta),tone=108+rng()*134
    const length=19+rng()*71,w=rng()*2.2+1
    for(let j=0;j<length;j+=.81){
      const t=j/length,bow=3*Math.sin(t*Math.PI+i)
      for(let k=-1;k<=w;k++){
        const xx=(x+dx*j+dy*(k+bow)+n)&255,yy=(y+dy*j-dx*(k+bow)+n)&255
        data[(yy*n+xx)*4]=k<0?51:tone*(k===0?1:.77)*(.67+.33*Math.sin(t*Math.PI))
      }
    }
  }
  return {data,width:n}
}
const straw={name:'Split straw',pixels:strawPixels,users:0}
export function attachStraw(material,xz){
  straw.map??=detailMap(straw)
  straw.map.wrapS=straw.map.wrapT=RepeatWrapping
  straw.users++
  material.addEventListener('dispose',function release(){
    material.removeEventListener('dispose',release)
    if(--straw.users===0){straw.map.dispose();straw.map=null}
  })
  const grain=texture(straw.map,centroid(xz.mul(.88))).r
  material.colorNode=material.colorNode.mul(grain.mul(1.63).add(.168))
}

const produce={name:'Orchard leaf and cuticle',pixels:producePixels,users:0}
const storage={name:'Root skin',pixels:storagePixels,users:0}
const florets={name:'Sunflower florets, veins and rays',pixels:floretPixels,users:0}
const gardenLeaf={name:'Vegetable leaf relief',pixels:gardenLeafPixels,users:0}
const straps={name:"Hart's-tongue veins and sori",pixels:strapPixels,users:0}
const parasols={name:'Palmate veins',pixels:palmatePixels,users:0}
const pads={name:'Floating leaves',pixels:padPixels,users:0}
function detailMap(source){
  const {data,width:n}=source.pixels()
  const map=new DataTexture(data,n,n)
  map.name=source.name
  map.generateMipmaps=true
  map.minFilter=LinearMipmapLinearFilter
  map.magFilter=LinearFilter
  map.needsUpdate=true
  return map
}

function surfaceMap(material,organ,source=florets){
  source.map??=detailMap(source)
  source.users++
  function release(){
    material.removeEventListener('dispose',release)
    if(--source.users===0){source.map.dispose();source.map=null}
  }
  material.addEventListener('dispose',release)
  return texture(source.map,centroid(vec2(organ.z.mul(.5).add(.5),organ.y)))
}

const climbers={name:'Climber leaf veins',pixels:climberPixels,users:0}
export function climberTint(detail,palmate){
  const vein=palmate?detail.r:detail.g
  const grain=detail.b.sub(.5).mul(.368).add(detail.a.sub(.5).mul(.194))
  return vec3(1.684,.821,.436).mul(vein).add(grain)
}
export function attachClimberDetail(material,organ,palmate){
  const detail=surfaceMap(material,organ,climbers)
  const mask=centroid(organ.x.equal(1).select(1,0))
  material.veinNode=(palmate?detail.r:detail.g).mul(mask)
  material.colorNode=material.colorNode.mul(climberTint(detail,palmate).mul(mask).add(1))
}

export function gardenLeafTint(name,detail){
  const red=name==='beetroot',heart=name==='cabbage'
  const veins=detail.r.add(detail.b.mul(.785))
  const lines=red?vec3(1.235,-.535,-.046):heart?vec3(.848,.64,.41):vec3(.31,.28,.126)
  return lines.mul(veins).add(detail.g.sub(.5).mul(heart?1.943:1.02)).add(detail.a.mul(.154))
}

// Both the instanced plants and the standalone specimen use the same
// finish. A large texture footprint turns glints into a broad highlight.
export function produceFinish(name,detail,uv,blade,skin){
  const rind=name==='pumpkin'||name==='cucumber',berry=name==='gooseberry'||name==='blueberry'
  const wax=detail.a.sub(.5),streak=detail.b.sub(.5)
  const footprint=fwidth(uv)
  const sharp=smoothstep(.011,.096,max(footprint.x,footprint.y)).oneMinus()
  const veins=name==='strawberry'||name==='fig'?vec3(1.352,.98,.464):vec3(.641,.49,.204)
  const leaf=veins.mul(detail.r).add(detail.g.sub(.5).mul(1.411))
  const bloom=rind?vec3(.93,.775,.368):berry?vec3(.632,.747,.849):
    name==='fig'?vec3(.978,.38,.54):vec3(.403,.549,.306)
  const fleck=rind?1.235:berry?.911:.658
  const tone=bloom.mul(streak).add(wax.mul(fleck))
  const color=leaf.mul(blade).add(tone.mul(skin)).add(1)
  const finish=skin.mul(sharp)
  const polish=streak.mul(.32).add(wax.mul(-.87)).mul(finish)
  return {color,polish,finish}
}

export function attachProduce(material,organ,name){
  const detail=surfaceMap(material,organ,produce)
  const coord=centroid(vec4(organ.z.mul(.5).add(.5),organ.y,
    organ.x.equal(1).select(1,0),organ.x.equal(4).select(1,0)))
  const result=produceFinish(name,detail,coord.xy,coord.z,coord.w)
  material.veinNode=detail.r.mul(coord.z)
  material.colorNode=material.colorNode.mul(result.color)
  return result
}

export function storageTint(detail,kind){
  const tap=detail.r.mul(-.564)
  const eye=detail.b.mul(-.764).add(detail.a.mul(.259))
  return detail.g.sub(.5).mul(.86).add(kind.greaterThan(10.5).select(eye,tap))
}

export function attachStorageDetail(material,organ){
  const detail=surfaceMap(material,organ,storage)
  const kind=centroid(organ.x)
  const variation=storageTint(detail,kind).mul(kind.greaterThan(9.5).select(1,0))
  material.colorNode=material.colorNode.mul(variation.add(1))
}

export function attachGardenLeaf(material,organ,name){
  const detail=surfaceMap(material,organ,gardenLeaf)
  const blade=organ.x.equal(1).or(organ.x.equal(9))
  const covered=centroid((name==='cabbage'?blade.or(organ.x.equal(2)):blade).select(1,0))
  material.veinNode=detail.r.add(detail.b.mul(.785)).mul(covered)
  material.colorNode=material.colorNode.mul(gardenLeafTint(name,detail).mul(covered).add(1))
}

export function attachStrapDetail(material,organ){
  const detail=surfaceMap(material,organ,straps)
  material.veinNode=detail.r
  const relief=detail.g.sub(.5).mul(1.34)
  const stripes=frontFacing.select(0,detail.b)
  const color=vec3(.39,-.67,-.62).mul(stripes)
  material.colorNode=material.colorNode.mul(color.add(detail.a.mul(.092)).add(relief).add(1))
}

export function attachPalmateDetail(material,organ){
  const detail=surfaceMap(material,organ,parasols)
  const leaf=centroid(organ.x.equal(1).select(1,0))
  material.veinNode=detail.r.mul(leaf)
  const relief=detail.g.sub(.5).mul(1.37).add(detail.b.sub(.5).mul(.229))
  const edge=detail.a.mul(.24).add(detail.r.mul(.19))
  material.colorNode=material.colorNode.mul(vec3(.92,.56,-.1).mul(edge).add(relief).mul(leaf).add(1))
}

export function attachPadDetail(material,organ){
  const detail=surfaceMap(material,organ,pads)
  const weights=centroid(vec2(organ.x.equal(1).select(1,0),organ.x.equal(3).select(.8,0)))
  material.veinNode=detail.g.sub(.5).mul(6).mul(weights.x)
  const relief=dot(detail.gb.mul(2).sub(1),weights)
  const bronze=detail.r.mul(.43).add(detail.a.mul(.75)).mul(weights.x)
  material.colorNode=material.colorNode.mul(vec3(.29,-.51,-.42).mul(bronze).add(relief).add(1))
}

// Share the leaf tissue and petal pleats with broad-leaved ground cover.
// The mip chain blends both channels back to neutral gray at distance.
export function attachLeafDetail(material,organ){
  const detail=surfaceMap(material,organ)
  const weights=centroid(vec2(organ.x.equal(1).select(1.38,0),organ.x.equal(3).select(.87,0)))
  material.veinNode=detail.g.sub(.52).mul(3).mul(weights.x)
  material.colorNode=material.colorNode.mul(dot(detail.gb.mul(2).sub(1),weights).add(1))
}

export function attachSunflowerDetail(material,organ,age,stage=1){
  const {x:kind,y:t}=organ
  // The back of the head and the bracts use t = 0. Only the fertile face
  // changes from a green bud (negative) to a ring of pollen (positive).
  const disc=kind.equal(2).or(kind.equal(4)).and(t.greaterThan(0)).select(1,0)
  const open=smoothstep(.15,.41,age).mul(smoothstep(.665,.82,stage))
  const bloom=open.mul(2).sub(1).mul(smoothstep(.08,.31,age.oneMinus()))
  const mask=centroid(vec4(disc,kind.equal(1).select(1,0),kind.equal(3).select(1,0),disc.mul(bloom)))
  const detail=surfaceMap(material,organ)
  material.veinNode=detail.g.sub(.52).mul(4).mul(mask.y)
  const shade=dot(detail.rgb.mul(2).sub(1),mask.xyz).add(1)
  const pollen=vec3(2.6,6.6,2.1).mul(detail.a).mul(mask.w.saturate())
  const bud=vec3(-.28,5.68,2.72).mul(mask.w.negate().saturate())
  material.colorNode=material.colorNode.mul(pollen.add(bud).add(shade))
}
