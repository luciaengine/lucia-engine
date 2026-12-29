import {stream} from './geology.js'

const dot=(a,b)=>a[0]*b[0]+a[1]*b[1]+a[2]*b[2]
const cross=(a,b)=>[a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]]
const sub=(a,b)=>a.map((v,k)=>v-b[k])
const norm=v=>Math.hypot(...v)
const unit=v=>{const n=norm(v);return v.map(x=>x/n)}

// Half spaces use dot(n,p) <= 1. Intersect triples of planes and keep
// only joints still exposed after all cuts. Thirteen active planes give
// 22 vertices on a simple convex hull, plus one crown on the broadest face.
function intersections(planes) {
  const directions=[],polygons=planes.map(()=>[])
  for(let i=0;i<planes.length;i++)for(let j=0;j<i;j++)for(let k=0;k<j;k++) {
    const a=planes[i],b=planes[j],c=planes[k]
    const bc=cross(b,c),d=dot(a,bc)
    if(Math.abs(d)<1e-8)continue
    const ca=cross(c,a),ab=cross(a,b)
    const p=bc.map((v,l)=>(v+ca[l]+ab[l])/d)
    if(planes.some(q=>dot(q,p)>1.0000001))continue
    if(directions.some(v=>norm(sub(p,v))<.099))return null
    const id=directions.push(p)-1
    for(const f of [i,j,k])polygons[f].push(id)
  }
  if(directions.length!==22||polygons.some(p=>p.length<3))return null
  let largest=-1,span=-1
  const centers=[]
  for(const [i,poly] of polygons.entries()){
    const origin=[0,1,2].map(k=>poly.reduce((v,id)=>v+directions[id][k],0)/poly.length)
    const u=unit(sub(directions[poly[0]],origin)),v=cross(unit(planes[i]),u)
    const angle=id=>{
      const r=sub(directions[id],origin)
      return Math.atan2(dot(v,r),dot(u,r))
    }
    poly.sort((a,b)=>angle(a)-angle(b))
    const area=poly.reduce((sum,id,j)=>sum+norm(cross(sub(directions[id],origin),sub(directions[poly[(j+1)%poly.length]],origin))),0)
    if(area>span){largest=i;span=area}
    centers.push(origin)
  }
  const faces=[]
  for(const [i,poly] of polygons.entries()) {
    if(i===largest) {
      const centre=directions.push(centers[i].map(x=>x*1.059))-1
      poly.forEach((v,j)=>faces.push([v,poly[(j+1)%poly.length],centre]))
    } else {
      // Pick the fan with the best worst-case area to avoid skinny wedges.
      let best=-1,at=0
      for(let j=0;j<poly.length;j++) {
        const a=directions[poly[j]]
        let score=Infinity
        for(let k=1;k+1<poly.length;k++){
          const b=directions[poly[(j+k)%poly.length]],c=directions[poly[(j+k+1)%poly.length]]
          score=Math.min(score,norm(cross(sub(b,a),sub(c,a))))
        }
        if(score>best){best=score;at=j}
      }
      for(let k=1;k+1<poly.length;k++)faces.push([poly[at],poly[(at+k)%poly.length],poly[(at+k+1)%poly.length]])
    }
  }
  return {directions,faces}
}

export function cleavageHull(index) {
  const r=stream(1729,index,'cleavage')
  for(let pass=0;pass<=32;pass++) {
    const planes=[[1,0,0],[-1,0,0],[0,1,0],[0,-1,0],[0,0,1],[0,0,-1]]
    const omit=index%8
    for(let k=0;k<8;k++) {
      if(k===omit)continue
      const corner=[k&1?1:-1,k&2?1:-1,k&4?1:-1]
      const normal=corner.map(v=>v*(pass===32?1:.31+r()*.95))
      const divisor=pass===32?2.45:dot(normal,corner)*(.59+r()*.22)
      planes.push(normal.map(v=>v/divisor))
    }
    const result=intersections(planes)
    if(result)return result
  }
  throw Error('Could not construct a joint-bounded fragment')
}
