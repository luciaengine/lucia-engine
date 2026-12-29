import { random, vec, xyz } from '../crossings/geometry.js'
import { face } from './strip.js'

// Ordered convex feet, in world metres. Keep the unchamfered footprint
// for collision so a controller does not trip over a 3 mm paving joint.
export function sett(model,role,material,color,foot,depth,bevel,walk='slab',info={}) {
  const polygon=foot.slice()
  const center=polygon.reduce((p,q)=>p.add(q),vec(0,0,0)).divideScalar(polygon.length)
  const normal=vec(0,0,0)
  for(const [i,p] of polygon.entries()){
    const q=polygon[(i+1)%polygon.length]
    normal.add(p.clone().sub(center).cross(q.clone().sub(center)))
  }
  if(Math.abs(normal.y)<1e-10)throw new RangeError('Degenerate paving cell.')
  if(normal.y>0){polygon.reverse();normal.negate()}
  normal.normalize().negate()
  const base=polygon.map(p=>p.clone().setY(p.y-depth))
  const r=Math.min(...polygon.map(p=>p.distanceTo(center)))
  const b=model.full?Math.min(bevel,r*.17,depth*.25):0
  const shoulder=b?polygon.map(p=>p.clone().setY(p.y-b)):polygon
  const top=b?polygon.map(p=>p.clone().lerp(center,b/r)):polygon
  const tone=.86+.23*random(model.plan.seed^Math.imul(model.plan.parts.length+73,589723))
  const part=model.add(role,material,color,{center:xyz(center),thickness:depth,...info},batch=>{
    const cap=(ring,up)=>{
      const n=up?normal:normal.clone().negate()
      const start=batch.positions.length/3
      for(const p of ring)batch.vertex(p,n,p.x-center.x,p.z-center.z,tone*(up?1:.61))
      for(let j=2;j<ring.length;j++){
        if(up)batch.indices.push(start,start+j,start+j-1)
        else batch.indices.push(start,start+j-1,start+j)
      }
    }
    cap(top,true)
    cap(base,false)
    for(let i=0;i<top.length;i++){
      const j=(i+1)%top.length, w=polygon[i].distanceTo(polygon[j])
      face(batch,shoulder[i],shoulder[j],base[j],base[i],w,depth-b,tone*.73)
      if(b)face(batch,top[i],top[j],shoulder[j],shoulder[i],w,b,tone*.87)
    }
  })
  if(walk)model.plan.surfaces.push({id:part.id,role:walk,points:polygon.map(xyz),below:depth})
  return part
}
