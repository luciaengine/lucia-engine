import { BufferGeometry, Float32BufferAttribute, Matrix4, Quaternion, Euler, Vector3, LatheGeometry, Vector2 } from 'three'
import { Builder, profileGrid } from '../geometry.js'
import { clamp } from '../math.js'

export const smooth=(a,b,x)=>{
  const t=clamp((x-a)/(b-a))
  return t*t*(3-2*t)
}
const UP=new Vector3(0,1,0)

// Deferred builder. Every part is carried through the rest frame, then all
// parts drop together so the lowest vertex of this level sits on y = 0.
// Wear and dirt callbacks still receive design coordinates.
export function stage(b,frame) {
  const parts=[],m=new Matrix4().set(
    frame.x[0],frame.y[0],frame.z[0],frame.origin[0],
    frame.x[1],frame.y[1],frame.z[1],frame.origin[1],
    frame.x[2],frame.y[2],frame.z[2],frame.origin[2],0,0,0,1)
  const proxy=Object.create(b)
  proxy.add=function(id,slot,g,o={}) {
    const {scale,axis,rot,at,...rest}=o
    if (scale) g.scale(...scale)
    if (axis) g.applyQuaternion(new Quaternion().setFromUnitVectors(UP,new Vector3(...axis).normalize()))
    if (rot) g.applyQuaternion(new Quaternion().setFromEuler(new Euler(...rot)))
    if (at) g.translate(...at)
    g.applyMatrix4(m)
    parts.push([id,slot,g,{...rest,rig:o.rig??this.rig}])
  }
  proxy.flush=()=>{
    let low=Infinity
    for (const [,,g] of parts) {
      const p=g.attributes.position
      for (let i=0;i<p.count;i++) low=Math.min(low,p.getY(i))
    }
    const inv=m.clone().invert(),v=new Vector3()
    const back=f=>typeof f!=='function'?f:(x,y,z,ny)=>{
      v.set(x,y+low,z).applyMatrix4(inv)
      return f(v.x,v.y,v.z,ny)
    }
    for (const [id,slot,g,o] of parts) {
      g.translate(0,-low,0)
      Builder.prototype.add.call(b,id,slot,g,{...o,wear:back(o.wear),dirt:back(o.dirt)})
    }
    parts.length=0
  }
  return proxy
}

// Rounded rectangle outline, counter-clockwise.
export function roundRect(w,h,r,n=3,cx=0,cy=0) {
  const out=[],k=Math.max(1,n)
  for (const [sx,sy,a0] of [[1,-1,-Math.PI/2],[1,1,0],[-1,1,Math.PI/2],[-1,-1,Math.PI]]) {
    for (let i=0;i<=k;i++) {
      const a=a0+i/k*Math.PI/2
      out.push([cx+sx*(w/2-r)+r*Math.cos(a),cy+sy*(h/2-r)+r*Math.sin(a)])
    }
  }
  return out
}

// Ruled scale as raised ink slabs. at: zero mark on the edge, along: reading
// direction, across: into the face, normal: out of the face. Coarser levels
// keep the 5 or 10 mm marks only.
export function ticks(b,id,{at,along,across,normal,length,skip=()=>false,scale=1,color=0x1e1c19}) {
  const step=b.detail(1,5,10),pos=[],nor=[],uv=[],w=.00028,h=.00012
  const A=new Vector3(...along),C=new Vector3(...across),N=new Vector3(...normal),O=new Vector3(...at)
  // Faces are wound for a right-handed along/across/normal set; flip otherwise.
  const flip=A.clone().cross(C).dot(N)<0
  const quad=(a,b2,c,d,n)=>{
    for (const p of flip?[a,c,b2,a,d,c]:[a,b2,c,a,c,d]) {pos.push(p.x,p.y,p.z);nor.push(n.x,n.y,n.z);uv.push(p.x/.64,p.z/.64)}
  }
  for (let mm=0;mm<=Math.round(length*1000);mm+=step) {
    const s=mm/1000
    if (skip(s)) continue
    const len=(mm%10===0?.0062:mm%5===0?.0045:.003)*scale
    const c=O.clone().addScaledVector(A,s)
    const p=[[-1,0],[1,0],[1,1],[-1,1]].map(([u,v])=>c.clone().addScaledVector(A,u*w/2).addScaledVector(C,v*len))
    const q=p.map(v=>v.clone().addScaledVector(N,h))
    quad(q[0],q[1],q[2],q[3],N)
    quad(p[0],p[1],q[1],q[0],C.clone().negate())
    quad(p[2],p[3],q[3],q[2],C)
    quad(p[1],p[2],q[2],q[1],A)
    quad(p[3],p[0],q[0],q[3],A.clone().negate())
  }
  const g=new BufferGeometry()
  g.setAttribute('position',new Float32BufferAttribute(pos,3))
  g.setAttribute('normal',new Float32BufferAttribute(nor,3))
  g.setAttribute('uv',new Float32BufferAttribute(uv,2))
  b.add(id,'paint',g,{color,wear:.05,offset:false})
}

// Bar of chamfered rectangular section swept along a path. side is the
// out-of-plane direction (width runs across it, height along it).
export function sweep(b,id,slot,path,w,h,o={}) {
  const side=new Vector3(...(o.side??[0,1,0])),c=b.far?0:Math.min(w,h)*.2
  const loop=c?[[-w/2+c,-h/2],[w/2-c,-h/2],[w/2,-h/2+c],[w/2,h/2-c],[w/2-c,h/2],[-w/2+c,h/2],[-w/2,h/2-c],[-w/2,-h/2+c]]
    :[[-w/2,-h/2],[w/2,-h/2],[w/2,h/2],[-w/2,h/2]]
  const pts=path.map(p=>new Vector3(...p)),rows=[]
  for (let i=0;i<pts.length;i++) {
    const t=pts[Math.min(i+1,pts.length-1)].clone().sub(pts[Math.max(i-1,0)]).normalize()
    const u=side.clone().cross(t).normalize()
    rows.push(loop.map(([a,v])=>pts[i].clone().addScaledVector(u,a).addScaledVector(side,v).toArray()))
  }
  b.add(id,slot,profileGrid(rows,false,true),o)
}

// Closed sections lofted along a run; each section counter-clockwise
// when viewed against the direction of travel.
export function loft(b,id,slot,sections,o={}) {
  b.add(id,slot,profileGrid(sections,false,true),o)
}

// Turned handle with n flat facets, one facet resting downward.
export function facets(b,id,slot,profile,n,o={}) {
  const g=new LatheGeometry(profile.map(p=>new Vector2(...p)),n).toNonIndexed()
  g.computeVertexNormals()
  b.add(id,slot,g,{...o,rot:[0,0,Math.PI/n]})
}

// Blade outline with a straight back and teeth on the lower edge (local y = 0).
export function toothed(length,width,pitch,depth) {
  if (!pitch) return [[-length/2,0],[length/2,0],[length/2,width],[-length/2,width]]
  const n=Math.floor(length/pitch),x0=-n*pitch/2,out=[[-length/2,depth]]
  for (let i=0;i<n;i++) out.push([x0+i*pitch,depth],[x0+(i+.7)*pitch,0])
  out.push([x0+n*pitch,depth],[length/2,depth],[length/2,width],[-length/2,width])
  return out
}
