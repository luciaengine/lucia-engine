import { profileGrid } from '../geometry.js'
import { add, sub, mul, cross, unit } from '../math.js'

// Shared joinery for the pruning kit. Every tool is authored lying flat:
// X across, Z along the tool with the grip towards +Z, Y through its thickness.
export const tau=Math.PI*2
export const sat=x=>Math.max(0,Math.min(1,x))
export const smooth=(a,b,x)=>{
  const t=sat((x-a)/(b-a))
  return t*t*(3-2*t)
}
export const bump=(x,at,width)=>Math.exp(-(((x-at)/width)**2))
export const steel={forged:0x4f514b,ground:0x8b8e87,bright:0xb9bab0,plated:0x9a9c92,dark:0x3b3d39}
export const brass=0xb08d4c
// One timber per tool, as a village cutler and handle turner would stock them.
export const woods={beech:0xc49a63,ash:0xd3b582,walnut:0x6f4b30,cherry:0x96593a,plum:0x7c4638,hornbeam:0xd8c198,
  oak:0xa98454,elm:0x9a7446,robinia:0xb59b52,birch:0xe2d2a8,pear:0xb87f5c,maple:0xdbc59a,hickory:0xc8a574}

// Closed solid through oval stations [x,y,z,across,through]. The lowest
// vertex of every ring sits exactly below its station at each detail level.
export function loft(b,id,slot,stations,o={}) {
  const n=o.sides??b.detail(16,12,8),e=2/(o.square??2),last=stations.length-1
  const at=i=>stations[i].slice(0,3)
  const rows=stations.map((s,i)=>{
    const t=unit(sub(at(Math.min(last,i+1)),at(Math.max(0,i-1))))
    const side=unit([t[2],0,-t[0]]),up=t[1]?cross(t,side):[0,1,0]
    return Array.from({length:n},(_,k)=>{
      const cs=Math.cos(tau*k/n),sn=Math.sin(tau*k/n)
      const u=Math.sign(cs)*Math.abs(cs)**e*s[3],v=Math.sign(sn)*Math.abs(sn)**e*(s[4]??s[3])
      return [s[0]+side[0]*u+up[0]*v,s[1]+side[1]*u+up[1]*v,s[2]+side[2]*u+up[2]*v]
    })
  })
  const g=profileGrid([rows[0].map(()=>at(0)),...rows,rows[last].map(()=>at(last))])
  if (slot==='wood') {
    // Grain follows the length of a handle.
    const uv=g.attributes.uv
    for (let i=0;i<uv.count;i++) uv.setXY(i,uv.getY(i),uv.getX(i))
  }
  b.add(id,slot,g,o)
}

// Ground blade between a spine and an edge. Stations are
// [spineX,spineZ,edgeX,edgeZ,thickness,bow]. Section points are
// [across 0..1, through -.5 to .5], listed from the upper spine corner over the
// edge back to the lower spine corner. Doubled corners keep every facet crisp.
export function blade(b,id,slot,stations,section,o={}) {
  const fwd=o.forward??[0,-1]
  const rows=stations.map(([sx,sz,ex,ez,t=o.thick,bow=0])=>section.flatMap(([w,h])=>{
    const k=bow*4*w*(1-w)
    const p=[sx+(ex-sx)*w+fwd[0]*k,o.y+h*t,sz+(ez-sz)*w+fwd[1]*k]
    return [p,p]
  }))
  const mid=row=>row.reduce((s,p)=>add(s,mul(p,1/row.length)),[0,0,0])
  const a=mid(rows[0]),z=mid(rows.at(-1)),first=stations[0]
  const flip=-(z[2]-a[2])*(first[2]-first[0])+(z[0]-a[0])*(first[3]-first[1])<0
  // At zero thickness the two sides already meet. A cap over a bowed
  // edge folds back on itself and draws the same triangles twice.
  if ((first[4]??o.thick)>0) rows.unshift(rows[0].map(()=>a))
  if ((stations.at(-1)[4]??o.thick)>0) rows.push(rows.at(-1).map(()=>z))
  b.add(id,slot,profileGrid(rows,flip),o)
}
export const grind={
  chisel:f=>[[0,.5],[f,.5],[1,-.5],[0,-.5]],
  under:f=>[[0,.5],[1,.5],[f,-.5],[0,-.5]],
  vee:f=>[[0,.5],[f,.5],[1,0],[f,-.5],[0,-.5]],
  blunt:f=>[[0,.5],[f,.5],[1,.16],[1,-.16],[f,-.5],[0,-.5]],
  slab:[[0,.5],[.25,.5],[.5,.5],[.75,.5],[1,.5],[1,-.5],[.75,-.5],[.5,-.5],[.25,-.5],[0,-.5]]
}

// Plate lying flat between two heights. Outline points are [x,z].
export function flat(b,id,slot,outline,y0,y1,o={}) {
  b.plate(id,slot,outline,y1-y0,{...o,rot:[Math.PI/2,0,0],at:[0,(y0+y1)/2,0]})
}

// Outline of a strap of given half width around a centre line, optionally
// closed by a half-round tail.
export function ribbon(path,half,cap=0) {
  const n=path.length,left=[],right=[],w=i=>typeof half==='number'?half:half[i]
  for (let i=0;i<n;i++) {
    const a=path[Math.max(0,i-1)],c=path[Math.min(n-1,i+1)]
    const d=Math.hypot(c[0]-a[0],c[1]-a[1]),tx=(c[0]-a[0])/d,tz=(c[1]-a[1])/d
    left.push([path[i][0]-tz*w(i),path[i][1]+tx*w(i)])
    right.push([path[i][0]+tz*w(i),path[i][1]-tx*w(i)])
  }
  const end=[]
  if (cap) {
    const p=path[n-1],a=path[n-2],d=Math.hypot(p[0]-a[0],p[1]-a[1]),tx=(p[0]-a[0])/d,tz=(p[1]-a[1])/d
    for (let k=1;k<cap;k++) {
      const t=Math.PI*k/cap,cs=Math.cos(t),sn=Math.sin(t)
      end.push([p[0]+w(n-1)*(-tz*cs+tx*sn),p[1]+w(n-1)*(tx*cs+tz*sn)])
    }
  }
  return [...left,...end,...right.reverse()]
}

// Part of a polygon on one side of the line z = level.
export function clip(poly,level,sign=1) {
  const out=[]
  poly.forEach((p,i)=>{
    const q=poly[(i+1)%poly.length],a=sign*(p[1]-level),c=sign*(q[1]-level)
    if (a>=0) out.push(p)
    if ((a>=0)!==(c>=0)) out.push([p[0]+(q[0]-p[0])*a/(a-c),level])
  })
  return out
}

// Saw teeth over a base line. Each tip leans by rake towards the next point.
export function serrate(points,depth,side=1,rake=.5) {
  const out=[]
  for (let i=0;i<points.length-1;i++) {
    const [ax,az]=points[i],[bx,bz]=points[i+1],d=Math.hypot(bx-ax,bz-az)
    out.push(points[i],[ax+(bx-ax)*rake-side*(bz-az)/d*depth,az+(bz-az)*rake+side*(bx-ax)/d*depth])
  }
  out.push(points.at(-1))
  return out
}

// Through bolt on a vertical axis: hex nut below, shank, washer and domed head.
// One corner of the nut points towards -Z at every detail level.
export function bolt(b,id,[x,z],y0,y1,r,o={}) {
  const metal={color:o.color??steel.plated,wear:.46,dirt:.24}
  const top=y1-r*.95,low=o.nut===false?y0:y0+r*1.1
  if (o.nut!==false) b.rod(id+'.nut','steel',[x,y0,z],[x,low,z],r*1.75,{...metal,n:6})
  b.rod(id+'.shank','steel',[x,low,z],[x,top,z],r,{...metal,n:b.detail(12,8,6)})
  b.lathe(id+'.head','steel',[[0,0],[r*1.7,0],[r*1.7,r*.3],[r*1.05,r*.8],[0,r*.95]],
    {...metal,at:[x,top,z],n:b.detail(16,10,6),wear:.62})
  if (!b.far) b.ring(id+'.washer','zinc',[x,top-r*.14,z],r*1.9,r*.2,
    {n:b.detail(20,12,8),sides:4,color:0xa9a99c,wear:.4})
}

// Flush pin or rivet through a stack of layers.
export function pin(b,id,slot,[x,z],y0,y1,r,o={}) {
  b.rod(id,slot,[x,y0,z],[x,y1,z],r,{n:b.detail(12,8,6),wear:.5,...o})
}

// Turned handle around a straight centre line from a to b ([x,y,z]).
// Stations are [fraction along, radius].
export function turned(b,id,slot,a,z,stations,o={}) {
  loft(b,id,slot,stations.map(([t,r])=>[...add(a,mul(sub(z,a),t)),r,r]),o)
}
