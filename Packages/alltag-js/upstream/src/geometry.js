import {Vector3, BufferGeometry, Float32BufferAttribute, Uint8BufferAttribute, BoxGeometry, Color, CylinderGeometry,
  LatheGeometry, Vector2, Quaternion, Euler, SphereGeometry, TubeGeometry, CatmullRomCurve3,
  Shape, Path, ExtrudeGeometry, TorusGeometry} from 'three'
import { RoundedBoxGeometry } from 'three/addons/geometries/RoundedBoxGeometry.js'
import { add,mul,sub,clamp,sample,unit } from './math.js'
import { finishes, tint } from './materials.js'

const V = p=>new Vector3(...p), up = new Vector3(0,1,0)
const tau = Math.PI*2
export const paintOf=plan=>finishes[plan.style.finish]??plan.style.finish
export const signs = [-1,1]
export function circle(r,n=32,x=0,y=0) {
  return Array.from({length:n},(_,i)=>[x+r*Math.cos(i*tau/n),y+r*Math.sin(i*tau/n)])
}
export function slot(w,h,x=0,y=0,n=8) {
  const d=(w-h)*.5
  return Array.from({length:2*n+2},(_,i)=>{
    const a=i<=n?i*Math.PI/n-Math.PI/2:(i-n-1)*Math.PI/n+Math.PI/2
    return [x+(i<=n?d:-d)+h*.5*Math.cos(a),y+h*.5*Math.sin(a)]
  })
}
export function profileGrid(rows,flip=false,closed=true) {
  const positions=[],indices=[],uv=[],n=rows[0].length, stride=closed?n+1:n
  const vs=Array(stride).fill(0)
  for (let j=0;j<rows.length;j++) {
    let u=0
    for (let i=0;i<stride;i++) {
      const p=rows[j][i%n]
      positions.push(...p)
      if (i) u+=Math.hypot(...sub(p,rows[j][(i-1)%n]))
      if (j) vs[i]+=Math.hypot(...sub(p,rows[j-1][i%n]))
      uv.push(u/.64,vs[i]/.64)
      const k=j*stride+i
      if (j&&i) {
        const a=k-1-stride,b=k-stride,c=k,d=k-1
        if (flip) indices.push(a,d,b,b,d,c)
        else indices.push(a,b,d,b,c,d)
      }
    }
  }
  const geo=new BufferGeometry()
  geo.setAttribute('position',new Float32BufferAttribute(positions,3))
  geo.setAttribute('uv',new Float32BufferAttribute(uv,2))
  geo.setIndex(indices)
  geo.computeVertexNormals()
  if (closed) {
    const attr=geo.attributes.normal
    for (let i=0;i<rows.length;i++) {
      const a=i*stride,b=a+n
      const v=new Vector3().fromBufferAttribute(attr,a).add(new Vector3().fromBufferAttribute(attr,b)).normalize()
      attr.setXYZ(a,v.x,v.y,v.z)
      attr.setXYZ(b,v.x,v.y,v.z)
    }
  }
  return geo
}

// Emit straight runs with circular bends. Tubular rails keep their section
// through the bend and never acquire spline overshoot at a foot or elbow.
export function bend(points,radius,steps=5) {
  const path=[points[0]]
  for (let i=1;i<points.length-1;i++) {
    const p=points[i],a=sub(points[i-1],p),b=sub(points[i+1],p)
    const r=Math.min(radius,Math.hypot(...a)*.47,Math.hypot(...b)*.47)
    const start=add(p,mul(unit(a),r)),end=add(p,mul(unit(b),r))
    for (let j=0;j<=steps;j++) {
      const t=j/steps
      path.push(add(add(mul(start,(1-t)**2),mul(end,t*t)),mul(p,2*(1-t)*t)))
    }
  }
  path.push(points.at(-1))
  return path
}

function orient(g,{at,rot,axis,scale}) {
  if (scale) g.scale(...scale)
  if (axis) g.applyQuaternion(new Quaternion().setFromUnitVectors(up,V(axis).normalize()))
  if (rot) g.applyQuaternion(new Quaternion().setFromEuler(new Euler(...rot)))
  if (at) g.translate(...at)
}
function projectBox(g,dimensions) {
  const {position:p,normal:n,uv}=g.attributes
  const along=dimensions.indexOf(Math.max(...dimensions))
  for (let i=0;i<p.count;i++) {
    const normal=[Math.abs(n.getX(i)),Math.abs(n.getY(i)),Math.abs(n.getZ(i))]
    const face=normal.indexOf(Math.max(...normal))
    const u=face===along?(face+1)%3:along
    uv.setXY(i,p.getComponent(i,u)/.64,p.getComponent(i,3-u-face)/.64)
  }
}
function uvScale(g,u,v,swap=false) {
  const a=g.attributes.uv
  for (let i=0;i<a.count;i++) {
    const s=a.getX(i)*u/.64,t=a.getY(i)*v/.64
    a.setXY(i,swap?t:s,swap?s:t)
  }
}

// The builder is transient. A material/rig pair owns one final indexed buffer.
// Range names survive batching for picking, inspection and host decals.
export class Builder {
  constructor(plan,lod,debug) {
    this.plan=plan
    this.lod=lod
    this.near=lod==='near'
    this.far=lod==='far'
    this.rig='fixed'
    this.batches=new Map()
    this.bindings=new Map()
    this.parts=[]
    this.names=new Map()
    this.debug=debug
  }
  detail(a,b,c){return this.near?a:this.far?c:b}
  add(id,slot,geo,options={}) {
    const {rig=this.rig,color=tint[slot],wear=0,dirt=0,shade,offset=true}=options
    orient(geo,options)
    const serial=this.names.get(id)??0
    this.names.set(id,serial+1)
    if (serial) id+='#'+serial
    const key=rig+'/'+slot
    if (!this.batches.has(key)) this.batches.set(key,{rig,slot,p:[],n:[],uv:[],rgb:[],mask:[],tints:[],i:[]})
    const dest=this.batches.get(key), {position:p,normal:n,uv,color:own}=geo.attributes
    const base=dest.p.length/3,first=dest.i.length
    const baseColor=new Color(color)
    const byte=v=>Math.round(255*clamp(v))
    let {r,g,b}=baseColor
    const u=offset?sample(this.plan.seed,id,'u'):0,v=offset?sample(this.plan.seed,id,'v'):0
    const age=this.plan.style.wear
    const min=[Infinity,Infinity,Infinity],max=[-Infinity,-Infinity,-Infinity]
    for (let i=0;i<p.count;i++) {
      const x=p.getX(i),y=p.getY(i),z=p.getZ(i),ny=n.getY(i)
      min[0]=Math.min(min[0],x); min[1]=Math.min(min[1],y); min[2]=Math.min(min[2],z)
      max[0]=Math.max(max[0],x); max[1]=Math.max(max[1],y); max[2]=Math.max(max[2],z)
      const abrasion=clamp((typeof wear==='function'?wear(x,y,z,ny):wear)*age)
      const grime=clamp((typeof dirt==='function'?dirt(x,y,z,ny):dirt)*age)
      const exposure=clamp(.24+.76*ny)
      const intensity=(shade?shade(x,y,z,ny):1)*(1-.55*grime)
      const k=abrasion*.34
      // A geometry may bring linear vertex colours in place of one part tint.
      if (own) {r=own.getX(i);g=own.getY(i);b=own.getZ(i)}
      if (this.debug==='wear') dest.rgb.push(abrasion,grime,exposure)
      else dest.rgb.push((r*(1-k)+.36*k)*intensity,(g*(1-k)+.29*k)*intensity,(b*(1-k)+.22*k)*intensity)
      dest.mask.push(abrasion,grime,exposure)
      dest.tints.push(byte(r),byte(g),byte(b),255)
      dest.uv.push((uv?.getX(i)??x)+u,(uv?.getY(i)??z)+v)
      dest.p.push(x,y,z)
      dest.n.push(n.getX(i),ny,n.getZ(i))
    }
    const idx=geo.index?.array
    for (let i=0;i<(idx?.length??p.count);i+=3) {
      const a=idx?idx[i]:i,b=idx?idx[i+1]:i+1,c=idx?idx[i+2]:i+2
      const abx=p.getX(b)-p.getX(a),aby=p.getY(b)-p.getY(a),abz=p.getZ(b)-p.getZ(a)
      const acx=p.getX(c)-p.getX(a),acy=p.getY(c)-p.getY(a),acz=p.getZ(c)-p.getZ(a)
      const area2=(aby*acz-abz*acy)**2+(abz*acx-abx*acz)**2+(abx*acy-aby*acx)**2
      if (area2>1e-23) dest.i.push(a+base,b+base,c+base)
    }
    this.parts.push({id,rig,slot,first,count:dest.i.length-first,min,max})
    geo.dispose()
  }
  box(id,slot,at,size,o={}) {
    const radius=this.near?(o.radius??.002):0
    const g=radius>0?new RoundedBoxGeometry(...size,1,Math.min(radius,.46*Math.min(...size))):new BoxGeometry(...size)
    projectBox(g,size)
    this.add(id,slot,g,{...o,at})
  }
  rod(id,slot,a,b,r,o={}) {
    const d=sub(b,a),h=Math.hypot(...d)
    if (!h) throw new RangeError('Zero length '+id)
    const n=o.n??this.detail(18,10,6)
    const g=new CylinderGeometry(o.end??r,r,h,n,1,!!o.open)
    uvScale(g,tau*r,h,true)
    this.add(id,slot,g,{...o,axis:d,at:mul(add(a,b),.5)})
  }
  ball(id,slot,at,r,o={}) {
    const s=typeof r==='number'?[r,r,r]:r
    const n=o.n??this.detail(16,10,7)
    const g=new SphereGeometry(1,n,Math.max(4,Math.floor(n/2)))
    uvScale(g,tau*s[0],Math.PI*s[1])
    this.add(id,slot,g,{...o,at,scale:s})
  }
  lathe(id,slot,profile,o={}) {
    const g=new LatheGeometry(profile.map(p=>new Vector2(...p)),o.n??this.detail(56,28,12))
    // LatheGeometry distributes V by vertex number. Physical arc length
    // keeps seams, long runs and tiny rolled edges at the same texel scale.
    const distances=[0],uv=g.attributes.uv
    for(let i=1;i<profile.length;i++) distances.push(distances.at(-1)+
      Math.hypot(profile[i][0]-profile[i-1][0],profile[i][1]-profile[i-1][1]))
    const around=tau*Math.max(...profile.map(p=>p[0]))/.64
    for(let i=0;i<uv.count;i++){
      if(o.projectFace) {
        const p=g.attributes.position
        uv.setXY(i,p.getX(i)/.64,p.getZ(i)/.64)
        continue
      }
      const u=uv.getX(i)*(around>.76?Math.round(around):around)
      const v=distances[i%profile.length]/.64
      if(slot==='wood')uv.setXY(i,v,u)
      else uv.setXY(i,u,v)
    }
    this.add(id,slot,g,o)
  }
  ring(id,slot,at,r,t,o={}) {
    const g=new TorusGeometry(r,t,o.sides??this.detail(8,5,4),o.n??this.detail(48,24,12))
    uvScale(g,tau*r,tau*t)
    g.rotateX(-Math.PI/2)
    this.add(id,slot,g,{...o,at})
  }
  tube(id,slot,path,r,o={}) {
    const curve=new CatmullRomCurve3(path.map(V),!!o.closed,'centripetal')
    const g=new TubeGeometry(curve,o.steps??Math.max(6,(path.length-1)*this.detail(4,2,1)),r,o.sides??this.detail(12,8,5),!!o.closed)
    uvScale(g,curve.getLength(),r*tau)
    this.add(id,slot,g,o)
  }
  plate(id,slot,outline,depth,o={}) {
    const shape=new Shape(outline.map(p=>new Vector2(...p)))
    for (const hole of o.holes??[]) shape.holes.push(new Path(hole.map(p=>new Vector2(...p))))
    const bevel=this.near?Math.min(o.bevel??.0008,depth*.23):0
    const g=new ExtrudeGeometry(shape,{depth:depth-2*bevel,bevelEnabled:bevel>0,bevelSegments:1,
      bevelSize:bevel,bevelThickness:bevel,steps:1,curveSegments:4})
    g.translate(0,0,-depth*.5+bevel)
    if (o.warp) {
      const p=g.attributes.position
      for (let i=0;i<p.count;i++) p.setXYZ(i,...o.warp(p.getX(i),p.getY(i),p.getZ(i)))
      g.computeVertexNormals()
    }
    uvScale(g,1,1)
    this.add(id,slot,g,o)
  }
  compile() {
    return Array.from(this.batches.values(),b=>{
      const g=new BufferGeometry()
      for (const [name,data,size] of [['position',b.p,3],['normal',b.n,3],['uv',b.uv,2],['color',b.rgb,3],['wear',b.mask,3]]) g.setAttribute(name,new Float32BufferAttribute(data,size))
      // Linear base tint before AO, ageing or diagnostic colour. Four bytes
      // keep the attribute aligned on both WebGL and WebGPU.
      g.setAttribute('tint',new Uint8BufferAttribute(b.tints,4,true))
      g.setIndex(b.i)
      g.computeBoundingBox()
      g.computeBoundingSphere()
      return {rig:b.rig,slot:b.slot,geometry:g}
    })
  }
}
