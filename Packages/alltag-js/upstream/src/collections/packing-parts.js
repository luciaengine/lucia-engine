import { profileGrid } from '../geometry.js'
import { sample, sub, cross, dot, mul, unit } from '../math.js'

// Shared construction helpers for the packing collection. Every surface is a
// lofted grid, so soft goods keep an exact flat base at each level of detail.
export const tau=Math.PI*2
export const lerp=(a,b,t)=>a+(b-a)*t

// Harmonic tangents keep every component monotone between keys. A profile
// never dips below its base key or rises above its top key between samples.
const slope=(a,b)=>a*b>0?2*a*b/(a+b):0
/** Monotone cubic point on numeric key tuples, u counted in key spans. */
export function splineAt(keys,u) {
  const i=Math.min(keys.length-2,Math.max(0,Math.floor(u))),t=u-i,t2=t*t,t3=t2*t
  const p0=keys[Math.max(0,i-1)],p1=keys[i],p2=keys[i+1],p3=keys[Math.min(keys.length-1,i+2)]
  return p1.map((v,c)=>{
    const d=p2[c]-v,m1=slope(v-p0[c],d),m2=slope(d,p3[c]-p2[c])
    return (2*t3-3*t2+1)*v+(t3-2*t2+t)*m1+(3*t2-2*t3)*p2[c]+(t3-t2)*m2
  })
}
/** Samples k steps per span. Each key is reproduced at every level of detail. */
export const spline=(keys,k)=>Array.from({length:(keys.length-1)*k+1},(_,j)=>j%k?splineAt(keys,j/k):keys[j/k].slice())

/** Unit superellipse, exact on the four axes for a count divisible by four. */
export function squircle(a,p) {
  const c=Math.cos(a),s=Math.sin(a)
  return [Math.sign(c)*Math.abs(c)**(2/p),Math.sign(s)*Math.abs(s)**(2/p)]
}

/**
 * Closed skin over prepared section rows. capStart and capEnd close an end on
 * its centre, or on a given point. hard repeats the edge row for a crisp arris.
 */
export function skin(b,id,slot,rows,o={}) {
  rows=rows.slice()
  const n=rows[0].length
  const centre=row=>row.reduce((s,p)=>[s[0]+p[0]/n,s[1]+p[1]/n,s[2]+p[2]/n],[0,0,0])
  for (const [flag,start] of [[o.capStart,true],[o.capEnd,false]]) {
    if (!flag) continue
    const edge=start?rows[0]:rows.at(-1),c=Array.isArray(flag)?flag:centre(edge)
    const cap=edge.map(()=>c),extra=o.hard?[edge.map(p=>p.slice()),cap]:[cap]
    if (start) rows.unshift(...extra.reverse())
    else rows.push(...extra)
  }
  b.add(id,slot,profileGrid(rows,o.flip??true,true),o)
}

/** Skin of n points per ring. at(ring,angle,i,j) returns a local point. */
export function loft(b,id,slot,rings,n,at,o={}) {
  skin(b,id,slot,rings.map((ring,j)=>Array.from({length:n},(_,i)=>at(ring,tau*i/n,i,j))),o)
}

/** Open grid. `out` names the side the faces must look towards. */
export function sheet(b,id,slot,rows,o={}) {
  let flip=!!o.flip
  if (o.out) {
    const last=rows.at(-1),normal=cross(sub(last[1],last[0]),sub(last[0],rows[0][0]))
    flip=dot(normal,o.out)<0
  }
  b.add(id,slot,profileGrid(rows,flip,false),o)
}

/**
 * Irregular pebble inside the ellipsoid r around c. Poles stay exact, so an
 * untilted lump placed at c[1]=r[1] touches the ground at every level of
 * detail. facet breaks the surface into flat fractured faces. knob leaves one
 * knuckle standing, tilt rocks the long axis out of level, and pits presses
 * that many upper vertices in. Returns each pit with its four neighbours.
 */
export function lump(b,id,slot,c,r,o={}) {
  const seed=b.plan.seed,n=o.n??b.detail(12,8,6),m=o.m??b.detail(8,6,4)
  const yaw=o.yaw??sample(seed,id,'yaw')*tau,cs=Math.cos(yaw),sn=Math.sin(yaw)
  const tilt=o.tilt??0,ct=Math.cos(tilt),st=Math.sin(tilt)
  const ph=[0,1,2].map(k=>sample(seed,id,'phase',k)*tau),rough=o.rough??.12,curve=o.bend??0
  const knob=o.knob??0,ka=sample(seed,id,'knob')*tau,kv=Math.PI*(.3+.4*sample(seed,id,'knob.v'))
  const pits=Array.from({length:o.pits??0},(_,e)=>[Math.floor(sample(seed,id,'pit',e)*n),
    Math.min(m-1,Math.floor(m/2)+1+Math.floor(sample(seed,id,'pit.row',e)*(m/2-1)))])
  const rows=[]
  for (let j=0;j<=m;j++) {
    const v=Math.PI*j/m,s=Math.sin(v),row=[]
    for (let i=0;i<n;i++) {
      const a=tau*i/n
      const dent=o.facet?sample(seed,id,i,j):.5+.25*Math.sin(2*a+ph[0]+2*v)+.25*Math.sin(3*a-ph[1])*Math.cos(2*v+ph[2])
      let shrink=rough*dent
      if (knob) {
        const da=Math.atan2(Math.sin(a-ka),Math.cos(a-ka))*s
        shrink+=knob*(1-Math.exp(-(da*da+(v-kv)**2)/.5))
      }
      const press=pits.some(([pi,pj])=>pi===i&&pj===j)?.92:1,f=(1-shrink*s)*press
      const x=r[0]*s*Math.cos(a)*f,y=-r[1]*Math.cos(v)*press
      const z=r[2]*s*Math.sin(a)*f+curve*r[2]*((x/r[0])**2-.4)*s
      const xt=x*ct-y*st
      row.push([c[0]+xt*cs+z*sn,c[1]+x*st+y*ct,c[2]-xt*sn+z*cs])
    }
    rows.push(row)
  }
  let geometry=profileGrid(rows,true,true)
  if (o.facet) {
    const smooth=geometry
    geometry=smooth.toNonIndexed()
    geometry.computeVertexNormals()
    smooth.dispose()
  }
  b.add(id,slot,geometry,o)
  return pits.map(([i,j])=>({at:rows[j][i],around:[rows[j][(i+1)%n],rows[j+1][i],rows[j][(i+n-1)%n],rows[j-1][i]]}))
}

/** Small fan lining a pressed vertex of a lump, such as the eye of a tuber. */
export function pit(b,id,slot,{at,around},out,o={}) {
  const lift=mul(unit(out),.0004),reach=o.reach??.22
  const centre=at.map((v,c)=>v+lift[c]*.6),rim=around.map(q=>at.map((v,c)=>lerp(v,q[c],reach)+lift[c]))
  const flip=dot(cross(sub(rim[1],centre),sub(rim[0],centre)),out)<0
  b.add(id,slot,profileGrid([rim.map(()=>centre),rim],flip,true),o)
}

/** Closed tube through fn(angle), for hoops, stripes and ties. */
export function loop(b,id,slot,fn,count,r,o={}) {
  b.tube(id,slot,Array.from({length:count},(_,i)=>fn(tau*i/count)),r,{closed:true,steps:count,...o})
}

/**
 * Round cord swept exactly through its points. No spline is fitted, so a taut
 * run never bows off its seat and a closed loop keeps its corners.
 */
export function cord(b,id,slot,path,r,o={}) {
  const sides=o.sides??b.detail(6,5,4),closed=!!o.closed,n=path.length
  const pts=closed?[...path,path[0]]:path
  const tangent=i=>unit(sub(pts[i+1]??(closed?path[1]:pts[i]),pts[i-1]??(closed?path[n-1]:pts[i])))
  let t=tangent(0),u=unit(cross(t,Math.abs(t[1])<.9?[0,1,0]:[1,0,0]))
  const rows=pts.map((p,i)=>{
    t=tangent(i)
    u=unit(sub(u,mul(t,dot(u,t))))
    const w=cross(t,u)
    return Array.from({length:sides},(_,k)=>{
      const a=tau*k/sides,ca=r*Math.cos(a),sa=r*Math.sin(a)
      return [p[0]+ca*u[0]+sa*w[0],p[1]+ca*u[1]+sa*w[1],p[2]+ca*u[2]+sa*w[2]]
    })
  })
  skin(b,id,slot,rows,{capStart:!closed,capEnd:!closed,...o,flip:false})
}

/** Convex outline of [x,z] points, turning from the x axis towards the z axis. */
export function hull(points) {
  const sorted=points.slice().sort((p,q)=>p[0]-q[0]||p[1]-q[1])
  const turn=(o,p,q)=>(p[0]-o[0])*(q[1]-o[1])-(p[1]-o[1])*(q[0]-o[0])
  const half=list=>{
    const chain=[]
    for (const p of list) {
      while (chain.length>1&&turn(chain.at(-2),chain.at(-1),p)<=0) chain.pop()
      chain.push(p)
    }
    chain.pop()
    return chain
  }
  const lower=half(sorted)
  return [...lower,...half(sorted.reverse())]
}

/** Distance from the origin to a convex outline along the unit direction [x,z]. */
export function reachOf(outline,[dx,dz]) {
  let best=0
  outline.forEach((p,i)=>{
    const q=outline[(i+1)%outline.length],cp=dx*p[1]-dz*p[0],cq=dx*q[1]-dz*q[0]
    if (cp===cq||cp*cq>0) return
    const s=cp/(cp-cq),reach=dx*(p[0]+s*(q[0]-p[0]))+dz*(p[1]+s*(q[1]-p[1]))
    if (reach>best) best=reach
  })
  return best
}
