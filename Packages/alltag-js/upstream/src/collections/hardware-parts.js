import { profileGrid } from '../geometry.js'
import { add, sub, mul, cross, dot } from '../math.js'

export const clip=x=>Math.max(0,Math.min(1,x))
export const bump=(x,c,w)=>Math.exp(-(((x-c)/w)**2))
export const smooth=(a,b,x)=>{
  const t=clip((x-a)/(b-a))
  return t*t*(3-2*t)
}

const centre=ring=>mul(ring.reduce(add),1/ring.length)
const facing=ring=>ring.reduce((n,p,i)=>add(n,cross(p,ring[(i+1)%ring.length])),[0,0,0])

// Capped skin through closed rings of equal count. The winding is read from
// the rings, so a mirrored half stays outward facing. Repeat a ring for a
// crisp shoulder. Both end rings are doubled to keep the caps flat.
export function loft(b,id,slot,rings,o={}) {
  let turn=0
  for (let j=1;j<rings.length;j++) turn+=dot(facing(rings[j]),sub(centre(rings[j]),centre(rings[j-1])))
  const cap=ring=>Array(ring.length).fill(centre(ring))
  const rows=[cap(rings[0]),rings[0],...rings,rings.at(-1),cap(rings.at(-1))]
  const g=profileGrid(rows,turn<0,true)
  if (o.grain) {
    // Run the timber figure along the length of the piece.
    const uv=g.attributes.uv
    for (let i=0;i<uv.count;i++) uv.setXY(i,uv.getY(i),uv.getX(i))
  }
  b.add(id,slot,g,o)
}

// Rounded rectangle, anticlockwise from the lower +u corner. Each corner has
// k segments, so the four flats keep their exact extent at every level.
export function slab(a,h,r,k) {
  r=Math.min(r,a,h)
  const ring=[]
  for (const [u,v,start] of [[a-r,r-h,-.5],[a-r,h-r,0],[r-a,h-r,.5],[r-a,r-h,1]]) {
    for (let i=0;i<=k;i++) {
      const t=(start+i/(2*k))*Math.PI
      ring.push([u+r*Math.cos(t),v+r*Math.sin(t)])
    }
  }
  return ring
}

// Ellipse with vertices on all four extremes for any multiple of four.
export function oval(a,h,n) {
  return Array.from({length:n},(_,i)=>{
    const t=(i/n-.25)*Math.PI*2
    return [a*Math.cos(t),h*Math.sin(t)]
  })
}

// Section swept along a path in the XZ plane, standing along Y. A station is
// [x, z, half width, half height, corner radius, centre y]. The width runs
// along (-tz, tx) of the travel direction, which may be fixed with o.dir.
export function sweep(b,id,slot,stations,o={}) {
  const k=o.k??b.detail(3,2,1)
  let last=o.dir??[0,1]
  const rings=stations.map(([x,z,a,h,r=Math.min(a,h)*.3,y=0],i)=>{
    let t=o.dir
    if (!t) {
      const p=stations[Math.min(stations.length-1,i+1)],q=stations[Math.max(0,i-1)]
      t=[p[0]-q[0],p[1]-q[1]]
      if (Math.hypot(t[0],t[1])<1e-9) t=last
    }
    last=t
    const d=Math.hypot(t[0],t[1]),ux=-t[1]/d,uz=t[0]/d
    const ring=o.ring?o.ring(a,h,k,r):o.round?oval(a,h,4*(k+1)):slab(a,h,r,k)
    return ring.map(([u,v])=>[x+ux*u,y+v,z+uz*u])
  })
  loft(b,id,slot,rings,o)
}

// Low riveted or peened head, flattened along its axis.
export function dome(b,id,slot,at,radius,height,axis,o={}) {
  b.ball(id,slot,at,[radius,height,radius],{axis,n:b.detail(12,8,6),wear:.4,...o})
}

// Points of a thread crest about an axis through c. u and v span the section.
export function helix(c,axis,u,v,radius,length,pitch,n=10) {
  const count=Math.max(2,Math.round(length/pitch*n))
  return Array.from({length:count+1},(_,i)=>{
    const t=length*i/count,a=Math.PI*2*t/pitch
    return add(add(c,mul(axis,t)),add(mul(u,radius*Math.cos(a)),mul(v,radius*Math.sin(a))))
  })
}
