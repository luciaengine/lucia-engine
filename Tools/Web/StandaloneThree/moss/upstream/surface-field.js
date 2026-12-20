// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See LICENSE.txt.
import {Box3,MathUtils,Vector3} from 'three'
import {namedProfiles} from './taxonomy.js'
import {finite,positive,unit,cellSeed} from './seed.js'
import {point3,sampleSurface} from './surface-net.js'

const {lerp,smoothstep}=MathUtils
const sat=x=>Math.max(0,Math.min(1,x))
const species=(label,low,high,dry,height,speed,thirst)=>Object.freeze({label,low,high,dry,height,speed,thirst})
export const surfaceProfiles=namedProfiles({
  cushionMoss:species('Cushion moss',0x214618,0xacc948,0x8c7139,.042,.82,.44),
  featherMoss:species('Feather moss',0x0d402b,0x73ad43,0x977044,.023,1.18,.39),
  starMoss:species('Star moss',0x113920,0x8ebe3b,0xb78036,.022,1,.43),
  silverLichen:species('Silver crust',0x737e72,0xd4d8c6,0xbfb8a4,.0032,.42,.09),
  goldenLichen:species('Golden crust',0x9d5616,0xf5bd29,0xc38932,.0037,.49,.11),
  reindeerLichen:species('Reindeer lichen',0x556950,0xc2ceb0,0xbfb491,.017,.62,.19)
})
export const types=Object.keys(surfaceProfiles)
const prefs=Object.values(surfaceProfiles)
export function typeIndex(name){
  if(name==='mix')return -1
  const i=types.indexOf(name)
  if(i<0)throw new RangeError('Unknown surface species')
  return i
}

// A metric, support-locked field avoids planar projection and UV seams.
function noise(seed,x,y,z){
  const u=Math.floor(x),v=Math.floor(y),w=Math.floor(z)
  const px=smoothstep(x-u,0,1),py=smoothstep(y-v,0,1),pz=smoothstep(z-w,0,1)
  function slice(k){
    const s=seed^Math.imul(k,0x923a1d2b)
    return lerp(lerp(cellSeed(s,u,v),cellSeed(s,u+1,v),px),
      lerp(cellSeed(s,u,v+1),cellSeed(s,u+1,v+1),px),py)
  }
  return .5+lerp(slice(w),slice(w+1),pz)/4294967296
}

function prepare(net,options){
  const {seed=713,habitatAt,scale=1}=options
  if(!Number.isSafeInteger(seed))throw new RangeError('Expected an integer seed')
  if(habitatAt!=null&&typeof habitatAt!=='function')throw new TypeError('habitatAt must be a function')
  positive(scale,'scale')
  const {count,normal,position,cavity}=net
  const make=()=>new Float32Array(count)
  const damp=make(),shelter=make(),potential=make(),mask=make(),pillow=make(),tone=make(),wear=make()
  const kind=new Uint8Array(count),n=new Vector3()
  for(let i=0;i<count;i++){
    const x=position[3*i],y=position[3*i+1],z=position[3*i+2]
    n.fromArray(normal,3*i)
    const up=n.y
    const site=habitatAt?.(x,y,z,n)??{}
    const allowed=unit(site.density??1,'density')
    const crease=unit(site.cavity??cavity[i],'cavity')
    const moisture=unit(site.moisture??.5,'moisture')
    const shade=unit(site.shade??.5,'shade')
    wear[i]=unit(site.wear??0,'wear')
    const sample=(id,f)=>noise(seed^id,x*f/scale,y*f/scale,z*f/scale)
    const group=sample(131,2.4),drift=sample(531,5.6),fleck=sample(154,13.2)
    const domes=sample(715,9.3),tips=sample(57,21.9)
    const a=sample(437,3.8)*.72+.28*sample(323,9.33)
    const b=sample(97,3.47)*.787+.213*sample(503,10)
    shelter[i]=shade-.5+crease*.4-.219*up+.312*(sample(62,2.16)-.5)
    damp[i]=moisture-.5+crease*.46+.425*(sample(115,2.91)-.5)+.295*shelter[i]
    potential[i]=sat((.301+.39*up+.37*group+.49*crease)*1.32)*allowed*(1-wear[i])
    const overhang=smoothstep(-up-.645*crease,.178,.948)
    mask[i]=sat(.495-.352*overhang+.9*(group-.5)+.48*(drift-.5)+.317*(fleck-.5)+.215*up+.338*crease+.188*damp[i])
    pillow[i]=sat(.072+.754*domes+.293*tips-.106*fleck)
    tone[i]=sat(.063+.48*drift+.217*fleck+.339*tips)
    const crust=b-.205*damp[i]-.098*up-.094*shelter[i]
    kind[i]=crust>.603?(a>.548?4:3):crust>.527&&a<.55?5:a>.58?1:a<.379?2:0
  }
  return {damp,shelter,potential,mask,pillow,tone,wear,kind}
}

// Seed the walk from the nearest subdivision inside the picked source
// triangle. Distances propagate only along the mesh, never across air.
function walker(net){
  const {count,range,index,position,offset,adjacent,length}=net
  const distance=new Float64Array(count).fill(Infinity),heap=[],seen=[]
  const p=new Vector3(),chunks=new Map(),stride=192
  // Subdivision keeps nearby samples together. Index large faces lazily
  // so a brush on a two-triangle wall visits only nearby patches.
  function boxes(face,first,end,indexed){
    if(end-first<=stride*6)return null
    if(chunks.has(face))return chunks.get(face)
    const result=[]
    for(let i=first;i<end;i+=stride){
      const box=new Box3()
      for(let k=i;k<Math.min(end,i+stride);k++){
        box.expandByPoint(p.fromArray(position,3*(indexed?index[k]:k)))
      }
      result.push(box)
    }
    chunks.set(face,result)
    return result
  }
  function push(i,d){
    if(d>=distance[i])return
    if(distance[i]===Infinity)seen.push(i)
    distance[i]=d
    let j=heap.length
    const node={i,d}
    while(j){
      const parent=(j-1)>>1
      if(heap[parent].d<=d)break
      heap[j]=heap[parent];j=parent
    }
    heap[j]=node
  }
  function pop(){
    const node=heap[0],last=heap.pop()
    if(heap.length){
      let j=0
      while(j*2+1<heap.length){
        let k=j*2+1
        if(k+1<heap.length&&heap[k+1].d<heap[k].d)k++
        if(heap[k].d>=last.d)break
        heap[j]=heap[k];j=k
      }
      heap[j]=last
    }
    return node
  }
  return (origin,radius,faceIndex,visit)=>{
    if(faceIndex!=null&&(!Number.isInteger(faceIndex)||faceIndex<0))throw new RangeError('Invalid face index')
    const rangeAt=faceIndex==null?null:range.get(faceIndex)
    if(faceIndex!=null&&!rangeAt)return 0
    const [first,end]=rangeAt??[0,count]
    const boxesAt=boxes(faceIndex??null,first,end,rangeAt)
    let best=Infinity,anchor=-1
    for(let j=first,slot=0;j<end;j+=stride,slot++){
      if(boxesAt&&boxesAt[slot].distanceToPoint(origin)>radius)continue
      const stop=Math.min(end,j+stride)
      for(let k=j;k<stop;k++){
        const i=rangeAt?index[k]:k,d=p.fromArray(position,3*i).distanceToSquared(origin)
        if(d<best){best=d;anchor=i}
      }
    }
    if(anchor<0||best>radius*radius)return 0
    push(anchor,Math.sqrt(best))
    // Let the first ring take the direct distance from the hit. It
    // removes the star pattern of a brush centred inside a triangle.
    for(let k=offset[anchor];k<offset[anchor+1];k++){
      const i=adjacent[k],d=p.fromArray(position,3*i).distanceTo(origin)
      if(d<=radius)push(i,d)
    }
    let edited=0
    while(heap.length){
      const {i,d}=pop()
      if(d>distance[i])continue
      const influence=1-smoothstep(d/radius,.36,1)
      if(influence>0&&visit(i,influence))edited++
      for(let j=offset[i];j<offset[i+1];j++){
        const next=d+length[j]
        if(next<radius)push(adjacent[j],next)
      }
    }
    for(const i of seen)distance[i]=Infinity
    seen.length=0
    return edited
  }
}

// One field is authoritative for the portable geometry, the three display
// tiers and every camera. Growth is explicit, never driven by draw calls.
export function createSurfaceField(options={}){
  const net=sampleSurface(options)
  const {count,offset,adjacent,length,area,surfaceArea}=net,sites=prepare(net,options)
  const {potential,kind,mask,damp,shelter}=sites
  const species=new Uint8Array(count),amount=new Float32Array(count),damage=new Float32Array(count)
  const next=new Float32Array(count),incoming=new Uint8Array(count)
  const walk=walker(net)
  let wetness=.66,shade=.52,drought=0,growth=1,revision=0,remainder=0
  const moisture=i=>sat(wetness-drought+damp[i]+.191*(shade-.5))
  const localShade=i=>sat(shade+shelter[i])
  const mass=i=>amount[i]*growth*(1-.633*damage[i])
  // A young colony can settle beyond the best pockets, but exposed
  // shoulders do not eventually carry the same biomass as damp creases.
  function suitability(i,moist,local){
    const niche=mask[i]+.191*(local-.5)+.158*(moist-.5)
    return .049+.951*smoothstep(niche,.211,.625)
  }
  function setConditions(values={}){
    const w=unit(values.wetness??wetness,'wetness'),s=unit(values.shade??shade,'shade')
    const d=unit(values.drought??drought,'drought')
    if(wetness===w&&shade===s&&drought===d)return
    wetness=w;shade=s;drought=d;revision++
  }
  function setGrowth(value){
    const g=unit(value,'growth')
    if(growth!==g){growth=g;revision++}
  }
  function fill({species:name=options.species??'mix',coverage=options.coverage??.648}={}){
    const chosen=typeIndex(name)
    unit(coverage,'coverage')
    for(let i=0;i<count;i++){
      const id=chosen<0?kind[i]:chosen
      species[i]=id
      const habitat=.268*(moisture(i)-.47)+.151*(localShade(i)-.5)
      const patch=mask[i]+(id===3||id===4?-habitat*.5:habitat)
      const cover=coverage===0?0:coverage===1?1:smoothstep(patch+coverage,.991,1.253)
      amount[i]=Math.min(cover,suitability(i,moisture(i),localShade(i)))*Math.sqrt(potential[i])
    }
    damage.fill(0);remainder=0;revision++
  }
  function clear(){amount.fill(0);damage.fill(0);remainder=0;revision++}
  function paint(point,{faceIndex,radius=.13,species:name=options.species??'mix',mode='paint',strength=1}={}){
    const chosen=typeIndex(name)
    if(!['paint','scrape','wear'].includes(mode))throw new RangeError('Invalid surface brush mode')
    positive(radius,'radius');unit(strength,'strength')
    const changed=walk(point3(point),radius,faceIndex,(i,w)=>{
      const f=w*strength
      if(!potential[i]||!f)return false
      const before=amount[i],type=species[i],wear=damage[i]
      if(mode==='paint'){
        if(f>=.31||amount[i]<f)species[i]=chosen<0?kind[i]:chosen
        damage[i]*=1-f
        amount[i]=Math.max(before,f*.894*Math.sqrt(potential[i]))
      }else if(!before){
        return false
      }else if(mode==='wear'){
        damage[i]=Math.max(wear,f)
      }else{
        amount[i]=Math.max(0,before-f)
        damage[i]=Math.max(wear,f*.283)
      }
      return before!==amount[i]||type!==species[i]||wear!==damage[i]
    })
    if(changed)revision++
    return changed
  }
  function settle(dt,spread,recovery){
    let changed=false
    for(let i=0;i<count;i++){
      const old=amount[i],moist=moisture(i),shadeHere=localShade(i)
      const capacity=Math.sqrt(potential[i])*suitability(i,moist,shadeHere)
      let id=species[i],a=old
      if(damage[i]>0){
        const prev=damage[i]
        damage[i]=Math.max(0,prev-dt*recovery*(.16+.84*moist))
        changed||=prev!==damage[i]
      }
      if(capacity>.104&&damage[i]<.24&&a<Math.min(.32,capacity)&&spread){
        let max=0,donor=-1
        for(let k=offset[i];k<offset[i+1];k++){
          const j=adjacent[k],weight=amount[j]*(1-damage[j])-.24
          if(weight<=0)continue
          const rate=weight*prefs[species[j]].speed/Math.max(.006,length[k])
          if(rate>max){max=rate;donor=j}
        }
        if(donor>=0){
          if(!old)id=species[donor]
          const living=smoothstep(moist,prefs[id].thirst*.41,prefs[id].thirst+.26)
          a+=Math.min(.33-a,capacity-a,dt*spread*max*living*capacity)
        }
      }
      if(a>0){
        const pref=prefs[id]
        const wet=smoothstep(moist,pref.thirst*.41,pref.thirst+.19)
        const gain=(.205+.485*shadeHere)*(1-damage[i])*wet*pref.speed
        const loss=(1-wet)*pref.thirst*.383
        a+=dt*(gain*(capacity-a)*smoothstep(a,0,.224)-loss*a)
        if(a>capacity)a+=dt*(capacity-a)*.354
        if(a<.0002)a=0
        if(Math.abs(capacity-a)<.00025&&loss<.0001)a=capacity
      }
      next[i]=a;incoming[i]=id
      changed||=next[i]!==old
    }
    if(changed){amount.set(next);species.set(incoming)}
    return changed
  }
  function advance(seconds,{spread=.054,recovery=.22}={}){
    if(finite(seconds,'seconds')<0||seconds>30)throw new RangeError('Advance by 0 to 30 seconds per call')
    if(finite(spread,'spread')<0||finite(recovery,'recovery')<0)throw new RangeError('Speeds cannot be negative')
    // Fixed tenths give identical updates at 30 and 60 fps. A colony
    // crosses at most one graph edge per step, in either index order.
    remainder+=seconds
    const steps=Math.floor((remainder+1e-8)*10)
    remainder=Math.max(0,remainder-steps*.1)
    let changed=false
    for(let j=0;j<steps;j++){
      if(!settle(.1,spread,recovery))break
      changed=true
    }
    if(changed)revision++
    return changed
  }
  function snapshot(){
    return {species:species.slice(),amount:amount.slice(),damage:damage.slice(),growth,wetness,shade,drought,remainder}
  }
  function restore(state){
    for(const key of ['amount','damage','species']){
      const a=state?.[key]
      if(a?.length!==count)throw new RangeError('Surface state size mismatch')
      for(let i=0;i<count;i++){
        if(key!=='species')unit(a[i],key)
        else if(!Number.isInteger(a[i])||a[i]<0||a[i]>=types.length)throw new RangeError('Invalid surface species')
      }
    }
    const rem=unit(state.remainder??0,'remainder')
    if(rem>=.1)throw new RangeError('Invalid time remainder')
    const g=unit(state.growth,'growth')
    setConditions(state);growth=g;remainder=rem
    amount.set(state.amount);species.set(state.species);damage.set(state.damage)
    revision++
  }
  function coverage(){
    let sum=0
    for(let i=0;i<count;i++)sum+=area[i]*mass(i)
    return sum/surfaceArea
  }
  setConditions(options);setGrowth(options.growth??1);fill()
  return {net,sites,amount,species,damage,seed:options.seed??713,paint,fill,clear,advance,snapshot,restore,
    setConditions,setGrowth,moisture,localShade,mass,coverage,
    get growth(){return growth},get revision(){return revision},get wetness(){return wetness},
    get drought(){return drought},get shade(){return shade}}
}
