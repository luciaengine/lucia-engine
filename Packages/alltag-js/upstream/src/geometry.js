import {Vector3, BufferGeometry, Float32BufferAttribute, Uint8BufferAttribute, BoxGeometry, Color, CylinderGeometry,
  LatheGeometry, Vector2, Quaternion, Euler, SphereGeometry, TubeGeometry, CatmullRomCurve3,
  Shape, ShapeUtils, Path, ExtrudeGeometry, TorusGeometry} from 'three'
import { RoundedBoxGeometry } from 'three/addons/geometries/RoundedBoxGeometry.js'
import { add,mul,sub,clamp,cross,dot,sample,unit } from './math.js'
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

// Keep the order of the outline. Three returns counterclockwise triangles.
export function capTriangles(points) {
  const contour=points.map(([x,y])=>new Vector2(x,y))
  const clockwise=ShapeUtils.isClockWise(contour)
  const triangles=ShapeUtils.triangulateShape(contour,[])
  if (clockwise) for (const t of triangles) t.reverse()
  return triangles
}

// A fan can cross itself on a grooved or concave end. Replace it only
// when the centre lies outside an edge of the flat section.
function flatCap(pole,ring) {
  const centre=pole[0]
  if (!pole.every(v=>v[0]===centre[0]&&v[1]===centre[1]&&v[2]===centre[2])) return
  for (let k=0;k<3;k++) {
    if (!ring.every(v=>Math.abs(v[k]-centre[k])<1e-9)) continue
    const x=(k+1)%3,y=(k+2)%3
    let sign=0
    for (let i=0;i<ring.length;i++) {
      const a=ring[i],b=ring[(i+1)%ring.length]
      const d=(a[x]-centre[x])*(b[y]-centre[y])-(a[y]-centre[y])*(b[x]-centre[x])
      if (Math.abs(d)<1e-12) continue
      if (d*sign<0) return capTriangles(ring.map(v=>[v[x],v[y]]))
      sign=Math.sign(d)
    }
  }
}

export function profileGrid(rows,flip=false,closed=true) {
  const positions=[],indices=[],uv=[],n=rows[0].length, stride=closed?n+1:n
  const start=closed&&flatCap(rows[0],rows[1])
  const end=closed&&flatCap(rows.at(-1),rows.at(-2))
  const vs=Array(stride).fill(0)
  for (let j=0;j<rows.length;j++) {
    const cap=(j===1&&start)||(j===rows.length-1&&end)
    if (cap) {
      const offset=(j===1?1:j-1)*stride
      for (const [a,b,c] of cap) {
        if (flip===(j===1)) indices.push(offset+a,offset+b,offset+c)
        else indices.push(offset+a,offset+c,offset+b)
      }
    }
    let u=0
    for (let i=0;i<stride;i++) {
      const p=rows[j][i%n]
      positions.push(...p)
      if (i) u+=Math.hypot(...sub(p,rows[j][(i-1)%n]))
      if (j) vs[i]+=Math.hypot(...sub(p,rows[j-1][i%n]))
      uv.push(u/.64,vs[i]/.64)
      const k=j*stride+i
      if (j&&i&&!cap) {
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

// Extruded plates are closed and not indexed. A mirroring warp turns them inside out.
function volume(p) {
  let sum=0
  for (let i=0;i<p.count;i+=3) {
    const [a,b,c]=[i,i+1,i+2].map(k=>[p.getX(k)-p.getX(0),p.getY(k)-p.getY(0),p.getZ(k)-p.getZ(0)])
    sum+=dot(a,cross(b,c))
  }
  return sum
}
function mirror(g) {
  for (const {array,itemSize,count} of Object.values(g.attributes)) for (let i=0;i<count;i+=3) for (let k=0;k<itemSize;k++) {
    const b=(i+1)*itemSize+k,c=(i+2)*itemSize+k,v=array[b];array[b]=array[c];array[c]=v
  }
}

// A smoothed normal can point through a sharp fold. Split just that
// corner so the neighbouring faces keep their normals and UVs.
function sharpCorner(batch,i,x,y,z,debug) {
  const {p,n,rgb,uv,mask,tints}=batch,j=3*i,k=p.length/3
  const length=Math.sqrt(x*x+y*y+z*z),exposure=clamp(.24+.76*y/length)
  p.push(p[j],p[j+1],p[j+2])
  n.push(x/length,y/length,z/length)
  rgb.push(rgb[j],rgb[j+1],debug==='wear'?exposure:rgb[j+2])
  mask.push(mask[j],mask[j+1],exposure)
  uv.push(uv[2*i],uv[2*i+1])
  tints.push(tints[4*i],tints[4*i+1],tints[4*i+2],tints[4*i+3])
  return k
}

function sameNormal(n,a,b) {
  return n.getX(a)===n.getX(b)&&n.getY(a)===n.getY(b)&&n.getZ(a)===n.getZ(b)
}

// A deformation can turn a shared normal through a crease. Project it
// back into the outward half-space. A correction at a shared corner may
// affect its neighbour, so repeat only while there are conflicts.
const origin=new Vector3(),edge=new Vector3(),face=new Vector3(),corner=new Vector3()
export function alignNormals(g,keepFacing) {
  const {position:p,normal:n}=g.attributes,ix=g.index.array
  const end=Math.min(ix.length,g.drawRange.start+g.drawRange.count)
  let flipped=false,adjusted=false
  for (let pass=0;pass<8;pass++) {
    let changed=false
    for (let i=g.drawRange.start;i<end;i+=3) {
      origin.fromBufferAttribute(p,ix[i])
      face.fromBufferAttribute(p,ix[i+1]).sub(origin)
        .cross(edge.fromBufferAttribute(p,ix[i+2]).sub(origin))
      for (let j=i;j<i+3;j++) {
        const k=ix[j],dot=corner.fromBufferAttribute(n,k).dot(face)
        if (dot>=0) continue
        // Flat strips can keep an authored normal as they change shape.
        if (keepFacing&&sameNormal(n,ix[i],ix[i+1])&&sameNormal(n,ix[i],ix[i+2])) {
          const second=ix[i+1]
          ix[i+1]=ix[i+2];ix[i+2]=second
          flipped=true
          break
        }
        // Move past the tangent so a nearby face can also stay outward.
        corner.addScaledVector(face,-1.65*dot/face.lengthSq()).normalize()
        n.setXYZ(k,corner.x,corner.y,corner.z)
        changed=adjusted=true
      }
    }
    if (!changed) break
  }
  if (flipped) g.index.needsUpdate=true
  if (keepFacing&&adjusted) n.needsUpdate=true
}

// On an inset, each corner shortens both adjacent edges by the bevel
// width times tan(turn / 2). Stop before the edge runs backwards.
function insetLimit(points,width) {
  const n=points.length
  const trim=points.map(([x,y],i)=>{
    const a=points[(i+n-1)%n],b=points[(i+1)%n]
    const ux=x-a[0],uy=y-a[1],vx=b[0]-x,vy=b[1]-y
    const d=Math.hypot(ux,uy)*Math.hypot(vx,vy)+ux*vx+uy*vy
    return d>0?Math.min(1,Math.abs(ux*vy-uy*vx)/d):1
  })
  for (let i=0;i<n;i++) {
    const j=(i+1)%n,a=points[i],b=points[j],loss=trim[i]+trim[j]
    if (loss>0) width=Math.min(width,.9*Math.hypot(b[0]-a[0],b[1]-a[1])/loss)
  }
  return width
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
    const {rig=this.rig,color=tint[slot],wear=0,dirt=0,shade,offset=true,uvRepeat=1}=options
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
      dest.uv.push((uv?.getX(i)??x)*uvRepeat+u,(uv?.getY(i)??z)*uvRepeat+v)
      dest.p.push(x,y,z)
      dest.n.push(n.getX(i),ny,n.getZ(i))
    }
    const idx=geo.index?.array
    for (let i=0;i<(idx?.length??p.count);i+=3) {
      const a=idx?idx[i]:i,b=idx?idx[i+1]:i+1,c=idx?idx[i+2]:i+2
      const abx=p.getX(b)-p.getX(a),aby=p.getY(b)-p.getY(a),abz=p.getZ(b)-p.getZ(a)
      const acx=p.getX(c)-p.getX(a),acy=p.getY(c)-p.getY(a),acz=p.getZ(c)-p.getZ(a)
      const x=aby*acz-abz*acy,y=abz*acx-abx*acz,z=abx*acy-aby*acx
      const area2=x*x+y*y+z*z
      if (area2<=1e-23) continue
      const da=x*n.getX(a)+y*n.getY(a)+z*n.getZ(a)
      const db=x*n.getX(b)+y*n.getY(b)+z*n.getZ(b)
      const dc=x*n.getX(c)+y*n.getY(c)+z*n.getZ(c)
      // Flat artwork supplies its own facing. Match it without changing
      // the winding of a curved surface at a crease.
      if (da<0&&sameNormal(n,a,b)&&sameNormal(n,a,c)) {
        dest.i.push(a+base,c+base,b+base)
      } else {
        // A load may flatten to a fraction of its height. Split corners
        // over 45 degrees before the deformation fixes the buffer size.
        const limit=options.compressible?Math.sqrt(area2*.5):0
        dest.i.push(da<=limit?sharpCorner(dest,a+base,x,y,z,this.debug):a+base,
          db<=limit?sharpCorner(dest,b+base,x,y,z,this.debug):b+base,
          dc<=limit?sharpCorner(dest,c+base,x,y,z,this.debug):c+base)
      }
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
    // Shape only turns the holes round for an outline that runs anticlockwise.
    if (outline.reduce((s,[x,y],i)=>{const [p,q]=outline[(i+1)%outline.length];return s+x*q-p*y},0)<0) outline=[...outline].reverse()
    const shape=new Shape(outline.map(p=>new Vector2(...p)))
    for (const hole of o.holes??[]) shape.holes.push(new Path(hole.map(p=>new Vector2(...p))))
    let bevel=this.near?Math.min(o.bevel??.0008,depth*.23):0
    if (bevel) for (const hole of o.holes??[]) bevel=insetLimit(hole,bevel)
    const g=new ExtrudeGeometry(shape,{depth:depth-2*bevel,bevelEnabled:bevel>0,bevelSegments:1,
      bevelSize:bevel,bevelThickness:bevel,steps:1,curveSegments:4})
    g.translate(0,0,-depth*.5+bevel)
    if (o.warp) {
      const p=g.attributes.position
      for (let i=0;i<p.count;i++) p.setXYZ(i,...o.warp(p.getX(i),p.getY(i),p.getZ(i)))
      if (volume(p)<0) mirror(g)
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
