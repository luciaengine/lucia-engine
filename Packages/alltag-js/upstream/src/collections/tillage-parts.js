import { profileGrid } from '../geometry.js'
import { add,sub,mul,cross,dot,unit,clamp } from '../math.js'

// Shared construction helpers for the tillage collection. Every section is
// phased so that one vertex points straight down. A bar lying on the ground
// therefore touches y=0 at every level of detail.
export const DOWN=[0,-1,0]
const tau=Math.PI*2
export const smooth=(a,b,x)=>{
  const t=clamp((x-a)/(b-a))
  return t*t*(3-2*t)
}
export const mix=(a,b,t)=>a.map((v,i)=>v+(b[i]-v)*t)

function basis(t,ref,prev) {
  let n1=sub(ref,mul(t,dot(ref,t)))
  if (Math.hypot(...n1)<1e-4) {
    const f=prev??[0,0,1]
    n1=sub(f,mul(t,dot(f,t)))
  }
  n1=unit(n1)
  return [n1,cross(t,n1)]
}
// r is a radius or [across,along]. "along" follows the reference direction.
function ring(p,[n1,n2],r,n,flat) {
  const [w,h]=Array.isArray(r)?r:[r,r]
  const at=(c1,c2)=>p.map((v,k)=>v+n1[k]*c1+n2[k]*c2)
  if (flat) {
    const c=[at(h,-w),at(h,w),at(-h,w),at(-h,-w)]
    return [c[0],c[1],c[1],c[2],c[2],c[3],c[3],c[0]]
  }
  return Array.from({length:n},(_,k)=>at(h*Math.cos(k*tau/n),w*Math.sin(k*tau/n)))
}

// Bar along a path. radius is a number, a per-point array or (u,i)=>value,
// each value a radius or [across,along]. flat gives a crisp rectangular strap,
// facet a forged polygon. Ends are capped unless the radius runs out to a point.
export function sweep(b,id,slot,path,radius,o={}) {
  const {n=b.detail(12,8,6),ref=DOWN,flat=false,facet=false,caps=true,...rest}=o
  const last=path.length-1,rows=[]
  let prev
  path.forEach((p,i)=>{
    const t=unit(sub(path[Math.min(last,i+1)],path[Math.max(0,i-1)]))
    const f=basis(t,ref,prev)
    prev=f[0]
    const r=typeof radius==='function'?radius(i/last,i):Array.isArray(radius)?radius[i]:radius
    let row=ring(p,f,r,n,flat)
    if (facet&&!flat) row=row.flatMap((v,k)=>[v,row[(k+1)%n]])
    rows.push(row)
  })
  if (caps) {
    const count=rows[0].length
    rows.unshift(Array(count).fill(path[0]),rows[0])
    rows.push(rows.at(-1),Array(count).fill(path[last]))
  }
  b.add(id,slot,profileGrid(rows,false,true),rest)
}

// Turned body about a straight axis from [station,radius] pairs. Follow the
// outline with the material on the left, as a lathe would. A closed outline
// yields a real bore. Corners sharper than about 35 degrees stay crisp.
export function turned(b,id,slot,origin,axis,profile,o={}) {
  const {n=b.detail(24,12,8),ref=DOWN,...rest}=o
  const t=unit(axis),f=basis(t,ref),rows=[]
  profile.forEach(([s,r],i)=>{
    const row=ring(add(origin,mul(t,s)),f,r,n)
    rows.push(row)
    const a=profile[i-1],c=profile[i+1]
    if (a&&c) {
      const u=[s-a[0],r-a[1]],v=[c[0]-s,c[1]-r]
      const cosine=(u[0]*v[0]+u[1]*v[1])/(Math.hypot(...u)*Math.hypot(...v)||1)
      if (cosine<.82) rows.push(row)
    }
  })
  b.add(id,slot,profileGrid(rows,false,true),rest)
}

// Pressed sheet blade from stations [z,halfWidth,depth,lift]. The section is
// flat in the middle and rises towards both edges. Emits face, back and rim.
export function dish(b,id,slot,stations,o={}) {
  const {n=b.detail(16,10,6),thick=.002,x=0,f=u=>clamp((u-.25)/.75)**2,edge={},...rest}=o
  const sheet=lift=>stations.map(([z,w,depth,y=0])=>Array.from({length:n+1},(_,i)=>{
    const u=i/n*2-1
    return [x+u*w,y+depth*f(Math.abs(u))+lift,z]
  }))
  const lo=sheet(0),hi=sheet(thick),rim={...rest,...edge}
  b.add(id+'.face',slot,profileGrid(hi,true,false),rest)
  b.add(id+'.back',slot,profileGrid(lo,false,false),rest)
  for (const i of [0,n]) b.add(id+'.rim',slot,profileGrid([lo.map(r=>r[i]),hi.map(r=>r[i])],i===n,false),rim)
  // A station of zero width is a point and needs no end strip.
  if (stations[0][1]>0) b.add(id+'.rim',slot,profileGrid([lo[0],hi[0]],true,false),rim)
  if (stations.at(-1)[1]>0) b.add(id+'.rim',slot,profileGrid([lo.at(-1),hi.at(-1)],false,false),rim)
  return {lo,hi}
}

// Domed rivet head, flattened along one axis (0 X, 1 Y, 2 Z).
export function rivet(b,id,slot,p,r,flat=1,o={}) {
  b.ball(id,slot,p,[0,1,2].map(k=>k===flat?r*.5:r),{n:b.detail(8,6,4),wear:.3,...o})
}

// Turned ash grip along +Z from the ferrule at [x,y,z]. With y equal to R the
// belly at 62 % of the length rests on the ground. The ferrule is pinned
// through the tang.
export function grip(b,id,[x,y,z],len,R,o={}) {
  const {color=0xb8884f,ferrule='steel',ferruleColor=0x8a8a7c,rig}=o
  const zc=z+len*.58,extra=rig?{rig}:{}
  turned(b,id+'.wood','wood',[x,y,z],[0,0,1],[[0,0],[0,R*.6],[.004,R*.64],[len*.3,R*.84],[len*.62,R],
    [len*.86,R*.9],[len*.96,R*.68],[len,R*.36],[len,0]],{...extra,color,
    wear:(px,py,pz)=>clamp(.14+.72*Math.exp(-(((pz-zc)/(len*.3))**2))),
    dirt:(px,py,pz)=>clamp(.1+.5*(1-smooth(z,z+len*.3,pz)))})
  const f=R*.64+.0012
  turned(b,id+'.ferrule',ferrule,[x,y,z],[0,0,1],[[-.003,R*.4],[-.003,f],[0,f+.0008],[.021,R*.72+.0018],
    [.0225,R*.72+.0006]],{...extra,color:ferruleColor,wear:.42,dirt:.3})
  if (!b.far) b.rod(id+'.pin','steel',[x-R*.72-.0026,y,z+.011],[x+R*.72+.0026,y,z+.011],.0019,
    {...extra,n:8,color:0x6d6b60,wear:.5})
}

// Cross grip of a T handle, turned with rounded ends and centred on [x,y,z].
export function tee(b,id,[x,y,z],width,r,o={}) {
  const h=width*.5
  turned(b,id,'wood',[x-h,y,z],[1,0,0],[[0,0],[0,r*.62],[.005,r*.92],[.012,r],[width-.012,r],
    [width-.005,r*.92],[width,r*.62],[width,0]],{color:0xb8884f,
    wear:px=>clamp(.2+.6*Math.exp(-(((Math.abs(px-x)-h*.5)/(h*.4))**2))),dirt:.14,...o})
}

// Straight ash shaft between two points with a hand-polished zone near the top.
export function shaft(b,id,from,to,r,o={}) {
  const len=Math.hypot(...sub(to,from))
  sweep(b,id,'wood',[from,mix(from,to,.5),to],[r*1.04,r,r*.97],{n:b.detail(16,10,6),color:0xc29860,
    wear:(x,y,z)=>clamp(.1+.6*Math.exp(-(((Math.hypot(...sub([x,y,z],to))-len*.3)/(len*.16))**2))),
    dirt:(x,y,z)=>clamp(.08+.5*(1-smooth(0,len*.3,Math.hypot(...sub([x,y,z],from))))),...o})
}
