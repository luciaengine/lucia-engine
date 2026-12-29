import { Vector3 } from 'three'
import { random, swatch } from './solid.js'

const stone=[0xa28d70,0xbda280,0x948977,0xb39874,0x827465,0xb3a38a,0xc0ad8e]
const red=[0xa56446,0x94533e,0xb06947,0x915c4c,0xa86650,0xbc8065]
const grey=[0x81796a,0xa79a83,0x998e7c,0xae9e87,0x948870]
const colors={stone,brick:red,cap:grey}
const xyz=({x,y,z})=>({x,y,z})

// Footprints run counter-clockwise in XZ. A common horizontal bearing
// survives the chipped corners. No course is suspended above the next.
export function unit(site,role,polygon,lo,hi,key,fields={},finish='stone'){
  const rng=random(key), h=hi-lo
  const size=Math.min(h,...polygon.map((p,i)=>p.distanceTo(polygon[(i+1)%polygon.length])))
  if(size<.009)throw new RangeError('This course needs a wider joint or a larger stone.')
  const center=polygon.reduce((v,p)=>v.add(p),new Vector3()).divideScalar(polygon.length)
  const rough=finish==='stone'
  const profile=[]
  for(const [i,p] of polygon.entries()){
    if(site.plan.detail==='low'){
      profile.push(p)
      continue
    }
    const a=polygon[(i+polygon.length-1)%polygon.length],b=polygon[(i+1)%polygon.length]
    const chip=rough?.086+rng()*.16:.052+rng()*.035
    profile.push(p.clone().lerp(a,chip*size/p.distanceTo(a)),p.clone().lerp(b,chip*size/p.distanceTo(b)))
  }
  const n=profile.length
  const cut=Math.min(h*.26,size*(rough?.19:.084))
  const ring=(y,shoulder)=>profile.map(p=>{
    const distance=Math.max(.02,center.distanceTo(p))
    const retreat=(shoulder?.0005+cut*rng()*.2:cut*(.69+rng()*.49))
    return p.clone().lerp(center,Math.min(.43,retreat/distance)).setY(y)
  })
  const bottom=ring(lo,false),top=ring(hi,false)
  const rings=[bottom,ring(lo+cut,true),ring(hi-cut,true),top]
  const batch=site.member(role,{...fields,center:xyz(center.clone().setY((lo+hi)/2)),bottomY:lo,topY:hi},
    swatch(colors[finish],key))
  const up=center.clone().setY(hi),down=center.clone().setY(lo)
  for(let i=0;i<n;i++){
    const j=(i+1)%n
    batch.tri(up,top[j],top[i],1.05)
    batch.tri(down,bottom[i],bottom[j],.61)
    for(let k=1;k<rings.length;k++){
      const a=rings[k-1],b=rings[k]
      batch.quad(b[i],b[j],a[j],a[i],k===1?.71:k===2?.95:1.04)
    }
  }
  return batch.part
}
