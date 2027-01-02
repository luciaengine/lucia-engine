import { BufferGeometry, Float32BufferAttribute, Color, Vector3 as V, CatmullRomCurve3 } from 'three'

// Parametric surfaces for hand-made things: thrown clay, wickerwork, laid rope
// and hewn timber. Each skin is sampled on a grid, coloured per vertex and
// handed to the Builder, which batches it like any other part.
export const TAU=2*Math.PI
// Distance between the two exposed faces of one thin sheet, in metres.
export const sheetThickness=.00016
// Round off a height limit over a short interval. A hard clamp can
// flatten several layers or an entire section into one plane.
export function aboveFloor(y,floor,interval) {
  const d=y-floor
  return d>=interval?y:floor+interval*interval/(2*interval-d)
}
export function softClamp(x,lo,hi,interval) {
  return aboveFloor(-aboveFloor(-x,-hi,interval),lo,interval)
}
export const mix=(a,b,t)=>a+(b-a)*t
export const limit=x=>Math.min(1,Math.max(0,x))
export function smooth(a,b,x){const t=limit((x-a)/(b-a));return t*t*(3-2*t)}
export const path=(n,f)=>Array.from({length:n+1},(_,i)=>f(i/n,i))
export function rnd(seed,k=0) {
  let x=(seed^Math.imul(k+1,0x9e3779b9))|0
  x=Math.imul(x^(x>>>16),0x7feb352d)
  x=Math.imul(x^(x>>>15),0x846ca68b)
  return ((x^(x>>>16))>>>0)/4294967296
}
/** Tiling value noise in -.5…+.5 with w × h cells on the unit square. */
export function noise(x,y,w,h,seed=431) {
  x*=w;y*=h
  const i=Math.floor(x),j=Math.floor(y)
  const at=(a,b)=>rnd(seed,((a%w+w)%w)+w*((b%h+h)%h))-.5
  const u=(x-i)**2*(3-2*(x-i)),v=(y-j)**2*(3-2*(y-j))
  return mix(mix(at(i,j),at(i+1,j),u),mix(at(i,j+1),at(i+1,j+1),u),v)
}
/** Points at equal arc length on a smooth curve through the given points. */
export function curve(points,n) {
  const c=new CatmullRomCurve3(points.map(p=>new V(...p)))
  c.arcLengthDivisions=Math.max(200,n*2)
  return path(n,t=>c.getPointAt(t).toArray())
}

/**
 * slots maps the emitter's own finish names to [material slot, texture scale].
 * wear and dirt are defaults for Builder.add, a number or f(x,y,z,ny).
 * patina(part,geometry) may age the linear vertex colours before the skin is
 * placed; the part names its wear. frame is an optional Matrix4 that seats the finished skin. floor
 * trims standing parts flush with the ground.
 */
export class Writer {
  constructor(b,{slots={},patina,wear=0,dirt=0}={}) {
    this.b=b
    this.plan=b.plan
    this.seed=b.plan.seed|0
    this.level=b.plan.style.wear
    this.lod=b.lod
    this.rig='fixed'
    this.slots=slots
    this.patina=patina
    this.wear=wear
    this.dirt=dirt
    this.frame=null
    this.floor=-Infinity
    this.parts=[]
  }
  detail(a,b,c){return this.b.detail(a,b,c)}
  /** at(u,v,i,j) returns x,y,z,u,v and optionally light, warmth and a Color. */
  skin(id,name,color,nu,nv,at,{seam=false,loop=false,reverse=false,poles=false,centre=false,wear=this.wear,dirt=this.dirt,normal:face,normalOffset=0,compressible=false}={}) {
    const p=[],uv=[],rgb=[],ix=[],weld=[],stride=nu+1,base=new Color(color)
    const [slot,scale]=this.slots[name]??[name,1]
    // The floor is in model coordinates. A negative coordinate in a
    // rotated part can be well above the floor after placement.
    const floor=this.rig==='fixed'?this.floor:-Infinity
    const place=this.frame&&Number.isFinite(floor)?new V():null
    const triangle=(a,b,c)=>{
      const i=3*a,j=3*b,k=3*c
      const x=p[j]-p[i],y=p[j+1]-p[i+1],z=p[j+2]-p[i+2]
      const X=p[k]-p[i],Y=p[k+1]-p[i+1],Z=p[k+2]-p[i+2]
      if ((y*Z-z*Y)**2+(z*X-x*Z)**2+(x*Y-y*X)**2<1e-22) return
      if (reverse) ix.push(a,c,b)
      else ix.push(a,b,c)
    }
    for (let j=0;j<=nv;j++) {
      const row=j*stride
      for (let i=0;i<=nu;i++) {
        const [x,y,z,u,v,light=1,warm=0,own=base]=at(i/nu,j/nv,i,j)
        if (place) place.set(x,y,z).applyMatrix4(this.frame)
        p.push(Math.fround(place?place.x:x),Math.fround(Math.max(floor,place?place.y:y)),Math.fround(place?place.z:z))
        uv.push(u*scale,v*scale)
        rgb.push(own.r*light*(1+warm),own.g*light,own.b*light*(1-warm))
        if (i&&j) {
          const c=row+i
          triangle(c-1-stride,c-stride,c-1)
          triangle(c-stride,c,c-1)
        }
      }
      if (poles&&(j===0||j===nv)||centre&&j===0) weld.push(path(nu,(_,i)=>row+i))
      else if (seam) weld.push([row,row+nu])
    }
    if (loop) for (let i=0;i<=nu;i++) weld.push([i,i+nv*stride])
    if (!ix.length) return
    const g=new BufferGeometry()
    g.setAttribute('position',new Float32BufferAttribute(p,3))
    g.setAttribute('uv',new Float32BufferAttribute(uv,2))
    g.setAttribute('color',new Float32BufferAttribute(rgb,3))
    g.setIndex(ix)
    g.computeVertexNormals()
    const normal=g.attributes.normal,v=new V(),s=new V()
    for (const row of weld) {
      s.set(0,0,0)
      for (const i of row) s.add(v.fromBufferAttribute(normal,i))
      if (s.lengthSq()<1e-12) continue
      s.normalize()
      for (const i of row) normal.setXYZ(i,s.x,s.y,s.z)
    }
    // Both sides use the same grid. Offset along the surface normal so
    // the separation also holds on steep sections.
    if (normalOffset) {
      const position=g.attributes.position
      for (let i=0;i<position.count;i++) {
        v.fromBufferAttribute(position,i).addScaledVector(s.fromBufferAttribute(normal,i),normalOffset)
        position.setXYZ(i,v.x,v.y,v.z)
      }
      g.computeVertexNormals()
    }
    // Loose fibres take the light of the mass they lie on, not of their own twist.
    if (face) for (let i=0;i<normal.count;i++) normal.setXYZ(i,...face)
    const part={id,name,rig:this.rig,nu,nv,p,wear,offset:(this.b.batches.get(this.rig+'/'+slot)?.p.length??0)/3,count:p.length/3}
    this.parts.push(part)
    this.patina?.(part,g)
    if (this.frame&&!place) g.applyMatrix4(this.frame)
    this.b.add(id,slot,g,{rig:this.rig,offset:false,wear,dirt,compressible})
  }
  /**
   * Tube along points with a round, oval or varying section. The secondary axis
   * follows by parallel transport, so straps keep their broad face and reeds do
   * not twist. lay cuts the three strands of a rope with that pitch in metres.
   */
  sweep(id,name,color,points,radius,{n=this.detail(10,7,5),normal=[0,1,0],closed=false,cap=true,light=1,grain=.28,flute=0,lay=0,rest=false,compressible=false,wear,dirt}={}) {
    const pts=points.map(p=>new V(...p)),last=pts.length-1
    let along=0,axis=new V(...normal),tangent
    const frames=pts.map((point,i)=>{
      const prev=pts[i?i-1:closed?last-1:0],next=pts[i<last?i+1:closed?1:last]
      const t=next.clone().sub(prev).normalize()
      // Transport a resting strip around tight turns without mirroring
      // the section when the direction changes by more than 90 degrees.
      if (rest&&tangent&&tangent.dot(t)>-.99999) {
        axis.addScaledVector(tangent.clone().add(t),-axis.dot(t)/(1+tangent.dot(t)))
      } else axis.addScaledVector(t,-axis.dot(t))
      tangent=t
      if (axis.lengthSq()<1e-9) axis.crossVectors(t,Math.abs(t.z)<.8?new V(0,0,1):new V(1,0,0))
      axis.normalize()
      const v=new V().crossVectors(t,axis).normalize()
      if (i) along+=point.distanceTo(prev)
      const r=typeof radius==='function'?radius(i/last,i):radius,[a,b]=Array.isArray(r)?r:[r,r]
      // Seat the whole section, keeping its two sides apart.
      if (rest) point.y=Math.max(point.y,Math.hypot(axis.y*a,v.y*b))
      return {point,u:axis.clone(),v,a,b,s:along}
    })
    if (closed) frames[last]={...frames[0],s:along}
    const strand=(f,u)=>lay?Math.cos(3*(u*TAU-f.s*TAU/lay)):1
    const section=(f,u,r=1)=>{
      const s=Math.cos(u*TAU),v=Math.sin(u*TAU),k=r*(.918+.082*strand(f,u))
      return f.point.clone().addScaledVector(f.u,k*f.a*s).addScaledVector(f.v,k*f.b*v*(1-flute*(1-s*s)**4))
    }
    const offset=rnd(this.seed,this.parts.length)
    // A compressed prism needs one normal per side. Share the vertices
    // along the run, with a pair at each turn of the cross-section.
    this.skin(id,name,color,compressible?2*n-1:n,last,(u,t,i,j)=>{
      if (compressible) u=Math.ceil(i/2)/n
      const f=frames[j],p=section(f,u),h=strand(f,u)
      const groove=lay?.85+.15*h-.125*Math.max(0,-h)**3:1
      return [p.x,p.y,p.z,offset+f.s/grain,offset+u*TAU*Math.max(f.a,f.b)/grain,
        groove*(typeof light==='function'?light(t,u,p,f.s):light)]
    },{seam:!compressible,loop:closed,wear,dirt})
    if (!closed&&cap) for (const j of [0,last]) {
      const f=frames[j]
      this.skin(id+(j?'.end':'.start'),name,color,n,1,(u,r)=>{
        const p=section(f,u,r)
        return [p.x,p.y,p.z,r*Math.cos(TAU*u)*f.a/grain,r*Math.sin(TAU*u)*f.b/grain,.81]
      },{reverse:j!==0,seam:true,centre:true,wear,dirt})
    }
  }
}
